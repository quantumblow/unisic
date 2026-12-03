#include "TranslationModels.h"

#include "TranslationArchive.h"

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
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <array>

namespace {

// ---------------------------------------------------------------- pins

// Helsinki-NLP Opus-MT, converted with `ct2-transformers-converter
// --quantization int8`. The upstream revisions, conversion command and the
// measured output are in dev/docs/models-manifest.json and in the
// quantumblow/unisic-models catalog. Every inner file is pinned here as well,
// and so is the one zip that carries them: the model is data, and a byte that
// differs from the pin is not the model the smoke test measured.
struct FilePin {
    const char *name;
    qint64 bytes;
    const char *sha256;
};

struct PackPin {
    const char *id;
    const char *name;
    const char *license;
    const char *archive;
    qint64 archiveBytes;
    const char *archiveSha256;
    std::array<FilePin, 5> files;
};

// The five files are the CTranslate2 model plus the SentencePiece pieces. The
// pins are repeated per pack because model.bin and the vocabularies differ even
// where the byte count is identical.
const PackPin kPacks[] = {
    {"en-zh", "en -> zh", "Apache-2.0",
     "opus-mt-en-zh-int8-v2.zip", 82496669,
     "17db846dbb0de4f6aa93e519be7ab35fbc0f4c47fe1f5536438de9bb6f89cf18",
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
    {"zh-en", "zh -> en", "CC-BY-4.0",
     "opus-mt-zh-en-int8-v2.zip", 82496952,
     "30a34df52551a0b92ea38f0fde28662bf24ea1868770c2b740796f4435b3d354",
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
    // Language ids, not translated prose: a user looking at a pack row or at
    // the missing-model banner should see the pair it really is, whatever the
    // interface language.
    return pin ? QString::fromLatin1(pin->name) : id;
}

qint64 TranslationModels::packBytes(const QString &id)
{
    const PackPin *pin = packPin(id);
    return pin ? pin->archiveBytes : -1;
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
    return QStringLiteral("opus-mt-") + id + QStringLiteral("-int8-v2");
}

QString TranslationModels::archiveName(const QString &id)
{
    const PackPin *pin = packPin(id);
    return pin ? QLatin1String(pin->archive) : QString();
}

QStringList TranslationModels::downloadBases(const QString &id)
{
    const QString tag = releaseTag(id);
    if (tag.isEmpty())
        return {};
    const QString override = qEnvironmentVariable("UNISIC_TRANSLATION_MODEL_BASE").trimmed();
    if (!override.isEmpty()) {
        // The mirror serves <base><id>/<zip>; the pins do not move.
        const QString base = override.endsWith(QLatin1Char('/')) ? override
                                                                : override + QLatin1Char('/');
        return {base + id + QLatin1Char('/')};
    }
    return {QStringLiteral("https://github.com/quantumblow/unisic-models/releases/download/")
            + tag + QLatin1Char('/')};
}

QString TranslationModels::downloadUrl(const QString &id)
{
    const QStringList bases = downloadBases(id);
    return bases.isEmpty() ? QString() : bases.first() + archiveName(id);
}

QString TranslationModels::releasePage(const QString &id)
{
    const QString tag = releaseTag(id);
    return tag.isEmpty()
               ? QString()
               : QStringLiteral("https://github.com/quantumblow/unisic-models/releases/tag/")
                     + tag;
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
        const bool active = m_pack == id;
        const bool fetching = active && m_reply;
        const bool installing = active && m_installing;
        const bool partial = !present
                             && QFileInfo::exists(archivePartPath(id));
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("name"), tr(p.name));
        entry.insert(QStringLiteral("bytes"), packBytes(id));
        entry.insert(QStringLiteral("sizeText"),
                     loc.formattedDataSize(packBytes(id), 0, QLocale::DataSizeTraditionalFormat));
        entry.insert(QStringLiteral("installed"), present);
        entry.insert(QStringLiteral("downloading"), fetching);
        // Stable untranslated tokens; the wording lives in QML.
        entry.insert(QStringLiteral("state"),
                     fetching   ? QStringLiteral("downloading")
                     : installing ? QStringLiteral("installing")
                     : present  ? QStringLiteral("downloaded")
                     : partial  ? QStringLiteral("partial")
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

bool TranslationModels::verifyInDir(const QString &id, const QString &dir, QString *error)
{
    const PackPin *pin = packPin(id);
    if (!pin) {
        if (error)
            *error = QStringLiteral("unknown translation model %1").arg(id);
        return false;
    }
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

bool TranslationModels::verify(const QString &id, QString *error)
{
    return verifyInDir(id, packDir(id), error);
}

QNetworkAccessManager *TranslationModels::nam()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    return m_nam;
}

bool TranslationModels::downloading() const
{
    return m_reply != nullptr || m_installing;
}

QString TranslationModels::archivePath(const QString &id) const
{
    return rootDir() + QLatin1Char('/') + archiveName(id);
}

QString TranslationModels::archivePartPath(const QString &id) const
{
    return archivePath(id) + QStringLiteral(".part");
}

QString TranslationModels::unpackDir(const QString &id) const
{
    return rootDir() + QStringLiteral("/.") + id + QStringLiteral(".unpack");
}

void TranslationModels::download(const QString &id)
{
    if (!known(id)) {
        m_pack = id;
        fail(tr("Unknown translation model \"%1\"").arg(id));
        return;
    }
    if (downloading())
        return;
    if (installed(id)) {
        emit downloadFinished(id, true, QString());
        return;
    }
    const PackPin *pin = packPin(id);
    m_error.clear();
    m_problem.clear();
    m_cancelled = false;
    m_installing = false;
    m_pack = id;
    m_archiveBytes = pin->archiveBytes;
    m_archiveSha = QByteArray(pin->archiveSha256);
    m_received = 0;
    m_progress = 0;
    if (!QDir().mkpath(rootDir())) {
        fail(tr("Cannot create the model folder %1").arg(rootDir()));
        return;
    }
    emit stateChanged();
    emit progressChanged();

    // A kept zip from an earlier attempt is a head start, but only if it still
    // matches the archive pin; otherwise it is discarded.
    const QString archive = archivePath(id);
    if (QFileInfo::exists(archive)) {
        QFile existing(archive);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (existing.open(QIODevice::ReadOnly) && existing.size() == m_archiveBytes
            && hash.addData(&existing) && hash.result().toHex() == m_archiveSha) {
            m_progress = 0.96;
            m_installing = true;
            emit stateChanged();
            emit progressChanged();
            installArchive();
            return;
        }
        QFile::remove(archive);
    }

    const QString part = archivePartPath(id);
    qint64 offset = 0;
    if (QFileInfo::exists(part)) {
        const qint64 have = QFileInfo(part).size();
        if (have > 0 && have < m_archiveBytes)
            offset = have;
        else
            QFile::remove(part);
    }
    m_file = std::make_unique<QFile>(part);
    if (!m_file->open(QIODevice::ReadWrite) || !m_file->seek(offset)) {
        fail(tr("Cannot write %1: %2").arg(part, m_file->errorString()));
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
                fail(tr("Cannot write %1: %2").arg(part, m_file->errorString()));
                return;
            }
            offset = 0;
        }
    }
    m_received = offset;
    m_resume = offset > 0;
    m_progress = m_archiveBytes > 0
                     ? qMin<qreal>(0.95, 0.95 * qreal(offset) / qreal(m_archiveBytes))
                     : 0;
    emit progressChanged();

    const QString link = downloadUrl(id);
    QNetworkRequest request{QUrl(link)};
    if (!request.url().isValid()) {
        fail(tr("Unknown translation model \"%1\"").arg(id));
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
            archiveFinished();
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
            m_received = 0;
        }
    }
    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty())
        return;
    if (m_received + chunk.size() > m_archiveBytes) {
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
    m_received += chunk.size();
    m_progress = m_archiveBytes > 0
                     ? qMin<qreal>(0.95, 0.95 * qreal(m_received) / qreal(m_archiveBytes))
                     : 0;
    emit progressChanged();
}

void TranslationModels::archiveFinished()
{
    QNetworkReply *reply = m_reply;
    // Drain the last bytes before dropping the reply: a small archive can
    // arrive entirely before readyRead fires, and readAvailable needs m_reply.
    if (reply->error() == QNetworkReply::NoError)
        readAvailable();
    m_reply = nullptr;
    reply->deleteLater();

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
        QFile::remove(archivePartPath(m_pack));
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
    if (m_received != m_archiveBytes || m_hash->result().toHex() != m_archiveSha) {
        if (m_file)
            m_file->close();
        m_file.reset();
        m_hash.reset();
        QFile::remove(archivePartPath(m_pack));
        fail(tr("The model archive did not match its pinned size or checksum, so it was not kept"));
        return;
    }
    if (m_file)
        m_file->close();
    m_file.reset();
    m_hash.reset();

    const QString part = archivePartPath(m_pack);
    const QString archive = archivePath(m_pack);
    if (QFileInfo::exists(archive))
        QFile::remove(archive);
    QFile partFile(part);
    if (!partFile.rename(archive)) {
        fail(tr("Cannot write %1: %2").arg(archive, partFile.errorString()));
        return;
    }
    m_progress = 0.96;
    m_installing = true;
    emit stateChanged();
    emit progressChanged();
    installArchive();
}

void TranslationModels::installArchive()
{
    const QString pack = m_pack;
    const QString archive = archivePath(pack);
    const QString temp = unpackDir(pack);
    QDir(temp).removeRecursively();

    QString detail;
    if (!Translate::extractStoredZip(archive, temp, fileNames(), &detail)) {
        QDir(temp).removeRecursively();
        QFile::remove(archive);
        fail(tr("The downloaded model archive could not be unpacked: %1").arg(detail));
        return;
    }
    if (!verifyInDir(pack, temp, &detail)) {
        QDir(temp).removeRecursively();
        QFile::remove(archive);
        fail(tr("The downloaded translation model did not pass its final check: %1").arg(detail));
        return;
    }

    // Replace the old directory only after the new one has passed every pin.
    // Rename the old one aside first, so a failed final rename can put it back
    // instead of leaving the user with no model at all.
    const QString target = packDir(pack);
    const QString backup = target + QStringLiteral(".old");
    QDir(backup).removeRecursively();
    const bool hadOld = QFileInfo::exists(target);
    if (hadOld && !QDir().rename(target, backup)) {
        QDir(temp).removeRecursively();
        QFile::remove(archive);
        fail(tr("Cannot install the translation model in %1").arg(target));
        return;
    }
    if (!QDir().rename(temp, target)) {
        if (hadOld)
            QDir().rename(backup, target);
        QDir(temp).removeRecursively();
        QFile::remove(archive);
        fail(tr("Cannot install the translation model in %1").arg(target));
        return;
    }
    QDir(backup).removeRecursively();
    QFile::remove(archive);
    QFile::remove(archivePartPath(pack));

    m_installing = false;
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
    m_installing = false;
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

void TranslationModels::openPackFolder(const QString &id)
{
    if (!known(id))
        return;
    const QString dir = packDir(id);
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void TranslationModels::openDownloadPage(const QString &id) const
{
    const QString page = releasePage(id);
    if (!page.isEmpty())
        QDesktopServices::openUrl(QUrl(page));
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
    QDir(packDir(id) + QStringLiteral(".old")).removeRecursively();
    QDir(unpackDir(id)).removeRecursively();
    QFile::remove(archivePath(id));
    QFile::remove(archivePartPath(id));
    m_error.clear();
    emit stateChanged();
}
