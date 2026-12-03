#include <QFile>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "translate/TranslationModels.h"

// The A2 downloader against a real release zip served over local HTTP. Set
// UNISIC_TRANSLATION_DOWNLOAD_TEST_ZIP to opus-mt-en-zh-int8-v2.zip (the
// pinned asset); the test SKIPs otherwise because the bytes are never in git.
// What it proves is the code the release download runs: one zip, an HTTP Range
// resume from a seeded .part, the archive pin, extraction, the per-file pins,
// the final verify and Delete.
class TranslationDownloadTest : public QObject
{
    Q_OBJECT

private slots:
    void downloadsAndRemoves();
    void cancelThenResume();
};

namespace {

QString g_zip;
bool g_stall = false;

void serve(QTcpSocket *socket)
{
    QByteArray request;
    QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, request]() mutable {
        request += socket->readAll();
        if (!request.contains("\r\n\r\n"))
            return;
        QObject::disconnect(socket, &QTcpSocket::readyRead, socket, nullptr);
        const QList<QByteArray> lines = request.split('\n');
        if (lines.isEmpty())
            return;
        QFile handle(g_zip);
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
        header += "Content-Type: application/zip\r\nConnection: close\r\n\r\n";
        socket->write(header);
        if (g_stall) {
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

bool zipReady()
{
    const QString zip = qEnvironmentVariable("UNISIC_TRANSLATION_DOWNLOAD_TEST_ZIP");
    if (zip.isEmpty() || !QFileInfo::exists(zip))
        return false;
    g_zip = zip;
    return true;
}

} // namespace

void TranslationDownloadTest::downloadsAndRemoves()
{
    if (!zipReady())
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_ZIP does not name the en-zh release zip");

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

    // Seed the .part with a megabyte of the real zip, so the first request has
    // to honour Range and the archive hash still has to match.
    const QByteArray partPath = root.path().toLocal8Bit()
                                + "/opus-mt-en-zh-int8-v2.zip.part";
    {
        QFile source(g_zip);
        QFile part(QString::fromLocal8Bit(partPath));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QVERIFY(part.open(QIODevice::WriteOnly));
        const QByteArray prefix = source.read(1 << 20);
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
    QVERIFY(!QFileInfo::exists(root.path() + QStringLiteral("/opus-mt-en-zh-int8-v2.zip.part")));
    QVERIFY(!QFileInfo::exists(root.path() + QStringLiteral("/opus-mt-en-zh-int8-v2.zip")));

    models.remove(QStringLiteral("en-zh"));
    QVERIFY(!TranslationModels::installed(QStringLiteral("en-zh")));
    QVERIFY(!QFileInfo::exists(root.path() + QStringLiteral("/en-zh")));

    qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qunsetenv("UNISIC_TRANSLATION_MODEL_BASE");
}

void TranslationDownloadTest::cancelThenResume()
{
    if (!zipReady())
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_ZIP does not name the en-zh release zip");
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
    QVERIFY(QFileInfo::exists(root.path() + QStringLiteral("/opus-mt-en-zh-int8-v2.zip.part")));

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
