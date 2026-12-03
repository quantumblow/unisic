#include "TranslationModels.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <array>

namespace {

// ---------------------------------------------------------------- pins

// Helsinki-NLP Opus-MT, converted with `ct2-transformers-converter
// --quantization int8`. The upstream revisions, conversion command and the
// measured output are in dev/docs/models-manifest.json. Every file is pinned
// here as well: the model is data, and a byte that differs from the pin is not
// the model the smoke test measured.
struct FilePin {
    const char *name;
    qint64 bytes;
    const char *sha256;
};

struct PackPin {
    const char *id;
    const char *name;
    const char *license;
    std::array<FilePin, 5> files;
};

// The five files are the CTranslate2 model plus the SentencePiece pieces. The
// pins are repeated per pack because model.bin and the vocabularies differ even
// where the byte count is identical.
const PackPin kPacks[] = {
    {"en-zh", QT_TRANSLATE_NOOP("TranslationModels", "English to Chinese"), "Apache-2.0",
     {{{"config.json", 223,
        "8f6496adfc930cbfecbe8281112197705c488fab47d34b4829b06d7f478909af"},
       {"model.bin", 79567635,
        "327584c20bb83c7e89d595bcfa30b6ef3771c10816f707e892c4bbb1f808a8fb"},
       {"shared_vocabulary.json", 1303887,
        "37314a6abb25ed8f8497498aeeb31fcea98de892bf00ff7c2e8c966b26fe0b82"},
       {"source.spm", 806435,
        "5775ddc9e3ff2fae91554da56468ad35ff56edaba870fea74447bc7234bfdaa8"},
       {"target.spm", 804600,
        "81dc94efa84e4025ef38d25d5d07429fe41e3eb29d44003f1db6fe98487b0052"}}}},
    {"zh-en", QT_TRANSLATE_NOOP("TranslationModels", "Chinese to English"), "CC-BY-4.0",
     {{{"config.json", 223,
        "8f6496adfc930cbfecbe8281112197705c488fab47d34b4829b06d7f478909af"},
       {"model.bin", 79567635,
        "e4955858cae9542bef37424a9b79720e3db2f32501fe62264c0cd3eac6319777"},
       {"shared_vocabulary.json", 1303998,
        "acbf13516c56af2bb78ebdb770c2e4648fd8232ddd17af75298119cbfa7ee33d"},
       {"source.spm", 804677,
        "e27a3a1b539f4959ec72ea60e453f49156289f95d4e6000b29332efc45616203"},
       {"target.spm", 806530,
        "6a881f4717cd7265f53fea54fd3dc689c767c05338fac7a4590f3088cb2d7855"}}}},
};

const PackPin *packPin(const QString &id)
{
    for (const PackPin &p : kPacks)
        if (id == QLatin1String(p.id))
            return &p;
    return nullptr;
}

QString appDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

// A page containing a single Chinese word is not a Chinese page. The pack is
// chosen from the source text alone, so require Han to be at least 30% of the
// letters; a Chinese page full of English product names still counts, an
// English page quoting one Chinese term stays on the remote engine.
bool looksChinese(const QString &text)
{
    int han = 0;
    int letters = 0;
    for (const QChar c : text) {
        if (!c.isLetter())
            continue;
        ++letters;
        if (c.script() == QChar::Script_Han)
            ++han;
    }
    return letters > 0 && han * 10 >= letters * 3;
}

bool targetIsEnglish(const QString &target)
{
    return target.contains(QLatin1String("english"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("英文")) || target.contains(QStringLiteral("英语"))
           || target.contains(QStringLiteral("英語"));
}

bool targetIsChinese(const QString &target)
{
    return target.contains(QLatin1String("chinese"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("中文")) || target.contains(QStringLiteral("汉语"))
           || target.contains(QStringLiteral("漢語")) || target.contains(QStringLiteral("简体"))
           || target.contains(QStringLiteral("簡體"));
}

// The packs output Simplified Chinese; promising Traditional would be a lie.
bool targetIsTraditionalChinese(const QString &target)
{
    return target.contains(QLatin1String("traditional"), Qt::CaseInsensitive)
           || target.contains(QStringLiteral("繁體")) || target.contains(QStringLiteral("繁体"))
           || target.contains(QStringLiteral("正體")) || target.contains(QStringLiteral("正体"));
}

} // namespace

TranslationModels::TranslationModels(QObject *parent) : QObject(parent) {}

TranslationModels::~TranslationModels() = default;

QStringList TranslationModels::packIds()
{
    QStringList ids;
    for (const PackPin &p : kPacks)
        ids << QString::fromLatin1(p.id);
    return ids;
}

QString TranslationModels::packName(const QString &id)
{
    const PackPin *pin = packPin(id);
    return pin ? tr(pin->name) : id;
}

qint64 TranslationModels::packBytes(const QString &id)
{
    const PackPin *pin = packPin(id);
    if (!pin)
        return -1;
    qint64 total = 0;
    for (const FilePin &file : pin->files)
        total += file.bytes;
    return total;
}

bool TranslationModels::known(const QString &id)
{
    return packPin(id) != nullptr;
}

QString TranslationModels::rootDir()
{
    const QByteArray override = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    const QString dir = QString::fromLocal8Bit(override).trimmed();
    if (!dir.isEmpty())
        return dir;
    return appDataDir() + QStringLiteral("/translation");
}

QString TranslationModels::packDir(const QString &id)
{
    if (!known(id))
        return {};
    return rootDir() + QLatin1Char('/') + id;
}

QStringList TranslationModels::fileNames()
{
    QStringList names;
    for (const FilePin &file : kPacks[0].files)
        names << QString::fromLatin1(file.name);
    return names;
}

QString TranslationModels::releaseTag(const QString &id)
{
    if (!known(id))
        return {};
    // One tag per direction. The app release stream is deliberately not used:
    // the beta updater reads the newest release of the application repository.
    return QStringLiteral("opus-mt-") + id + QStringLiteral("-int8-v1");
}

QStringList TranslationModels::downloadBases(const QString &id)
{
    const QString tag = releaseTag(id);
    if (tag.isEmpty())
        return {};
    const QString override = qEnvironmentVariable("UNISIC_TRANSLATION_MODEL_BASE").trimmed();
    if (!override.isEmpty()) {
        // The mirror serves <base><id>/<file>; the pins do not move.
        const QString base = override.endsWith(QLatin1Char('/')) ? override
                                                                : override + QLatin1Char('/');
        return {base + id + QLatin1Char('/')};
    }
    return {QStringLiteral("https://github.com/quantumblow/unisic-models/releases/download/")
            + tag + QLatin1Char('/')};
}

QString TranslationModels::downloadUrl(const QString &id, const QString &file)
{
    const QStringList bases = downloadBases(id);
    return bases.isEmpty() ? QString() : bases.first() + file;
}

bool TranslationModels::installed(const QString &id)
{
    const PackPin *pin = packPin(id);
    if (!pin)
        return false;
    const QString dir = packDir(id);
    for (const FilePin &file : pin->files) {
        const QFileInfo info(dir + QLatin1Char('/') + QLatin1String(file.name));
        if (!info.isFile() || info.size() != file.bytes)
            return false;
    }
    return true;
}

bool TranslationModels::anyInstalled()
{
    for (const PackPin &p : kPacks)
        if (installed(QString::fromLatin1(p.id)))
            return true;
    return false;
}

bool TranslationModels::ready() const
{
    return anyInstalled();
}

QString TranslationModels::folder() const
{
    return rootDir();
}

QVariantList TranslationModels::packStates() const
{
    QVariantList out;
    const QLocale loc;
    for (const PackPin &p : kPacks) {
        const QString id = QString::fromLatin1(p.id);
        const bool present = installed(id);
        const bool active = m_pack == id && m_reply;
        bool partial = false;
        for (const FilePin &file : p.files) {
            if (QFileInfo::exists(packDir(id) + QLatin1Char('/')
                                  + QLatin1String(file.name) + QStringLiteral(".part"))) {
                partial = true;
                break;
            }
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("name"), tr(p.name));
        entry.insert(QStringLiteral("bytes"), packBytes(id));
        entry.insert(QStringLiteral("sizeText"),
                     loc.formattedDataSize(packBytes(id), 0, QLocale::DataSizeTraditionalFormat));
        entry.insert(QStringLiteral("installed"), present);
        entry.insert(QStringLiteral("downloading"), active);
        // Stable untranslated tokens; the wording lives in QML.
        entry.insert(QStringLiteral("state"),
                     active    ? QStringLiteral("downloading")
                     : present ? QStringLiteral("downloaded")
                     : partial ? QStringLiteral("partial")
                               : QStringLiteral("missing"));
        out.append(entry);
    }
    return out;
}

QString TranslationModels::unsupportedReason(const QString &text, const QString &target)
{
    if (targetIsTraditionalChinese(target))
        return QStringLiteral("target-unsupported");
    const bool chinese = targetIsChinese(target);
    const bool english = targetIsEnglish(target);
    if (!chinese && !english)
        return QStringLiteral("target-unsupported");
    const bool sourceIsChinese = looksChinese(text);
    if (chinese && sourceIsChinese)
        return QStringLiteral("same-language");
    if (english && !sourceIsChinese)
        return QStringLiteral("source-unsupported");
    return {};
}

QString TranslationModels::packForText(const QString &text, const QString &target)
{
    if (!unsupportedReason(text, target).isEmpty())
        return {};
    return targetIsChinese(target) ? QStringLiteral("en-zh") : QStringLiteral("zh-en");
}

bool TranslationModels::installedForTarget(const QString &target) const
{
    if (targetIsTraditionalChinese(target))
        return false;
    if (targetIsChinese(target))
        return installed(QStringLiteral("en-zh"));
    if (targetIsEnglish(target))
        return installed(QStringLiteral("zh-en"));
    return false;
}

bool TranslationModels::verify(const QString &id, QString *error)
{
    const PackPin *pin = packPin(id);
    if (!pin) {
        if (error)
            *error = QStringLiteral("unknown translation model %1").arg(id);
        return false;
    }
    const QString dir = packDir(id);
    for (const FilePin &file : pin->files) {
        const QString path = dir + QLatin1Char('/') + QLatin1String(file.name);
        QFile handle(path);
        if (!handle.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("the translation model is missing %1").arg(path);
            return false;
        }
        if (handle.size() != file.bytes) {
            if (error)
                *error = QStringLiteral("%1 has %2 bytes, expected %3")
                             .arg(path)
                             .arg(handle.size())
                             .arg(file.bytes);
            return false;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&handle)) {
            if (error)
                *error = QStringLiteral("could not read %1").arg(path);
            return false;
        }
        const QByteArray digest = hash.result().toHex();
        if (digest != QByteArray(file.sha256)) {
            if (error)
                *error = QStringLiteral("%1 does not match its SHA-256 pin").arg(path);
            return false;
        }
    }
    return true;
}

QNetworkAccessManager *TranslationModels::nam()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    return m_nam;
}

