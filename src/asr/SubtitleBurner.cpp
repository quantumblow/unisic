#include "SubtitleBurner.h"

#include "asr/SubtitleBurn.h"
#include "asr/TranscriptDocument.h"
#include "asr/TranscriptWriter.h"
#include "media/FfmpegUtil.h"
#include "record/VideoQuality.h"
#include "Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

namespace {

struct FfmpegSupport {
    QString binary;
    bool subtitles = false;
};

// ffmpeg builds that this machine may have, most specific first. A Flatpak (or
// any prefix install) puts its own ffmpeg in front of the runtime's; the
// runtime copy can be the only one with libass, so it is probed instead of
// assumed to be the same binary.
QStringList candidateBinaries()
{
    QStringList out;
    const QString found = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!found.isEmpty())
        out << found;
    const QString system = QStringLiteral("/usr/bin/ffmpeg");
    if (QFileInfo::exists(system) && !out.contains(system))
        out << system;
    return out;
}

const FfmpegSupport &support()
{
    // One probe per process: starting ffmpeg and printing the filter table
    // takes tens of milliseconds, and the answer cannot change while this
    // process runs.
    static const FfmpegSupport probed = [] {
        FfmpegSupport best;
        for (const QString &binary : candidateBinaries()) {
            if (best.binary.isEmpty())
                best.binary = binary;
            QProcess process;
            process.start(binary, {QStringLiteral("-hide_banner"), QStringLiteral("-filters")});
            if (!process.waitForFinished(8000)) {
                process.kill();
                continue;
            }
            if (process.exitCode() != 0)
                continue;
            if (SubtitleBurn::listingHasSubtitles(QString::fromUtf8(process.readAllStandardOutput()))) {
                best.binary = binary;
                best.subtitles = true;
                break;
            }
        }
        return best;
    }();
    return probed;
}

QString lastLine(const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}

} // namespace

SubtitleBurner::SubtitleBurner(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    // Slider moves arrive per pixel; one frame render per 250 ms is plenty and
    // keeps a drag from queueing a dozen ffmpeg seeks.
    m_previewDebounce = new QTimer(this);
    m_previewDebounce->setSingleShot(true);
    m_previewDebounce->setInterval(250);
    connect(m_previewDebounce, &QTimer::timeout, this, &SubtitleBurner::renderPreview);
}

SubtitleBurner::~SubtitleBurner()
{
    if (m_previewDebounce)
        m_previewDebounce->stop();
    stopPreviewProcess();
    if (m_probe) {
        m_probe->disconnect(this);
        m_probe->kill();
        m_probe->waitForFinished(1000);
    }
    if (m_process) {
        m_process->disconnect(this);
        const bool unfinished = working();
        m_process->kill();
        m_process->waitForFinished(2000);
        // Quitting mid-burn must not leave the half-written copy beside the
        // recording. A finished one is the user's file and stays.
        if (unfinished)
            removeOutput();
    }
}

bool SubtitleBurner::supported() const
{
    return support().subtitles;
}

QString SubtitleBurner::unavailableReason() const
{
    if (supported())
        return {};
    return tr("The ffmpeg on this computer was built without libass, so subtitles "
              "cannot be burned into the video. Export the SRT instead - any player "
              "shows it beside the recording.");
}

void SubtitleBurner::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void SubtitleBurner::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit statusChanged();
}

void SubtitleBurner::setProgress(qreal value)
{
    value = qBound(0.0, value, 1.0);
    if (qFuzzyCompare(m_progress + 1.0, value + 1.0))
        return;
    m_progress = value;
    emit progressChanged();
}

void SubtitleBurner::removeOutput()
{
    if (!m_outputPath.isEmpty())
        QFile::remove(m_outputPath);
}

void SubtitleBurner::fail(const QString &message)
{
    m_temp.reset();
    m_error = message;
    setState(QStringLiteral("failed"));
    setStatus(message);
    emit finished(m_outputPath, false, message);
}

