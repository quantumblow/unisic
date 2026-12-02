#pragma once

#include <QString>
#include <QVector>

// SRT, WebVTT and plain-text output for a finished transcript. Pure formatting,
// so the shapes are unit tested without a model or an audio file.
namespace Transcript {

struct Segment {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
    QString track;   // empty when the recording has one track
};

// "00:01:02,250" (comma) for SRT, "00:01:02.250" (dot) for WebVTT.
QString timestamp(qint64 ms, QLatin1Char separator);

QString toSrt(const QVector<Segment> &segments);
QString toVtt(const QVector<Segment> &segments);
// "[00:01:02] [Microphone] text", one line per segment.
QString toPlainText(const QVector<Segment> &segments);

// The display name of a transcript's language: "en" -> "English", "zh_CN" ->
// "Chinese", an unknown short code upper-cased, anything longer kept as sent.
// Shared by the transcript window and the bilingual translator so the two do
// not word the same detected language differently.
QString languageDisplayName(const QString &code);

// Splits a whole chunk's text into cue-sized segments with proportional
// timing. Remote services that answer with only {text} (SiliconFlow) otherwise
// produce one subtitle spanning the whole 10-minute chunk. Sentences are cut at
// terminal punctuation; a sentence longer than maxChars is cut at a space (or
// hard for CJK). Timing is proportional to character count, with a minimum per
// cue when the chunk is long enough. The input's track is copied to every cue.
QVector<Segment> splitIntoCues(const QString &text, qint64 startMs, qint64 endMs,
                               const QString &track = {}, int maxChars = 80,
                               qint64 minCueMs = 1000);

} // namespace Transcript
