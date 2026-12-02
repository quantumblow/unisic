#include "TranscriptionController.h"

#include "AudioExtractor.h"
#include "AudioLevel.h"
#include "WhisperAsr.h"
#include "WhisperModels.h"
#include "Settings.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QtConcurrent>

#include <algorithm>
#include <atomic>

namespace {

QString displayTime(qint64 ms)
{
    return Transcript::timestamp(ms, QLatin1Char(':')).left(8);
}

bool writeTextFile(const QString &path, const QString &text, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("%1: %2").arg(path, file.errorString());
        return false;
    }
    const QByteArray bytes = text.toUtf8();
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        *error = QStringLiteral("%1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

QString languageNameOf(const QString &code)
{
    if (code.isEmpty())
        return {};
    const QLocale::Language language = QLocale::codeToLanguage(code);
    const QString name = QLocale::languageToString(language);
    if (name.isEmpty() || name == QLatin1String("Unknown"))
        return code.toUpper();
    return name;
}

} // namespace

// The worker's whole result; kept out of the header because only this TU needs
// it (the header stores a QFutureWatcher over this type by pointer).
struct TranscriptionJobResult {
    Transcript::Document document;
    QString error;
    bool cancelled = false;
};

TranscriptionController::TranscriptionController(Settings *settings, WhisperModels *models,
                                                 QObject *parent)
    : QObject(parent), m_settings(settings), m_models(models)
{
    m_probeTimer = new QTimer(this);
    m_probeTimer->setSingleShot(true);
    m_probeTimer->setInterval(20 * 1000);
    connect(m_probeTimer, &QTimer::timeout, this, [this] {
        if (m_probeProcess) {
            m_probeProcess->kill();
            m_probeProcess->deleteLater();
            m_probeProcess = nullptr;
        }
        setError(tr("ffprobe did not answer, so the audio tracks could not be read"));
        setState(QStringLiteral("failed"));
    });

    m_statusTimer = new QTimer(this);
    m_statusTimer->setSingleShot(true);
    m_statusTimer->setInterval(4000);
    connect(m_statusTimer, &QTimer::timeout, this, [this] {
        m_statusText.clear();
        emit statusTextChanged();
    });

    if (m_models) {
        // The viewer offers the download inline; when it finishes, the job the
        // user asked for starts rather than making them press Transcribe again.
        connect(m_models, &WhisperModels::downloadFinished, this,
                [this](const QString &tier, bool ok, const QString &error) {
                    emit modelStateChanged();
                    if (!ok) {
                        if (m_state == QLatin1String("nomodel"))
                            setError(error);
                        return;
                    }
                    if (m_pendingStart && m_state == QLatin1String("nomodel")
                        && tier == m_models->tier()) {
                        m_pendingStart = false;
                        start(m_filePath);
                    }
                });
        connect(m_models, &WhisperModels::stateChanged, this,
                [this] { emit modelStateChanged(); });
    }
    if (m_settings) {
        connect(m_settings, &Settings::transcriptionTierChanged, this, [this] {
            emit modelStateChanged();
            if (m_state == QLatin1String("nomodel"))
                setError(QString());
            emit stateChanged();
        });
    }
}

TranscriptionController::~TranscriptionController()
{
    // The worker holds `this` for its queued progress reports, so it must not
    // outlive the object. Cancel first (whisper polls the abort callback between
    // decode steps and ffmpeg is killed by AudioExtract) and wait for the future
    // before the QObject goes away; at most a model hash read is left.
    if (m_cancelFlag)
        m_cancelFlag->store(true);
    if (m_probeProcess) {
        m_probeProcess->kill();
        m_probeProcess->waitForFinished(2000);
    }
    if (m_watcher && m_watcher->isRunning())
        m_watcher->waitForFinished();
}

bool TranscriptionController::canTranscribeKind(const QString &kind)
{
    return kind == QLatin1String("video");
}

QString TranscriptionController::transcriptPath(const QString &filePath)
{
    return Transcript::artifactPath(filePath, QStringLiteral("transcript.json"));
}

QString TranscriptionController::exportPath(const QString &filePath, const QString &format)
{
    return Transcript::artifactPath(filePath, format);
}

QString TranscriptionController::fileName() const
{
    return m_filePath.isEmpty() ? QString() : QFileInfo(m_filePath).fileName();
}

QString TranscriptionController::modelName() const
{
    if (!m_models)
        return m_document.model;
    const QString tier = m_document.model.isEmpty() ? m_models->tier() : m_document.model;
    return WhisperModels::tierName(tier);
}

QString TranscriptionController::selectedModelName() const
{
    return m_models ? WhisperModels::tierName(m_models->tier()) : QString();
}

QString TranscriptionController::languageName() const
{
    return languageNameOf(m_document.language);
}

QVariantList TranscriptionController::segments() const
{
    QVariantList out;
    for (const Transcript::Segment &segment : m_document.segments) {
        if (!m_trackFilter.isEmpty() && segment.track != m_trackFilter)
            continue;
        QVariantMap entry;
        entry.insert(QStringLiteral("startMs"), segment.startMs);
        entry.insert(QStringLiteral("endMs"), segment.endMs);
        entry.insert(QStringLiteral("time"), displayTime(segment.startMs));
        entry.insert(QStringLiteral("text"), segment.text);
        entry.insert(QStringLiteral("track"), segment.track);
        out.append(entry);
    }
    return out;
}

int TranscriptionController::segmentCount() const
{
    if (m_trackFilter.isEmpty())
        return m_document.segments.size();
    int count = 0;
    for (const Transcript::Segment &segment : m_document.segments)
        if (segment.track == m_trackFilter)
            ++count;
    return count;
}

QVariantList TranscriptionController::tracks() const
{
    QVariantList out;
    for (const Transcript::TrackInfo &track : m_document.tracks) {
        if (track.title.isEmpty())
            continue;
        int count = 0;
        for (const Transcript::Segment &segment : m_document.segments)
            if (segment.track.isEmpty() || segment.track == track.title)
                ++count;
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), track.title);
        entry.insert(QStringLiteral("title"), track.title);
        entry.insert(QStringLiteral("language"), track.language);
        entry.insert(QStringLiteral("languageName"), languageNameOf(track.language));
        entry.insert(QStringLiteral("segmentCount"), count);
        entry.insert(QStringLiteral("silent"), count == 0 && !m_document.segments.isEmpty());
        out.append(entry);
    }
    return out;
}

