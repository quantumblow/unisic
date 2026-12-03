#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "MockTranslationEndpoint.h"
#include "Settings.h"
#include "asr/BilingualSubtitles.h"
#include "asr/TranscriptDocument.h"
#include "asr/TranscriptTranslator.h"

// BL1's job half: numbered batches, one retry per batch, partial failures kept
// and reported, cancel with no files, and the first-send consent gate. Every
// test talks to the local mock endpoint, never a real service.
class TranscriptTranslatorTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void promptNamesTheTargetAndSource();
    void failedRangesCompress();
    void translatesInBatches();
    void retriesOnceThenFinishes();
    void partialFailureKeepsTheFirstChunk();
    void paragraphsUnitIsTheSentence();
    void splitKeepsWordsAndCjk();
    void sentenceGroupsMatchTheModelUnit();
    void shortAnswerSplitsDownToSingleLines();
    void mergingProviderSplitsTheBatch();
    void echoIsNotATranslation();
    void cancelWritesNothing();
    void missingConfigurationFails();
    void privacyHoldNeedsConsent();
    void trackFilterAndSourceLanguage();
    void missingTranscriptFails();
    void builtInEngineKeepsSubtitlesLocal();
    void builtInTranscriptKeepsEveryCue();
};

namespace {

QString makeRecording(const QTemporaryDir &dir, const QString &name,
                      const QVector<Transcript::Segment> &segments,
                      const QVector<Transcript::TrackInfo> &tracks = {},
                      const QString &language = QStringLiteral("en"))
{
    const QString recording = dir.filePath(name);
    QFile recordingFile(recording);
    if (!recordingFile.open(QIODevice::WriteOnly))
        return {};
    recordingFile.close();

    Transcript::Document document;
    document.recordingPath = recording;
    document.engine = QStringLiteral("test");
    document.model = QStringLiteral("small");
    document.language = language;
    document.created = QDateTime::currentDateTimeUtc();
    document.tracks = tracks;
    document.segments = segments;
    QFile json(Transcript::artifactPath(recording, QStringLiteral("transcript.json")));
    if (!json.open(QIODevice::WriteOnly))
        return {};
    json.write(Transcript::toJson(document).toUtf8());
    json.close();
    return recording;
}

QVector<Transcript::Segment> makeSegments(int count, const QString &track = QString(),
                                            bool sentences = false)
{
    QVector<Transcript::Segment> segments;
    segments.reserve(count);
    for (int i = 0; i < count; ++i) {
        Transcript::Segment segment;
        segment.startMs = i * 1000;
        segment.endMs = (i + 1) * 1000;
        segment.text = QStringLiteral("line %1").arg(i + 1);
        if (sentences)
            segment.text += QLatin1Char('.');
        segment.track = track;
        segments.append(segment);
    }
    return segments;
}

// Cues whose text is given verbatim, for the shapes that are not uniform.
QVector<Transcript::Segment> makeTextSegments(const QStringList &texts,
                                              const QString &track = QString())
{
    QVector<Transcript::Segment> segments;
    segments.reserve(texts.size());
    for (int i = 0; i < texts.size(); ++i) {
        Transcript::Segment segment;
        segment.startMs = i * 1000;
        segment.endMs = (i + 1) * 1000;
        segment.text = texts.at(i);
        segment.track = track;
        segments.append(segment);
    }
    return segments;
}

QString promptOf(const QByteArray &request)
{
    const int bodyStart = int(request.indexOf("\r\n\r\n")) + 4;
    const QJsonObject payload = QJsonDocument::fromJson(request.mid(bodyStart)).object();
    const QJsonArray messages = payload.value(QStringLiteral("messages")).toArray();
    // The system message carries the target and source language; the user
    // message carries the numbered lines. Both belong to the request.
    QString out;
    for (const QJsonValue &message : messages)
        out += message.toObject().value(QStringLiteral("content")).toString()
               + QLatin1Char('\n');
    return out;
}

int numberedLines(const QByteArray &request)
{
    return promptOf(request).count(QRegularExpression(QStringLiteral("(?m)^\\d+\\. ")));
}

QStringList translatedFiles(const QString &recording)
{
    return Bilingual::companionPaths(recording);
}

bool waitForTerminal(TranscriptTranslator &translator, int timeoutMs = 8000)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        const QString state = translator.state();
        if (state == QLatin1String("done") || state == QLatin1String("failed")
            || state == QLatin1String("cancelled"))
            return true;
        QTest::qWait(20);
    }
    return false;
}

} // namespace