bool TranslationModels::downloading() const
{
    return m_reply != nullptr;
}

void TranslationModels::download(const QString &id)
{
    if (!known(id)) {
        m_pack = id;
        fail(tr("Unknown translation model \"%1\"").arg(id));
        return;
    }
    if (m_reply)
        return;
    if (installed(id)) {
        emit downloadFinished(id, true, QString());
        return;
    }
    m_error.clear();
    m_problem.clear();
    m_cancelled = false;
    m_pack = id;
    m_files = fileNames();
    m_fileIndex = 0;
    m_packBytes = packBytes(id);
    m_doneBytes = 0;
    m_progress = 0;
    if (!QDir().mkpath(packDir(id))) {
        fail(tr("Cannot create the model folder %1").arg(packDir(id)));
        return;
    }
    emit stateChanged();
    emit progressChanged();
    startNextFile();
}

void TranslationModels::startNextFile()
{
    if (m_fileIndex >= m_files.size()) {
        finishPack();
        return;
    }
    const PackPin *pin = packPin(m_pack);
    if (!pin) {
        fail(tr("Unknown translation model \"%1\"").arg(m_pack));
        return;
    }
    // A resumed pack already has some files at their pinned size; count them
    // and skip them instead of fetching them again, so the overall progress
    // starts where the previous attempt stopped.
    while (m_fileIndex < m_files.size()) {
        const FilePin &done = pin->files[m_fileIndex];
        const QFileInfo info(packDir(m_pack) + QLatin1Char('/')
                             + QLatin1String(done.name));
        if (!info.isFile() || info.size() != done.bytes)
            break;
        m_doneBytes += done.bytes;
        ++m_fileIndex;
    }
    if (m_fileIndex >= m_files.size()) {
        finishPack();
        return;
    }
    const FilePin &file = pin->files[m_fileIndex];
    const QString name = QString::fromLatin1(file.name);
    const QString dest = packDir(m_pack) + QLatin1Char('/') + name;
    const QString partPath = dest + QStringLiteral(".part");

    // "<dest>.part" plus a Range header: an interrupted transfer is a head
    // start. A part at or past the pinned size is stale and starts over.
    qint64 offset = 0;
    if (QFileInfo::exists(partPath)) {
        const qint64 have = QFileInfo(partPath).size();
        if (have > 0 && have < file.bytes)
            offset = have;
        else
            QFile::remove(partPath);
    }
    m_file = std::make_unique<QFile>(partPath);
    if (!m_file->open(QIODevice::ReadWrite) || !m_file->seek(offset)) {
        fail(tr("Cannot write %1: %2").arg(partPath, m_file->errorString()));
        return;
    }
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    if (offset > 0) {
        bool ok = m_file->seek(0);
        qint64 left = ok ? offset : 0;
        while (ok && left > 0) {
            const QByteArray prefix = m_file->read(qMin<qint64>(left, 1 << 20));
            if (prefix.isEmpty()) {
                ok = false;
                break;
            }
            m_hash->addData(prefix);
            left -= prefix.size();
        }
        if (!ok || !m_file->seek(offset)) {
            m_hash->reset();
            if (!m_file->resize(0) || !m_file->seek(0)) {
                fail(tr("Cannot write %1: %2").arg(partPath, m_file->errorString()));
                return;
            }
            offset = 0;
        }
    }
    m_fileBytes = file.bytes;
    m_fileSha = QByteArray(file.sha256);
    m_fileReceived = offset;
    m_resume = offset > 0;
    m_progress = m_packBytes > 0
                     ? qMin<qreal>(1.0, qreal(m_doneBytes + offset) / qreal(m_packBytes))
                     : 0;
    emit progressChanged();

    const QString link = downloadUrl(m_pack, name);
    QNetworkRequest request{QUrl(link)};
    if (!request.url().isValid()) {
        fail(tr("Unknown translation model \"%1\"").arg(m_pack));
        return;
    }
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QCoreApplication::applicationName() + QStringLiteral("/")
                          + QCoreApplication::applicationVersion()
                          + QStringLiteral(" (screenshot tool)"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    if (offset > 0)
        request.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
    m_reply = nam()->get(request);
    emit stateChanged();

    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        if (m_reply)
            readAvailable();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        if (m_reply)
            fileFinished();
    });
}

