#include "TranscriptTranslator.h"

#include "Settings.h"
#include "TranscriptDocument.h"
#include "ocr/Translator.h"
#include "translate/TranslationEngine.h"
#include "translate/TextGuards.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>

#include <algorithm>

namespace {

constexpr int kRetryDelayMs = 700;

// A sample in the direction the target implies, so setupError() names the
// pack that is really missing instead of "unsupported pair".
QString sampleForTarget(const QString &target)
{
    const bool english = target.contains(QStringLiteral("english"), Qt::CaseInsensitive)
                         || target.contains(QStringLiteral("英文"))
                         || target.contains(QStringLiteral("英语"))
                         || target.contains(QStringLiteral("英語"));
    return english ? QStringLiteral("你好") : QStringLiteral("Hello");
}

// QSaveFile commits atomically: a reader never sees a half-written sidecar,
// and a failed write leaves the previous file (if any) in place.
QString writeTextFile(const QString &path, const QString &text)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return QStringLiteral("%1: %2").arg(path, file.errorString());
    const QByteArray bytes = text.toUtf8();
    if (file.write(bytes) != bytes.size()) {
        const QString error = QStringLiteral("%1: %2").arg(path, file.errorString());
        file.cancelWriting();
        return error;
    }
    if (!file.commit())
        return QStringLiteral("%1: %2").arg(path, file.errorString());
    return {};
}

} // namespace

TranscriptTranslator::TranscriptTranslator(Settings *settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_engine(new TranslationEngine(settings, this))
{
}

TranscriptTranslator::~TranscriptTranslator()
{
    if (m_engine)
        m_engine->cancel();
}

bool TranscriptTranslator::configured() const
{
    return m_engine && m_engine->configured();
}

QString TranscriptTranslator::configurationHint() const
{
    if (!m_engine || !m_settings)
        return {};
    const QString target = m_settings->translationTarget();
    return m_engine->setupError(sampleForTarget(target), target);
}

QString TranscriptTranslator::sourceLanguageName() const
{
    return Transcript::languageDisplayName(m_sourceLanguage);
}

QString TranscriptTranslator::numberedPrompt(const QString &target,
                                             const QString &sourceLanguage)
{
    QString prompt = QStringLiteral(
        "You are a translation engine. The user sends numbered lines from a video transcript. "
        "Translate every line into %1. Answer with the same number of lines and the same "
        "numbering, one numbered line per input line, never merged and never split, even when "
        "an input line is a single word or a number. The text may be in another language; "
        "translate it and never return an input line unchanged. Start the answer with \"1.\" "
        "and keep the lines in order. Return only the numbered translation, with no "
        "explanation, notes, quotation marks, markdown or code fences.")
        .arg(target);
    if (!sourceLanguage.trimmed().isEmpty())
        prompt += QStringLiteral(" The source language is %1.").arg(sourceLanguage.trimmed());
    return prompt;
}

QString TranscriptTranslator::failedRanges(const QVector<int> &segments)
{
    if (segments.isEmpty())
        return {};
    QVector<int> sorted = segments;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    QStringList ranges;
    int first = -1;
    int previous = -1;
    const auto flush = [&ranges, &first, &previous] {
        if (first < 0)
            return;
        ranges.append(first == previous
                          ? QString::number(first + 1)
                          : QStringLiteral("%1-%2").arg(first + 1).arg(previous + 1));
    };
    for (const int line : sorted) {
        if (first < 0) {
            first = previous = line;
            continue;
        }
        if (line == previous + 1) {
            previous = line;
            continue;
        }
        flush();
        first = previous = line;
    }
    flush();
    return ranges.join(QStringLiteral(", "));
}

void TranscriptTranslator::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void TranscriptTranslator::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit stateChanged();
}

void TranscriptTranslator::setProgress()
{
    // Items, not requests: a merge or a drop makes the job re-plan its batches,
    // so the number of requests is not known while it runs. Progress must never
    // go backwards, and an item is the only unit that does not change.
    m_progress = m_items.isEmpty() ? 0.0
                                   : qreal(m_itemsDone) / qreal(m_items.size());
    emit progressChanged();
}

