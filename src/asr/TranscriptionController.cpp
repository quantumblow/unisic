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
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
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

bool writeArtifactFiles(const QString &file, const Transcript::Document &document, QString *error)
{
    const QString srt = Transcript::artifactPath(file, QStringLiteral("srt"));
    const QString vtt = Transcript::artifactPath(file, QStringLiteral("vtt"));
    const QString txt = Transcript::artifactPath(file, QStringLiteral("txt"));
    const QString json = TranscriptionController::transcriptPath(file);
    return writeTextFile(srt, Transcript::toSrt(document.segments), error)
           && writeTextFile(vtt, Transcript::toVtt(document.segments), error)
           && writeTextFile(txt, Transcript::toPlainText(document.segments), error)
           && writeTextFile(json, Transcript::toJson(document), error);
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

    // The remote lane. ffmpeg and the network both run asynchronously on this
    // thread's event loop, so the controller only forwards progress and the
    // final segment set.
    m_remote = new RemoteTranscriber(this);
    connect(m_remote, &RemoteTranscriber::progress, this,
            [this](qreal value, const QString &text) {
                if (working())
                    setProgress(value, text);
            });
    connect(m_remote, &RemoteTranscriber::finished, this,
            [this](const QVector<Transcript::Segment> &segments,
                   const QVector<Transcript::TrackInfo> &tracks, const QString &language,
                   const QString &error, bool cancelled) {
                if (m_state != QLatin1String("working"))
                    return;
                finishRemote(segments, tracks, language, error, cancelled);
            });
    if (m_settings) {
        for (auto signal : {&Settings::transcriptionModelChanged,
                            &Settings::transcriptionApiKeyChanged,
                            &Settings::transcriptionLanguageChanged}) {
            connect(m_settings, signal, this, [this] {
                emit remoteStateChanged();
                if (m_state == QLatin1String("remoteconfig"))
                    setError(remoteConfigurationHint());
            });
        }
        // Changing which host will receive the audio invalidates a pending
        // consent answer: the old host was the one that was asked about.
        for (auto signal : {&Settings::transcriptionEngineChanged,
                            &Settings::transcriptionProviderChanged,
                            &Settings::transcriptionEndpointChanged}) {
            connect(m_settings, signal, this, [this] {
                emit remoteStateChanged();
                if (m_state == QLatin1String("remoteconfig"))
                    setError(remoteConfigurationHint());
                if (!m_consentHost.isEmpty()) {
                    m_consentHost.clear();
                    m_pendingTracks.clear();
                    emit consentChanged();
                    setProgress(0, tr("Upload cancelled."));
                    setError(QString());
                    setState(QStringLiteral("cancelled"));
                }
            });
        }
        // BL2: the display order is a drawing preference. An open window must
        // swap the two lines immediately, without reloading the sidecar or
        // touching a file.
        connect(m_settings, &Settings::subtitleTranslationFirstChanged, this, [this] {
            if (viewMode() != Bilingual::ViewMode::Source)
                rebuildRows();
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
    if (m_remote)
        m_remote->cancel();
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
    return Transcript::languageDisplayName(m_document.language);
}

QString TranscriptionController::engineMode() const
{
    const QString engine = m_settings ? m_settings->transcriptionEngine() : QStringLiteral("local");
    if (engine == QLatin1String("remote") || engine == QLatin1String("auto"))
        return engine;
    return QStringLiteral("local");
}

QVariantList TranscriptionController::providers() const
{
    QVariantList out;
    for (const TranscriptionRemote::Provider &p : TranscriptionRemote::providers()) {
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), p.id);
        entry.insert(QStringLiteral("name"), TranscriptionRemote::providerName(p.id));
        entry.insert(QStringLiteral("baseUrl"), p.baseUrl);
        entry.insert(QStringLiteral("defaultModel"), p.defaultModel);
        entry.insert(QStringLiteral("models"), p.models);
        entry.insert(QStringLiteral("needsKey"), p.needsKey);
        entry.insert(QStringLiteral("verboseJson"), p.verboseJson);
        entry.insert(QStringLiteral("maxBytes"), p.maxBytes);
        entry.insert(QStringLiteral("maxSeconds"), p.maxSeconds);
        out.append(entry);
    }
    return out;
}

void TranscriptionController::retranslate()
{
    // Settings' provider picker is built from this list, and the local route's
    // label is translated in C++; stateChanged is its notify.
    emit stateChanged();
}

bool TranscriptionController::remoteConfigured() const
{
    return remoteConfigurationHint().isEmpty();
}

bool TranscriptionController::isLocalTranscriptionEndpoint() const
{
    if (!m_settings)
        return true;
    const QUrl url(TranscriptionRemote::transcriptionUrl(
        m_settings->transcriptionEndpoint()));
    return url.isValid() && TranscriptionRemote::isLocalHost(url.host());
}

QString TranscriptionController::remoteConfigurationHint() const
{
    if (!m_settings)
        return tr("Transcription settings are unavailable");
    const TranscriptionRemote::Provider provider =
        TranscriptionRemote::provider(m_settings->transcriptionProvider());
    if (m_settings->transcriptionEndpoint().trimmed().isEmpty())
        return tr("Add the transcription endpoint in Settings > Recording > Transcription.");
    if (m_settings->transcriptionModel().trimmed().isEmpty())
        return tr("Add the transcription model name in Settings > Recording > Transcription.");
    if (provider.needsKey && m_settings->transcriptionApiKey().trimmed().isEmpty())
        return tr("Add the %1 API key in Settings > Recording > Transcription.")
                   .arg(TranscriptionRemote::providerName(provider.id));
    return {};
}

QVariantList TranscriptionController::segments() const
{
    const Bilingual::ViewMode mode = viewMode();
    const bool translationFirst =
        m_settings && m_settings->subtitleTranslationFirst();
    QVariantList out;
    out.reserve(m_rows.size());
    for (const Bilingual::DisplayRow &row : m_rows) {
        QVariantMap entry;
        entry.insert(QStringLiteral("startMs"), row.startMs);
        entry.insert(QStringLiteral("endMs"), row.endMs);
        entry.insert(QStringLiteral("time"), displayTime(row.startMs));
        // Kept for the existing consumers (and for a caller that only wants the
        // source line); `lines` is what the window actually draws.
        entry.insert(QStringLiteral("text"), row.source);
        entry.insert(QStringLiteral("track"), row.track);
        entry.insert(QStringLiteral("translated"), row.translated);
        QVariantList lines;
        for (const Bilingual::DisplayLine &line :
             Bilingual::displayLines(row, mode, translationFirst)) {
            QVariantMap lineEntry;
            lineEntry.insert(QStringLiteral("text"), line.text);
            lineEntry.insert(QStringLiteral("translation"), line.isTranslation);
            lines.append(lineEntry);
        }
        entry.insert(QStringLiteral("lines"), lines);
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
        entry.insert(QStringLiteral("languageName"),
                     Transcript::languageDisplayName(track.language));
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
    // Rows, the failed-line counts and the notice all depend on the filter.
    rebuildRows();
}

Bilingual::ViewMode TranscriptionController::viewMode() const
{
    if (m_showMode == QLatin1String("translation"))
        return Bilingual::ViewMode::Translation;
    if (m_showMode == QLatin1String("both"))
        return Bilingual::ViewMode::Both;
    return Bilingual::ViewMode::Source;
}

QVariantList TranscriptionController::translationChoices() const
{
    QVariantList out;
    for (const Bilingual::TranslationInfo &info : m_translations) {
        QVariantMap entry;
        entry.insert(QStringLiteral("path"), info.path);
        entry.insert(QStringLiteral("tag"), info.tag);
        entry.insert(QStringLiteral("target"), info.target);
        entry.insert(QStringLiteral("model"), info.model);
        entry.insert(QStringLiteral("track"), info.track);
        entry.insert(QStringLiteral("segmentCount"), info.segmentCount);
        entry.insert(QStringLiteral("translatedCount"), info.translatedCount);
        out.append(entry);
    }
    return out;
}

bool TranscriptionController::loadTranslationContent(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_translationLoadError =
            tr("The translation could not be read: %1").arg(file.errorString());
        return false;
    }
    Bilingual::Document document;
    QString error;
    if (!Bilingual::fromJson(file.readAll(), &document, &error)) {
        m_translationLoadError =
            tr("The translation could not be read: %1").arg(error);
        return false;
    }
    m_selectedTranslationPath = path;
    m_translationDocument = document;
    m_translationLoadError.clear();
    return true;
}

void TranscriptionController::refreshTranslations()
{
    if (m_filePath.isEmpty()) {
        m_translations.clear();
        m_unreadableTranslations = 0;
        m_selectedTranslationPath.clear();
        m_translationDocument = {};
        m_translationLoadError.clear();
        if (m_showMode != QLatin1String("source")) {
            m_showMode = QStringLiteral("source");
            emit showModeChanged();
        }
        emit translationsChanged();
        rebuildRows();
        return;
    }

    int unreadable = 0;
    const QVector<Bilingual::TranslationInfo> list =
        Bilingual::translationsFor(m_filePath, &unreadable);
    m_translations = list;
    m_unreadableTranslations = unreadable;

    // Keep the selected language if it is still there, and reload it because a
    // second translate run overwrites the file. A selection that disappeared
    // (or stopped parsing) falls back to the source rather than showing a
    // stale translation.
    if (!m_selectedTranslationPath.isEmpty()) {
        bool found = false;
        for (const Bilingual::TranslationInfo &info : list) {
            if (info.path == m_selectedTranslationPath) {
                found = true;
                break;
            }
        }
        if (!found || !loadTranslationContent(m_selectedTranslationPath)) {
            const QString loadError = m_translationLoadError;
            m_selectedTranslationPath.clear();
            m_translationDocument = {};
            m_translationLoadError = found ? loadError : QString();
            if (m_showMode != QLatin1String("source")) {
                m_showMode = QStringLiteral("source");
                emit showModeChanged();
            }
        }
    }
    emit translationsChanged();
    rebuildRows();
}

QString TranscriptionController::defaultTranslationPath() const
{
    if (!m_selectedTranslationPath.isEmpty())
        return m_selectedTranslationPath;
    if (m_translations.isEmpty())
        return {};
    // No language picked yet: prefer the Settings target when it is among the
    // sidecars, then the first one the listing produced. Source mode clears the
    // selection on purpose ("Original" means original only), so this is also
    // what keeps the burn dialog able to offer an existing translation without
    // making the user switch the viewer to Translation or Both first.
    if (m_settings) {
        const QString tag = Bilingual::languageTag(m_settings->translationTarget());
        for (const Bilingual::TranslationInfo &info : m_translations) {
            if (info.tag == tag)
                return info.path;
        }
    }
    return m_translations.first().path;
}

QString TranscriptionController::bilingualSubtitlePath(const QString &format) const
{
    return sidecarPortablePath(format, false);
}

QString TranscriptionController::translatedSubtitlePath(const QString &format) const
{
    return sidecarPortablePath(format, true);
}

QString TranscriptionController::sidecarPortablePath(const QString &format,
                                                     bool translated) const
{
    const QString sidecar = defaultTranslationPath();
    if (sidecar.isEmpty())
        return {};
    const QString path = translated ? Bilingual::translatedPathForSidecar(sidecar, format)
                                    : Bilingual::bilingualPathForSidecar(sidecar, format);
    if (path.isEmpty() || !QFileInfo::exists(path))
        return {};
    return path;
}

void TranscriptionController::selectTranslation(const QString &sidecarPath)
{
    if (sidecarPath.trimmed().isEmpty()) {
        const bool changed = !m_selectedTranslationPath.isEmpty();
        m_selectedTranslationPath.clear();
        m_translationDocument = {};
        m_translationLoadError.clear();
        if (changed)
            emit translationsChanged();
        if (m_showMode != QLatin1String("source")) {
            m_showMode = QStringLiteral("source");
            emit showModeChanged();
        }
        rebuildRows();
        return;
    }

    if (!loadTranslationContent(sidecarPath)) {
        m_selectedTranslationPath.clear();
        m_translationDocument = {};
        if (m_showMode != QLatin1String("source")) {
            m_showMode = QStringLiteral("source");
            emit showModeChanged();
        }
        emit translationsChanged();
        rebuildRows();
        return;
    }

    // Picking a language means "show it": a window still on the source switches
    // to Both, while an existing Translation view stays one-line.
    if (m_showMode == QLatin1String("source")) {
        m_showMode = QStringLiteral("both");
        emit showModeChanged();
    }
    emit translationsChanged();
    rebuildRows();
}

void TranscriptionController::setShowMode(const QString &mode)
{
    const QString normalized = (mode == QLatin1String("translation")
                                || mode == QLatin1String("both"))
                                   ? mode
                                   : QStringLiteral("source");
    if (normalized == QLatin1String("source")) {
        const bool hadSelection = !m_selectedTranslationPath.isEmpty();
        const bool hadMode = m_showMode != QLatin1String("source");
        m_selectedTranslationPath.clear();
        m_translationDocument = {};
        m_translationLoadError.clear();
        m_showMode = QStringLiteral("source");
        if (hadSelection)
            emit translationsChanged();
        if (hadMode)
            emit showModeChanged();
        rebuildRows();
        return;
    }

    // Nothing to show: keep the invariant that a non-source mode always has a
    // loaded sidecar.
    if (m_translations.isEmpty()) {
        if (m_showMode != QLatin1String("source")) {
            m_showMode = QStringLiteral("source");
            emit showModeChanged();
        }
        rebuildRows();
        return;
    }

    if (m_showMode != normalized) {
        m_showMode = normalized;
        emit showModeChanged();
    }
    if (m_selectedTranslationPath.isEmpty()) {
        // No language picked yet: the ONE preferred-sidecar rule, shared with
        // the burn dialog so the two cannot name different defaults.
        const QString chosen = defaultTranslationPath();
        if (!chosen.isEmpty() && !loadTranslationContent(chosen)) {
            // The file was listed a moment ago but cannot be read now. Do not
            // leave a Translation chip checked over a source-only list.
            m_selectedTranslationPath.clear();
            m_translationDocument = {};
            m_showMode = QStringLiteral("source");
            emit showModeChanged();
        }
        emit translationsChanged();
    }
    rebuildRows();
}

void TranscriptionController::clearTranscript()
{
    reset();
    m_filePath.clear();
    m_trackFilter.clear();
    m_showMode = QStringLiteral("source");
    m_error.clear();
    m_progress = 0;
    m_progressText.clear();
    setState(QStringLiteral("idle"));
    setViewerOpen(false);
    emit showModeChanged();
    emit translationsChanged();
    rebuildRows();
}

void TranscriptionController::rebuildRows()
{
    QVector<Transcript::Segment> filtered;
    filtered.reserve(m_document.segments.size());
    for (const Transcript::Segment &segment : m_document.segments) {
        if (!m_trackFilter.isEmpty() && segment.track != m_trackFilter)
            continue;
        filtered.append(segment);
    }

    const bool wantsTranslation =
        viewMode() != Bilingual::ViewMode::Source && !m_selectedTranslationPath.isEmpty();
    m_rows = Bilingual::displayRows(filtered,
                                    wantsTranslation ? &m_translationDocument : nullptr);
    m_translatedRows = 0;
    for (const Bilingual::DisplayRow &row : m_rows) {
        if (row.translated)
            ++m_translatedRows;
    }
    m_untranslatedRows = m_rows.size() - m_translatedRows;

    m_translationNotice.clear();
    if (wantsTranslation) {
        int translatedInSidecar = 0;
        for (const Bilingual::Segment &segment : m_translationDocument.segments) {
            if (segment.translated && !segment.translation.trimmed().isEmpty())
                ++translatedInSidecar;
        }
        const QString sidecarTrack = m_translationDocument.track.trimmed();
        const bool filteredToAnotherTrack =
            !sidecarTrack.isEmpty() && !m_trackFilter.isEmpty()
            && m_trackFilter != sidecarTrack;
        if (translatedInSidecar == 0) {
            m_translationNotice = tr("This translation has no translated lines.");
        } else if (filteredToAnotherTrack && m_untranslatedRows > 0) {
            // The filter, not a stale sidecar, is why nothing paired. Name the
            // track instead of sending the reader to Translate again.
            m_translationNotice =
                tr("This translation was made from the %1 audio track; %2 of %3 lines are shown in the original.")
                    .arg(sidecarTrack)
                    .arg(m_untranslatedRows)
                    .arg(m_rows.size());
        } else if (m_translatedRows == 0 && !m_rows.isEmpty()) {
            // The timestamps no longer line up with this transcript, so no cue
            // can be trusted to pair. Say so instead of silently showing source.
            m_translationNotice =
                tr("This translation does not match the transcript. Translate the recording again.");
        } else if (!sidecarTrack.isEmpty() && m_trackFilter.isEmpty()
                   && m_untranslatedRows > 0) {
            m_translationNotice =
                tr("This translation was made from the %1 audio track; %2 of %3 lines are shown in the original.")
                    .arg(sidecarTrack)
                    .arg(m_untranslatedRows)
                    .arg(m_rows.size());
        } else if (m_untranslatedRows > 0) {
            m_translationNotice =
                tr("%1 of %2 lines have no translation and are shown in the original.")
                    .arg(m_untranslatedRows)
                    .arg(m_rows.size());
        }
    }
    if (m_unreadableTranslations == 1) {
        const QString broken =
            tr("A translation file beside this recording could not be read.");
        m_translationNotice = m_translationNotice.isEmpty()
                                  ? broken
                                  : m_translationNotice + QLatin1Char(' ') + broken;
    } else if (m_unreadableTranslations > 1) {
        const QString broken =
            tr("%1 translation files beside this recording could not be read.")
                .arg(m_unreadableTranslations);
        m_translationNotice = m_translationNotice.isEmpty()
                                  ? broken
                                  : m_translationNotice + QLatin1Char(' ') + broken;
    }
    if (!m_translationLoadError.isEmpty()) {
        m_translationNotice = m_translationNotice.isEmpty()
                                  ? m_translationLoadError
                                  : m_translationNotice + QLatin1Char(' ')
                                        + m_translationLoadError;
    }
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
    // Source mode stays byte-identical to the BL1 transcript copy. The
    // translated views copy what is drawn, so a reader who selected a language
    // does not paste the other one.
    if (viewMode() == Bilingual::ViewMode::Source
        || m_selectedTranslationPath.isEmpty()) {
        return Transcript::toPlainText(filtered).trimmed();
    }
    const bool translationFirst =
        m_settings && m_settings->subtitleTranslationFirst();
    QString out;
    for (const Bilingual::DisplayRow &row : m_rows) {
        const QVector<Bilingual::DisplayLine> lines =
            Bilingual::displayLines(row, viewMode(), translationFirst);
        if (lines.isEmpty())
            continue;
        const QString prefix = QStringLiteral("[%1]").arg(displayTime(row.startMs))
                               + (row.track.trimmed().isEmpty()
                                      ? QString()
                                      : QStringLiteral(" [%1]").arg(row.track));
        out += prefix + QLatin1Char(' ') + lines.first().text + QLatin1Char('\n');
        for (int i = 1; i < lines.size(); ++i)
            out += QStringLiteral("    ") + lines.at(i).text + QLatin1Char('\n');
    }
    return out.trimmed();
}

QString TranscriptionController::uploadedAudioText() const
{
    return m_uploadedAudioMs > 0 ? displayTime(m_uploadedAudioMs) : QString();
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
    // A sidecar may have been written by another run while the window was
    // hidden. Discovery is a folder listing plus a small JSON parse, and only
    // happens on open, never per frame.
    if (open && !m_filePath.isEmpty() && m_state == QLatin1String("done")
        && !m_document.segments.isEmpty() && !working())
        refreshTranslations();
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
    m_consentHost.clear();
    m_pendingTracks.clear();
    emit consentChanged();
    m_probedTracks.clear();
    m_trackChoices.clear();
    m_document = {};
    m_error.clear();
    m_progress = 0;
    m_uploadedAudioMs = 0;
    m_progressText.clear();
    m_trackFilter.clear();
    // BL2: the next file has its own sidecars, mode and rows.
    const bool hadTranslations = !m_translations.isEmpty();
    const bool hadMode = m_showMode != QLatin1String("source");
    m_translations.clear();
    m_unreadableTranslations = 0;
    m_selectedTranslationPath.clear();
    m_translationDocument = {};
    m_translationNotice.clear();
    m_translationLoadError.clear();
    m_rows.clear();
    m_translatedRows = 0;
    m_untranslatedRows = 0;
    m_showMode = QStringLiteral("source");
    if (hadTranslations)
        emit translationsChanged();
    if (hadMode)
        emit showModeChanged();
    emit tracksChanged();
    emit segmentsChanged();
    emit filterChanged();
    emit progressChanged();
}

void TranscriptionController::start(const QString &filePath)
{
    m_background = false;
    startInternal(filePath);
}

void TranscriptionController::startBackground(const QString &filePath)
{
    m_background = true;
    startInternal(filePath);
}

void TranscriptionController::startInternal(const QString &filePath)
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
    if (!m_background)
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
    const QString engine = engineMode();
    const bool remoteReady = remoteConfigured();
    const bool localReady = m_models && WhisperModels::known(m_models->tier())
                            && m_models->installed(m_models->tier());
    if (engine == QLatin1String("remote")) {
        if (!remoteReady) {
            setState(QStringLiteral("remoteconfig"));
            setError(remoteConfigurationHint());
            setProgress(0, QString());
            if (m_background)
                setViewerOpen(true);
            return;
        }
        beginRemoteJob(tracks);
        return;
    }
    if (engine == QLatin1String("auto")) {
        if (localReady) {
            beginLocalJob(tracks);
            return;
        }
        if (remoteReady) {
            beginRemoteJob(tracks);
            return;
        }
        if (!m_models || !WhisperModels::known(m_models->tier())) {
            setState(QStringLiteral("failed"));
            setError(tr("No Whisper model is selected"));
            return;
        }
        setState(QStringLiteral("nomodel"));
        setError(tr("The Whisper %1 model is not downloaded (%2). Download it here, or in Settings > Recording > Transcription.")
                     .arg(WhisperModels::tierName(m_models->tier()),
                          m_models->selectedSizeText()));
        setProgress(0, QString());
        if (m_background)
            setViewerOpen(true);
        return;
    }
    beginLocalJob(tracks);
}

