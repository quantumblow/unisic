#pragma once
#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <atomic>
#include <memory>

#include <qqmlregistration.h>

#include "asr/AudioTracks.h"
#include "asr/RemoteTranscriber.h"
#include "asr/TranscriptDocument.h"
#include "asr/TranscriptionRemote.h"

class Settings;
class WhisperModels;
struct TranscriptionJobResult;

// The transcription feature behind History's "Transcribe" action and the
// transcript window: probe the recording's audio tracks, run whisper.cpp off
// the GUI thread with real progress and cancellation, write the artifacts
// beside the recording, and serve the viewer.
//
// One job at a time. A second request while a job runs reopens the viewer on
// the running file instead of starting a competing decode (whisper holds one
// model context and a lecture decode is minutes long). Closing the window does
// NOT cancel the job: it keeps running, the History action reopens it, and
// Cancel is the explicit way out.
//
// Everything that needs a model checks it first: the local tier is a download,
// so a missing one names itself ("The Whisper Base model is not downloaded")
// with a Download button in the viewer, never a whisper decoder error.
class TranscriptionController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by AppContext")

    // "idle" | "probing" | "choose" | "working" | "done" | "failed" |
    // "nomodel" | "noaudio" | "nospeech" | "cancelled".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // "local" | "remote" | "auto" from Settings, so the viewer can word the
    // missing-model/download hint for the engine that will actually run.
    Q_PROPERTY(QString engineMode READ engineMode NOTIFY stateChanged)
    // The file the viewer is showing (or the running job's file).
    Q_PROPERTY(QString filePath READ filePath NOTIFY stateChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // Stable engine/model/language identifiers plus their display names.
    Q_PROPERTY(QString engine READ engine NOTIFY stateChanged)
    Q_PROPERTY(QString modelTier READ modelTier NOTIFY stateChanged)
    Q_PROPERTY(QString modelName READ modelName NOTIFY stateChanged)
    Q_PROPERTY(QString language READ language NOTIFY stateChanged)
    Q_PROPERTY(QString languageName READ languageName NOTIFY stateChanged)
    // Tracks the probe found: [{index, title, durationMs, durationText,
    // enabled, silent, segmentCount}]. `enabled` is only editable in "choose".
    Q_PROPERTY(QVariantList trackChoices READ trackChoices NOTIFY tracksChanged)
    // Distinct track labels for the filter row, in first-seen order.
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY segmentsChanged)
    Q_PROPERTY(QString trackFilter READ trackFilter WRITE setTrackFilter NOTIFY filterChanged)
    // [{startMs, endMs, time, text, track}] filtered by trackFilter.
    Q_PROPERTY(QVariantList segments READ segments NOTIFY segmentsChanged)
    Q_PROPERTY(int segmentCount READ segmentCount NOTIFY segmentsChanged)
    Q_PROPERTY(int totalSegmentCount READ totalSegmentCount NOTIFY segmentsChanged)
    Q_PROPERTY(bool working READ working NOTIFY stateChanged)
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressChanged)
    // The window is told to show/hide through this; it stays true across a
    // job that keeps running with the window closed.
    Q_PROPERTY(bool viewerOpen READ viewerOpen WRITE setViewerOpen NOTIFY viewerOpenChanged)
    Q_PROPERTY(bool canExport READ canExport NOTIFY segmentsChanged)
    // The filtered transcript in the plain-text shape, for Copy.
    Q_PROPERTY(QString plainText READ plainText NOTIFY segmentsChanged)
    // Audio time the last remote job POSTed ("h:mm:ss"), empty when the job
    // stayed local. Providers bill the audio they receive; Unisic shows the
    // amount and no price.
    Q_PROPERTY(QString uploadedAudioText READ uploadedAudioText NOTIFY stateChanged)
    // The model side, so the missing-model state can offer the download inline.
    Q_PROPERTY(bool modelReady READ modelReady NOTIFY modelStateChanged)
    Q_PROPERTY(bool downloadingModel READ downloadingModel NOTIFY modelStateChanged)
    Q_PROPERTY(qreal modelProgress READ modelProgress NOTIFY modelStateChanged)
    Q_PROPERTY(QString modelSizeText READ modelSizeText NOTIFY modelStateChanged)
    Q_PROPERTY(QString selectedModelName READ selectedModelName NOTIFY modelStateChanged)
    // One-line confirmation in the window (Copied, Saved ...), cleared after a
    // few seconds so QML needs no timer of its own.
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(bool statusIsError READ statusIsError NOTIFY statusTextChanged)
    // Bumped whenever a transcript file appears or is replaced, so a History
    // tile's "Transcribe"/"Open transcript" choice stays live after a job
    // finishes instead of keeping the binding it was created with.
    Q_PROPERTY(int transcriptRevision READ transcriptRevision NOTIFY transcriptRevisionChanged)
    // The OpenAI-compatible providers, for Settings' picker.
    Q_PROPERTY(QVariantList providers READ providers CONSTANT)
    // "" or the non-local host a remote upload is waiting for permission for.
    Q_PROPERTY(QString consentHost READ consentHost NOTIFY consentChanged)
    // The remote lane has an endpoint, a model and (when the provider needs
    // one) a key. Settings and the viewer use it to say what is missing.
    Q_PROPERTY(bool remoteConfigured READ remoteConfigured NOTIFY remoteStateChanged)

