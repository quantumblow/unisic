#include <QtTest>
#include <QUrl>

#include "asr/TranscriptionRemote.h"

// The provider table, URL/consent rules, the silence-aware chunk plan and both
// response shapes. Pure: no network, no ffmpeg and no model.
class TranscriptionRemoteTest : public QObject
{
    Q_OBJECT

private slots:
    void providerTable();
    void normalizesBaseUrls();
    void buildsTheTranscriptionUrl();
    void localHostsNeverAskForConsent();
    void parsesSilenceDetect();
    void plansFixedChunksWithoutSilence();
    void snapsCutsToSilence();
    void keepsChunksWithinTheLimit();
    void placesPlainTextAtTheChunk();
    void shiftsVerboseSegments();
    void fallsBackWhenTimingsAreZero();
    void surfacesServiceErrors();
};

void TranscriptionRemoteTest::providerTable()
{
    const QVector<TranscriptionRemote::Provider> all = TranscriptionRemote::providers();
    QVERIFY(all.size() >= 4);
    const TranscriptionRemote::Provider silicon =
        TranscriptionRemote::provider(QStringLiteral("siliconflow"));
    QCOMPARE(silicon.baseUrl, QStringLiteral("https://api.siliconflow.cn/v1"));
    QCOMPARE(silicon.defaultModel, QStringLiteral("FunAudioLLM/SenseVoiceSmall"));
    QVERIFY(silicon.needsKey);
    QVERIFY(!silicon.verboseJson); // documented answer is {text} only

    const TranscriptionRemote::Provider local =
        TranscriptionRemote::provider(QStringLiteral("funasr"));
    QVERIFY(!local.needsKey);
    QVERIFY(local.verboseJson);
    QVERIFY(TranscriptionRemote::isLocalHost(QUrl(local.baseUrl).host()));

    // An unknown id must resolve to a usable preset, never an empty one.
    const TranscriptionRemote::Provider fallback =
        TranscriptionRemote::provider(QStringLiteral("no-such-provider"));
    QCOMPARE(fallback.id, all.first().id);
}

void TranscriptionRemoteTest::normalizesBaseUrls()
{
    QCOMPARE(TranscriptionRemote::normalizedBaseUrl(QStringLiteral("https://api.example.com/v1/")),
             QStringLiteral("https://api.example.com/v1"));
    QCOMPARE(TranscriptionRemote::normalizedBaseUrl(QStringLiteral("127.0.0.1:8000/v1")),
             QStringLiteral("http://127.0.0.1:8000/v1"));
    QCOMPARE(TranscriptionRemote::normalizedBaseUrl(QStringLiteral("api.example.com/v1")),
             QStringLiteral("https://api.example.com/v1"));
    QVERIFY(TranscriptionRemote::normalizedBaseUrl(QString()).isEmpty());
}

void TranscriptionRemoteTest::buildsTheTranscriptionUrl()
{
    QCOMPARE(TranscriptionRemote::transcriptionUrl(
                 QStringLiteral("https://api.siliconflow.cn/v1/")),
             QStringLiteral("https://api.siliconflow.cn/v1/audio/transcriptions"));
    // A full endpoint is not doubled.
    QCOMPARE(TranscriptionRemote::transcriptionUrl(
                 QStringLiteral("http://127.0.0.1:8000/v1/audio/transcriptions")),
             QStringLiteral("http://127.0.0.1:8000/v1/audio/transcriptions"));
}

void TranscriptionRemoteTest::localHostsNeverAskForConsent()
{
    QVERIFY(TranscriptionRemote::isLocalHost(QStringLiteral("localhost")));
    QVERIFY(TranscriptionRemote::isLocalHost(QStringLiteral("127.0.0.1")));
    QVERIFY(TranscriptionRemote::isLocalHost(QStringLiteral("::1")));
    QVERIFY(!TranscriptionRemote::isLocalHost(QStringLiteral("api.siliconflow.cn")));
    QVERIFY(!TranscriptionRemote::needsConsent(QStringLiteral("127.0.0.1"),
                                               QStringLiteral("")));
    QVERIFY(TranscriptionRemote::needsConsent(QStringLiteral("api.siliconflow.cn"),
                                              QStringLiteral("")));
    QVERIFY(!TranscriptionRemote::needsConsent(QStringLiteral("api.siliconflow.cn"),
                                               QStringLiteral("api.siliconflow.cn")));
    QVERIFY(TranscriptionRemote::needsConsent(QStringLiteral("api.other.example"),
                                              QStringLiteral("api.siliconflow.cn")));
}

void TranscriptionRemoteTest::parsesSilenceDetect()
{
    const QString log = QStringLiteral(
        "[silencedetect @ 0x1] silence_start: 1.25\n"
        "[silencedetect @ 0x1] silence_end: 2.5 | silence_duration: 1.25\n"
        "[silencedetect @ 0x1] silence_start: 7.0\n"
        "[silencedetect @ 0x1] silence_end: 7.4 | silence_duration: 0.4\n"
        "[silencedetect @ 0x1] silence_start: 9.0\n");
    const auto silences = TranscriptionRemote::parseSilenceDetect(log);
    QCOMPARE(silences.size(), 3);
    QCOMPARE(silences[0].first, 1250LL);
    QCOMPARE(silences[0].second, 2500LL);
    QCOMPARE(silences[1].first, 7000LL);
    QCOMPARE(silences[1].second, 7400LL);
    QCOMPARE(silences[2].first, 9000LL);
    QCOMPARE(silences[2].second, 9500LL);
}