void TranscriptTranslator::resetJob()
{
    ++m_seq;
    if (m_engine)
        m_engine->cancel();
    m_statusText.clear();
    m_error.clear();
    m_warning.clear();
    m_target.clear();
    m_sourceLanguage.clear();
    m_track.clear();
    m_privacyHost.clear();
    m_recordingPath.clear();
    m_sourceTranscript.clear();
    m_sidecarPath.clear();
    m_srtPath.clear();
    m_vttPath.clear();
    m_translatedSrtPath.clear();
    m_translatedVttPath.clear();
    m_segments.clear();
    m_items.clear();
    m_paragraphs.clear();
    m_itemTranslations.clear();
    m_chunks.clear();
    m_failedSegments.clear();
    m_lastChunkError.clear();
    m_sawEcho = false;
    m_progress = 0;
    m_chunkCount = 0;
    m_chunksDone = 0;
    m_itemsDone = 0;
    m_splitBudget = 0;
    setState(QStringLiteral("idle"));
    emit progressChanged();
    emit privacyChanged();
}

void TranscriptTranslator::fail(const QString &message)
{
    m_error = message;
    m_warning.clear();
    m_statusText.clear();
    m_progress = 0;
    setState(QStringLiteral("failed"));
    emit progressChanged();
    emit finished(QString(), false, message);
}

bool TranscriptTranslator::holdForPrivacy()
{
    if (!m_settings || !m_engine)
        return false;
    // Only a request that really leaves the machine asks. The built-in engine
    // (and Auto with an installed pack) keeps the transcript local.
    const QString sample = m_segments.isEmpty() ? QString() : m_segments.first().text;
    if (m_engine->backendFor(sample, m_target) != TranslationEngine::Backend::Remote)
        return false;
    const QUrl endpoint = Translator::endpointUrl(m_settings->translationEndpoint());
    const QString host = endpoint.host();
    if (host.isEmpty() || Translator::isLocalEndpoint(endpoint)
        || host == m_settings->translationPrivacyHost()) {
        return false;
    }
    m_privacyHost = host;
    m_statusText = tr("Waiting for permission to send the transcript to %1").arg(host);
    emit privacyChanged();
    emit stateChanged();
    return true;
}

