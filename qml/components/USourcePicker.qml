import QtQuick
import Unisic
import Unisic.Kit

// The Record page's source picker: a split button for one monitor or one window.
// The left half starts the remembered target (or the platform's last one), the
// right half lists the targets the app can actually name.
//
// Screens: every monitor, primary first, a checkmark on the one a plain start
// would use, picked by connector name so the choice survives a restart.
//
// Window sources: X11 enumerates through EWMH, KWin through its scripting API,
// Windows through EnumWindows, and GNOME Wayland cannot enumerate at all -
// there the list is only "Choose window...", which opens the system dialog.
// That is the protocol, not a missing feature: adding an app-side guess in
// front of it would be exactly the duplicate picker docs/dev/pipelines.md
// rules out.
USplitMenuButton {
    id: root

    // 0 = screen, 1 = window.
    property int kind: 0
    property bool gifMode: false
    property string label: ""

    readonly property bool windowMode: kind === 1

    // The target a plain start would use right now, named for the tooltip. Same
    // rule as RecordingTargets, so the tooltip cannot disagree with the action.
    readonly property string currentScreenTarget: {
        var screens = App.recordScreens
        for (var i = 0; i < screens.length; ++i) {
            if (screens[i].current)
                return screens[i].primary ? qsTr("Primary display") : screens[i].name
        }
        return qsTr("Primary display")
    }
    readonly property string currentWindowTarget: {
        var windows = App.recordWindows
        if (App.recordWindowId !== "") {
            for (var i = 0; i < windows.length; ++i) {
                if (windows[i].id === App.recordWindowId)
                    return windows[i].label !== "" ? windows[i].label : qsTr("Untitled window")
            }
        }
        if (App.settings.recordWindowLabel !== "")
            return App.settings.recordWindowLabel
        return qsTr("the last window")
    }

    // Rebuilt when the underlying list changes, and again when the popup opens:
    // the queries are cheap enough that a monitor plugged in or a window opened
    // mid-session must show up.
    readonly property var screenActions: _screenActions()
    readonly property var windowActions: _windowActions()

    text: windowMode ? qsTr("Window") : (label !== "" ? label : qsTr("Screen"))
    iconName: windowMode ? "window" : "monitor"
    // Colour-only emphasis swap, same rule as the buttons beside it: video
    // leads with the whole screen, GIF leads with a region.
    variant: gifMode ? "tonal" : "filled"
    compact: true
    filterable: windowMode
    filterPlaceholder: qsTr("Filter windows")
    menuMinWidth: windowMode ? 320 : 340
    menuOpensDown: true
    // On GNOME Wayland the list is empty by protocol, not by failure: say so
    // instead of naming a target the app is not allowed to know.
    readonly property bool windowListUnavailable: windowMode && App.capWindowPicker
                                                  && App.recordWindows.length === 0
    tooltip: windowMode
             ? (gifMode ? qsTr("Unavailable: GIF has no single-window source")
                        : windowListUnavailable
                          ? qsTr("This desktop does not let apps list windows - choose one in the system dialog")
                          : qsTr("Record a window again (%1)").arg(currentWindowTarget))
             : (gifMode ? qsTr("Record the whole screen to a GIF (%1)").arg(currentScreenTarget)
                        : qsTr("Record the whole screen to a video (%1)").arg(currentScreenTarget))
    dropdownTooltip: windowMode ? qsTr("Choose the window to record")
                                : qsTr("Choose the screen to record")
    accessibleDescription: windowMode
                           ? (gifMode ? qsTr("Unavailable: GIF has no single-window source")
                                      : windowListUnavailable
                                        ? qsTr("Choose a single window to record in the system dialog")
                                        : qsTr("Record a single window to a video"))
                           : (gifMode ? qsTr("Record a whole screen to a GIF")
                                      : qsTr("Record a whole screen to a video"))
    actions: windowMode ? windowActions : screenActions
    onMenuAboutToOpen: windowMode ? App.refreshRecordWindows() : App.refreshRecordScreens()
    onClicked: {
        if (windowMode)
            App.startVideoWindow()
        else if (gifMode)
            App.startGifFullScreen()
        else
            App.startVideoScreen()
    }

    function _resolution(s) {
        return s.width + "x" + s.height + "  " + s.scalePercent + "%"
    }

    function _screenActions() {
        var out = []
        var screens = App.recordScreens
        for (var i = 0; i < screens.length; ++i) {
            var s = screens[i]
            out.push({
                label: s.primary ? qsTr("Primary display") : s.name,
                // The primary row still names its connector: "Primary display"
                // alone would not say which monitor that is on a 3-head desk.
                hint: s.primary ? (s.name + "   " + _resolution(s)) : _resolution(s),
                iconName: s.primary ? "monitor" : "",
                checked: s.current,
                // Bound per row: the loop variable would otherwise be the last
                // screen by the time the menu is clicked.
                trigger: (function(name) {
                    return function() {
                        gifMode ? App.startGifScreenOn(name) : App.startVideoScreenOn(name)
                    }
                })(s.name)
            })
        }
        return out
    }

    function _windowActions() {
        var out = []
        if (App.capRecordWindowSource) {
            var windows = App.recordWindows
            for (var i = 0; i < windows.length; ++i) {
                var w = windows[i]
                out.push({
                    label: w.label !== "" ? w.label : qsTr("Untitled window"),
                    hint: (w.application !== "" ? w.application + "   " : "")
                          + w.width + "x" + w.height,
                    iconName: "window",
                    iconSource: w.iconSource || "",
                    checked: App.recordWindowId !== "" && w.id === App.recordWindowId,
                    trigger: (function(id, name) {
                        return function() { App.startVideoWindowOn(id, name) }
                    })(w.id, w.label)
                })
            }
        }
        // Last, and on GNOME Wayland the ONLY entry: that desktop does not let
        // an app list other windows, so its system dialog is the picker. On X11
        // there is no system picker at all (the list above is complete), so the
        // row is not offered there - it would open a portal that is not running.
        if (App.capWindowPicker) {
            out.push({
                label: qsTr("Choose window..."),
                hint: App.recordWindows.length === 0 ? qsTr("Opens the system dialog") : "",
                iconName: "window",
                separatorBefore: out.length > 0,
                trigger: function() { App.startVideoWindowPicker() }
            })
        }
        return out
    }
}
