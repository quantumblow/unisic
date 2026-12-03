#include "TranscriptionRemote.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

namespace TranscriptionRemote {

namespace {

const Provider kProviders[] = {
    // The local route leads the picker: it needs no account and no key, and it
    // is the first thing a user without a cloud subscription should see.
    {QStringLiteral("funasr"), QStringLiteral("FunASR/SenseVoice (local)"),
     QStringLiteral("http://127.0.0.1:8000/v1"), QStringLiteral("sensevoice"),
     {QStringLiteral("sensevoice"), QStringLiteral("paraformer"),
      QStringLiteral("custom")},
     false, true, 100LL * 1024 * 1024, 3600},
    {QStringLiteral("siliconflow"), QStringLiteral("SiliconFlow"),
     QStringLiteral("https://api.siliconflow.cn/v1"),
     QStringLiteral("FunAudioLLM/SenseVoiceSmall"),
     {QStringLiteral("FunAudioLLM/SenseVoiceSmall"),
      QStringLiteral("TeleAI/TeleSpeechASR")},
     true, false, 50LL * 1024 * 1024, 3600},
    {QStringLiteral("openai"), QStringLiteral("OpenAI"),
     QStringLiteral("https://api.openai.com/v1"), QStringLiteral("whisper-1"),
     {QStringLiteral("whisper-1"), QStringLiteral("gpt-4o-transcribe"),
      QStringLiteral("gpt-4o-mini-transcribe")},
     true, true, 25LL * 1024 * 1024, 3600},
    {QStringLiteral("groq"), QStringLiteral("Groq"),
     QStringLiteral("https://api.groq.com/openai/v1"),
     QStringLiteral("whisper-large-v3-turbo"),
     {QStringLiteral("whisper-large-v3-turbo"),
      QStringLiteral("whisper-large-v3")},
     true, true, 25LL * 1024 * 1024, 3600},
};

QString jsonString(const QJsonObject &object, const char *key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isString() ? value.toString().trimmed() : QString();
}

QString objectError(const QJsonObject &object)
{
    const QJsonValue error = object.value(QStringLiteral("error"));
    if (error.isObject()) {
        const QString message = jsonString(error.toObject(), "message");
        if (!message.isEmpty())
            return message;
    }
    if (error.isString() && !error.toString().trimmed().isEmpty())
        return error.toString().trimmed();
    for (const char *key : {"message", "detail", "msg"}) {
        const QString message = jsonString(object, key);
        if (!message.isEmpty())
            return message;
    }
    return {};
}

} // namespace

QVector<Provider> providers()
{
    QVector<Provider> out;
    for (const Provider &p : kProviders)
        out.append(p);
    return out;
}

Provider provider(const QString &id)
{
    for (const Provider &p : kProviders)
        if (p.id == id)
            return p;
    return kProviders[0];
}

QString providerName(const QString &id)
{
    const Provider p = provider(id);
    // Only the local route carries a word ("local") beside the product names;
    // brand names stay as written in every language.
    if (p.id == QLatin1String("funasr"))
        return QCoreApplication::translate("TranscriptionRemote",
                                           "FunASR/SenseVoice (local)");
    return p.name;
}

QStringList providerIds()
{
    QStringList ids;
    for (const Provider &p : kProviders)
        ids << p.id;
    return ids;
}

bool isLocalHost(const QString &host)
{
    QString h = host.trimmed().toLower();
    if (h.startsWith(QLatin1Char('[')) && h.endsWith(QLatin1Char(']')))
        h = h.mid(1, h.size() - 2);
    return h == QLatin1String("localhost") || h == QLatin1String("::1")
           || h == QLatin1String("0.0.0.0") || h.startsWith(QLatin1String("127."));
}

QString normalizedBaseUrl(const QString &baseUrl)
{
    QString url = baseUrl.trimmed();
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    if (url.isEmpty())
        return {};
    if (!url.contains(QLatin1String("://"))) {
        // A bare host is what a user types for their own service; a public one
        // is assumed to be HTTPS.
        const QString host = url.section(QLatin1Char('/'), 0, 0).section(QLatin1Char(':'), 0, 0);
        url.prepend(isLocalHost(host) ? QStringLiteral("http://") : QStringLiteral("https://"));
    }
    return url;
}

QString transcriptionUrl(const QString &baseUrl)
{
    const QString base = normalizedBaseUrl(baseUrl);
    if (base.isEmpty())
        return {};
    if (base.endsWith(QLatin1String("/audio/transcriptions")))
        return base;
    return base + QStringLiteral("/audio/transcriptions");
}

bool needsConsent(const QString &urlHost, const QString &allowedHost)
{
    if (urlHost.isEmpty() || isLocalHost(urlHost))
        return false;
    return urlHost.compare(allowedHost, Qt::CaseInsensitive) != 0;
}

QVector<QPair<qint64, qint64>> parseSilenceDetect(const QString &log)
{
    static const QRegularExpression startRe(
        QStringLiteral("silence_start:\\s*(-?[0-9]+(?:\\.[0-9]+)?)"));
    static const QRegularExpression endRe(
        QStringLiteral("silence_end:\\s*([0-9]+(?:\\.[0-9]+)?)"));

    QVector<QPair<qint64, qint64>> out;
    qint64 openStart = -1;
    const QStringList lines = log.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const auto start = startRe.match(line);
        if (start.hasMatch()) {
            openStart = qint64(start.captured(1).toDouble() * 1000.0);
            continue;
        }
        const auto end = endRe.match(line);
        if (end.hasMatch() && openStart >= 0) {
            const qint64 endMs = qint64(end.captured(1).toDouble() * 1000.0);
            if (endMs > openStart)
                out.append({openStart, endMs});
            openStart = -1;
        }
    }
    if (openStart >= 0)
        out.append({openStart, openStart + 500});
    std::sort(out.begin(), out.end(),
              [](const QPair<qint64, qint64> &a, const QPair<qint64, qint64> &b) {
                  return a.first < b.first;
              });
    return out;
}