void TranscriptionController::setTrackFilter(const QString &track)
{
    if (m_trackFilter == track)
        return;
    m_trackFilter = track;
    emit filterChanged();
    emit segmentsChanged();
}

QString TranscriptionController::plainText() const
{
    QVector<Transcript::Segment> filtered;
    for (const Transcript::Segment &segment : m_document.segments) {
        if (!m_trackFilter.isEmpty() && segment.track != m_trackFilter)
            continue;
        filtered.append(segment);
    }
    return Transcript::toPlainText(filtered).trimmed();
}

bool TranscriptionController::modelReady() const
{
    return m_models && m_models->ready();
}

bool TranscriptionController::downloadingModel() const
{
    return m_models && m_models->downloading();
}

qreal TranscriptionController::modelProgress() const
{
    return m_models ? m_models->progress() : 0;
}

QString TranscriptionController::modelSizeText() const
{
    return m_models ? m_models->selectedSizeText() : QString();
}

void TranscriptionController::setViewerOpen(bool open)
{
    if (m_viewerOpen == open)
        return;
    m_viewerOpen = open;
    emit viewerOpenChanged();
}

void TranscriptionController::openViewer()
{
    setViewerOpen(true);
}

void TranscriptionController::closeViewer()
{
    setViewerOpen(false);
}

void TranscriptionController::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void TranscriptionController::setError(const QString &error)
{
    if (m_error == error)
        return;
    m_error = error;
    emit stateChanged();
}

