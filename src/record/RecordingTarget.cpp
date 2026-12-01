#include "RecordingTarget.h"

#include <QCoreApplication>
#include <QScreen>

bool RecordingTarget::isValid() const
{
    switch (source) {
    case RecordSource::Screen:
        return !screen.isNull();
    case RecordSource::Region:
        return !screen.isNull() && !region.isEmpty();
    case RecordSource::Window:
        // An empty id is valid: it means "let the platform's picker choose".
        return true;
    }
    return false;
}

QString RecordingTarget::displayName() const
{
    switch (source) {
    case RecordSource::Window:
        if (!windowLabel.isEmpty())
            return windowLabel;
        return QCoreApplication::translate("RecordingTarget", "window");
    case RecordSource::Region:
    case RecordSource::Screen:
        if (!screen.isNull() && !screen->name().isEmpty())
            return screen->name();
        return QCoreApplication::translate("RecordingTarget", "screen");
    }
    return {};
}

QSize RecordingTarget::regionLogicalSize() const
{
    if (screen.isNull() || region.isEmpty())
        return {};
    const qreal dpr = screen->devicePixelRatio() > 0 ? screen->devicePixelRatio() : 1.0;
    return QSize(qRound(region.width() / dpr), qRound(region.height() / dpr));
}
