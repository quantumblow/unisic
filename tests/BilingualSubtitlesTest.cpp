#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include "asr/BilingualSubtitles.h"
#include "asr/TranscriptDocument.h"

// BL1's pure half: the language tag, the two bilingual writers, the sidecar
// format and the files a recording's translation owns. No network, no model.
class BilingualSubtitlesTest : public QObject
{
    Q_OBJECT

private slots:
    void languageTags();
    void translationPresetsHaveDistinctTags();
    void pathsBesideTheRecording();
    void sidecarBilingualPaths();
    void translatedOnlyPaths();
    void translatedOnlyWriters();
    void bilingualSrtHasTwoLines();
    void translationFirstWritesTranslationAbove();
    void failedSegmentKeepsOnlyTheSource();
    void bilingualVttUsesClassesAndEscapes();
    void multilineTextStaysOnOneLine();
    void sidecarRoundTrips();
    void sidecarRejectsOtherJson();
    void companionFilesFollowTheRecording();
    void translationsAreDiscoveredBesideTheRecording();
    void unreadableSidecarIsCountedNotListed();
    void emptySidecarIsListedButContributesNoTranslation();
    void displayRowsMatchByTrackAndTimestamps();
    void displayRowsIgnoreAStaleTranslation();
    void displayRowsUseTheSourceText();
    void displayRowsConsumeEachCueOnce();
    void displayRowsFallBackToTimestampsWithoutATrack();
    void displayLinesFollowTheViewModeAndOrder();
    void failedCueFallsBackToTheSourceInEveryMode();
    void pairTracksPairsOverlapAndShortGaps();
    void pairTracksKeepMissingSides();
    void pairTracksSortsUnsortedInput();
    void assEventsApplyModeOrderAndTrackLabels();
    void assEventsDropEmptyLinesAndClampTimes();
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

bool writeSidecar(const QString &path, const Bilingual::Document &document)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly)
           && file.write(Bilingual::toJson(document).toUtf8()) >= 0;
}