void TranscriptTranslatorTest::initTestCase()
{
    // Settings writes stay inside the QtTest sandbox.
    QStandardPaths::setTestModeEnabled(true);
    // These tests assert the remote numbered contract against the mock. Keep
    // Auto on the remote lane even on a machine that has the built-in packs
    // installed; the local path has its own test below.
    static QTemporaryDir isolatedModels;
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", isolatedModels.path().toLocal8Bit());
}

void TranscriptTranslatorTest::promptNamesTheTargetAndSource()
{
    const QString prompt =
        TranscriptTranslator::numberedPrompt(QStringLiteral("Polish"), QStringLiteral("English"));
    QVERIFY(prompt.contains(QStringLiteral("Polish")));
    QVERIFY(prompt.contains(QStringLiteral("video transcript")));
    QVERIFY(prompt.contains(QStringLiteral("source language is English")));
    QVERIFY(!TranscriptTranslator::numberedPrompt(QStringLiteral("Polish"), QString())
                 .contains(QStringLiteral("source language is")));
}

void TranscriptTranslatorTest::failedRangesCompress()
{
    QCOMPARE(TranscriptTranslator::failedRanges({}), QString());
    QCOMPARE(TranscriptTranslator::failedRanges({2}), QStringLiteral("3"));
    QCOMPARE(TranscriptTranslator::failedRanges({4, 2, 3, 7}), QStringLiteral("3-5, 8"));
    QCOMPARE(TranscriptTranslator::failedRanges({0, 1, 2}), QStringLiteral("1-3"));
}

void TranscriptTranslatorTest::translatesInBatches()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::NumberedSse);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QStringLiteral("test-key"));
    settings.setTranslationPrivacyHost(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("talk.mp4"), makeSegments(85, QString(), true));
    QVERIFY(!recording.isEmpty());

    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("Polish")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first().at(1).toBool());
    QCOMPARE(translator.progress(), 1.0);
    QCOMPARE(translator.chunkCount(), 3);
    QCOMPARE(translator.chunksDone(), 3);
    QCOMPARE(server.bodies.size(), 3);
    QCOMPARE(numberedLines(server.bodies.at(0)), 40);
    QCOMPARE(numberedLines(server.bodies.at(1)), 40);
    QCOMPARE(numberedLines(server.bodies.at(2)), 5);

    const QString sidecar = Bilingual::sidecarPath(recording, QStringLiteral("Polish"));
    QCOMPARE(translator.sidecarPath(), sidecar);
    QVERIFY(QFileInfo::exists(sidecar));
    QVERIFY(QFileInfo::exists(translator.bilingualSrtPath()));
    QVERIFY(QFileInfo::exists(translator.bilingualVttPath()));

    Bilingual::Document document;
    QString error;
    QFile file(sidecar);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.segments.size(), 85);
    QCOMPARE(document.target, QStringLiteral("Polish"));
    QCOMPARE(document.targetTag, QStringLiteral("pl"));
    QCOMPARE(document.sourceLanguage, QStringLiteral("en"));
    for (const Bilingual::Segment &segment : document.segments)
        QVERIFY(segment.translated);

    QFile srt(translator.bilingualSrtPath());
    QVERIFY(srt.open(QIODevice::ReadOnly));
    const QString srtText = QString::fromUtf8(srt.readAll());
    QVERIFY(srtText.contains(QStringLiteral("line 1.\nTranslated part 1")));
    QVERIFY(srtText.contains(QStringLiteral("line 85.\nTranslated part 5")));
}

