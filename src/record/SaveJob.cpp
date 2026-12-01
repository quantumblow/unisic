#include "SaveJob.h"

#include <QDebug>
#include <QFile>
#include <QFutureWatcher>
#include <QProcess>
#include <QtConcurrent>

#include "ConvertProgress.h"
#include "VideoQuality.h"
#include "media/FfmpegUtil.h"

namespace {

// Last non-empty stderr line, for the failure log. Same shape as the
// recorder's own helper; the job must not depend on a GifRecorder member.
QString ffmpegTail(const QByteArray &out)
{
    const QList<QByteArray> lines = out.split('\n');
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QByteArray line = it->trimmed();
        if (line.isEmpty())
            continue;
        const QString text = QString::fromUtf8(line);
        return text.size() > 300 ? text.left(300) + QStringLiteral("...") : text;
    }
    return {};
}

} // namespace

SaveJob::SaveJob(const Spec &spec, QObject *parent)
    : QObject(parent), m_spec(spec), m_input(spec.input)
{
}

SaveJob::~SaveJob()
{
    abort();
}

qint64 SaveJob::effectiveMs() const
{
    qint64 excised = 0;
    for (const auto &iv : m_spec.pauseSpansMs)
        excised += qMax<qint64>(0, iv.second - qMax<qint64>(0, iv.first));
    return qMax<qint64>(0, m_spec.videoMs - excised);
}

void SaveJob::start()
{
    if (m_active)
        return;
    m_active = true;
    m_clock.start();
    m_progressDoneMs = 0;
    m_progressTotalMs = effectiveMs();
    m_lastPercent = -1;
    if (m_spec.output == GifRecorder::Gif) {
        // True two-pass palette conversion over the same timeline.
        m_progressTotalMs *= 2;
        runGifPass1();
        return;
    }
    if (m_spec.copyOnly) {
        if (m_spec.pauseSpansMs.isEmpty()) {
            runCopy();
            return;
        }
        // The live file is already encoded: apply the cut in ONE re-encode
        // instead of the lossless excise pass (which would be a pointless extra
        // generation of an already lossy file).
        resolveEncoderThenEncode();
        return;
    }
    if (!m_spec.pauseSpansMs.isEmpty()) {
        // The excise pass and the final encode both run over the shortened
        // timeline, so two passes make the total.
        m_progressTotalMs *= 2;
        runExcise();
        return;
    }
    resolveEncoderThenEncode();
}

void SaveJob::abort()
{
    m_active = false;
    QStringList doomed;
    if (!m_input.isEmpty())
        doomed << m_input;
    if (!m_spec.outputPath.isEmpty())
        doomed << m_spec.outputPath;
    if (!m_palettePath.isEmpty())
        doomed << m_palettePath;
    FfmpegUtil::stopProcess(m_process, doomed);
    m_input.clear();
}

void SaveJob::removeInput()
{
    if (!m_input.isEmpty())
        QFile::remove(m_input);
    m_input.clear();
}

void SaveJob::finish(const QString &path)
{
    // `path` may be a reference to m_spec.outputPath (the call sites pass the
    // member), which is cleared below - keep the value before that.
    const QString saved = path;
    m_active = false;
    // The output is the USER'S file now. The recorder deletes this job on the
    // next event-loop pass, and ~SaveJob -> abort() removes whatever paths are
    // still set - so clear them here or every successful save would be deleted
    // the moment it finished. The input was already removed by the stage.
    m_spec.outputPath.clear();
    m_palettePath.clear();
    if (m_process) {
        m_process->disconnect(this);
        m_process = nullptr;
    }
    emit finished(saved);
}

void SaveJob::fail(const QString &message)
{
    if (!m_active)
        return;
    abort();
    emit failed(message);
}