void TranslationModels::readAvailable()
{
    if (!m_reply || !m_file || !m_hash)
        return;
    if (m_resume) {
        // One look at the answer: 206 honoured the Range, anything else means
        // the body starts at byte 0 and the kept prefix is dropped.
        m_resume = false;
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 206) {
            if (!m_file->resize(0) || !m_file->seek(0)) {
                m_problem = tr("Cannot write %1: %2").arg(m_file->fileName(), m_file->errorString());
                m_reply->abort();
                return;
            }
            m_hash->reset();
            m_fileReceived = 0;
        }
    }
    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty())
        return;
    if (m_fileReceived + chunk.size() > m_fileBytes) {
        m_problem = tr("The download is larger than expected, so it was not kept");
        m_reply->abort();
        return;
    }
    if (m_file->write(chunk) != chunk.size()) {
        m_problem = tr("Cannot write %1: %2").arg(m_file->fileName(), m_file->errorString());
        m_reply->abort();
        return;
    }
    m_hash->addData(chunk);
    m_fileReceived += chunk.size();
    m_progress = m_packBytes > 0
                     ? qMin<qreal>(1.0, qreal(m_doneBytes + m_fileReceived) / qreal(m_packBytes))
                     : 0;
    emit progressChanged();
}

void TranslationModels::fileFinished()
{
    QNetworkReply *reply = m_reply;
    // Drain the last bytes before dropping the reply: a small file can arrive
    // entirely before readyRead fires, and readAvailable() needs m_reply.
    if (reply->error() == QNetworkReply::NoError)
        readAvailable();
    m_reply = nullptr;
    reply->deleteLater();
    const QString name = m_files.value(m_fileIndex);
    const QString partPath = packDir(m_pack) + QLatin1Char('/') + name + QStringLiteral(".part");
    const QString dest = packDir(m_pack) + QLatin1Char('/') + name;

    if (m_cancelled) {
        if (m_file)
            m_file->close();
        m_file.reset();
        m_hash.reset();
        const QString pack = m_pack;
        m_pack.clear();
        m_progress = 0;
        emit stateChanged();
        emit progressChanged();
        emit downloadFinished(pack, false, tr("Download cancelled"));
        return;
    }
    if (!m_problem.isEmpty()) {
        if (m_file)
            m_file->close();
        m_file.reset();
        m_hash.reset();
        QFile::remove(partPath);
        const QString problem = m_problem;
        m_problem.clear();
        fail(problem);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        if (m_file)
            m_file->close();
        m_file.reset();
        m_hash.reset();
        // The part stays: Download again resumes from where this stopped.
        fail(tr("Download failed: %1").arg(reply->errorString()));
        return;
    }
    if (m_fileReceived != m_fileBytes || m_hash->result().toHex() != m_fileSha) {
        if (m_file)
            m_file->close();
        m_file.reset();
        m_hash.reset();
        QFile::remove(partPath);
        fail(tr("The download of %1 did not match its pinned size or checksum, so it was not kept")
                 .arg(name));
        return;
    }
    if (m_file)
        m_file->close();
    m_file.reset();
    m_hash.reset();
    if (QFileInfo::exists(dest))
        QFile::remove(dest);
    QFile part(partPath);
    if (!part.rename(dest)) {
        fail(tr("Cannot write %1: %2").arg(dest, part.errorString()));
        return;
    }
    m_doneBytes += m_fileBytes;
    m_progress = m_packBytes > 0 ? qMin<qreal>(1.0, qreal(m_doneBytes) / qreal(m_packBytes)) : 0;
    ++m_fileIndex;
    emit progressChanged();
    startNextFile();
}

