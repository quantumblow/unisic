#include "RemoteTranscriber.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>

RemoteTranscriber::RemoteTranscriber(QObject *parent)
    : QObject(parent)
{
}

RemoteTranscriber::~RemoteTranscriber()
{
    cancel();
}

QNetworkAccessManager *RemoteTranscriber::nam()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    return m_nam;
}

void RemoteTranscriber::start(const Request &request)
{
    if (m_busy)
        return;
    m_request = request;
    m_request.baseUrl = TranscriptionRemote::normalizedBaseUrl(request.baseUrl);
    m_segments.clear();
    m_trackInfos.clear();
    m_language.clear();
    m_error.clear();
    m_cancelled = false;
    m_retried = false;
    m_uploadedMs = 0;
    m_trackIndex = -1;
    m_chunkIndex = 0;
    m_chunks.clear();

    if (m_request.filePath.isEmpty() || !QFileInfo::exists(m_request.filePath)
        || m_request.tracks.isEmpty()) {
        m_busy = true;
        m_error = tr("The recording or its audio tracks could not be read");
        complete(false);
        return;
    }
    if (m_request.baseUrl.isEmpty() || m_request.model.trimmed().isEmpty()) {
        m_busy = true;
        m_error = tr("The remote transcription endpoint is not configured");
        complete(false);
        return;
    }
    m_temp = std::make_unique<QTemporaryDir>();
    if (!m_temp->isValid()) {
        m_busy = true;
        m_error = tr("A temporary folder for the audio chunks could not be created");
        complete(false);
        return;
    }
    m_busy = true;
    nextTrack();
}

void RemoteTranscriber::cancel()
{
    if (!m_busy)
        return;
    m_cancelled = true;
    if (m_reply)
        m_reply->abort();
    if (m_process && m_process->state() != QProcess::NotRunning)
        m_process->kill();
    complete(true);
}

void RemoteTranscriber::cleanup()
{
    if (m_process) {
        if (m_process->state() != QProcess::NotRunning)
            m_process->kill();
        m_process->deleteLater();
        m_process = nullptr;
    }
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_temp.reset();
    m_chunks.clear();
}

void RemoteTranscriber::complete(bool cancelled)
{
    if (!m_busy)
        return;
    m_busy = false;
    const QVector<Transcript::Segment> segments = m_segments;
    const QVector<Transcript::TrackInfo> tracks = m_trackInfos;
    const QString language = m_language;
    const QString error = m_error;
    cleanup();
    emit finished(segments, tracks, language, error, cancelled);
}

void RemoteTranscriber::setProgress(qreal value, const QString &text)
{
    emit progress(qBound<qreal>(0.0, value, 1.0), text);
}

QString RemoteTranscriber::currentTrackLabel() const
{
    if (m_trackIndex < 0 || m_trackIndex >= m_request.tracks.size())
        return {};
    return AudioTracks::labelFor(m_request.tracks[m_trackIndex]);
}

QString RemoteTranscriber::currentChunkPath() const
{
    return m_temp ? m_temp->filePath(QStringLiteral("track%1-chunk%2.m4a")
                                         .arg(m_trackIndex)
                                         .arg(m_chunkIndex))
                  : QString();
}

void RemoteTranscriber::nextTrack()
{
    if (m_cancelled) {
        complete(true);
        return;
    }
    ++m_trackIndex;
    if (m_trackIndex >= m_request.tracks.size()) {
        complete(false);
        return;
    }
    const AudioTrack &track = m_request.tracks[m_trackIndex];
    Transcript::TrackInfo info;
    info.index = track.audioIndex;
    info.title = AudioTracks::labelFor(track);
    m_trackInfos.append(info);
    m_chunks.clear();
    m_chunkIndex = 0;
    m_retried = false;
    if (track.durationMs <= 0) {
        m_error = tr("Could not read the duration of the \"%1\" audio track").arg(info.title);
        complete(false);
        return;
    }
    setProgress(qreal(m_trackIndex) / qreal(m_request.tracks.size()),
                tr("Preparing track %1 of %2 (%3)...")
                    .arg(m_trackIndex + 1)
                    .arg(m_request.tracks.size())
                    .arg(info.title));
    detectSilence();
}

