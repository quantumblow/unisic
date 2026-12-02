#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include "asr/BilingualSubtitles.h"

// BL1's pure half: the language tag, the two bilingual writers, the sidecar
// format and the files a recording's translation owns. No network, no model.
class BilingualSubtitlesTest : public QObject
{
    Q_OBJECT

private slots:
    void languageTags();
    void pathsBesideTheRecording();
    void bilingualSrtHasTwoLines();
    void translationFirstWritesTranslationAbove();
    void failedSegmentKeepsOnlyTheSource();
    void bilingualVttUsesClassesAndEscapes();
    void multilineTextStaysOnOneLine();
    void sidecarRoundTrips();
    void sidecarRejectsOtherJson();
    void companionFilesFollowTheRecording();
};

namespace {

Bilingual::Segment makeSegment(qint64 startMs, qint64 endMs, const QString &source,
                              const QString &translation, bool translated,
                              const QString &track = QString())
{
    Bilingual::Segment segment;
    segment.startMs = startMs;
    segment.endMs = endMs;
    segment.source = source;
    segment.translation = translation;
    segment.translated = translated;
    segment.track = track;
    return segment;
}

bool touch(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("x") == 1;
}

} // namespace

void BilingualSubtitlesTest::languageTags()
{
    QCOMPARE(Bilingual::languageTag(QStringLiteral("Simplified Chinese")), QStringLiteral("zh"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("中文")), QStringLiteral("zh"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("zh-CN")), QStringLiteral("zh"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("Traditional Chinese")),
             QStringLiteral("zh_TW"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("Brazilian Portuguese")),
             QStringLiteral("pt_BR"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("EN")), QStringLiteral("en"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("Español")), QStringLiteral("es"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("日本語")), QStringLiteral("ja"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("Klingon")), QStringLiteral("klingon"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("C++")), QStringLiteral("c"));
    QCOMPARE(Bilingual::languageTag(QString()), QStringLiteral("translation"));
    QCOMPARE(Bilingual::languageTag(QStringLiteral("   ")), QStringLiteral("translation"));
    // A typed target must never be able to escape the recording's folder.
    const QString hostile = Bilingual::languageTag(QStringLiteral("../../etc/passwd"));
    QVERIFY(!hostile.contains(QLatin1Char('/')));
    QVERIFY(!hostile.contains(QLatin1Char('\\')));
    QVERIFY(!hostile.contains(QLatin1String("..")));
}

void BilingualSubtitlesTest::pathsBesideTheRecording()
{
    const QString dir = QDir::tempPath();
    QCOMPARE(Bilingual::sidecarPath(dir + QStringLiteral("/talk.mp4"),
                                    QStringLiteral("Simplified Chinese")),
             dir + QStringLiteral("/talk.zh.transcript.json"));
    QCOMPARE(Bilingual::bilingualPath(dir + QStringLiteral("/talk.mp4"),
                                      QStringLiteral("Simplified Chinese"),
                                      QStringLiteral("srt")),
             dir + QStringLiteral("/talk.zh.bilingual.srt"));
    QCOMPARE(Bilingual::bilingualPath(dir + QStringLiteral("/my talk.webm"),
                                      QStringLiteral("Japanese"), QStringLiteral("vtt")),
             dir + QStringLiteral("/my talk.ja.bilingual.vtt"));
    QVERIFY(Bilingual::bilingualPath(dir + QStringLiteral("/talk.mp4"),
                                     QStringLiteral("Japanese"), QStringLiteral("ass"))
                .isEmpty());
    QVERIFY(Bilingual::sidecarPath(QString(), QStringLiteral("English")).isEmpty());
}

