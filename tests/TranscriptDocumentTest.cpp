#include <QDir>
#include <QtTest>

#include "asr/AudioLevel.h"
#include "asr/TranscriptDocument.h"

#include <cmath>
#include <vector>

// The internal transcript JSON and the artifact names beside a recording. The
// viewer reopens the JSON without re-running whisper, so a format the writer
// and reader disagree on is a transcript the user can never see again.
class TranscriptDocumentTest : public QObject
{
    Q_OBJECT

private slots:
    void artifactPathsUseTheRecordingStem();
    void roundTripsEverythingTheViewerNeeds();
    void roundTripsAnEmptyTranscript();
    void rejectsAnotherFormat();
    void rejectsAnUnsupportedVersion();
    void rejectsMalformedSegments();
    void silentTrackRule();
};

void TranscriptDocumentTest::artifactPathsUseTheRecordingStem()
{
    // Absolute paths from the platform's temp dir, not a literal "/tmp": on
    // Windows a rooted "/tmp/x" resolves onto the current drive, so the
    // expected string would never match what QFileInfo reports.
    const QString dir = QDir::tempPath();
    QCOMPARE(Transcript::artifactPath(dir + QStringLiteral("/talk.mp4"), QStringLiteral("srt")),
             dir + QStringLiteral("/talk.srt"));
    QCOMPARE(Transcript::artifactPath(dir + QStringLiteral("/talk.mp4"),
                                      QStringLiteral("transcript.json")),
             dir + QStringLiteral("/talk.transcript.json"));
    // A dot in the stem is still part of the stem.
    QCOMPARE(Transcript::artifactPath(dir + QStringLiteral("/2026.12.review.webm"),
                                      QStringLiteral("vtt")),
             dir + QStringLiteral("/2026.12.review.vtt"));
    QVERIFY(Transcript::artifactPath(QString(), QStringLiteral("srt")).isEmpty());
}

void TranscriptDocumentTest::roundTripsEverythingTheViewerNeeds()
{
    Transcript::Document document;
    document.recordingPath = QStringLiteral("/tmp/talk.mp4");
    document.engine = QStringLiteral("whisper.cpp");
    document.model = QStringLiteral("base");
    document.language = QStringLiteral("zh");
    document.created = QDateTime::fromString(QStringLiteral("2026-12-02T01:02:03.456"),
                                             Qt::ISODateWithMs);
    document.tracks = {{1, QStringLiteral("Microphone"), QStringLiteral("zh")},
                       {2, QStringLiteral("System audio"), QStringLiteral("en")}};
    document.segments = {{0, 1500, QStringLiteral("欢迎"), QStringLiteral("Microphone")},
                         {1500, 3000, QStringLiteral("Hello"), QStringLiteral("System audio")}};

    Transcript::Document parsed;
    QString error;
    QVERIFY2(Transcript::fromJson(Transcript::toJson(document).toUtf8(), &parsed, &error),
             qPrintable(error));
    QCOMPARE(parsed.recordingPath, document.recordingPath);
    QCOMPARE(parsed.engine, document.engine);
    QCOMPARE(parsed.model, document.model);
    QCOMPARE(parsed.language, document.language);
    QCOMPARE(parsed.created, document.created);
    QCOMPARE(parsed.tracks.size(), 2);
    QCOMPARE(parsed.tracks[0].title, QStringLiteral("Microphone"));
    QCOMPARE(parsed.tracks[1].language, QStringLiteral("en"));
    QCOMPARE(parsed.segments.size(), 2);
    QCOMPARE(parsed.segments[0].startMs, 0);
    QCOMPARE(parsed.segments[0].endMs, 1500);
    QCOMPARE(parsed.segments[0].text, QStringLiteral("欢迎"));
    QCOMPARE(parsed.segments[1].track, QStringLiteral("System audio"));
}

void TranscriptDocumentTest::roundTripsAnEmptyTranscript()
{
    Transcript::Document document;
    document.recordingPath = QStringLiteral("/tmp/silence.mp4");
    document.engine = QStringLiteral("whisper.cpp");
    document.model = QStringLiteral("small");
    Transcript::Document parsed;
    QString error;
    QVERIFY2(Transcript::fromJson(Transcript::toJson(document).toUtf8(), &parsed, &error),
             qPrintable(error));
    QVERIFY(parsed.segments.isEmpty());
}

void TranscriptDocumentTest::rejectsAnotherFormat()
{
    Transcript::Document parsed;
    QString error;
    QVERIFY(!Transcript::fromJson(QByteArrayLiteral("{\"format\":\"something.else\"}"), &parsed,
                                  &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!Transcript::fromJson(QByteArrayLiteral("not json"), &parsed, &error));
}

void TranscriptDocumentTest::rejectsAnUnsupportedVersion()
{
    Transcript::Document parsed;
    QString error;
    QVERIFY(!Transcript::fromJson(
        QByteArrayLiteral("{\"format\":\"unisic.transcript\",\"version\":99}"), &parsed, &error));
    QVERIFY(!error.isEmpty());
}

void TranscriptDocumentTest::rejectsMalformedSegments()
{
    Transcript::Document parsed;
    QString error;
    QVERIFY(!Transcript::fromJson(
        QByteArrayLiteral("{\"format\":\"unisic.transcript\",\"version\":1,"
                          "\"segments\":[42]}"),
        &parsed, &error));
    QVERIFY(!error.isEmpty());
}

void TranscriptDocumentTest::silentTrackRule()
{
    std::vector<float> silence(16000, 0.0f);
    QVERIFY(AudioLevel::isSilent(silence.data(), silence.size()));
    QCOMPARE(AudioLevel::dbfs(silence.data(), silence.size()), -1000.0);

    // A quiet but real signal (about -40 dBFS) must not be dropped.
    std::vector<float> speech(16000);
    for (size_t i = 0; i < speech.size(); ++i)
        speech[i] = float(0.01 * std::sin(double(i) * 0.05));
    QVERIFY(!AudioLevel::isSilent(speech.data(), speech.size()));
    QVERIFY(AudioLevel::dbfs(speech.data(), speech.size()) > -50.0);

    QVERIFY(AudioLevel::isSilent(nullptr, 0));
}

QTEST_APPLESS_MAIN(TranscriptDocumentTest)
#include "TranscriptDocumentTest.moc"
