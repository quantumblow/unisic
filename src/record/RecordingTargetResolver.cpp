#include "RecordingTargetResolver.h"

#include "Settings.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("RecordingTargets", text);
}

} // namespace

namespace RecordingTargets {

QScreen *screenByName(const QString &name)
{
    if (name.isEmpty())
        return nullptr;
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *s : screens) {
        if (s && s->name() == name)
            return s;
    }
    return nullptr;
}

QScreen *rememberedScreen(const Settings *settings, bool *missing)
{
    if (missing)
        *missing = false;
    const QString name = settings ? settings->recordScreenName() : QString();
    if (QScreen *s = screenByName(name))
        return s;
    // A name that no longer resolves is a REAL fallback, not a default: the
    // caller says so once (the monitor was unplugged, or the name changed).
    if (missing && !name.isEmpty())
        *missing = true;
    return QGuiApplication::primaryScreen();
}

RecordingTarget screenTarget(const Settings *settings, bool *missing)
{
    RecordingTarget t;
    t.source = RecordSource::Screen;
    t.screen = rememberedScreen(settings, missing);
    return t;
}

RecordingTarget regionTarget(const QRect &regionPhysical, QScreen *screen)
{
    RecordingTarget t;
    t.source = RecordSource::Region;
    // The overlay names the screen the selection was drawn on; never re-derive
    // it from the cursor afterwards (the pointer moves during the countdown).
    t.screen = screen ? screen : rememberedScreen(nullptr);
    t.region = regionPhysical;
    return t;
}

RecordingTarget windowTarget(const Settings *settings)
{
    RecordingTarget t;
    t.source = RecordSource::Window;
    t.windowLabel = settings ? settings->recordWindowLabel() : QString();
    // No id here on purpose. The id is only meaningful inside the session that
    // enumerated it, and AppContext is what holds it; an empty id tells the
    // recorder to resolve the window with the platform's own picker.
    return t;
}

void remember(const RecordingTarget &target, Settings *settings)
{
    if (!settings)
        return;
    if (target.source == RecordSource::Window) {
        if (target.windowLabel.isEmpty())
            return;
        settings->setRecordWindowLabel(target.windowLabel);
        return;
    }
    if (target.screen.isNull() || target.screen->name().isEmpty())
        return;
    // Region and Screen remember the same thing: the monitor. The region rect
    // is per-capture and belongs to the overlay, not to a saved default.
    if (settings->recordScreenName() != target.screen->name())
        settings->setRecordScreenName(target.screen->name());
}

QString validate(const RecordingTarget &target)
{
    switch (target.source) {
    case RecordSource::Screen:
        if (target.screen.isNull())
            return tr("That screen is no longer connected - pick another one.");
        return {};
    case RecordSource::Region:
        if (target.screen.isNull())
            return tr("That screen is no longer connected - select the region again.");
        if (target.region.isEmpty())
            return tr("No region was selected.");
        return {};
    case RecordSource::Window:
        // An empty id is the interactive picker, which cannot be validated
        // before it runs; a live id is checked by the platform backend that
        // enumerated it.
        return {};
    }
    return {};
}

} // namespace RecordingTargets