void SubtitleBurner::burn(const QString &recordingPath, const QString &track)
{
    if (working())
        return;
    if (m_previewDebounce)
        m_previewDebounce->stop();
    stopPreviewProcess();
    m_source.clear();
    m_outputPath.clear();
    m_stagedSrt.clear();
    m_error.clear();
    m_progress = 0;
    m_durationMs = 0;
    m_cancelled = false;
    m_progressBuffer.clear();
    setProgress(0);
    setStatus(QString());

    if (!supported()) {
        fail(unavailableReason());
        return;
    }
    const QFileInfo source(recordingPath);
    if (!source.isFile()) {
        fail(tr("The recording is no longer on disk."));
        return;
    }
    if (source.suffix().compare(QLatin1String("gif"), Qt::CaseInsensitive) == 0) {
        fail(tr("A GIF recording has no audio, so it has no transcript to burn."));
        return;
    }
    m_temp = std::make_unique<QTemporaryDir>();
    if (!m_temp->isValid()) {
        fail(tr("Could not create a temporary folder for the subtitle file."));
        return;
    }
    m_source = source.absoluteFilePath();
    m_track = track;
    m_forceSoftware = false;
    m_usedHardware = false;

    // The SRT written by the transcription is the file to burn, hand edits
    // included. A track filter needs the per-segment labels, so it reads the
    // JSON and writes an SRT for just that track. Without either the JSON is
    // the source of truth, so a transcript reopened from History still burns.
    QString selectionError;
    const QString srtText = srtTextFor(m_source, m_track, nullptr, &selectionError);
    if (srtText.trimmed().isEmpty()) {
        fail(selectionError.isEmpty() ? tr("There is no transcript for this recording yet.")
                                      : selectionError);
        return;
    }

    // Stage a copy under a name this process controls: the filter graph then
    // never has to carry the user's folder name, and the burn cannot change
    // while ffmpeg is reading it.
    const QString staged = m_temp->filePath(QStringLiteral("subs.srt"));
    QFile stagedFile(staged);
    if (!stagedFile.open(QIODevice::WriteOnly) || stagedFile.write(srtText.toUtf8()) < 0) {
        fail(tr("Could not write the subtitle file."));
        return;
    }
    stagedFile.close();
    // Relative to the process working directory, set when ffmpeg starts: the
    // filter graph then carries no folder name at all (see subtitleFilter()).
    m_stagedSrt = QStringLiteral("subs.srt");
    m_outputPath = SubtitleBurn::outputPathFor(m_source);

    setState(QStringLiteral("working"));
    setStatus(tr("Burning the subtitles into a copy of the video..."));

    // Duration only drives the progress bar; a failed probe starts the burn
    // anyway with an indeterminate bar rather than refusing the work.
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffprobe.isEmpty()) {
        startBurn();
        return;
    }
    auto *probe = new QProcess(this);
    m_probe = probe;
    connect(probe, &QProcess::finished, this, [this, probe](int code, QProcess::ExitStatus status) {
        if (m_probe != probe)
            return;
        m_probe = nullptr;
        probe->deleteLater();
        if (code == 0 && status == QProcess::NormalExit) {
            bool ok = false;
            const double seconds = QString::fromUtf8(probe->readAllStandardOutput())
                                       .trimmed().toDouble(&ok);
            if (ok && seconds > 0)
                m_durationMs = qint64(seconds * 1000.0);
        }
        if (!m_cancelled)
            startBurn();
    });
    connect(probe, &QProcess::errorOccurred, this, [this, probe](QProcess::ProcessError error) {
        if (m_probe != probe || error != QProcess::FailedToStart)
            return;
        m_probe = nullptr;
        probe->deleteLater();
        if (!m_cancelled)
            startBurn();
    });
    probe->start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                           QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
                           QStringLiteral("-of"), QStringLiteral("default=nw=1:nk=1"),
                           m_source});
}

