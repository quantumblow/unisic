import QtQuick
import Unisic
import Unisic.Kit

// The Record page's screen source picker: a split button. The left half starts
// the remembered screen (or the primary one), the right half lists every
// monitor with the primary first and a checkmark on the screen a plain start
// would use. Picking a row only changes the NEXT recording; the system primary
// display is never touched.
//
// Deliberately no separate dialog: this is the whole picker. A portal session
// still asks the compositor for permission and still shows its own share
// dialog on GNOME, because that dialog is the authorization, not a choice this
// app is allowed to make for the user.
USplitMenuButton {
    id: root

    property bool gifMode: false
    property string label: qsTr("Screen")

    // The screen a plain start would use right now: the remembered one when it
    // still exists, else the primary. Same rule as RecordingTargets, so the
    // tooltip cannot disagree with where the recording goes.
    readonly property string currentTarget: {
        var screens = App.recordScreens
        for (var i = 0; i < screens.length; ++i) {
            if (screens[i].current)
                return screens[i].primary ? qsTr("Primary display") : screens[i].name
        }
        return qsTr("Primary display")
    }

    // Rebuilt when App.recordScreens changes (a screen added, removed, the
    // primary switched) and again when the popup opens, because the queries are
    // cheap and a monitor plugged in mid-session must show up.
    readonly property var screenActions: _screenActions()

    text: label
    iconName: "monitor"
    // Colour-only emphasis swap, same rule as the buttons beside it: video
    // leads with the whole screen, GIF leads with a region.
    variant: gifMode ? "tonal" : "filled"
    compact: true
    tooltip: (gifMode ? qsTr("Record the whole screen to a GIF (%1)")
                      : qsTr("Record the whole screen to a video (%1)")).arg(currentTarget)
    dropdownTooltip: qsTr("Choose the screen to record")
    // Wide enough for "Primary display" plus a connector name and resolution,
    // and it opens downward: this button sits at the top of the page.
    menuMinWidth: 340
    menuOpensDown: true
    actions: screenActions
    onMenuAboutToOpen: App.refreshRecordScreens()
    onClicked: gifMode ? App.startGifFullScreen() : App.startVideoScreen()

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
}
