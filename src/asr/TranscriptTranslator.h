#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <qqmlregistration.h>

#include "BilingualSubtitles.h"
#include "SubtitleParagraphs.h"
#include "TranscriptWriter.h"

class Settings;
class TranslationEngine;

// BL1: translate one transcript into a chosen language and write the sidecar
// and the two bilingual files beside the recording. It reads the source
// transcript and never rewrites it.
//
// The job is one request per numbered batch (40 lines, the same budget the OCR
// overlay uses), one retry per batch, and a failed batch is marked instead of
// discarding the whole job. Files are written only after every batch has been
// tried, so a cancel never leaves a half-translated sidecar. A batch failure
// still writes the lines that did translate and reports the 1-based ranges.
class TranscriptTranslator : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by AppContext")

    // "idle" | "working" | "done" | "failed" | "cancelled".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool working READ working NOTIFY stateChanged)
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(int chunkCount READ chunkCount NOTIFY progressChanged)
    Q_PROPERTY(int chunksDone READ chunksDone NOTIFY progressChanged)
    // A fatal problem (nothing was written) or the failed-line summary after a
    // partial job. They are separate so the dialog can colour a warning
    // differently from a failure.
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString warning READ warning NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    // The transcript's detected language, as a code and as its display name.
    Q_PROPERTY(QString sourceLanguage READ sourceLanguage NOTIFY stateChanged)
    Q_PROPERTY(QString sourceLanguageName READ sourceLanguageName NOTIFY stateChanged)
    Q_PROPERTY(QString target READ target NOTIFY stateChanged)
    // The recording the last/current job belongs to, so the dialog does not
    // show a result (or an Open button) for a different transcript.
    Q_PROPERTY(QString recordingPath READ recordingPath NOTIFY stateChanged)
    // Non-empty while a first send to this non-local host waits for consent.
    Q_PROPERTY(QString privacyHost READ privacyHost NOTIFY privacyChanged)
    Q_PROPERTY(QString sidecarPath READ sidecarPath NOTIFY stateChanged)
    Q_PROPERTY(QString bilingualSrtPath READ bilingualSrtPath NOTIFY stateChanged)
    Q_PROPERTY(QString bilingualVttPath READ bilingualVttPath NOTIFY stateChanged)
    // The translation-only pair written by the same job
    // ("<stem>.<tag>.translated.srt"/".vtt"), so the dialog can open either file
    // shape without another run.
    Q_PROPERTY(QString translatedSrtPath READ translatedSrtPath NOTIFY stateChanged)
    Q_PROPERTY(QString translatedVttPath READ translatedVttPath NOTIFY stateChanged)
    // Endpoint and model are set. The dialog disables Translate and explains
    // the setting when this is false.
    Q_PROPERTY(bool configured READ configured NOTIFY stateChanged)
    // Why Translate is unavailable, naming the missing built-in pack or the
    // endpoint that has to be set. Empty while the job can start.
    Q_PROPERTY(QString configurationHint READ configurationHint NOTIFY stateChanged)