void SubtitleBurner::startBurn()
{
    if (m_cancelled)
        return;
    const QString ffmpeg = support().binary;
    if (ffmpeg.isEmpty()) {
        fail(tr("ffmpeg is not available."));
        return;
    }
    const QString suffix = QFileInfo(m_source).suffix().toLower();
    const bool webm = suffix == QLatin1String("webm");

    // Pick the fastest usable encoder before building the argument list: VAAPI
    // needs its device option before -i and an hwupload tail on the filter
    // chain, the others take CPU frames directly.
    bool vaapi = false;
    QStringList encoderArgs;
    if (!webm)
        encoderArgs = videoEncoderArgs(&vaapi);
    m_usedHardware = vaapi || encoderArgs.contains(QStringLiteral("h264_nvenc"))
                     || encoderArgs.contains(QStringLiteral("h264_qsv"));

    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"),
                     QStringLiteral("-nostats"), QStringLiteral("-loglevel"),
                     QStringLiteral("error"), QStringLiteral("-progress"),
                     QStringLiteral("pipe:1")};
    if (vaapi)
        args << QStringLiteral("-vaapi_device") << QStringLiteral("/dev/dri/renderD128");
    args << QStringLiteral("-i") << m_source;
    // yuv420p needs even dimensions (same rule the recorder enforces on its
    // crop): an imported MP4 can be odd-sized and the encoder aborts with
    // "width not divisible by 2". Crop at most one edge pixel.
    const QString evenCrop = QStringLiteral("crop=trunc(iw/2)*2:trunc(ih/2)*2");
    QString chain = evenCrop + QLatin1Char(',')
                    + SubtitleBurn::subtitleFilter(m_stagedSrt, burnFontSize(), burnMarginV());
    if (vaapi)
        chain += QStringLiteral(",format=nv12,hwupload");
    args << QStringLiteral("-vf") << chain;
    // Explicit maps keep every audio track of a separate-tracks recording;
    // ffmpeg's default stream selection would keep only the first one.
    args << QStringLiteral("-map") << QStringLiteral("0:v:0")
         << QStringLiteral("-map") << QStringLiteral("0:a?")
         << QStringLiteral("-c:a") << QStringLiteral("copy");
    if (webm) {
        const int crf = UnisicVideo::crfFromPercent(m_settings ? m_settings->videoQualityPercent() : 50);
        args << QStringLiteral("-c:v") << QStringLiteral("libvpx-vp9")
             << QStringLiteral("-crf") << QString::number(crf)
             << QStringLiteral("-b:v") << QStringLiteral("0")
             << QStringLiteral("-deadline") << QStringLiteral("good")
             << QStringLiteral("-cpu-used") << QStringLiteral("4")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
             << QStringLiteral("-row-mt") << QStringLiteral("1");
    } else {
        args << encoderArgs;
    }
    args << m_outputPath;

    if (m_usedHardware)
        qInfo().noquote() << QStringLiteral("subtitle burn: hardware encoder")
                                 << (vaapi ? QStringLiteral("h264_vaapi") : encoderArgs.value(1));
    else
        qInfo().noquote() << QStringLiteral("subtitle burn: software encoder")
                                 << (encoderArgs.isEmpty() ? QStringLiteral("libvpx-vp9")
                                                           : encoderArgs.value(1));

    auto *process = new QProcess(this);
    m_process = process;
    // ffmpeg resolves the staged "subs.srt" against this; the input and output
    // paths are absolute, so the work itself is unaffected.
    process->setWorkingDirectory(m_temp->path());
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        if (m_process != process)
            return;
        m_progressBuffer += process->readAllStandardOutput();
        if (m_progressBuffer.size() > 65536)
            m_progressBuffer = m_progressBuffer.right(65536);
        const qint64 microseconds = SubtitleBurn::progressMicroseconds(m_progressBuffer);
        if (microseconds < 0)
            return;
        if (m_durationMs > 0)
            setProgress(qreal(microseconds) / 1000.0 / qreal(m_durationMs));
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        if (m_process != process)
            return;
        m_process = nullptr;
        const QString diagnostic = lastLine(QString::fromUtf8(process->readAllStandardError()));
        process->deleteLater();
        if (m_cancelled) {
            removeOutput();
            m_temp.reset();
            setProgress(0);
            setState(QStringLiteral("idle"));
            setStatus(tr("Burning cancelled."));
            emit finished(QString(), false, QString());
            return;
        }
        if (code != 0 || status != QProcess::NormalExit || QFileInfo(m_outputPath).size() <= 0) {
            removeOutput();
            // The probe said the hardware encoder works, but this exact input
            // can still be rejected (an unusual profile, a driver quirk).
            // Retry once in software instead of failing a burn libx264 would
            // have finished.
            if (m_usedHardware && !m_forceSoftware) {
                m_forceSoftware = true;
                m_usedHardware = false;
                setStatus(tr("Hardware encoding was refused, burning with the CPU instead..."));
                startBurn();
                return;
            }
            fail(tr("Burning the subtitles failed: %1")
                     .arg(diagnostic.isEmpty() ? tr("ffmpeg stopped without a message") : diagnostic));
            return;
        }
        m_temp.reset();
        setProgress(1.0);
        setState(QStringLiteral("done"));
        setStatus(tr("Subtitles burned into %1").arg(QFileInfo(m_outputPath).fileName()));
        emit finished(m_outputPath, true,
                      tr("Subtitles burned into %1").arg(QFileInfo(m_outputPath).fileName()));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (m_process != process || error != QProcess::FailedToStart)
            return;
        m_process = nullptr;
        process->deleteLater();
        removeOutput();
        fail(tr("ffmpeg could not be started."));
    });
    process->start(ffmpeg, args);
}

