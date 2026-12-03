#pragma once
#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <qqmlregistration.h>

#include <memory>

#include "asr/SubtitleBurn.h"

class QTemporaryDir;
class QTimer;
class Settings;

// B5/BL3: burn the transcript's subtitles into a copy of the recording.
//
// Source-only modes stage the SRT; BL3's bilingual and two-track modes stage a
// generated two-style ASS. Both preview and the finished burn build that file
// through the same prepareSubtitles() call.
//
// The output is a NEW file beside the recording ("<stem>.subtitled.<ext>",
// numbered when one exists), so the recording itself is never touched and a
// failed or cancelled burn cannot damage it. Video is re-encoded once (the
// subtitles have to be rasterized into the frames), audio is stream-copied,
// and every audio track of a multi-track recording is kept.
//
// Whether this can run at all is a property of the ffmpeg on the machine, not
// of this build: the `subtitles` filter exists only when that ffmpeg was built
// with libass. The probe is cached for the process and runs on the FIRST read
// of supported(), which the viewer does only once a transcript is loaded (the
// QML bindings short-circuit on canExport), so nothing blocks startup. false is
// a normal, explainable state (an older Flatpak, a distro ffmpeg built without
// libass) - the UI shows the reason and offers the SRT export instead.
class SubtitleBurner : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by AppContext")

    Q_PROPERTY(bool supported READ supported NOTIFY availabilityChanged)
    // Why supported() is false, as one sentence for the viewer; empty when it
    // is true. Built per call, so it follows the UI language.
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY availabilityChanged)
    // "idle" | "working" | "done" | "failed". A cancel returns to "idle".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool working READ working NOTIFY stateChanged)
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString outputPath READ outputPath NOTIFY stateChanged)
    // The recording this job belongs to, so the viewer only shows a finished
    // burn for the transcript it is looking at.
    Q_PROPERTY(QString sourcePath READ sourcePath NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // The burn dialog's live preview (one frame at the first cue, rendered by
    // the same ffmpeg filter as the real burn). "idle" | "rendering" | "ready"
    // | "failed"; previewUrl changes on every render so QML reloads the image.
    Q_PROPERTY(QString previewUrl READ previewUrl NOTIFY previewChanged)
    Q_PROPERTY(QString previewState READ previewState NOTIFY previewChanged)
    Q_PROPERTY(QString previewError READ previewError NOTIFY previewChanged)

public:
    explicit SubtitleBurner(Settings *settings, QObject *parent = nullptr);
    ~SubtitleBurner() override;

    bool supported() const;
    QString unavailableReason() const;
    QString state() const { return m_state; }
    bool working() const { return m_state == QLatin1String("working"); }
    qreal progress() const { return m_progress; }
    QString statusText() const { return m_statusText; }
    QString outputPath() const { return m_outputPath; }
    QString sourcePath() const { return m_source; }
    QString error() const { return m_error; }
    QString previewUrl() const { return m_previewUrl; }
    QString previewState() const { return m_previewState; }
    QString previewError() const { return m_previewError; }

    // `track` empty burns the whole SRT (hand edits included); a track label
    // filters the transcript to that audio track's segments, so a multi-track
    // recording can burn just the track the viewer is showing.
    //
    // `mode` is the stable id of SubtitleBurn::SourceMode: "track" and "all"
    // burn an SRT, "bilingual" reads the selected translation sidecar into a
    // two-style ASS, and "pair" pairs trackA with trackB into the same ASS.
    // The extra arguments default to empty so the old two-argument calls keep
    // their source-only meaning.
    Q_INVOKABLE void burn(const QString &recordingPath, const QString &track = QString(),
                          const QString &mode = QStringLiteral("track"),
                          const QString &sidecarPath = QString(),
                          const QString &trackA = QString(),
                          const QString &trackB = QString());
    Q_INVOKABLE void cancel();
    // Render (debounced 250 ms) the frame at the first cue with the current
    // settings' font size and bottom margin. A newer request replaces a
    // running one; the burn dialog calls this on every slider move and on
    // every source-selection change.
    Q_INVOKABLE void requestPreview(const QString &recordingPath,
                                    const QString &track = QString(),
                                    const QString &mode = QStringLiteral("track"),
                                    const QString &sidecarPath = QString(),
                                    const QString &trackA = QString(),
                                    const QString &trackB = QString());
    Q_INVOKABLE void cancelPreview();
    // "<dir>/<stem>.srt" - what the viewer's "Open the SRT file" opens in the
    // desktop's text editor.
    Q_INVOKABLE QString subtitlePath(const QString &recordingPath) const;

signals:
    void availabilityChanged();
    void stateChanged();
    void progressChanged();
    void statusChanged();
    // ok=false with an empty message is a cancel: nothing to report.
    void finished(const QString &outputPath, bool ok, const QString &message);
    void previewChanged();

private:
    void setState(const QString &state);
    void setStatus(const QString &text);
    void setProgress(qreal value);
    void fail(const QString &message);
    void startBurn();
    void removeOutput();
    void renderPreview();
    void stopPreviewProcess();
    void setPreviewState(const QString &state, const QString &error = QString());
    // The staged subtitle text and the filter that renders it. Both the burn
    // and the preview go through this one function, so the ASS bytes and the
    // style settings cannot drift between them.
    struct PreparedSubtitles {
        QByteArray bytes;
        QString stagedName; // "subs.srt" or "subs.ass"
        QString filter;
        int firstCueMs = 1000;
        int untranslatedLines = 0;
        int unpairedLines = 0;
    };
    bool prepareSubtitles(const QString &source, const SubtitleBurn::Selection &selection,
                          int fontSize, int marginV, const SubtitleBurn::Style &style,
                          PreparedSubtitles *prepared, QString *error) const;
    // The SRT text to burn or preview, and the first cue's midpoint (for the
    // preview frame). A non-empty track filters the transcript JSON; empty
    // prefers the SRT file so hand edits are burned as written.
    QString srtTextFor(const QString &source, const QString &track, int *firstCueMs,
                       QString *error) const;
    QStringList videoEncoderArgs(bool *vaapi) const;
    int burnFontSize() const;
    int burnMarginV() const;
    SubtitleBurn::Style burnStyle() const;
    SubtitleBurn::Selection selectionFrom(const QString &track, const QString &mode,
                                          const QString &sidecarPath,
                                          const QString &trackA,
                                          const QString &trackB) const;

    Settings *m_settings = nullptr;

    QString m_source;
    SubtitleBurn::Selection m_selection;
    QString m_outputPath;
    QString m_subtitleFilter;
    int m_untranslatedLines = 0;
    int m_unpairedLines = 0;
    QString m_state = QStringLiteral("idle");
    QString m_statusText;
    QString m_error;
    qreal m_progress = 0;
    qint64 m_durationMs = 0;
    bool m_cancelled = false;
    QByteArray m_progressBuffer;

    QPointer<QProcess> m_probe;
    QPointer<QProcess> m_process;
    std::unique_ptr<QTemporaryDir> m_temp;

    // Hardware encode once, then software if the hardware attempt failed; the
    // probe already passed, but a driver can still reject this exact input.
    bool m_usedHardware = false;
    bool m_forceSoftware = false;

    QTimer *m_previewDebounce = nullptr;
    std::unique_ptr<QTemporaryDir> m_previewTemp;
    QPointer<QProcess> m_previewProcess;
    QString m_previewSource;
    SubtitleBurn::Selection m_previewSelection;
    QString m_previewUrl;
    QString m_previewState = QStringLiteral("idle");
    QString m_previewError;
    int m_previewCounter = 0;
    int m_previewFirstCueMs = 0;
};
