#include "WindowsWindowGrabber.h"

// Windows single-window capture through Windows Graphics Capture.
//
// The proof this is built on: WGC's window item is the window's visible frame
// (DWM extended frame bounds), not its client area. A classic Win32 window's
// title bar is part of that frame; a window that draws its title bar inside its
// client area (Explorer, UWP) already has it in the pixels. Another window in
// front is not part of the item, so the recording keeps the target window.
//
// WGC delivers a frame only when the target has produced one. That is fine for
// a static window (the recorder holds the last frame), and it is why a fully
// covered window that stops painting does not turn into a recording of the
// occluder. It is also why this source never substitutes a desktop grab.
//
// Coordinates are physical pixels: Qt 6 runs per-monitor DPI aware (v2) and the
// capture thread inherits that, so the HWND frame, GetCursorInfo and WGC all
// speak the same space at 100 %, 150 % and mixed DPI.

#include <QDebug>
#include <QGuiApplication>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>
#include <vector>

#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <unknwn.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgdx = winrt::Windows::Graphics::DirectX;
namespace wd3d = winrt::Windows::Graphics::DirectX::Direct3D11;

extern "C" HRESULT __stdcall CreateDirect3D11DeviceFromDXGIDevice(::IDXGIDevice *, void **);

namespace {

// The two WinRT interop interfaces the SDK header declares. Declaring them here
// keeps this file independent of the Windows SDK's windows.graphics.*.interop.h
// headers, which MinGW does not always ship, while still going through the same
// activation factory.
static const GUID IID_IGraphicsCaptureItemInterop_L = {
    0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}};
static const GUID IID_IDxgiAccess_L = {
    0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};

struct IGraphicsCaptureItemInterop_L : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND, REFIID, void **) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR, REFIID, void **) = 0;
};

struct IDxgiAccess_L : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void **) = 0;
};

qint64 monoNs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return qint64(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

QRect windowFrame(HWND hwnd)
{
    RECT rect = {};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))))
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    if (GetWindowRect(hwnd, &rect))
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    return {};
}

bool wgcSupported()
{
    // Runtime probe, once. It runs on a throwaway MTA thread so it cannot
    // disturb Qt's GUI-thread COM apartment, and a machine without WGC simply
    // reports false (the Window source is then disabled by the UI).
    static const bool supported = [] {
        bool result = false;
        std::thread probe([&result] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                result = wgc::GraphicsCaptureSession::IsSupported();
            } catch (...) {
                result = false;
            }
        });
        probe.join();
        return result;
    }();
    return supported;
}

// CreateForWindow on the GUI thread, where the HWND lives. The item is agile
// and is used by the capture thread below; the factory itself is not kept.
bool createCaptureItem(HWND hwnd, wgc::GraphicsCaptureItem &item, HRESULT *result)
{
    HSTRING className{};
    const wchar_t *itemClass = L"Windows.Graphics.Capture.GraphicsCaptureItem";
    if (FAILED(WindowsCreateString(itemClass, UINT32(wcslen(itemClass)), &className)))
        return false;
    IGraphicsCaptureItemInterop_L *interop = nullptr;
    HRESULT hr = RoGetActivationFactory(className, IID_IGraphicsCaptureItemInterop_L,
                                        reinterpret_cast<void **>(&interop));
    WindowsDeleteString(className);
    if (result)
        *result = hr;
    qInfo() << "createCaptureItem: factory" << quint32(hr) << (void *)interop;
    if (FAILED(hr) || !interop)
        return false;
    qInfo() << "createCaptureItem: calling CreateForWindow" << (void *)hwnd;
    // Call the interface slot explicitly. A virtual call through this
    // locally-declared WinRT interop interface miscompiled under the MinGW
    // release build (the generated call landed on a bogus address), while the
    // same call through a function pointer works. The ABI is the standard
    // IUnknown vtable: QueryInterface, AddRef, Release, CreateForWindow.
    using CreateForWindowFn = HRESULT (STDMETHODCALLTYPE *)(void *, HWND, REFIID, void **);
    void **vtable = *reinterpret_cast<void ***>(interop);
    qInfo() << "createCaptureItem: vtable" << vtable << (vtable ? vtable[3] : nullptr);
    auto createForWindow = reinterpret_cast<CreateForWindowFn>(vtable ? vtable[3] : nullptr);
    if (!createForWindow) {
        interop->Release();
        if (result)
            *result = E_NOINTERFACE;
        return false;
    }
    hr = createForWindow(interop, hwnd, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                         winrt::put_abi(item));
    qInfo() << "createCaptureItem: CreateForWindow returned" << quint32(hr) << bool(item);
    interop->Release();
    if (result)
        *result = hr;
    return SUCCEEDED(hr) && item;
}

