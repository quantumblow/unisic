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

QTEST_APPLESS_MAIN(TranscriptWriterTest)
#include "TranscriptWriterTest.moc"