void TranscriptTranslatorTest::retriesOnceThenFinishes()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::FailOnceNumberedSse);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("retry.mp4"), makeSegments(3, QString(), true));

    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("German")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QCOMPARE(server.bodies.size(), 2);
    QCOMPARE(translator.warning(), QString());
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first().at(1).toBool());
}

void TranscriptTranslatorTest::partialFailureKeepsTheFirstChunk()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::FailSecondChunkTwice);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("partial.mp4"), makeSegments(45, QString(), true));

    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("Japanese")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QCOMPARE(server.bodies.size(), 3); // first batch, failed batch, one retry
    QVERIFY(translator.warning().contains(QStringLiteral("41-45")));
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first().at(1).toBool());

    Bilingual::Document document;
    QString error;
    QFile file(translator.sidecarPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.segments.size(), 45);
    for (int i = 0; i < 40; ++i)
        QVERIFY(document.segments.at(i).translated);
    for (int i = 40; i < 45; ++i) {
        QVERIFY(!document.segments.at(i).translated);
        QVERIFY(document.segments.at(i).translation.isEmpty());
    }

    // The bilingual file is still usable: the failed cues keep their source.
    QFile srt(translator.bilingualSrtPath());
    QVERIFY(srt.open(QIODevice::ReadOnly));
    const QString srtText = QString::fromUtf8(srt.readAll());
    QVERIFY(srtText.contains(QStringLiteral("line 41")));
    QVERIFY(!srtText.contains(QStringLiteral("line 41\nTranslated part")));
}

void TranscriptTranslatorTest::paragraphsUnitIsTheSentence()
{
    // The measured shape: six mid-sentence cues, three sentences. The request
    // unit must be the sentence, because that is what the model returns.
    const QVector<SubtitleParagraphs::Item> items{
        {0, QStringLiteral("Welcome to the city, the future of"), QString()},
        {1, QStringLiteral("transport. Robotaxis are everywhere."), QString()},
        {2, QStringLiteral("The food is delivered by drone, which is"), QString()},
        {3, QStringLiteral("honestly hard to believe, and the coffee"), QString()},
        {4, QStringLiteral("is equally good."), QString()},
        {5, QStringLiteral("Would you live here?"), QString()},
    };
    const QVector<SubtitleParagraphs::Paragraph> paragraphs =
        SubtitleParagraphs::group(items);
    QCOMPARE(paragraphs.size(), 3);
    QCOMPARE(paragraphs.at(0).items.size(), 2);
    QCOMPARE(paragraphs.at(1).items.size(), 3);
    QCOMPARE(paragraphs.at(2).items.size(), 1);

    // A run-on with no punctuation is capped by the segment count.
    QVector<SubtitleParagraphs::Item> runOn;
    for (int i = 0; i < 10; ++i)
        runOn.append({i, QStringLiteral("line %1").arg(i + 1), QString()});
    const QVector<SubtitleParagraphs::Paragraph> capped = SubtitleParagraphs::group(runOn);
    QCOMPARE(capped.size(), 2);
    QCOMPARE(capped.at(0).items.size(), 6);
    QCOMPARE(capped.at(1).items.size(), 4);

    // Two audio tracks never share a paragraph: they are different speakers.
    const QVector<SubtitleParagraphs::Item> mixed{
        {0, QStringLiteral("and the crowd"), QStringLiteral("System")},
        {1, QStringLiteral("keeps going."), QStringLiteral("System")},
        {2, QStringLiteral("the interpreter says"), QStringLiteral("Microphone")},
    };
    const QVector<SubtitleParagraphs::Paragraph> split = SubtitleParagraphs::group(mixed);
    QCOMPARE(split.size(), 2);
    QCOMPARE(split.at(0).items.size(), 2);
    QCOMPARE(split.at(1).items.size(), 1);

    QVERIFY(SubtitleParagraphs::endsSentence(QStringLiteral("Thanks!\"")));
    QVERIFY(SubtitleParagraphs::endsSentence(QStringLiteral("好的。」")));
    QVERIFY(!SubtitleParagraphs::endsSentence(QStringLiteral("and then")));
}