QVector<Chunk> planChunks(qint64 durationMs,
                          const QVector<QPair<qint64, qint64>> &silences,
                          qint64 maxChunkMs)
{
    QVector<Chunk> chunks;
    if (durationMs <= 0)
        return chunks;
    const qint64 limit = std::max<qint64>(1000, maxChunkMs);
    if (durationMs <= limit) {
        chunks.append({0, durationMs});
        return chunks;
    }

    QVector<QPair<qint64, qint64>> quiet;
    for (const auto &silence : silences) {
        const qint64 start = std::clamp<qint64>(silence.first, 0, durationMs);
        const qint64 end = std::clamp<qint64>(silence.second, start, durationMs);
        if (end > start)
            quiet.append({start, end});
    }
    std::sort(quiet.begin(), quiet.end(),
              [](const QPair<qint64, qint64> &a, const QPair<qint64, qint64> &b) {
                  return a.first < b.first;
              });

    const qint64 minChunk = std::min<qint64>(60000, limit / 4);
    qint64 position = 0;
    while (durationMs - position > limit) {
        const qint64 upper = position + limit;
        const qint64 lower = position + minChunk;
        qint64 cut = -1;
        for (const auto &silence : quiet) {
            const qint64 middle = (silence.first + silence.second) / 2;
            if (middle >= lower && middle <= upper && middle > cut)
                cut = middle;
        }
        if (cut <= position)
            cut = upper;
        chunks.append({position, cut});
        position = cut;
    }
    if (durationMs > position)
        chunks.append({position, durationMs});
    return chunks;
}

QString errorFromBody(const QByteArray &body, int httpStatus)
{
    const QByteArray trimmed = body.left(64 * 1024).trimmed();
    if (!trimmed.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(trimmed);
        if (doc.isObject()) {
            const QString message = objectError(doc.object());
            if (!message.isEmpty())
                return message;
        }
        QString text = QString::fromUtf8(trimmed).simplified();
        if (text.size() > 300)
            text = text.left(300) + QStringLiteral("...");
        if (!text.isEmpty())
            return text;
    }
    return QStringLiteral("HTTP %1").arg(httpStatus);
}

ParsedResponse parseResponse(const QByteArray &body, int httpStatus,
                             qint64 chunkStartMs, qint64 chunkDurationMs,
                             const QString &track)
{
    ParsedResponse out;
    if (httpStatus < 200 || httpStatus >= 300) {
        out.error = errorFromBody(body, httpStatus);
        return out;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(body.left(8 * 1024 * 1024));
    if (!doc.isObject()) {
        out.error = body.trimmed().isEmpty()
                        ? QStringLiteral("empty response")
                        : QStringLiteral("the endpoint did not return JSON");
        return out;
    }
    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("error"))) {
        out.error = objectError(root);
        if (out.error.isEmpty())
            out.error = QStringLiteral("the service returned an error");
        return out;
    }
    out.language = jsonString(root, "language");
    out.text = jsonString(root, "text");

    const qint64 chunkEndMs = chunkStartMs + std::max<qint64>(0, chunkDurationMs);
    const QJsonArray segments = root.value(QStringLiteral("segments")).toArray();
    bool timingUsable = true;
    QStringList segmentTexts;
    for (const QJsonValue &value : segments) {
        if (!value.isObject())
            continue;
        const QJsonObject entry = value.toObject();
        const QString text = jsonString(entry, "text");
        if (text.isEmpty())
            continue;
        segmentTexts << text;
        const double rawStart = entry.value(QStringLiteral("start")).toDouble();
        const double rawEnd = entry.value(QStringLiteral("end")).toDouble();
        // A server that cannot read the chunk's duration answers with
        // end == start == 0 (the packaged FunASR server does this for M4A).
        // Those timestamps are worse than the chunk's own start/end.
        if (rawEnd <= rawStart)
            timingUsable = false;
        Transcript::Segment segment;
        segment.startMs = chunkStartMs + qint64(rawStart * 1000.0);
        segment.endMs = chunkStartMs + qint64(rawEnd * 1000.0);
        if (segment.endMs <= segment.startMs)
            segment.endMs = segment.startMs + 1;
        if (chunkDurationMs > 0) {
            segment.startMs = std::clamp(segment.startMs, chunkStartMs, chunkEndMs);
            segment.endMs = std::clamp(segment.endMs, segment.startMs, chunkEndMs);
        }
        segment.text = text;
        segment.track = track;
        out.segments.append(segment);
    }
    if (!timingUsable) {
        // Keep the words, drop the unusable timeline: the chunk start/end is
        // the truthful range, and the top-level text is the full answer.
        out.segments.clear();
        if (out.text.isEmpty())
            out.text = segmentTexts.join(QLatin1Char(' '));
    }
    if (out.segments.isEmpty() && !out.text.isEmpty()) {
        // A text-only answer covers the whole chunk; make it readable as
        // subtitles instead of one cue spanning ten minutes.
        out.segments = Transcript::splitIntoCues(out.text, chunkStartMs,
                                                 chunkEndMs > chunkStartMs ? chunkEndMs
                                                                           : chunkStartMs + 1,
                                                 track);
    }
    return out;
}

} // namespace TranscriptionRemote
