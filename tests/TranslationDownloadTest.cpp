#include <QFile>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "translate/TranslationModels.h"

// The A2 downloader against a real local HTTP server. The model bytes are the
// converted packs, which are never in git, so the test SKIPs unless
// UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR names a directory that contains
// en-zh/ and zh-en/ (the same layout the engine test uses). What it proves is
// the code the release download runs: five files in order, an HTTP Range
// resume from a seeded .part, a size and SHA-256 check per file, the final
// whole-pack verify, and Delete.
class TranslationDownloadTest : public QObject
{
    Q_OBJECT

private slots:
    void downloadsAndRemoves();
    void cancelThenResume();
};

namespace {

QString g_source;
bool g_stall = false;

QByteArray readFilePart(QFile &file, qint64 offset, qint64 bytes)
{
    if (!file.seek(offset))
        return {};
    return file.read(bytes);
}

void serve(QTcpSocket *socket)
{
    // One request per connection; the downloader never pipelines.
    QByteArray request;
    QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, request]() mutable {
        request += socket->readAll();
        if (!request.contains("\r\n\r\n"))
            return;
        QObject::disconnect(socket, &QTcpSocket::readyRead, socket, nullptr);
        const QList<QByteArray> lines = request.split('\n');
        if (lines.isEmpty())
            return;
        const QList<QByteArray> first = lines.first().trimmed().split(' ');
        if (first.size() < 2)
            return;
        const QString path = QString::fromUtf8(first.at(1));
        const QString file = g_source + path;
        QFile handle(file);
        if (!handle.open(QIODevice::ReadOnly)) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
            return;
        }
        qint64 start = 0;
        for (const QByteArray &line : lines) {
            if (!line.toLower().startsWith("range:"))
                continue;
            const int dash = line.indexOf('-');
            if (dash > 0) {
                bool ok = false;
                const qint64 value = line.mid(line.indexOf(':') + 1, dash - line.indexOf(':') - 1)
                                         .trimmed()
                                         .toLongLong(&ok);
                if (ok)
                    start = value;
            }
        }
        if (start < 0 || start >= handle.size())
            start = 0;
        const qint64 length = handle.size() - start;
        QByteArray header = start > 0 ? "HTTP/1.1 206 Partial Content\r\n"
                                      : "HTTP/1.1 200 OK\r\n";
        header += "Content-Length: " + QByteArray::number(length) + "\r\n";
        if (start > 0) {
            header += "Content-Range: bytes " + QByteArray::number(start) + "-"
                      + QByteArray::number(handle.size() - 1) + "/"
                      + QByteArray::number(handle.size()) + "\r\n";
        }
        header += "Content-Type: application/octet-stream\r\nConnection: close\r\n\r\n";
        socket->write(header);
        if (g_stall) {
            // A body shorter than Content-Length, then silence: the client
            // reads a little and waits, which is where Cancel lands.
            socket->write(handle.read(64));
            socket->flush();
            return;
        }
        handle.seek(start);
        while (!handle.atEnd()) {
            const QByteArray chunk = handle.read(1 << 20);
            if (chunk.isEmpty())
                break;
            socket->write(chunk);
            socket->flush();
        }
        socket->disconnectFromHost();
    });
}

} // namespace