void TranscriptTranslatorTest::splitKeepsWordsAndCjk()
{
    QCOMPARE(SubtitleParagraphs::split(QStringLiteral("Mock translation 1"), {1, 1}),
             (QStringList{QStringLiteral("Mock"), QStringLiteral("translation 1")}));
    // Fewer words than cues: the rest stay empty instead of a half word.
    const QStringList three =
        SubtitleParagraphs::split(QStringLiteral("Mock translation"), {1, 1, 1});
    QCOMPARE(three.size(), 3);
    QCOMPARE(three.at(0), QStringLiteral("Mock"));
    QCOMPARE(three.at(1), QStringLiteral("translation"));
    QVERIFY(three.at(2).isEmpty());
    // CJK has no words to protect, so it cuts at the nearest punctuation.
    const QStringList cjk = SubtitleParagraphs::split(
        QStringLiteral("模型会学习一种表示。我们把这叫做训练。"), {1, 1});
    QCOMPARE(cjk.size(), 2);
    QVERIFY(cjk.at(0).endsWith(QStringLiteral("。")));
    QVERIFY(cjk.at(1).startsWith(QStringLiteral("我们")));
    QCOMPARE(SubtitleParagraphs::split(QStringLiteral("only one"), {7}),
             (QStringList{QStringLiteral("only one")}));
}

void TranscriptTranslatorTest::sentenceGroupsMatchTheModelUnit()
{
    // End to end on the measured failure shape: six mid-sentence cues become
    // THREE numbered sentences in ONE request, then split back over the cues.
    MockTranslationEndpoint server(MockTranslationEndpoint::LongNumberedSse);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(
        dir, QStringLiteral("groups.mp4"),
        makeTextSegments({QStringLiteral("Welcome to the city, the future of"),
                          QStringLiteral("transport. Robotaxis are everywhere."),
                          QStringLiteral("The food is delivered by drone, which is"),
                          QStringLiteral("honestly hard to believe, and the coffee"),
                          QStringLiteral("is equally good."),
                          QStringLiteral("Would you live here?")}));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("Simplified Chinese")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QVERIFY(translator.warning().isEmpty());
    QCOMPARE(translator.progress(), 1.0);
    QCOMPARE(server.bodies.size(), 1);
    QCOMPARE(numberedLines(server.bodies.first()), 3);

    Bilingual::Document document;
    QString error;
    QFile file(translator.sidecarPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.segments.size(), 6);
    for (const Bilingual::Segment &segment : document.segments) {
        QVERIFY(segment.translated);
        QVERIFY(!segment.translation.trimmed().isEmpty());
    }
}

void TranscriptTranslatorTest::shortAnswerSplitsDownToSingleLines()
{
    // The service drops one line from every request after the first. The job
    // cannot map that answer back, so it re-asks with smaller batches instead
    // of discarding the whole batch; each single line is still dropped, which is
    // the one case that has to be reported.
    MockTranslationEndpoint server(MockTranslationEndpoint::ShortSecondRequest);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("short.mp4"), makeSegments(45, QString(), true));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("French")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QVERIFY(translator.warning().contains(QStringLiteral("41-45")));
    // Splitting is bounded: a handful of re-asks, never one per line forever.
    QVERIFY(server.bodies.size() > 3);
    QVERIFY(server.bodies.size() < 20);

    Bilingual::Document document;
    QString error;
    QFile file(translator.sidecarPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.segments.size(), 45);
    for (int i = 0; i < 40; ++i)
        QVERIFY(document.segments.at(i).translated);
    for (int i = 40; i < 45; ++i)
        QVERIFY(!document.segments.at(i).translated);
}

