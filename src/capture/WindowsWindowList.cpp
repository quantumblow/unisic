#include "WindowsWindowList.h"

// Non-Windows build: there is no EnumWindows, so every query is empty and the
// id helpers stay pure. The header and these helpers are shared, which is why
// the callers need no #ifdef of their own.

bool WindowsWindowList::isAvailable()
{
    return false;
}

QVector<WindowsWindowInfo> WindowsWindowList::windows()
{
    return {};
}

WindowsWindowInfo WindowsWindowList::window(quintptr)
{
    return {};
}

bool WindowsWindowList::isAlive(quintptr)
{
    return false;
}

quintptr WindowsWindowList::createTestWindow()
{
    return 0;
}

void WindowsWindowList::destroyTestWindow(quintptr) {}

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