QString SubtitleBurner::srtTextFor(const QString &source, const QString &track,
                                    int *firstCueMs, QString *error) const
{
    if (firstCueMs)
        *firstCueMs = 1000;
    if (error)
        error->clear();

    QString srt;
    if (track.isEmpty()) {
        QFile srtFile(SubtitleBurn::subtitlePathFor(source));
        if (srtFile.size() > 0 && srtFile.open(QIODevice::ReadOnly)) {
            srt = QString::fromUtf8(srtFile.readAll());
            if (firstCueMs) {
                const int midpoint = SubtitleBurn::firstCueMidpointMs(srt);
                if (midpoint >= 0)
                    *firstCueMs = midpoint;
            }
        }
    }
    if (!srt.trimmed().isEmpty())
        return srt;

    QFile json(Transcript::artifactPath(source, QStringLiteral("transcript.json")));
    Transcript::Document document;
    QString parseError;
    if (!json.open(QIODevice::ReadOnly)
        || !Transcript::fromJson(json.readAll(), &document, &parseError)) {
        if (error)
            *error = tr("There is no transcript for this recording yet.");
        return {};
    }
    QVector<Transcript::Segment> segments;
    for (const Transcript::Segment &segment : document.segments)
        if (track.isEmpty() || segment.track == track)
            segments.append(segment);
    if (segments.isEmpty()) {
        if (error)
            *error = track.isEmpty()
                         ? tr("There is no transcript for this recording yet.")
                         : tr("No subtitles were found on the selected audio track.");
        return {};
    }
    if (firstCueMs)
        *firstCueMs = (segments.first().startMs + segments.first().endMs) / 2;
    return Transcript::toSrt(segments);
}

int SubtitleBurner::burnFontSize() const
{
    return m_settings ? qBound(8, m_settings->burnFontSize(), 96) : 18;
}

int SubtitleBurner::burnMarginV() const
{
    return m_settings ? qBound(0, m_settings->burnMarginV(), 400) : 30;
}