void TranscriptTranslatorTest::mergingProviderSplitsTheBatch()
{
    // The fallback, for a provider that merges even SENTENCES: it answers half
    // as many lines above three. The sentence list is re-asked in smaller
    // pieces until the answer fits; every line still lands on its own cue.
    MockTranslationEndpoint server(MockTranslationEndpoint::MergeAboveThree);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("merge.mp4"), makeSegments(20, QString(), true));

    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("Simplified Chinese")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first().at(1).toBool());
    QCOMPARE(translator.progress(), 1.0);
    QVERIFY(translator.warning().isEmpty());
    // First request (20), the two 10s and the 5s fail; the rest fits.
    QVERIFY(server.bodies.size() > 1);
    QVERIFY(server.bodies.size() <= 20);

    Bilingual::Document document;
    QString error;
    QFile file(translator.sidecarPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.segments.size(), 20);
    for (const Bilingual::Segment &segment : document.segments)
        QVERIFY(segment.translated);
}

void TranscriptTranslatorTest::echoIsNotATranslation()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::EchoNumbered);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("echo.mp4"), makeSegments(3));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("Spanish")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("failed"));
    QVERIFY(translator.error().contains(QStringLiteral("No line was translated")));
    QVERIFY(translatedFiles(recording).isEmpty());
}

void TranscriptTranslatorTest::cancelWritesNothing()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::Silent);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("cancel.mp4"), makeSegments(3));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("Italian")));
    QTest::qWait(200); // let the request reach the silent server
    translator.cancel();
    QCOMPARE(translator.state(), QStringLiteral("cancelled"));
    QVERIFY(translator.error().isEmpty());
    QVERIFY(translatedFiles(recording).isEmpty());
    QCOMPARE(translator.progress(), 0.0);
}

void TranscriptTranslatorTest::missingConfigurationFails()
{
    Settings settings;
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("unconfigured.mp4"),
                                            makeSegments(2));

    TranscriptTranslator translator(&settings);
    QVERIFY(!translator.translate(recording, QStringLiteral("Polish")));
    QCOMPARE(translator.state(), QStringLiteral("failed"));
    QVERIFY(translator.error().contains(QStringLiteral("Settings > General")));
    QVERIFY(translatedFiles(recording).isEmpty());
}

void TranscriptTranslatorTest::privacyHoldNeedsConsent()
{
    Settings settings;
    settings.setTranslationEndpoint(QStringLiteral("http://192.0.2.1:9/v1"));
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QStringLiteral("key"));
    settings.setTranslationPrivacyHost(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("privacy.mp4"), makeSegments(2));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("Polish")));
    QCOMPARE(translator.state(), QStringLiteral("idle"));
    QCOMPARE(translator.privacyHost(), QStringLiteral("192.0.2.1"));
    QTest::qWait(150);
    QCOMPARE(translator.state(), QStringLiteral("idle"));
    QVERIFY(translatedFiles(recording).isEmpty());

    translator.cancelPrivacy();
    QCOMPARE(translator.state(), QStringLiteral("idle"));
    QVERIFY(translator.privacyHost().isEmpty());
}

