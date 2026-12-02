#include "WhisperModels.h"

#include "Settings.h"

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

namespace {

// ---------------------------------------------------------------- pins

// whisper.cpp ggml models from ggerganov/whisper.cpp, MIT weights. The
// repository revision is pinned, and every file still has to match its size and
// SHA-256, so a mirror can serve the bytes but never change them. base is the
// default tier; small is the accurate download. q5_1 is deliberately absent:
// it measured worse on the Chinese sample and the default stays fp16.
struct PackPin {
    const char *id;
    const char *name;
    const char *file;
    qint64 bytes;
    const char *sha256;
};
const PackPin kPacks[] = {
    {"base", QT_TRANSLATE_NOOP("WhisperModels", "Base"), "ggml-base.bin", 147951465,
     "60ed5bc3dd14eea856493d334349b405782ddcaf0028d4b5df4088345fba2efe"},
    {"small", QT_TRANSLATE_NOOP("WhisperModels", "Small"), "ggml-small.bin", 487601967,
     "1be3a9b2063867b937e64e2ec7483364a79917e157fa98c5d94b5c1fffea987b"},
};
// 2024-10-29, the tip the prep round measured its two tiers against.
constexpr const char *kRevision = "5359861c739e955e79d9a303bcbc70fb988958b1";

const PackPin *packPin(const QString &id)
{
    for (const PackPin &p : kPacks)
        if (id == QLatin1String(p.id))
            return &p;
    return nullptr;
}
const PackPin *packPinOrDefault(const QString &id)
{
    const PackPin *pin = packPin(id);
    return pin ? pin : &kPacks[0];
}

QString appDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}
QString modelDir()
{
    return appDataDir() + QStringLiteral("/whisper");
}
// An operator escape hatch for an outage (Hugging Face is unreachable on some
// networks, which is exactly why the prep round downloads stalled). Every file
// is still checked against its pin, so a mirror cannot substitute bytes.
QString withSlash(const QString &base)
{
    return base.endsWith(QLatin1Char('/')) ? base : base + QLatin1Char('/');
}

QString officialBase()
{
    return QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/")
           + QLatin1String(kRevision) + QLatin1Char('/');
}

QString communityMirrorBase()
{
    return QStringLiteral("https://hf-mirror.com/ggerganov/whisper.cpp/resolve/")
           + QLatin1String(kRevision) + QLatin1Char('/');
}

} // namespace

WhisperModels::WhisperModels(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    if (m_settings)
        connect(m_settings, &Settings::transcriptionTierChanged, this, [this] {
            emit tierChanged();
            emit stateChanged();
        });
}

QStringList WhisperModels::tierIds()
{
    QStringList ids;
    for (const PackPin &p : kPacks)
        ids << QString::fromLatin1(p.id);
    return ids;
}

QString WhisperModels::tierName(const QString &tier)
{
    const PackPin *pin = packPin(tier);
    if (!pin)
        return tier;
    return tr(pin->name);
}

qint64 WhisperModels::tierBytes(const QString &tier)
{
    const PackPin *pin = packPin(tier);
    return pin ? pin->bytes : -1;
}

bool WhisperModels::known(const QString &tier)
{
    return packPin(tier) != nullptr;
}

QString WhisperModels::modelPath(const QString &tier)
{
    const PackPin *pin = packPin(tier);
    if (!pin)
        return {};
    return modelDir() + QLatin1Char('/') + QLatin1String(pin->file);
}

QStringList WhisperModels::downloadBases()
{
    // An operator mirror replaces the list entirely: it was set on purpose.
    const QString override = qEnvironmentVariable("UNISIC_WHISPER_MODEL_BASE");
    if (!override.trimmed().isEmpty())
        return {withSlash(override.trimmed())};
    // Hugging Face itself, then a transport mirror with the same layout. The
    // mirror is only a HOST: every byte is still checked against the pinned
    // size and SHA-256, so a substituted file is rejected exactly like a
    // corrupted one. Measured need: HF is unreachable on some networks, and a
    // failed download left the local lane unusable there.
    return {officialBase(), communityMirrorBase()};
}