// lupdate treats a member function named `translate` as a translation function
// and loses the class context, leaving every tr() in it out of the catalogs.
// The explicit qualification below is what keeps these strings translatable.
bool TranscriptTranslator::translate(const QString &recordingPath, const QString &target,
                                     const QString &track)
{
    if (!m_privacyHost.isEmpty()) {
        m_error = TranscriptTranslator::tr(
            "A subtitle translation is already waiting for permission");
        emit stateChanged();
        return false;
    }
    if (working()) {
        m_error = TranscriptTranslator::tr("A subtitle translation is already running");
        emit stateChanged();
        return false;
    }
    const QString chosen = target.trimmed();
    if (chosen.isEmpty()) {
        resetJob();
        fail(TranscriptTranslator::tr("Choose a target language"));
        return false;
    }
    if (recordingPath.trimmed().isEmpty()) {
        resetJob();
        fail(TranscriptTranslator::tr("There is no recording to translate"));
        return false;
    }

    resetJob();
    if (!configured()) {
        const QString hint = m_engine
                                 ? m_engine->setupError(sampleForTarget(chosen), chosen)
                                 : QString();
        fail(hint.isEmpty()
                 ? TranscriptTranslator::tr(
                       "Set the translation endpoint and model in Settings > General")
                 : hint);
        return false;
    }

    m_recordingPath = QFileInfo(recordingPath).absoluteFilePath();
    m_target = chosen;
    m_track = track.trimmed();
    m_sourceTranscript = sourceTranscriptPath();

    QFile json(m_sourceTranscript);
    if (!json.open(QIODevice::ReadOnly)) {
        fail(TranscriptTranslator::tr("There is no transcript for this recording yet."));
        return false;
    }
    const QByteArray jsonBytes = json.readAll();
    json.close();
    Transcript::Document document;
    QString parseError;
    if (!Transcript::fromJson(jsonBytes, &document, &parseError)) {
        fail(TranscriptTranslator::tr("The transcript could not be read: %1").arg(parseError));
        return false;
    }

    m_sourceLanguage = document.language;
    if (!m_track.isEmpty()) {
        for (const Transcript::TrackInfo &info : document.tracks) {
            if (info.title == m_track && !info.language.trimmed().isEmpty()) {
                m_sourceLanguage = info.language;
                break;
            }
        }
    }

    for (const Transcript::Segment &segment : document.segments) {
        if (!m_track.isEmpty() && segment.track != m_track)
            continue;
        if (segment.text.trimmed().isEmpty())
            continue;
        m_segments.append(segment);
    }
    if (m_segments.isEmpty()) {
        fail(m_track.isEmpty()
                 ? TranscriptTranslator::tr("There is no transcript text to translate.")
                 : TranscriptTranslator::tr(
                       "No subtitles were found on the selected audio track."));
        return false;
    }
    // A configured store is not the same as a pack that covers this target:
    // Built-in only speaks Chinese to English and back, and Auto may have no
    // endpoint behind it. Name the real gap before any request is built.
    if (m_engine
        && m_engine->backendFor(m_segments.first().text, m_target)
               == TranslationEngine::Backend::None) {
        fail(m_engine->setupError(m_segments.first().text, m_target));
        return false;
    }

    QStringList itemTexts;
    for (int i = 0; i < m_segments.size(); ++i) {
        const QStringList parts = Translator::splitLongLine(
            m_segments.at(i).text.trimmed(), Translator::kItemTokenBudget);
        for (const QString &part : parts) {
            m_items.append(Item{i, part, m_segments.at(i).track});
            itemTexts.append(part);
        }
    }
    if (m_items.isEmpty()) {
        fail(TranscriptTranslator::tr("There is no transcript text to translate."));
        return false;
    }

    // The remote models reflow mid-sentence cues into paragraphs, so their
    // request unit is the sentence. The built-in model does not: it returns
    // exactly one line per input line, and translating each cue on its own
    // keeps the subtitle's text length and timing tied to its own cue instead
    // of cutting one translated sentence at character ratios.
    const bool perCue = m_engine
                        && m_engine->backendFor(m_segments.first().text, m_target)
                               == TranslationEngine::Backend::Local;
    if (perCue) {
        m_paragraphs.reserve(m_items.size());
        for (int i = 0; i < m_items.size(); ++i) {
            SubtitleParagraphs::Paragraph paragraph;
            paragraph.items.append(i);
            m_paragraphs.append(paragraph);
        }
    } else {
        // One numbered line per SENTENCE, not per cue: see SubtitleParagraphs.h.
        m_paragraphs = SubtitleParagraphs::group(m_items);
    }
    QStringList paragraphTexts;
    paragraphTexts.reserve(m_paragraphs.size());
    for (const SubtitleParagraphs::Paragraph &paragraph : m_paragraphs) {
        QStringList parts;
        parts.reserve(paragraph.items.size());
        for (const int itemIndex : paragraph.items)
            parts.append(m_items.at(itemIndex).text);
        paragraphTexts.append(parts.join(QLatin1Char(' ')));
    }
    int paragraphCursor = 0;
    for (const QStringList &texts :
         Translator::chunkTexts(paragraphTexts, Translator::kRequestTokenBudget)) {
        Chunk chunk;
        chunk.paragraphs.reserve(texts.size());
        for (int i = 0; i < texts.size(); ++i)
            chunk.paragraphs.append(paragraphCursor++);
        m_chunks.append(chunk);
    }
    m_itemTranslations = QVector<QString>(m_items.size());
    m_chunkCount = m_chunks.size();
    m_chunksDone = 0;
    m_itemsDone = 0;
    // A provider that merges lines costs extra requests until the batch size it
    // can follow is found. One extra request per input line is the ceiling;
    // past it a failing batch is reported instead of split again.
    m_splitBudget = qMax(8, m_items.size());
    setProgress();

    if (holdForPrivacy()) {
        // Keep the prepared job; confirmPrivacy() starts it without re-reading
        // anything, so a dialog that reopens cannot translate a different file.
        return true;
    }
    startPreparedJob();
    return true;
}

void TranscriptTranslator::startPreparedJob()
{
    ++m_seq;
    m_chunksDone = 0;
    m_itemsDone = 0;
    m_progress = 0;
    m_statusText = tr("Translating subtitles...");
    setState(QStringLiteral("working"));
    emit progressChanged();
    requestNextChunk();
}

void TranscriptTranslator::splitChunk(const Chunk &chunk)
{
    // The request unit is already the model's own (a sentence), so a count
    // mismatch means it merged two SENTENCES. Halve the sentence list: a
    // one-sentence request has nothing left to merge with.
    const int limit = qMax(1, (chunk.paragraphs.size() + 1) / 2);
    QVector<Chunk> replanned;
    const auto append = [&replanned, limit](const QVector<int> &paragraphs) {
        for (int i = 0; i < paragraphs.size(); i += limit) {
            Chunk piece;
            piece.paragraphs = paragraphs.mid(i, qMin(limit, paragraphs.size() - i));
            replanned.append(piece);
        }
    };
    append(chunk.paragraphs);
    // Everything still queued is re-cut too: one merge proves the planned list
    // is too long for this provider, and re-trying the rest at the old size
    // would just repeat the same failure.
    for (const Chunk &rest : m_chunks)
        append(rest.paragraphs);
    m_chunks = replanned;
}

