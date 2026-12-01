import QtQuick
import QtQuick.Controls as C
import Unisic.Kit

// A split dropdown pill: left half activates the default action (e.g. Save),
// right half opens a flyout menu with related options (e.g. Save as…, Save as GIF).
// Both share a single tonal pill background with a subtle divider between them.
Rectangle {
    id: root

    readonly property Item _overlay: C.Overlay.overlay

    property string text: ""
    property string iconName: ""
    property string tooltip: ""
    property string dropdownTooltip: ""
    // Spoken description of the primary action, for callers whose button means
    // something the label cannot carry (a disabled Window button in GIF mode).
    property string accessibleDescription: ""
    property bool compact: false
    property var actions: []
    // Visual emphasis, matching UButton. "tonal" is this pill's original look,
    // so every existing call site renders exactly as before; "filled" is for the
    // source that leads the row in the current mode.
    property string variant: "tonal"
    // Optional search field above the rows, for long dynamic lists (screens,
    // windows). Off by default: the static save menu keeps its old layout.
    property bool filterable: false
    property string filterPlaceholder: qsTr("Filter")
    // Rows matching the filter. Reset when the popup closes, so reopening can
    // never hide the default entry behind a stale needle.
    property string filterText: ""
    // Floor for the popup width and which way it prefers to open. A source
    // picker at the top of a page has room BELOW it, unlike the save menu.
    property int menuMinWidth: 0
    property bool menuOpensDown: false
    readonly property var shownActions: _filtered()
    readonly property color _fg: variant === "filled" ? Theme.textOnAccent : Theme.textPrimary
    readonly property color _hover: variant === "filled" ? Theme.alpha(Theme.textOnAccent, 0.14)
                                                         : Theme.alpha(Theme.accent, 0.12)
    readonly property color _pressed: variant === "filled" ? Theme.alpha(Theme.textOnAccent, 0.24)
                                                           : Theme.alpha(Theme.accent, 0.22)
    readonly property bool menuOpen: popup.opened

    signal clicked()
    // The list behind this popup is dynamic (screens, windows): re-query it
    // before showing, so an item that appeared since the page loaded is in it.
    signal menuAboutToOpen()

    function _filtered() {
        var needle = filterText.trim().toLowerCase()
        if (!filterable || needle === "")
            return actions
        var out = []
        for (var i = 0; i < actions.length; ++i) {
            var a = actions[i] || {}
            if (a.separatorBefore === true)
                continue
            var hay = ((a.label || "") + " " + (a.hint || "")).toLowerCase()
            if (hay.indexOf(needle) >= 0)
                out.push(a)
        }
        return out
    }

    implicitHeight: compact ? 34 : 42
    implicitWidth: leftPart.implicitWidth + 1 + rightPart.implicitWidth
    radius: height / 2
    opacity: root.enabled ? 1.0 : 0.4
    color: variant === "filled" ? Theme.accent : Theme.tertiary
    border.width: variant === "filled" ? 0 : 1
    border.color: Theme.divider

    function _openMenu(fromKeyboard) {
        if (!root.enabled)
            return
        root.menuAboutToOpen()
        popup._kb = fromKeyboard === true
        popup.open()
    }

    function _toggleMenu() {
        if (!root.enabled)
            return
        popup.opened ? popup.close() : root._openMenu(false)
    }

    function _keyOpen(e, toggle) {
        if (!UKeys.claim(e))
            return
        if (!popup.opened)
            root._openMenu(true)
        else if (toggle)
            popup._dismiss()
        else
            popup._focusFirst()
    }

    // Measure the widest label+hint row for popup width.
    TextMetrics { id: _tmLabel; font.pixelSize: Theme.fontM; font.weight: Font.DemiBold }
    TextMetrics { id: _tmHint;  font.pixelSize: Theme.fontS }
    function measureContentWidth() {
        var w = 180
        for (var i = 0; i < actions.length; ++i) {
            var a = actions[i]
            _tmLabel.text = a.label || ""
            var lw = _tmLabel.width
            var hw = 0
            if (a.hint) { _tmHint.text = a.hint; hw = _tmHint.width + 24 }
            var iconw = ((a.iconName !== undefined && a.iconName !== "")
                         || (a.iconSource !== undefined && a.iconSource !== "")) ? 27 : 0
            // A checked row carries a trailing checkmark; reserve it, or the
            // label elides exactly on the row that matters most.
            const checkw = a.checked === true ? 21 : 0
            w = Math.max(w, 10 + iconw + lw + hw + checkw + 10 + 12)
        }
        if (root.filterable)
            w = Math.max(w, 240)
        w = Math.max(w, root.menuMinWidth)
        return Math.ceil(w)
    }

    // LEFT half - primary action
    Rectangle {
        id: leftPart
        anchors.left: parent.left
        anchors.leftMargin: 1
        anchors.top: parent.top
        anchors.topMargin: 1
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        implicitWidth: leftRow.implicitWidth + (root.compact ? 24 : 32)
        topLeftRadius: Math.max(0, root.radius - 1)
        bottomLeftRadius: Math.max(0, root.radius - 1)
        topRightRadius: 0
        bottomRightRadius: 0
        color: lm.pressed && root.enabled ? root._pressed
             : lm.containsMouse && root.enabled ? root._hover
             : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.animFast } }

        Row {
            id: leftRow
            anchors.centerIn: parent
            spacing: 7
            UIcon {
                visible: root.iconName !== ""
                name: root.iconName
                size: 18
                color: root._fg
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                visible: root.text !== ""
                text: root.text
                font.pixelSize: Theme.fontM
                font.weight: Font.DemiBold
                color: root._fg
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        MouseArea {
            id: lm
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: {
                if (root.enabled)
                    root.clicked()
            }
        }

        UHoverTip {
            anchor: leftPart
            text: root.tooltip
            show: lm.containsMouse && root.tooltip !== ""
        }

        activeFocusOnTab: root.enabled
        Keys.onSpacePressed: (e) => UKeys.activate(e, function() { if (root.enabled) root.clicked() })
        Keys.onReturnPressed: (e) => UKeys.activate(e, function() { if (root.enabled) root.clicked() })
        Keys.onEnterPressed: (e) => UKeys.activate(e, function() { if (root.enabled) root.clicked() })

        Accessible.role: Accessible.Button
        Accessible.name: root.text !== "" ? root.text : root.tooltip
        Accessible.description: root.accessibleDescription
        Accessible.focusable: activeFocusOnTab
        Accessible.onPressAction: if (root.enabled) root.clicked()

        UFocusRing { inset: 1; hostRadius: root.radius }
    }

    // Divider line
    Rectangle {
        id: divider
        anchors.left: leftPart.right
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: parent.height - (root.compact ? 14 : 18)
        color: root.variant === "filled" ? Theme.alpha(Theme.textOnAccent, 0.28) : Theme.divider
    }

    // RIGHT half - dropdown menu trigger
    Rectangle {
        id: rightPart
        anchors.left: divider.right
        anchors.right: parent.right
        anchors.rightMargin: 1
        anchors.top: parent.top
        anchors.topMargin: 1
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 1
        implicitWidth: root.compact ? 28 : 34
        topRightRadius: Math.max(0, root.radius - 1)
        bottomRightRadius: Math.max(0, root.radius - 1)
        topLeftRadius: 0
        bottomLeftRadius: 0
        color: (popup.opened || (rm.containsMouse && !rm.pressed)) && root.enabled
             ? root._hover
             : (rm.pressed && root.enabled ? root._pressed : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.animFast } }

        UIcon {
            anchors.centerIn: parent
            name: "chevron-down"
            size: 14
            color: root.variant === "filled" ? root._fg
                   : popup.opened ? Theme.accent
                   : (rm.containsMouse ? Theme.textPrimary : Theme.textSecondary)
            rotation: popup.opened ? 180 : 0
            Behavior on color { ColorAnimation { duration: Theme.animFast } }
            Behavior on rotation { NumberAnimation { duration: Theme.animFast } }
        }

        MouseArea {
            id: rm
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: root._toggleMenu()
        }

        UHoverTip {
            anchor: rightPart
            text: root.dropdownTooltip !== "" ? root.dropdownTooltip : qsTr("More save options")
            show: rm.containsMouse
        }

        activeFocusOnTab: root.enabled
        Keys.onSpacePressed: (e) => root._keyOpen(e, true)
        Keys.onReturnPressed: (e) => root._keyOpen(e, true)
        Keys.onEnterPressed: (e) => root._keyOpen(e, true)
        Keys.onDownPressed: (e) => root._keyOpen(e, false)

        Accessible.role: Accessible.ButtonMenu
        Accessible.name: root.dropdownTooltip !== "" ? root.dropdownTooltip : qsTr("More save options")
        Accessible.description: root.accessibleDescription
        Accessible.focusable: activeFocusOnTab
        Accessible.onPressAction: root._toggleMenu()

        UFocusRing { inset: 1; hostRadius: root.radius }
    }

    // Click-away catcher
    Item {
        id: catcher
        parent: root._overlay
        width: parent ? parent.width : 0
        height: parent ? parent.height : 0
        visible: popup.opened && parent !== null
        z: 999
        MouseArea { anchors.fill: parent; onClicked: popup.close(); onWheel: (w) => { popup.close(); w.accepted = false } }
    }

    // Dropdown popup
    C.Popup {
        id: popup
        parent: root
        margins: UFlyout.margin
        property real measuredWidth: 180
        width: UFlyout.fitWidth(root._overlay, Math.max(root.width, measuredWidth))

        property bool flyUp: true
        readonly property real flyWant: col.implicitHeight + 12
        readonly property var flyFit: popup.visible
                                      ? UFlyout.rooms(root, root._overlay, popup.flyWant)
                                      : null
        onFlyFitChanged: popup.flyUp = UFlyout.sideNow(popup.flyUp, popup.flyFit,
                                                       popup.opened, !root.menuOpensDown)
        height: UFlyout.fitHeight(root._overlay, popup.flyWant,
                                  UFlyout.roomOn(popup.flyFit, popup.flyUp))
        y: UFlyout.offsetY(popup, root, popup.flyUp)
        z: catcher.z + 1
        padding: 6
        focus: true
        closePolicy: C.Popup.CloseOnEscape

        onAboutToShow: {
            measuredWidth = root.measureContentWidth()
            popup.flyUp = UFlyout.sideAtOpen(root, root._overlay, popup.flyWant,
                                             !root.menuOpensDown)
        }

        property bool _kb: false
        onOpened: {
            if (root.filterable) {
                filterField.forceActiveFocus()
                return
            }
            if (popup._kb)
                popup._focusFirst()
        }
        onClosed: {
            if (root.filterable) {
                root.filterText = ""
                filterField.text = ""
            }
        }
        onAboutToHide: popup._kb = false

        function _rows() {
            var out = []
            for (var i = 0; i < col.children.length; ++i) {
                var wrap = col.children[i]
                if (!wrap || wrap.objectName !== "menuRow" || !wrap.children)
                    continue
                for (var j = 0; j < wrap.children.length; ++j) {
                    var it = wrap.children[j]
                    if (it && it.activeFocusOnTab === true && it.visible === true)
                        out.push(it)
                }
            }
            return out
        }
        function _walk(from, delta) {
            const rows = popup._rows()
            if (rows.length === 0)
                return
            const i = rows.indexOf(from)
            const next = i < 0 ? (delta > 0 ? 0 : rows.length - 1)
                               : (i + delta + rows.length) % rows.length
            rows[next].forceActiveFocus(delta > 0 ? Qt.TabFocusReason : Qt.BacktabFocusReason)
            popup._reveal(rows[next])
        }
        function _focusFirst() { popup._walk(null, 1) }
        function _dismiss() {
            popup.close()
            rightPart.forceActiveFocus(Qt.OtherFocusReason)
        }

        function _reveal(item) {
            if (!item || menuFlick.contentHeight <= menuFlick.height)
                return
            let p = item
            while (p && p !== col)
                p = p.parent
            if (p !== col)
                return
            const top = item.mapToItem(col, 0, 0).y
            const bottom = top + item.height
            if (top < menuFlick.contentY)
                menuFlick.contentY = top
            else if (bottom > menuFlick.contentY + menuFlick.height)
                menuFlick.contentY = bottom - menuFlick.height
        }

        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animFast } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animFast } }

        background: Rectangle {
            radius: Theme.radiusM
            color: Theme.surfaceHi
            border.width: 1
            border.color: Theme.divider
        }

        contentItem: Flickable {
            id: menuFlick
            contentWidth: width
            contentHeight: col.implicitHeight
            clip: true
            focus: true
            Keys.onDownPressed: (e) => { if (UKeys.claim(e)) popup._walk(null, 1) }
            Keys.onUpPressed: (e) => { if (UKeys.claim(e)) popup._walk(null, -1) }
            Keys.onEscapePressed: (e) => { if (UKeys.claim(e)) popup._dismiss() }
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: col
                width: menuFlick.width
                spacing: 2
                UTextField {
                    id: filterField
                    visible: root.filterable
                    width: parent.width - 12
                    x: 6
                    placeholder: root.filterPlaceholder
                    accessibleName: root.filterPlaceholder
                    onTextChanged: root.filterText = text
                    // Down enters the list, Escape closes: the same keys the
                    // rows themselves answer, so the field is not a keyboard trap.
                    Keys.onDownPressed: (e) => { if (UKeys.claim(e)) popup._walk(null, 1) }
                    Keys.onEscapePressed: (e) => { if (UKeys.claim(e)) popup._dismiss() }
                }
                Text {
                    visible: root.filterable && root.actions.length > 0
                             && root.shownActions.length === 0
                    width: parent.width - 24
                    x: 12
                    text: qsTr("Nothing matches that filter")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontM
                    wrapMode: Text.WordWrap
                    topPadding: 6
                    bottomPadding: 8
                }
                Repeater {
                    model: root.shownActions
                    delegate: Column {
                        objectName: "menuRow"
                        width: col.width
                        spacing: 2
                        Rectangle {
                            visible: modelData.separatorBefore === true
                            x: 6; width: parent.width - 12; height: 1; color: Theme.divider
                        }
                        Rectangle {
                            id: mRow
                            width: parent.width; height: 36; radius: Theme.radiusS
                            readonly property bool _on: modelData.enabled !== false
                            opacity: _on ? 1 : 0.4
                            color: rMouse.containsMouse && _on ? Theme.tertiary : "transparent"

                            function _fire() {
                                if (!mRow._on)
                                    return
                                const byKey = mRow.activeFocus
                                popup.close()
                                if (byKey)
                                    rightPart.forceActiveFocus(Qt.OtherFocusReason)
                                modelData.trigger()
                            }
                            function _keyWalk(e, forward) {
                                if (!UKeys.claim(e))
                                    return
                                popup._walk(mRow, forward ? 1 : -1)
                            }
                            activeFocusOnTab: mRow._on
                            Keys.onSpacePressed: (e) => UKeys.activate(e, mRow._fire)
                            Keys.onReturnPressed: (e) => UKeys.activate(e, mRow._fire)
                            Keys.onEnterPressed: (e) => UKeys.activate(e, mRow._fire)
                            Keys.onDownPressed: (e) => mRow._keyWalk(e, true)
                            Keys.onUpPressed: (e) => mRow._keyWalk(e, false)
                            Keys.onEscapePressed: (e) => UKeys.activate(e, popup._dismiss)

                            Accessible.role: Accessible.MenuItem
                            Accessible.name: modelData.label || ""
                            Accessible.description: modelData.hint || ""
                            Accessible.focusable: mRow.activeFocusOnTab
                            Accessible.onPressAction: mRow._fire()

                            UFocusRing { inset: 1 }

                            // A dynamic row can carry the target's own icon (a
                            // window's HICON, as a data URL) instead of a
                            // symbolic glyph. The two share one 17 px slot so
                            // the label starts at the same x either way.
                            Item {
                                id: rowLead
                                readonly property bool hasImage: modelData.iconSource !== undefined
                                                                 && modelData.iconSource !== ""
                                readonly property bool hasGlyph: modelData.iconName !== undefined
                                                                 && modelData.iconName !== ""
                                visible: hasImage || hasGlyph
                                width: 17; height: 17
                                anchors.left: parent.left; anchors.leftMargin: 10
                                anchors.verticalCenter: parent.verticalCenter
                                Image {
                                    anchors.fill: parent
                                    source: rowLead.hasImage ? modelData.iconSource : ""
                                    visible: rowLead.hasImage
                                    sourceSize.width: 17; sourceSize.height: 17
                                    fillMode: Image.PreserveAspectFit
                                    smooth: true
                                }
                                UIcon {
                                    anchors.fill: parent
                                    visible: !rowLead.hasImage && rowLead.hasGlyph
                                    name: rowLead.hasImage ? "" : (modelData.iconName || "")
                                    size: 17; color: Theme.textPrimary
                                }
                            }
                            // Hint and checkmark in ONE right-anchored row: the
                            // two used to anchor to each other, which is an
                            // anchor loop and left both of them at zero width.
                            // Always present, never `visible: childA.visible || childB.visible`:
                            // at delegate creation those bindings have not been evaluated yet,
                            // so the Row latched hidden and no row ever showed its hint or
                            // checkmark again. Empty children make it zero-wide instead.
                            Row {
                                id: rowTrail
                                anchors.right: parent.right
                                anchors.rightMargin: 10
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 6
                                Text {
                                    id: rowHint
                                    visible: !!modelData.hint
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.hint || ""; color: Theme.textTertiary
                                    font.pixelSize: Theme.fontS
                                }
                                UIcon {
                                    id: rowCheck
                                    visible: modelData.checked === true
                                    name: "checkmark"; size: 15; color: Theme.accent
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }
                            Text {
                                text: modelData.label; color: Theme.textPrimary
                                font.pixelSize: Theme.fontM
                                elide: Text.ElideRight
                                anchors.left: rowLead.visible ? rowLead.right : parent.left
                                anchors.leftMargin: 10
                                anchors.right: rowTrail.left
                                anchors.rightMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            MouseArea {
                                id: rMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: mRow._on ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: mRow._fire()
                            }
                        }
                    }
                }
            }
        }
    }
}
