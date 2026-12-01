#pragma once
#include <QPointer>
#include <QRect>
#include <QString>
#include <QSize>

class QScreen;

// What one recording captures. Single-source by design: a recording has exactly
// one of a monitor, a region on a monitor, or a window - never a list. The
// recorder used to take (SourceType, QRect, QScreen*) as separate arguments at
// every call site, which is how the countdown, the border, the hotkeys and the
// tray ended up each deciding their own screen. One value travels through all
// of them instead.
//
// `RecordSource` is the one enum. GifRecorder keeps `SourceType` as an alias so
// existing call sites read the same; the enumerators live here because targets
// are resolved before a recorder exists (the picker, the tray, the hotkeys).
enum class RecordSource { Screen, Region, Window };

struct RecordingTarget {
    RecordSource source = RecordSource::Screen;
    // Screen and Region: the monitor. Window: the monitor the window is on when
    // known (positions the countdown disc), else null.
    QPointer<QScreen> screen;
    // Region only, in SCREEN-LOCAL PHYSICAL pixels (the overlay's own space).
    QRect region;
    // Window only. An X11 window id in hex ("0x3600007"), a KWin window uuid,
    // or a Windows id ("win:0x..."). All are session-scoped, never persisted
    // as a long-term identity.
    QString windowId;
    // Window only, for display and for re-matching after a restart. Not an
    // identity: the same title can belong to a different window tomorrow.
    QString windowLabel;

    bool isWindow() const { return source == RecordSource::Window; }
    bool isRegion() const { return source == RecordSource::Region; }

    // Enough to start: a monitor for Screen/Region (Region also needs a rect),
    // an id for Window.
    bool isValid() const;

    // Short name for a button, a toast or a log line. Never empty: falls back
    // to the source kind ("screen", "region", "window") when nothing better is
    // known, so an error message never reads "... is gone" with a blank name.
    QString displayName() const;

    // Physical pixel size of a region target on its screen (empty when the
    // screen is gone). Used by the countdown disc.
    QSize regionLogicalSize() const;
};
