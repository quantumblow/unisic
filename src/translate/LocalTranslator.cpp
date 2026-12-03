#include "LocalTranslator.h"

#include "TextGuards.h"
#include "TranslationModels.h"

#include <QDebug>
#include <QThread>

#include <ctranslate2/translator.h>
#include <sentencepiece_processor.h>

#include <algorithm>
#include <exception>
#include <string>
#include <vector>

namespace {

// Opus-MT is a sentence-level model. Eight lines per decode call gives the
// measured throughput (about 6 ms per OCR line on four threads) with a small
// enough unit that Cancel is felt between groups instead of after a whole page.
constexpr int kBatchLines = 8;

QString fromUtf8(const std::string &value)
{
    return QString::fromUtf8(value.data(), int(value.size()));
}

std::string toUtf8(const QString &value)
{
    const QByteArray bytes = value.toUtf8();
    return std::string(bytes.constData(), size_t(bytes.size()));
}

struct Item {
    QString source;                    // the line the user sees
    std::vector<std::string> tokens;   // SentencePiece pieces plus </s>
    QStringList protectedTokens;       // tokens wrapped by protectAcronyms()
    bool translatable = false;
};

} // namespace

namespace Translate {

struct LocalTranslator::Impl {
    std::unique_ptr<ctranslate2::Translator> engine;
    std::unique_ptr<sentencepiece::SentencePieceProcessor> source;
    std::unique_ptr<sentencepiece::SentencePieceProcessor> target;
    QString loadedPack;
    QString loadedDir;
    QString lastError;

    void reset()
    {
        engine.reset();
        source.reset();
        target.reset();
        loadedPack.clear();
        loadedDir.clear();
    }

    bool load(const QString &packId, const QString &modelDir, QString *error)
    {
        if (engine && packId == loadedPack && modelDir == loadedDir)
            return true;
        reset();
        if (!TranslationModels::known(packId)) {
            *error = QStringLiteral("unknown translation model %1").arg(packId);
            return false;
        }
        // The hash pass is the promise that a file on disk is the model that
        // was measured. It runs once per load, not once per request.
        if (!TranslationModels::verify(packId, error))
            return false;
        try {
            auto sourceProcessor = std::make_unique<sentencepiece::SentencePieceProcessor>();
            auto targetProcessor = std::make_unique<sentencepiece::SentencePieceProcessor>();
            const std::string sourcePath = toUtf8(modelDir + QStringLiteral("/source.spm"));
            const std::string targetPath = toUtf8(modelDir + QStringLiteral("/target.spm"));
            if (!sourceProcessor->Load(sourcePath).ok()) {
                *error = QStringLiteral("could not load source.spm in %1").arg(modelDir);
                return false;
            }
            if (!targetProcessor->Load(targetPath).ok()) {
                *error = QStringLiteral("could not load target.spm in %1").arg(modelDir);
                return false;
            }
            ctranslate2::ReplicaPoolConfig config;
            const int cores = QThread::idealThreadCount();
            config.num_threads_per_replica =
                size_t(std::max(1, std::min(4, cores > 1 ? cores - 1 : 1)));
            auto translator = std::make_unique<ctranslate2::Translator>(
                toUtf8(modelDir), ctranslate2::Device::CPU, ctranslate2::ComputeType::INT8,
                std::vector<int>{0}, false, config);
            // Keep the old pair alive until the new decode objects are ready, so
            // a failed switch does not leave a half-loaded state.
            engine = std::move(translator);
            source = std::move(sourceProcessor);
            target = std::move(targetProcessor);
            loadedPack = packId;
            loadedDir = modelDir;
            return true;
        } catch (const std::exception &e) {
            reset();
            *error = QString::fromUtf8(e.what());
            return false;
        }
    }

    QString decode(const std::vector<std::string> &tokens) const
    {
        std::string text;
        target->Decode(tokens, &text);
        return fromUtf8(text).trimmed();
    }