// ---------------------------------------------------------------- cursor
// The same two-pass render the DXGI screen grabber uses: draw the cursor over
// black and over white, derive coverage and colour from the difference, and
// turn an inverting (I-beam) cursor into black with a white outline. Copied
// rather than shared because the kit keeps this helper private to its Windows
// grabber; the behaviour has to stay identical for both recording sources.

class PointerExtent
{
public:
    QRect around(HCURSOR cursor, const QPoint &pos)
    {
        if (cursor != m_cursor) {
            m_cursor = cursor;
            m_known = false;
            ICONINFO ii = {};
            if (GetIconInfo(cursor, &ii)) {
                BITMAP bm = {};
                if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm)) {
                    m_size = QSize(bm.bmWidth, bm.bmHeight);
                    m_known = true;
                } else if (ii.hbmMask && GetObjectW(ii.hbmMask, sizeof(bm), &bm)) {
                    m_size = QSize(bm.bmWidth, bm.bmHeight / 2);
                    m_known = true;
                }
                m_hotspot = QPoint(int(ii.xHotspot), int(ii.yHotspot));
                if (ii.hbmMask)
                    DeleteObject(ii.hbmMask);
                if (ii.hbmColor)
                    DeleteObject(ii.hbmColor);
            }
        }
        if (!m_known)
            return QRect(pos - QPoint(256, 256), QSize(512, 512));
        const int margin = qMax(16, qMax(m_size.width(), m_size.height()) / 2);
        return QRect(pos - m_hotspot, m_size).adjusted(-margin, -margin, margin, margin);
    }

private:
    HCURSOR m_cursor = nullptr;
    bool m_known = false;
    QPoint m_hotspot;
    QSize m_size;
};

unsigned long cursorId(HCURSOR cursor)
{
    const auto value = static_cast<unsigned long>(reinterpret_cast<quintptr>(cursor) & 0x7fffffffu);
    return value ? value : 1;
}

QImage renderCursor(HCURSOR cursor, QPoint *hotspot)
{
    ICONINFO ii = {};
    if (!GetIconInfo(cursor, &ii))
        return {};
    BITMAP bm = {};
    int w = 0, h = 0;
    if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight;
    } else if (ii.hbmMask && GetObjectW(ii.hbmMask, sizeof(bm), &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight / 2;
    }
    *hotspot = QPoint(int(ii.xHotspot), int(ii.yHotspot));
    if (ii.hbmMask)
        DeleteObject(ii.hbmMask);
    if (ii.hbmColor)
        DeleteObject(ii.hbmColor);
    if (w <= 0 || h <= 0 || w > 256 || h > 256)
        return {};

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return {};
    void *bits[2] = {};
    HBITMAP dib[2] = {};
    bool drawn = true;
    for (int i = 0; i < 2 && drawn; ++i) {
        dib[i] = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits[i], nullptr, 0);
        if (!dib[i]) {
            drawn = false;
            break;
        }
        HGDIOBJ old = SelectObject(dc, dib[i]);
        PatBlt(dc, 0, 0, w, h, i ? WHITENESS : BLACKNESS);
        drawn = DrawIconEx(dc, 0, 0, cursor, w, h, 0, nullptr, DI_NORMAL);
        SelectObject(dc, old);
    }
    GdiFlush();

    QImage image;
    if (drawn) {
        image = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
        const auto *black = static_cast<const quint32 *>(bits[0]);
        const auto *white = static_cast<const quint32 *>(bits[1]);
        std::vector<bool> inverted(size_t(w) * h, false);
        for (int y = 0; y < h; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < w; ++x) {
                const quint32 b = black[y * w + x];
                const quint32 wh = white[y * w + x];
                const int br = int((b >> 16) & 0xff), bg = int((b >> 8) & 0xff), bb = int(b & 0xff);
                const int diff = (int((wh >> 16) & 0xff) - br + int((wh >> 8) & 0xff) - bg
                                  + int(wh & 0xff) - bb) / 3;
                if (diff < -64) {
                    inverted[size_t(y) * w + x] = true;
                    line[x] = qRgba(0, 0, 0, 255);
                    continue;
                }
                const int a = qBound(0, 255 - diff, 255);
                line[x] = qRgba(qMin(br, a), qMin(bg, a), qMin(bb, a), a);
            }
        }
        for (int y = 0; y < h; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < w; ++x) {
                if (qAlpha(line[x]) != 0)
                    continue;
                bool edge = false;
                for (int dy = -1; dy <= 1 && !edge; ++dy)
                    for (int dx = -1; dx <= 1 && !edge; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        edge = nx >= 0 && ny >= 0 && nx < w && ny < h
                               && inverted[size_t(ny) * w + nx];
                    }
                if (edge)
                    line[x] = qRgba(255, 255, 255, 255);
            }
        }
    }
    for (HBITMAP d : dib)
        if (d)
            DeleteObject(d);
    DeleteDC(dc);
    return image;
}

} // namespace