void BilingualSubtitlesTest::bilingualSrtHasTwoLines()
{
    const QVector<Bilingual::Segment> segments{
        makeSegment(1000, 3200, QStringLiteral("The model learns."),
                    QStringLiteral("模型会学习。"), true, QStringLiteral("Microphone")),
        makeSegment(3400, 5000, QStringLiteral("We call this training."), QString(), false),
    };
    const QString srt = Bilingual::toBilingualSrt(segments);
    QVERIFY(srt.contains(QStringLiteral(
        "1\n00:00:01,000 --> 00:00:03,200\n[Microphone] The model learns.\n"
        "模型会学习。\n\n")));
    // A failed cue is still usable: its source line is there, and there is no
    // empty second line.
    QVERIFY(srt.contains(QStringLiteral(
        "2\n00:00:03,400 --> 00:00:05,000\nWe call this training.\n\n")));
    QVERIFY(!srt.contains(QStringLiteral("We call this training.\n\n\n")));
}

void BilingualSubtitlesTest::translationFirstWritesTranslationAbove()
{
    const QVector<Bilingual::Segment> segments{
        makeSegment(1000, 2000, QStringLiteral("Source"), QStringLiteral("Translation"), true),
    };
    const QString srt = Bilingual::toBilingualSrt(segments, true);
    QVERIFY(srt.contains(QStringLiteral(
        "00:00:01,000 --> 00:00:02,000\nTranslation\nSource\n\n")));
}

void BilingualSubtitlesTest::failedSegmentKeepsOnlyTheSource()
{
    // A stale translation on a failed segment must not be presented as one.
    const QVector<Bilingual::Segment> segments{
        makeSegment(0, 1000, QStringLiteral("Source"), QStringLiteral("Stale"), false),
    };
    const QString srt = Bilingual::toBilingualSrt(segments);
    QVERIFY(srt.contains(QStringLiteral("Source\n\n")));
    QVERIFY(!srt.contains(QStringLiteral("Stale")));
}

void BilingualSubtitlesTest::bilingualVttUsesClassesAndEscapes()
{
    const QVector<Bilingual::Segment> segments{
        makeSegment(1000, 3200, QStringLiteral("<b> &"), QStringLiteral("译文"), true,
                    QStringLiteral("Desktop")),
    };
    const QString vtt = Bilingual::toBilingualVtt(segments);
    QVERIFY(vtt.startsWith(QStringLiteral("WEBVTT\n\n")));
    QVERIFY(vtt.contains(QStringLiteral("00:00:01.000 --> 00:00:03.200")));
    QVERIFY(vtt.contains(QStringLiteral(
        "<c.source>[Desktop] &lt;b&gt; &amp;</c>\n<c.translation>译文</c>")));
}

void BilingualSubtitlesTest::multilineTextStaysOnOneLine()
{
    const QVector<Bilingual::Segment> segments{
        makeSegment(0, 1000, QStringLiteral("first\nsecond\r\nthird"),
                    QStringLiteral("eins\nzwei"), true),
    };
    const QString srt = Bilingual::toBilingualSrt(segments);
    QVERIFY(srt.contains(QStringLiteral("first second third\neins zwei\n\n")));
    QVERIFY(!srt.contains(QStringLiteral("first\nsecond")));
}

