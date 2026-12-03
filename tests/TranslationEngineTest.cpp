#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "Settings.h"
#include "translate/LocalTranslator.h"
#include "translate/TextGuards.h"
#include "translate/TranslationEngine.h"
#include "translate/TranslationModels.h"

// The local translation engine seam. The model-gated tests read
// UNISIC_TRANSLATION_MODEL_DIR and SKIP when it is not set or the packs are
// absent: an installer and CI never carry model data, so a missing pack is the
// normal state, not a failure.
class TranslationEngineTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void pairScope();
    void pinsAreComplete();
    void downloadUrls();
    void missingPackNamesItself();
    void backendFollowsPreference();
    void translatesWithThePinnedModel();
};

void TranslationEngineTest::initTestCase()
{
    // Settings writes a config file; keep it inside the QtTest sandbox.
    QStandardPaths::setTestModeEnabled(true);
}

void TranslationEngineTest::pairScope()
{
    // The v1 scope is Chinese<->English and nothing else. Target names are the
    // English prompt values LanguagePresets.qml writes.
    QCOMPARE(TranslationModels::packForText(QStringLiteral("Hello world."),
                                            QStringLiteral("Simplified Chinese")),
             QStringLiteral("en-zh"));
    QCOMPARE(TranslationModels::packForText(QStringLiteral("你好，世界。"), QStringLiteral("English")),
             QStringLiteral("zh-en"));
    QVERIFY(TranslationModels::packForText(QStringLiteral("你好"), QStringLiteral("Simplified Chinese"))
                .isEmpty());
    QCOMPARE(TranslationModels::unsupportedReason(QStringLiteral("你好"),
                                                  QStringLiteral("Simplified Chinese")),
             QStringLiteral("same-language"));
    QCOMPARE(TranslationModels::unsupportedReason(QStringLiteral("Hello"), QStringLiteral("English")),
             QStringLiteral("source-unsupported"));
    QCOMPARE(TranslationModels::unsupportedReason(QStringLiteral("Hello"), QStringLiteral("Japanese")),
             QStringLiteral("target-unsupported"));
    // Traditional is inside "Chinese" by substring but the packs write
    // Simplified, so promising it would be a lie.
    QCOMPARE(TranslationModels::unsupportedReason(QStringLiteral("Hello"),
                                                  QStringLiteral("Traditional Chinese")),
             QStringLiteral("target-unsupported"));
}

void TranslationEngineTest::pinsAreComplete()
{
    QCOMPARE(TranslationModels::packIds(),
             (QStringList{QStringLiteral("en-zh"), QStringLiteral("zh-en")}));
    QCOMPARE(TranslationModels::packBytes(QStringLiteral("en-zh")), qint64(82496669));
    QCOMPARE(TranslationModels::packBytes(QStringLiteral("zh-en")), qint64(82496952));
    QVERIFY(TranslationModels::known(QStringLiteral("en-zh")));
    QVERIFY(!TranslationModels::known(QStringLiteral("en-ja")));
    QVERIFY(!TranslationModels::packName(QStringLiteral("en-zh")).isEmpty());
}

void TranslationEngineTest::downloadUrls()
{
    QCOMPARE(TranslationModels::releaseTag(QStringLiteral("en-zh")),
             QStringLiteral("opus-mt-en-zh-int8-v2"));
    QCOMPARE(TranslationModels::releaseTag(QStringLiteral("zh-en")),
             QStringLiteral("opus-mt-zh-en-int8-v2"));
    QVERIFY(TranslationModels::releaseTag(QStringLiteral("en-ja")).isEmpty());
    QCOMPARE(TranslationModels::archiveName(QStringLiteral("en-zh")),
             QStringLiteral("opus-mt-en-zh-int8-v2.zip"));
    QCOMPARE(TranslationModels::downloadUrl(QStringLiteral("en-zh")),
             QStringLiteral("https://github.com/quantumblow/unisic-models/releases/download/"
                            "opus-mt-en-zh-int8-v2/opus-mt-en-zh-int8-v2.zip"));

    const QByteArray previous = qgetenv("UNISIC_TRANSLATION_MODEL_BASE");
    qputenv("UNISIC_TRANSLATION_MODEL_BASE", "https://mirror.example.test/packs");
    // A mirror root is id-neutral: the pack id is the first path segment and
    // the pins do not move.
    QCOMPARE(TranslationModels::downloadUrl(QStringLiteral("zh-en")),
             QStringLiteral("https://mirror.example.test/packs/zh-en/"
                            "opus-mt-zh-en-int8-v2.zip"));
    if (previous.isEmpty())
        qunsetenv("UNISIC_TRANSLATION_MODEL_BASE");
    else
        qputenv("UNISIC_TRANSLATION_MODEL_BASE", previous);
}

void TranslationEngineTest::missingPackNamesItself()
{
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    const QByteArray previous = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", empty.path().toLocal8Bit());
    // Restore even when an assertion returns early, or a later test inherits
    // this temporary (model-less) root.
    const auto restore = qScopeGuard([previous] {
        if (previous.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previous);
    });
    Q_UNUSED(restore);
    QVERIFY(!TranslationModels::anyInstalled());

    Settings settings;
    // The QtTest sandbox keeps a config between runs; start from "no remote"
    // so configured() can only be true through a local pack.
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());
    settings.setTranslationEngine(QStringLiteral("auto"));
    TranslationEngine engine(&settings);
    QVERIFY(!engine.configured());

    TranslationEngine::Request request;
    request.kind = TranslationEngine::Request::WholeText;
    request.text = QStringLiteral("Hello");
    request.target = QStringLiteral("Simplified Chinese");
    QString error;
    bool called = false;
    engine.translate(request, {},
                     [&](const QString &, const QStringList &, const QString &message, bool) {
                         called = true;
                         error = message;
                     });
    QVERIFY(called);
    QVERIFY2(error.contains(QStringLiteral("English to Chinese")), qPrintable(error));
    QVERIFY2(error.contains(QStringLiteral("not installed")), qPrintable(error));
}