void TranscriptTranslatorTest::trackFilterAndSourceLanguage()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::NumberedSse);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVector<Transcript::Segment> segments{
        {0, 1000, QStringLiteral("Microphone line one."), QStringLiteral("Microphone")},
        {1000, 2000, QStringLiteral("Microphone line two."), QStringLiteral("Microphone")},
        {0, 1000, QStringLiteral("Desktop line one."), QStringLiteral("Desktop")},
        {1000, 2000, QStringLiteral("Desktop line two."), QStringLiteral("Desktop")}};
    const QVector<Transcript::TrackInfo> tracks{
        {0, QStringLiteral("Microphone"), QStringLiteral("en")},
        {1, QStringLiteral("Desktop"), QStringLiteral("de")}};
    const QString recording = makeRecording(dir, QStringLiteral("tracks.mp4"), segments, tracks,
                                            QStringLiteral("en"));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("Polish"), QStringLiteral("Desktop")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QCOMPARE(server.bodies.size(), 1);
    QCOMPARE(numberedLines(server.bodies.first()), 2);
    const QString prompt = promptOf(server.bodies.first());
    QVERIFY(prompt.contains(QStringLiteral("German")));
    QVERIFY(prompt.contains(QStringLiteral("Desktop line one")));
    QVERIFY(!prompt.contains(QStringLiteral("Microphone line")));

    Bilingual::Document document;
    QString error;
    QFile file(translator.sidecarPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &error), qPrintable(error));
    file.close();
    QCOMPARE(document.track, QStringLiteral("Desktop"));
    QCOMPARE(document.sourceLanguage, QStringLiteral("de"));
    QCOMPARE(document.segments.size(), 2);
    QVERIFY(document.segments.at(0).translated);
    QVERIFY(document.segments.at(0).source.contains(QStringLiteral("Desktop")));
}

void TranscriptTranslatorTest::missingTranscriptFails()
{
    Settings settings;
    settings.setTranslationEndpoint(QStringLiteral("http://127.0.0.1:9/v1"));
    settings.setTranslationModel(QStringLiteral("mock"));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = dir.filePath(QStringLiteral("nothing.mp4"));
    QFile file(recording);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    TranscriptTranslator translator(&settings);
    QVERIFY(!translator.translate(recording, QStringLiteral("Polish")));
    QCOMPARE(translator.state(), QStringLiteral("failed"));
    QVERIFY(translator.error().contains(QStringLiteral("no transcript")));
}

void TranscriptTranslatorTest::builtInEngineKeepsSubtitlesLocal()
{
    const QString packs = qEnvironmentVariable("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR");
    if (packs.isEmpty() || !QFileInfo::exists(packs + QStringLiteral("/en-zh/model.bin")))
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR does not name the packs");
    const QByteArray previous = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", packs.toLocal8Bit());
    const auto restore = qScopeGuard([previous] {
        if (previous.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previous);
    });
    Q_UNUSED(restore);

    Settings settings;
    settings.setTranslationEngine(QStringLiteral("local"));
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("local.mp4"), makeSegments(3));
    QVERIFY(!recording.isEmpty());

    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("Simplified Chinese")));
    QVERIFY2(finished.wait(60000), qPrintable(translator.error()));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QVERIFY2(translator.error().isEmpty(), qPrintable(translator.error()));

    const QString sidecar = Bilingual::sidecarPath(recording, QStringLiteral("Simplified Chinese"));
    QFile file(sidecar);
    QVERIFY(file.open(QIODevice::ReadOnly));
    Bilingual::Document document;
    QString parseError;
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &parseError), qPrintable(parseError));
    QCOMPARE(document.model, QStringLiteral("built-in"));
    QVERIFY(document.endpointHost.isEmpty());
    QCOMPARE(document.segments.size(), 3);
    for (const Bilingual::Segment &segment : document.segments) {
        QVERIFY(segment.translated);
        QVERIFY(!segment.translation.isEmpty());
        const bool hasHan = std::any_of(segment.translation.begin(), segment.translation.end(),
                                        [](QChar c) { return c.script() == QChar::Script_Han; });
        QVERIFY2(hasHan, qPrintable(segment.translation));
    }
}