// ---------------------------------------------------------------- impl

struct WindowsWindowGrabber::Impl
{
    std::thread thread;
    std::atomic<bool> running{false};
    std::atomic<bool> closed{false};
    std::mutex mutex;
    std::condition_variable cv;
    wgc::Direct3D11CaptureFrame pending{nullptr};
    wgc::GraphicsCaptureItem item{nullptr};

    QByteArray latest;
    QByteArray pool[3];
    quint64 seq = 0;
    qint64 ptsNs = 0;
    bool haveFrame = false;
    QVector<CursorSample> cursorSamples;
    int poolIdx = 0;

    quintptr window = 0;
    int maxFps = 15;
    bool wantCursor = false;
    int outW = 0;
    int outH = 0;
    int frameW = 0;
    int frameH = 0;
    double scaleX = 1.0;
    double scaleY = 1.0;
    int offX = 0;
    int offY = 0;
    bool formatEmitted = false;
    bool warnedMinimized = false;

    unsigned long lastCursorSerial = 0;
    double lastCursorX = 0.0;
    double lastCursorY = 0.0;
};

WindowsWindowGrabber::WindowsWindowGrabber(QObject *parent) : IScreenGrabber(parent) {}

WindowsWindowGrabber::~WindowsWindowGrabber()
{
    stop();
}

bool WindowsWindowGrabber::isAvailable()
{
    return QGuiApplication::platformName() == QLatin1String("windows") && wgcSupported();
}

bool WindowsWindowGrabber::start(quintptr window, int maxFps, bool wantCursorMeta)
{
    qInfo() << "WindowsWindowGrabber: start" << window << maxFps << wantCursorMeta;
    stop();
    const HWND hwnd = reinterpret_cast<HWND>(window);
    if (!window || !IsWindow(hwnd) || IsIconic(hwnd))
        return false;
    if (!isAvailable())
        return false;

    m_impl = std::make_shared<Impl>();
    m_impl->window = window;
    m_impl->maxFps = qBound(1, maxFps, 60);
    m_impl->wantCursor = wantCursorMeta;

    HRESULT itemResult = E_FAIL;
    if (!createCaptureItem(hwnd, m_impl->item, &itemResult)) {
        qWarning() << "WindowsWindowGrabber: CreateForWindow failed" << quint32(itemResult);
        m_impl.reset();
        return false;
    }
    qInfo() << "WindowsWindowGrabber: item object ready, reading size";
    const auto itemSize = m_impl->item.Size();
    qInfo() << "WindowsWindowGrabber: item created on gui" << int(itemSize.Width) << int(itemSize.Height);
    if (itemSize.Width < 2 || itemSize.Height < 2) {
        m_impl->item = nullptr;
        m_impl.reset();
        return false;
    }
    m_impl->outW = itemSize.Width;
    m_impl->outH = itemSize.Height;
    m_impl->frameW = itemSize.Width;
    m_impl->frameH = itemSize.Height;

    qInfo() << "WindowsWindowGrabber: subscribing Closed";
    const auto impl = m_impl;
    impl->item.Closed([impl](wgc::GraphicsCaptureItem const &,
                             winrt::Windows::Foundation::IInspectable const &) {
        impl->closed.store(true, std::memory_order_release);
        impl->cv.notify_all();
    });
    m_impl->running.store(true, std::memory_order_release);
    m_impl->thread = std::thread([this] { captureLoop(); });
    return true;
}

