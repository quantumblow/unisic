#pragma once

#include <QString>

#include <functional>
#include <vector>

// Decodes one audio stream of a recording to 16 kHz mono float samples, the
// layout whisper.cpp takes, through the ffmpeg binary the app already requires
// for recording. Blocking; callers run it off the GUI thread. `abort` is polled
// while ffmpeg runs, so Cancel does not have to wait out a damaged file.
namespace AudioExtract {

using AbortFn = std::function<bool()>;

bool toMono16kFloat(const QString &mediaPath, int audioIndex,
                    std::vector<float> *samples, QString *error,
                    const AbortFn &abort = {});

} // namespace AudioExtract
