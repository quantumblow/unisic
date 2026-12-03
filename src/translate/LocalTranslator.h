#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace Translate {

// The CTranslate2 + Opus-MT backend: one loaded pack, one translation at a
// time. The object owns no Qt event loop state and is meant to be called from a
// worker thread; the caller serializes calls.
//
// Input is one string per line, output is exactly one string per input line.
// The guards in TextGuards are applied here, not by the caller: a bare OCR
// fragment must reach the model as a sentence, and all-caps tokens are wrapped
// so the model copies "PNG" through instead of expanding it to a country name.
class LocalTranslator
{
public:
    struct Output {
        QStringList lines; // one per input line, empty on error
        QString error;     // technical detail, empty on success
        bool cancelled = false;
    };
    using AbortFn = std::function<bool()>;
    // Called after each internal batch with the number of finished lines.
    using ProgressFn = std::function<void(int done, int total)>;

    LocalTranslator();
    ~LocalTranslator();
    LocalTranslator(const LocalTranslator &) = delete;
    LocalTranslator &operator=(const LocalTranslator &) = delete;

    // Loads the pack on the first call (or when the pack or directory changes),
    // verifies every pinned file first, then translates. A failed load leaves
    // the object unloaded so the next call can retry after a download.
    Output translate(const QStringList &lines, const QString &packId, const QString &modelDir,
                     const AbortFn &abort = {}, const ProgressFn &progress = {});

    bool loaded() const;
    QString packId() const;
    QString modelDir() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace Translate
