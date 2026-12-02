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
}

SubtitleBurner::~SubtitleBurner()
{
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

void SubtitleBurner::burn(const QString &recordingPath)
{
    if (working())
        return;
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

    // The SRT written by the transcription is the file to burn, hand edits
    // included. Without it the internal JSON is the source of truth, so a
    // transcript reopened from History still burns.
    QString srtText;
    QFile srt(SubtitleBurn::subtitlePathFor(m_source));
    if (srt.size() > 0 && srt.open(QIODevice::ReadOnly))
        srtText = QString::fromUtf8(srt.readAll());
    if (srtText.trimmed().isEmpty()) {
        QFile json(Transcript::artifactPath(m_source, QStringLiteral("transcript.json")));
        Transcript::Document document;
        QString parseError;
        if (json.open(QIODevice::ReadOnly))
            Transcript::fromJson(json.readAll(), &document, &parseError);
        if (!document.segments.isEmpty())
            srtText = Transcript::toSrt(document.segments);
    }
    if (srtText.trimmed().isEmpty()) {
        fail(tr("There is no transcript for this recording yet."));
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
    const int crf = UnisicVideo::crfFromPercent(m_settings ? m_settings->videoQualityPercent() : 50);

    QStringList args{QStringLiteral("-y"), QStringLiteral("-hide_banner"),
                     QStringLiteral("-nostats"), QStringLiteral("-loglevel"),
                     QStringLiteral("error"), QStringLiteral("-progress"),
                     QStringLiteral("pipe:1"), QStringLiteral("-i"), m_source};
    // yuv420p needs even dimensions (same rule the recorder enforces on its
    // crop): an imported MP4 can be odd-sized and the encoder aborts with
    // "width not divisible by 2". Crop at most one edge pixel.
    const QString evenCrop = QStringLiteral("crop=trunc(iw/2)*2:trunc(ih/2)*2");
    args << QStringLiteral("-vf")
         << evenCrop + QLatin1Char(',') + SubtitleBurn::subtitleFilter(m_stagedSrt);
    // Explicit maps keep every audio track of a separate-tracks recording;
    // ffmpeg's default stream selection would keep only the first one.
    args << QStringLiteral("-map") << QStringLiteral("0:v:0")
         << QStringLiteral("-map") << QStringLiteral("0:a?")
         << QStringLiteral("-c:a") << QStringLiteral("copy");
    if (webm) {
        args << QStringLiteral("-c:v") << QStringLiteral("libvpx-vp9")
             << QStringLiteral("-crf") << QString::number(crf)
             << QStringLiteral("-b:v") << QStringLiteral("0")
             << QStringLiteral("-deadline") << QStringLiteral("good")
             << QStringLiteral("-cpu-used") << QStringLiteral("4")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
             << QStringLiteral("-row-mt") << QStringLiteral("1");
    } else if (FfmpegUtil::encoderUsable(QStringLiteral("libx264"))) {
        args << QStringLiteral("-c:v") << QStringLiteral("libx264")
             << QStringLiteral("-preset") << QStringLiteral("veryfast")
             << QStringLiteral("-crf") << QString::number(crf)
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
             << QStringLiteral("-movflags") << QStringLiteral("+faststart");
    } else {
        // mpeg4 is compiled into every ffmpeg and always starts. It is not the
        // codec to prefer, but a listed-but-broken libopenh264 (measured: one
        // distro build cannot create an encoder at all) must not turn a
        // finished burn into a failure, and every player reads it.
        args << QStringLiteral("-c:v") << QStringLiteral("mpeg4")
             << QStringLiteral("-q:v") << QStringLiteral("4")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
             << QStringLiteral("-movflags") << QStringLiteral("+faststart");
    }
    args << m_outputPath;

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
