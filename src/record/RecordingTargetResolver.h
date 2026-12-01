#pragma once
#include "RecordingTarget.h"

class Settings;

// Resolving ONE recording target, for every entry point there is: the Record
// page, the tray menu, the global hotkeys, the CLI smoke and instant replay.
// Keeping it in one place is the whole point - the recorder used to be handed a
// QScreen by whichever caller remembered, and the result was a UI that said one
// monitor while a hotkey recorded another.
//
// The rules, in order:
//   1. An explicit choice the user made and that still exists.
//   2. Otherwise the default: the primary monitor, and for a window the
//      interactive picker (there is no "the" window without one).
//   3. Otherwise an actionable error naming what is gone, never a silent
//      fallback that records something else than what the UI showed.
namespace RecordingTargets {

// One screen by its connector name, or null. The name is what Settings stores
// and what QML hands back; a QScreen pointer is never persisted.
QScreen *screenByName(const QString &name);

// The remembered screen, or the primary when there is none. `missing` reports
// that a remembered name no longer matched, so the caller can say so once
// instead of silently recording a different monitor.
QScreen *rememberedScreen(const Settings *settings, bool *missing = nullptr);

// A whole-monitor target. Screen/Region/Window all honor the remembered screen;
// a window follows the monitor it was last seen on when that is still known.
RecordingTarget screenTarget(const Settings *settings, bool *missing = nullptr);

// A region drawn on `screen` by the overlay (physical pixels, screen-local).
RecordingTarget regionTarget(const QRect &regionPhysical, QScreen *screen);

// A single window: the remembered one when the caller supplied a still-live id
// (see AppContext, which keeps the id for the session); otherwise an empty id,
// which the recorder reads as "resolve it with the platform's own picker".
RecordingTarget windowTarget(const Settings *settings);

// Persist the part of a choice that survives a restart: the screen by NAME
// (connector names are stable, indices and pointers are not) and the window by
// LABEL only. Never an id: X11 window ids and KWin uuids are session-scoped.
void remember(const RecordingTarget &target, Settings *settings);

// Empty when the target can start, otherwise one sentence naming what is gone
// and what the user can do about it.
QString validate(const RecordingTarget &target);

} // namespace RecordingTargets
