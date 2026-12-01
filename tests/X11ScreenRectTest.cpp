#include <QtTest>
#include "record/X11ScreenRect.h"

// Pins the X11 mixed-space rule: QScreen::geometry() has a NATIVE top-left and a
// LOGICAL size at a fractional scale, so only the size may be multiplied by the
// device pixel ratio.
class X11ScreenRectTest : public QObject
{
    Q_OBJECT
private slots:
    void unscaledIsIdentity();
    void monitorBelowPrimaryKeepsItsHeightAt125();
    void primaryAt125();
    void sideBySideSecondaryKeepsNativeX();
    void zeroRatioFallsBackToOne();
};

void X11ScreenRectTest::unscaledIsIdentity()
{
    const QRect g(0, 0, 2560, 1600);
    QCOMPARE(UnisicX11::physicalScreenRect(g, 1.0), g);
}

void X11ScreenRectTest::monitorBelowPrimaryKeepsItsHeightAt125()
{
    // The reported setup: 3840x2160 primary at +0+0, 2560x1600 secondary at
    // +558+2160, Xft.dpi 120. Qt reports (558, 2160, 2048, 1280).
    const QRect logical(558, 2160, 2048, 1280);
    const QRect physical = UnisicX11::physicalScreenRect(logical, 1.25);
    QCOMPARE(physical, QRect(558, 2160, 2560, 1600));
    // The grabber clamps its rect to the root (3840x3760 here). The old
    // position-scaled rect started at y 2700 and came out 1060 tall.
    const QRect root(0, 0, 3840, 3760);
    QCOMPARE(physical.intersected(root), physical);
    QCOMPARE(physical.intersected(root).height(), 1600);
}

void X11ScreenRectTest::primaryAt125()
{
    const QRect physical = UnisicX11::physicalScreenRect(QRect(0, 0, 3072, 1728), 1.25);
    QCOMPARE(physical, QRect(0, 0, 3840, 2160));
}

void X11ScreenRectTest::sideBySideSecondaryKeepsNativeX()
{
    // To the right of the primary, native x 3840, logical 2048x1280 at 1.25.
    const QRect physical = UnisicX11::physicalScreenRect(QRect(3840, 0, 2048, 1280), 1.25);
    QCOMPARE(physical, QRect(3840, 0, 2560, 1600));
}

void X11ScreenRectTest::zeroRatioFallsBackToOne()
{
    const QRect g(100, 200, 640, 480);
    QCOMPARE(UnisicX11::physicalScreenRect(g, 0.0), g);
}

QTEST_MAIN(X11ScreenRectTest)
#include "X11ScreenRectTest.moc"
