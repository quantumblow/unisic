#include <QtTest>

#include "translate/TextGuards.h"

// The local NMT path's text guards. The expectations come from measurements on
// real model output (dev/docs/TODO.md "Prep results"), so these cases are the
// regression net for "Language" -> "语言语言语言" and friends.
class TextGuardsTest : public QObject
{
    Q_OBJECT

private slots:
    void addsATerminalStop();
    void keepsPunctuatedLines();
    void leavesNumbersAlone();
    void picksTheFullWidthStopForChinese();
    void wrapsAcronyms();
    void leavesOrdinaryWordsAlone();
    void restoreRoundTrips();
    void restoresSpacedWrappers();
    void flagsRepeatedUnits();
    void acceptsNormalAnswers();
    void detectsAnEcho();
};

void TextGuardsTest::addsATerminalStop()
{
    QCOMPARE(TextGuards::normalized(QStringLiteral("Language")),
             QStringLiteral("Language."));
    QCOMPARE(TextGuards::normalized(QStringLiteral("  Format  ")),
             QStringLiteral("Format."));
}

void TextGuardsTest::keepsPunctuatedLines()
{
    QCOMPARE(TextGuards::normalized(QStringLiteral("Language.")),
             QStringLiteral("Language."));
    QCOMPARE(TextGuards::normalized(QStringLiteral("Ready?")),
             QStringLiteral("Ready?"));
    QCOMPARE(TextGuards::normalized(QStringLiteral("注意！")),
             QStringLiteral("注意！"));
    QCOMPARE(TextGuards::normalized(QString()), QString());
}

void TextGuardsTest::leavesNumbersAlone()
{
    QCOMPARE(TextGuards::normalized(QStringLiteral("1.2")), QStringLiteral("1.2"));
    QCOMPARE(TextGuards::normalized(QStringLiteral("42")), QStringLiteral("42"));
    QCOMPARE(TextGuards::normalized(QStringLiteral("1,000")), QStringLiteral("1,000"));
}

void TextGuardsTest::picksTheFullWidthStopForChinese()
{
    QCOMPARE(TextGuards::normalized(QStringLiteral("导出为 PNG")),
             QStringLiteral("导出为 PNG。"));
}

void TextGuardsTest::wrapsAcronyms()
{
    const auto p = TextGuards::protectAcronyms(QStringLiteral("Export as PNG and MP4."));
    QVERIFY(p.text.contains(QStringLiteral("xPNGx")));
    QVERIFY(p.text.contains(QStringLiteral("xMP4x")));
    QCOMPARE(p.tokens, (QStringList{QStringLiteral("PNG"), QStringLiteral("MP4")}));
}

void TextGuardsTest::leavesOrdinaryWordsAlone()
{
    const auto p = TextGuards::protectAcronyms(QStringLiteral("Export as a picture."));
    QCOMPARE(p.tokens, QStringList());
    QCOMPARE(p.text, QStringLiteral("Export as a picture."));
}

void TextGuardsTest::restoreRoundTrips()
{
    const QString line = QStringLiteral("Export as PNG and MP4.");
    const auto p = TextGuards::protectAcronyms(line);
    QCOMPARE(TextGuards::restoreAcronyms(p.text, p.tokens), line);
}

void TextGuardsTest::restoresSpacedWrappers()
{
    QCOMPARE(TextGuards::restoreAcronyms(QStringLiteral("作为 x PNG x 出口"),
                                         QStringList{QStringLiteral("PNG")}),
             QStringLiteral("作为 PNG 出口"));
}

void TextGuardsTest::flagsRepeatedUnits()
{
    QVERIFY(TextGuards::looksDegenerate(QStringLiteral("Language"),
                                        QStringLiteral("语言语言语言")));
    QVERIFY(TextGuards::looksDegenerate(QStringLiteral("Format"),
                                        QStringLiteral("格式格式格式格式格式")));
    QVERIFY(TextGuards::looksDegenerate(QStringLiteral("Language"), QString()));
}

void TextGuardsTest::acceptsNormalAnswers()
{
    QVERIFY(!TextGuards::looksDegenerate(QStringLiteral("Language"),
                                         QStringLiteral("语言。")));
    QVERIFY(!TextGuards::looksDegenerate(
        QStringLiteral("Your changes have been saved automatically."),
        QStringLiteral("您的更改已被自动保存。")));
}

void TextGuardsTest::detectsAnEcho()
{
    QVERIFY(TextGuards::looksUnchanged(QStringLiteral("Language"),
                                       QStringLiteral("Language")));
    // A service that re-wraps the source has still not translated it.
    QVERIFY(TextGuards::looksUnchanged(QStringLiteral("Your changes\nwere saved"),
                                       QStringLiteral("Yourchanges were saved")));
    QVERIFY(!TextGuards::looksUnchanged(QStringLiteral("Language"),
                                        QStringLiteral("语言。")));
    QVERIFY(!TextGuards::looksUnchanged(QString(), QString()));
    QVERIFY(!TextGuards::looksUnchanged(QStringLiteral("Language"), QString()));
}

QTEST_APPLESS_MAIN(TextGuardsTest)
#include "TextGuardsTest.moc"