void TranscriptTranslator::requestNextChunk()
{
    if (m_chunks.isEmpty()) {
        finishJob();
        return;
    }
    // The queue head is the next request; the queue itself is the remaining
    // plan, so a split can re-cut it without touching what already succeeded.
    const Chunk chunk = m_chunks.takeFirst();
    QStringList texts;
    QVector<int> chunkItems;
    for (const int paragraphIndex : chunk.paragraphs) {
        const SubtitleParagraphs::Paragraph &paragraph = m_paragraphs.at(paragraphIndex);
        QStringList parts;
        parts.reserve(paragraph.items.size());
        for (const int itemIndex : paragraph.items) {
            parts.append(m_items.at(itemIndex).text);
            chunkItems.append(itemIndex);
        }
        texts.append(parts.join(QLatin1Char(' ')));
    }
    const int batch = m_chunksDone + 1;
    const int total = m_chunksDone + 1 + int(m_chunks.size());
    setStatus(tr("Translating batch %1 of %2...").arg(batch).arg(total));

    const quint64 seq = m_seq;
    TranslationEngine::Request request;
    request.kind = TranslationEngine::Request::Numbered;
    request.target = m_target;
    request.lines = texts;
    request.systemPrompt = numberedPrompt(m_target, sourceLanguageName());
    m_engine->translate(
        request, TranslationEngine::Delta(),
        [this, seq, chunk, texts, chunkItems, batch,
         total](const QString &body, const QStringList &lines, const QString &error,
                bool retryable) {
            if (seq != m_seq)
                return;
            if (!error.isEmpty()) {
                if (retryable && !chunk.retried) {
                    Chunk again = chunk;
                    again.retried = true;
                    m_chunks.prepend(again);
                    setStatus(tr("Retrying batch %1 of %2...").arg(batch).arg(total));
                    QTimer::singleShot(kRetryDelayMs, this, [this, seq] {
                        if (seq == m_seq)
                            requestNextChunk();
                    });
                    return;
                }
                markChunkFailed(chunkItems, error);
                m_itemsDone += chunkItems.size();
                ++m_chunksDone;
                setProgress();
                requestNextChunk();
                return;
            }
            QString parseError;
            // The built-in engine already answers one line per input; the
            // remote path still has to parse its numbered text.
            const QStringList parsed =
                lines.isEmpty() ? Translator::parseNumberedLines(body, texts.size(), &parseError)
                                : lines;
            if (parsed.size() != texts.size()) {
                // A merged or dropped sentence cannot be mapped back, so re-ask
                // for a shorter list instead of guessing; transport errors keep
                // their single retry above.
                if (chunk.paragraphs.size() > 1 && m_splitBudget > 0) {
                    --m_splitBudget;
                    splitChunk(chunk);
                    requestNextChunk();
                    return;
                }
                markChunkFailed(chunkItems,
                                parseError.isEmpty()
                                    ? tr("The translation service did not keep the line numbering")
                                    : parseError);
                m_itemsDone += chunkItems.size();
                ++m_chunksDone;
                setProgress();
                requestNextChunk();
                return;
            }
            // One translated sentence per paragraph: split it back over the cues
            // it came from, by their share of the source text. A cue whose piece
            // is empty (a sentence with fewer words than cues) stays untranslated
            // and is reported, never filled with invented text.
            for (int i = 0; i < chunk.paragraphs.size(); ++i) {
                const SubtitleParagraphs::Paragraph &paragraph =
                    m_paragraphs.at(chunk.paragraphs.at(i));
                QStringList parts;
                QVector<int> weights;
                parts.reserve(paragraph.items.size());
                weights.reserve(paragraph.items.size());
                for (const int itemIndex : paragraph.items) {
                    parts.append(m_items.at(itemIndex).text);
                    weights.append(SubtitleParagraphs::contentWidth(m_items.at(itemIndex).text));
                }
                const QString sourceText = parts.join(QLatin1Char(' '));
                const QString line = parsed.at(i);
                if (TextGuards::looksUnchanged(sourceText, line)) {
                    m_sawEcho = true;
                    continue;
                }
                const QStringList pieces = SubtitleParagraphs::split(line, weights);
                for (int j = 0; j < paragraph.items.size(); ++j)
                    m_itemTranslations[paragraph.items.at(j)] = pieces.value(j);
            }
            m_itemsDone += chunkItems.size();
            ++m_chunksDone;
            setProgress();
            requestNextChunk();
        });
}