void TranscriptionRemoteTest::plansFixedChunksWithoutSilence()
{
    const auto chunks = TranscriptionRemote::planChunks(1500 * 1000, {}, 600 * 1000);
    QCOMPARE(chunks.size(), 3);
    QCOMPARE(chunks[0].startMs, 0);
    QCOMPARE(chunks[0].endMs, 600 * 1000);
    QCOMPARE(chunks[1].startMs, 600 * 1000);
    QCOMPARE(chunks[2].endMs, 1500 * 1000);
}

void TranscriptionRemoteTest::snapsCutsToSilence()
{
    const QVector<QPair<qint64, qint64>> silences{{570000, 580000}};
    const auto chunks = TranscriptionRemote::planChunks(1500 * 1000, silences, 600 * 1000);
    QVERIFY(chunks.size() >= 2);
    QCOMPARE(chunks[0].endMs, 575000);
    QCOMPARE(chunks[1].startMs, 575000);
}

void TranscriptionRemoteTest::keepsChunksWithinTheLimit()
{
    const QVector<QPair<qint64, qint64>> silences{{590000, 610000}, {1190000, 1210000}};
    const auto chunks = TranscriptionRemote::planChunks(2000 * 1000, silences, 600 * 1000);
    QVERIFY(!chunks.isEmpty());
    QCOMPARE(chunks.first().startMs, 0);
    QCOMPARE(chunks.last().endMs, 2000 * 1000);
    for (int i = 1; i < chunks.size(); ++i)
        QCOMPARE(chunks[i].startMs, chunks[i - 1].endMs);
    for (const auto &chunk : chunks)
        QVERIFY(chunk.endMs > chunk.startMs);
}

void TranscriptionRemoteTest::placesPlainTextAtTheChunk()
{
    const auto parsed = TranscriptionRemote::parseResponse(
        QByteArrayLiteral("{\"text\":\" hello \"}"), 200, 120000, 30000,
        QStringLiteral("Microphone"));
    QCOMPARE(parsed.error, QString());
    QCOMPARE(parsed.segments.size(), 1);
    QCOMPARE(parsed.segments[0].startMs, 120000);
    QCOMPARE(parsed.segments[0].endMs, 150000);
    QCOMPARE(parsed.segments[0].text, QStringLiteral("hello"));
    QCOMPARE(parsed.segments[0].track, QStringLiteral("Microphone"));
}

void TranscriptionRemoteTest::shiftsVerboseSegments()
{
    const QByteArray body = QByteArrayLiteral(
        "{\"language\":\"zh\",\"segments\":["
        "{\"start\":0.5,\"end\":2.0,\"text\":\"你好\"},"
        "{\"start\":2.0,\"end\":9.0,\"text\":\"世界\"}]}");
    const auto parsed =
        TranscriptionRemote::parseResponse(body, 200, 60000, 5000, QString());
    QCOMPARE(parsed.error, QString());
    QCOMPARE(parsed.language, QStringLiteral("zh"));
    QCOMPARE(parsed.segments.size(), 2);
    QCOMPARE(parsed.segments[0].startMs, 60500);
    QCOMPARE(parsed.segments[0].endMs, 62000);
    // The answer is clamped to the chunk, so a provider cannot report a time
    // before the audio that was actually uploaded.
    QCOMPARE(parsed.segments[1].endMs, 65000);
}

void TranscriptionRemoteTest::fallsBackWhenTimingsAreZero()
{
    // The packaged FunASR server reports end == start == 0 for an M4A chunk
    // whose duration it could not read. The words are usable; the timeline is
    // the chunk's, not a 1 ms blip.
    const QByteArray body = QByteArrayLiteral(
        "{\"text\":\"the whole answer\",\"segments\":["
        "{\"start\":0.0,\"end\":0.0,\"text\":\"the whole answer\"}]}");
    const auto parsed =
        TranscriptionRemote::parseResponse(body, 200, 5000, 4000, QString());
    QCOMPARE(parsed.error, QString());
    QCOMPARE(parsed.segments.size(), 1);
    QCOMPARE(parsed.segments[0].startMs, 5000);
    QCOMPARE(parsed.segments[0].endMs, 9000);
    QCOMPARE(parsed.segments[0].text, QStringLiteral("the whole answer"));
}

void TranscriptionRemoteTest::surfacesServiceErrors()
{
    const auto parsed = TranscriptionRemote::parseResponse(
        QByteArrayLiteral("{\"error\":{\"message\":\"invalid api key\"}}"), 401, 0, 1000,
        QString());
    QCOMPARE(parsed.error, QStringLiteral("invalid api key"));
    QCOMPARE(TranscriptionRemote::errorFromBody(
                 QByteArrayLiteral("{\"message\":\"bad model\"}"), 400),
             QStringLiteral("bad model"));
    QCOMPARE(TranscriptionRemote::errorFromBody(QByteArray(), 429),
             QStringLiteral("HTTP 429"));
}

QTEST_APPLESS_MAIN(TranscriptionRemoteTest)
#include "TranscriptionRemoteTest.moc"
