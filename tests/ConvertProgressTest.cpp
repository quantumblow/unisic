#include <QtTest>

#include "record/ConvertProgress.h"

// Guards the two assumptions the save-progress bar rests on: the exact key
// ffmpeg's `-progress pipe:1` prints (`out_time_us`, in microseconds - the
// `out_time_ms` key carries the same microseconds), and the arithmetic that
// places two conversion passes on one 0-100 timeline.
class ConvertProgressTest : public QObject
{
    Q_OBJECT
private slots:
    void parsesMicroseconds();
    void ignoresOtherProgressLines();
    void rejectsMalformedValues();
    void percentPlacesThePassOnTheWholeSave();
    void percentClampsAndRejectsUnknownTotal();
    void etaIsOnlyDefinedBetweenTheEnds();
};

void ConvertProgressTest::parsesMicroseconds()
{
    qint64 us = -1;
    QVERIFY(ConvertProgress::parseOutTimeUs("out_time_us=1933333", &us));
    QCOMPARE(us, qint64(1933333));
    // Trailing CR from a CRLF pipe, and a trimmed value, still parse.
    us = -1;
    QVERIFY(ConvertProgress::parseOutTimeUs("out_time_us=42\r", &us));
    QCOMPARE(us, qint64(42));
    // Zero is a real answer (the first block of a stream).
    us = -1;
    QVERIFY(ConvertProgress::parseOutTimeUs("out_time_us=0", &us));
    QCOMPARE(us, qint64(0));
}

void ConvertProgressTest::ignoresOtherProgressLines()
{
    qint64 us = 7;
    QVERIFY(!ConvertProgress::parseOutTimeUs("out_time_ms=1933333", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("progress=end", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("frame=120", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("", &us));
    QCOMPARE(us, qint64(7)); // untouched
}

void ConvertProgressTest::rejectsMalformedValues()
{
    qint64 us = 7;
    QVERIFY(!ConvertProgress::parseOutTimeUs("out_time_us=", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("out_time_us=soon", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("out_time_us=-5", &us));
    QVERIFY(!ConvertProgress::parseOutTimeUs("out_time_us=  ", &us));
    QCOMPARE(us, qint64(7));
}

void ConvertProgressTest::percentPlacesThePassOnTheWholeSave()
{
    // One pass over a 10 s file: 5 s is half way.
    QCOMPARE(ConvertProgress::percentAt(0, 10000, 5000000, 10000), 50);
    // Two 5 s passes: the second pass starts at 50%.
    QCOMPARE(ConvertProgress::percentAt(5000, 5000, 0, 10000), 50);
    QCOMPARE(ConvertProgress::percentAt(5000, 5000, 2500000, 10000), 75);
    QCOMPARE(ConvertProgress::percentAt(5000, 5000, 5000000, 10000), 100);
}

void ConvertProgressTest::percentClampsAndRejectsUnknownTotal()
{
    // A pass cannot push the bar past its own share or below zero.
    QCOMPARE(ConvertProgress::percentAt(0, 1000, 99999999, 10000), 10);
    QCOMPARE(ConvertProgress::percentAt(0, 1000, 0, 10000), 0);
    QCOMPARE(ConvertProgress::percentAt(-500, 1000, 0, 10000), 0);
    // No known total: the UI shows no percentage at all.
    QCOMPARE(ConvertProgress::percentAt(0, 1000, 500000, 0), -1);
    QCOMPARE(ConvertProgress::percentAt(0, 1000, 500000, -1), -1);
}

void ConvertProgressTest::etaIsOnlyDefinedBetweenTheEnds()
{
    QCOMPARE(ConvertProgress::etaMs(1000, 0), qint64(-1));
    QCOMPARE(ConvertProgress::etaMs(1000, 100), qint64(-1));
    QCOMPARE(ConvertProgress::etaMs(-1, 50), qint64(-1));
    // Half done after 10 s: another 10 s to go.
    QCOMPARE(ConvertProgress::etaMs(10000, 50), qint64(10000));
    QCOMPARE(ConvertProgress::etaMs(10000, 80), qint64(2500));
}

QTEST_APPLESS_MAIN(ConvertProgressTest)
#include "ConvertProgressTest.moc"