void TranscriptTranslator::markChunkFailed(const QVector<int> &itemIndexes,
                                           const QString &reason)
{
    for (const int itemIndex : itemIndexes) {
        const int segment = m_items.at(itemIndex).segment;
        if (!m_failedSegments.contains(segment))
            m_failedSegments.append(segment);
    }
    std::sort(m_failedSegments.begin(), m_failedSegments.end());
    m_lastChunkError = reason;
}

void TranscriptTranslator::finishJob()
{
    QVector<QStringList> translations(m_segments.size());
    QVector<bool> complete(m_segments.size(), true);
    for (int i = 0; i < m_items.size(); ++i) {
        const int segment = m_items.at(i).segment;
        const QString text = m_itemTranslations.value(i).trimmed();
        if (text.isEmpty()) {
            complete[segment] = false;
            continue;
        }
        translations[segment].append(text);
    }

    QVector<Bilingual::Segment> output;
    output.reserve(m_segments.size());
    int translatedCount = 0;
    for (int i = 0; i < m_segments.size(); ++i) {
        const Transcript::Segment &source = m_segments.at(i);
        Bilingual::Segment segment;
        segment.startMs = source.startMs;
        segment.endMs = source.endMs;
        segment.source = source.text;
        segment.track = source.track;

        QString translation;
        bool ok = complete.value(i, false) && !translations.at(i).isEmpty();
        if (ok) {
            translation = translations.at(i).join(QLatin1Char(' '));
            if (TextGuards::looksUnchanged(source.text, translation)) {
                ok = false; // an echo is not a translation
                m_sawEcho = true;
            }
        }
        segment.translated = ok;
        segment.translation = ok ? translation : QString();
        if (ok) {
            ++translatedCount;
        } else if (!m_failedSegments.contains(i)) {
            m_failedSegments.append(i);
        }
        output.append(segment);
    }
    std::sort(m_failedSegments.begin(), m_failedSegments.end());

    if (translatedCount == 0) {
        fail(tr("No line was translated. %1").arg(lastFailureReason()));
        return;
    }
    finishWithFiles(output);
}