void TranscriptionController::setProgress(qreal value, const QString &text)
{
    const qreal clamped = qBound<qreal>(0.0, value, 1.0);
    const bool textChanged = m_progressText != text;
    m_progress = clamped;
    m_progressText = text;
    emit progressChanged();
    if (textChanged)
        emit stateChanged();
}

void TranscriptionController::setStatus(const QString &text, bool error)
{
    m_statusText = text;
    m_statusError = error;
    emit statusTextChanged();
    if (!text.isEmpty())
        m_statusTimer->start();
}

void TranscriptionController::reset()
{
    if (m_probeProcess) {
        m_probeProcess->kill();
        m_probeProcess->deleteLater();
        m_probeProcess = nullptr;
    }
    m_probeTimer->stop();
    m_pendingStart = false;
    m_jobSerial++;
    if (m_cancelFlag)
        m_cancelFlag->store(true);
    m_probedTracks.clear();
    m_trackChoices.clear();
    m_document = {};
    m_error.clear();
    m_progress = 0;
    m_progressText.clear();
    m_trackFilter.clear();
    emit tracksChanged();
    emit segmentsChanged();
    emit filterChanged();
    emit progressChanged();
}

void TranscriptionController::start(const QString &filePath)
{
    if (filePath.trimmed().isEmpty())
        return;
    if (m_state == QLatin1String("probing") || working()) {
        setViewerOpen(true);
        if (QFileInfo(filePath).absoluteFilePath() == QFileInfo(m_filePath).absoluteFilePath()) {
            emit toast(tr("This recording is already being transcribed"), false);
        } else {
            emit toast(tr("A transcription is already running. Finish or cancel it first."), false);
        }
        return;
    }
    reset();
    m_filePath = QFileInfo(filePath).absoluteFilePath();
    setViewerOpen(true);
    setState(QStringLiteral("probing"));
    setProgress(0, tr("Reading the recording's audio tracks..."));
    probe(m_filePath);
}

void TranscriptionController::probe(const QString &filePath)
{
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffprobe.isEmpty()) {
        setError(tr("Reading the recording's audio tracks requires ffprobe from the ffmpeg package"));
        setState(QStringLiteral("failed"));
        return;
    }
    m_probeProcess = new QProcess(this);
    m_probeProcess->setProcessChannelMode(QProcess::SeparateChannels);
    auto *process = m_probeProcess.data();
    connect(process, &QProcess::finished, this,
            [this, process](int code, QProcess::ExitStatus status) {
                if (m_probeProcess != process)
                    return;
                m_probeProcess = nullptr;
                m_probeTimer->stop();
                const QByteArray out = process->readAllStandardOutput();
                const QString diagnostic =
                    QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
                process->deleteLater();
                // A cancel during probing changed the state already; the
                // killed process must not overwrite it with a failure.
                if (m_state != QLatin1String("probing"))
                    return;
                if (code != 0 || status != QProcess::NormalExit) {
                    setError(tr("Could not read the recording's audio tracks: %1")
                                 .arg(diagnostic.isEmpty() ? tr("ffprobe failed") : diagnostic));
                    setState(QStringLiteral("failed"));
                    return;
                }
                onProbed(out);
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_probeProcess != process)
            return;
        m_probeProcess = nullptr;
        m_probeTimer->stop();
        process->deleteLater();
        if (m_state != QLatin1String("probing"))
            return;
        setError(tr("Reading the recording's audio tracks requires ffprobe from the ffmpeg package"));
        setState(QStringLiteral("failed"));
    });
    m_probeTimer->start();
    process->start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"),
                             QStringLiteral("-print_format"), QStringLiteral("json"),
                             QStringLiteral("-show_streams"), QStringLiteral("-show_format"),
                             filePath});
}

