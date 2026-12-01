#pragma once
#include "record/IScreenGrabber.h"

#include <QByteArray>
#include <QVector>
#include <memory>

// Frame source for ONE Windows window, through Windows Graphics Capture (WGC).
//
// WGC's window item is the window's visible frame as DWM composites it: the
// title bar is part of the frame for a classic Win32 window, and for a window
// whose title bar is drawn in its client area (Explorer, UWP) it is part of the
// client pixels. Either way the recording contains what the user sees. Other
// windows in front are NOT part of the item, which is what makes this the only
// source that both includes the title bar and survives occlusion.
//
// The OUTPUT size is fixed at start() (the item size at that moment), because
// the encoder cannot change frame size mid-file. A window resize or a DPI
// change recreates the WGC frame pool and scales/letterboxes the new content
// onto that canvas. A minimized window stops delivering frames: the last frame
// is held (one warning), and the recording resumes when it comes back. Closing
// the window ends the source so the recorder can finalize the file.
class WindowsWindowGrabber : public IScreenGrabber
{
    Q_OBJECT
public:
    explicit WindowsWindowGrabber(QObject *parent = nullptr);
    ~WindowsWindowGrabber() override;

    // True when qApp runs on Windows AND Windows Graphics Capture is supported
    // (Windows 10 1903+). A false answer is what disables the Window source.
    static bool isAvailable();

    // window: a WindowsWindowInfo::window value (HWND). maxFps caps the sample
    // loop; wantCursorMeta enables GetCursorInfo sampling for the existing
    // cursor overlay (WGC's own cursor is disabled so the halo/ripples are not
    // drawn twice).
    bool start(quintptr window, int maxFps, bool wantCursorMeta = false);
    void stop() override;

    QString pixelFormat() const override;
    bool latestFrame(QByteArray &out, quint64 *seq = nullptr, qint64 *ptsNs = nullptr) override;
    QVector<CursorSample> takeCursorSamples() override;

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
    void captureLoop();
};
