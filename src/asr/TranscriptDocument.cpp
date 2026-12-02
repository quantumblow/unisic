#include "TranscriptDocument.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace Transcript {

namespace {

constexpr int kFormatVersion = 1;

QString isoTime(const QDateTime &time)
{
    return time.isValid() ? time.toUTC().toString(Qt::ISODateWithMs) : QString();
}

QDateTime parseTime(const QString &text)
{
    const QDateTime utc = QDateTime::fromString(text, Qt::ISODateWithMs);
    return utc.isValid() ? utc : QDateTime::fromString(text, Qt::ISODate);
}

} // namespace

QString artifactPath(const QString &recordingPath, const QString &suffix)
{
    if (recordingPath.isEmpty())
        return {};
    const QFileInfo info(recordingPath);
    const QString stem = info.completeBaseName();
    if (stem.isEmpty())
        return {};
    return info.absolutePath() + QLatin1Char('/') + stem + QLatin1Char('.') + suffix;
}

QString toJson(const Document &document)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("unisic.transcript"));
    root.insert(QStringLiteral("version"), kFormatVersion);
    root.insert(QStringLiteral("recording"), document.recordingPath);
    root.insert(QStringLiteral("engine"), document.engine);
    root.insert(QStringLiteral("model"), document.model);
    root.insert(QStringLiteral("language"), document.language);
    root.insert(QStringLiteral("created"), isoTime(document.created));

    QJsonArray tracks;
    for (const TrackInfo &track : document.tracks) {
        QJsonObject entry;
        entry.insert(QStringLiteral("index"), track.index);
        entry.insert(QStringLiteral("title"), track.title);
        entry.insert(QStringLiteral("language"), track.language);
        tracks.append(entry);
    }
    root.insert(QStringLiteral("tracks"), tracks);

    QJsonArray segments;
    for (const Segment &segment : document.segments) {
        QJsonObject entry;
        entry.insert(QStringLiteral("startMs"), segment.startMs);
        entry.insert(QStringLiteral("endMs"), segment.endMs);
        entry.insert(QStringLiteral("text"), segment.text);
        entry.insert(QStringLiteral("track"), segment.track);
        segments.append(entry);
    }
    root.insert(QStringLiteral("segments"), segments);

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

bool fromJson(const QByteArray &json, Document *document, QString *error)
{
    if (!document) {
        if (error)
            *error = QStringLiteral("no document");
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (!doc.isObject()) {
        if (error)
            *error = parseError.errorString();
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("unisic.transcript")) {
        if (error)
            *error = QStringLiteral("not a Unisic transcript");
        return false;
    }
    if (root.value(QStringLiteral("version")).toInt() != kFormatVersion) {
        if (error)
            *error = QStringLiteral("unsupported transcript version");
        return false;
    }

    Document out;
    out.recordingPath = root.value(QStringLiteral("recording")).toString();
    out.engine = root.value(QStringLiteral("engine")).toString();
    out.model = root.value(QStringLiteral("model")).toString();
    out.language = root.value(QStringLiteral("language")).toString();
    out.created = parseTime(root.value(QStringLiteral("created")).toString());

    const QJsonArray tracks = root.value(QStringLiteral("tracks")).toArray();
    for (const QJsonValue &value : tracks) {
        const QJsonObject entry = value.toObject();
        TrackInfo track;
        track.index = entry.value(QStringLiteral("index")).toInt(-1);
        track.title = entry.value(QStringLiteral("title")).toString();
        track.language = entry.value(QStringLiteral("language")).toString();
        out.tracks.append(track);
    }

    const QJsonArray segments = root.value(QStringLiteral("segments")).toArray();
    for (const QJsonValue &value : segments) {
        if (!value.isObject()) {
            if (error)
                *error = QStringLiteral("a transcript segment is not an object");
            return false;
        }
        const QJsonObject entry = value.toObject();
        Segment segment;
        segment.startMs = entry.value(QStringLiteral("startMs")).toInteger(0);
        segment.endMs = entry.value(QStringLiteral("endMs")).toInteger(0);
        segment.text = entry.value(QStringLiteral("text")).toString();
        segment.track = entry.value(QStringLiteral("track")).toString();
        if (segment.endMs < segment.startMs)
            segment.endMs = segment.startMs;
        out.segments.append(segment);
    }

    *document = out;
    return true;
}

} // namespace Transcript