QStringList WhisperModels::orderedBases(const QStringList &bases, const QString &preferred)
{
    QStringList ordered = bases;
    const int at = ordered.indexOf(preferred);
    if (at > 0)
        ordered.move(at, 0);
    return ordered;
}

QString WhisperModels::downloadUrl(const QString &tier)
{
    const PackPin *pin = packPin(tier);
    if (!pin)
        return {};
    const QStringList bases = downloadBases();
    return (bases.isEmpty() ? officialBase() : bases.first()) + QLatin1String(pin->file);
}

QString WhisperModels::selectedFile() const
{
    const PackPin *pin = packPin(tier());
    return pin ? QLatin1String(pin->file) : QString();
}

QString WhisperModels::folder() const
{
    return appDataDir() + QStringLiteral("/whisper");
}

void WhisperModels::openFolder()
{
    const QString dir = folder();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void WhisperModels::openMirrorPage() const
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(
        "https://hf-mirror.com/ggerganov/whisper.cpp/tree/main")));
}

void WhisperModels::openDownloadPage(const QString &tier) const
{
    // The official file URL: a browser follows it straight to the download, and
    // the user's browser may have a proxy this app does not.
    const QString url = downloadUrl(tier);
    if (!url.isEmpty())
        QDesktopServices::openUrl(QUrl(url));
}

QString WhisperModels::tier() const
{
    const QString stored = m_settings ? m_settings->transcriptionTier() : QStringLiteral("base");
    return QString::fromLatin1(packPinOrDefault(stored)->id);
}

void WhisperModels::setTier(const QString &tier)
{
    if (!packPin(tier) || !m_settings)
        return;
    m_settings->setTranscriptionTier(tier);
}

bool WhisperModels::installed(const QString &tier) const
{
    const PackPin *pin = packPin(tier);
    if (!pin)
        return false;
    const QFileInfo fi(modelPath(tier));
    return fi.exists() && fi.size() == pin->bytes;
}

bool WhisperModels::downloading() const
{
    return m_reply != nullptr;
}

QString WhisperModels::selectedPath() const
{
    return ready() ? modelPath(tier()) : QString();
}

QString WhisperModels::selectedSizeText() const
{
    const qint64 bytes = tierBytes(tier());
    if (bytes < 0)
        return {};
    return QLocale().formattedDataSize(bytes, 0, QLocale::DataSizeTraditionalFormat);
}

QVariantList WhisperModels::tierStates() const
{
    QVariantList out;
    const QLocale loc;
    for (const PackPin &p : kPacks) {
        const QString id = QString::fromLatin1(p.id);
        const bool present = installed(id);
        const bool partial = !present
                             && QFileInfo::exists(modelPath(id) + QStringLiteral(".part"));
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("name"), tierName(id));
        entry.insert(QStringLiteral("bytes"), p.bytes);
        entry.insert(QStringLiteral("sizeText"),
                     loc.formattedDataSize(p.bytes, 0, QLocale::DataSizeTraditionalFormat));
        entry.insert(QStringLiteral("installed"), present);
        // Stable untranslated tokens; the wording lives in QML.
        entry.insert(QStringLiteral("state"), present ? QStringLiteral("downloaded")
                                          : partial  ? QStringLiteral("partial")
                                                     : QStringLiteral("missing"));
        out.append(entry);
    }
    return out;
}