Bilingual::Document sidecarDocument(const QString &target, const QString &tag,
                                    const QString &track,
                                    const QVector<Bilingual::Segment> &segments)
{
    Bilingual::Document document;
    document.recording = QStringLiteral("/somewhere/else/talk.mp4");
    document.sourceTranscript = QStringLiteral("/somewhere/else/talk.transcript.json");
    document.sourceLanguage = QStringLiteral("en");
    document.target = target;
    document.targetTag = tag;
    document.model = QStringLiteral("mock");
    document.created = QDateTime::currentDateTimeUtc();
    document.track = track;
    document.segments = segments;
    return document;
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

void BilingualSubtitlesTest::translationPresetsHaveDistinctTags()
{
    // The preset list lives in QML (LanguagePresets.qml) so both windows share
    // it; the file tag comes from the C++ alias table. A preset added without a
    // mapping would silently fall back to a slug of its own name, so check the
    // two stay in step.
    QFile presets(QStringLiteral(UNISIC_SOURCE_DIR "/qml/LanguagePresets.qml"));
    QVERIFY2(presets.open(QIODevice::ReadOnly), "qml/LanguagePresets.qml is missing");
    const QString text = QString::fromUtf8(presets.readAll());
    const int start = text.indexOf(QStringLiteral("translationTargets"));
    QVERIFY2(start >= 0, "LanguagePresets.qml has no translationTargets array");
    const int end = text.indexOf(QLatin1Char(']'), start);
    QVERIFY2(end > start, "the translationTargets array is not closed");

    QStringList targets;
    const QRegularExpression quoted(QStringLiteral("\"([^\"]+)\""));
    auto matches = quoted.globalMatch(text.mid(start, end - start));
    while (matches.hasNext())
        targets.append(matches.next().captured(1));
    QVERIFY2(targets.size() >= 15, "the preset scan found almost nothing");

    QSet<QString> tags;
    for (const QString &name : targets) {
        const QString tag = Bilingual::languageTag(name);
        QVERIFY2(!tag.isEmpty() && tag != QStringLiteral("translation"),
                 qPrintable(name + QStringLiteral(" has no file tag")));
        // The fallback for a name missing from the alias table is a slug of the
        // name itself ("English" -> "english", not "en").
        QString slug;
        for (const QChar c : name.toLower()) {
            if (c.isLetterOrNumber() && c.unicode() < 128)
                slug.append(c);
            else if (!slug.isEmpty() && !slug.endsWith(QLatin1Char('-')))
                slug.append(QLatin1Char('-'));
        }
        while (slug.endsWith(QLatin1Char('-')))
            slug.chop(1);
        QVERIFY2(tag != slug,
                 qPrintable(name + QStringLiteral(" has no alias in BilingualSubtitles.cpp")));
        QVERIFY2(!tags.contains(tag),
                 qPrintable(name + QStringLiteral(" shares the tag ") + tag));
        tags.insert(tag);
    }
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

void BilingualSubtitlesTest::sidecarBilingualPaths()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    const QString sidecar = Bilingual::sidecarPath(recording, QStringLiteral("Polish"));
    QCOMPARE(sidecar, dir.filePath(QStringLiteral("talk.pl.transcript.json")));
    // Same name the writer used, so opening and writing cannot disagree.
    QCOMPARE(Bilingual::bilingualPathForSidecar(sidecar, QStringLiteral("srt")),
             Bilingual::bilingualPath(recording, QStringLiteral("Polish"), QStringLiteral("srt")));
    QCOMPARE(Bilingual::bilingualPathForSidecar(sidecar, QStringLiteral("VTT")),
             Bilingual::bilingualPath(recording, QStringLiteral("Polish"), QStringLiteral("vtt")));
    // Two targets that resolve to the same tag still each own their own file:
    // the name comes from the sidecar, never rebuilt from the target name.
    QCOMPARE(Bilingual::bilingualPathForSidecar(
                 dir.filePath(QStringLiteral("talk.zh.extra.transcript.json")),
                 QStringLiteral("srt")),
             dir.filePath(QStringLiteral("talk.zh.extra.bilingual.srt")));
    QVERIFY(Bilingual::bilingualPathForSidecar(sidecar, QStringLiteral("ass")).isEmpty());
    QVERIFY(Bilingual::bilingualPathForSidecar(recording, QStringLiteral("srt")).isEmpty());
    QVERIFY(Bilingual::bilingualPathForSidecar(QString(), QStringLiteral("srt")).isEmpty());
}

void BilingualSubtitlesTest::translatedOnlyPaths()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    const QString sidecar = Bilingual::sidecarPath(recording, QStringLiteral("Polish"));
    QCOMPARE(Bilingual::translatedPath(recording, QStringLiteral("Polish"), QStringLiteral("srt")),
             dir.filePath(QStringLiteral("talk.pl.translated.srt")));
    QCOMPARE(Bilingual::translatedPathForSidecar(sidecar, QStringLiteral("srt")),
             dir.filePath(QStringLiteral("talk.pl.translated.srt")));
    QCOMPARE(Bilingual::translatedPathForSidecar(
                 dir.filePath(QStringLiteral("talk.zh.extra.transcript.json")),
                 QStringLiteral("VTT")),
             dir.filePath(QStringLiteral("talk.zh.extra.translated.vtt")));
    QVERIFY(Bilingual::translatedPath(recording, QStringLiteral("Polish"),
                                      QStringLiteral("ass"))
                .isEmpty());
    QVERIFY(Bilingual::translatedPathForSidecar(recording, QStringLiteral("srt")).isEmpty());
    // The suffix exists for this: "<stem>.<tag>.srt" is also the SOURCE
    // subtitle of a recording literally called "<stem>.<tag>.mp4", so a
    // translation must not be named that.
    QCOMPARE(Transcript::artifactPath(dir.filePath(QStringLiteral("talk.pl.mp4")),
                                      QStringLiteral("srt")),
             dir.filePath(QStringLiteral("talk.pl.srt")));
    QVERIFY(Bilingual::translatedPath(recording, QStringLiteral("Polish"),
                                      QStringLiteral("srt"))
            != dir.filePath(QStringLiteral("talk.pl.srt")));
}