QStringList SubtitleBurner::videoEncoderArgs(bool *vaapi) const
{
    *vaapi = false;
    const int crf = UnisicVideo::crfFromPercent(m_settings ? m_settings->videoQualityPercent() : 50);
    if (!m_forceSoftware) {
        if (FfmpegUtil::hardwareEncoderWorks(QStringLiteral("nvenc")))
            return {QStringLiteral("-c:v"), QStringLiteral("h264_nvenc"),
                    QStringLiteral("-preset"), QStringLiteral("p4"),
                    QStringLiteral("-cq"), QString::number(crf),
                    QStringLiteral("-b:v"), QStringLiteral("0"),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    QStringLiteral("-movflags"), QStringLiteral("+faststart")};
        if (FfmpegUtil::hardwareEncoderWorks(QStringLiteral("vaapi"))) {
            *vaapi = true;
            return {QStringLiteral("-c:v"), QStringLiteral("h264_vaapi"),
                    QStringLiteral("-qp"), QString::number(crf),
                    QStringLiteral("-movflags"), QStringLiteral("+faststart")};
        }
        if (FfmpegUtil::hardwareEncoderWorks(QStringLiteral("qsv")))
            return {QStringLiteral("-c:v"), QStringLiteral("h264_qsv"),
                    QStringLiteral("-global_quality"), QString::number(crf),
                    QStringLiteral("-pix_fmt"), QStringLiteral("nv12"),
                    QStringLiteral("-movflags"), QStringLiteral("+faststart")};
    }
    if (FfmpegUtil::encoderUsable(QStringLiteral("libx264")))
        return {QStringLiteral("-c:v"), QStringLiteral("libx264"),
                QStringLiteral("-preset"), QStringLiteral("veryfast"),
                QStringLiteral("-crf"), QString::number(crf),
                QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                QStringLiteral("-movflags"), QStringLiteral("+faststart")};
    // mpeg4 is compiled into every ffmpeg and always starts. It is not the
    // codec to prefer, but a listed-but-broken libopenh264 must not turn a
    // finished burn into a failure, and every player reads it.
    return {QStringLiteral("-c:v"), QStringLiteral("mpeg4"),
            QStringLiteral("-q:v"), QStringLiteral("4"),
            QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
            QStringLiteral("-movflags"), QStringLiteral("+faststart")};
}

void SubtitleBurner::setPreviewState(const QString &state, const QString &error)
{
    if (m_previewState == state && m_previewError == error)
        return;
    m_previewState = state;
    m_previewError = error;
    emit previewChanged();
}

void SubtitleBurner::stopPreviewProcess()
{
    if (!m_previewProcess)
        return;
    m_previewProcess->disconnect(this);
    m_previewProcess->kill();
    m_previewProcess->waitForFinished(1000);
    m_previewProcess->deleteLater();
    m_previewProcess = nullptr;
}

void SubtitleBurner::requestPreview(const QString &recordingPath, const QString &track)
{
    if (working())
        return;
    const QFileInfo info(recordingPath);
    if (!info.exists()) {
        setPreviewState(QStringLiteral("failed"), tr("The recording is no longer on disk."));
        return;
    }
    m_previewSource = info.absoluteFilePath();
    m_previewTrack = track;
    m_previewFirstCueMs = 0;
    if (m_previewDebounce) {
        m_previewDebounce->start();
        return;
    }
    renderPreview();
}

void SubtitleBurner::cancelPreview()
{
    if (m_previewDebounce)
        m_previewDebounce->stop();
    stopPreviewProcess();
    setPreviewState(QStringLiteral("idle"));
}

