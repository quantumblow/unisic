#pragma once

#include "TranscriptWriter.h"

#include <QByteArray>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

// The OpenAI-compatible remote transcription lane: provider presets, URL and
// per-host consent rules, the silence-aware chunk plan, and the response
// parser. Everything here is pure, so the whole table and every shape are
// pinned by a test that needs no network, no ffmpeg and no model.
//
// The local SenseVoice route is the same protocol: a user runs
// `funasr-server` (or any OpenAI-compatible server) on loopback and enters its
// /v1 base URL. Localhost never asks for upload consent and needs no key.
namespace TranscriptionRemote {

struct Provider {
    QString id;
    QString name;
    QString baseUrl;
    QString defaultModel;
    QStringList models;
    bool needsKey = true;
    // Ask for response_format=verbose_json. SiliconFlow documents only {text},
    // so it stays false and the chunker supplies the timing.
    bool verboseJson = true;
    qint64 maxBytes = 25LL * 1024 * 1024;
    int maxSeconds = 3600;
};

// UI order: the local SenseVoice route first, then the online providers.
QVector<Provider> providers();
Provider provider(const QString &id); // an unknown id reads as the first
// The label shown in the picker: brand names as written, the local route
// translated (it is the one name that carries a word).
QString providerName(const QString &id);
QStringList providerIds();

// "https://api.siliconflow.cn/v1" or the full /audio/transcriptions URL;
// returns the endpoint actually posted to.
QString transcriptionUrl(const QString &baseUrl);
// Adds a scheme when the user typed a bare host (http for loopback, https
// otherwise) and drops a trailing slash.
QString normalizedBaseUrl(const QString &baseUrl);
bool isLocalHost(const QString &host);
// A non-local host is asked about once, exactly like translation/privacyHost.
bool needsConsent(const QString &urlHost, const QString &allowedHost);

struct Chunk {
    qint64 startMs = 0;
    qint64 endMs = 0;
};
// Silence-aware splits no longer than maxChunkMs. A cut snaps to the middle of
// a silence in the last 90 s before the limit; without one it falls back to the
// exact limit, so a chunk is never longer than requested.
QVector<Chunk> planChunks(qint64 durationMs,
                          const QVector<QPair<qint64, qint64>> &silences,
                          qint64 maxChunkMs);
// Parses ffmpeg's `silencedetect` stderr lines into [start, end] intervals in
// milliseconds. An unterminated start is given a 0.5 s width.
QVector<QPair<qint64, qint64>> parseSilenceDetect(const QString &log);

struct ParsedResponse {
    QString text;
    QString language;
    QVector<Transcript::Segment> segments;
    QString error;
};
// `chunkStartMs`/`chunkDurationMs` place a plain {text} answer; a verbose_json
// answer keeps its own segment offsets, shifted by the chunk start. `track` is
// stamped on every segment (empty for a single-track recording).
ParsedResponse parseResponse(const QByteArray &body, int httpStatus,
                             qint64 chunkStartMs, qint64 chunkDurationMs,
                             const QString &track);
// The service's own error, bounded, so a 401 or a proxy page is readable.
QString errorFromBody(const QByteArray &body, int httpStatus);

} // namespace TranscriptionRemote
