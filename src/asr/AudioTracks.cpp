#include "AudioTracks.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace AudioTracks {

namespace {

qint64 secondsToMs(const QJsonValue &value)
{
    if (value.isString()) {
        bool ok = false;
        const double seconds = value.toString().toDouble(&ok);
        return ok ? qint64(seconds * 1000.0) : -1;
    }
    if (value.isDouble())
        return qint64(value.toDouble() * 1000.0);
    return -1;
}

} // namespace

QVector<AudioTrack> parseProbeJson(const QByteArray &json)
{
    QVector<AudioTrack> tracks;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject())
        return tracks;
    const QJsonObject root = doc.object();

    qint64 containerMs = -1;
    if (root.value(QStringLiteral("format")).isObject()) {
        const QJsonObject format = root.value(QStringLiteral("format")).toObject();
        containerMs = secondsToMs(format.value(QStringLiteral("duration")));
    }

    int audioIndex = 0;
    const QJsonArray streams = root.value(QStringLiteral("streams")).toArray();
    for (const QJsonValue &value : streams) {
        const QJsonObject stream = value.toObject();
        if (stream.value(QStringLiteral("codec_type")).toString() != QLatin1String("audio"))
            continue;
        AudioTrack track;
        track.audioIndex = audioIndex++;
        track.codec = stream.value(QStringLiteral("codec_name")).toString();
        track.sampleRate = stream.value(QStringLiteral("sample_rate")).toString().toInt();
        track.channels = stream.value(QStringLiteral("channels")).toInt();
        const QJsonObject tags = stream.value(QStringLiteral("tags")).toObject();
        track.title = tags.value(QStringLiteral("title")).toString().trimmed();
        track.durationMs = secondsToMs(stream.value(QStringLiteral("duration")));
        if (track.durationMs < 0)
            track.durationMs = containerMs;
        tracks.append(track);
    }
    return tracks;
}

QVector<AudioTrack> transcribable(const QVector<AudioTrack> &all)
{
    if (all.size() <= 1)
        return all;
    // GifRecorder writes the mix first and labels it "Mix"; the stems follow.
    // The mix repeats every stem, so only the stems are transcribed.
    return all.mid(1);
}

QString labelFor(const AudioTrack &track)
{
    if (!track.title.isEmpty())
        return track.title;
    return QStringLiteral("Audio %1").arg(track.audioIndex + 1);
}

} // namespace AudioTracks
