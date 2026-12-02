#pragma once
#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <qqmlregistration.h>

class Settings;
class QNetworkAccessManager;
class QNetworkReply;

// The whisper.cpp ggml model store: one click-to-download file per tier in
// <AppDataLocation>/whisper/. Nothing is carried by the installers (the whole
// model-download policy lives in docs/dev/TODO.md), so every tier is pinned by
// URL, size and SHA-256 exactly like the PaddleOCR packs.
//
// base (147,951,465 bytes) is the default; small (487,601,967) is the accurate
// download. Both are MIT Whisper weights converted by whisper.cpp.
//
// A partial transfer is kept as "<file>.part" and resumed with an HTTP Range
// header, so an interrupted download is a head start instead of a restart.
// A finished file is renamed into place only after its size and SHA-256 match
// the pins; verify() re-checks the hash again before a transcription loads the
// model, so a file altered on disk names itself instead of failing inside
// whisper.
class WhisperModels : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by AppContext")

    // The selected tier from Settings::transcriptionTier, resolved to a real pin.
    Q_PROPERTY(QString tier READ tier WRITE setTier NOTIFY tierChanged)
    // [{id, name, bytes, sizeText, installed, state}] for every tier, so
    // Settings can list all states without one property each.
    Q_PROPERTY(QVariantList tierStates READ tierStates NOTIFY stateChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY stateChanged)
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    // The tier being fetched, "" while idle.
    Q_PROPERTY(QString downloadingTier READ downloadingTier NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // The selected tier's file is present at its pinned size.
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
    // The selected tier's size, localized ("141 MB"); "" for an unknown id.
    Q_PROPERTY(QString selectedSizeText READ selectedSizeText NOTIFY stateChanged)
    // The pinned file name ("ggml-base.bin"), for the manual-download hint.
    Q_PROPERTY(QString selectedFile READ selectedFile NOTIFY tierChanged)
    // <AppDataLocation>/whisper, created on demand by openFolder().
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)

public:
    explicit WhisperModels(Settings *settings = nullptr, QObject *parent = nullptr);

    static QStringList tierIds();
    // "Base" / "Small"; an unknown id comes back unchanged.
    static QString tierName(const QString &tier);
    // The pinned byte count, or -1 for an unknown id.
    static qint64 tierBytes(const QString &tier);
    // The file actually read: <AppData>/whisper/<pin file name>.
    static QString modelPath(const QString &tier);
    // The hosts a tier may be fetched from, in order: the official
    // revision-pinned Hugging Face URL, then a transport mirror with the same
    // layout. UNISIC_WHISPER_MODEL_BASE replaces the whole list when an
    // operator sets it. Every base is only a host; the pins still verify the
    // bytes.
    static QStringList downloadBases();
    // The URL a tier is fetched from: the first base plus the pinned file.
    static QString downloadUrl(const QString &tier);
    // downloadBases() with the host that last worked moved to the front.
    static QStringList orderedBases(const QStringList &bases, const QString &preferred);
    static bool known(const QString &tier);

    QString tier() const;
    void setTier(const QString &tier);
    bool installed(const QString &tier) const;
    bool ready() const { return installed(tier()); }
    QString selectedPath() const;
    QString selectedSizeText() const;
    QString selectedFile() const;
    QString folder() const;
    QVariantList tierStates() const;
    // Out of line: QPointer::operator== needs QNetworkReply complete, and this
    // header only forward-declares it. Qt 6.8 (Ubuntu's, and the AppImage's Qt)
    // instantiates the comparison and refuses the header; Qt 6.10 happens not
    // to, which is why the Fedora build never caught it.
    bool downloading() const;
    qreal progress() const { return m_progress; }
    QString downloadingTier() const { return m_downloadTier; }
    QString error() const { return m_error; }

    // Re-hashes a finished file against its pin. Called off the GUI thread by
    // the transcription job before whisper loads it. A missing file fails with
    // a message that names the model.
    static bool verify(const QString &tier, QString *error);

    // Manual fallback: the file's download page in the desktop browser, and the
    // model folder (created if missing) for a file fetched by hand.
    Q_INVOKABLE void openDownloadPage(const QString &tier) const;
    // The transport mirror's file listing, for a network where the official
    // page is unreachable from the browser too.
    Q_INVOKABLE void openMirrorPage() const;
    Q_INVOKABLE void openFolder();
    Q_INVOKABLE void download(const QString &tier);
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void remove(const QString &tier);

signals:
    void stateChanged();
    void progressChanged();
    void tierChanged();
    // Emitted when an explicit download finishes or fails. `error` is empty on
    // success. The transcription viewer uses it to start the queued job.
    void downloadFinished(const QString &tier, bool ok, const QString &error);

private:
    void fetch();
    void fail(const QString &message);
    QNetworkAccessManager *nam();

    Settings *m_settings = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    QString m_downloadTier;
    int m_baseIndex = 0;
    QStringList m_bases;
    QString m_error;
    QByteArray m_sha;
    qint64 m_bytes = 0;
    bool m_cancelled = false;
    qreal m_progress = 0;
};