void TranscriptionController::onProbed(const QByteArray &json)
{
    const QVector<AudioTrack> all = AudioTracks::parseProbeJson(json);
    const QVector<AudioTrack> tracks = AudioTracks::transcribable(all);
    m_probedTracks = tracks;
    m_trackChoices.clear();
    for (const AudioTrack &track : tracks) {
        QVariantMap entry;
        entry.insert(QStringLiteral("index"), track.audioIndex);
        entry.insert(QStringLiteral("title"), AudioTracks::labelFor(track));
        entry.insert(QStringLiteral("durationMs"), track.durationMs);
        entry.insert(QStringLiteral("durationText"),
                     track.durationMs >= 0 ? displayTime(track.durationMs) : QString());
        entry.insert(QStringLiteral("enabled"), true);
        entry.insert(QStringLiteral("silent"), false);
        entry.insert(QStringLiteral("segmentCount"), 0);
        m_trackChoices.append(entry);
    }
    emit tracksChanged();

    if (tracks.isEmpty()) {
        const bool gif = m_filePath.endsWith(QLatin1String(".gif"), Qt::CaseInsensitive);
        setError(gif ? tr("GIF recordings carry no audio, so there is nothing to transcribe.")
                     : tr("This recording has no audio track, so there is nothing to transcribe."));
        setProgress(0, QString());
        setState(QStringLiteral("noaudio"));
        return;
    }
    if (tracks.size() == 1) {
        beginJob(tracks);
        return;
    }
    setState(QStringLiteral("choose"));
    setProgress(0, tr("%1 audio tracks found. Choose which to transcribe.").arg(tracks.size()));
}

void TranscriptionController::setTrackEnabled(int index, bool enabled)
{
    if (m_state != QLatin1String("choose") || working())
        return;
    for (int i = 0; i < m_trackChoices.size(); ++i) {
        QVariantMap entry = m_trackChoices[i].toMap();
        if (entry.value(QStringLiteral("index")).toInt() != index)
            continue;
        if (entry.value(QStringLiteral("enabled")).toBool() == enabled)
            return;
        entry.insert(QStringLiteral("enabled"), enabled);
        m_trackChoices[i] = entry;
        emit tracksChanged();
        setError(QString());
        return;
    }
}

void TranscriptionController::transcribeSelected()
{
    if (m_state != QLatin1String("choose"))
        return;
    QVector<AudioTrack> chosen;
    for (const AudioTrack &track : m_probedTracks) {
        for (const QVariant &value : std::as_const(m_trackChoices)) {
            const QVariantMap entry = value.toMap();
            if (entry.value(QStringLiteral("index")).toInt() == track.audioIndex
                && entry.value(QStringLiteral("enabled")).toBool())
                chosen.append(track);
        }
    }
    if (chosen.isEmpty()) {
        setError(tr("Select at least one audio track to transcribe"));
        return;
    }
    beginJob(chosen);
}