void SubtitleBurner::renderPreview()
{
    stopPreviewProcess();
    if (!supported()) {
        setPreviewState(QStringLiteral("failed"), unavailableReason());
        return;
    }
    if (!m_previewTemp || !m_previewTemp->isValid()) {
        m_previewTemp = std::make_unique<QTemporaryDir>();
        if (!m_previewTemp->isValid()) {
            setPreviewState(QStringLiteral("failed"),
                            tr("Could not create a temporary folder for the preview."));
            return;
        }
    }
    QString selectionError;
    const QString srtText = srtTextFor(m_previewSource, m_previewTrack,
                                       &m_previewFirstCueMs, &selectionError);
    if (srtText.trimmed().isEmpty()) {
        setPreviewState(QStringLiteral("failed"),
                        selectionError.isEmpty()
                            ? tr("There is no transcript for this recording yet.")
                            : selectionError);
        return;
    }
    QFile staged(m_previewTemp->filePath(QStringLiteral("preview.srt")));
    if (!staged.open(QIODevice::WriteOnly) || staged.write(srtText.toUtf8()) < 0) {
        setPreviewState(QStringLiteral("failed"), tr("Could not write the subtitle file."));
        return;
    }
    staged.close();
    const QString out = m_previewTemp->filePath(
        QStringLiteral("preview-%1.png").arg(++m_previewCounter));
    if (QFile::exists(out))
        QFile::remove(out);

    // Seek before the input and keep the original timestamps: the subtitles
    // filter matches by timestamp, so a seek that restarts the clock would
    // preview a frame with no text. Even dimensions keep the crop filter and
    // the subtitle layout identical to the real burn.
    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"),
                     QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-ss"),
                     QString::number(qMax(0, m_previewFirstCueMs) / 1000.0, 'f', 3),
                     QStringLiteral("-copyts"),
                     QStringLiteral("-i"), m_previewSource,
                     QStringLiteral("-vf"),
                     QStringLiteral("crop=trunc(iw/2)*2:trunc(ih/2)*2,")
                         + SubtitleBurn::subtitleFilter(QStringLiteral("preview.srt"),
                                                        burnFontSize(), burnMarginV()),
                     QStringLiteral("-frames:v"), QStringLiteral("1"),
                     QStringLiteral("-an"), QStringLiteral("-f"), QStringLiteral("image2"),
                     QStringLiteral("-vcodec"), QStringLiteral("png"), out};
    auto *process = new QProcess(this);
    m_previewProcess = process;
    process->setWorkingDirectory(m_previewTemp->path());
    connect(process, &QProcess::finished, this,
            [this, process, out](int code, QProcess::ExitStatus status) {
        if (m_previewProcess != process)
            return;
        m_previewProcess = nullptr;
        const QString diagnostic = lastLine(QString::fromUtf8(process->readAllStandardError()));
        process->deleteLater();
        if (code == 0 && status == QProcess::NormalExit && QFileInfo(out).size() > 0) {
            m_previewUrl = QUrl::fromLocalFile(out).toString();
            setPreviewState(QStringLiteral("ready"));
        } else {
            setPreviewState(QStringLiteral("failed"),
                            diagnostic.isEmpty() ? tr("The preview could not be rendered.")
                                                 : diagnostic);
        }
    });
    connect(process, &QProcess::errorOccurred, this,
            [this, process](QProcess::ProcessError error) {
        if (m_previewProcess != process || error != QProcess::FailedToStart)
            return;
        m_previewProcess = nullptr;
        process->deleteLater();
        setPreviewState(QStringLiteral("failed"), tr("ffmpeg could not be started."));
    });
    setPreviewState(QStringLiteral("rendering"));
    process->start(support().binary, args);
}

QString SubtitleBurner::subtitlePath(const QString &recordingPath) const
{
    return SubtitleBurn::subtitlePathFor(recordingPath);
}

void SubtitleBurner::cancel()
{
    if (!working())
        return;
    m_cancelled = true;
    if (m_probe) {
        m_probe->disconnect(this);
        m_probe->kill();
        m_probe->deleteLater();
        m_probe = nullptr;
    }
    if (m_process) {
        m_process->kill(); // the finished handler removes the partial file
        return;
    }
    m_temp.reset();
    removeOutput();
    setProgress(0);
    setState(QStringLiteral("idle"));
    setStatus(tr("Burning cancelled."));
    emit finished(QString(), false, QString());
}