    QStringList run(const std::vector<int> &indices, const std::vector<Item> &items,
                    const ctranslate2::TranslationOptions &options)
    {
        std::vector<std::vector<std::string>> batch;
        batch.reserve(indices.size());
        for (const int index : indices)
            batch.push_back(items.at(size_t(index)).tokens);
        const std::vector<ctranslate2::TranslationResult> results =
            engine->translate_batch(batch, options);
        QStringList out;
        out.reserve(int(results.size()));
        for (const ctranslate2::TranslationResult &result : results) {
            if (result.hypotheses.empty())
                out.append(QString());
            else
                out.append(decode(result.hypotheses.at(0)));
        }
        return out;
    }
};

LocalTranslator::LocalTranslator() : m_impl(std::make_unique<Impl>()) {}
LocalTranslator::~LocalTranslator() = default;

bool LocalTranslator::loaded() const
{
    return m_impl && m_impl->engine != nullptr;
}

QString LocalTranslator::packId() const
{
    return m_impl ? m_impl->loadedPack : QString();
}

QString LocalTranslator::modelDir() const
{
    return m_impl ? m_impl->loadedDir : QString();
}

LocalTranslator::Output LocalTranslator::translate(const QStringList &lines,
                                                   const QString &packId,
                                                   const QString &modelDir,
                                                   const AbortFn &abort,
                                                   const ProgressFn &progress)
{
    Output out;
    out.lines.resize(lines.size());
    if (lines.isEmpty())
        return out;
    if (!m_impl->load(packId, modelDir, &out.error))
        return out;

    std::vector<Item> items(size_t(lines.size()));
    std::vector<int> pending;
    pending.reserve(size_t(lines.size()));
    for (int i = 0; i < lines.size(); ++i) {
        Item &item = items[size_t(i)];
        item.source = lines.at(i);
        // A blank line stays blank: Opus-MT has nothing to translate and an
        // empty input would decode to a random continuation.
        if (item.source.trimmed().isEmpty())
            continue;
        TextGuards::Protected guarded =
            TextGuards::protectAcronyms(TextGuards::normalized(item.source));
        item.protectedTokens = guarded.tokens;
        if (!m_impl->source->Encode(toUtf8(guarded.text), &item.tokens).ok()) {
            out.error = QStringLiteral("SentencePiece could not encode a line");
            out.lines.clear();
            return out;
        }
        // Marian input is the SentencePiece pieces followed by the end token.
        // Without it the decoder runs on a prefix and can lose the sentence.
        item.tokens.push_back("</s>");
        item.translatable = true;
        pending.push_back(i);
    }
    if (pending.empty())
        return out;

    ctranslate2::TranslationOptions options;
    options.beam_size = 4;
    // Keep the measured decode as the default; the retry below is the only
    // place that changes it.
    for (size_t start = 0; start < pending.size(); start += kBatchLines) {
        if (abort && abort()) {
            out.cancelled = true;
            out.lines.clear();
            return out;
        }
        const size_t end = std::min(pending.size(), start + kBatchLines);
        const std::vector<int> group(pending.begin() + start, pending.begin() + end);
        const QStringList translated = m_impl->run(group, items, options);
        for (int i = 0; i < group.size() && i < translated.size(); ++i) {
            Item &item = items[size_t(group[size_t(i)])];
            out.lines[group[size_t(i)]] =
                TextGuards::restoreAcronyms(translated.at(i), item.protectedTokens);
        }
        if (progress)
            progress(int(end), int(pending.size()));
    }

    // The fragments Opus-MT used to repeat still show up on a blank or
    // punctuation-free line. One retry with a repetition penalty is cheaper
    // than sending a visible "语言语言语言" to the page.
    std::vector<int> degenerate;
    for (const int index : pending) {
        const Item &item = items[size_t(index)];
        if (TextGuards::looksDegenerate(item.source, out.lines.at(index)))
            degenerate.push_back(index);
    }
    if (!degenerate.empty()) {
        ctranslate2::TranslationOptions retry;
        retry.beam_size = 4;
        retry.repetition_penalty = 1.2f;
        retry.no_repeat_ngram_size = 3;
        if (abort && abort()) {
            out.cancelled = true;
            out.lines.clear();
            return out;
        }
        const QStringList retried = m_impl->run(degenerate, items, retry);
        for (int i = 0; i < degenerate.size() && i < retried.size(); ++i) {
            const int index = degenerate[size_t(i)];
            const Item &item = items[size_t(index)];
            QString text = TextGuards::restoreAcronyms(retried.at(i), item.protectedTokens);
            if (!TextGuards::looksDegenerate(item.source, text))
                out.lines[index] = text;
        }
    }
    return out;
}

} // namespace Translate