void BilingualSubtitlesTest::translatedOnlyWriters()
{
    const QVector<Bilingual::Segment> segments{
        makeSegment(1000, 3200, QStringLiteral("The model learns."),
                    QStringLiteral("模型会学习。"), true, QStringLiteral("Microphone")),
        makeSegment(3400, 5000, QStringLiteral("Failed line"), QString(), false,
                    QStringLiteral("Microphone")),
    };
    const QString srt = Bilingual::toTranslatedSrt(segments);
    QVERIFY(srt.contains(QStringLiteral("模型会学习。")));
    QVERIFY(!srt.contains(QStringLiteral("The model learns.")));
    // A cue without a translation falls back to the source, exactly like the
    // viewer's Translation view, instead of writing an empty cue.
    QVERIFY(srt.contains(QStringLiteral("Failed line")));
    // One line per cue, and the translation never takes a [Track] prefix.
    QCOMPARE(srt.count(QStringLiteral(" --> ")), 2);
    QVERIFY(!srt.contains(QStringLiteral("[Microphone]")));

    const QString vtt = Bilingual::toTranslatedVtt(segments);
    QVERIFY(vtt.startsWith(QStringLiteral("WEBVTT")));
    QVERIFY(vtt.contains(QStringLiteral("<c.translation>模型会学习。</c>")));
    QVERIFY(vtt.contains(QStringLiteral("<c.source>Failed line</c>")));
    QVERIFY(!vtt.contains(QStringLiteral("The model learns.")));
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
    const QString translatedSrt = dir.filePath(QStringLiteral("talk.zh.translated.srt"));
    const QString translatedVtt = dir.filePath(QStringLiteral("talk.zh.translated.vtt"));
    const QString otherLanguage = dir.filePath(QStringLiteral("talk.de.bilingual.srt"));
    const QString dottedTag = dir.filePath(QStringLiteral("talk.zh.extra.transcript.json"));
    const QString otherStem = dir.filePath(QStringLiteral("other.zh.bilingual.srt"));
    for (const QString &path : {recording, sourceJson, sourceSrt, sidecar, bilingualSrt,
                                bilingualVtt, translatedSrt, translatedVtt, otherLanguage,
                                dottedTag, otherStem}) {
        QVERIFY2(touch(path), qPrintable(path));
    }

    const QStringList companions = Bilingual::companionPaths(recording);
    // BL4's translation-only pair is an attachment of the recording too, so
    // History's delete cleanup has to trash it with the rest.
    QCOMPARE(companions, (QStringList{otherLanguage, bilingualSrt, bilingualVtt, sidecar,
                                      translatedSrt, translatedVtt}));
    QVERIFY(!companions.contains(sourceJson));
    QVERIFY(!companions.contains(sourceSrt));
    QVERIFY(!companions.contains(dottedTag));
    QVERIFY(!companions.contains(otherStem));

    const QStringList bilingual = Bilingual::bilingualPaths(recording);
    QCOMPARE(bilingual, (QStringList{otherLanguage, bilingualSrt, bilingualVtt}));
}


