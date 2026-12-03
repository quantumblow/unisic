#pragma once

#include <QChar>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>

// Sentence-level translation units for subtitles.
//
// Why this exists: ASR cuts cues mid-sentence, and a model asked for one
// numbered line per CUE reflows the fragments into what it sees as the natural
// unit - the sentence. Measured with translategemma:12b on a local Ollama: six
// mid-sentence cues came back as three numbered paragraphs, and the strict
// parser could not map that back, so the whole translation failed. No amount of
// parsing can split a merged paragraph at the right cue boundaries, and asking
// the same request again at temperature 0 returns the same answer.
//
// So the request unit is the model's unit: consecutive fragment cues are
// grouped into one numbered line per sentence, and the translated sentence is
// split back over the cues it came from by their share of the source text. Cue
// timestamps are never touched; only the text a cue shows changes, which is
// exactly what a human subtitler does when one translated sentence has to fill
// several cue slots.
//
// Complete-sentence transcripts (each cue already ends a sentence) group 1:1 and
// behave exactly like a per-cue translation. The grouping is a heuristic on
// punctuation and size, not a re-segmentation: a cue never disappears, and a
// translation piece is never dropped unless the sentence is too short to split.
namespace SubtitleParagraphs {

// One text unit of the job: a whole cue, or a piece of an over-long cue.
struct Item {
    int segment = 0;   // index into the transcript's segments
    QString text;
    QString track;     // audio track label, empty on a single-track recording
};

// One numbered line of the request: consecutive Items that form a sentence.
struct Paragraph {
    QVector<int> items;   // indices into the Items vector
};

inline bool isTerminalPunctuation(QChar c)
{
    return c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?')
           || c == QChar(0x3002)     // 。
           || c == QChar(0xFF01)     // ！
           || c == QChar(0xFF1F)     // ？
           || c == QChar(0x2026);    // …
}

inline bool isClausePunctuation(QChar c)
{
    return c == QLatin1Char(',') || c == QLatin1Char(';') || c == QLatin1Char(':')
           || c == QChar(0xFF0C)     // ，
           || c == QChar(0xFF1B)     // ；
           || c == QChar(0x3001)     // 、
           || c == QChar(0xFF1A);    // ：
}

// True when the text ends a sentence, ignoring closing quotes/brackets and
// whitespace: "Thanks!" and "好的。」" both end one.
inline bool endsSentence(const QString &text)
{
    static const QString closers = QStringLiteral("\"')]}»”’」』〕】》）");
    QString trimmed = text.trimmed();
    while (!trimmed.isEmpty()
           && (trimmed.back().isSpace() || closers.contains(trimmed.back())))
        trimmed.chop(1);
    return !trimmed.isEmpty() && isTerminalPunctuation(trimmed.back());
}

// Approximate speaking time of a cue: its non-space character count. The source
// of one transcript is one language, so for the ratio between two cues of the
// same sentence this is both script-independent and good enough; a mixed-script
// cue is a corner case.
inline int contentWidth(const QString &text)
{
    int width = 0;
    for (const QChar c : text) {
        if (!c.isSpace())
            ++width;
    }
    return width;
}

// Group consecutive items into one paragraph per sentence. A paragraph closes
// after an item that ends a sentence, when it already holds `maxSegments`
// different cues, or when adding the next item would pass `maxChars` (a run-on
// transcription with no punctuation still has to fit one request line). Items of
// the SAME cue are never separated, so an over-long cue stays in one paragraph:
// its own translation is split internally by splitLongLine, not here.
inline QVector<Paragraph> group(const QVector<Item> &items, int maxSegments = 6,
                                int maxChars = 1200)
{
    QVector<Paragraph> out;
    Paragraph current;
    int currentChars = 0;
    int currentSegments = 0;
    int lastSegment = -1;
    QString lastTrack;
    const auto flush = [&out, &current, &currentChars, &currentSegments, &lastSegment,
                        &lastTrack] {
        if (current.items.isEmpty())
            return;
        out.append(current);
        current = Paragraph{};
        currentChars = 0;
        currentSegments = 0;
        lastSegment = -1;
        lastTrack.clear();
    };
    for (int i = 0; i < items.size(); ++i) {
        const Item &item = items.at(i);
        const bool sameSegment = !current.items.isEmpty() && item.segment == lastSegment;
        // A paragraph never spans two audio tracks: their cues are different
        // speakers/languages, and one sentence cannot mix them.
        const bool trackChanged = !current.items.isEmpty() && item.track != lastTrack;
        // Items of one cue are never separated: an over-long cue keeps its own
        // paragraph and is split internally, not at a sentence boundary here.
        const bool full = !current.items.isEmpty() && !sameSegment
                          && (currentSegments >= maxSegments
                              || currentChars + contentWidth(item.text) > maxChars);
        if (trackChanged || full)
            flush();
        const bool first = current.items.isEmpty();
        if (first) {
            lastSegment = item.segment;
            lastTrack = item.track;
        }
        current.items.append(i);
        currentChars += contentWidth(item.text);
        if (first || !sameSegment)
            ++currentSegments;
        if (endsSentence(item.text))
            flush();
    }
    flush();
    return out;
}

// Split a translated sentence over the cues it came from, in order, by their
// share of the source width. A break prefers sentence punctuation, then clause
// punctuation, then a space, and only then a hard character cut: a subtitle may
// lead or lag its cue slightly, but it should not cut a clause in half when a
// comma is a character away. Every piece is trimmed; a piece can be empty when
// the translation has fewer words than the paragraph has cues, which the caller
// reports as an untranslated cue instead of inventing text.
inline QStringList split(const QString &translated, const QVector<int> &weights)
{
    const QString text = translated.trimmed();
    if (weights.size() <= 1 || text.isEmpty())
        return {text};

    int total = 0;
    for (const int weight : weights)
        total += qMax(0, weight);
    if (total <= 0)
        total = int(weights.size());

    const int length = int(text.size());
    const bool hasHan = std::any_of(text.begin(), text.end(), [](QChar c) {
        return c.script() == QChar::Script_Han;
    });
    QVector<int> bounds;
    int cumulative = 0;
    for (int i = 0; i + 1 < weights.size() && bounds.size() + 1 < weights.size(); ++i) {
        cumulative += qMax(0, weights.at(i));
        int target = int(qRound(qreal(length) * cumulative / total));
        target = qBound(1, target, length - 1);
        if (!bounds.isEmpty())
            target = qMax(target, bounds.last() + 1);
        if (target >= length)
            break;

        // The nearest break of the best class wins; ties favour the earlier
        // break so the pieces keep the sentence's order.
        const int window = qMax(4, length / (int(weights.size()) * 3));
        int chosen = target;
        bool found = false;
        for (int priority = 0; priority < 3 && !found; ++priority) {
            int best = -1;
            int bestDistance = window + 1;
            for (int d = 0; d <= window; ++d) {
                const int probes[2] = {target - d, target + d};
                for (const int p : probes) {
                    if (p < 1 || p >= length || p <= (bounds.isEmpty() ? 0 : bounds.last()))
                        continue;
                    const QChar previous = text.at(p - 1);
                    const bool ok = priority == 0 ? isTerminalPunctuation(previous)
                                     : priority == 1 ? isClausePunctuation(previous)
                                                     : previous.isSpace();
                    if (!ok)
                        continue;
                    const int distance = qAbs(p - target);
                    if (distance < bestDistance) {
                        best = p;
                        bestDistance = distance;
                    }
                }
            }
            if (best > 0) {
                chosen = best;
                found = true;
            }
        }
        if (!found) {
            // No boundary in the proportional window. Search the whole text
            // for the nearest space before falling back to a hard cut: the
            // old `break` here left the rest of the sentence on one cue and
            // every later cue empty, which is what made bilingual rows look
            // shifted (measured on a six-cue punctuation-free ASR paragraph).
            const int lower = bounds.isEmpty() ? 1 : bounds.last() + 1;
            int best = -1;
            int bestDistance = length + 1;
            for (int p = lower; p < length; ++p) {
                if (!text.at(p - 1).isSpace())
                    continue;
                const int distance = qAbs(p - target);
                if (distance < bestDistance) {
                    best = p;
                    bestDistance = distance;
                }
            }
            if (best > 0) {
                chosen = best;
            } else if (text.contains(QLatin1Char(' ')) && !hasHan) {
                // A spaced script with no boundary left: keep the word whole
                // and leave the remaining cues to the source fallback.
                break;
            }
            // CJK can break between characters, so a Chinese answer (even one
            // with spaces between clauses) still fills every cue instead of
            // leaving the tail empty.
        }
        const int next = qBound(1, chosen, length - 1);
        if (!bounds.isEmpty() && next <= bounds.last())
            break;
        bounds.append(next);
    }

    QStringList pieces;
    int start = 0;
    for (const int bound : bounds) {
        pieces.append(text.mid(start, bound - start).trimmed());
        start = bound;
    }
    pieces.append(text.mid(start).trimmed());
    while (pieces.size() < weights.size())
        pieces.append(QString());
    return pieces;
}

} // namespace SubtitleParagraphs
