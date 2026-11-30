#include <QtTest>
#include "ScreenCrop.h"

// One monitor out of a whole-workspace screenshot. The bug this pins: on X11
// at 125% (Xft.dpi 120) Qt reports QScreen::geometry() with a NATIVE top-left
// and LOGICAL size, so scaling the portal image by workspace/virtualGeometry
// shortened a 3840x2160 screen to 3840x1889 and its bottom strip could never
// be captured.
class ScreenCropTest : public QObject
{
    Q_OBJECT
private slots:
    // The reported setup: a 4K AOC above a 2560x1600 monitor. Both crops must
    // be exactly the monitor, not a slice of it.
    void verticalDualScreenKeepsTheFullHeight()
    {
        const QSize workspace(3840, 3760);
        const QRect virt(0, 0, 3840, 3760);

        const QRect top = ScreenCrop::cropRect(workspace, QRect(0, 0, 3840, 2160), virt);
        QCOMPARE(top, QRect(0, 0, 3840, 2160));

        const QRect bottom = ScreenCrop::cropRect(workspace, QRect(558, 2160, 2560, 1600), virt);
        QCOMPARE(bottom, QRect(558, 2160, 2560, 1600));
    }

    // Three monitors side by side, including a small one at 1024x768: every
    // crop keeps its own width and origin.
    void horizontalTripleScreenKeepsEveryRect()
    {
        const QSize workspace(8704, 2160);
        const QRect virt(0, 0, 8704, 2160);

        QCOMPARE(ScreenCrop::cropRect(workspace, QRect(0, 0, 3840, 2160), virt),
                 QRect(0, 0, 3840, 2160));
        QCOMPARE(ScreenCrop::cropRect(workspace, QRect(3840, 0, 3840, 2160), virt),
                 QRect(3840, 0, 3840, 2160));
        QCOMPARE(ScreenCrop::cropRect(workspace, QRect(7680, 0, 1024, 768), virt),
                 QRect(7680, 0, 1024, 768));
    }

    // The exact numbers from the report: Qt's mixed space virtual height was
    // 3440 (native y 2160 + logical height 1280), so a 1728-logical-tall
    // screen scaled to 1889 native rows instead of 2160.
    void logicalVirtualHeightShortensThePrimaryScreen()
    {
        const QRect shortCrop = ScreenCrop::cropRect(QSize(3840, 3760),
                                                     QRect(0, 0, 3072, 1728),
                                                     QRect(0, 0, 3072, 3440));
        QCOMPARE(shortCrop, QRect(0, 0, 3840, 1889));
        QVERIFY(shortCrop.height() < 2160);
    }

    // A portal screenshot returned at half size still maps to the native rect
    // through the image scale.
    void uniformlyScaledWorkspaceStaysProportional()
    {
        QCOMPARE(ScreenCrop::cropRect(QSize(1920, 1880),
                                      QRect(0, 0, 3840, 2160),
                                      QRect(0, 0, 3840, 3760)),
                 QRect(0, 0, 1920, 1080));
    }

    // Garbage in, empty crop out, never a 1 px sliver the callers save.
    void emptyInputsGiveAnEmptyCrop()
    {
        QVERIFY(ScreenCrop::cropRect(QSize(), QRect(0, 0, 10, 10), QRect(0, 0, 10, 10)).isEmpty());
        QVERIFY(ScreenCrop::cropRect(QSize(100, 100), QRect(), QRect(0, 0, 10, 10)).isEmpty());
        QVERIFY(ScreenCrop::cropRect(QSize(100, 100), QRect(0, 0, 10, 10), QRect()).isEmpty());
    }
};

QTEST_APPLESS_MAIN(ScreenCropTest)
#include "ScreenCropTest.moc"
