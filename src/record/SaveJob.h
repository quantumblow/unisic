#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QPair>
#include <QSize>
#include <QStringList>
#include <QVector>
#include <functional>

#include "GifRecorder.h" // Output, and the shared encoder/audio argument builders

class QProcess;

// One finished recording's save: the lossless intermediate (and, for a paused
// recording, its pause-excision pass) encoded into the shareable file.
//
// This runs on its own QObject and QProcess, so GifRecorder can go back to
// Idle and capture the NEXT recording while this one still encodes. The job
// owns both files: the input is removed when it ends (success or failure), the
// half-written output on failure, and both on abort().
//
// Everything it needs is captured in the Spec at hand-off time - settings the
// user changes while the job runs must not change the file it produces.
class SaveJob : public QObject
{
    Q_OBJECT
public:
    struct Spec {
        GifRecorder::Output output = GifRecorder::Mp4;
        QString input;
        QString outputPath;
        QStringList audioTitles;
        QString encoderChoice = QStringLiteral("auto"); // video/encoder setting
        bool hasAudio = false;
        bool hevc = false;
        // Fast save: the input is ALREADY the final codec (video and audio), so
        // the save is a remux; only a paused recording re-encodes once to cut
        // the paused spans. encoderId is the encoder fast save captured with.
        bool copyOnly = false;
        QString encoderId;
        int qualityPercent = 50;
        int gifQuality = 1;
        int fps = 30;
        QSize size;              // encoder-probe cache key
        qint64 videoMs = 0;      // timeline of `input` before pause excision
        QVector<QPair<qint64, qint64>> pauseSpansMs; // to excise first, if any
    };

    explicit SaveJob(const Spec &spec, QObject *parent = nullptr);
    ~SaveJob() override;

    void start();
    // Stop the running process and remove the input, the output and the GIF
    // palette. Safe to call from the destructor and more than once.
    void abort();
    QString outputPath() const { return m_spec.outputPath; }
    bool running() const { return m_active; }

signals:
    void progress(int percent, qint64 etaMs);
    void finished(const QString &path);
    void failed(const QString &message);
    // A non-fatal problem the save survived (HEVC unavailable, fell back to
    // H.264). Forwarded by the recorder to the app's toast.
    void warning(const QString &message);

private:
    qint64 effectiveMs() const;
    void runExcise();
    void resolveEncoderThenEncode();
    void runCopy();
    void runVideo(const QString &encoder);
    void runGifPass1();
    void runGifPass2(int quality);
    // Starts `process`'s job: wires `-progress` parsing over [phaseStart,
    // phaseStart+phaseDuration] of the whole save, and calls onDone(code,
    // stderr) once it exits. A FailedToStart is delivered as code -1.
    void runProcess(const QStringList &args, qint64 phaseStartMs, qint64 phaseDurationMs,
                    std::function<void(int, const QByteArray &)> onDone);
    void wireProgress(QProcess *process, qint64 phaseStartMs, qint64 phaseDurationMs);
    void finish(const QString &path);
    void fail(const QString &message);
    void removeInput();

    Spec m_spec;
    QString m_input; // becomes the .cut file after a pause excision
    QString m_palettePath;
    QProcess *m_process = nullptr;
    bool m_active = false;
    QElapsedTimer m_clock;
    QByteArray m_progressBuffer;
    qint64 m_progressDoneMs = 0;
    qint64 m_progressTotalMs = 0;
    int m_lastPercent = -1;
};