void BilingualSubtitlesTest::translationsAreDiscoveredBesideTheRecording()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    QVERIFY(touch(recording));
    // The source transcript is not a translation sidecar and must never be
    // listed (or counted as broken) even when it does not parse here.
    QVERIFY(touch(dir.filePath(QStringLiteral("talk.transcript.json"))));
    QVERIFY(touch(dir.filePath(QStringLiteral("talk.zh.bilingual.srt"))));
    QVERIFY(touch(dir.filePath(QStringLiteral("talk.zh.extra.transcript.json"))));
    QVERIFY(touch(dir.filePath(QStringLiteral("other.zh.transcript.json"))));

    const QVector<Bilingual::Segment> zhSegments{
        makeSegment(1000, 3000, QStringLiteral("Hello"), QStringLiteral("你好"), true,
                    QStringLiteral("Microphone")),
        makeSegment(3000, 5000, QStringLiteral("Bye"), QString(), false,
                    QStringLiteral("Microphone"))};
    QVERIFY(writeSidecar(dir.filePath(QStringLiteral("talk.zh.transcript.json")),
                         sidecarDocument(QStringLiteral("Simplified Chinese"),
                                         QStringLiteral("zh"), QStringLiteral("Microphone"),
                                         zhSegments)));
    QVERIFY(writeSidecar(dir.filePath(QStringLiteral("talk.pl.transcript.json")),
                         sidecarDocument(QStringLiteral("Polish"), QStringLiteral("pl"),
                                         QString(), {makeSegment(1000, 3000,
                                                                 QStringLiteral("Hello"),
                                                                 QStringLiteral("Cześć"),
                                                                 true)})));
    // No targetTag: the file-name tag is the fallback identity.
    QVERIFY(writeSidecar(dir.filePath(QStringLiteral("talk.ko.transcript.json")),
                         sidecarDocument(QStringLiteral("Korean"), QString(),
                                         QString(), {makeSegment(1000, 3000,
                                                                 QStringLiteral("Hello"),
                                                                 QStringLiteral("안녕"),
                                                                 true)})));

    int unreadable = -1;
    const QVector<Bilingual::TranslationInfo> list =
        Bilingual::translationsFor(recording, &unreadable);
    QCOMPARE(unreadable, 0);
    QCOMPARE(list.size(), 3);
    QCOMPARE(list.at(0).target, QStringLiteral("Korean"));
    QCOMPARE(list.at(0).tag, QStringLiteral("ko"));
    QCOMPARE(list.at(0).path, dir.filePath(QStringLiteral("talk.ko.transcript.json")));
    QCOMPARE(list.at(1).target, QStringLiteral("Polish"));
    QCOMPARE(list.at(1).tag, QStringLiteral("pl"));
    QCOMPARE(list.at(1).segmentCount, 1);
    QCOMPARE(list.at(1).translatedCount, 1);
    QCOMPARE(list.at(2).target, QStringLiteral("Simplified Chinese"));
    QCOMPARE(list.at(2).tag, QStringLiteral("zh"));
    QCOMPARE(list.at(2).track, QStringLiteral("Microphone"));
    QCOMPARE(list.at(2).segmentCount, 2);
    QCOMPARE(list.at(2).translatedCount, 1);
    QCOMPARE(list.at(2).model, QStringLiteral("mock"));
}

void BilingualSubtitlesTest::unreadableSidecarIsCountedNotListed()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    QVERIFY(touch(recording));
    QVERIFY(touch(dir.filePath(QStringLiteral("talk.zh.transcript.json"))));
    QFile wrongFormat(dir.filePath(QStringLiteral("talk.pl.transcript.json")));
    QVERIFY(wrongFormat.open(QIODevice::WriteOnly));
    QVERIFY(wrongFormat.write("{\"format\":\"unisic.transcript\",\"version\":1}") > 0);
    wrongFormat.close();

    int unreadable = 0;
    const QVector<Bilingual::TranslationInfo> list =
        Bilingual::translationsFor(recording, &unreadable);
    QVERIFY(list.isEmpty());
    QCOMPARE(unreadable, 2);

    // A missing recording path is not a crash and not a broken file.
    unreadable = 0;
    QVERIFY(Bilingual::translationsFor(QString(), &unreadable).isEmpty());
    QCOMPARE(unreadable, 0);
}

