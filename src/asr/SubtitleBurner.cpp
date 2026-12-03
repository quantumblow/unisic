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
#include <QSet>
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

void SubtitleBurner::burn(const QString &recordingPath, const QString &track,
                          const QString &mode, const QString &sidecarPath,
                          const QString &trackA, const QString &trackB)
{
    if (working())
        return;
    if (m_previewDebounce)
        m_previewDebounce->stop();
    stopPreviewProcess();
    m_source.clear();
    m_outputPath.clear();
    m_subtitleFilter.clear();
    m_untranslatedLines = 0;
    m_unpairedLines = 0;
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
    m_selection = selectionFrom(track, mode, sidecarPath, trackA, trackB);
    m_forceSoftware = false;
    m_usedHardware = false;

    // One staged file for every source: an SRT for the source-only modes so
    // hand edits are honoured, or a two-style ASS for the bilingual and
    // two-track modes. The preview builds the same bytes through the same
    // function.
    PreparedSubtitles prepared;
    QString selectionError;
    if (!prepareSubtitles(m_source, m_selection, burnFontSize(), burnMarginV(), burnStyle(),
                          &prepared, &selectionError)) {
        fail(selectionError.isEmpty() ? tr("There is no transcript for this recording yet.")
                                      : selectionError);
        return;
    }

    // Stage a copy under a name this process controls: the filter graph then
    // never has to carry the user's folder name, and the burn cannot change
    // while ffmpeg is reading it.
    const QString staged = m_temp->filePath(prepared.stagedName);
    QFile stagedFile(staged);
    if (!stagedFile.open(QIODevice::WriteOnly)
        || stagedFile.write(prepared.bytes) != prepared.bytes.size()) {
        fail(tr("Could not write the subtitle file."));
        return;
    }
    stagedFile.close();
    // Relative to the process working directory, set when ffmpeg starts: the
    // filter graph then carries no folder name at all (see subtitleFilter()).
    m_subtitleFilter = prepared.filter;
    m_untranslatedLines = prepared.untranslatedLines;
    m_unpairedLines = prepared.unpairedLines;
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
    QString chain = evenCrop + QLatin1Char(',') + m_subtitleFilter;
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
    // ffmpeg resolves the staged "subs.srt"/"subs.ass" against this; the input and output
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
        const QString diagnostic =
            SubtitleBurn::diagnosticLine(QString::fromUtf8(process->readAllStandardError()));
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
        QString message = tr("Subtitles burned into %1")
                              .arg(QFileInfo(m_outputPath).fileName());
        if (m_untranslatedLines > 0) {
            message += QLatin1Char(' ')
                       + tr("Lines without a translation stay in the original.");
        }
        if (m_unpairedLines > 0)
            message += QLatin1Char(' ') + tr("Cues without a counterpart stay on one line.");
        setStatus(message);
        emit finished(m_outputPath, true, message);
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

SubtitleBurn::Selection SubtitleBurner::selectionFrom(const QString &track,
                                                        const QString &mode,
                                                        const QString &sidecarPath,
                                                        const QString &trackA,
                                                        const QString &trackB) const
{
    SubtitleBurn::Selection selection;
    selection.mode = SubtitleBurn::sourceModeFromId(mode);
    selection.track = track;
    // "All tracks" is the explicit request to ignore the viewer's filter and
    // burn every cue. srtTextFor() uses an empty track to choose the SRT file,
    // which is also where hand edits live.
    if (selection.mode == SubtitleBurn::SourceMode::AllTracks)
        selection.track.clear();
    selection.sidecarPath = sidecarPath;
    selection.trackA = trackA;
    selection.trackB = trackB;
    return selection;
}

bool SubtitleBurner::prepareSubtitles(const QString &source,
                                      const SubtitleBurn::Selection &selection,
                                      int fontSize, int marginV,
                                      const SubtitleBurn::Style &style,
                                      PreparedSubtitles *prepared, QString *error) const
{
    if (prepared)
        *prepared = PreparedSubtitles{};
    if (error)
        error->clear();
    if (!prepared)
        return false;

    const int size = qBound(8, fontSize, 96);
    const int margin = qBound(0, marginV, 400);

    if (selection.mode == SubtitleBurn::SourceMode::CurrentTrack
        || selection.mode == SubtitleBurn::SourceMode::AllTracks) {
        int firstCueMs = 1000;
        const QString srt = srtTextFor(source, selection.track, &firstCueMs, error);
        if (srt.trimmed().isEmpty())
            return false;
        prepared->bytes = srt.toUtf8();
        prepared->stagedName = QStringLiteral("subs.srt");
        prepared->filter = SubtitleBurn::stagedFilter(false, prepared->stagedName, size,
                                                      margin, style.sourceColor);
        prepared->firstCueMs = firstCueMs;
        return true;
    }

    // The two bilingual modes need the per-segment track labels and exact cue
    // timestamps, so they always read the internal JSON. The portable SRT is
    // still the file for the source-only modes, hand edits included.
    QFile json(Transcript::artifactPath(source, QStringLiteral("transcript.json")));
    Transcript::Document document;
    QString parseError;
    if (!json.open(QIODevice::ReadOnly)
        || !Transcript::fromJson(json.readAll(), &document, &parseError)) {
        if (error)
            *error = tr("There is no transcript for this recording yet.");
        return false;
    }
    if (document.segments.isEmpty()) {
        if (error)
            *error = tr("There is no transcript for this recording yet.");
        return false;
    }

    const bool translationFirst =
        m_settings && m_settings->subtitleTranslationFirst();
    QVector<Bilingual::DisplayRow> rows;
    QVector<Bilingual::AssEvent> events;
    bool includeTrackLabels = false;

    const bool translationOnly =
        selection.mode == SubtitleBurn::SourceMode::TranslationOnly;
    if (selection.mode == SubtitleBurn::SourceMode::Bilingual || translationOnly) {
        if (selection.sidecarPath.trimmed().isEmpty()) {
            if (error)
                *error = tr("Choose a translation language in the transcript first.");
            return false;
        }
        QFile sidecar(selection.sidecarPath);
        Bilingual::Document translation;
        if (!sidecar.open(QIODevice::ReadOnly)) {
            if (error) {
                *error = tr("The selected translation is no longer on disk. "
                            "Pick another language.");
            }
            return false;
        }
        if (!Bilingual::fromJson(sidecar.readAll(), &translation, &parseError)) {
            if (error) {
                *error = tr("The selected translation could not be read: %1")
                             .arg(parseError.isEmpty() ? tr("unknown error") : parseError);
            }
            return false;
        }

        // A bilingual or translation-only burn draws one track.
        // With "All tracks" in the viewer, two source tracks at the same
        // timestamp would produce two source events plus one translation event,
        // and libass would stack them on top of each other. The translation is
        // the one that names the track anyway, so the burn follows the viewer's
        // track when one is picked, else the sidecar's own track, else the
        // first track with cues.
        QSet<QString> trackNames;
        for (const Transcript::Segment &segment : document.segments) {
            if (!segment.track.trimmed().isEmpty())
                trackNames.insert(segment.track);
        }
        QString targetTrack = selection.track.trimmed();
        if (targetTrack.isEmpty() && !translation.track.trimmed().isEmpty()
            && trackNames.contains(translation.track.trimmed())) {
            targetTrack = translation.track.trimmed();
        }
        if (targetTrack.isEmpty() && !trackNames.isEmpty()) {
            for (const Transcript::Segment &segment : document.segments) {
                if (!segment.track.trimmed().isEmpty()) {
                    targetTrack = segment.track.trimmed();
                    break;
                }
            }
        }
        QVector<Transcript::Segment> sourceSegments;
        for (const Transcript::Segment &segment : document.segments) {
            if (!targetTrack.isEmpty() && segment.track != targetTrack)
                continue;
            sourceSegments.append(segment);
        }
        if (sourceSegments.isEmpty()) {
            if (error)
                *error = tr("No subtitles were found on the selected audio track.");
            return false;
        }
        rows = Bilingual::displayRows(sourceSegments, &translation);
        int translatedLines = 0;
        for (const Bilingual::DisplayRow &row : rows) {
            if (row.translated)
                ++translatedLines;
            else if (!row.source.trimmed().isEmpty())
                ++prepared->untranslatedLines;
        }
        if (translatedLines == 0) {
            if (error) {
                *error = tr("The selected translation does not match this recording's "
                            "subtitles. Pick another language.");
            }
            return false;
        }
        // One source track now, so no [Track] labels in the line.
        includeTrackLabels = false;
    } else {
        if (selection.trackA.trimmed().isEmpty() || selection.trackB.trimmed().isEmpty()) {
            if (error)
                *error = tr("This recording does not have two tracks with subtitles to pair.");
            return false;
        }
        if (selection.trackA == selection.trackB) {
            if (error)
                *error = tr("Choose two different tracks to pair.");
            return false;
        }
        QVector<Transcript::Segment> first;
        QVector<Transcript::Segment> second;
        for (const Transcript::Segment &segment : document.segments) {
            if (segment.track == selection.trackA)
                first.append(segment);
            else if (segment.track == selection.trackB)
                second.append(segment);
        }
        if (first.isEmpty() || second.isEmpty()) {
            if (error) {
                *error = tr("No subtitles were found on the selected audio track: %1")
                             .arg(first.isEmpty() ? selection.trackA : selection.trackB);
            }
            return false;
        }
        rows = Bilingual::pairTracks(first, second);
        for (const Bilingual::DisplayRow &row : rows) {
            if (row.source.trimmed().isEmpty() || row.translation.trimmed().isEmpty())
                ++prepared->unpairedLines;
        }
    }

    // Translation-only draws the translation line of each cue, with the same
    // fallback displayLines() gives the viewer (a failed cue stays the source).
    const Bilingual::ViewMode viewMode =
        translationOnly ? Bilingual::ViewMode::Translation : Bilingual::ViewMode::Both;
    events = Bilingual::assEvents(rows, viewMode, translationFirst, includeTrackLabels);
    if (events.isEmpty()) {
        if (error)
            *error = tr("There is no transcript for this recording yet.");
        return false;
    }
    if (translationOnly) {
        // ONE style for the whole copy. A cue that did not translate falls back
        // to the source text (displayLines' rule), but it must still be drawn
        // as the single subtitle line: left marked as the source it would take
        // the full-size white Source style in the UPPER margin, so a translated
        // copy would show a bigger white line floating above the accent ones.
        for (Bilingual::AssEvent &event : events) {
            for (Bilingual::DisplayLine &line : event.lines)
                line.isTranslation = true;
        }
    }
    // A single line has no order to apply, and toAss() places the Translation
    // style at the BOTTOM margin only when translationFirst is false. Passing
    // the setting through would float a one-line translation in the upper slot.
    prepared->bytes =
        SubtitleBurn::toAss(events, translationOnly ? false : translationFirst, size,
                            margin, style)
            .toUtf8();
    prepared->stagedName = QStringLiteral("subs.ass");
    prepared->filter =
        SubtitleBurn::stagedFilter(true, prepared->stagedName, size, margin, style.sourceColor);
    prepared->firstCueMs =
        int(qMax<qint64>(0, (events.first().startMs + events.first().endMs) / 2));
    return true;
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

SubtitleBurn::Style SubtitleBurner::burnStyle() const
{
    SubtitleBurn::Style style;
    if (!m_settings)
        return style;
    style.sourceColor = m_settings->subtitleSourceColor();
    style.translationColor = m_settings->subtitleTranslationColor();
    style.lineGapPercent =
        qBound(100, m_settings->subtitleLineGap(), 250);
    return style;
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

void SubtitleBurner::requestPreview(const QString &recordingPath, const QString &track,
                                    const QString &mode, const QString &sidecarPath,
                                    const QString &trackA, const QString &trackB)
{
    if (working())
        return;
    const QFileInfo info(recordingPath);
    if (!info.exists()) {
        setPreviewState(QStringLiteral("failed"), tr("The recording is no longer on disk."));
        return;
    }
    m_previewSource = info.absoluteFilePath();
    m_previewSelection = selectionFrom(track, mode, sidecarPath, trackA, trackB);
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
    PreparedSubtitles prepared;
    QString selectionError;
    if (!prepareSubtitles(m_previewSource, m_previewSelection, burnFontSize(),
                          burnMarginV(), burnStyle(), &prepared, &selectionError)) {
        setPreviewState(QStringLiteral("failed"),
                        selectionError.isEmpty()
                            ? tr("There is no transcript for this recording yet.")
                            : selectionError);
        return;
    }
    m_previewFirstCueMs = prepared.firstCueMs;
    QFile staged(m_previewTemp->filePath(prepared.stagedName));
    if (!staged.open(QIODevice::WriteOnly)
        || staged.write(prepared.bytes) != prepared.bytes.size()) {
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
                         + prepared.filter,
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
        const QString diagnostic =
            SubtitleBurn::diagnosticLine(QString::fromUtf8(process->readAllStandardError()));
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
