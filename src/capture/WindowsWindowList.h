#pragma once
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

// One recordable top-level window on Windows, in the shape the picker shows:
// a title, the process, the geometry that will be recorded, and the window's
// own icon. This header stays free of <windows.h> on purpose: its macros and
// types would leak into every TU that includes it (AppContext).
struct WindowsWindowInfo {
    // The HWND, as an integer. 0 means "no window".
    quintptr window = 0;
    QString title;
    // The executable's base name ("notepad.exe", "chrome.exe"). A UWP app's
    // top-level frame belongs to ApplicationFrameHost.exe, which is what this
    // reports; the title still names the app.
    QString application;
    // The visible frame in physical screen pixels: DWM's extended frame bounds,
    // which include the title bar and exclude the invisible resize/shadow
    // margin that GetWindowRect also counts.
    QRect frameGeometry;
    // Client-area size in physical pixels. frameGeometry - clientSize is the
    // non-client area (the title bar and border); the smoke test asserts it is
    // non-zero so a client-only capture cannot pass as a window recording.
    QSize clientSize;
    bool active = false;
    QImage icon;
};

// EnumWindows for the single-window recording source. Windows has no portal and
// no compositor window picker, so this list IS the picker, like X11WindowList on
// an X11 session.
class WindowsWindowList
{
public:
    // True when qApp runs on the Windows QPA. Does NOT ask whether Windows
    // Graphics Capture is supported; that is WindowsWindowGrabber's question.
    static bool isAvailable();

    // Visible, recordable top-level windows, TOP of the stacking order first.
    // Tool windows, cloaked windows, the shell's desktop/taskbar, minimized
    // windows and Unisic's own windows are out: WGC cannot capture a minimized
    // window, so offering one would only fail after the countdown.
    static QVector<WindowsWindowInfo> windows();

    // The window with this HWND, if it is still in the enumeration.
    static WindowsWindowInfo window(quintptr id);

    // Still enumerable (visible, not minimized, not cloaked).
    static bool isAlive(quintptr id);

    // "win:0x0000000000012345" / back. The prefix keeps a Windows id from being
    // mistaken for an X11 id ("0x...") or a KWin uuid (anything else).
    static QString idString(quintptr id);
    static quintptr idFromString(const QString &id, bool *ok = nullptr);

    // A disposable native test window with a system title bar, used by the
    // Windows smoke/F8 checks. Returning 0 (or doing nothing) off Windows lets
    // the callers stay free of #ifdef.
    static quintptr createTestWindow();
    static void destroyTestWindow(quintptr id);
};