void BilingualSubtitlesTest::emptySidecarIsListedButContributesNoTranslation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("talk.mp4"));
    QVERIFY(touch(recording));
    QVERIFY(writeSidecar(dir.filePath(QStringLiteral("talk.ja.transcript.json")),
                         sidecarDocument(QStringLiteral("Japanese"), QStringLiteral("ja"),
                                         QString(), {})));

    int unreadable = 0;
    const QVector<Bilingual::TranslationInfo> list =
        Bilingual::translationsFor(recording, &unreadable);
    QCOMPARE(unreadable, 0);
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.at(0).segmentCount, 0);
    QCOMPARE(list.at(0).translatedCount, 0);

    Bilingual::Document document;
    QString error;
    QFile file(list.at(0).path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(Bilingual::fromJson(file.readAll(), &document, &error));
    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("One"), QString()}}, &document);
    QCOMPARE(rows.size(), 1);
    QVERIFY(!rows.at(0).translated);
    QVERIFY(rows.at(0).translation.isEmpty());
}

void BilingualSubtitlesTest::displayRowsMatchByTrackAndTimestamps()
{
    Bilingual::Document document;
    document.segments = {
        makeSegment(1000, 2000, QStringLiteral("A"), QStringLiteral("甲"), true,
                    QStringLiteral("Microphone")),
        // Wrong track on purpose: the timeline matches row B, the track does
        // not, and a tracked sidecar cue must not fall back to the timeline.
        makeSegment(2000, 3000, QStringLiteral("B"), QStringLiteral("乙"), true,
                    QStringLiteral("Microphone")),
        makeSegment(3000, 4000, QStringLiteral("C"), QString(), false,
                    QStringLiteral("Microphone"))};

    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("A"), QStringLiteral("Microphone")},
         {2000, 3000, QStringLiteral("B"), QStringLiteral("Desktop")},
         {3000, 4000, QStringLiteral("C"), QStringLiteral("Microphone")}},
        &document);
    QCOMPARE(rows.size(), 3);
    QVERIFY(rows.at(0).translated);
    QCOMPARE(rows.at(0).translation, QStringLiteral("甲"));
    QVERIFY(!rows.at(1).translated);
    QVERIFY(rows.at(1).translation.isEmpty());
    QVERIFY(!rows.at(2).translated);
    QVERIFY(rows.at(2).translation.isEmpty());
}

void BilingualSubtitlesTest::displayRowsIgnoreAStaleTranslation()
{
    Bilingual::Document document;
    document.segments = {
        makeSegment(1000, 2000, QStringLiteral("A"), QStringLiteral("旧译文"), false,
                    QStringLiteral("Microphone"))};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("A"), QStringLiteral("Microphone")}}, &document);
    QCOMPARE(rows.size(), 1);
    QVERIFY(!rows.at(0).translated);
    QVERIFY(rows.at(0).translation.isEmpty());
}

void BilingualSubtitlesTest::displayRowsUseTheSourceText()
{
    Bilingual::Document document;
    document.segments = {
        makeSegment(1000, 2000, QStringLiteral("old source"), QStringLiteral("译文"), true,
                    QStringLiteral("Microphone"))};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("new source"), QStringLiteral("Microphone")}}, &document);
    QCOMPARE(rows.size(), 1);
    QVERIFY(rows.at(0).translated);
    QCOMPARE(rows.at(0).source, QStringLiteral("new source"));
    QCOMPARE(rows.at(0).translation, QStringLiteral("译文"));
}

void BilingualSubtitlesTest::displayRowsConsumeEachCueOnce()
{
    Bilingual::Document document;
    document.segments = {
        makeSegment(1000, 2000, QStringLiteral("A"), QStringLiteral("甲"), true,
                    QStringLiteral("Microphone"))};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("A1"), QStringLiteral("Microphone")},
         {1000, 2000, QStringLiteral("A2"), QStringLiteral("Microphone")}},
        &document);
    QCOMPARE(rows.size(), 2);
    QVERIFY(rows.at(0).translated);
    QCOMPARE(rows.at(0).translation, QStringLiteral("甲"));
    QVERIFY(!rows.at(1).translated);
}