void TranslationModels::finishPack()
{
    const QString pack = m_pack;
    QString error;
    // Every file was checked as it arrived; this re-hashes the whole pack so a
    // disk that changed between the two checks is still caught before the
    // engine ever loads it.
    if (!verify(pack, &error)) {
        QDir(packDir(pack)).removeRecursively();
        fail(tr("The downloaded translation model did not pass its final check: %1").arg(error));
        return;
    }
    m_pack.clear();
    m_progress = 1;
    emit progressChanged();
    emit stateChanged();
    emit downloadFinished(pack, true, QString());
}

void TranslationModels::fail(const QString &message)
{
    const QString pack = m_pack;
    if (m_file)
        m_file->close();
    m_file.reset();
    m_hash.reset();
    m_error = message;
    m_pack.clear();
    m_progress = 0;
    emit stateChanged();
    emit progressChanged();
    emit downloadFinished(pack, false, message);
}

void TranslationModels::cancelDownload()
{
    if (!m_reply)
        return;
    m_cancelled = true;
    m_reply->abort();
}

void TranslationModels::openFolder()
{
    const QString dir = rootDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void TranslationModels::remove(const QString &id)
{
    if (!known(id))
        return;
    if (m_reply && m_pack == id) {
        m_cancelled = true;
        m_reply->abort();
    }
    QDir(packDir(id)).removeRecursively();
    m_error.clear();
    emit stateChanged();
}
