#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include "TestZip.h"
#include "translate/TranslationArchive.h"

// The stored-ZIP reader the model download uses. The real release archives are
// created with ZIP_STORED; these fixtures cover the structure, the expected
// names, the harmless extras and the unsafe shapes that must be rejected.
class TranslationArchiveTest : public QObject
{
    Q_OBJECT

private slots:
    void extractsExpectedFiles();
    void ignoresExtras();
    void rejectsMissingFile();
    void rejectsTraversal();
    void rejectsCompressedEntry();
    void rejectsDuplicate();
    void rejectsBadArchive();

private:
    QString writeZip(const QTemporaryDir &dir, const QByteArray &bytes);
};

QString TranslationArchiveTest::writeZip(const QTemporaryDir &dir, const QByteArray &bytes)
{
    const QString path = dir.path() + QStringLiteral("/test.zip");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(bytes);
    file.close();
    return path;
}

void TranslationArchiveTest::extractsExpectedFiles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
        {QStringLiteral("model.bin"), QByteArrayLiteral("0123456789")},
    }));
    const QString out = dir.path() + QStringLiteral("/out");
    QString error;
    QVERIFY2(Translate::extractStoredZip(zip, out, {QStringLiteral("config.json"),
                                                    QStringLiteral("model.bin")},
                                         &error),
             qPrintable(error));
    QFile config(out + QStringLiteral("/config.json"));
    QVERIFY(config.open(QIODevice::ReadOnly));
    QCOMPARE(config.readAll(), QByteArrayLiteral("{}"));
    QCOMPARE(QFileInfo(out + QStringLiteral("/model.bin")).size(), qint64(10));
}

void TranslationArchiveTest::ignoresExtras()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("LICENSE"), QByteArrayLiteral("license")},
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
    }));
    const QString out = dir.path() + QStringLiteral("/out");
    QString error;
    QVERIFY2(Translate::extractStoredZip(zip, out, {QStringLiteral("config.json")}, &error),
             qPrintable(error));
    QVERIFY(QFileInfo::exists(out + QStringLiteral("/config.json")));
    QVERIFY(!QFileInfo::exists(out + QStringLiteral("/LICENSE")));
}

void TranslationArchiveTest::rejectsMissingFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
    }));
    QString error;
    QVERIFY(!Translate::extractStoredZip(zip, dir.path() + QStringLiteral("/out"),
                                         {QStringLiteral("config.json"),
                                          QStringLiteral("model.bin")},
                                         &error));
    QVERIFY(error.contains(QStringLiteral("model.bin")));
}

void TranslationArchiveTest::rejectsTraversal()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("../evil"), QByteArrayLiteral("x")},
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
    }));
    QString error;
    QVERIFY(!Translate::extractStoredZip(zip, dir.path() + QStringLiteral("/out"),
                                         {QStringLiteral("../evil")}, &error));
    QVERIFY(!QFileInfo::exists(dir.path() + QStringLiteral("/evil")));
}

void TranslationArchiveTest::rejectsCompressedEntry()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
    }, 8));
    QString error;
    QVERIFY(!Translate::extractStoredZip(zip, dir.path() + QStringLiteral("/out"),
                                         {QStringLiteral("config.json")}, &error));
    QVERIFY(error.contains(QStringLiteral("compressed")));
}

void TranslationArchiveTest::rejectsDuplicate()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, makeStoredZip({
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
        {QStringLiteral("config.json"), QByteArrayLiteral("{}")},
    }));
    QString error;
    QVERIFY(!Translate::extractStoredZip(zip, dir.path() + QStringLiteral("/out"),
                                         {QStringLiteral("config.json")}, &error));
    QVERIFY(error.contains(QStringLiteral("duplicate")));
}

void TranslationArchiveTest::rejectsBadArchive()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString zip = writeZip(dir, QByteArrayLiteral("not a zip"));
    QString error;
    QVERIFY(!Translate::extractStoredZip(zip, dir.path() + QStringLiteral("/out"),
                                         {QStringLiteral("config.json")}, &error));
    QVERIFY(!error.isEmpty());
}

QTEST_GUILESS_MAIN(TranslationArchiveTest)
#include "TranslationArchiveTest.moc"