bool WhisperModels::verify(const QString &tier, QString *error)
{
    const PackPin *pin = packPin(tier);
    if (!pin) {
        if (error)
            *error = tr("Unknown Whisper model \"%1\"").arg(tier);
        return false;
    }
    const QString path = modelPath(tier);
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = tr("The Whisper %1 model is not downloaded. Download it in Settings > Recording > Transcription.")
                         .arg(tierName(tier));
        return false;
    }
    if (file.size() != pin->bytes) {
        if (error)
            *error = tr("The Whisper %1 model file is incomplete (%2 of %3 bytes). Delete it in Settings > Recording > Transcription and download it again.")
                         .arg(tierName(tier))
                         .arg(file.size())
                         .arg(pin->bytes);
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1 << 20);
        if (chunk.isEmpty())
            break;
        hash.addData(chunk);
    }
    if (hash.result().toHex() != QByteArray(pin->sha256)) {
        if (error)
            *error = tr("The Whisper %1 model file does not match its pinned checksum. Delete it in Settings > Recording > Transcription and download it again.")
                         .arg(tierName(tier));
        return false;
    }
    return true;
}

QNetworkAccessManager *WhisperModels::nam()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    return m_nam;
}

void WhisperModels::download(const QString &tier)
{
    if (downloading())
        return;
    if (!packPin(tier)) {
        fail(tr("Unknown Whisper model \"%1\"").arg(tier));
        return;
    }
    m_error.clear();
    m_cancelled = false;
    m_baseIndex = 0;
    m_bases = orderedBases(downloadBases(),
                           m_settings ? m_settings->transcriptionDownloadBase() : QString());
    m_downloadTier = tier;
    m_sha = QByteArray(packPin(tier)->sha256);
    m_bytes = packPin(tier)->bytes;
    m_progress = 0;
    if (installed(tier)) {
        m_downloadTier.clear();
        emit stateChanged();
        emit downloadFinished(tier, true, QString());
        return;
    }
    emit stateChanged();
    emit progressChanged();
    fetch();
}

