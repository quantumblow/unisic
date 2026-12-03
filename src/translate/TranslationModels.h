#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <qqmlregistration.h>

#include <memory>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QCryptographicHash;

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
// in place. download() fills one directory at a time, file by file, from the
// quantumblow/unisic-models releases; this class owns the on-disk truth, the
// path layout, the transfer and the verification.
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
    Q_PROPERTY(bool downloading READ downloading NOTIFY stateChanged)
    // 0..1 across the whole pack, not the file being fetched.
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    // The pack being fetched, "" while idle.
    Q_PROPERTY(QString downloadingPack READ downloadingPack NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    explicit TranslationModels(QObject *parent = nullptr);
    ~TranslationModels() override;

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

    // The fixed release tag for a pack ("opus-mt-en-zh-int8-v1").
    static QString releaseTag(const QString &id);
    // Where the five files come from, in order. The default is the pack's own
    // release (one tag per direction, never the app release: the beta updater
    // reads the newest app release). UNISIC_TRANSLATION_MODEL_BASE replaces it
    // with an operator mirror that serves <base><id>/<file>. Either way the
    // size and SHA-256 pins stay in this file.
    static QStringList downloadBases(const QString &id);
    static QString downloadUrl(const QString &id, const QString &file);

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
    // Downloads one pack's five files in order. Only one pack is fetched at a
    // time; an installed pack is a no-op that reports success.
    Q_INVOKABLE void download(const QString &id);
    Q_INVOKABLE void cancelDownload();
    // Removes a pack directory (the engine drops it on its next load).
    Q_INVOKABLE void remove(const QString &id);

    bool downloading() const;
    qreal progress() const { return m_progress; }
    QString downloadingPack() const { return m_pack; }
    QString error() const { return m_error; }

signals:
    void stateChanged();
    void progressChanged();
    // An explicit download finished or failed. `error` is empty on success.
    // The OCR result window uses this to retry the translation it held back.
    void downloadFinished(const QString &id, bool ok, const QString &error);

private:
    // The five file names, in transfer order.
    static QStringList fileNames();
    QNetworkAccessManager *nam();
    void startNextFile();
    void readAvailable();
    void fileFinished();
    void finishPack();
    void fail(const QString &message);

    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    QString m_pack;
    QStringList m_files;
    int m_fileIndex = 0;
    qint64 m_packBytes = 0;
    qint64 m_doneBytes = 0;
    qint64 m_fileBytes = 0;
    qint64 m_fileReceived = 0;
    QByteArray m_fileSha;
    QString m_error;
    // A write or size problem noticed while data is still arriving; aborting
    // the reply makes finished() see OperationCanceledError, so the real cause
    // is kept here.
    QString m_problem;
    bool m_resume = false;
    bool m_cancelled = false;
    qreal m_progress = 0;
};