void SaveJob::runExcise()
{
    const QString cut = m_input + QStringLiteral(".cut.mkv");
    QFile::remove(cut);
    const qint64 effective = effectiveMs();
    QStringList args =
        GifRecorder::pauseExciseArgs(m_input, cut, m_spec.pauseSpansMs, m_spec.hasAudio);
    // Progress goes before the output path; the public builder stays quiet for
    // the dev/smoke harness, which executes it as-is.
    args.insert(args.size() - 1, QStringLiteral("-progress"));
    args.insert(args.size() - 1, QStringLiteral("pipe:1"));
    runProcess(args, 0, effective, [this, cut, effective](int code, const QByteArray &err) {
        if (code != 0 || !QFile::exists(cut)) {
            qWarning() << "SaveJob: pause excision failed" << ffmpegTail(err);
            QFile::remove(cut);
            fail(GifRecorder::tr("Removing the paused sections failed"));
            return;
        }
        removeInput();
        m_input = cut;
        m_progressDoneMs = effective;
        resolveEncoderThenEncode();
    });
}

void SaveJob::resolveEncoderThenEncode()
{
    // A paused fast save re-encodes the same file it live-encoded: keep the same
    // encoder so the result matches what the capture was already producing.
    if (m_spec.copyOnly && !m_spec.encoderId.isEmpty()) {
        runVideo(m_spec.encoderId);
        return;
    }
    // Resolving "auto" probes hardware with a blocking QProcess (up to 8 s per
    // cold probe), so it runs on a pool thread; the job only touches the
    // settings snapshot it was handed at stop time.
    const QString choice = m_spec.encoderChoice;
    const GifRecorder::Output output = m_spec.output;
    const bool hevc = m_spec.hevc;
    const QString input = m_input;
    const QSize size = m_spec.size;
    const int crf = UnisicVideo::crfFromPercent(m_spec.qualityPercent);
    const qint64 durationMs = effectiveMs();
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        const QString encoder = watcher->result();
        watcher->deleteLater();
        if (!m_active)
            return; // aborted while the probe ran
        runVideo(encoder);
    });
    watcher->setFuture(
        QtConcurrent::run([choice, output, hevc, input, size, crf, durationMs]() -> QString {
            // An explicit choice is honoured as-is. An H.264 encoder id means
            // "this hardware", so an HEVC recording uses its HEVC sibling.
            if (choice != QLatin1String("auto")) {
                if (hevc
                    && (choice == QLatin1String("vaapi") || choice == QLatin1String("nvenc")
                        || choice == QLatin1String("qsv") || choice == QLatin1String("amf")
                        || choice == QLatin1String("mf")))
                    return QStringLiteral("hevc-") + choice;
                return choice;
            }
            QStringList candidates;
            if (output == GifRecorder::WebM) {
                // WebM carries only VP8/VP9/AV1; AV1 NVENC (RTX 40+) is the
                // only hardware escape (measured 5.0x vs libvpx's 1.4x).
                if (FfmpegUtil::hardwareEncoderWorks(QStringLiteral("av1-nvenc")))
                    candidates << QStringLiteral("av1-nvenc");
            } else {
                const QStringList hardware = hevc
                    ? QStringList{QStringLiteral("hevc-nvenc"), QStringLiteral("hevc-qsv"),
                                  QStringLiteral("hevc-amf"), QStringLiteral("hevc-mf"),
                                  QStringLiteral("hevc-vaapi")}
                    : QStringList{QStringLiteral("nvenc"), QStringLiteral("qsv"),
                                  QStringLiteral("amf"), QStringLiteral("mf"),
                                  QStringLiteral("vaapi")};
                for (const QString &id : hardware) {
                    if (FfmpegUtil::hardwareEncoderWorks(id))
                        candidates << id;
                }
            }
            candidates << QStringLiteral("software");
            return GifRecorder::fastestVideoEncoder(input, output, size, candidates, crf,
                                                    hevc, durationMs);
        }));
}