void TranscriptionController::beginJob(const QVector<AudioTrack> &tracks)
{
    if (!m_models || !WhisperModels::known(m_models->tier())) {
        setState(QStringLiteral("failed"));
        setError(tr("No Whisper model is selected"));
        return;
    }
    const QString tier = m_models->tier();
    if (!m_models->installed(tier)) {
        setState(QStringLiteral("nomodel"));
        setError(tr("The Whisper %1 model is not downloaded (%2). Download it here, or in Settings > Recording > Transcription.")
                     .arg(WhisperModels::tierName(tier), m_models->selectedSizeText()));
        setProgress(0, QString());
        return;
    }

    m_error.clear();
    m_document = {};
    m_trackFilter.clear();
    emit filterChanged();
    emit segmentsChanged();
    setState(QStringLiteral("working"));
    setProgress(0, tr("Starting the transcription..."));

    ++m_jobSerial;
    const int serial = m_jobSerial;
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    const auto cancelFlag = m_cancelFlag;
    const QString file = m_filePath;
    const QString path = m_models->selectedPath();
    const int threads = qBound(1, QThread::idealThreadCount() - 1, 8);

    auto *watcher = new QFutureWatcher<TranscriptionJobResult>(this);
    m_watcher = watcher;
    connect(watcher, &QFutureWatcher<TranscriptionJobResult>::finished, this,
            [this, watcher, serial] {
                const TranscriptionJobResult result = watcher->result();
                watcher->deleteLater();
                if (m_watcher == watcher)
                    m_watcher = nullptr;
                if (serial != m_jobSerial)
                    return;
                finishJob(result);
            });
    watcher->setFuture(QtConcurrent::run([this, serial, file, path, tier, tracks, threads,
                                          cancelFlag] {
        TranscriptionJobResult result;
        auto cancelled = [&] { return cancelFlag->load(); };
        auto report = [this, serial, cancelled](qreal value, const QString &text, bool force) {
            if (cancelled())
                return;
            QMetaObject::invokeMethod(
                this,
                [this, serial, value, text, force] {
                    if (serial != m_jobSerial)
                        return;
                    if (!force && std::abs(value - m_progress) < 0.0005
                        && text == m_progressText)
                        return;
                    this->setProgress(value, text);
                },
                Qt::QueuedConnection);
        };
        if (tracks.isEmpty()) {
            result.error = tr("Select at least one audio track to transcribe");
            return result;
        }

        QString verifyError;
        if (!WhisperModels::verify(tier, &verifyError)) {
            result.error = verifyError;
            return result;
        }
        Asr::WhisperAsr asr;
        QString loadError;
        if (!asr.load(path, &loadError)) {
            result.error = tr("The Whisper %1 model could not be loaded: %2")
                               .arg(WhisperModels::tierName(tier), loadError);
            return result;
        }

        const int total = tracks.size();
        result.document.recordingPath = file;
        result.document.engine = QStringLiteral("whisper.cpp");
        result.document.model = tier;
        result.document.created = QDateTime::currentDateTimeUtc();
        for (int i = 0; i < total; ++i) {
            if (cancelled()) {
                result.cancelled = true;
                return result;
            }
            const AudioTrack &track = tracks[i];
            const QString label = AudioTracks::labelFor(track);
            report(qreal(i) / total,
                   tr("Reading track %1 of %2 (%3)...").arg(i + 1).arg(total).arg(label),
                   true);

            std::vector<float> samples;
            QString extractError;
            if (!AudioExtract::toMono16kFloat(file, track.audioIndex, &samples, &extractError,
                                              [&cancelled] { return cancelled(); })) {
                if (cancelled()) {
                    result.cancelled = true;
                    return result;
                }
                result.error = tr("Could not decode the \"%1\" audio track: %2")
                                   .arg(label, extractError);
                return result;
            }
            Transcript::TrackInfo info;
            info.index = track.audioIndex;
            info.title = label;
            result.document.tracks.append(info);

            if (AudioLevel::isSilent(samples.data(), samples.size())) {
                // Nothing to decode, and whisper on silence invents words: the
                // track is kept in the list as "no speech detected" and skipped.
                report(qreal(i + 1) / total,
                       tr("Track %1 of %2 (%3) is silent, skipped")
                           .arg(i + 1).arg(total).arg(label),
                       true);
                continue;
            }
            QString asrError;
            const QVector<Asr::Segment> segments = asr.transcribe(
                samples, QString(), threads, &asrError,
                [&report, i, total, label](int percent) {
                    report((qreal(i) + qreal(percent) / 100.0) / total,
                           tr("Transcribing track %1 of %2 (%3), %4%")
                               .arg(i + 1).arg(total).arg(label).arg(percent),
                           false);
                },
                [&cancelled] { return cancelled(); });
            if (cancelled()) {
                result.cancelled = true;
                return result;
            }
            if (!asrError.isEmpty()) {
                result.error = tr("Transcribing the \"%1\" audio track failed: %2")
                                   .arg(label, asrError);
                return result;
            }
            const QString language = asr.detectedLanguage();
            result.document.tracks.last().language = language;
            if (result.document.language.isEmpty())
                result.document.language = language;
            for (const Asr::Segment &segment : segments) {
                if (segment.text.trimmed().isEmpty())
                    continue;
                Transcript::Segment out;
                out.startMs = segment.startMs;
                out.endMs = segment.endMs;
                out.text = segment.text;
                // One track needs no label: the file name is the label. A
                // multi-track transcript keeps the speaker/stem prefix so the
                // SRT stays readable when both stems are written together.
                out.track = total > 1 ? label : QString();
                result.document.segments.append(out);
            }
            report(qreal(i + 1) / total,
                   tr("Finished track %1 of %2 (%3)").arg(i + 1).arg(total).arg(label),
                   true);
        }

        std::sort(result.document.segments.begin(), result.document.segments.end(),
                  [](const Transcript::Segment &a, const Transcript::Segment &b) {
                      if (a.startMs != b.startMs)
                          return a.startMs < b.startMs;
                      return a.track < b.track;
                  });

        if (!result.document.segments.isEmpty() && !cancelled()) {
            QString writeError;
            const QString srt = Transcript::artifactPath(file, QStringLiteral("srt"));
            const QString vtt = Transcript::artifactPath(file, QStringLiteral("vtt"));
            const QString txt = Transcript::artifactPath(file, QStringLiteral("txt"));
            const QString json = TranscriptionController::transcriptPath(file);
            if (!writeTextFile(srt, Transcript::toSrt(result.document.segments), &writeError)
                || !writeTextFile(vtt, Transcript::toVtt(result.document.segments), &writeError)
                || !writeTextFile(txt, Transcript::toPlainText(result.document.segments),
                                  &writeError)
                || !writeTextFile(json, Transcript::toJson(result.document), &writeError)) {
                result.error = tr("The transcript could not be written: %1").arg(writeError);
                return result;
            }
        }
        return result;
    }));
}