public:
    explicit TranscriptTranslator(Settings *settings = nullptr, QObject *parent = nullptr);
    ~TranscriptTranslator() override;

    // The transcript-specific numbered prompt. Reusing the OCR screenshot
    // wording for a video transcript would be wrong, and the detected source
    // language is the one useful hint the ASR already produced.
    static QString numberedPrompt(const QString &target, const QString &sourceLanguage);
    // 0-based indices to the 1-based ranges a reader counts: {2,3,4,7} ->
    // "3-5, 8". Sorted input is not required.
    static QString failedRanges(const QVector<int> &segments);

    QString state() const { return m_state; }
    bool working() const { return m_state == QLatin1String("working"); }
    qreal progress() const { return m_progress; }
    int chunkCount() const { return m_chunkCount; }
    int chunksDone() const { return m_chunksDone; }
    QString error() const { return m_error; }
    QString warning() const { return m_warning; }
    QString statusText() const { return m_statusText; }
    QString sourceLanguage() const { return m_sourceLanguage; }
    QString sourceLanguageName() const;
    QString target() const { return m_target; }
    QString recordingPath() const { return m_recordingPath; }
    QString privacyHost() const { return m_privacyHost; }
    QString sidecarPath() const { return m_sidecarPath; }
    QString bilingualSrtPath() const { return m_srtPath; }
    QString bilingualVttPath() const { return m_vttPath; }
    QString translatedSrtPath() const { return m_translatedSrtPath; }
    QString translatedVttPath() const { return m_translatedVttPath; }
    bool configured() const;
    QString configurationHint() const;

    // Starts a job. Returns false when it could not start at all (not
    // configured, no transcript, a job already running); the reason is in
    // `error`. Returns true both for a started job and for one held at the
    // privacy gate, which `privacyHost` tells apart.
    Q_INVOKABLE bool translate(const QString &recordingPath, const QString &target,
                               const QString &track = QString());
    Q_INVOKABLE void cancel();
    // The first-send consent for a non-local host. Confirming writes the same
    // translation/privacyHost key the OCR Translate path uses, so one yes
    // covers both.
    Q_INVOKABLE void confirmPrivacy();
    Q_INVOKABLE void cancelPrivacy();
    // Drops a finished/failed result so opening the dialog for another
    // recording does not show the previous one's files. A running job or a
    // pending consent is never discarded this way.
    Q_INVOKABLE void clearResult();

signals:
    void stateChanged();
    void progressChanged();
    void privacyChanged();
    void finished(const QString &sidecar, bool ok, const QString &message);

private:
    // A text unit of the job: a whole cue, or a piece of an over-long cue.
    using Item = SubtitleParagraphs::Item;
    // One request: consecutive PARAGRAPHS (sentence units), not cues. A model
    // asked for one numbered line per cue reflows mid-sentence fragments; one
    // line per sentence is the unit it naturally produces.
    struct Chunk {
        QVector<int> paragraphs;
        bool retried = false;
    };

    void resetJob();
    void fail(const QString &message);
    void setState(const QString &state);
    void setStatus(const QString &text);
    void setProgress();
    bool holdForPrivacy();
    void startPreparedJob();
    void requestNextChunk();
    // The provider merged or dropped lines, so it cannot keep a batch this size
    // aligned. Re-plan the rest of the job at half the size (and everything
    // still queued at the newly learned limit) instead of throwing the batch
    // away: a smaller request is the one a small local model can follow.
    void splitChunk(const Chunk &chunk);
    void markChunkFailed(const QVector<int> &itemIndexes, const QString &reason);
    void finishJob();
    void finishWithFiles(const QVector<Bilingual::Segment> &segments);
    QString sourceTranscriptPath() const;
    QString lastFailureReason() const;

    Settings *m_settings = nullptr;
    TranslationEngine *m_engine = nullptr;

    QString m_state = QStringLiteral("idle");
    QString m_statusText;
    QString m_error;
    QString m_warning;
    QString m_target;
    QString m_sourceLanguage;
    QString m_privacyHost;

    QString m_recordingPath;
    QString m_sourceTranscript;
    QString m_sidecarPath;
    QString m_srtPath;
    QString m_vttPath;
    QString m_translatedSrtPath;
    QString m_translatedVttPath;
    QString m_track;

    QVector<Transcript::Segment> m_segments;
    QVector<Item> m_items;
    QVector<SubtitleParagraphs::Paragraph> m_paragraphs;
    QVector<QString> m_itemTranslations;
    QVector<Chunk> m_chunks;
    QVector<int> m_failedSegments;
    QString m_lastChunkError;
    bool m_sawEcho = false;

    qreal m_progress = 0;
    int m_chunkCount = 0;   // the initial plan, for chunkCount()
    int m_chunksDone = 0;   // completed requests (splits included)
    int m_itemsDone = 0;    // items in completed requests, the real progress
    int m_splitBudget = 0;  // extra requests a merging provider may cost us
    quint64 m_seq = 0;
};