void BilingualSubtitlesTest::displayRowsFallBackToTimestampsWithoutATrack()
{
    // A sidecar written before tracks were carried has no track. It may still
    // be shown, but only through the timeline.
    Bilingual::Document document;
    document.segments = {
        makeSegment(1000, 2000, QStringLiteral("A"), QStringLiteral("甲"), true)};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::displayRows(
        {{1000, 2000, QStringLiteral("A"), QStringLiteral("Microphone")}}, &document);
    QCOMPARE(rows.size(), 1);
    QVERIFY(rows.at(0).translated);
    QCOMPARE(rows.at(0).translation, QStringLiteral("甲"));
}

void BilingualSubtitlesTest::displayLinesFollowTheViewModeAndOrder()
{
    Bilingual::DisplayRow row;
    row.startMs = 1000;
    row.endMs = 2000;
    row.track = QStringLiteral("Microphone");
    row.source = QStringLiteral("Source");
    row.translation = QStringLiteral("Translation");
    row.translated = true;

    const QVector<Bilingual::DisplayLine> source =
        Bilingual::displayLines(row, Bilingual::ViewMode::Source, false);
    QCOMPARE(source.size(), 1);
    QCOMPARE(source.at(0).text, QStringLiteral("Source"));
    QVERIFY(!source.at(0).isTranslation);

    const QVector<Bilingual::DisplayLine> translation =
        Bilingual::displayLines(row, Bilingual::ViewMode::Translation, false);
    QCOMPARE(translation.size(), 1);
    QCOMPARE(translation.at(0).text, QStringLiteral("Translation"));
    QVERIFY(translation.at(0).isTranslation);

    const QVector<Bilingual::DisplayLine> sourceFirst =
        Bilingual::displayLines(row, Bilingual::ViewMode::Both, false);
    QCOMPARE(sourceFirst.size(), 2);
    QCOMPARE(sourceFirst.at(0).text, QStringLiteral("Source"));
    QVERIFY(!sourceFirst.at(0).isTranslation);
    QCOMPARE(sourceFirst.at(1).text, QStringLiteral("Translation"));
    QVERIFY(sourceFirst.at(1).isTranslation);

    const QVector<Bilingual::DisplayLine> translationFirst =
        Bilingual::displayLines(row, Bilingual::ViewMode::Both, true);
    QCOMPARE(translationFirst.size(), 2);
    QCOMPARE(translationFirst.at(0).text, QStringLiteral("Translation"));
    QVERIFY(translationFirst.at(0).isTranslation);
    QCOMPARE(translationFirst.at(1).text, QStringLiteral("Source"));
    QVERIFY(!translationFirst.at(1).isTranslation);
}

void BilingualSubtitlesTest::failedCueFallsBackToTheSourceInEveryMode()
{
    Bilingual::DisplayRow row;
    row.source = QStringLiteral("Only the source");
    row.translated = false;

    const QVector<Bilingual::DisplayLine> translation =
        Bilingual::displayLines(row, Bilingual::ViewMode::Translation, false);
    QCOMPARE(translation.size(), 1);
    QCOMPARE(translation.at(0).text, QStringLiteral("Only the source"));
    QVERIFY(!translation.at(0).isTranslation);

    const QVector<Bilingual::DisplayLine> both =
        Bilingual::displayLines(row, Bilingual::ViewMode::Both, true);
    QCOMPARE(both.size(), 1);
    QCOMPARE(both.at(0).text, QStringLiteral("Only the source"));
    QVERIFY(!both.at(0).isTranslation);

    // `translated: true` with a whitespace-only string is the same failure.
    row.translated = true;
    row.translation = QStringLiteral("   ");
    const QVector<Bilingual::DisplayLine> blank =
        Bilingual::displayLines(row, Bilingual::ViewMode::Both, false);
    QCOMPARE(blank.size(), 1);
    QVERIFY(!blank.at(0).isTranslation);
}