void TranscriptionController::beginLocalJob(const QVector<AudioTrack> &tracks)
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
        if (m_background)
            setViewerOpen(true);
        return;
    }

    m_error.clear();
    m_document = {};
    m_trackFilter.clear();
    emit filterChanged();
    rebuildRows();
    setState(QStringLiteral("working"));
    setProgress(0, tr("Starting the transcription..."));

    ++m_jobSerial;
    const int serial = m_jobSerial;
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    const auto cancelFlag = m_cancelFlag;
    const QString file = m_filePath;
    const QString path = m_models->selectedPath();
    const int threads = qBound(1, QThread::idealThreadCount() - 1, 8);
    const QString requestedLanguage =
        (m_settings && m_settings->transcriptionLanguage() != QLatin1String("auto"))
            ? m_settings->transcriptionLanguage()
            : QString();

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
                                          requestedLanguage, cancelFlag] {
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
                samples, requestedLanguage, threads, &asrError,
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
            if (!writeArtifactFiles(file, result.document, &writeError)) {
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
        if (m_background)
            setViewerOpen(true);
        emit finished(m_filePath, false, result.error);
        return;
    }
    m_document = result.document;
    m_trackFilter.clear();
    refreshTranslations();
    emit filterChanged();
    emit tracksChanged();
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

void TranscriptionController::beginRemoteJob(const QVector<AudioTrack> &tracks)
{
    const QString hint = remoteConfigurationHint();
    if (!hint.isEmpty()) {
        setState(QStringLiteral("remoteconfig"));
        setError(hint);
        setProgress(0, QString());
        return;
    }
    const QUrl url(TranscriptionRemote::transcriptionUrl(m_settings->transcriptionEndpoint()));
    const QString host = url.host();
    if (!url.isValid() || host.isEmpty()) {
        setState(QStringLiteral("failed"));
        setError(tr("The transcription endpoint is not a valid URL"));
        return;
    }
    if (TranscriptionRemote::needsConsent(host, m_settings->transcriptionPrivacyHost())) {
        m_pendingTracks = tracks;
        m_consentHost = host;
        m_error.clear();
        setProgress(0, tr("Waiting for permission to upload the audio..."));
        setState(QStringLiteral("consent"));
        setViewerOpen(true);
        emit consentChanged();
        return;
    }
    runRemote(tracks);
}

void TranscriptionController::runRemote(const QVector<AudioTrack> &tracks)
{
    m_error.clear();
    m_document = {};
    m_trackFilter.clear();
    m_consentHost.clear();
    m_pendingTracks.clear();
    emit consentChanged();
    emit filterChanged();
    rebuildRows();
    setState(QStringLiteral("working"));
    setProgress(0, tr("Starting the remote transcription..."));

    const TranscriptionRemote::Provider provider =
        TranscriptionRemote::provider(m_settings->transcriptionProvider());
    RemoteTranscriber::Request request;
    request.filePath = m_filePath;
    request.tracks = tracks;
    request.baseUrl = m_settings->transcriptionEndpoint();
    request.model = m_settings->transcriptionModel();
    request.apiKey = m_settings->transcriptionApiKey();
    request.language = m_settings->transcriptionLanguage();
    request.verboseJson = provider.verboseJson;
    request.maxChunkMs = 10 * 60 * 1000;
    m_remote->start(request);
}

void TranscriptionController::confirmUpload()
{
    if (m_consentHost.isEmpty() || !m_settings)
        return;
    m_settings->setTranscriptionPrivacyHost(m_consentHost);
    m_consentHost.clear();
    emit consentChanged();
    const QVector<AudioTrack> tracks = m_pendingTracks;
    m_pendingTracks.clear();
    if (!tracks.isEmpty())
        runRemote(tracks);
    else
        setState(QStringLiteral("cancelled"));
}

void TranscriptionController::cancelUpload()
{
    if (m_consentHost.isEmpty())
        return;
    m_consentHost.clear();
    m_pendingTracks.clear();
    emit consentChanged();
    setProgress(0, tr("Upload cancelled."));
    setError(QString());
    setState(QStringLiteral("cancelled"));
    emit finished(m_filePath, false, tr("Upload cancelled"));
}

void TranscriptionController::finishRemote(const QVector<Transcript::Segment> &segments,
                                           const QVector<Transcript::TrackInfo> &tracks,
                                           const QString &language, const QString &error,
                                           bool cancelled)
{
    m_uploadedAudioMs = m_remote ? m_remote->uploadedMs() : 0;
    if (cancelled) {
        setProgress(0, tr("Transcription cancelled."));
        setError(QString());
        setState(QStringLiteral("cancelled"));
        emit finished(m_filePath, false, tr("Transcription cancelled"));
        return;
    }

    Transcript::Document document;
    document.recordingPath = m_filePath;
    document.engine = m_settings ? m_settings->transcriptionProvider() : QStringLiteral("remote");
    document.model = m_settings ? m_settings->transcriptionModel().trimmed() : QString();
    document.language = language;
    document.created = QDateTime::currentDateTimeUtc();
    document.tracks = tracks;
    document.segments = segments;
    const QString requested = m_settings ? m_settings->transcriptionLanguage() : QString();
    if (document.language.isEmpty() && requested != QLatin1String("auto"))
        document.language = requested;
    for (Transcript::TrackInfo &track : document.tracks) {
        if (track.language.isEmpty())
            track.language = document.language;
    }
    std::sort(document.segments.begin(), document.segments.end(),
              [](const Transcript::Segment &a, const Transcript::Segment &b) {
                  if (a.startMs != b.startMs)
                      return a.startMs < b.startMs;
                  return a.track < b.track;
              });

    QString failure = error;
    if (!document.segments.isEmpty()) {
        QString writeError;
        if (!writeArtifactFiles(m_filePath, document, &writeError) && failure.isEmpty())
            failure = tr("The transcript could not be written: %1").arg(writeError);
    }

    m_document = document;
    m_trackFilter.clear();
    refreshTranslations();
    emit tracksChanged();
    emit filterChanged();
    if (!document.segments.isEmpty()) {
        ++m_transcriptRevision;
        emit transcriptRevisionChanged();
    }

    if (!failure.isEmpty()) {
        setProgress(0, QString());
        setError(failure);
        setState(QStringLiteral("failed"));
        if (m_background)
            setViewerOpen(true);
        emit finished(m_filePath, false, failure);
        return;
    }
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
    setStatus(tr("Saved %1").arg(QFileInfo(Transcript::artifactPath(
                                 m_filePath, QStringLiteral("srt"))).fileName()));
    emit finished(m_filePath, true,
                  tr("Transcript saved next to the recording as %1")
                      .arg(QFileInfo(Transcript::artifactPath(
                              m_filePath, QStringLiteral("srt"))).fileName()));
}

void TranscriptionController::cancel()
{
    if (!m_consentHost.isEmpty()) {
        cancelUpload();
        return;
    }
    if (m_remote && m_remote->busy()) {
        m_remote->cancel();
        return;
    }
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
    // The track picker's Cancel is a real way out. Nothing was started there,
    // so leaving the state is the whole cancel; without this the button did
    // nothing and the window stayed in the picker.
    if (m_state == QLatin1String("choose")) {
        m_pendingTracks.clear();
        m_trackChoices.clear();
        emit tracksChanged();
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
    m_background = false;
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
    refreshTranslations();
    emit tracksChanged();
    emit filterChanged();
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
    const QVariantMap entry = list[row].toMap();
    QStringList texts;
    const QVariantList lines = entry.value(QStringLiteral("lines")).toList();
    for (const QVariant &value : lines) {
        const QString text = value.toMap().value(QStringLiteral("text")).toString();
        if (!text.isEmpty())
            texts.append(text);
    }
    if (texts.isEmpty()) {
        const QString text = entry.value(QStringLiteral("text")).toString();
        if (!text.isEmpty())
            texts.append(text);
    }
    if (texts.isEmpty())
        return;
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(texts.join(QLatin1Char('\n')));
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
