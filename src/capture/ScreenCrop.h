#pragma once
#include <QRect>
#include <QSize>

// Pure geometry for cutting one monitor out of a whole-workspace screenshot.
//
// The workspace image can be uniformly scaled (the portal is free to return a
// logical-size copy), so the scale comes from the image, never from the DPR.
// Both rects passed in must already be in the SAME pixel space: mixing Qt's
// logical QScreen geometry with a native screenshot is what shortened the
// bottom of a 4K screen on X11 (see CaptureManager::ScreenGeom).
namespace ScreenCrop {

inline QRect cropRect(const QSize &workspace, const QRect &screen, const QRect &virtualRect)
{
    if (workspace.isEmpty() || screen.isEmpty() || virtualRect.isEmpty())
        return {};

    QRectF local = screen;
    local.translate(-virtualRect.topLeft());
    const qreal sx = qreal(workspace.width()) / virtualRect.width();
    const qreal sy = qreal(workspace.height()) / virtualRect.height();
    const QRect physical(qRound(local.x() * sx), qRound(local.y() * sy),
                         qRound(local.width() * sx), qRound(local.height() * sy));
    const QRect bounded = physical.intersected(QRect(QPoint(0, 0), workspace));
    // Two pixels a side is the smallest crop the rest of the pipeline accepts.
    if (bounded.width() < 2 || bounded.height() < 2)
        return {};
    return bounded;
}

} // namespace ScreenCrop
