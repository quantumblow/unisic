#include <windows.h>
#include <dwmapi.h>

#include "WindowsWindowList.h"

#include <QGuiApplication>
#include <QFileInfo>
#include <QString>

#include <iterator>

namespace {

QString processBaseName(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    wchar_t path[MAX_PATH * 4] = {};
    DWORD length = DWORD(std::size(path));
    QString name;
    if (QueryFullProcessImageNameW(process, 0, path, &length))
        name = QFileInfo(QString::fromWCharArray(path, int(length))).fileName();
    CloseHandle(process);
    return name;
}

QImage windowIcon(HWND hwnd)
{
    HICON icon = nullptr;
    // A window can stop answering WM_GETICON while its UI thread is busy; a
    // 100 ms cap keeps the picker's refresh from freezing on it.
    auto ask = [&](WPARAM which) -> HICON {
        DWORD_PTR result = 0;
        if (SendMessageTimeoutW(hwnd, WM_GETICON, which, 0,
                                SMTO_ABORTIFHUNG | SMTO_BLOCK, 100, &result))
            return reinterpret_cast<HICON>(result);
        return nullptr;
    };
    icon = ask(ICON_BIG);
    if (!icon)
        icon = ask(ICON_SMALL2);
    if (!icon)
        icon = ask(ICON_SMALL);
    if (!icon)
        icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
    if (!icon)
        icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
    if (!icon)
        return {};
    QImage image = QImage::fromHICON(icon);
    if (image.isNull())
        return {};
    if (image.width() > 32 || image.height() > 32)
        image = image.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

QRect frameRect(HWND hwnd)
{
    RECT rect = {};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))))
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    if (GetWindowRect(hwnd, &rect))
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    return {};
}

struct EnumState {
    DWORD pid = 0;
    HWND foreground = nullptr;
    QVector<WindowsWindowInfo> windows;
};

WindowsWindowInfo describeWindow(HWND hwnd, DWORD pid, HWND foreground)
{
    WindowsWindowInfo info;
    info.window = reinterpret_cast<quintptr>(hwnd);
    wchar_t title[1024] = {};
    GetWindowTextW(hwnd, title, int(std::size(title)));
    info.title = QString::fromWCharArray(title);
    info.application = processBaseName(pid);
    if (info.application.isEmpty()) {
        wchar_t cls[256] = {};
        GetClassNameW(hwnd, cls, int(std::size(cls)));
        info.application = QString::fromWCharArray(cls);
    }
    info.frameGeometry = frameRect(hwnd);
    RECT client = {};
    if (GetClientRect(hwnd, &client))
        info.clientSize = QSize(client.right - client.left, client.bottom - client.top);
    info.active = foreground == hwnd || GetAncestor(foreground, GA_ROOT) == hwnd;
    info.icon = windowIcon(hwnd);
    return info;
}

bool shellWindow(HWND hwnd)
{
    wchar_t cls[256] = {};
    GetClassNameW(hwnd, cls, int(std::size(cls)));
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") ||
           !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd") ||
           !wcscmp(cls, L"NotifyIconOverflowWindow");
}

BOOL CALLBACK enumProc(HWND hwnd, LPARAM param)
{
    auto *state = reinterpret_cast<EnumState *>(param);
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
        return TRUE;
    if (GetWindowTextLengthW(hwnd) == 0)
        return TRUE;
    if (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return TRUE;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return TRUE;

    if (shellWindow(hwnd))
        return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == state->pid)
        return TRUE;

    WindowsWindowInfo info = describeWindow(hwnd, pid, state->foreground);
    if (info.title.isEmpty() || info.frameGeometry.width() < 2 || info.frameGeometry.height() < 2)
        return TRUE;
    state->windows.append(std::move(info));
    return TRUE;
}

LRESULT CALLBACK smokeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        for (int y = 0; y < rc.bottom; ++y) {
            const int t = rc.bottom > 1 ? y * 255 / (rc.bottom - 1) : 0;
            HBRUSH brush = CreateSolidBrush(RGB(32 + t / 4, 80 + t / 5, 170 - t / 5));
            RECT line{0, y, rc.right, y + 1};
            FillRect(dc, &line, brush);
            DeleteObject(brush);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, L"UNISIC WINDOW RECORDING SMOKE", -1, &rc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

bool WindowsWindowList::isAvailable()
{
    return QGuiApplication::platformName() == QLatin1String("windows");
}

QVector<WindowsWindowInfo> WindowsWindowList::windows()
{
    if (!isAvailable())
        return {};
    EnumState state;
    state.pid = GetCurrentProcessId();
    state.foreground = GetForegroundWindow();
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&state));
    return state.windows;
}

WindowsWindowInfo WindowsWindowList::window(quintptr id)
{
    if (!id)
        return {};
    const HWND hwnd = reinterpret_cast<HWND>(id);
    if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd))
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    WindowsWindowInfo info = describeWindow(hwnd, pid, GetForegroundWindow());
    if (info.title.isEmpty() || info.frameGeometry.width() < 2 || info.frameGeometry.height() < 2)
        return {};
    return info;
}

bool WindowsWindowList::isAlive(quintptr id)
{
    return window(id).window != 0;
}

quintptr WindowsWindowList::createTestWindow()
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = smokeWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = L"UnisicWindowRecordingSmoke";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return 0;
        registered = true;
    }
    HWND hwnd = CreateWindowExW(0, L"UnisicWindowRecordingSmoke",
                                L"Unisic window recording smoke",
                                WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                240, 160, 700, 500, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    if (hwnd) {
        ShowWindow(hwnd, SW_SHOWNORMAL);
        UpdateWindow(hwnd);
    }
    return reinterpret_cast<quintptr>(hwnd);
}

void WindowsWindowList::destroyTestWindow(quintptr id)
{
    if (id)
        DestroyWindow(reinterpret_cast<HWND>(id));
}

QString WindowsWindowList::idString(quintptr id)
{
    return QStringLiteral("win:0x%1").arg(qulonglong(id), 0, 16);
}

quintptr WindowsWindowList::idFromString(const QString &id, bool *ok)
{
    const QString trimmed = id.trimmed();
    const QString prefix = QStringLiteral("win:");
    if (!trimmed.startsWith(prefix, Qt::CaseInsensitive)) {
        if (ok)
            *ok = false;
        return 0;
    }
    bool parsed = false;
    const quintptr value = trimmed.mid(prefix.size()).toULongLong(&parsed, 0);
    if (ok)
        *ok = parsed;
    return parsed ? value : 0;
}
