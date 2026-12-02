#include "WhisperAsr.h"

#include <QDebug>
#include <QFileInfo>

#include <whisper.h>

#include <atomic>

namespace {

// whisper.cpp and ggml log model loading and buffers to stderr on every load.
// A GUI app has no business printing that, but a real warning should survive.
void whisperLog(ggml_log_level level, const char *text, void *)
{
    if (level >= GGML_LOG_LEVEL_WARN)
        qWarning("whisper: %s", text);
}

struct Callbacks {
    const Asr::WhisperAsr::ProgressFn *progress = nullptr;
    const Asr::WhisperAsr::AbortFn *abort = nullptr;
    std::atomic_bool aborted{false};
};

void progressCallback(whisper_context *, whisper_state *, int progress, void *userData)
{
    auto *callbacks = static_cast<Callbacks *>(userData);
    if (callbacks && callbacks->progress && *callbacks->progress)
        (*callbacks->progress)(qBound(0, progress, 100));
}

bool abortCallback(void *userData)
{
    auto *callbacks = static_cast<Callbacks *>(userData);
    if (!callbacks || !callbacks->abort || !*callbacks->abort)
        return false;
    if ((*callbacks->abort)()) {
        callbacks->aborted.store(true);
        return true;
    }
    return false;
}

} // namespace

namespace Asr {

WhisperAsr::WhisperAsr() = default;

WhisperAsr::~WhisperAsr()
{
    if (m_ctx)
        whisper_free(m_ctx);
}

bool WhisperAsr::load(const QString &modelPath, QString *error)
{
    if (m_ctx) {
        whisper_free(m_ctx);
        m_ctx = nullptr;
    }
    if (modelPath.isEmpty() || !QFileInfo::exists(modelPath)) {
        m_lastError = QStringLiteral("model file not found: %1").arg(modelPath);
        if (error)
            *error = m_lastError;
        return false;
    }
    whisper_log_set(whisperLog, nullptr);
    whisper_context_params params = whisper_context_default_params();
    params.use_gpu = false;   // the shipped models run on the CPU
    m_ctx = whisper_init_from_file_with_params(modelPath.toUtf8().constData(), params);
    if (!m_ctx) {
        m_lastError = QStringLiteral("whisper could not load %1").arg(modelPath);
        if (error)
            *error = m_lastError;
        return false;
    }
    return true;
}

QVector<Segment> WhisperAsr::transcribe(const std::vector<float> &samples,
                                        const QString &language, int threads,
                                        QString *error, const ProgressFn &progress,
                                        const AbortFn &abort)
{
    QVector<Segment> segments;
    if (!m_ctx) {
        if (error)
            *error = QStringLiteral("no whisper model is loaded");
        return segments;
    }
    if (samples.empty()) {
        if (error)
            *error = QStringLiteral("no audio samples");
        return segments;
    }
    m_detectedLanguage.clear();

    // Beam search plus the temperature fallback is the decode the B1 tuning
    // pass settled on: base greedy turned "语音" into "运营" on the Chinese
    // sample, while the same weights decoded by beam search in CTranslate2 got
    // it right. no_context stays false so one window conditions the next (the
    // plain CLI behaviour); suppress_blank and non-speech tokens keep silence
    // and music from becoming text.
    whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_BEAM_SEARCH);
    params.print_realtime = false;
    params.print_progress = false;
    params.print_timestamps = false;
    params.print_special = false;
    params.translate = false;
    params.no_context = false;
    params.single_segment = false;
    params.suppress_blank = true;
    params.suppress_nst = true;
    params.temperature = 0.0f;
    params.temperature_inc = 0.2f;
    params.beam_search.beam_size = 5;
    params.n_threads = threads > 0 ? threads : 4;

    Callbacks callbacks;
    callbacks.progress = &progress;
    callbacks.abort = &abort;
    if (progress) {
        params.progress_callback = progressCallback;
        params.progress_callback_user_data = &callbacks;
    }
    if (abort) {
        params.abort_callback = abortCallback;
        params.abort_callback_user_data = &callbacks;
    }

    const QByteArray languageCode = language.trimmed().toLower().toUtf8();
    // whisper.cpp's whisper_full() with detect_language returns right after the
    // detection pass, with zero segments: it is a detect-only mode, not a
    // "detect and transcribe" flag. Detect through the public API first, then
    // run the real decode with the detected code.
    QString detected;
    if (languageCode.isEmpty()) {
        if (whisper_pcm_to_mel(m_ctx, samples.data(), int(samples.size()), params.n_threads) != 0) {
            if (error)
                *error = QStringLiteral("language detection failed");
            return segments;
        }
        std::vector<float> probabilities(size_t(whisper_lang_max_id()) + 1, 0.0f);
        const int langId = whisper_lang_auto_detect(m_ctx, 0, params.n_threads, probabilities.data());
        if (langId < 0) {
            if (error)
                *error = QStringLiteral("language detection failed");
            return segments;
        }
        detected = QString::fromUtf8(whisper_lang_str(langId));
    }
    const QByteArray runLanguage = languageCode.isEmpty() ? detected.toUtf8() : languageCode;
    params.language = runLanguage.constData();
    params.detect_language = false;
    params.carry_initial_prompt = false;

    if (whisper_full(m_ctx, params, samples.data(), int(samples.size())) != 0) {
        if (error) {
            *error = callbacks.aborted.load() ? QStringLiteral("cancelled")
                                              : QStringLiteral("whisper_full failed");
        }
        return segments;
    }

    const int langId = whisper_full_lang_id(m_ctx);
    m_detectedLanguage = QString::fromUtf8(whisper_lang_str(langId));

    const int count = whisper_full_n_segments(m_ctx);
    segments.reserve(count);
    for (int i = 0; i < count; ++i) {
        Segment segment;
        // whisper reports centiseconds.
        segment.startMs = qint64(whisper_full_get_segment_t0(m_ctx, i)) * 10;
        segment.endMs = qint64(whisper_full_get_segment_t1(m_ctx, i)) * 10;
        segment.text = QString::fromUtf8(whisper_full_get_segment_text(m_ctx, i)).trimmed();
        segments.append(segment);
    }
    return segments;
}

} // namespace Asr
