#pragma once

#include <QString>
#include <QStringList>

// Text preparation and sanity checks for the local NMT engine (Opus-MT through
// CTranslate2). The measurements behind these rules are in dev/docs/TODO.md
// ("Prep results"): a bare "Language" came back as "语言语言语言", while
// "Language." translated correctly, and "PNG" was read as Papua New Guinea
// unless it was wrapped so the model copied it through.
//
// Nothing here is specific to CTranslate2; the remote LLM path keeps its own
// numbered-line prompt and does not need these guards.
namespace TextGuards {

// A line that ends on a word character gets a terminal stop, so the model sees
// a sentence instead of a bare token. Lines that already end in punctuation,
// empty lines, and lines that are only numbers ("1.2", "42") come back as is.
QString normalized(const QString &line);

struct Protected {
    QString text;       // the line with xTOKENx wrappers in place
    QStringList tokens; // original tokens, in the order they were wrapped
};

// Wraps all-caps ASCII tokens (PNG, MP4, URL, HTTP) as xTOKENx. The model copies
// an unknown token through instead of expanding it; restoreAcronyms unwraps it.
Protected protectAcronyms(const QString &line);
QString restoreAcronyms(const QString &translated, const QStringList &tokens);

// True when the answer repeats a short unit back to back ("语言语言语言",
// "格式格式格式格式格式") or is empty. That is the degenerate shape the model falls
// into on fragments, and the caller should retry or fall back.
bool looksDegenerate(const QString &source, const QString &translated);

// True when the answer is the source again, ignoring whitespace. A service
// that echoes the input has not translated it; the OCR overlay and the
// bilingual subtitle writer share this one guard so they cannot disagree.
bool looksUnchanged(const QString &source, const QString &translation);

} // namespace TextGuards