void TranscriptionController::finishJob(const TranscriptionJobResult &result)
{
    if (result.cancelled) {
        setProgress(0, tr("Transcription cancelled."));
        setError(QString());
        setState(QStringLiteral("cancelled"));
        emit finished(m_filePath, false, tr("Transcription cancelled"));
        return;
    }
    if (!result.error.isEmpty()) {
        setProgress(0, QString());
        setError(result.error);
        setState(QStringLiteral("failed"));
        emit finished(m_filePath, false, result.error);
        return;
    }
    m_document = result.document;
    m_trackFilter.clear();
    emit filterChanged();
    emit tracksChanged();
    emit segmentsChanged();
    if (m_document.segments.isEmpty()) {
        setProgress(0, QString());
        setError(tr("No speech was detected in the selected audio tracks."));
        setState(QStringLiteral("nospeech"));
        emit finished(m_filePath, true, tr("No speech was detected"));
        return;
    }
    setProgress(1, tr("Transcription finished."));
    setError(QString());
    setState(QStringLiteral("done"));
    ++m_transcriptRevision;
    emit transcriptRevisionChanged();
    setStatus(tr("Saved %1").arg(QFileInfo(Transcript::artifactPath(
                                 m_filePath, QStringLiteral("srt"))).fileName()));
    emit finished(m_filePath, true,
                  tr("Transcript saved next to the recording as %1")
                      .arg(QFileInfo(Transcript::artifactPath(
                              m_filePath, QStringLiteral("srt"))).fileName()));
}

void TranscriptionController::cancel()
{
    if (m_state == QLatin1String("probing")) {
        if (m_probeProcess) {
            m_probeProcess->kill();
            m_probeProcess->deleteLater();
            m_probeProcess = nullptr;
        }
        m_probeTimer->stop();
        setProgress(0, tr("Transcription cancelled."));
        setError(QString());
        setState(QStringLiteral("cancelled"));
        return;
    }
    if (m_cancelFlag && working())
        m_cancelFlag->store(true);
}

void TranscriptionController::retry()
{
    if (!m_filePath.isEmpty())
        start(m_filePath);
}

void TranscriptionController::downloadModel()
{
    if (!m_models || m_models->downloading())
        return;
    m_pendingStart = m_state == QLatin1String("nomodel");
    emit modelStateChanged();
    m_models->download(m_models->tier());
}

