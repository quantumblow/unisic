#pragma once
#include <QByteArray>
#include <QtGlobal>

// Progress arithmetic for the recorder's `ffmpeg -progress pipe:1` parsing,
// split out of GifRecorder so the format assumptions stay unit-testable without
// a running ffmpeg.
namespace ConvertProgress {

// ffmpeg writes `out_time_us=<microseconds>` once per progress block. It also
// writes `out_time_ms` with the SAME microsecond value (a long-standing naming
// bug), so only out_time_us is read here. False for every other line, and for a
// malformed or negative value.
inline bool parseOutTimeUs(const QByteArray &line, qint64 *outUs)
{
    static const QByteArray key = QByteArrayLiteral("out_time_us=");
    if (!line.startsWith(key))
        return false;
    bool ok = false;
    const qint64 us = line.mid(key.size()).trimmed().toLongLong(&ok);
    if (!ok || us < 0)
        return false;
    *outUs = us;
    return true;
}

// Whole percent of the WHOLE save: this pass starts `phaseStartMs` into the
// work and its own output time is clamped to `phaseDurationMs` (the pause pass
// and the final encode are two halves of the same bar). -1 when the total is
// unknown, which is how the UI knows to show the label without a percentage.
inline int percentAt(qint64 phaseStartMs, qint64 phaseDurationMs, qint64 doneUs,
                     qint64 totalMs)
{
    if (totalMs <= 0)
        return -1;
    const qint64 thisPass =
        qBound<qint64>(0LL, doneUs / 1000, qMax<qint64>(0, phaseDurationMs));
    const qint64 done = qMax<qint64>(0, phaseStartMs) + thisPass;
    return int(qBound<qint64>(0LL, done * 100 / totalMs, 100LL));
}

// Estimated remaining ms after `elapsedMs` at `percent`, or -1 when there is no
// percentage to extrapolate from (0%, or already done).
inline qint64 etaMs(qint64 elapsedMs, int percent)
{
    if (percent <= 0 || percent >= 100 || elapsedMs < 0)
        return -1;
    return elapsedMs * (100 - percent) / percent;
}

} // namespace ConvertProgress
