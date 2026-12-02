#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

#include "TranscriptWriter.h"

// BL1's pure half: the language tag that names the sidecar, the two bilingual
// writers, the sidecar format and the files a recording's translation owns.
//
// The source transcript is never rewritten. A translation lands beside it as
// "<stem>.<tag>.transcript.json" (the sidecar, self-contained: it carries the
// source text too) and the two portable files every player understands,
// "<stem>.<tag>.bilingual.srt" and ".vtt". Everything here is string and path
// arithmetic, so the shapes are tested without a network, a model or an
// engine. The job that fills them lives in TranscriptTranslator.
//
// BL2 adds the viewing half: discovering the sidecars beside a recording and
// turning the source segments plus one sidecar into the rows the transcript
// window draws. A sidecar cue is matched to a source cue by track and exact
// timestamps, never by index: BL1 filters by track, drops empty cues and joins
// the split batches back together, so the two lists are not necessarily
// positionally aligned. The source text always comes from the source
// transcript; the sidecar only supplies the translation.
namespace Bilingual {

struct Segment {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString source;
    QString translation;
    QString track;      // empty when the recording has one track
    bool translated = false;
};

struct Document {
    QString recording;
    QString sourceTranscript;
    QString sourceLanguage; // the transcript's detected language code, or a name
    QString target;         // the name sent to the service, e.g. "Simplified Chinese"
    QString targetTag;      // the file tag, e.g. "zh"
    QString model;
    QString endpointHost;
    QDateTime created;
    QString track;          // the filter this sidecar was made for, empty = all
    QVector<Segment> segments;
};

// A filesystem-safe tag for the target language: "Simplified Chinese" -> "zh",
// "zh-CN" -> "zh", "Brazilian Portuguese" -> "brazilian-portuguese". Unknown
// non-Latin names with no alias fall back to "translation"; the alias table
// covers the languages Unisic itself speaks plus the common targets.
QString languageTag(const QString &target);

// "<dir>/<stem>.<tag>.transcript.json" and
// "<dir>/<stem>.<tag>.bilingual.srt" (format "srt" or "vtt"). An empty format
// or recording path yields an empty string.
QString sidecarPath(const QString &recordingPath, const QString &target);
QString bilingualPath(const QString &recordingPath, const QString &target,
                      const QString &format);
// The portable file a given sidecar's writer put beside it:
// "<stem>.<tag>.transcript.json" -> "<stem>.<tag>.bilingual.srt" (or ".vtt").
// Derived from the sidecar's OWN name, not from its target name: BL2 selects a
// translation by path because two targets can resolve to the same tag, and this
// keeps the opened file tied to the sidecar that was actually selected. An
// unknown format or a name without the sidecar suffix yields "".
QString bilingualPathForSidecar(const QString &sidecarPath, const QString &format);

// The translation-ONLY portable file beside the recording:
// "<dir>/<stem>.<tag>.translated.srt" (format "srt" or "vtt"). Deliberately not
// "<stem>.<tag>.srt": that name is also the SOURCE transcript of a recording
// literally called "<stem>.<tag>.mp4", so writing it would overwrite another
// recording's subtitles. The three artifacts stay apart by suffix:
//   <stem>.srt                     source, written by the transcription
//   <stem>.<tag>.translated.srt    this translation only
//   <stem>.<tag>.bilingual.srt     source line + translation line
QString translatedPath(const QString &recordingPath, const QString &target,
                       const QString &format);
// The same file derived from a sidecar's OWN name, exactly like
// bilingualPathForSidecar(). Unknown format or a non-sidecar name yields "".
QString translatedPathForSidecar(const QString &sidecarPath, const QString &format);

// One cue, at most two lines. A failed segment keeps its source line and
// writes no translation, even if the job left a stale translation behind.
// The source line keeps the "[Track] " prefix the source files use; the
// translation line does not. `translationFirst` is for a future display-order
// setting; the shipped default is source first.
QString toBilingualSrt(const QVector<Segment> &segments, bool translationFirst = false);
// The same content with <c.source> and <c.translation> classes. Cue text is
// VTT-escaped, so a source line containing "<b>" is shown, not parsed.
QString toBilingualVtt(const QVector<Segment> &segments, bool translationFirst = false);

// The translation-only writers: ONE line per cue, the translation, or the
// source when that cue did not translate - the same fallback the viewer's
// Translation view draws, through displayLines(), so the file, the viewer and
// the burn cannot disagree. The line never carries a "[Track] " prefix (the
// translation never does); no cue is written empty.
QString toTranslatedSrt(const QVector<Segment> &segments);
// The same with <c.translation> on a translated line and <c.source> on the
// fallback, which is exactly how the viewer colours the two cases.
QString toTranslatedVtt(const QVector<Segment> &segments);

QString toJson(const Document &document);
// False for another format, another version, or malformed segments. Missing
// optional strings are tolerated, and a segment without `translated` is
// inferred from a non-empty translation.
bool fromJson(const QByteArray &json, Document *document, QString *error);

// The files a recording's translations own, for History's companion cleanup:
// every "<stem>.*.transcript.json" (but not the source "<stem>.transcript.json")
// and every "<stem>.*.bilingual.srt"/".vtt". Absolute paths, sorted.
QStringList companionPaths(const QString &recordingPath);
// The bilingual SRT/VTT files alone, sorted with the SRT first per tag. The
// developer button and a later viewer use this to find an existing translation.
QStringList bilingualPaths(const QString &recordingPath);

// ---------- BL2: discovery and the viewer's display model ----------

// One translation that was found beside a recording. `path` is the identity
// the viewer selects on: two targets can produce the same tag, and the file is
// the contract. The counts are what the window can honestly say about it.
struct TranslationInfo {
    QString path;      // <stem>.<tag>.transcript.json
    QString tag;       // targetTag from the sidecar, else the file-name tag
    QString target;    // the name sent to the service, e.g. "Simplified Chinese"
    QString model;
    QString track;     // the sidecar's track filter, empty = all tracks
    int segmentCount = 0;
    int translatedCount = 0;
};

// Every "<stem>.<tag>.transcript.json" beside the recording, through the same
// naming rule companionPaths() uses, so discovery and History cleanup cannot
// drift. A sidecar that cannot be read is NOT listed (there is nothing to
// show) and is counted in *unreadable when a non-null pointer is given, so the
// window can say that a file is there but broken instead of hiding it.
// Sorted by target name, then tag.
QVector<TranslationInfo> translationsFor(const QString &recordingPath,
                                         int *unreadable = nullptr);

// What the window shows. Source is BL1's transcript view; Translation draws
// one line per cue (the translation, or the source when it failed); Both
// draws the two lines in the Settings order.
enum class ViewMode { Source, Translation, Both };

// One source cue plus the translation the selected sidecar has for it, if any.
struct DisplayRow {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString track;
    QString source;
    QString translation;
    bool translated = false;
};

// One row per source segment, in source order. `source` is expected to be
// already filtered by the window's track filter. A sidecar cue is matched by
// (track, startMs, endMs); a sidecar cue without a track falls back to the
// first unused timestamp match. Each sidecar cue is consumed at most once. A
// cue whose translation is empty or marked `translated: false` never attaches,
// even if a stale string survived in the file.
QVector<DisplayRow> displayRows(const QVector<Transcript::Segment> &source,
                                const Document *translation);

// One line of a row, after the view mode and the display order were applied.
struct DisplayLine {
    QString text;
    bool isTranslation = false;
};

// Source: one source line. Translation: the translation when there is one,
// otherwise the source, so a failed cue can never vanish. Both: source and
// translation in `translationFirst` order, or the source alone when the
// translation failed. The returned list always has at least one entry.
QVector<DisplayLine> displayLines(const DisplayRow &row, ViewMode mode,
                                  bool translationFirst);

// ---------- BL3: the ASS source model and two-track pairing ----------

// One subtitle cue after the mode and the order were applied. The burn stages
// these as Dialogue events; the viewer draws the same DisplayLine values, so
// the two cannot disagree about order or about a failed-line fallback.
struct AssEvent {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QVector<DisplayLine> lines;
};

// One event per row, already in `translationFirst` order. Empty lines are
// dropped, which is what keeps a two-track row whose other side is missing a
// single line rather than an empty first line. `includeTrackLabels` prefixes
// the source line with "[Track] " when the row has one, matching the portable
// SRT/VTT writers; the translation never gets the prefix.
QVector<AssEvent> assEvents(const QVector<DisplayRow> &rows, ViewMode mode,
                            bool translationFirst, bool includeTrackLabels = false);

// Pair two audio tracks' cues by time. Overlapping cues always pair; a gap of
// at most `nearestWindowMs` pairs too, because ASR often leaves a short hole
// between the two languages' sentences. A cue with no counterpart on the
// other track is kept on its own: a first-track cue becomes source-only, a
// second-track cue becomes translation-only. The output is sorted by start,
// then end. Pairing never changes either track's cue text or timestamps; the
// paired row spans both cues rather than re-timing them.
QVector<DisplayRow> pairTracks(const QVector<Transcript::Segment> &first,
                               const QVector<Transcript::Segment> &second,
                               qint64 nearestWindowMs = 500);

} // namespace Bilingual
