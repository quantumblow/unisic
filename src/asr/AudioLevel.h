#pragma once

#include <cmath>
#include <cstddef>

// Signal-level helpers for transcription. A recording track that is silence is
// skipped before whisper ever sees it: Whisper hallucinates words on silence,
// so the guard is cheaper and more honest than trying to filter the output.
namespace AudioLevel {

// Whole-track RMS in dBFS, which is what a "this track is silent" decision
// needs. Returns -1000 for an empty or all-zero buffer, and ignores non-finite
// samples (a corrupt decode).
inline double dbfs(const float *samples, size_t count)
{
    if (!samples || count == 0)
        return -1000.0;
    double sum = 0.0;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        const double v = samples[i];
        if (!std::isfinite(v))
            continue;
        sum += v * v;
        ++used;
    }
    if (used == 0 || sum <= 0.0)
        return -1000.0;
    const double rms = std::sqrt(sum / double(used));
    return 20.0 * std::log10(rms);
}

// Below this the track is treated as silent (the plan's "drop silent tracks,
// below about -50 dBFS").
inline constexpr double kSilentDbfs = -50.0;

inline bool isSilent(const float *samples, size_t count)
{
    return dbfs(samples, count) < kSilentDbfs;
}

} // namespace AudioLevel