void SaveJob::runCopy()
{
    // Fast save: video and audio are already in their final codecs, so the save
    // is a stream copy into MP4. +faststart rewrites the file once (I/O only);
    // that is the whole "conversion" the user waits for at Stop.
    QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                     QStringLiteral("-progress"), QStringLiteral("pipe:1"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-i"), m_input,
                     QStringLiteral("-map"), QStringLiteral("0:v:0"),
                     QStringLiteral("-c:v"), QStringLiteral("copy")};
    if (m_spec.hevc)
        args << QStringLiteral("-tag:v") << QStringLiteral("hvc1");
    if (m_spec.hasAudio) {
        args << QStringLiteral("-map") << QStringLiteral("0:a?")
             << QStringLiteral("-c:a") << QStringLiteral("copy");
        // Matroska stream titles do not become MP4 handler names on a copy, so
        // re-assert both forms from the snapshot (same as finalAudioArgs).
        for (int i = 0; i < m_spec.audioTitles.size(); ++i) {
            const QString &title = m_spec.audioTitles.at(i);
            args << QStringLiteral("-metadata:s:a:%1").arg(i)
                 << QStringLiteral("title=%1").arg(title)
                 << QStringLiteral("-metadata:s:a:%1").arg(i)
                 << QStringLiteral("handler_name=%1").arg(title);
        }
    }
    args << QStringLiteral("-movflags") << QStringLiteral("+faststart")
         << m_spec.outputPath;
    runProcess(args, 0, effectiveMs(), [this](int code, const QByteArray &err) {
        if (code != 0) {
            qWarning() << "SaveJob: fast-save remux failed" << ffmpegTail(err);
            QFile::remove(m_spec.outputPath);
            fail(GifRecorder::tr("Video conversion failed"));
            return;
        }
        emit progress(100, 0);
        removeInput();
        finish(m_spec.outputPath);
    });
}

void SaveJob::runVideo(const QString &encoder)
{
    const int crf = UnisicVideo::crfFromPercent(m_spec.qualityPercent);
    const bool hevcRequested = m_spec.output != GifRecorder::WebM && m_spec.hevc;
    bool hevcOut = hevcRequested;
    QStringList encoderArgs =
        GifRecorder::videoEncoderArgs(m_spec.output, encoder, crf, hevcRequested);
    if (encoderArgs.isEmpty()) {
        // HEVC was asked for but nothing here can encode it. H.264 is the one
        // codec this build can always produce; keeping the recording beats
        // failing the save, and the warning says what happened.
        encoderArgs = GifRecorder::videoEncoderArgs(m_spec.output, QStringLiteral("software"),
                                                    crf, false);
        hevcOut = false;
        emit warning(GifRecorder::tr("HEVC encoding is unavailable here; saved as H.264"));
    }
    QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                     QStringLiteral("-progress"), QStringLiteral("pipe:1"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-i"), m_input};
    if (m_spec.copyOnly && !m_spec.pauseSpansMs.isEmpty()) {
        // The input is already in the final codec; cut the paused spans in the
        // one encode that has to happen anyway instead of a lossless pass first.
        args << QStringLiteral("-vf")
             << GifRecorder::pauseExciseVideoFilter(m_spec.pauseSpansMs);
        if (m_spec.hasAudio) {
            args << QStringLiteral("-af")
                 << GifRecorder::pauseExciseAudioFilter(m_spec.pauseSpansMs);
        }
    }
    args << encoderArgs;
    // faststart is an MP4 muxer option, so it cannot live in the shared encoder
    // arguments - the speed probe writes to the null muxer. hvc1 is the sample
    // entry tag Apple players and QuickTime need to accept HEVC.
    if (m_spec.output != GifRecorder::WebM) {
        if (hevcOut)
            args << QStringLiteral("-tag:v") << QStringLiteral("hvc1");
        args << QStringLiteral("-movflags") << QStringLiteral("+faststart");
    }
    if (m_spec.hasAudio) {
        args << QStringLiteral("-map") << QStringLiteral("0:v:0")
             << GifRecorder::finalAudioArgs(m_spec.output == GifRecorder::WebM,
                                            m_spec.audioTitles);
    }
    args << m_spec.outputPath;
    runProcess(args, m_progressDoneMs,
               qMax<qint64>(0, m_progressTotalMs - m_progressDoneMs),
               [this](int code, const QByteArray &err) {
        if (code != 0) {
            qWarning() << "SaveJob: video conversion failed" << ffmpegTail(err);
            QFile::remove(m_spec.outputPath);
            fail(GifRecorder::tr("Video conversion failed"));
            return;
        }
        emit progress(100, 0);
        removeInput();
        finish(m_spec.outputPath);
    });
}

void SaveJob::runGifPass1()
{
    const qint64 effective = effectiveMs();
    m_palettePath = m_input + QStringLiteral(".palette.png");
    QFile::remove(m_palettePath);
    const QString vf = QStringLiteral("fps=%1,%2")
                           .arg(m_spec.fps)
                           .arg(FfmpegUtil::gifPaletteGenFilter(m_spec.gifQuality));
    const QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                           QStringLiteral("-progress"), QStringLiteral("pipe:1"),
                           QStringLiteral("-loglevel"), QStringLiteral("error"),
                           QStringLiteral("-i"), m_input,
                           QStringLiteral("-vf"), vf, m_palettePath};
    runProcess(args, 0, effective, [this, effective](int code, const QByteArray &err) {
        if (code != 0) {
            qWarning() << "SaveJob: GIF palette pass failed" << ffmpegTail(err);
            QFile::remove(m_palettePath);
            fail(GifRecorder::tr("GIF conversion failed"));
            return;
        }
        m_progressDoneMs = effective;
        runGifPass2(m_spec.gifQuality);
    });
}