void WindowsWindowGrabber::stop()
{
    if (!m_impl)
        return;
    const auto impl = m_impl;
    impl->running.store(false, std::memory_order_release);
    impl->cv.notify_all();
    if (impl->thread.joinable())
        impl->thread.join();
    m_impl.reset();
}

QString WindowsWindowGrabber::pixelFormat() const
{
    // WGC's B8G8R8A8 texture is exactly the recorder's "bgra" rawvideo order.
    return QStringLiteral("bgra");
}

bool WindowsWindowGrabber::latestFrame(QByteArray &out, quint64 *seq, qint64 *ptsNs)
{
    if (!m_impl)
        return false;
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->haveFrame)
        return false;
    out = m_impl->latest;
    if (seq)
        *seq = m_impl->seq;
    if (ptsNs)
        *ptsNs = m_impl->ptsNs;
    return true;
}

QVector<CursorSample> WindowsWindowGrabber::takeCursorSamples()
{
    if (!m_impl)
        return {};
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    QVector<CursorSample> out;
    out.swap(m_impl->cursorSamples);
    return out;
}

void WindowsWindowGrabber::captureLoop()
{
    qInfo() << "WindowsWindowGrabber: capture loop entered";
    const auto impl = m_impl;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        qInfo() << "WindowsWindowGrabber: apartment initialized";
    } catch (const winrt::hresult_error &e) {
        emit streamError(tr("Windows Graphics Capture could not start: %1")
                             .arg(QString::fromWCharArray(e.message().c_str())));
        impl->running.store(false, std::memory_order_release);
        return;
    }

    qInfo() << "WindowsWindowGrabber: wgc supported" << wgcSupported();
    if (!wgcSupported()) {
        emit streamError(tr("Windows Graphics Capture is not available on this version of Windows"));
        impl->running.store(false, std::memory_order_release);
        return;
    }

    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<ID3D11DeviceContext> context;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                   D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                               D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr);
    }
    if (FAILED(hr) || !d3d) {
        emit streamError(tr("Windows Graphics Capture could not create a Direct3D device"));
        impl->running.store(false, std::memory_order_release);
        return;
    }
    qInfo() << "WindowsWindowGrabber: d3d device" << quint32(hr);
    d3d->GetImmediateContext(context.put());
    if (!context) {
        emit streamError(tr("Windows Graphics Capture could not create a Direct3D context"));
        impl->running.store(false, std::memory_order_release);
        return;
    }

    qInfo() << "WindowsWindowGrabber: context acquired";
    auto dxgiDevice = d3d.as<IDXGIDevice>();
    void *rawInspectable = nullptr;
    if (!dxgiDevice) {
        emit streamError(tr("Windows Graphics Capture could not create a Direct3D device"));
        impl->running.store(false, std::memory_order_release);
        return;
    }
    hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), &rawInspectable);
    if (FAILED(hr) || !rawInspectable) {
        emit streamError(tr("Windows Graphics Capture could not create a Direct3D device"));
        impl->running.store(false, std::memory_order_release);
        return;
    }
    winrt::Windows::Foundation::IInspectable inspectable{rawInspectable, winrt::take_ownership_from_abi};
    const wd3d::IDirect3DDevice device = inspectable.as<wd3d::IDirect3DDevice>();
    qInfo() << "WindowsWindowGrabber: WinRT D3D device ready";

    const auto item = impl->item;
    if (!item) {
        emit streamError(tr("Windows Graphics Capture cannot record this window"));
        impl->running.store(false, std::memory_order_release);
        return;
    }

    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    try {
        pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            device, wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, item.Size());
        session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        if (winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(
                L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired")) {
            session.IsBorderRequired(false);
        }
    } catch (const winrt::hresult_error &e) {
        emit streamError(tr("Windows Graphics Capture could not start: %1")
                             .arg(QString::fromWCharArray(e.message().c_str())));
        impl->running.store(false, std::memory_order_release);
        return;
    }

    pool.FrameArrived([impl](wgc::Direct3D11CaptureFramePool const &sender,
                              winrt::Windows::Foundation::IInspectable const &) {
        try {
            auto frame = sender.TryGetNextFrame();
            if (!frame)
                return;
            {
                std::lock_guard<std::mutex> lock(impl->mutex);
                if (impl->pending)
                    impl->pending.Close();
                impl->pending = frame;
            }
            impl->cv.notify_all();
        } catch (...) {
        }
    });

    try {
        session.StartCapture();
    } catch (const winrt::hresult_error &e) {
        emit streamError(tr("Windows Graphics Capture could not start: %1")
                             .arg(QString::fromWCharArray(e.message().c_str())));
        try { pool.Close(); } catch (...) {}
        try { session.Close(); } catch (...) {}
        impl->running.store(false, std::memory_order_release);
        return;
    }

    qInfo() << "WindowsWindowGrabber: session started";
    winrt::com_ptr<ID3D11Texture2D> staging;
    int stagingW = 0;
    int stagingH = 0;
    const int intervalMs = qMax(1, 1000 / impl->maxFps);
    PointerExtent pointerExtent;

    while (impl->running.load(std::memory_order_acquire)) {
        const qint64 tickNs = monoNs();

        if (impl->closed.load(std::memory_order_acquire)) {
            emit sourceClosed();
            break;
        }

        if (IsIconic(reinterpret_cast<HWND>(impl->window))) {
            if (!impl->warnedMinimized) {
                impl->warnedMinimized = true;
                emit sourceWarning(tr("The window was minimized - the recording holds its last frame until it comes back"));
            }
            // A minimized window produces no frames; keeping a stale one would
            // replay the pre-minimize content at the wrong moment, so drop it.
            {
                std::lock_guard<std::mutex> lock(impl->mutex);
                if (impl->pending) {
                    impl->pending.Close();
                    impl->pending = nullptr;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(intervalMs));
            continue;
        }
        impl->warnedMinimized = false;

        wgc::Direct3D11CaptureFrame frame{nullptr};
        {
            std::unique_lock<std::mutex> lock(impl->mutex);
            impl->cv.wait_for(lock, std::chrono::milliseconds(intervalMs), [impl] {
                return impl->pending || !impl->running.load(std::memory_order_acquire)
                       || impl->closed.load(std::memory_order_acquire);
            });
            frame = impl->pending;
            impl->pending = nullptr;
        }

        if (!impl->running.load(std::memory_order_acquire)) {
            if (frame)
                frame.Close();
            break;
        }
        if (impl->closed.load(std::memory_order_acquire)) {
            if (frame)
                frame.Close();
            emit sourceClosed();
            break;
        }

        bool fresh = false;
        if (frame) {
            qInfo() << "WindowsWindowGrabber: frame" << int(frame.ContentSize().Width) << int(frame.ContentSize().Height);
            bool needRecreate = false;
            int contentW = 0;
            int contentH = 0;
            try {
                const auto content = frame.ContentSize();
                contentW = content.Width;
                contentH = content.Height;
                if (contentW < 2 || contentH < 2) {
                    frame.Close();
                    continue;
                }
                if (contentW != impl->frameW || contentH != impl->frameH) {
                    // The encoder's canvas is fixed. Recreate the pool for the
                    // new window size and drop this frame: the next one is the
                    // first at the new size, and the old texture may still be
                    // the pool's previous dimensions.
                    impl->frameW = contentW;
                    impl->frameH = contentH;
                    pool.Recreate(device, wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 3,
                                  {contentW, contentH});
                    needRecreate = true;
                }

                if (!needRecreate) {
                    auto *unknown = reinterpret_cast<::IUnknown *>(winrt::get_abi(frame.Surface()));
                    winrt::com_ptr<IDxgiAccess_L> access;
                    hr = unknown->QueryInterface(IID_IDxgiAccess_L, access.put_void());
                    winrt::com_ptr<ID3D11Texture2D> texture;
                    if (SUCCEEDED(hr) && access) {
                        // Same explicit-slot call as CreateForWindow: the
                        // compiler's virtual dispatch through this local WinRT
                        // interop interface produced a bad call in the MinGW
                        // release build. IUnknown slots: QI, AddRef, Release,
                        // then GetInterface.
                        using GetInterfaceFn = HRESULT (STDMETHODCALLTYPE *)(void *, REFIID, void **);
                        void **accessVtable = *reinterpret_cast<void ***>(access.get());
                        auto getInterface = reinterpret_cast<GetInterfaceFn>(
                            accessVtable ? accessVtable[3] : nullptr);
                        if (getInterface)
                            hr = getInterface(access.get(), __uuidof(ID3D11Texture2D),
                                              texture.put_void());
                        else
                            hr = E_NOINTERFACE;
                    }
                    if (FAILED(hr) || !texture) {
                        frame.Close();
                        emit streamError(tr("Windows Graphics Capture lost the window frame"));
                        break;
                    }

                    D3D11_TEXTURE2D_DESC desc{};
                    texture->GetDesc(&desc);
                    if (int(desc.Width) < contentW || int(desc.Height) < contentH) {
                        // Recreate is asynchronous: the first frame it hands
                        // back can still be the OLD pool size while
                        // ContentSize is already the new one. Do not crop that
                        // frame; recreate for the new content and wait for a
                        // texture that actually holds all of it.
                        pool.Recreate(device, wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 3,
                                      {contentW, contentH});
                        frame.Close();
                        continue;
                    }
                    const int copyW = qMin(contentW, int(desc.Width));
                    const int copyH = qMin(contentH, int(desc.Height));
                    if (!staging || stagingW != copyW || stagingH != copyH) {
                        D3D11_TEXTURE2D_DESC sd = desc;
                        sd.Width = UINT(copyW);
                        sd.Height = UINT(copyH);
                        sd.Usage = D3D11_USAGE_STAGING;
                        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        sd.BindFlags = 0;
                        sd.MiscFlags = 0;
                        sd.MipLevels = 1;
                        sd.ArraySize = 1;
                        sd.SampleDesc.Count = 1;
                        sd.SampleDesc.Quality = 0;
                        staging = winrt::com_ptr<ID3D11Texture2D>{};
                        hr = d3d->CreateTexture2D(&sd, nullptr, staging.put());
                        if (FAILED(hr)) {
                            frame.Close();
                            emit streamError(tr("Windows Graphics Capture could not copy the frame"));
                            break;
                        }
                        stagingW = copyW;
                        stagingH = copyH;
                    }

                    context->CopyResource(staging.get(), texture.get());
                    D3D11_MAPPED_SUBRESOURCE map{};
                    hr = context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &map);
                    if (FAILED(hr)) {
                        frame.Close();
                        emit streamError(tr("Windows Graphics Capture could not read the frame"));
                        break;
                    }

                    QByteArray &back = impl->pool[impl->poolIdx];
                    impl->poolIdx = (impl->poolIdx + 1) % 3;
                    back.resize(qsizetype(impl->outW) * impl->outH * 4);

                    if (copyW == impl->outW && copyH == impl->outH) {
                        const qsizetype rowBytes = qsizetype(impl->outW) * 4;
                        char *dst = back.data();
                        for (int y = 0; y < impl->outH; ++y) {
                            std::memcpy(dst, static_cast<const uchar *>(map.pData) + qsizetype(y) * map.RowPitch,
                                        rowBytes);
                            dst += rowBytes;
                        }
                        impl->scaleX = 1.0;
                        impl->scaleY = 1.0;
                        impl->offX = 0;
                        impl->offY = 0;
                    } else {
                        const double scale = qMin(double(impl->outW) / copyW, double(impl->outH) / copyH);
                        const int scaledW = qMax(1, qRound(copyW * scale));
                        const int scaledH = qMax(1, qRound(copyH * scale));
                        impl->offX = (impl->outW - scaledW) / 2;
                        impl->offY = (impl->outH - scaledH) / 2;
                        impl->scaleX = double(scaledW) / copyW;
                        impl->scaleY = double(scaledH) / copyH;
                        QImage src(reinterpret_cast<uchar *>(map.pData), copyW, copyH,
                                   map.RowPitch, QImage::Format_ARGB32);
                        QImage dst(reinterpret_cast<uchar *>(back.data()), impl->outW, impl->outH,
                                   impl->outW * 4, QImage::Format_ARGB32);
                        dst.fill(Qt::black);
                        const QImage scaled = src.scaled(scaledW, scaledH, Qt::IgnoreAspectRatio,
                                                         Qt::FastTransformation);
                        for (int y = 0; y < scaledH; ++y) {
                            std::memcpy(dst.scanLine(impl->offY + y) + qsizetype(impl->offX) * 4,
                                        scaled.scanLine(y), qsizetype(scaledW) * 4);
                        }
                    }
                    context->Unmap(staging.get(), 0);
                    fresh = true;
                }
            } catch (const winrt::hresult_error &e) {
                frame.Close();
                emit streamError(tr("Windows Graphics Capture lost the window: %1")
                                     .arg(QString::fromWCharArray(e.message().c_str())));
                break;
            }
            frame.Close();
        }

        if (fresh) {
            {
                std::lock_guard<std::mutex> lock(impl->mutex);
                impl->latest = impl->pool[(impl->poolIdx + 2) % 3];
                ++impl->seq;
                impl->ptsNs = tickNs;
                impl->haveFrame = true;
            }
            if (!impl->formatEmitted) {
                impl->formatEmitted = true;
                emit formatReady(QSize(impl->outW, impl->outH));
            }
        }

        if (impl->wantCursor) {
            CURSORINFO ci = {};
            ci.cbSize = sizeof(ci);
            const bool haveCursor = GetCursorInfo(&ci);
            const bool showing = haveCursor && (ci.flags & CURSOR_SHOWING) && ci.hCursor;
            const QPoint screenPoint(int(ci.ptScreenPos.x), int(ci.ptScreenPos.y));
            const QRect frame = windowFrame(reinterpret_cast<HWND>(impl->window));
            const bool inside = showing && !frame.isEmpty() && frame.contains(screenPoint);
            CursorSample sample;
            sample.tMonoNs = tickNs;
            sample.visible = inside;
            if (inside) {
                const double localX = double(screenPoint.x() - frame.x()) * impl->scaleX + impl->offX;
                const double localY = double(screenPoint.y() - frame.y()) * impl->scaleY + impl->offY;
                impl->lastCursorX = localX;
                impl->lastCursorY = localY;
            }
            sample.x = impl->lastCursorX;
            sample.y = impl->lastCursorY;
            const unsigned long id = showing ? cursorId(ci.hCursor) : 0;
            sample.shapeId = int(id);
            if (id && id != impl->lastCursorSerial) {
                impl->lastCursorSerial = id;
                QPoint hotspot;
                const QImage shape = renderCursor(ci.hCursor, &hotspot);
                if (!shape.isNull())
                    emit cursorShapeChanged(int(id), shape, hotspot);
            }
            std::lock_guard<std::mutex> lock(impl->mutex);
            if (impl->cursorSamples.size() < 4096)
                impl->cursorSamples.append(sample);
        }

        const qint64 elapsedMs = (monoNs() - tickNs) / 1000000;
        if (elapsedMs < intervalMs)
            std::this_thread::sleep_for(std::chrono::milliseconds(intervalMs - elapsedMs));
    }

    {
        std::lock_guard<std::mutex> lock(impl->mutex);
        if (impl->pending) {
            impl->pending.Close();
            impl->pending = nullptr;
        }
    }
    try { pool.Close(); } catch (...) {}
    try { session.Close(); } catch (...) {}
    impl->item = nullptr;
    impl->running.store(false, std::memory_order_release);
}
