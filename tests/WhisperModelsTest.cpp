#include <QtTest>

#include "asr/WhisperModels.h"

// The download host list: Hugging Face first, then a transport mirror with the
// same layout. The pins verify the bytes either way, so this is only about
// which host is asked. An operator's UNISIC_WHISPER_MODEL_BASE replaces the
// whole list.
class WhisperModelsTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { qunsetenv("UNISIC_WHISPER_MODEL_BASE"); }
    void cleanup() { qunsetenv("UNISIC_WHISPER_MODEL_BASE"); }

    void basesAreTheOfficialHostThenTheMirror();
    void anOverrideReplacesTheList();
    void urlsUseTheFirstBase();
    void remembersTheHostThatWorked();
};

void WhisperModelsTest::basesAreTheOfficialHostThenTheMirror()
{
    const QStringList bases = WhisperModels::downloadBases();
    QCOMPARE(bases.size(), 2);
    QVERIFY(bases[0].startsWith(QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/")));
    QVERIFY(bases[1].startsWith(QStringLiteral("https://hf-mirror.com/ggerganov/whisper.cpp/resolve/")));
    QVERIFY(bases[0].endsWith(QLatin1Char('/')));
    QVERIFY(bases[1].endsWith(QLatin1Char('/')));
    // The same pinned revision on both, so the two hosts serve the same file.
    const QString revision = QStringLiteral("5359861c739e955e79d9a303bcbc70fb988958b1/");
    QVERIFY(bases[0].contains(revision));
    QVERIFY(bases[1].contains(revision));
}

void WhisperModelsTest::anOverrideReplacesTheList()
{
    qputenv("UNISIC_WHISPER_MODEL_BASE", "https://mirror.example/whisper");
    QCOMPARE(WhisperModels::downloadBases(),
             QStringList{QStringLiteral("https://mirror.example/whisper/")});
    qputenv("UNISIC_WHISPER_MODEL_BASE", "https://mirror.example/whisper/");
    QCOMPARE(WhisperModels::downloadBases(),
             QStringList{QStringLiteral("https://mirror.example/whisper/")});
}

void WhisperModelsTest::remembersTheHostThatWorked()
{
    const QStringList bases{QStringLiteral("https://a/"), QStringLiteral("https://b/"),
                            QStringLiteral("https://c/")};
    QCOMPARE(WhisperModels::orderedBases(bases, QStringLiteral("https://c/")),
             (QStringList{QStringLiteral("https://c/"), QStringLiteral("https://a/"),
                          QStringLiteral("https://b/")}));
    // Already first, empty and unknown all leave the order alone.
    QCOMPARE(WhisperModels::orderedBases(bases, QStringLiteral("https://a/")), bases);
    QCOMPARE(WhisperModels::orderedBases(bases, QString()), bases);
    QCOMPARE(WhisperModels::orderedBases(bases, QStringLiteral("https://nope/")), bases);
}

void WhisperModelsTest::urlsUseTheFirstBase()
{
    const QString first = WhisperModels::downloadBases().first();
    QCOMPARE(WhisperModels::downloadUrl(QStringLiteral("base")),
             first + QStringLiteral("ggml-base.bin"));
    QCOMPARE(WhisperModels::downloadUrl(QStringLiteral("small")),
             first + QStringLiteral("ggml-small.bin"));
}

QTEST_MAIN(WhisperModelsTest)
#include "WhisperModelsTest.moc"