void TranslationEngineTest::backendFollowsPreference()
{
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    const QByteArray previous = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", empty.path().toLocal8Bit());
    const auto restore = qScopeGuard([previous] {
        if (previous.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previous);
    });
    Q_UNUSED(restore);

    Settings settings;
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());
    settings.setTranslationEngine(QStringLiteral("auto"));
    settings.setTranslationEndpoint(QStringLiteral("https://api.example.test/v1"));
    settings.setTranslationModel(QStringLiteral("mock"));
    TranslationEngine engine(&settings);
    QVERIFY(engine.configured());
    QCOMPARE(engine.backendFor(QStringLiteral("Hello"), QStringLiteral("Simplified Chinese")),
             TranslationEngine::Backend::Remote);

    // Local only: a configured endpoint must not be used behind the user's back.
    settings.setTranslationEngine(QStringLiteral("local"));
    QVERIFY(!engine.configured());
    QCOMPARE(engine.backendFor(QStringLiteral("Hello"), QStringLiteral("Simplified Chinese")),
             TranslationEngine::Backend::None);

    // Remote only: no local pack is present here, so Auto is the same as Remote.
    settings.setTranslationEngine(QStringLiteral("auto"));
    settings.setTranslationEndpoint(QString());
    QVERIFY(!engine.configured());
    QCOMPARE(engine.backendFor(QStringLiteral("Hello"), QStringLiteral("Simplified Chinese")),
             TranslationEngine::Backend::None);
    // Leave the sandbox without a remote endpoint for the next run.
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());
}

void TranslationEngineTest::translatesWithThePinnedModel()
{
    if (qgetenv("UNISIC_TRANSLATION_MODEL_DIR").isEmpty())
        QSKIP("UNISIC_TRANSLATION_MODEL_DIR is not set");
    if (!TranslationModels::installed(QStringLiteral("en-zh"))
        || !TranslationModels::installed(QStringLiteral("zh-en")))
        QSKIP("the pinned translation packs are not present");

    QString error;
    QVERIFY2(TranslationModels::verify(QStringLiteral("en-zh"), &error), qPrintable(error));

    Translate::LocalTranslator local;
    const auto output =
        local.translate({QStringLiteral("Language"), QStringLiteral("Export as PNG.")},
                        QStringLiteral("en-zh"), TranslationModels::packDir(QStringLiteral("en-zh")));
    QVERIFY2(output.error.isEmpty(), qPrintable(output.error));
    QCOMPARE(output.lines.size(), 2);
    // The guard turned the bare "Language" into a sentence; the measured
    // failure without it was "语言语言语言".
    QVERIFY2(output.lines.at(0).contains(QStringLiteral("语言")),
             qPrintable(output.lines.at(0)));
    QVERIFY(!TextGuards::looksDegenerate(QStringLiteral("Language"), output.lines.at(0)));
    // protectAcronyms() keeps PNG a format name, not Papua New Guinea.
    QVERIFY2(output.lines.at(1).contains(QStringLiteral("PNG")),
             qPrintable(output.lines.at(1)));

    const auto reverse =
        local.translate({QStringLiteral("设置")}, QStringLiteral("zh-en"),
                        TranslationModels::packDir(QStringLiteral("zh-en")));
    QVERIFY2(reverse.error.isEmpty(), qPrintable(reverse.error));
    QCOMPARE(reverse.lines.size(), 1);
    QVERIFY2(reverse.lines.at(0).contains(QStringLiteral("Setting"), Qt::CaseInsensitive),
             qPrintable(reverse.lines.at(0)));

    // Through the seam: Auto picks the local backend for this pair and returns
    // one line per input line, which is what the picture cover mapping needs.
    Settings settings;
    settings.setTranslationEngine(QStringLiteral("auto"));
    TranslationEngine engine(&settings);
    QCOMPARE(engine.backendFor(QStringLiteral("Language"), QStringLiteral("Simplified Chinese")),
             TranslationEngine::Backend::Local);
    TranslationEngine::Request request;
    request.kind = TranslationEngine::Request::Numbered;
    request.target = QStringLiteral("Simplified Chinese");
    request.lines = {QStringLiteral("Language"), QStringLiteral("Settings")};
    bool done = false;
    QStringList doneLines;
    QString doneError;
    engine.translate(request, {},
                     [&](const QString &, const QStringList &lines, const QString &message, bool) {
                         done = true;
                         doneLines = lines;
                         doneError = message;
                     });
    QTRY_VERIFY_WITH_TIMEOUT(done, 30000);
    QVERIFY2(doneError.isEmpty(), qPrintable(doneError));
    QCOMPARE(doneLines.size(), 2);
    QVERIFY(doneLines.at(0).contains(QStringLiteral("语言")));
}

QTEST_GUILESS_MAIN(TranslationEngineTest)
#include "TranslationEngineTest.moc"