void BilingualSubtitlesTest::sidecarRoundTrips()
{
    Bilingual::Document document;
    document.recording = QStringLiteral("/tmp/talk.mp4");
    document.sourceTranscript = QStringLiteral("/tmp/talk.transcript.json");
    document.sourceLanguage = QStringLiteral("en");
    document.target = QStringLiteral("Simplified Chinese");
    document.targetTag = QStringLiteral("zh");
    document.model = QStringLiteral("mock-model");
    document.endpointHost = QStringLiteral("127.0.0.1");
    document.created = QDateTime::currentDateTimeUtc();
    document.track = QStringLiteral("Microphone");
    document.segments = {
        makeSegment(0, 1000, QStringLiteral("Hello"), QStringLiteral("你好"), true,
                    QStringLiteral("Microphone")),
        makeSegment(1200, 2000, QStringLiteral("Failed line"), QString(), false,
                    QStringLiteral("Microphone")),
    };
    const QByteArray json = Bilingual::toJson(document).toUtf8();
    QVERIFY(json.contains("\"format\": \"unisic.transcript.translation\""));

    Bilingual::Document parsed;
    QString error;
    QVERIFY2(Bilingual::fromJson(json, &parsed, &error), qPrintable(error));
    QCOMPARE(parsed.recording, document.recording);
    QCOMPARE(parsed.sourceTranscript, document.sourceTranscript);
    QCOMPARE(parsed.sourceLanguage, document.sourceLanguage);
    QCOMPARE(parsed.target, document.target);
    QCOMPARE(parsed.targetTag, document.targetTag);
    QCOMPARE(parsed.model, document.model);
    QCOMPARE(parsed.endpointHost, document.endpointHost);
    QCOMPARE(parsed.track, document.track);
    QVERIFY(parsed.created.isValid());
    QCOMPARE(parsed.segments.size(), 2);
    QCOMPARE(parsed.segments.at(0).translation, QStringLiteral("你好"));
    QVERIFY(parsed.segments.at(0).translated);
    QVERIFY(!parsed.segments.at(1).translated);
    QVERIFY(parsed.segments.at(1).translation.isEmpty());
}

void BilingualSubtitlesTest::sidecarRejectsOtherJson()
{
    Bilingual::Document document;
    QString error;
    QVERIFY(!Bilingual::fromJson(QByteArrayLiteral("{}"), &document, &error));
    QVERIFY(!error.isEmpty());

    QVERIFY(!Bilingual::fromJson(
        QByteArrayLiteral("{\"format\":\"unisic.transcript\",\"version\":1,\"segments\":[]}"),
        &document, &error));
    QVERIFY(error.contains(QStringLiteral("sidecar")));

    QVERIFY(!Bilingual::fromJson(
        QByteArrayLiteral("{\"format\":\"unisic.transcript.translation\",\"version\":99}"),
        &document, &error));
    QVERIFY(error.contains(QStringLiteral("version")));

    QVERIFY(!Bilingual::fromJson(
        QByteArrayLiteral("{\"format\":\"unisic.transcript.translation\",\"version\":1,"
                          "\"segments\":[3]}"),
        &document, &error));
    QVERIFY(error.contains(QStringLiteral("segment")));
}

void BilingualSubtitlesTest::companionFilesFollowTheRecording()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    const QString sourceJson = dir.filePath(QStringLiteral("talk.transcript.json"));
    const QString sourceSrt = dir.filePath(QStringLiteral("talk.srt"));
    const QString sidecar = dir.filePath(QStringLiteral("talk.zh.transcript.json"));
    const QString bilingualSrt = dir.filePath(QStringLiteral("talk.zh.bilingual.srt"));
    const QString bilingualVtt = dir.filePath(QStringLiteral("talk.zh.bilingual.vtt"));
    const QString otherLanguage = dir.filePath(QStringLiteral("talk.de.bilingual.srt"));
    const QString dottedTag = dir.filePath(QStringLiteral("talk.zh.extra.transcript.json"));
    const QString otherStem = dir.filePath(QStringLiteral("other.zh.bilingual.srt"));
    for (const QString &path : {recording, sourceJson, sourceSrt, sidecar, bilingualSrt,
                                bilingualVtt, otherLanguage, dottedTag, otherStem}) {
        QVERIFY2(touch(path), qPrintable(path));
    }

    const QStringList companions = Bilingual::companionPaths(recording);
    QCOMPARE(companions, (QStringList{otherLanguage, bilingualSrt, bilingualVtt, sidecar}));
    QVERIFY(!companions.contains(sourceJson));
    QVERIFY(!companions.contains(sourceSrt));
    QVERIFY(!companions.contains(dottedTag));
    QVERIFY(!companions.contains(otherStem));

    const QStringList bilingual = Bilingual::bilingualPaths(recording);
    QCOMPARE(bilingual, (QStringList{otherLanguage, bilingualSrt, bilingualVtt}));
}

QTEST_APPLESS_MAIN(BilingualSubtitlesTest)
#include "BilingualSubtitlesTest.moc"
