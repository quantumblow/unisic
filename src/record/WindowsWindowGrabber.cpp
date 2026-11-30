#include "WindowsWindowGrabber.h"

// Non-Windows build: no WGC, so the source is unavailable. The class exists and
// links so AppContext/GifRecorder can ask the same question everywhere.

struct WindowsWindowGrabber::Impl
{
};

WindowsWindowGrabber::WindowsWindowGrabber(QObject *parent) : IScreenGrabber(parent) {}

WindowsWindowGrabber::~WindowsWindowGrabber() = default;

bool WindowsWindowGrabber::isAvailable()
{
    return false;
}

bool WindowsWindowGrabber::start(quintptr, int, bool)
{
    return false;
}

void WindowsWindowGrabber::stop() {}

QString WindowsWindowGrabber::pixelFormat() const
{
    return QStringLiteral("bgr0");
}

bool WindowsWindowGrabber::latestFrame(QByteArray &, quint64 *, qint64 *)
{
    return false;
}

QVector<CursorSample> WindowsWindowGrabber::takeCursorSamples()
{
    return {};
}