void TranslationDownloadTest::downloadsAndRemoves()
{
    const QString source = qEnvironmentVariable("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR");
    if (source.isEmpty())
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR is not set");
    if (!QFileInfo::exists(source + QStringLiteral("/en-zh/model.bin"))
        || !QFileInfo::exists(source + QStringLiteral("/zh-en/model.bin")))
        QSKIP("the pinned translation packs are not present in the test directory");
    g_source = source;

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server] {
        while (QTcpSocket *socket = server.nextPendingConnection()) {
            serve(socket);
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
        }
    });

    qputenv("UNISIC_TRANSLATION_MODEL_DIR", root.path().toLocal8Bit());
    qputenv("UNISIC_TRANSLATION_MODEL_BASE",
            QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()).toLocal8Bit());

    // Seed a model.bin.part so the transfer has to honour Range on the largest
    // file; the smaller files still start at zero.
    const QString packRoot = root.path() + QStringLiteral("/en-zh");
    QVERIFY(QDir().mkpath(packRoot));
    {
        QFile sourceModel(source + QStringLiteral("/en-zh/model.bin"));
        QVERIFY(sourceModel.open(QIODevice::ReadOnly));
        QFile part(packRoot + QStringLiteral("/model.bin.part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        const QByteArray prefix = readFilePart(sourceModel, 0, 1 << 20);
        QCOMPARE(prefix.size(), 1 << 20);
        QCOMPARE(part.write(prefix), qint64(prefix.size()));
    }

    TranslationModels models;
    QEventLoop loop;
    bool finished = false;
    bool ok = false;
    QString error;
    QObject::connect(&models, &TranslationModels::downloadFinished, &loop,
                     [&](const QString &, bool good, const QString &message) {
                         finished = true;
                         ok = good;
                         error = message;
                         loop.quit();
                     });
    QTimer::singleShot(180000, &loop, &QEventLoop::quit);
    models.download(QStringLiteral("en-zh"));
    loop.exec();
    QVERIFY2(finished, "the download did not finish in 180 s");
    QVERIFY2(ok, qPrintable(error));
    QVERIFY(TranslationModels::installed(QStringLiteral("en-zh")));
    QVERIFY(models.progress() >= 0.999);
    QVERIFY2(TranslationModels::verify(QStringLiteral("en-zh"), &error), qPrintable(error));
    QVERIFY(!TranslationModels::installed(QStringLiteral("zh-en")));

    models.remove(QStringLiteral("en-zh"));
    QVERIFY(!TranslationModels::installed(QStringLiteral("en-zh")));
    QVERIFY(!QFileInfo::exists(packRoot));

    qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qunsetenv("UNISIC_TRANSLATION_MODEL_BASE");
}

void TranslationDownloadTest::cancelThenResume()
{
    const QString source = qEnvironmentVariable("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR");
    if (source.isEmpty())
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR is not set");
    if (!QFileInfo::exists(source + QStringLiteral("/en-zh/model.bin")))
        QSKIP("the pinned translation pack is not present in the test directory");
    g_source = source;
    g_stall = true;

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server] {
        while (QTcpSocket *socket = server.nextPendingConnection()) {
            serve(socket);
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
        }
    });
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", root.path().toLocal8Bit());
    qputenv("UNISIC_TRANSLATION_MODEL_BASE",
            QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()).toLocal8Bit());

    TranslationModels models;
    QEventLoop first;
    bool finished = false;
    bool ok = true;
    QString error;
    bool cancelled = false;
    QObject::connect(&models, &TranslationModels::downloadFinished, &first,
                     [&](const QString &, bool good, const QString &message) {
                         finished = true;
                         ok = good;
                         error = message;
                         first.quit();
                     });
    QObject::connect(&models, &TranslationModels::progressChanged, &first, [&] {
        if (!cancelled && models.progress() > 0) {
            cancelled = true;
            models.cancelDownload();
        }
    });
    QTimer::singleShot(30000, &first, &QEventLoop::quit);
    models.download(QStringLiteral("en-zh"));
    first.exec();
    QVERIFY2(finished, "the stalled download did not stop in 30 s");
    QVERIFY(!ok);
    QVERIFY2(error.contains(QStringLiteral("cancelled"), Qt::CaseInsensitive), qPrintable(error));
    const QDir pack(root.path() + QStringLiteral("/en-zh"));
    QVERIFY(!pack.entryList({QStringLiteral("*.part")}, QDir::Files).isEmpty());

    // The same pack, now served normally: the kept .part turns the second
    // attempt into a Range resume and the result still passes verify().
    g_stall = false;
    QEventLoop second;
    bool finishedAgain = false;
    bool okAgain = false;
    QString errorAgain;
    QObject::connect(&models, &TranslationModels::downloadFinished, &second,
                     [&](const QString &, bool good, const QString &message) {
                         finishedAgain = true;
                         okAgain = good;
                         errorAgain = message;
                         second.quit();
                     });
    QTimer::singleShot(180000, &second, &QEventLoop::quit);
    models.download(QStringLiteral("en-zh"));
    second.exec();
    QVERIFY2(finishedAgain, "the resumed download did not finish in 180 s");
    QVERIFY2(okAgain, qPrintable(errorAgain));
    QVERIFY(TranslationModels::installed(QStringLiteral("en-zh")));
    QVERIFY2(TranslationModels::verify(QStringLiteral("en-zh"), &errorAgain),
             qPrintable(errorAgain));

    qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qunsetenv("UNISIC_TRANSLATION_MODEL_BASE");
}

QTEST_GUILESS_MAIN(TranslationDownloadTest)
#include "TranslationDownloadTest.moc"