void BilingualSubtitlesTest::pairTracksPairsOverlapAndShortGaps()
{
    const QVector<Transcript::Segment> first = {
        {1000, 3000, QStringLiteral("Hello"), QStringLiteral("A")},
        {5000, 7000, QStringLiteral("World"), QStringLiteral("A")},
        {9000, 10000, QStringLiteral("Alone"), QStringLiteral("A")}};
    const QVector<Transcript::Segment> second = {
        {1200, 3100, QStringLiteral("Czesc"), QStringLiteral("B")},
        {7200, 8000, QStringLiteral("Swiecie"), QStringLiteral("B")},
        {9500, 9800, QStringLiteral("Sam"), QStringLiteral("B")}};

    const QVector<Bilingual::DisplayRow> rows = Bilingual::pairTracks(first, second);
    QCOMPARE(rows.size(), 3);
    for (const Bilingual::DisplayRow &row : rows) {
        QVERIFY(row.translated);
        QVERIFY(!row.source.isEmpty());
        QVERIFY(!row.translation.isEmpty());
    }
    QCOMPARE(rows.at(0).startMs, qint64(1000));
    QCOMPARE(rows.at(0).endMs, qint64(3100));
    QCOMPARE(rows.at(0).source, QStringLiteral("Hello"));
    QCOMPARE(rows.at(0).translation, QStringLiteral("Czesc"));
    // A 200 ms hole still pairs: that is the point of the small window.
    QCOMPARE(rows.at(1).startMs, qint64(5000));
    QCOMPARE(rows.at(1).endMs, qint64(8000));

    const QVector<Transcript::Segment> touching = {
        {0, 1000, QStringLiteral("One"), QString()}};
    const QVector<Transcript::Segment> afterGap = {
        {1500, 2500, QStringLiteral("Two"), QString()}};
    const QVector<Bilingual::DisplayRow> atWindow =
        Bilingual::pairTracks(touching, afterGap, 500);
    QCOMPARE(atWindow.size(), 1);
    QCOMPARE(atWindow.at(0).startMs, qint64(0));
    QCOMPARE(atWindow.at(0).endMs, qint64(2500));
}

void BilingualSubtitlesTest::pairTracksKeepMissingSides()
{
    const QVector<Transcript::Segment> first = {
        {1000, 2000, QStringLiteral("Only A"), QStringLiteral("A")}};
    const QVector<Transcript::Segment> second = {
        {5000, 6000, QStringLiteral("Only B"), QStringLiteral("B")}};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::pairTracks(first, second, 500);
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows.at(0).startMs, qint64(1000));
    QCOMPARE(rows.at(0).source, QStringLiteral("Only A"));
    QVERIFY(rows.at(0).translation.isEmpty());
    QVERIFY(!rows.at(0).translated);
    QCOMPARE(rows.at(1).startMs, qint64(5000));
    QVERIFY(rows.at(1).source.isEmpty());
    QCOMPARE(rows.at(1).translation, QStringLiteral("Only B"));
    QVERIFY(rows.at(1).translated);
}

void BilingualSubtitlesTest::pairTracksSortsUnsortedInput()
{
    const QVector<Transcript::Segment> first = {
        {3000, 4000, QStringLiteral("Later"), QString()},
        {1000, 2000, QStringLiteral("Earlier"), QString()}};
    const QVector<Transcript::Segment> second = {
        {1500, 2500, QStringLiteral("Middle"), QString()}};
    const QVector<Bilingual::DisplayRow> rows = Bilingual::pairTracks(first, second);
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows.at(0).startMs, qint64(1000));
    QCOMPARE(rows.at(0).endMs, qint64(2500));
    QCOMPARE(rows.at(0).source, QStringLiteral("Earlier"));
    QCOMPARE(rows.at(0).translation, QStringLiteral("Middle"));
    QCOMPARE(rows.at(1).startMs, qint64(3000));
    QCOMPARE(rows.at(1).source, QStringLiteral("Later"));
}