bool TranscriptionController::hasTranscript(const QString &filePath) const
{
    return !filePath.isEmpty() && QFileInfo::exists(transcriptPath(filePath));
}

void TranscriptionController::openTranscript(const QString &filePath)
{
    if (filePath.trimmed().isEmpty())
        return;
    if (working()) {
        // Opening an older transcript must not silently kill the running job;
        // the viewer is showing (or can show) that job instead.
        openViewer();
        if (QFileInfo(filePath).absoluteFilePath()
            != QFileInfo(m_filePath).absoluteFilePath())
            emit toast(tr("A transcription is already running. Finish or cancel it first."), false);
        return;
    }
    reset();
    m_filePath = QFileInfo(filePath).absoluteFilePath();
    setViewerOpen(true);
    const QString path = transcriptPath(m_filePath);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(tr("There is no transcript for this recording yet."));
        setState(QStringLiteral("failed"));
        return;
    }
    QString parseError;
    Transcript::Document document;
    if (!Transcript::fromJson(file.readAll(), &document, &parseError)) {
        setError(tr("The transcript could not be read: %1").arg(parseError));
        setState(QStringLiteral("failed"));
        return;
    }
    m_document = document;
    m_trackFilter.clear();
    emit tracksChanged();
    emit filterChanged();
    emit segmentsChanged();
    if (m_document.segments.isEmpty()) {
        setError(tr("No speech was detected in the selected audio tracks."));
        setState(QStringLiteral("nospeech"));
        return;
    }
    setProgress(1, tr("Transcription finished."));
    setError(QString());
    setState(QStringLiteral("done"));
    ++m_transcriptRevision;
    emit transcriptRevisionChanged();
}

void TranscriptionController::copyPlainText()
{
    const QString text = plainText();
    if (text.isEmpty()) {
        setStatus(tr("There is no transcript to copy"), true);
        return;
    }
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
    setStatus(tr("Transcript copied"));
    emit toast(tr("Transcript copied"), false);
}

void TranscriptionController::copySegment(int row)
{
    const QVariantList list = segments();
    if (row < 0 || row >= list.size())
        return;
    const QString text = list[row].toMap().value(QStringLiteral("text")).toString();
    if (text.isEmpty())
        return;
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
    setStatus(tr("Line copied"));
}

void TranscriptionController::exportTranscript(const QString &format)
{
    if (!canExport()) {
        setStatus(tr("There is no transcript to export"), true);
        return;
    }
    QString filter;
    if (format == QLatin1String("srt"))
        filter = tr("SubRip subtitles (*.srt)");
    else if (format == QLatin1String("vtt"))
        filter = tr("WebVTT subtitles (*.vtt)");
    else if (format == QLatin1String("txt"))
        filter = tr("Plain text (*.txt)");
    else
        return;
    QString path = QFileDialog::getSaveFileName(nullptr, tr("Export transcript"),
                                                exportPath(m_filePath, format), filter);
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QLatin1Char('.') + format;
    exportTranscriptTo(format, path);
}

bool TranscriptionController::exportTranscriptTo(const QString &format, const QString &path)
{
    if (!canExport()) {
        setStatus(tr("There is no transcript to export"), true);
        return false;
    }
    QString data;
    if (format == QLatin1String("srt"))
        data = Transcript::toSrt(m_document.segments);
    else if (format == QLatin1String("vtt"))
        data = Transcript::toVtt(m_document.segments);
    else if (format == QLatin1String("txt"))
        data = Transcript::toPlainText(m_document.segments);
    else
        return false;
    QString error;
    if (!writeTextFile(path, data, &error)) {
        setStatus(tr("Could not save %1").arg(error), true);
        emit toast(tr("Could not save the transcript"), true);
        return false;
    }
    setStatus(tr("Saved %1").arg(QFileInfo(path).fileName()));
    emit toast(tr("Saved %1").arg(QFileInfo(path).fileName()), false);
    return true;
}
