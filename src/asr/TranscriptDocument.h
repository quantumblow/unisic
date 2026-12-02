#pragma once

#include "TranscriptWriter.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QVector>

// The on-disk transcript: the displayable segments plus the metadata the viewer
// needs to label them (engine, model, per-track language). It lives beside the
// recording as "<stem>.transcript.json", next to the ".srt"/".vtt"/".txt" the
// same run writes, so a transcript can be reopened without re-running whisper.
//
// Pure formatting and parsing, so the round trip is unit tested without a model
// or an audio file.
namespace Transcript {

struct TrackInfo {
    int index = -1;      // AudioTrack::audioIndex
    QString title;       // display label (already resolved by the caller)
    QString language;    // whisper code detected for this track, or empty
};

struct Document {
    QString recordingPath;
    QString engine;      // "whisper.cpp"
    QString model;       // tier id, e.g. "base"
    QString language;    // first detected language, or the requested one
    QDateTime created;
    QVector<TrackInfo> tracks;
    QVector<Segment> segments;
};

// "<dir>/<stem>.<suffix>": foo.mp4 -> foo.srt, foo.transcript.json.
QString artifactPath(const QString &recordingPath, const QString &suffix);

QString toJson(const Document &document);
// A document that is not this format, has an unsupported version or malformed
// segments fails with a message the viewer can show. Missing optional fields
// are tolerated.
bool fromJson(const QByteArray &json, Document *document, QString *error);

} // namespace Transcript
