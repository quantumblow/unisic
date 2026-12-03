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
// Helsinki-NLP/opus-mt-* with `--quantization int8`. A pack is a DIRECTORY of
// five files that CTranslate2 and SentencePiece read in place. The download is
// ONE zip per direction (the five files plus LICENSE and NOTICE), because five
// assets per language clutter the release page and a manual download. Every
// inner file is still pinned by byte count and SHA-256, and the zip itself is
// pinned too, so a half-downloaded or edited archive names itself instead of
// failing inside CTranslate2 with a decode error.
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
    // 0..1 through the zip transfer and the unpack step.
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    // The pack being fetched, "" while idle.
    Q_PROPERTY(QString downloadingPack READ downloadingPack NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    explicit TranslationModels(QObject *parent = nullptr);
    ~TranslationModels() override;

    // "en-zh" (source English, target Chinese) and "zh-en".
    static QStringList packIds();
    // "en -> zh" / "zh -> en", language ids rather than translated prose.
    static QString packName(const QString &id);
    // The pinned download size of the whole zip, or -1 for an unknown id.
    static qint64 packBytes(const QString &id);
    // <AppData>/translation/<id>. UNISIC_TRANSLATION_MODEL_DIR replaces the
    // root, which is how a developer or a harness points the engine at a
    // checkout of the converted packs instead of the per-user data dir.
    static QString packDir(const QString &id);
    static QString rootDir();
    static bool known(const QString &id);

    // The fixed release tag for a pack ("opus-mt-en-zh-int8-v2").
    static QString releaseTag(const QString &id);
    // The release asset name ("opus-mt-en-zh-int8-v2.zip").
    static QString archiveName(const QString &id);
    // Where the zip comes from, in order. The default is the pack's own release
    // (one tag per direction, never the app release: the beta updater reads the
    // newest app release). UNISIC_TRANSLATION_MODEL_BASE replaces it with an
    // operator mirror that serves <base><id>/<zip>. Either way the pins stay.
    static QStringList downloadBases(const QString &id);
    static QString downloadUrl(const QString &id);
    // The human-facing release page, for the manual download button.
    static QString releasePage(const QString &id);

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
    // Opens <AppData>/translation/<id>, the directory a manual zip extraction
    // has to fill.
    Q_INVOKABLE void openPackFolder(const QString &id);
    // Downloads one pack's single zip, verifies it, unpacks the five files and
    // verifies them. Only one pack is fetched at a time; an installed pack is
    // a no-op that reports success.
    Q_INVOKABLE void download(const QString &id);
    Q_INVOKABLE void cancelDownload();
    // Removes a pack directory and any kept zip or unpack directory.
    Q_INVOKABLE void remove(const QString &id);
    // Opens the release page in the browser, for a manual zip download.
    Q_INVOKABLE void openDownloadPage(const QString &id) const;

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
    // The five file names inside the zip and in the installed directory.
    static QStringList fileNames();
    static bool verifyInDir(const QString &id, const QString &dir, QString *error);
    QNetworkAccessManager *nam();
    void readAvailable();
    void archiveFinished();
    void installArchive();
    void fail(const QString &message);
    QString archivePath(const QString &id) const;
    QString archivePartPath(const QString &id) const;
    QString unpackDir(const QString &id) const;

    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    QString m_pack;
    qint64 m_archiveBytes = 0;
    qint64 m_received = 0;
    QByteArray m_archiveSha;
    QString m_error;
    // A write or size problem noticed while data is still arriving; aborting
    // the reply makes finished() see OperationCanceledError, so the real cause
    // is kept here.
    QString m_problem;
    bool m_resume = false;
    bool m_cancelled = false;
    bool m_installing = false;
    qreal m_progress = 0;
};