void BilingualSubtitlesTest::assEventsApplyModeOrderAndTrackLabels()
{
    Bilingual::DisplayRow rows[3];
    rows[0].startMs = 1000;
    rows[0].endMs = 3000;
    rows[0].track = QStringLiteral("Microphone");
    rows[0].source = QStringLiteral("Hello");
    rows[0].translation = QStringLiteral("Czesc");
    rows[0].translated = true;
    rows[1].startMs = 4000;
    rows[1].endMs = 6000;
    rows[1].source = QStringLiteral("Failed");
    rows[2].startMs = 7000;
    rows[2].endMs = 8000;
    rows[2].translation = QStringLiteral("Translation only");
    rows[2].translated = true;

    const QVector<Bilingual::AssEvent> events =
        Bilingual::assEvents({rows[0], rows[1], rows[2]}, Bilingual::ViewMode::Both,
                             false, true);
    QCOMPARE(events.size(), 3);
    QCOMPARE(events.at(0).lines.size(), 2);
    QCOMPARE(events.at(0).lines.at(0).text, QStringLiteral("[Microphone] Hello"));
    QVERIFY(!events.at(0).lines.at(0).isTranslation);
    QCOMPARE(events.at(0).lines.at(1).text, QStringLiteral("Czesc"));
    QVERIFY(events.at(0).lines.at(1).isTranslation);
    QCOMPARE(events.at(1).lines.size(), 1);
    QCOMPARE(events.at(1).lines.at(0).text, QStringLiteral("Failed"));
    QVERIFY(!events.at(1).lines.at(0).isTranslation);
    QCOMPARE(events.at(2).lines.size(), 1);
    QCOMPARE(events.at(2).lines.at(0).text, QStringLiteral("Translation only"));
    QVERIFY(events.at(2).lines.at(0).isTranslation);

    const QVector<Bilingual::AssEvent> reversed =
        Bilingual::assEvents({rows[0]}, Bilingual::ViewMode::Both, true, false);
    QCOMPARE(reversed.size(), 1);
    QCOMPARE(reversed.at(0).lines.at(0).text, QStringLiteral("Czesc"));
    QVERIFY(reversed.at(0).lines.at(0).isTranslation);
    QCOMPARE(reversed.at(0).lines.at(1).text, QStringLiteral("Hello"));

    const QVector<Bilingual::AssEvent> sourceOnly =
        Bilingual::assEvents({rows[2]}, Bilingual::ViewMode::Source, false, false);
    QVERIFY(sourceOnly.isEmpty());
    const QVector<Bilingual::AssEvent> translationMode =
        Bilingual::assEvents({rows[1]}, Bilingual::ViewMode::Translation, false, false);
    QCOMPARE(translationMode.size(), 1);
    QCOMPARE(translationMode.at(0).lines.at(0).text, QStringLiteral("Failed"));
}

void BilingualSubtitlesTest::assEventsDropEmptyLinesAndClampTimes()
{
    Bilingual::DisplayRow multiline;
    multiline.startMs = 5000;
    multiline.endMs = 4000;
    multiline.source = QStringLiteral("Hello\nworld");
    const QVector<Bilingual::AssEvent> events =
        Bilingual::assEvents({multiline}, Bilingual::ViewMode::Both, false);
    QCOMPARE(events.size(), 1);
    QCOMPARE(events.at(0).lines.size(), 1);
    QCOMPARE(events.at(0).lines.at(0).text, QStringLiteral("Hello world"));
    QVERIFY(events.at(0).endMs > events.at(0).startMs);

    Bilingual::DisplayRow blank;
    blank.source = QStringLiteral("   ");
    blank.translation = QStringLiteral("\n");
    blank.translated = true;
    QVERIFY(Bilingual::assEvents({blank}, Bilingual::ViewMode::Both, false).isEmpty());
}

QTEST_APPLESS_MAIN(BilingualSubtitlesTest)
#include "BilingualSubtitlesTest.moc"
