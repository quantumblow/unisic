#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

// BL1's pure half: the language tag that names the sidecar, the two bilingual
// writers, the sidecar format and the files a recording's translation owns.
//
// The source transcript is never rewritten. A translation lands beside it as
// "<stem>.<tag>.transcript.json" (the sidecar, self-contained: it carries the
// source text too) and the two portable files every player understands,
// "<stem>.<tag>.bilingual.srt" and ".vtt". Everything here is string and path
// arithmetic, so the shapes are tested without a network, a model or an
// engine. The job that fills them lives in TranscriptTranslator.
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

// One cue, at most two lines. A failed segment keeps its source line and
// writes no translation, even if the job left a stale translation behind.
// The source line keeps the "[Track] " prefix the source files use; the
// translation line does not. `translationFirst` is for a future display-order
// setting; the shipped default is source first.
QString toBilingualSrt(const QVector<Segment> &segments, bool translationFirst = false);
// The same content with <c.source> and <c.translation> classes. Cue text is
// VTT-escaped, so a source line containing "<b>" is shown, not parsed.
QString toBilingualVtt(const QVector<Segment> &segments, bool translationFirst = false);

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

} // namespace Bilingual
