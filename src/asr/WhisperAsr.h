#pragma once

#include <QString>
#include <QVector>

#include <functional>
#include <vector>

struct whisper_context;

namespace Asr {

struct Segment {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString text;
};

// The whisper.cpp backend: one loaded ggml model, one transcription at a time.
// Loading is explicit so the caller can report a missing model before a long
// decode starts, and failed loads leave the object unloaded instead of throwing.
class WhisperAsr
{
public:
    using ProgressFn = std::function<void(int percent)>;
    using AbortFn = std::function<bool()>;

    WhisperAsr();
    ~WhisperAsr();
    WhisperAsr(const WhisperAsr &) = delete;
    WhisperAsr &operator=(const WhisperAsr &) = delete;

    bool load(const QString &modelPath, QString *error);
    bool isLoaded() const { return m_ctx != nullptr; }

    // `language` is a whisper code ("zh", "en") or empty for detection. The
    // detected code is available afterwards through detectedLanguage().
    // `progress` receives whisper's 0-100 progress for the whole file;
    // `abort` is polled between decode steps, and returning true makes
    // transcribe() come back empty with error "cancelled".
    QVector<Segment> transcribe(const std::vector<float> &samples,
                                const QString &language, int threads, QString *error,
                                const ProgressFn &progress = {},
                                const AbortFn &abort = {});

    QString detectedLanguage() const { return m_detectedLanguage; }

private:
    whisper_context *m_ctx = nullptr;
    QString m_detectedLanguage;
    QString m_lastError;
};

} // namespace Asr