void TranscriptTranslator::finishWithFiles(const QVector<Bilingual::Segment> &segments)
{
    Bilingual::Document document;
    document.recording = m_recordingPath;
    document.sourceTranscript = m_sourceTranscript;
    document.sourceLanguage = m_sourceLanguage;
    document.target = m_target;
    document.targetTag = Bilingual::languageTag(m_target);
    const bool builtIn =
        m_engine && !m_segments.isEmpty()
        && m_engine->backendFor(m_segments.first().text, m_target)
               == TranslationEngine::Backend::Local;
    document.model = builtIn ? QStringLiteral("built-in")
                             : (m_settings ? m_settings->translationModel().trimmed() : QString());
    document.endpointHost =
        builtIn ? QString()
                : (m_settings ? Translator::endpointUrl(m_settings->translationEndpoint()).host()
                              : QString());
    document.created = QDateTime::currentDateTimeUtc();
    document.track = m_track;
    document.segments = segments;

    const QString sidecar = Bilingual::sidecarPath(m_recordingPath, m_target);
    const QString srt = Bilingual::bilingualPath(m_recordingPath, m_target, QStringLiteral("srt"));
    const QString vtt = Bilingual::bilingualPath(m_recordingPath, m_target, QStringLiteral("vtt"));
    // BL4: the same translation as a one-line-per-cue file, so a player can
    // show the target language alone. "<stem>.<tag>.translated.srt" and not
    // "<stem>.<tag>.srt", which is another recording's source transcript when
    // a file is literally called "<stem>.<tag>.mp4".
    const QString translatedSrt =
        Bilingual::translatedPath(m_recordingPath, m_target, QStringLiteral("srt"));
    const QString translatedVtt =
        Bilingual::translatedPath(m_recordingPath, m_target, QStringLiteral("vtt"));
    if (sidecar.isEmpty() || srt.isEmpty() || vtt.isEmpty()
        || translatedSrt.isEmpty() || translatedVtt.isEmpty()) {
        fail(tr("Could not build the translation file names"));
        return;
    }

    const bool hadSidecar = QFileInfo::exists(sidecar);
    const bool hadSrt = QFileInfo::exists(srt);
    const bool hadVtt = QFileInfo::exists(vtt);
    const bool hadTranslatedSrt = QFileInfo::exists(translatedSrt);
    const bool hadTranslatedVtt = QFileInfo::exists(translatedVtt);
    QString writeError = writeTextFile(sidecar, Bilingual::toJson(document));
    if (writeError.isEmpty())
        writeError = writeTextFile(srt, Bilingual::toBilingualSrt(document.segments));
    if (writeError.isEmpty())
        writeError = writeTextFile(vtt, Bilingual::toBilingualVtt(document.segments));
    if (writeError.isEmpty())
        writeError =
            writeTextFile(translatedSrt, Bilingual::toTranslatedSrt(document.segments));
    if (writeError.isEmpty())
        writeError =
            writeTextFile(translatedVtt, Bilingual::toTranslatedVtt(document.segments));
    if (!writeError.isEmpty()) {
        // Only remove what this run created; a previous good file stays.
        if (!hadSidecar)
            QFile::remove(sidecar);
        if (!hadSrt)
            QFile::remove(srt);
        if (!hadVtt)
            QFile::remove(vtt);
        if (!hadTranslatedSrt)
            QFile::remove(translatedSrt);
        if (!hadTranslatedVtt)
            QFile::remove(translatedVtt);
        fail(tr("Could not save the translation: %1").arg(writeError));
        return;
    }

    m_sidecarPath = sidecar;
    m_srtPath = srt;
    m_vttPath = vtt;
    m_translatedSrtPath = translatedSrt;
    m_translatedVttPath = translatedVtt;
    m_error.clear();
    m_progress = 1.0;
    if (!m_failedSegments.isEmpty()) {
        m_warning = tr("Lines %1 did not translate: %2")
                        .arg(failedRanges(m_failedSegments), lastFailureReason());
    } else {
        m_warning.clear();
    }
    m_statusText = tr("Saved %1 and %2")
                       .arg(QFileInfo(srt).fileName(), QFileInfo(vtt).fileName());
    setState(QStringLiteral("done"));
    emit progressChanged();
    emit finished(sidecar, true, m_statusText);
}

QString TranscriptTranslator::lastFailureReason() const
{
    if (!m_lastChunkError.isEmpty())
        return m_lastChunkError;
    if (m_sawEcho)
        return tr("the translation service returned the source text");
    return tr("the translation service did not answer");
}

QString TranscriptTranslator::sourceTranscriptPath() const
{
    return Transcript::artifactPath(m_recordingPath, QStringLiteral("transcript.json"));
}

void TranscriptTranslator::confirmPrivacy()
{
    if (m_privacyHost.isEmpty())
        return;
    if (m_settings)
        m_settings->setTranslationPrivacyHost(m_privacyHost);
    m_privacyHost.clear();
    emit privacyChanged();
    startPreparedJob();
}

void TranscriptTranslator::cancelPrivacy()
{
    if (m_privacyHost.isEmpty())
        return;
    resetJob();
}

void TranscriptTranslator::clearResult()
{
    if (working() || !m_privacyHost.isEmpty())
        return;
    resetJob();
}

void TranscriptTranslator::cancel()
{
    if (!working() && m_privacyHost.isEmpty())
        return;
    ++m_seq;
    if (m_engine)
        m_engine->cancel();
    m_privacyHost.clear();
    m_error.clear();
    m_warning.clear();
    m_sidecarPath.clear();
    m_srtPath.clear();
    m_vttPath.clear();
    m_translatedSrtPath.clear();
    m_translatedVttPath.clear();
    m_segments.clear();
    m_items.clear();
    m_paragraphs.clear();
    m_itemTranslations.clear();
    m_chunks.clear();
    m_failedSegments.clear();
    m_lastChunkError.clear();
    m_sawEcho = false;
    m_chunkCount = 0;
    m_chunksDone = 0;
    m_itemsDone = 0;
    m_splitBudget = 0;
    m_progress = 0;
    m_statusText = tr("Translation cancelled.");
    setState(QStringLiteral("cancelled"));
    emit progressChanged();
    emit privacyChanged();
    emit finished(QString(), false, m_statusText);
}
