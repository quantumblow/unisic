#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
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
    void shortAnswerIsABatchFailure();
    void echoIsNotATranslation();
    void cancelWritesNothing();
    void missingConfigurationFails();
    void privacyHoldNeedsConsent();
    void trackFilterAndSourceLanguage();
    void missingTranscriptFails();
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

QVector<Transcript::Segment> makeSegments(int count, const QString &track = QString())
{
    QVector<Transcript::Segment> segments;
    segments.reserve(count);
    for (int i = 0; i < count; ++i) {
        Transcript::Segment segment;
        segment.startMs = i * 1000;
        segment.endMs = (i + 1) * 1000;
        segment.text = QStringLiteral("line %1").arg(i + 1);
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
    const QString recording = makeRecording(dir, QStringLiteral("talk.mp4"), makeSegments(85));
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
    QVERIFY(srtText.contains(QStringLiteral("line 1\nTranslated part 1")));
    QVERIFY(srtText.contains(QStringLiteral("line 85\nTranslated part 5")));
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
    const QString recording = makeRecording(dir, QStringLiteral("retry.mp4"), makeSegments(3));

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
    const QString recording = makeRecording(dir, QStringLiteral("partial.mp4"), makeSegments(45));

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

void TranscriptTranslatorTest::shortAnswerIsABatchFailure()
{
    MockTranslationEndpoint server(MockTranslationEndpoint::ShortSecondRequest);
    QVERIFY(server.start());
    Settings settings;
    settings.setTranslationEndpoint(server.base());
    settings.setTranslationModel(QStringLiteral("mock"));
    settings.setTranslationApiKey(QString());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString recording = makeRecording(dir, QStringLiteral("short.mp4"), makeSegments(45));

    TranscriptTranslator translator(&settings);
    QVERIFY(translator.translate(recording, QStringLiteral("French")));
    QVERIFY(waitForTerminal(translator));
    QCOMPARE(translator.state(), QStringLiteral("done"));
    QVERIFY(translator.warning().contains(QStringLiteral("41-45")));
    QCOMPARE(server.bodies.size(), 3);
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
        {0, 1000, QStringLiteral("Microphone line one"), QStringLiteral("Microphone")},
        {1000, 2000, QStringLiteral("Microphone line two"), QStringLiteral("Microphone")},
        {0, 1000, QStringLiteral("Desktop line one"), QStringLiteral("Desktop")},
        {1000, 2000, QStringLiteral("Desktop line two"), QStringLiteral("Desktop")}};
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

QTEST_GUILESS_MAIN(TranscriptTranslatorTest)
#include "TranscriptTranslatorTest.moc"
