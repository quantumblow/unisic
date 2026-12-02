#pragma once
#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <qqmlregistration.h>

#include <memory>

class QTemporaryDir;
class Settings;

// B5: burn the transcript's SRT into a copy of the recording.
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

    Q_INVOKABLE void burn(const QString &recordingPath);
    Q_INVOKABLE void cancel();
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

private:
    void setState(const QString &state);
    void setStatus(const QString &text);
    void setProgress(qreal value);
    void fail(const QString &message);
    void startBurn();
    void removeOutput();

    Settings *m_settings = nullptr;

    QString m_source;
    QString m_outputPath;
    QString m_stagedSrt;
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
};