void RemoteTranscriber::detectSilence()
{
    const AudioTrack &track = m_request.tracks[m_trackIndex];
    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::finished, this, [this, process, track](int code, QProcess::ExitStatus status) {
        if (m_process != process)
            return;
        m_process = nullptr;
        process->deleteLater();
        if (!m_busy)
            return;
        if (m_cancelled) {
            complete(true);
            return;
        }
        QVector<QPair<qint64, qint64>> silences;
        if (code == 0 && status == QProcess::NormalExit) {
            silences = TranscriptionRemote::parseSilenceDetect(
                QString::fromLocal8Bit(process->readAllStandardError()));
        } else if (status != QProcess::NormalExit) {
            qWarning() << "RemoteTranscriber: silence detection was killed; using fixed chunks";
        }
        const qint64 limit = m_request.maxChunkMs > 0 ? m_request.maxChunkMs : 600000;
        m_chunks = TranscriptionRemote::planChunks(track.durationMs, silences, limit);
        if (m_chunks.isEmpty()) {
            m_error = tr("The \"%1\" audio track produced no uploadable audio").arg(
                AudioTracks::labelFor(track));
            complete(false);
            return;
        }
        encodeChunk();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_process != process)
            return;
        m_process = nullptr;
        process->deleteLater();
        if (!m_busy)
            return;
        m_error = tr("Encoding the audio for upload requires ffmpeg");
        complete(false);
    });
    // A damaged file must not hold the job open forever. The finished handler
    // falls back to fixed chunks on a non-zero exit.
    QTimer::singleShot(5 * 60 * 1000, this, [this, process] {
        if (m_process == process && process->state() != QProcess::NotRunning) {
            qWarning() << "RemoteTranscriber: silence detection timed out";
            process->kill();
        }
    });
    process->start(QStringLiteral("ffmpeg"),
                   {QStringLiteral("-v"), QStringLiteral("info"),
                    QStringLiteral("-nostats"),
                    QStringLiteral("-i"), m_request.filePath,
                    QStringLiteral("-map"),
                    QStringLiteral("0:a:%1").arg(track.audioIndex),
                    QStringLiteral("-vn"),
                    QStringLiteral("-af"),
                    QStringLiteral("silencedetect=noise=-35dB:d=0.6"),
                    QStringLiteral("-f"), QStringLiteral("null"),
                    QStringLiteral("-")});
}

void RemoteTranscriber::encodeChunk()
{
    if (!m_busy)
        return;
    if (m_cancelled) {
        complete(true);
        return;
    }
    if (m_chunkIndex >= m_chunks.size()) {
        nextTrack();
        return;
    }
    const AudioTrack &track = m_request.tracks[m_trackIndex];
    const TranscriptionRemote::Chunk chunk = m_chunks[m_chunkIndex];
    const qint64 durationMs = chunk.endMs - chunk.startMs;
    const QString output = currentChunkPath();
    m_retried = false;
    setProgress((qreal(m_trackIndex) + qreal(m_chunkIndex) / qreal(m_chunks.size()))
                    / qreal(m_request.tracks.size()),
                tr("Encoding chunk %1 of %2 for upload...")
                    .arg(m_chunkIndex + 1)
                    .arg(m_chunks.size()));
    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::finished, this,
            [this, process](int code, QProcess::ExitStatus status) {
                if (m_process != process)
                    return;
                m_process = nullptr;
                const QString diagnostic =
                    QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
                process->deleteLater();
                if (!m_busy)
                    return;
                if (m_cancelled) {
                    complete(true);
                    return;
                }
                const QFileInfo fi(currentChunkPath());
                if (code != 0 || status != QProcess::NormalExit || !fi.exists()
                    || fi.size() <= 0) {
                    m_error = tr("The audio chunk could not be encoded: %1")
                                  .arg(diagnostic.isEmpty() ? tr("ffmpeg failed")
                                                            : diagnostic);
                    complete(false);
                    return;
                }
                uploadChunk();
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_process != process)
            return;
        m_process = nullptr;
        process->deleteLater();
        if (!m_busy)
            return;
        m_error = tr("Encoding the audio for upload requires ffmpeg");
        complete(false);
    });
    QTimer::singleShot(3 * 60 * 1000, this, [this, process] {
        if (m_process == process && process->state() != QProcess::NotRunning) {
            qWarning() << "RemoteTranscriber: chunk encoding timed out";
            process->kill();
        }
    });
    process->start(QStringLiteral("ffmpeg"),
                   {QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-y"),
                    QStringLiteral("-ss"), QString::number(double(chunk.startMs) / 1000.0, 'f', 3),
                    QStringLiteral("-t"), QString::number(double(durationMs) / 1000.0, 'f', 3),
                    QStringLiteral("-i"), m_request.filePath,
                    QStringLiteral("-map"),
                    QStringLiteral("0:a:%1").arg(track.audioIndex),
                    QStringLiteral("-vn"),
                    QStringLiteral("-ac"), QStringLiteral("1"),
                    QStringLiteral("-ar"), QStringLiteral("16000"),
                    QStringLiteral("-c:a"), QStringLiteral("aac"),
                    QStringLiteral("-b:a"), QStringLiteral("48k"),
                    QStringLiteral("-f"), QStringLiteral("mp4"),
                    output});
}

