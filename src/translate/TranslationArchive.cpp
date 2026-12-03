#include "TranslationArchive.h"

#include <QDir>
#include <QFile>
#include <QtEndian>

namespace {

constexpr quint32 kEocdSignature = 0x06054b50;
constexpr quint32 kCentralSignature = 0x02014b50;
constexpr quint32 kLocalSignature = 0x04034b50;

bool readExact(QFile &file, char *data, qint64 size)
{
    return size >= 0 && file.read(data, size) == size;
}

quint32 le32(const char *p)
{
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(p));
}

quint16 le16(const char *p)
{
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(p));
}

} // namespace

namespace Translate {

bool extractStoredZip(const QString &zipPath, const QString &destDir,
                      const QStringList &expectedFiles, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    QFile zip(zipPath);
    if (!zip.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("cannot open %1: %2").arg(zipPath, zip.errorString()));
    const qint64 zipSize = zip.size();
    if (zipSize < 22)
        return fail(QStringLiteral("the archive is too short"));

    // The end-of-central-directory record is in the last 22 bytes plus an
    // optional comment of at most 65535 bytes.
    const qint64 tailSize = qMin<qint64>(zipSize, 22 + 65535);
    if (!zip.seek(zipSize - tailSize))
        return fail(QStringLiteral("cannot seek in %1").arg(zipPath));
    QByteArray tail = zip.read(tailSize);
    int eocd = -1;
    for (int i = tail.size() - 22; i >= 0; --i) {
        if (le32(tail.constData() + i) == kEocdSignature) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        return fail(QStringLiteral("no end-of-central-directory record"));

    const char *record = tail.constData() + eocd;
    const quint16 disk = le16(record + 4);
    const quint16 centralDisk = le16(record + 6);
    const quint16 entriesOnDisk = le16(record + 8);
    const quint16 entries = le16(record + 10);
    const quint32 centralSize = le32(record + 12);
    const quint32 centralOffset = le32(record + 16);
    if (disk != 0 || centralDisk != 0 || entriesOnDisk != entries)
        return fail(QStringLiteral("multi-disk archives are not supported"));
    if (entries == 0 || centralSize == 0)
        return fail(QStringLiteral("the archive has no entries"));
    if (qint64(centralOffset) + qint64(centralSize) > zipSize)
        return fail(QStringLiteral("the central directory is outside the archive"));

    if (!QDir().mkpath(destDir))
        return fail(QStringLiteral("cannot create %1").arg(destDir));

    QStringList found;
    qint64 cursor = centralOffset;
    for (quint16 i = 0; i < entries; ++i) {
        if (cursor + 46 > zipSize)
            return fail(QStringLiteral("a central directory entry is truncated"));
        if (!zip.seek(cursor))
            return fail(QStringLiteral("cannot seek in %1").arg(zipPath));
        char header[46];
        if (!readExact(zip, header, sizeof(header)))
            return fail(QStringLiteral("a central directory entry is truncated"));
        if (le32(header) != kCentralSignature)
            return fail(QStringLiteral("bad central directory signature"));

        const quint16 flags = le16(header + 8);
        const quint16 method = le16(header + 10);
        const quint32 compressedSize = le32(header + 20);
        const quint32 uncompressedSize = le32(header + 24);
        const quint16 nameSize = le16(header + 28);
        const quint16 extraSize = le16(header + 30);
        const quint16 commentSize = le16(header + 32);
        const quint32 localOffset = le32(header + 42);
        if (cursor + 46 + nameSize + extraSize + commentSize > zipSize)
            return fail(QStringLiteral("a central directory entry is truncated"));

        QByteArray rawName = zip.read(nameSize);
        if (rawName.size() != nameSize)
            return fail(QStringLiteral("a central directory name is truncated"));
        const QString name = QString::fromUtf8(rawName);
        cursor += 46 + nameSize + extraSize + commentSize;

        if (!expectedFiles.contains(name))
            continue; // LICENSE, NOTICE, README or anything else is ignored
        if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))
            || name == QLatin1String("..") || name == QLatin1String("."))
            return fail(QStringLiteral("unsafe entry name %1").arg(name));
        if (found.contains(name))
            return fail(QStringLiteral("duplicate entry %1").arg(name));
        if (flags & 0x0001)
            return fail(QStringLiteral("entry %1 is encrypted").arg(name));
        if (method != 0)
            return fail(QStringLiteral("entry %1 is compressed; the model archive must be stored")
                            .arg(name));
        if (qint64(compressedSize) != qint64(uncompressedSize))
            return fail(QStringLiteral("entry %1 has inconsistent sizes").arg(name));

        // Local header: the data starts after its own name and extra fields.
        if (qint64(localOffset) + 30 > zipSize)
            return fail(QStringLiteral("entry %1 points outside the archive").arg(name));
        if (!zip.seek(localOffset))
            return fail(QStringLiteral("cannot seek in %1").arg(zipPath));
        char local[30];
        if (!readExact(zip, local, sizeof(local)))
            return fail(QStringLiteral("entry %1 has a truncated local header").arg(name));
        if (le32(local) != kLocalSignature)
            return fail(QStringLiteral("entry %1 has a bad local header").arg(name));
        const quint16 localName = le16(local + 26);
        const quint16 localExtra = le16(local + 28);
        const qint64 dataOffset = qint64(localOffset) + 30 + localName + localExtra;
        if (dataOffset + qint64(compressedSize) > zipSize)
            return fail(QStringLiteral("entry %1 is outside the archive").arg(name));
        if (!zip.seek(dataOffset))
            return fail(QStringLiteral("cannot seek in %1").arg(zipPath));

        QFile out(destDir + QLatin1Char('/') + name);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return fail(QStringLiteral("cannot write %1: %2").arg(out.fileName(), out.errorString()));
        qint64 left = compressedSize;
        while (left > 0) {
            const QByteArray chunk = zip.read(qMin<qint64>(left, 1 << 20));
            if (chunk.isEmpty())
                return fail(QStringLiteral("entry %1 is truncated").arg(name));
            if (out.write(chunk) != chunk.size())
                return fail(QStringLiteral("cannot write %1: %2").arg(out.fileName(), out.errorString()));
            left -= chunk.size();
        }
        out.close();
        if (out.size() != qint64(uncompressedSize))
            return fail(QStringLiteral("entry %1 has the wrong size").arg(name));
        found.append(name);
    }

    for (const QString &name : expectedFiles) {
        if (!found.contains(name))
            return fail(QStringLiteral("the archive does not contain %1").arg(name));
    }
    return true;
}

} // namespace Translate