void WhisperModels::fetch()
{
    const QString tier = m_downloadTier;
    const QString dest = modelPath(tier);
    const qint64 bytes = m_bytes;
    const QByteArray sha = m_sha;
    if (dest.isEmpty() || bytes <= 0) {
        fail(tr("Unknown Whisper model \"%1\"").arg(tier));
        return;
    }
    // "<dest>.part" plus a Range header: an interrupted transfer is a head
    // start. A part at or past the pinned size is stale and starts over.
    const QString partPath = dest + QStringLiteral(".part");
    qint64 offset = 0;
    if (QFileInfo::exists(partPath)) {
        const qint64 have = QFileInfo(partPath).size();
        if (have > 0 && have < bytes)
            offset = have;
        else
            QFile::remove(partPath);
    }
    auto file = std::make_shared<QFile>(partPath);
    if (!QDir().mkpath(QFileInfo(dest).absolutePath()) || !file->open(QIODevice::ReadWrite)
        || !file->seek(offset)) {
        fail(tr("Cannot write %1: %2").arg(partPath, file->errorString()));
        return;
    }
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    if (offset > 0) {
        bool ok = file->seek(0);
        qint64 left = ok ? offset : 0;
        while (ok && left > 0) {
            const QByteArray prefix = file->read(qMin<qint64>(left, 1 << 20));
            if (prefix.isEmpty()) {
                ok = false;
                break;
            }
            hash->addData(prefix);
            left -= prefix.size();
        }
        if (!ok || !file->seek(offset)) {
            if (!file->resize(0) || !file->seek(0)) {
                file->close();
                fail(tr("Cannot write %1: %2").arg(partPath, file->errorString()));
                return;
            }
            hash->reset();
            offset = 0;
        }
    }
    const PackPin *pin = packPin(tier);
    const QString base = m_bases.value(m_baseIndex, officialBase());
    QNetworkRequest req{QUrl(base + (pin ? QLatin1String(pin->file) : QString()))};
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QCoreApplication::applicationName()
                      + QStringLiteral("/") + QCoreApplication::applicationVersion()
                      + QStringLiteral(" (screenshot tool)"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    if (offset > 0)
        req.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
    QNetworkReply *reply = nam()->get(req);
    m_reply = reply;
    emit stateChanged();

    auto received = std::make_shared<qint64>(offset);
    auto resumed = std::make_shared<bool>(offset > 0);
    auto problem = std::make_shared<QString>();
    auto take = [reply, file, hash, received, resumed, problem, bytes] {
        if (*resumed) {
            // One look at the answer: 206 honoured the Range, anything else
            // means the body starts at byte 0 and the kept prefix is dropped.
            *resumed = false;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 206) {
                if (!file->resize(0) || !file->seek(0)) {
                    *problem = tr("Cannot write %1: %2").arg(file->fileName(), file->errorString());
                    return false;
                }
                hash->reset();
                *received = 0;
            }
        }
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty())
            return true;
        *received += chunk.size();
        if (*received > bytes)
            *problem = tr("The download is larger than expected, so it was not kept");
        else if (file->write(chunk) != chunk.size())
            *problem = tr("Cannot write %1: %2").arg(file->fileName(), file->errorString());
        else
            hash->addData(chunk);
        return problem->isEmpty();
    };
    connect(reply, &QNetworkReply::readyRead, this, [reply, take] {
        if (!take())
            reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, received](qint64, qint64) {
        m_progress = m_bytes > 0 ? qMin<qreal>(1.0, qreal(*received) / qreal(m_bytes)) : 0;
        emit progressChanged();
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, file, hash, received, problem, take, dest, partPath, bytes, sha, tier] {
                reply->deleteLater();
                m_reply = nullptr;
                const QNetworkReply::NetworkError error = reply->error();
                if (error == QNetworkReply::NoError)
                    take();
                if (error != QNetworkReply::NoError || !problem->isEmpty()) {
                    file->close();
                    if (!problem->isEmpty()) {
                        QFile::remove(partPath);
                        fail(*problem);
                    } else if (error != QNetworkReply::OperationCanceledError) {
                        // Keep the part and try the next host: the mirror is
                        // the same revision and the same bytes, and fetch()
                        // resumes from the .part (a host that ignores Range
                        // simply starts over).
                        if (m_baseIndex + 1 < m_bases.size()) {
                            ++m_baseIndex;
                            fetch();
                            return;
                        }
                        fail(tr("Download failed: %1").arg(reply->errorString()));
                    } else if (!m_cancelled) {
                        fail(tr("Download stopped: nothing arrived for a minute"));
                    } else {
                        m_downloadTier.clear();
                        emit stateChanged();
                        emit downloadFinished(tier, false, tr("Download cancelled"));
                    }
                    return;
                }
                if (*received != bytes || hash->result().toHex() != sha) {
                    file->close();
                    QFile::remove(partPath);
                    fail(tr("The download does not match the expected file, so it was not kept"));
                    return;
                }
                file->close();
                if (QFileInfo(partPath).size() != bytes) {
                    QFile::remove(partPath);
                    fail(tr("The download does not match the expected file, so it was not kept"));
                    return;
                }
                if (QFileInfo::exists(dest))
                    QFile::remove(dest);
                QFile part(partPath);
                if (!part.rename(dest)) {
                    fail(tr("Cannot write %1: %2").arg(dest, part.errorString()));
                    return;
                }
                if (m_settings)
                    m_settings->setTranscriptionDownloadBase(m_bases.value(m_baseIndex));
                m_progress = 1;
                m_downloadTier.clear();
                emit progressChanged();
                emit stateChanged();
                emit downloadFinished(tier, true, QString());
            });
}

void WhisperModels::fail(const QString &message)
{
    const QString tier = m_downloadTier;
    m_error = message;
    m_downloadTier.clear();
    m_progress = 0;
    emit stateChanged();
    emit downloadFinished(tier, false, message);
}

void WhisperModels::cancelDownload()
{
    if (!m_reply)
        return;
    m_cancelled = true;
    m_reply->abort();
}

void WhisperModels::remove(const QString &tier)
{
    if (!packPin(tier))
        return;
    if (m_downloadTier == tier && m_reply) {
        m_cancelled = true;
        m_reply->abort();
    }
    QFile::remove(modelPath(tier));
    QFile::remove(modelPath(tier) + QStringLiteral(".part"));
    if (tier == this->tier())
        m_error.clear();
    emit stateChanged();
}
