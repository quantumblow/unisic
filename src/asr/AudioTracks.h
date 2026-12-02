#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

// One audio stream inside a recording, as ffprobe reports it.
struct AudioTrack {
    int audioIndex = -1;     // 0-based among audio streams, i.e. -map 0:a:N
    QString title;           // stream tag "title", e.g. "Mix" or "Microphone"
    QString codec;           // "aac", "opus", "flac"
    int sampleRate = 0;
    int channels = 0;
    qint64 durationMs = -1;  // the stream's duration, or the container's
};

namespace AudioTracks {

// Parses `ffprobe -v error -print_format json -show_streams -show_format`.
// Malformed fields are tolerated; a document that is not JSON yields {}.
QVector<AudioTrack> parseProbeJson(const QByteArray &json);

// The streams worth transcribing. With separate tracks the recorder writes the
// full mix first and the named stems after it, so transcribing the mix would
// duplicate every word; it is dropped and the stems are returned. A single
// stream is returned as is, and so is an empty list.
QVector<AudioTrack> transcribable(const QVector<AudioTrack> &all);

// "Mix", "Microphone: USB mic", or a fallback like "Audio 2".
QString labelFor(const AudioTrack &track);

} // namespace AudioTracks
