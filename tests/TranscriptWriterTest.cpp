#include <QtTest>

#include "asr/TranscriptWriter.h"

// Exact SRT/WebVTT/plain shapes: these files land next to the recording and are
// read by players, so the timestamps and the blank lines are the contract.
class TranscriptWriterTest : public QObject
{
    Q_OBJECT

private slots:
    void formatsTimestamps();
    void writesSrt();
    void writesVtt();
    void writesPlainText();
    void prefixesTheTrack();
    void skipsEmptyText();
    void splitsSentencesIntoCues();
    void splitsChineseAtFullWidthPunctuation();
    void hardSplitsALongSentence();
    void keepsAShortTextInOneCue();
    void namesTheLanguage();
};

void TranscriptWriterTest::formatsTimestamps()
{
    QCOMPARE(Transcript::timestamp(0, QLatin1Char(',')), QStringLiteral("00:00:00,000"));
    QCOMPARE(Transcript::timestamp(3723456, QLatin1Char(',')), QStringLiteral("01:02:03,456"));
    QCOMPARE(Transcript::timestamp(1500, QLatin1Char('.')), QStringLiteral("00:00:01.500"));
}

void TranscriptWriterTest::writesSrt()
{
    const QVector<Transcript::Segment> segments{
        {0, 1500, QStringLiteral("Hello"), QString()},
        {1500, 3000, QStringLiteral("World"), QString()}};
    QCOMPARE(Transcript::toSrt(segments),
             QStringLiteral("1\n00:00:00,000 --> 00:00:01,500\nHello\n\n"
                            "2\n00:00:01,500 --> 00:00:03,000\nWorld\n\n"));
}

void TranscriptWriterTest::writesVtt()
{
    const QVector<Transcript::Segment> segments{
        {500, 2000, QStringLiteral("Hallo"), QString()}};
    QCOMPARE(Transcript::toVtt(segments),
             QStringLiteral("WEBVTT\n\n00:00:00.500 --> 00:00:02.000\nHallo\n\n"));
}

void TranscriptWriterTest::writesPlainText()
{
    const QVector<Transcript::Segment> segments{
        {1000, 2500, QStringLiteral("Hello"), QString()}};
    QCOMPARE(Transcript::toPlainText(segments), QStringLiteral("[00:00:01] Hello\n"));
}

void TranscriptWriterTest::prefixesTheTrack()
{
    const QVector<Transcript::Segment> segments{
        {0, 1000, QStringLiteral("Hello"), QStringLiteral("Microphone")}};
    QVERIFY(Transcript::toSrt(segments).contains(QStringLiteral("[Microphone] Hello")));
    QVERIFY(Transcript::toPlainText(segments).contains(
        QStringLiteral("[00:00:00] [Microphone] Hello")));
}

void TranscriptWriterTest::skipsEmptyText()
{
    const QVector<Transcript::Segment> segments{
        {0, 1000, QStringLiteral("   "), QString()},
        {1000, 2000, QStringLiteral("Kept"), QString()}};
    const QString srt = Transcript::toSrt(segments);
    QCOMPARE(srt, QStringLiteral("1\n00:00:01,000 --> 00:00:02,000\nKept\n\n"));
}

void TranscriptWriterTest::splitsSentencesIntoCues()
{
    const auto cues = Transcript::splitIntoCues(
        QStringLiteral("First sentence. Second sentence! Third question?"), 0, 9000,
        QStringLiteral("Microphone"));
    QCOMPARE(cues.size(), 3);
    QCOMPARE(cues[0].text, QStringLiteral("First sentence."));
    QCOMPARE(cues[1].text, QStringLiteral("Second sentence!"));
    QCOMPARE(cues[2].text, QStringLiteral("Third question?"));
    QCOMPARE(cues[0].startMs, 0);
    QCOMPARE(cues.last().endMs, 9000);
    QCOMPARE(cues[0].track, QStringLiteral("Microphone"));
    for (int i = 1; i < cues.size(); ++i)
        QCOMPARE(cues[i].startMs, cues[i - 1].endMs);
}

void TranscriptWriterTest::splitsChineseAtFullWidthPunctuation()
{
    // Full-width sentence marks are multi-byte characters; a Latin-1 compare
    // silently never matched them, so a Chinese answer became one long cue.
    const auto cues = Transcript::splitIntoCues(
        QStringLiteral("第一句话。第二句话！第三句话？"), 0, 6000);
    QCOMPARE(cues.size(), 3);
    QCOMPARE(cues[0].text, QStringLiteral("第一句话。"));
    QCOMPARE(cues[1].text, QStringLiteral("第二句话！"));
    QCOMPARE(cues[2].text, QStringLiteral("第三句话？"));
}

void TranscriptWriterTest::hardSplitsALongSentence()
{
    const QString text(300, QLatin1Char('a'));
    const auto cues = Transcript::splitIntoCues(text, 1000, 31000, {}, 80, 500);
    QVERIFY(cues.size() >= 4);
    QString joined;
    for (const auto &cue : cues) {
        QVERIFY(!cue.text.isEmpty());
        QVERIFY(cue.text.size() <= 80);
        QVERIFY(cue.endMs > cue.startMs);
        joined += cue.text;
    }
    QCOMPARE(joined, text);
    QCOMPARE(cues.first().startMs, 1000);
    QCOMPARE(cues.last().endMs, 31000);
}

void TranscriptWriterTest::keepsAShortTextInOneCue()
{
    const auto cues = Transcript::splitIntoCues(QStringLiteral("A short line"), 500, 2500);
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QStringLiteral("A short line"));
    QCOMPARE(cues[0].startMs, 500);
    QCOMPARE(cues[0].endMs, 2500);
}

void TranscriptWriterTest::namesTheLanguage()
{
    QCOMPARE(Transcript::languageDisplayName(QStringLiteral("en")),
             QStringLiteral("English"));
    QCOMPARE(Transcript::languageDisplayName(QStringLiteral("pl")),
             QStringLiteral("Polish"));
    QCOMPARE(Transcript::languageDisplayName(QStringLiteral("zh")),
             QStringLiteral("Chinese"));
    // An unknown short code is still readable, and a full name stays as sent.
    QCOMPARE(Transcript::languageDisplayName(QStringLiteral("xx")), QStringLiteral("XX"));
    QCOMPARE(Transcript::languageDisplayName(QStringLiteral("English")),
             QStringLiteral("English"));
    QCOMPARE(Transcript::languageDisplayName(QString()), QString());
}

QTEST_APPLESS_MAIN(TranscriptWriterTest)
#include "TranscriptWriterTest.moc"
