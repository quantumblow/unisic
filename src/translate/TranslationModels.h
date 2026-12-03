#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <qqmlregistration.h>

// The local translation model store. The CTranslate2 engine is compiled into
// every build; the Opus-MT packs are data files under
// <AppDataLocation>/translation/<id>/, never carried by an installer.
//
// Exactly two packs exist for now (zh->en and en->zh), converted from
// Helsinki-NLP/opus-mt-* with `--quantization int8`. Every file is pinned by
// byte count and SHA-256 from dev/docs/models-manifest.json, because a
// half-downloaded or edited model.bin must name itself instead of failing
// inside CTranslate2 with a decode error.
//
// A pack is a DIRECTORY of five files that CTranslate2 and SentencePiece read
// in place. A future download step (TODO A2) fills one directory at a time;
// this class owns the on-disk truth, the path layout and the verification.
class TranslationModels : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by AppContext")

    // [{id, name, bytes, sizeText, installed, state}] for both directions, so
    // Settings can show one row per pack without a property each.
    Q_PROPERTY(QVariantList packStates READ packStates NOTIFY stateChanged)
    // At least one pack is fully present.
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
    // <AppDataLocation>/translation, created on demand by openFolder().
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)

public:
    explicit TranslationModels(QObject *parent = nullptr);

    // "en-zh" (source English, target Chinese) and "zh-en".
    static QStringList packIds();
    // "English to Chinese" / "Chinese to English", localized.
    static QString packName(const QString &id);
    // The pinned byte total for a whole pack, or -1 for an unknown id.
    static qint64 packBytes(const QString &id);
    // <AppData>/translation/<id>. UNISIC_TRANSLATION_MODEL_DIR replaces the
    // root, which is how a developer or a harness points the engine at a
    // checkout of the converted packs instead of the per-user data dir.
    static QString packDir(const QString &id);
    static QString rootDir();
    static bool known(const QString &id);

    // The pack that can translate `text` into `target`, or an empty string when
    // the pair is outside the v1 Chinese<->English scope. This is the single
    // direction rule; the engine and the UI both read it.
    static QString packForText(const QString &text, const QString &target);
    // The reason packForText() came back empty, as a stable token:
    // "target-unsupported", "same-language" or "source-unsupported". Empty
    // when a pack does match.
    static QString unsupportedReason(const QString &text, const QString &target);

    static bool installed(const QString &id);
    static bool anyInstalled();
    bool ready() const;
    QString folder() const;
    QVariantList packStates() const;

    // Re-hashes every pinned file. Called on the worker thread before a model
    // is loaded, so a damaged pack is reported by name. The error names the
    // first file that does not match.
    static bool verify(const QString &id, QString *error);

    // True when the pack this target needs is installed. The target alone
    // decides the direction; the source text is not known in Settings.
    Q_INVOKABLE bool installedForTarget(const QString &target) const;

    Q_INVOKABLE void openFolder();
    // Removes a pack directory (the engine drops it on its next load).
    Q_INVOKABLE void remove(const QString &id);

signals:
    void stateChanged();

private:
    // Files smaller than this are hashed every time; model.bin is hashed only
    // by verify(), which runs once per load.
    static QStringList fileNames();
};