public:
    explicit TranscriptionController(Settings *settings, WhisperModels *models,
                                     QObject *parent = nullptr);
    ~TranscriptionController() override;

    // The History entry's Transcribe action is offered only for video
    // recordings: GIFs carry no audio by design. Pure, so a test pins it.
    static bool canTranscribeKind(const QString &kind);
    // "<stem>.transcript.json" beside the recording.
    static QString transcriptPath(const QString &filePath);
    // Where an export of `format` ("srt" | "vtt" | "txt") would land.
    static QString exportPath(const QString &filePath, const QString &format);

    QString state() const { return m_state; }
    QString engineMode() const;
    QVariantList providers() const;
    QString consentHost() const { return m_consentHost; }
    bool remoteConfigured() const;
    Q_INVOKABLE QString remoteConfigurationHint() const;
    Q_INVOKABLE bool isLocalTranscriptionEndpoint() const;
    QString filePath() const { return m_filePath; }
    QString fileName() const;
    QString error() const { return m_error; }
    QString engine() const { return m_document.engine; }
    QString modelTier() const { return m_document.model; }
    QString modelName() const;
    QString language() const { return m_document.language; }
    QString languageName() const;
    QVariantList trackChoices() const { return m_trackChoices; }
    QVariantList tracks() const;
    QString trackFilter() const { return m_trackFilter; }
    void setTrackFilter(const QString &track);
    QVariantList segments() const;
    int segmentCount() const;
    int totalSegmentCount() const { return m_document.segments.size(); }
    bool working() const { return m_state == QLatin1String("working"); }
    qreal progress() const { return m_progress; }
    QString progressText() const { return m_progressText; }
    bool viewerOpen() const { return m_viewerOpen; }
    void setViewerOpen(bool open);
    bool canExport() const { return !m_document.segments.isEmpty(); }
    QString plainText() const;
    QString uploadedAudioText() const;
    bool modelReady() const;
    bool downloadingModel() const;
    qreal modelProgress() const;
    QString modelSizeText() const;
    QString selectedModelName() const;
    QString statusText() const { return m_statusText; }
    bool statusIsError() const { return m_statusError; }
    int transcriptRevision() const { return m_transcriptRevision; }

    Q_INVOKABLE void start(const QString &filePath);
    // Same job without opening the viewer: used after a recording is saved.
    // A missing model/key or a consent question still opens the viewer, because
    // the user has to act on it.
    Q_INVOKABLE void startBackground(const QString &filePath);
    // Opens an existing <stem>.transcript.json without re-running whisper.
    Q_INVOKABLE void openTranscript(const QString &filePath);
    Q_INVOKABLE bool hasTranscript(const QString &filePath) const;
    Q_INVOKABLE void openViewer();
    Q_INVOKABLE void closeViewer();
    Q_INVOKABLE void setTrackEnabled(int index, bool enabled);
    // Starts the checked tracks of a "choose" job.
    Q_INVOKABLE void transcribeSelected();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void downloadModel();
    // Upload consent for the one non-local host (localhost never asks).
    Q_INVOKABLE void confirmUpload();
    Q_INVOKABLE void cancelUpload();
    Q_INVOKABLE void copyPlainText();
    Q_INVOKABLE void copySegment(int row);
    Q_INVOKABLE void exportTranscript(const QString &format);
    // The path-based form of export, used by the file dialog and the dev test.
    Q_INVOKABLE bool exportTranscriptTo(const QString &format, const QString &path);

signals:
    void stateChanged();
    void consentChanged();
    void remoteStateChanged();
    void tracksChanged();
    void segmentsChanged();
    void filterChanged();
    void viewerOpenChanged();
    void progressChanged();
    void modelStateChanged();
    void statusTextChanged();
    void transcriptRevisionChanged();
    void finished(const QString &filePath, bool ok, const QString &message);
    // Transient feedback for the main window's toast; the viewer has its own
    // status line, but Copy can also be pressed while the window is hidden.
    void toast(const QString &text, bool important);

private:
    void setState(const QString &state);
    void setError(const QString &error);
    void reset();
    void startInternal(const QString &filePath);
    void probe(const QString &filePath);
    void onProbed(const QByteArray &json);
    void beginJob(const QVector<AudioTrack> &tracks);
    void beginLocalJob(const QVector<AudioTrack> &tracks);
    void beginRemoteJob(const QVector<AudioTrack> &tracks);
    void runRemote(const QVector<AudioTrack> &tracks);
    void finishJob(const TranscriptionJobResult &result);
    void finishRemote(const QVector<Transcript::Segment> &segments,
                      const QVector<Transcript::TrackInfo> &tracks,
                      const QString &language, const QString &error, bool cancelled);
    void setProgress(qreal value, const QString &text);
    void setStatus(const QString &text, bool error = false);

    Settings *m_settings = nullptr;
    WhisperModels *m_models = nullptr;

    QString m_state = QStringLiteral("idle");
    QString m_filePath;
    QString m_error;
    QString m_progressText;
    QString m_trackFilter;
    QString m_consentHost;
    QVector<AudioTrack> m_pendingTracks;
    QString m_statusText;
    bool m_statusError = false;
    bool m_viewerOpen = false;
    bool m_background = false;
    bool m_pendingStart = false;
    qreal m_progress = 0;
    qint64 m_uploadedAudioMs = 0;
    int m_transcriptRevision = 0;

    QVector<AudioTrack> m_probedTracks;
    QVariantList m_trackChoices;
    Transcript::Document m_document;

    QPointer<QProcess> m_probeProcess;
    QTimer *m_probeTimer = nullptr;
    QTimer *m_statusTimer = nullptr;

    QFutureWatcher<TranscriptionJobResult> *m_watcher = nullptr;
    RemoteTranscriber *m_remote = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
    int m_jobSerial = 0;
};