void TranscriptTranslatorTest::builtInTranscriptKeepsEveryCue()
{
    const QString packs = qEnvironmentVariable("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR");
    if (packs.isEmpty() || !QFileInfo::exists(packs + QStringLiteral("/en-zh/model.bin")))
        QSKIP("UNISIC_TRANSLATION_DOWNLOAD_TEST_DIR does not name the packs");
    const QByteArray previous = qgetenv("UNISIC_TRANSLATION_MODEL_DIR");
    qputenv("UNISIC_TRANSLATION_MODEL_DIR", packs.toLocal8Bit());
    const auto restore = qScopeGuard([previous] {
        if (previous.isEmpty())
            qunsetenv("UNISIC_TRANSLATION_MODEL_DIR");
        else
            qputenv("UNISIC_TRANSLATION_MODEL_DIR", previous);
    });
    Q_UNUSED(restore);

    Settings settings;
    settings.setTranslationEngine(QStringLiteral("local"));
    settings.setTranslationEndpoint(QString());
    settings.setTranslationModel(QString());
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording =
        makeRecording(dir, QStringLiteral("fragments.mp4"),
                      makeTextSegments({QStringLiteral("I'm supposed to do next so your task is"),
                                        QStringLiteral("Okay"),
                                        QStringLiteral("Hey, um, hey, I got your package and I'm not sure what I'm doing here or looking at what I'm supposed to do next"),
                                        QStringLiteral("So your task is to use"),
                                        QStringLiteral("Some of these shapes not all of them to from memory assemble the Chinese flag"),
                                        QStringLiteral("Okay"),
                                        QStringLiteral("Okay, wait, why am I doing this this all began with some videos China is next level"),
                                        QStringLiteral("This might be the biggest building I've ever seen they tried to build something like this in America"),
                                        QStringLiteral("It would take at least two decades")}));
    TranscriptTranslator translator(&settings);
    QSignalSpy finished(&translator, &TranscriptTranslator::finished);
    QVERIFY(translator.translate(recording, QStringLiteral("Simplified Chinese")));
    QVERIFY2(finished.wait(60000), qPrintable(translator.error()));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QVERIFY2(translator.error().isEmpty(), qPrintable(translator.error()));

    const QString sidecar = Bilingual::sidecarPath(recording, QStringLiteral("Simplified Chinese"));
    QFile file(sidecar);
    QVERIFY(file.open(QIODevice::ReadOnly));
    Bilingual::Document document;
    QString parseError;
    QVERIFY2(Bilingual::fromJson(file.readAll(), &document, &parseError), qPrintable(parseError));
    QCOMPARE(document.segments.size(), 9);
    for (int i = 0; i < document.segments.size(); ++i) {
        const Bilingual::Segment &segment = document.segments.at(i);
        // The cue keeps its own time and gets its own translation: the local
        // engine returns one line per input line, so nothing is redistributed
        // at character ratios.
        QCOMPARE(segment.startMs, i * 1000);
        QCOMPARE(segment.endMs, (i + 1) * 1000);
        qInfo() << i << segment.source << "->" << segment.translation << segment.translated;
        QVERIFY(segment.translated);
        QVERIFY(!segment.translation.isEmpty());
    }

    QFile srt(translator.bilingualSrtPath());
    QVERIFY(srt.open(QIODevice::ReadOnly));
    const QString srtText = QString::fromUtf8(srt.readAll());
    QCOMPARE(srtText.count(QStringLiteral(" --> ")), 9);
    for (const Bilingual::Segment &segment : document.segments) {
        QVERIFY(srtText.contains(segment.source));
        QVERIFY(srtText.contains(segment.translation));
    }
    QFile translated(translator.translatedSrtPath());
    QVERIFY(translated.open(QIODevice::ReadOnly));
    const QString translatedText = QString::fromUtf8(translated.readAll());
    QCOMPARE(translatedText.count(QStringLiteral(" --> ")), 9);
    for (const Bilingual::Segment &segment : document.segments)
        QVERIFY(translatedText.contains(segment.translation));
}

QTEST_GUILESS_MAIN(TranscriptTranslatorTest)
#include "TranscriptTranslatorTest.moc"