void SaveJob::runGifPass2(int quality)
{
    const qint64 effective = effectiveMs();
    const QString lavfi = QStringLiteral("fps=%1[x];[x][1:v]%2")
                              .arg(m_spec.fps)
                              .arg(FfmpegUtil::gifPaletteUseFilter(quality));
    const QStringList args{QStringLiteral("-y"), QStringLiteral("-nostats"),
                           QStringLiteral("-progress"), QStringLiteral("pipe:1"),
                           QStringLiteral("-loglevel"), QStringLiteral("error"),
                           QStringLiteral("-i"), m_input,
                           QStringLiteral("-i"), m_palettePath,
                           QStringLiteral("-lavfi"), lavfi, m_spec.outputPath};
    runProcess(args, m_progressDoneMs, effective,
               [this](int code, const QByteArray &err) {
        QFile::remove(m_palettePath);
        if (code != 0) {
            qWarning() << "SaveJob: GIF render failed" << ffmpegTail(err);
            QFile::remove(m_spec.outputPath);
            fail(GifRecorder::tr("GIF conversion failed"));
            return;
        }
        emit progress(100, 0);
        removeInput();
        finish(m_spec.outputPath);
    });
}

void SaveJob::runProcess(const QStringList &args, qint64 phaseStartMs,
                         qint64 phaseDurationMs,
                         std::function<void(int, const QByteArray &)> onDone)
{
    auto *process = new QProcess(this);
    m_process = process;
    // stdout carries `-progress`, stderr the errors; never merge them.
    process->setProcessChannelMode(QProcess::SeparateChannels);
    wireProgress(process, phaseStartMs, phaseDurationMs);
    connect(process, &QProcess::finished, this,
            [this, process, onDone](int code, QProcess::ExitStatus status) {
        if (m_process != process)
            return;
        const QByteArray err = process->readAllStandardError();
        m_process = nullptr;
        process->deleteLater();
        if (!m_active)
            return;
        onDone(status == QProcess::CrashExit ? -1 : code, err);
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process](QProcess::ProcessError error) {
        if (m_process != process || error != QProcess::FailedToStart)
            return;
        m_process = nullptr;
        process->deleteLater();
        fail(GifRecorder::tr("ffmpeg could not be started. Is it installed?"));
    });
    process->start(QStringLiteral("ffmpeg"), args);
}

void SaveJob::wireProgress(QProcess *process, qint64 phaseStartMs, qint64 phaseDurationMs)
{
    m_progressBuffer.clear();
    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process, phaseStartMs, phaseDurationMs] {
        if (m_process != process || m_progressTotalMs <= 0 || !m_active)
            return;
        m_progressBuffer += process->readAllStandardOutput();
        int newline = -1;
        while ((newline = m_progressBuffer.indexOf('\n')) >= 0) {
            const QByteArray line = m_progressBuffer.left(newline).trimmed();
            m_progressBuffer.remove(0, newline + 1);
            qint64 us = 0;
            if (!ConvertProgress::parseOutTimeUs(line, &us))
                continue;
            const int percent = ConvertProgress::percentAt(phaseStartMs, phaseDurationMs,
                                                           us, m_progressTotalMs);
            // Monotonic, whole percent only: a conversion emits at most 100
            // updates, and a later pass must not walk the bar backwards.
            if (percent <= m_lastPercent || percent >= 100)
                continue;
            m_lastPercent = percent;
            emit progress(percent, ConvertProgress::etaMs(m_clock.elapsed(), percent));
        }
    });
}