void RemoteTranscriber::uploadChunk()
{
    if (!m_busy)
        return;
    if (m_cancelled) {
        complete(true);
        return;
    }
    if (m_chunkIndex >= m_chunks.size()) {
        nextTrack();
        return;
    }
    QFile file(currentChunkPath());
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0) {
        m_error = tr("The encoded audio chunk could not be read");
        complete(false);
        return;
    }
    const QByteArray audio = file.readAll();
    file.close();

    const TranscriptionRemote::Chunk chunk = m_chunks[m_chunkIndex];
    const QString track = m_request.tracks.size() > 1 ? currentTrackLabel() : QString();

    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant(QStringLiteral("form-data; name=\"file\"; filename=\"chunk-%1.m4a\"")
                                    .arg(m_chunkIndex)));
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant(QStringLiteral("audio/mp4")));
    filePart.setBody(audio);
    multi->append(filePart);

    auto addField = [multi](const QString &name, const QString &value) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant(QStringLiteral("form-data; name=\"%1\"").arg(name)));
        part.setBody(value.toUtf8());
        multi->append(part);
    };
    addField(QStringLiteral("model"), m_request.model.trimmed());
    const QString language = m_request.language.trimmed();
    if (!language.isEmpty() && language != QLatin1String("auto"))
        addField(QStringLiteral("language"), language);
    if (m_request.verboseJson)
        addField(QStringLiteral("response_format"), QStringLiteral("verbose_json"));

    QNetworkRequest request{QUrl(TranscriptionRemote::transcriptionUrl(m_request.baseUrl))};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QCoreApplication::applicationName() + QStringLiteral("/")
                          + QCoreApplication::applicationVersion()
                          + QStringLiteral(" (screenshot tool)"));
    if (!m_request.apiKey.trimmed().isEmpty())
        request.setRawHeader("Authorization", "Bearer " + m_request.apiKey.trimmed().toUtf8());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(180000);

    QNetworkReply *reply = nam()->post(request, multi);
    multi->setParent(reply);
    m_reply = reply;
    connect(reply, &QNetworkReply::uploadProgress, this, [this, reply](qint64 sent, qint64 total) {
        if (m_reply != reply || total <= 0 || !m_busy)
            return;
        const qreal chunkFraction = qBound<qreal>(0.0, qreal(sent) / qreal(total), 1.0);
        const qreal value = (qreal(m_trackIndex)
                             + (qreal(m_chunkIndex) + chunkFraction) / qreal(m_chunks.size()))
                            / qreal(m_request.tracks.size());
        setProgress(value,
                    tr("Uploading chunk %1 of %2 (%3%)")
                        .arg(m_chunkIndex + 1)
                        .arg(m_chunks.size())
                        .arg(int(chunkFraction * 100)));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, chunk, track] {
        if (m_reply != reply)
            return;
        m_reply = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QNetworkReply::NetworkError networkError = reply->error();
        const QString networkErrorText = reply->errorString();
        reply->deleteLater();
        if (!m_busy)
            return;
        if (m_cancelled) {
            complete(true);
            return;
        }
        const bool retryable = networkError != QNetworkReply::NoError || status == 429
                               || status >= 500 || status == 0;
        if (retryable && !m_retried) {
            m_retried = true;
            QTimer::singleShot(1500, this, [this] {
                if (m_busy && !m_cancelled)
                    uploadChunk();
            });
            return;
        }
        if (networkError != QNetworkReply::NoError && status == 0) {
            m_error = tr("Could not reach the transcription service: %1").arg(networkErrorText);
            complete(false);
            return;
        }
        if (status == 401 || status == 403) {
            const QString detail = TranscriptionRemote::errorFromBody(body, status);
            m_error = tr("Authentication failed (HTTP %1). Check the API key.").arg(status);
            if (detail != QStringLiteral("HTTP %1").arg(status) && !detail.isEmpty())
                m_error += QStringLiteral(" ") + detail;
            complete(false);
            return;
        }
        if (status == 413) {
            m_error = tr("The audio chunk is too large for this service (HTTP 413)");
            complete(false);
            return;
        }
        const TranscriptionRemote::ParsedResponse parsed =
            TranscriptionRemote::parseResponse(body, status, chunk.startMs,
                                               chunk.endMs - chunk.startMs, track);
        if (!parsed.error.isEmpty()) {
            m_error = tr("Remote transcription failed (HTTP %1): %2")
                          .arg(status)
                          .arg(parsed.error);
            complete(false);
            return;
        }
        m_uploadedMs += qMax<qint64>(0, chunk.endMs - chunk.startMs);
        if (!parsed.segments.isEmpty()) {
            for (const Transcript::Segment &segment : parsed.segments)
                m_segments.append(segment);
            if (m_language.isEmpty())
                m_language = parsed.language;
            if (!parsed.language.isEmpty() && m_trackIndex >= 0
                && m_trackIndex < m_trackInfos.size())
                m_trackInfos[m_trackIndex].language = parsed.language;
        }
        ++m_chunkIndex;
        const qreal value = (qreal(m_trackIndex)
                             + qreal(m_chunkIndex) / qreal(m_chunks.size()))
                            / qreal(m_request.tracks.size());
        setProgress(value, tr("Transcribed chunk %1 of %2")
                               .arg(std::min(m_chunkIndex, int(m_chunks.size())))
                               .arg(m_chunks.size()));
        if (m_chunkIndex >= m_chunks.size())
            nextTrack();
        else
            encodeChunk();
    });
}
