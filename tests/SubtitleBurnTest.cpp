#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QtTest>

#include "asr/SubtitleBurn.h"

// B5's pure half: the libass availability test, the ffmpeg filter-graph
// quoting, the burn's output name and the -progress parser. Everything here
// is what a broken burn would get wrong before ffmpeg ever runs.
class SubtitleBurnTest : public QObject
{
    Q_OBJECT

private slots:
    void findsTheSubtitlesFilter();
    void ignoresLookalikeFilters();
    void quotesFilterValues();
    void buildsTheSubtitleFilter();
    void stylesTheSubtitleFilter();
    void readsTheFirstCueMidpoint();
    void namesTheSrtBesideTheRecording();
    void numbersASecondBurn();
    void readsTheProgressField();
    void picksTheUsefulDiagnosticLine();
};

void SubtitleBurnTest::findsTheSubtitlesFilter()
{
    const QString listing = QStringLiteral(
        "Filters:\n"
        " T. drawtext          V->V       Draw text on top of video frames.\n"
        " .. ass               V->V       Render ASS subtitles onto input video.\n"
        " .. subtitles         V->V       Render text subtitles onto input video.\n");
    QVERIFY(SubtitleBurn::listingHasSubtitles(listing));
}

void SubtitleBurnTest::ignoresLookalikeFilters()
{
    // `ass` and `drawtext` do not need libass, and a filter whose name merely
    // starts with "subtitles" is not the one that renders an SRT.
    QVERIFY(!SubtitleBurn::listingHasSubtitles(QStringLiteral(" .. ass  V->V  Render ASS.\n")));
    QVERIFY(!SubtitleBurn::listingHasSubtitles(QStringLiteral(" .. drawtext  V->V\n")));
    QVERIFY(!SubtitleBurn::listingHasSubtitles(QStringLiteral(" .. subtitles_extra  V->V\n")));
    QVERIFY(!SubtitleBurn::listingHasSubtitles(QString()));
}

void SubtitleBurnTest::quotesFilterValues()
{
    QCOMPARE(SubtitleBurn::quoteFilterValue(QStringLiteral("subs.srt")),
             QStringLiteral("'subs.srt'"));
    QCOMPARE(SubtitleBurn::quoteFilterValue(QStringLiteral("FontSize=22,Outline=2")),
             QStringLiteral("'FontSize=22,Outline=2'"));
}

void SubtitleBurnTest::buildsTheSubtitleFilter()
{
    const QString filter = SubtitleBurn::subtitleFilter(QStringLiteral("subs.srt"));
    QVERIFY(filter.startsWith(QStringLiteral("subtitles=filename='subs.srt'")));
    QVERIFY(filter.contains(QStringLiteral("force_style='FontSize=18")));
}

void SubtitleBurnTest::stylesTheSubtitleFilter()
{
    const QString filter = SubtitleBurn::subtitleFilter(QStringLiteral("subs.srt"), 28, 60);
    QVERIFY(filter.contains(QStringLiteral("force_style='FontSize=28")));
    QVERIFY(filter.contains(QStringLiteral("MarginV=60")));
    // Out-of-range values from a hand-edited config are clamped, not passed on.
    const QString clamped = SubtitleBurn::subtitleFilter(QStringLiteral("subs.srt"), 1000, -5);
    QVERIFY(clamped.contains(QStringLiteral("FontSize=96")));
    QVERIFY(clamped.contains(QStringLiteral("MarginV=0")));
}

void SubtitleBurnTest::readsTheFirstCueMidpoint()
{
    const QString srt = QStringLiteral(
        "1\n00:00:01,000 --> 00:00:03,000\nHello.\n\n"
        "2\n00:00:04,000 --> 00:00:05,000\nWorld.\n");
    QCOMPARE(SubtitleBurn::firstCueMidpointMs(srt), 2000);
    // A dot before the milliseconds is valid too.
    QCOMPARE(SubtitleBurn::firstCueMidpointMs(
                 QStringLiteral("1\n00:00:02.000 --> 00:00:04.000\nHi.\n")),
             3000);
    QCOMPARE(SubtitleBurn::firstCueMidpointMs(QStringLiteral("no cues here")), -1);
}

void SubtitleBurnTest::namesTheSrtBesideTheRecording()
{
    // Platform temp dir, not "/videos": on Windows a rooted POSIX path gains
    // the current drive and the comparison fails (the first Windows CI run).
    const QString dir = QDir::tempPath();
    QCOMPARE(SubtitleBurn::subtitlePathFor(dir + QStringLiteral("/talk.mp4")),
             dir + QStringLiteral("/talk.srt"));
    QCOMPARE(SubtitleBurn::subtitlePathFor(dir + QStringLiteral("/my talk.webm")),
             dir + QStringLiteral("/my talk.srt"));
}

void SubtitleBurnTest::numbersASecondBurn()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString source = dir.filePath(QStringLiteral("talk.mp4"));
    QFile sourceFile(source);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    sourceFile.close();

    const QString first = SubtitleBurn::outputPathFor(source);
    QCOMPARE(first, dir.filePath(QStringLiteral("talk.subtitled.mp4")));

    QFile made(first);
    QVERIFY(made.open(QIODevice::WriteOnly));
    made.close();
    QCOMPARE(SubtitleBurn::outputPathFor(source),
             dir.filePath(QStringLiteral("talk.subtitled-1.mp4")));
}

void SubtitleBurnTest::picksTheUsefulDiagnosticLine()
{
    // The cause is printed before ffmpeg's generic last line. A decoder-less
    // ffmpeg is the case that hid it behind "Invalid argument".
    const QString decoder =
        QStringLiteral("[vist#0:0/hevc @ 0x60b2] Decoding requested, but no decoder "
                       "found for: hevc\nError opening output file out.png.\n"
                       "Error opening output files: Invalid argument\n");
    QCOMPARE(SubtitleBurn::diagnosticLine(decoder),
             QStringLiteral("Decoding requested, but no decoder found for: hevc"));
    QCOMPARE(SubtitleBurn::diagnosticLine(
                 QStringLiteral("[in#0 @ 0x1] Error opening input: No such file or directory\n")),
             QStringLiteral("Error opening input: No such file or directory"));
    QCOMPARE(SubtitleBurn::diagnosticLine(QStringLiteral("plain last line\n")),
             QStringLiteral("plain last line"));
    QVERIFY(SubtitleBurn::diagnosticLine(QString()).isEmpty());
}

void SubtitleBurnTest::readsTheProgressField()
{
    const QByteArray chunk =
        "frame=12\nfps=25\nout_time_us=500000\nout_time_ms=500000\nprogress=continue\n";
    QCOMPARE(SubtitleBurn::progressMicroseconds(chunk), qint64(500000));
    // The last complete field in the chunk wins; a split line is not guessed.
    QCOMPARE(SubtitleBurn::progressMicroseconds("out_time_us=100000\nout_time_us=250000\n"),
             qint64(250000));
    QCOMPARE(SubtitleBurn::progressMicroseconds("out_time_us=out_time_us=\n"), qint64(-1));
    QCOMPARE(SubtitleBurn::progressMicroseconds("out_time_ms=900000\n"), qint64(-1));
    QCOMPARE(SubtitleBurn::progressMicroseconds(QByteArray()), qint64(-1));
}

QTEST_MAIN(SubtitleBurnTest)
#include "SubtitleBurnTest.moc"
