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
    void subtitleFilterCarriesTheSourceColor();
    void readsTheFirstCueMidpoint();
    void namesTheSrtBesideTheRecording();
    void numbersASecondBurn();
    void readsTheProgressField();
    void picksTheUsefulDiagnosticLine();
    void writesAssTimestamps();
    void escapesAssText();
    void buildsTheTwoAssStylesAndMargins();
    void translationFirstSwapsTheAssMargins();
    void convertsStyleColorsToAss();
    void customStyleColorsAndGap();
    void invalidStyleColorsFallBack();
    void keepsForceStyleOutOfTheAssFilter();
    void assSourceModesRoundTrip();
    void assTranslationFontSizeFollowsTheSource();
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

void SubtitleBurnTest::subtitleFilterCarriesTheSourceColor()
{
    const QString filter = SubtitleBurn::subtitleFilter(QStringLiteral("subs.srt"), 18, 30,
                                                        QStringLiteral("#FFD54F"));
    QVERIFY(filter.contains(QStringLiteral("PrimaryColour=&H004FD5FF")));
    // A value that is not a hex colour falls back to white, not to garbage.
    const QString bad = SubtitleBurn::subtitleFilter(QStringLiteral("subs.srt"), 18, 30,
                                                     QStringLiteral("not-a-colour"));
    QVERIFY(bad.contains(QStringLiteral("PrimaryColour=&H00FFFFFF")));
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

void SubtitleBurnTest::writesAssTimestamps()
{
    QCOMPARE(SubtitleBurn::assTimestamp(0), QStringLiteral("0:00:00.00"));
    QCOMPARE(SubtitleBurn::assTimestamp(1234), QStringLiteral("0:00:01.23"));
    // Rounds up through a whole second instead of printing 0:00:60.00.
    QCOMPARE(SubtitleBurn::assTimestamp(59999), QStringLiteral("0:01:00.00"));
    QCOMPARE(SubtitleBurn::assTimestamp(3600000), QStringLiteral("1:00:00.00"));
    QCOMPARE(SubtitleBurn::assTimestamp(-5), QStringLiteral("0:00:00.00"));
}

void SubtitleBurnTest::escapesAssText()
{
    QCOMPARE(SubtitleBurn::escapeAssText(QStringLiteral("Hello\nworld")),
             QStringLiteral("Hello world"));
    QCOMPARE(SubtitleBurn::escapeAssText(QStringLiteral("  spaced   text  ")),
             QStringLiteral("spaced text"));
    QCOMPARE(SubtitleBurn::escapeAssText(QStringLiteral("{tag}\\N")),
             QStringLiteral("\\{tag\\}\\\\N"));
    QVERIFY(SubtitleBurn::escapeAssText(QStringLiteral("  \n  ")).isEmpty());
}

void SubtitleBurnTest::buildsTheTwoAssStylesAndMargins()
{
    Bilingual::AssEvent event;
    event.startMs = 1000;
    event.endMs = 3000;
    event.lines = {{QStringLiteral("Hello"), false}, {QStringLiteral("Czesc"), true}};
    const QString script = SubtitleBurn::toAss({event}, false, 18, 30);

    QVERIFY(script.startsWith(QStringLiteral("[Script Info]\n")));
    QVERIFY(script.contains(QStringLiteral("PlayResX: 384\n")));
    QVERIFY(script.contains(QStringLiteral("PlayResY: 288\n")));
    // Source 18 with the upper margin, translation 15 at the bottom margin.
    // ASS colours are BGR, so the accent #C8ACD6 is written &H00D6ACC8.
    QVERIFY(script.contains(
        QStringLiteral("Style: Source,Noto Sans,18,&H00FFFFFF,&H00FFFFFF,&H00000000,"
                       "&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,40,40,50,1")));
    QVERIFY(script.contains(
        QStringLiteral("Style: Translation,Noto Sans,15,&H00D6ACC8,&H00D6ACC8,&H00000000,"
                       "&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,40,40,30,1")));
    QVERIFY(script.contains(
        QStringLiteral("Dialogue: 0,0:00:01.00,0:00:03.00,Source,,0,0,0,,Hello")));
    QVERIFY(script.contains(
        QStringLiteral("Dialogue: 1,0:00:01.00,0:00:03.00,Translation,,0,0,0,,Czesc")));
}

void SubtitleBurnTest::translationFirstSwapsTheAssMargins()
{
    Bilingual::AssEvent event;
    event.startMs = 1000;
    event.endMs = 3000;
    event.lines = {{QStringLiteral("Czesc"), true}, {QStringLiteral("Hello"), false}};
    const QString script = SubtitleBurn::toAss({event}, true, 18, 30);
    // The source moves to the bottom, so it gets the small margin and the
    // translation gets the raised one.
    QVERIFY(script.contains(QStringLiteral("Style: Source,Noto Sans,18,")
                            + QStringLiteral("&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,")
                            + QStringLiteral("0,0,0,0,100,100,0,0,1,2,0,2,40,40,30,1")));
    QVERIFY(script.contains(QStringLiteral("Style: Translation,Noto Sans,15,")
                            + QStringLiteral("&H00D6ACC8,&H00D6ACC8,&H00000000,&H00000000,")
                            + QStringLiteral("0,0,0,0,100,100,0,0,1,2,0,2,40,40,54,1")));
    // The event order follows the display order too.
    QVERIFY(script.indexOf(QStringLiteral("Translation,,0,0,0,,Czesc"))
            < script.indexOf(QStringLiteral("Source,,0,0,0,,Hello")));
}

void SubtitleBurnTest::convertsStyleColorsToAss()
{
    QCOMPARE(SubtitleBurn::assColor(QStringLiteral("#C8ACD6"), QStringLiteral("#FFFFFF")),
             QStringLiteral("&H00D6ACC8"));
    QCOMPARE(SubtitleBurn::assColor(QStringLiteral("#fff"), QStringLiteral("#000000")),
             QStringLiteral("&H00FFFFFF"));
    QCOMPARE(SubtitleBurn::assColor(QStringLiteral("102030"), QStringLiteral("#FFFFFF")),
             QStringLiteral("&H00302010"));
    QCOMPARE(SubtitleBurn::assColor(QStringLiteral("#GGGGGG"), QStringLiteral("#FFD54F")),
             QStringLiteral("&H004FD5FF"));
    QCOMPARE(SubtitleBurn::assColor(QString(), QStringLiteral("#C8ACD6")),
             QStringLiteral("&H00D6ACC8"));
}

void SubtitleBurnTest::customStyleColorsAndGap()
{
    Bilingual::AssEvent event;
    event.startMs = 1000;
    event.endMs = 3000;
    event.lines = {{QStringLiteral("Hello"), false}, {QStringLiteral("Czesc"), true}};
    SubtitleBurn::Style style;
    style.sourceColor = QStringLiteral("#FFD54F");
    style.translationColor = QStringLiteral("#80DEEA");
    style.lineGapPercent = 200;
    const QString script = SubtitleBurn::toAss({event}, false, 18, 30, style);
    QVERIFY(script.contains(QStringLiteral("Style: Source,Noto Sans,18,&H004FD5FF,")));
    QVERIFY(script.contains(QStringLiteral("Style: Translation,Noto Sans,15,&H00EADE80,")));
    // The lower line is the 15px translation: 30 + round(15 * 2.0) = 60.
    QVERIFY(script.contains(QStringLiteral(",40,40,60,1")));
    QVERIFY(script.contains(QStringLiteral(",40,40,30,1")));
    // Clamped, not passed through: 10% reads as the 100% floor, 999% as the
    // 250% ceiling (30 + 15, and 30 + round(15 * 2.5)).
    style.lineGapPercent = 10;
    QVERIFY(SubtitleBurn::toAss({event}, false, 18, 30, style)
                .contains(QStringLiteral(",40,40,45,1")));
    style.lineGapPercent = 999;
    QVERIFY(SubtitleBurn::toAss({event}, false, 18, 30, style)
                .contains(QStringLiteral(",40,40,68,1")));
}

void SubtitleBurnTest::invalidStyleColorsFallBack()
{
    Bilingual::AssEvent event;
    event.startMs = 1000;
    event.endMs = 3000;
    event.lines = {{QStringLiteral("Hello"), false}, {QStringLiteral("Czesc"), true}};
    SubtitleBurn::Style style;
    style.sourceColor = QStringLiteral("red");
    style.translationColor = QStringLiteral("#12");
    const QString script = SubtitleBurn::toAss({event}, false, 18, 30, style);
    QVERIFY(script.contains(QStringLiteral("Style: Source,Noto Sans,18,&H00FFFFFF,")));
    QVERIFY(script.contains(QStringLiteral("Style: Translation,Noto Sans,15,&H00D6ACC8,")));
}

void SubtitleBurnTest::keepsForceStyleOutOfTheAssFilter()
{
    const QString ass = SubtitleBurn::assFilter(QStringLiteral("subs.ass"));
    QCOMPARE(ass, QStringLiteral("subtitles=filename='subs.ass'"));
    QVERIFY(!ass.contains(QStringLiteral("force_style")));
    const QString srt = SubtitleBurn::stagedFilter(false, QStringLiteral("subs.srt"), 18, 30);
    QVERIFY(srt.contains(QStringLiteral("force_style")));
    QCOMPARE(SubtitleBurn::stagedFilter(true, QStringLiteral("subs.ass"), 18, 30), ass);
}

void SubtitleBurnTest::assSourceModesRoundTrip()
{
    QCOMPARE(SubtitleBurn::sourceModeId(SubtitleBurn::SourceMode::CurrentTrack),
             QStringLiteral("track"));
    QCOMPARE(SubtitleBurn::sourceModeId(SubtitleBurn::SourceMode::AllTracks),
             QStringLiteral("all"));
    QCOMPARE(SubtitleBurn::sourceModeId(SubtitleBurn::SourceMode::TranslationOnly),
             QStringLiteral("translation"));
    QCOMPARE(SubtitleBurn::sourceModeId(SubtitleBurn::SourceMode::Bilingual),
             QStringLiteral("bilingual"));
    QCOMPARE(SubtitleBurn::sourceModeId(SubtitleBurn::SourceMode::TrackPair),
             QStringLiteral("pair"));
    for (const auto mode : {SubtitleBurn::SourceMode::CurrentTrack,
                            SubtitleBurn::SourceMode::AllTracks,
                            SubtitleBurn::SourceMode::TranslationOnly,
                            SubtitleBurn::SourceMode::Bilingual,
                            SubtitleBurn::SourceMode::TrackPair}) {
        QCOMPARE(SubtitleBurn::sourceModeFromId(SubtitleBurn::sourceModeId(mode)), mode);
    }
    QCOMPARE(SubtitleBurn::sourceModeFromId(QStringLiteral("translated")),
             SubtitleBurn::SourceMode::TranslationOnly);
    QCOMPARE(SubtitleBurn::sourceModeFromId(QStringLiteral("tracks")),
             SubtitleBurn::SourceMode::TrackPair);
    QCOMPARE(SubtitleBurn::sourceModeFromId(QStringLiteral("nonsense")),
             SubtitleBurn::SourceMode::CurrentTrack);
}

void SubtitleBurnTest::assTranslationFontSizeFollowsTheSource()
{
    QCOMPARE(SubtitleBurn::assTranslationFontSize(18), 15);
    QCOMPARE(SubtitleBurn::assTranslationFontSize(12), 10);
    QCOMPARE(SubtitleBurn::assTranslationFontSize(36), 30);
    // The source slider is clamped before the ratio, so a hand-edited config
    // cannot make the translation larger than the source.
    QCOMPARE(SubtitleBurn::assTranslationFontSize(1000), 79);
    QCOMPARE(SubtitleBurn::assTranslationFontSize(8), 8);
}

QTEST_MAIN(SubtitleBurnTest)
#include "SubtitleBurnTest.moc"
