#pragma once

#include <QObject>
#include <QPointer>
#include <QVector>

#include <memory>

#include "AudioTracks.h"
#include "TranscriptionRemote.h"
#include "TranscriptDocument.h"

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTemporaryDir;

// The OpenAI-compatible remote lane, one job at a time. It plans silence-aware
// chunks with ffmpeg, encodes each as 16 kHz mono AAC, uploads it as multipart
// `file` + `model` (+ `language` / `response_format=verbose_json`), and maps
// the answer back onto millisecond segments. Everything runs asynchronously on
// the GUI thread's event loop: no blocking ffmpeg, no worker thread for the
// network.
//
// A chunk that answers with only `{text}` (SiliconFlow) is placed at that
// chunk's own start/end; a verbose answer keeps its segment times. Completed
// chunks are kept when a later one fails, so a partial transcript is still
// written instead of thrown away.
class RemoteTranscriber : public QObject
{
    Q_OBJECT

public:
    struct Request {
        QString filePath;
        QVector<AudioTrack> tracks;
        QString baseUrl;
        QString model;
        QString apiKey;
        QString language;      // "auto" or a provider language code
        bool verboseJson = true;
        qint64 maxChunkMs = 600000; // 10 minutes
    };

    explicit RemoteTranscriber(QObject *parent = nullptr);
    ~RemoteTranscriber() override;

    void start(const Request &request);
    void cancel();
    bool busy() const { return m_busy; }
    // Audio-time actually POSTed by the current/last job. Providers bill the
    // audio they receive, so this is the number the viewer reports (no price:
    // a hardcoded per-minute rate would rot, and every account differs).
    qint64 uploadedMs() const { return m_uploadedMs; }

signals:
    void progress(qreal value, const QString &text);
    void finished(const QVector<Transcript::Segment> &segments,
                  const QVector<Transcript::TrackInfo> &tracks,
                  const QString &language, const QString &error, bool cancelled);

private:
    void nextTrack();
    void detectSilence();
    void onSilenceFinished();
    void encodeChunk();
    void onEncodeFinished();
    void uploadChunk();
    void onUploadFinished();
    void complete(bool cancelled);
    void cleanup();
    void setProgress(qreal value, const QString &text);
    QString currentTrackLabel() const;
    QString currentChunkPath() const;
    QNetworkAccessManager *nam();

    Request m_request;
    int m_trackIndex = -1;
    int m_chunkIndex = 0;
    QVector<TranscriptionRemote::Chunk> m_chunks;
    QVector<Transcript::Segment> m_segments;
    QVector<Transcript::TrackInfo> m_trackInfos;
    QString m_language;
    QString m_error;
    bool m_busy = false;
    bool m_cancelled = false;
    bool m_retried = false;
    qint64 m_uploadedMs = 0;
    std::unique_ptr<QTemporaryDir> m_temp;
    QPointer<QProcess> m_process;
    QPointer<QNetworkReply> m_reply;
    QNetworkAccessManager *m_nam = nullptr;
};
