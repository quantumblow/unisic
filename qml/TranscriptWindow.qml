import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls
import Unisic
import Unisic.Kit
import "components"

// The transcript viewer and the one place a transcription job reports what it
// is doing. It is a view over App.transcription (the job lives there), so
// closing this window does NOT cancel a running decode: the History action
// reopens it, and Cancel is the explicit way out.
//
// States come straight from the controller: idle, probing, choose (several
// audio tracks), working, done, failed, nomodel, noaudio, nospeech, cancelled.
Window {
    id: transcriptWindow
    width: Math.min(1060, Math.floor(Screen.width * 0.82))
    height: Math.min(760, Math.floor(Screen.height * 0.84))
    minimumWidth: 620
    minimumHeight: 460
    visible: App.transcription.viewerOpen
    title: qsTr("Transcript")
    color: Theme.background
    flags: App.settings.useSystemDecoration ? Qt.Window : (Qt.Window | Qt.FramelessWindowHint)
    readonly property int chromeTop: App.settings.useSystemDecoration ? 0 : 38
    readonly property var tx: App.transcription
    readonly property bool busy: tx.state === "working" || tx.state === "probing"
    // Target presets: the current Settings target first, then the shared list
    // in qml/LanguagePresets.qml, deduplicated. The text field stays free-form
    // for anything else. The values are the names the prompt sends, the same
    // ones Settings stores.
    readonly property var translationPresetList: {
        var list = []
        function add(value) {
            if (value !== "" && list.indexOf(value) < 0)
                list.push(value)
        }
        add(App.settings.translationTarget)
        var presets = LanguagePresets.translationTargets
        for (var i = 0; i < presets.length; ++i)
            add(presets[i])
        return list
    }

    function stemOf(name) {
        var dot = name.lastIndexOf(".");
        return dot > 0 ? name.substring(0, dot) : name;
    }
    // The source language the translate job will use: the selected track's
    // detected language when one is filtered, the document's otherwise.
    function sourceLanguageName() {
        if (tx.trackFilter !== "") {
            for (var i = 0; i < tx.tracks.length; ++i) {
                var track = tx.tracks[i]
                if (track.id === tx.trackFilter && track.languageName !== undefined
                    && track.languageName !== "")
                    return track.languageName
            }
        }
        return tx.languageName
    }
    // The language name of the translation the window would offer, so the
    // export menu can put it beside "Open the bilingual SRT". It reads the same
    // preferred sidecar the burn dialog uses, and reading translationChoices
    // here is also what re-evaluates that menu when a translation appears.
    function translationTargetName() {
        const path = tx.defaultTranslationPath
        const choices = tx.translationChoices
        for (let i = 0; i < choices.length; ++i) {
            if (choices[i].path === path)
                return choices[i].target
        }
        return ""
    }
    function stateSummary() {
        if (tx.state === "done") {
            var parts = [tx.modelName];
            if (tx.languageName !== "")
                parts.push(tx.languageName);
            parts.push(qsTr("%1 segments").arg(tx.totalSegmentCount));
            return parts.join(", ");
        }
        if (tx.state === "consent")
            return qsTr("Waiting for upload permission");
        if (tx.state === "remoteconfig")
            return qsTr("Remote transcription is not configured");
        if (tx.state === "working")
            return tx.progressText;
        if (tx.state === "probing")
            return qsTr("Reading the audio tracks");
        if (tx.state === "choose")
            return qsTr("%1 audio tracks").arg(tx.trackChoices.length);
        if (tx.state === "nomodel")
            return qsTr("Model download needed");
        if (tx.state === "noaudio")
            return qsTr("No audio");
        if (tx.state === "nospeech")
            return qsTr("No speech detected");
        if (tx.state === "cancelled")
            return qsTr("Cancelled");
        if (tx.state === "failed")
            return qsTr("Failed");
        return qsTr("Choose a recording in History and press Transcribe");
    }

    onVisibleChanged: {
        if (visible) {
            raise();
            requestActivate();
            segmentList.forceActiveFocus();
        }
    }
    onClosing: App.transcription.closeViewer()

    Shortcut {
        sequence: "Esc"
        onActivated: transcriptWindow.close()
    }
    Shortcut {
        sequence: "Ctrl+C"
        onActivated: App.transcription.copyPlainText()
    }

    // ---------- custom title bar (frameless decoration) ----------
    Rectangle {
        id: titleBar
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: transcriptWindow.chromeTop
        visible: !App.settings.useSystemDecoration
        z: 20
        gradient: Gradient {
            GradientStop {
                position: 0.0
                color: Qt.lighter(Theme.primary, 1.12)
            }
            GradientStop {
                position: 1.0
                color: Theme.primary
            }
        }
        MouseArea {
            anchors.fill: parent
            property real pressX: 0
            property real pressY: 0
            property bool moving: false
            onPressed: m => {
                pressX = m.x;
                pressY = m.y;
                moving = false;
            }
            onPositionChanged: m => {
                if (!moving && (Math.abs(m.x - pressX) > 6 || Math.abs(m.y - pressY) > 6)) {
                    moving = true;
                    transcriptWindow.startSystemMove();
                }
            }
            onDoubleClicked: transcriptWindow.visibility === Window.Maximized ? transcriptWindow.showNormal() : transcriptWindow.showMaximized()
        }
        Text {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingL
            anchors.verticalCenter: parent.verticalCenter
            text: transcriptWindow.title
            color: Theme.textPrimary
            font.pixelSize: Theme.fontM
            font.weight: Font.DemiBold
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            UIconButton {
                iconName: "minus"
                iconSize: 14
                width: 30
                height: 30
                tooltip: qsTr("Minimize")
                onClicked: transcriptWindow.showMinimized()
            }
            UIconButton {
                iconName: "window"
                iconSize: 13
                width: 30
                height: 30
                tooltip: qsTr("Maximize")
                onClicked: transcriptWindow.visibility === Window.Maximized ? transcriptWindow.showNormal() : transcriptWindow.showMaximized()
            }
            UIconButton {
                iconName: "close"
                iconSize: 14
                width: 30
                height: 30
                tooltip: qsTr("Close")
                onClicked: transcriptWindow.close()
            }
        }
    }

    UCard {
        anchors.fill: parent
        anchors.margins: Theme.spacingL
        anchors.topMargin: Theme.spacingL + transcriptWindow.chromeTop

        Column {
            id: contentLayout
            anchors.fill: parent
            spacing: Theme.spacingM

            // ---------- file identity + actions ----------
            RowLayout {
                width: parent.width
                spacing: Theme.spacingM
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        Layout.fillWidth: true
                        text: transcriptWindow.tx.fileName !== "" ? transcriptWindow.tx.fileName : qsTr("Transcript")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontL
                        font.weight: Font.DemiBold
                        elide: Text.ElideMiddle
                    }
                    Text {
                        Layout.fillWidth: true
                        text: transcriptWindow.stateSummary()
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontS
                        elide: Text.ElideRight
                    }
                }
                UButton {
                    compact: true
                    variant: "tonal"
                    iconName: "content-copy"
                    text: qsTr("Copy")
                    enabled: transcriptWindow.tx.canExport
                    accessibleDescription: qsTr("Copy the transcript as shown, including the translation when one is visible")
                    onClicked: transcriptWindow.tx.copyPlainText()
                }
                UButton {
                    compact: true
                    variant: "tonal"
                    iconName: "text-background"
                    text: qsTr("Burn in")
                    enabled: transcriptWindow.tx.canExport && transcriptWindow.tx.segmentCount > 0
                             && App.subtitleBurner.supported && !App.subtitleBurner.working
                    accessibleDescription: qsTr("Save a copy of the video with the subtitles drawn into the picture")
                    onClicked: burnDialog.openFor()
                }
                UButton {
                    compact: true
                    variant: "tonal"
                    iconName: "translate"
                    text: qsTr("Translate")
                    enabled: transcriptWindow.tx.canExport && transcriptWindow.tx.segmentCount > 0
                             && !App.transcriptTranslator.working
                             && App.transcriptTranslator.privacyHost === ""
                    accessibleDescription: qsTr("Translate the transcript into another language and save bilingual subtitles")
                    onClicked: translateDialog.openFor()
                }
                UMenuButton {
                    iconName: "document-save"
                    text: qsTr("Export")
                    enabled: transcriptWindow.tx.canExport
                    actions: [
                        {
                            label: qsTr("SRT subtitles"),
                            iconName: "document-save",
                            trigger: function () {
                                transcriptWindow.tx.exportTranscript("srt");
                            }
                        },
                        {
                            label: qsTr("WebVTT subtitles"),
                            iconName: "document-save",
                            trigger: function () {
                                transcriptWindow.tx.exportTranscript("vtt");
                            }
                        },
                        {
                            label: qsTr("Plain text"),
                            iconName: "document-save",
                            trigger: function () {
                                transcriptWindow.tx.exportTranscript("txt");
                            }
                        },
                        // BL4: the portable files a translation already wrote.
                        // They stay listed and disable, so a translation
                        // appearing never pushes the entries below them.
                        // Translated = one line per cue (the target language
                        // alone); bilingual = the source line above it.
                        {
                            label: qsTr("Open the translated SRT"),
                            hint: transcriptWindow.translationTargetName(),
                            iconName: "document-open",
                            separatorBefore: true,
                            enabled: transcriptWindow.tx.translatedSubtitlePath("srt") !== "",
                            trigger: function () {
                                App.openFile(transcriptWindow.tx.translatedSubtitlePath("srt"));
                            }
                        },
                        {
                            label: qsTr("Open the translated WebVTT"),
                            iconName: "document-open",
                            enabled: transcriptWindow.tx.translatedSubtitlePath("vtt") !== "",
                            trigger: function () {
                                App.openFile(transcriptWindow.tx.translatedSubtitlePath("vtt"));
                            }
                        },
                        {
                            label: qsTr("Open the bilingual SRT"),
                            hint: transcriptWindow.translationTargetName(),
                            iconName: "document-open",
                            separatorBefore: true,
                            enabled: transcriptWindow.tx.bilingualSubtitlePath("srt") !== "",
                            trigger: function () {
                                App.openFile(transcriptWindow.tx.bilingualSubtitlePath("srt"));
                            }
                        },
                        {
                            label: qsTr("Open the bilingual WebVTT"),
                            iconName: "document-open",
                            enabled: transcriptWindow.tx.bilingualSubtitlePath("vtt") !== "",
                            trigger: function () {
                                App.openFile(transcriptWindow.tx.bilingualSubtitlePath("vtt"));
                            }
                        },
                        {
                            label: qsTr("Open the SRT file"),
                            iconName: "document-open",
                            separatorBefore: true,
                            trigger: function () {
                                App.openFile(App.subtitleBurner.subtitlePath(transcriptWindow.tx.filePath));
                            }
                        }
                    ]
                }
            }

            // The one honest answer on a build whose ffmpeg has no libass:
            // say so instead of offering a button that cannot work, and point
            // at the export that plays beside any video.
            Text {
                width: parent.width
                visible: transcriptWindow.tx.canExport && !App.subtitleBurner.supported
                // Conditional, because a binding evaluates its text even when
                // the item is invisible: reading unavailableReason probes the
                // ffmpeg, and the transcript window is constructed at startup.
                // With no transcript loaded this stays "" and nothing runs.
                text: transcriptWindow.tx.canExport && !App.subtitleBurner.supported
                      ? App.subtitleBurner.unavailableReason : ""
                color: Theme.textTertiary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }

            // ---------- burn-in job (B5) ----------
            ColumnLayout {
                width: parent.width
                visible: App.subtitleBurner.working
                         || ((App.subtitleBurner.state === "failed"
                              || App.subtitleBurner.state === "done")
                             && App.subtitleBurner.sourcePath === transcriptWindow.tx.filePath)
                spacing: Theme.spacingS
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 6
                    height: 6
                    visible: App.subtitleBurner.working
                    radius: 3
                    color: Theme.surfaceHi
                    Rectangle {
                        width: parent.width * Math.max(0, App.subtitleBurner.progress)
                        height: parent.height
                        radius: 3
                        color: Theme.accent
                        Behavior on width {
                            NumberAnimation {
                                duration: Theme.animFast
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingM
                    Text {
                        Layout.fillWidth: true
                        text: App.subtitleBurner.state === "failed" ? App.subtitleBurner.error
                                                                     : App.subtitleBurner.statusText
                        color: App.subtitleBurner.state === "failed" ? Theme.danger : Theme.textSecondary
                        font.pixelSize: Theme.fontS
                        wrapMode: Text.WordWrap
                    }
                    Text {
                        visible: App.subtitleBurner.working && App.subtitleBurner.progress > 0
                        text: Math.round(App.subtitleBurner.progress * 100) + "%"
                        color: Theme.textTertiary
                        font.pixelSize: Theme.fontS
                    }
                    UButton {
                        visible: App.subtitleBurner.working
                        compact: true
                        variant: "tonal"
                        text: qsTr("Cancel")
                        onClicked: App.subtitleBurner.cancel()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: App.subtitleBurner.working
                    text: qsTr("The original recording is not modified; the copy is saved beside it.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
            }

            // ---------- progress ----------
            ColumnLayout {
                width: parent.width
                visible: transcriptWindow.busy
                spacing: Theme.spacingS
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 6
                    height: 6
                    radius: 3
                    color: Theme.surfaceHi
                    Rectangle {
                        width: transcriptWindow.tx.state === "probing" ? parent.width * 0.15 : parent.width * Math.max(0, transcriptWindow.tx.progress)
                        height: parent.height
                        radius: 3
                        color: Theme.accent
                        Behavior on width {
                            NumberAnimation {
                                duration: Theme.animFast
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingM
                    Text {
                        Layout.fillWidth: true
                        text: transcriptWindow.tx.progressText
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontS
                        wrapMode: Text.WordWrap
                    }
                    UButton {
                        compact: true
                        variant: "tonal"
                        text: qsTr("Cancel")
                        onClicked: transcriptWindow.tx.cancel()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: transcriptWindow.tx.state === "working"
                    text: qsTr("You can close this window; the transcription keeps running in the background.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
            }

            // ---------- upload consent (remote, non-local host) ----------
            ColumnLayout {
                width: parent.width
                visible: transcriptWindow.tx.state === "consent"
                spacing: Theme.spacingS
                Rectangle {
                    width: parent.width
                    implicitHeight: consentText.implicitHeight + 2 * Theme.spacingM
                    radius: Theme.radiusM
                    color: Theme.alpha(Theme.accent, 0.12)
                    border.width: 1
                    border.color: Theme.alpha(Theme.accent, 0.45)
                    Text {
                        id: consentText
                        anchors.fill: parent
                        anchors.margins: Theme.spacingM
                        text: qsTr("Send the audio of the selected tracks to %1?").arg(transcriptWindow.tx.consentHost)
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontM
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                    }
                }
                Text {
                    width: parent.width
                    text: qsTr("Only the extracted audio is uploaded, never the recording file or its name. The permission is remembered for this host; change the endpoint to be asked again.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    width: parent.width
                    spacing: Theme.spacingM
                    UButton {
                        text: qsTr("Upload and transcribe")
                        iconName: "upload-cloud"
                        onClicked: transcriptWindow.tx.confirmUpload()
                    }
                    UButton {
                        variant: "ghost"
                        text: qsTr("Cancel")
                        onClicked: transcriptWindow.tx.cancelUpload()
                    }
                }
            }

            // ---------- track picker ----------
            ColumnLayout {
                width: parent.width
                visible: transcriptWindow.tx.state === "choose"
                spacing: Theme.spacingS
                Text {
                    Layout.fillWidth: true
                    text: qsTr("This recording has several audio tracks. Choose which ones to transcribe: separate tracks are transcribed on their own and labelled, and the mix is never included because it repeats them.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: transcriptWindow.tx.trackChoices
                    delegate: Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        radius: Theme.radiusM
                        color: Theme.surface
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingM
                            anchors.rightMargin: Theme.spacingS
                            spacing: Theme.spacingM
                            Text {
                                Layout.fillWidth: true
                                text: modelData.title + (modelData.durationText !== "" ? " · " + modelData.durationText : "")
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontS
                                elide: Text.ElideRight
                            }
                            USwitch {
                                checked: modelData.enabled
                                enabled: !transcriptWindow.tx.working
                                onToggled: checked => transcriptWindow.tx.setTrackEnabled(modelData.index, checked)
                                Accessible.name: qsTr("Transcribe %1").arg(modelData.title)
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingM
                    UButton {
                        text: qsTr("Transcribe")
                        iconName: "text-outline"
                        enabled: transcriptWindow.tx.trackChoices.some(function (t) {
                            return t.enabled;
                        })
                        onClicked: transcriptWindow.tx.transcribeSelected()
                    }
                    UButton {
                        variant: "ghost"
                        text: qsTr("Cancel")
                        onClicked: transcriptWindow.tx.cancel()
                    }
                }
            }

            // ---------- missing model / failure / empty states ----------
            ColumnLayout {
                width: parent.width
                visible: transcriptWindow.tx.state === "nomodel" || transcriptWindow.tx.state === "remoteconfig" || transcriptWindow.tx.state === "failed" || transcriptWindow.tx.state === "noaudio" || transcriptWindow.tx.state === "nospeech" || transcriptWindow.tx.state === "cancelled"
                spacing: Theme.spacingS
                Text {
                    Layout.fillWidth: true
                    text: transcriptWindow.tx.error
                    color: transcriptWindow.tx.state === "cancelled" ? Theme.textSecondary : Theme.danger
                    font.pixelSize: Theme.fontM
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    visible: transcriptWindow.tx.state === "nomodel"
                    text: qsTr("Transcription runs on this computer and nothing is uploaded. The model is a one-time download (%1) into your data folder; the recording itself is not touched.").arg(transcriptWindow.tx.modelSizeText)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingM
                    UButton {
                        visible: transcriptWindow.tx.state === "nomodel"
                        variant: "filled"
                        iconName: "folder-cloud"
                        enabled: !transcriptWindow.tx.downloadingModel
                        text: transcriptWindow.tx.downloadingModel ? qsTr("Downloading… %1%").arg(Math.round(transcriptWindow.tx.modelProgress * 100)) : qsTr("Download the model (%1)").arg(transcriptWindow.tx.modelSizeText)
                        onClicked: transcriptWindow.tx.downloadModel()
                    }
                    UButton {
                        visible: transcriptWindow.tx.state === "nomodel" && transcriptWindow.tx.downloadingModel
                        variant: "tonal"
                        text: qsTr("Cancel download")
                        onClicked: App.whisperModels.cancelDownload()
                    }
                    UButton {
                        visible: transcriptWindow.tx.state !== "nomodel"
                        variant: "tonal"
                        iconName: "play"
                        text: qsTr("Try again")
                        onClicked: transcriptWindow.tx.retry()
                    }
                }
                // Manual fallback when neither host can be reached from here
                // (a blocked network, an offline machine, a browser that has a
                // proxy this app does not). The file name and folder are exact.
                Text {
                    Layout.fillWidth: true
                    visible: transcriptWindow.tx.state === "nomodel"
                    text: qsTr("If the download does not work here, save %1 yourself and put it in the model folder.").arg(App.whisperModels.selectedFile)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: transcriptWindow.tx.state === "nomodel"
                    spacing: Theme.spacingM
                    UButton {
                        compact: true
                        variant: "tonal"
                        iconName: "globe"
                        text: qsTr("Open the download page")
                        onClicked: App.whisperModels.openDownloadPage(App.whisperModels.tier)
                    }
                    UButton {
                        compact: true
                        variant: "tonal"
                        iconName: "globe"
                        text: qsTr("Open the mirror page")
                        onClicked: App.whisperModels.openMirrorPage()
                    }
                    UButton {
                        compact: true
                        variant: "tonal"
                        iconName: "folder-open"
                        text: qsTr("Open the model folder")
                        onClicked: App.whisperModels.openFolder()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: transcriptWindow.tx.state === "nomodel"
                    text: App.whisperModels.folder
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontS
                    elide: Text.ElideMiddle
                }
            }

            // ---------- idle hint ----------
            Text {
                width: parent.width
                visible: transcriptWindow.tx.state === "idle"
                text: qsTr("Open History and press Transcribe on a recording to turn its speech into text. The result is saved next to the recording as SRT, WebVTT and plain text.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontM
                wrapMode: Text.WordWrap
            }

            // ---------- per-track filter ----------
            Flow {
                width: parent.width
                height: implicitHeight
                visible: transcriptWindow.tx.canExport && transcriptWindow.tx.tracks.length > 1
                spacing: Theme.spacingS
                UFilterChip {
                    text: qsTr("All tracks")
                    checked: transcriptWindow.tx.trackFilter === ""
                    onClicked: transcriptWindow.tx.trackFilter = ""
                }
                Repeater {
                    model: transcriptWindow.tx.tracks
                    delegate: UFilterChip {
                        //: Filter chip for one recording track; appended note when it produced no text.
                        text: modelData.silent ? qsTr("%1 (no speech)").arg(modelData.title) : modelData.title
                        checked: transcriptWindow.tx.trackFilter === modelData.id
                        onClicked: transcriptWindow.tx.trackFilter = modelData.id
                    }
                }
            }

            // ---------- source / translation / both (BL2) ----------
            // The row is always present while a transcript is loaded: a
            // control that does not apply stays and disables, so a translation
            // appearing never slides the list under the pointer. Picking a
            // language switches to Both; the three chips choose the shape.
            // A plain Row, not a RowLayout: UFilterChip sets `width` from its
            // content, and a layout would size it from an implicit width of 0.
            // Every child is 40 high so the chips, the label and the combo
            // share one centre line; the chips sit in Items that carry their
            // content width.
            Row {
                width: parent.width
                height: visible ? 40 : 0
                visible: transcriptWindow.tx.canExport
                spacing: Theme.spacingS
                Text {
                    width: implicitWidth
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Show")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                Item {
                    width: originalChip.width
                    height: 40
                    UFilterChip {
                        id: originalChip
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Original")
                        checked: transcriptWindow.tx.showMode === "source"
                        onClicked: transcriptWindow.tx.setShowMode("source")
                        accessibleDescription: qsTr("Show only the original transcript")
                    }
                }
                Item {
                    width: translationChip.width
                    height: 40
                    UFilterChip {
                        id: translationChip
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Translation")
                        checked: transcriptWindow.tx.showMode === "translation"
                        enabled: transcriptWindow.tx.translationChoices.length > 0
                        onClicked: transcriptWindow.tx.setShowMode("translation")
                        accessibleDescription: qsTr("Show only the translation; a line without one stays in the original")
                    }
                }
                Item {
                    width: bothChip.width
                    height: 40
                    UFilterChip {
                        id: bothChip
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Both")
                        checked: transcriptWindow.tx.showMode === "both"
                        enabled: transcriptWindow.tx.translationChoices.length > 0
                        onClicked: transcriptWindow.tx.setShowMode("both")
                        accessibleDescription: qsTr("Show the original and the translation together")
                    }
                }
                Item {
                    width: 220
                    height: 40
                    UComboBox {
                        width: parent.width
                        height: 40
                        accessibleName: qsTr("Translation language")
                        enabled: transcriptWindow.tx.translationChoices.length > 0
                        model: {
                            var list = [qsTr("Original only")]
                            var choices = transcriptWindow.tx.translationChoices
                            for (var i = 0; i < choices.length; ++i) {
                                var label = choices[i].target
                                if (choices[i].track !== "")
                                    label += " (" + choices[i].track + ")"
                                list.push(label)
                            }
                            return list
                        }
                        currentIndex: {
                            var path = transcriptWindow.tx.selectedTranslationPath
                            if (path === "")
                                return 0
                            var choices = transcriptWindow.tx.translationChoices
                            for (var i = 0; i < choices.length; ++i) {
                                if (choices[i].path === path)
                                    return i + 1
                            }
                            return 0
                        }
                        onActivated: (i) => {
                            var choices = transcriptWindow.tx.translationChoices
                            if (i === 0) {
                                transcriptWindow.tx.selectTranslation("")
                            } else if (i - 1 < choices.length) {
                                transcriptWindow.tx.selectTranslation(choices[i - 1].path)
                            }
                        }
                    }
                }
            }

            // Why a line is missing its translation, or which file is broken.
            // The BL1 dialog still owns the 1-based failed ranges; this is the
            // viewer's shorter version of the same fact.
            Text {
                width: parent.width
                visible: transcriptWindow.tx.canExport
                         && transcriptWindow.tx.translationNotice !== ""
                text: transcriptWindow.tx.translationNotice
                color: Theme.textTertiary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }

            // ---------- segments ----------
            Item {
                width: parent.width
                height: Math.max(0, contentLayout.height - y - (transcriptFooter.visible ? transcriptFooter.height + contentLayout.spacing : 0))
                visible: transcriptWindow.tx.canExport

                ListView {
                    id: segmentList
                    anchors.fill: parent
                    clip: true
                    model: transcriptWindow.tx.segments
                    boundsBehavior: Flickable.StopAtBounds
                    spacing: Theme.spacingXS
                    activeFocusOnTab: true
                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Transcript segments")
                    Accessible.description: qsTr("Arrow keys move, Ctrl+C copies the current view, Escape closes")
                    MiddleScroll {
                        flickable: segmentList
                    }

                    delegate: Rectangle {
                        width: segmentList.width
                        height: Math.max(34, textColumn.implicitHeight + Theme.spacingM)
                        radius: Theme.radiusM
                        color: rowHover.hovered ? Theme.surfaceHi : "transparent"

                        HoverHandler {
                            id: rowHover
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingS
                            anchors.rightMargin: 4
                            spacing: Theme.spacingM

                            Text {
                                Layout.preferredWidth: 66
                                text: modelData.time
                                color: Theme.textTertiary
                                font.pixelSize: Theme.fontS
                                font.family: "monospace"
                                verticalAlignment: Text.AlignTop
                            }
                            Rectangle {
                                visible: modelData.track !== ""
                                Layout.preferredHeight: 20
                                Layout.preferredWidth: trackLabel.implicitWidth + 14
                                radius: 10
                                color: Theme.tertiary
                                Text {
                                    id: trackLabel
                                    anchors.centerIn: parent
                                    text: modelData.track
                                    color: Theme.textPrimary
                                    font.pixelSize: Theme.fontS - 1
                                    elide: Text.ElideRight
                                }
                            }
                            ColumnLayout {
                                id: textColumn
                                Layout.fillWidth: true
                                spacing: 2
                                // One Text per displayed line: the controller
                                // has already applied the mode and the Settings
                                // order, so the delegate never re-decides.
                                Repeater {
                                    model: modelData.lines
                                    delegate: Text {
                                        Layout.fillWidth: true
                                        text: modelData.text
                                        color: modelData.translation ? Theme.accent
                                                                     : Theme.textPrimary
                                        font.pixelSize: Theme.fontM
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }
                            UIconButton {
                                activeFocusOnTab: false
                                iconName: "content-copy"
                                iconSize: 14
                                width: 28
                                height: 28
                                tooltip: qsTr("Copy this line")
                                Accessible.name: qsTr("Copy this line")
                                onClicked: transcriptWindow.tx.copySegment(index)
                            }
                        }
                    }
                }

                Text {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Theme.spacingXL
                    visible: segmentList.count === 0
                    text: transcriptWindow.tx.trackFilter !== "" ? qsTr("No speech was detected on this track.") : qsTr("No speech was detected.")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontM
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
            }

            // ---------- footer ----------
            RowLayout {
                id: transcriptFooter
                width: parent.width
                visible: transcriptWindow.tx.canExport
                spacing: Theme.spacingM
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Saved next to the recording: %1, %2 and %3").arg(transcriptWindow.stemOf(transcriptWindow.tx.fileName) + ".srt").arg(transcriptWindow.stemOf(transcriptWindow.tx.fileName) + ".vtt").arg(transcriptWindow.stemOf(transcriptWindow.tx.fileName) + ".txt")
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontS
                    elide: Text.ElideMiddle
                }
                Text {
                    visible: transcriptWindow.tx.uploadedAudioText !== ""
                    text: qsTr("Uploaded %1 of audio").arg(transcriptWindow.tx.uploadedAudioText)
                    color: Theme.textTertiary
                    font.pixelSize: Theme.fontS
                }
                Text {
                    text: transcriptWindow.tx.statusText
                    color: transcriptWindow.tx.statusIsError ? Theme.danger : Theme.accent
                    font.pixelSize: Theme.fontS
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    Layout.maximumWidth: 260
                }
            }
        }
    }

    // The burn dialog: size and bottom margin are edited with a live frame
    // preview rendered through the SAME ffmpeg filter as the finished burn
    // (SubtitleBurn::subtitleFilter), so what the dialog shows is what gets
    // burned. The track filter in the viewer decides which track's subtitles
    // are burned; an empty filter means every cue.
    Popup {
        id: burnDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        width: Math.min(780, transcriptWindow.width - 2 * Theme.spacingXL)
        padding: Theme.spacingL
        // The four sources. "track" and "all" keep the SRT path (hand edits
        // included); "bilingual" and "pair" build the two-style ASS.
        property string burnMode: "track"
        property string burnSidecar: ""
        property string burnTrackA: ""
        property string burnTrackB: ""
        readonly property var tracksWithCues: {
            var out = []
            var tracks = transcriptWindow.tx.tracks
            for (var i = 0; i < tracks.length; ++i) {
                if (tracks[i].segmentCount > 0)
                    out.push({ id: tracks[i].id, title: tracks[i].title })
            }
            return out
        }
        readonly property bool pairAvailable: tracksWithCues.length >= 2
        // The sidecar must be the one selected in the viewer, and it must not
        // have been made for a different single track than the one on screen.
        readonly property bool bilingualAvailable: {
            if (burnSidecar === "")
                return false
            var choices = transcriptWindow.tx.translationChoices
            for (var i = 0; i < choices.length; ++i) {
                if (choices[i].path !== burnSidecar)
                    continue
                var sidecarTrack = choices[i].track
                var filter = transcriptWindow.tx.trackFilter
                return filter === "" || sidecarTrack === "" || sidecarTrack === filter
            }
            return false
        }
        readonly property string selectedTranslationTarget: {
            var choices = transcriptWindow.tx.translationChoices
            for (var i = 0; i < choices.length; ++i) {
                if (choices[i].path === burnSidecar)
                    return choices[i].target
            }
            return qsTr("translation")
        }
        readonly property string selectedTranslationTrack: {
            var choices = transcriptWindow.tx.translationChoices
            for (var i = 0; i < choices.length; ++i) {
                if (choices[i].path === burnSidecar)
                    return choices[i].track
            }
            return ""
        }
        // The burn draws one source track. Follow the viewer's filter, else the
        // sidecar's own track, else the first track with cues.
        readonly property string bilingualTrack: {
            if (transcriptWindow.tx.trackFilter !== "")
                return transcriptWindow.tx.trackFilter
            if (selectedTranslationTrack !== "")
                return selectedTranslationTrack
            return tracksWithCues.length > 0 ? tracksWithCues[0].id : ""
        }

        function trackTitle(id) {
            for (var i = 0; i < tracksWithCues.length; ++i) {
                if (tracksWithCues[i].id === id)
                    return tracksWithCues[i].title
            }
            return id
        }
        function trackTitles() {
            var out = []
            for (var i = 0; i < tracksWithCues.length; ++i)
                out.push(tracksWithCues[i].title)
            return out
        }
        function trackIndex(id) {
            for (var i = 0; i < tracksWithCues.length; ++i) {
                if (tracksWithCues[i].id === id)
                    return i
            }
            return -1
        }
        function ensurePairTracks() {
            if (trackIndex(burnTrackA) < 0)
                burnTrackA = tracksWithCues.length > 0 ? tracksWithCues[0].id : ""
            if (trackIndex(burnTrackB) < 0 || burnTrackB === burnTrackA) {
                burnTrackB = ""
                for (var i = 0; i < tracksWithCues.length; ++i) {
                    if (tracksWithCues[i].id !== burnTrackA) {
                        burnTrackB = tracksWithCues[i].id
                        break
                    }
                }
            }
        }
        function chooseTrackA(id) {
            burnTrackA = id
            if (burnTrackA === burnTrackB) {
                for (var i = 0; i < tracksWithCues.length; ++i) {
                    if (tracksWithCues[i].id !== burnTrackA) {
                        burnTrackB = tracksWithCues[i].id
                        break
                    }
                }
            }
            requestPreview()
        }
        function chooseTrackB(id) {
            burnTrackB = id
            if (burnTrackB === burnTrackA) {
                for (var i = 0; i < tracksWithCues.length; ++i) {
                    if (tracksWithCues[i].id !== burnTrackB) {
                        burnTrackA = tracksWithCues[i].id
                        break
                    }
                }
            }
            requestPreview()
        }
        function requestPreview() {
            if (!burnDialog.visible)
                return
            App.subtitleBurner.requestPreview(transcriptWindow.tx.filePath,
                                              transcriptWindow.tx.trackFilter,
                                              burnMode, burnSidecar,
                                              burnTrackA, burnTrackB)
        }
        function summaryText() {
            if (burnMode === "translation") {
                if (bilingualTrack === "") {
                    return qsTr("Translation only: %1. The original recording is not changed.")
                        .arg(selectedTranslationTarget)
                }
                return qsTr("Translation only: %1 on %2. The original recording is not changed.")
                    .arg(selectedTranslationTarget).arg(bilingualTrack)
            }
            if (burnMode === "bilingual") {
                if (bilingualTrack === "") {
                    return qsTr("Original + %1. The original recording is not changed.")
                        .arg(selectedTranslationTarget)
                }
                return qsTr("Original + %1 on %2. The original recording is not changed.")
                    .arg(selectedTranslationTarget).arg(bilingualTrack)
            }
            if (burnMode === "pair") {
                return qsTr("%1 + %2, paired by time. The original recording is not changed.")
                    .arg(trackTitle(burnTrackA)).arg(trackTitle(burnTrackB))
            }
            if (burnMode === "all") {
                return qsTr("All tracks. The original recording is not changed.")
            }
            return qsTr("Track: %1. The original recording is not changed.")
                .arg(transcriptWindow.tx.trackFilter)
        }
        // Why "original + translation" cannot be picked, as one sentence. The
        // three states are genuinely different and used to share one hint that
        // sent the user to a control the dialog cannot see.
        function bilingualReason() {
            if (transcriptWindow.tx.translationChoices.length === 0)
                return qsTr("This recording has no translation yet. Translate the transcript first.")
            if (burnSidecar === "")
                return qsTr("Pick a translation language in the transcript first.")
            return qsTr("This translation was made for the %1 track. Show that track, or all tracks, first.")
                .arg(selectedTranslationTrack)
        }
        function openFor() {
            // A sidecar can disappear while the viewer is open; rescan before
            // deciding whether the bilingual source applies.
            transcriptWindow.tx.refreshTranslations()
            // The viewer's picked language wins; Source mode has none (it
            // clears the selection on purpose), so fall back to the preferred
            // sidecar instead of opening with "original + translation"
            // disabled over a translation that already exists.
            burnSidecar = transcriptWindow.tx.defaultTranslationPath
            ensurePairTracks()
            burnMode = transcriptWindow.tx.trackFilter !== "" ? "track" : "all"
            open()
        }
        onOpened: requestPreview()
        onClosed: App.subtitleBurner.cancelPreview()
        Overlay.modal: Rectangle { color: Theme.modalScrim }
        background: Rectangle {
            radius: Theme.radiusL
            color: Theme.surface
            border.width: 1
            border.color: Theme.divider
        }
        contentItem: Column {
            id: burnContent
            width: Math.min(780, transcriptWindow.width - 2 * Theme.spacingXL)
                   - 2 * Theme.spacingL
            spacing: Theme.spacingM

            Text {
                width: parent.width
                text: qsTr("Burn subtitles")
                color: Theme.textPrimary
                font.pixelSize: Theme.fontL
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: burnDialog.summaryText()
                color: Theme.textSecondary
                font.pixelSize: Theme.fontS
            }

            // One row of sources. A source that does not apply stays in
            // place and disables; it never disappears and reflows the row
            // under the pointer.
            Row {
                width: parent.width
                height: 28
                spacing: Theme.spacingS
                Text {
                    width: implicitWidth
                    height: 28
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Subtitles")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                UFilterChip {
                    text: qsTr("This track")
                    checked: burnDialog.burnMode === "track"
                    enabled: transcriptWindow.tx.trackFilter !== ""
                    opacity: enabled ? 1.0 : 0.5
                    accessibleDescription: qsTr("Burn only the track selected in the transcript.")
                    onClicked: {
                        burnDialog.burnMode = "track"
                        burnDialog.requestPreview()
                    }
                }
                UFilterChip {
                    text: qsTr("All tracks")
                    checked: burnDialog.burnMode === "all"
                    accessibleDescription: qsTr("Burn every track, labelling each line with its track.")
                    onClicked: {
                        burnDialog.burnMode = "all"
                        burnDialog.requestPreview()
                    }
                }
                UFilterChip {
                    text: qsTr("Translation only")
                    checked: burnDialog.burnMode === "translation"
                    enabled: burnDialog.bilingualAvailable
                    opacity: enabled ? 1.0 : 0.5
                    accessibleDescription: burnDialog.bilingualAvailable
                                           ? qsTr("Burn only the translation, in one line.")
                                           : burnDialog.bilingualReason()
                    onClicked: {
                        burnDialog.burnMode = "translation"
                        burnDialog.requestPreview()
                    }
                }
                UFilterChip {
                    text: qsTr("Original + translation")
                    checked: burnDialog.burnMode === "bilingual"
                    enabled: burnDialog.bilingualAvailable
                    opacity: enabled ? 1.0 : 0.5
                    accessibleDescription: burnDialog.bilingualAvailable
                                           ? qsTr("Burn the original and the selected translation on two lines.")
                                           : burnDialog.bilingualReason()
                    onClicked: {
                        burnDialog.burnMode = "bilingual"
                        burnDialog.requestPreview()
                    }
                }
                UFilterChip {
                    text: qsTr("Two tracks")
                    checked: burnDialog.burnMode === "pair"
                    enabled: burnDialog.pairAvailable
                    opacity: enabled ? 1.0 : 0.5
                    accessibleDescription: burnDialog.pairAvailable
                                           ? qsTr("Pair two tracks by time and burn the pairs on two lines.")
                                           : qsTr("This recording needs at least two tracks with subtitles.")
                    onClicked: {
                        burnDialog.burnMode = "pair"
                        burnDialog.ensurePairTracks()
                        burnDialog.requestPreview()
                    }
                }
            }

            Row {
                width: parent.width
                height: 40
                spacing: Theme.spacingS
                Text {
                    width: 58
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Track A")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                UComboBox {
                    width: 180
                    height: 40
                    enabled: burnDialog.burnMode === "pair"
                    model: burnDialog.trackTitles()
                    currentIndex: burnDialog.trackIndex(burnDialog.burnTrackA)
                    accessibleName: qsTr("Track A")
                    onActivated: (i) => {
                        var tracks = burnDialog.tracksWithCues
                        if (i >= 0 && i < tracks.length)
                            burnDialog.chooseTrackA(tracks[i].id)
                    }
                }
                Text {
                    width: 58
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Track B")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                UComboBox {
                    width: 180
                    height: 40
                    enabled: burnDialog.burnMode === "pair"
                    model: burnDialog.trackTitles()
                    currentIndex: burnDialog.trackIndex(burnDialog.burnTrackB)
                    accessibleName: qsTr("Track B")
                    onActivated: (i) => {
                        var tracks = burnDialog.tracksWithCues
                        if (i >= 0 && i < tracks.length)
                            burnDialog.chooseTrackB(tracks[i].id)
                    }
                }
            }

            Rectangle {
                width: parent.width
                // 366 is the rest of the dialog: title, summary, source row,
                // track row, the colour row, the gap/order row, the two slider
                // rows, the button row and the gaps. Keeping the preview inside
                // the window is what lets the plain Column stay interactive on
                // a short transcript window.
                height: Math.max(120, Math.min(400, Math.round(width * 9 / 16),
                                               transcriptWindow.height - 366
                                               - 2 * Theme.spacingXL
                                               - 2 * Theme.spacingL))
                color: Theme.surfaceHi
                radius: Theme.radiusM
                border.width: 1
                border.color: Theme.divider
                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    source: App.subtitleBurner.previewUrl
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    asynchronous: true
                    visible: source !== "" && App.subtitleBurner.previewState !== "failed"
                }
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Theme.spacingL
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    visible: App.subtitleBurner.previewState === "failed"
                             || App.subtitleBurner.previewUrl === ""
                    text: App.subtitleBurner.previewState === "failed"
                          ? App.subtitleBurner.previewError
                          : App.subtitleBurner.previewState === "rendering"
                            ? qsTr("Rendering the preview…")
                            : qsTr("Open the dialog to render a preview.")
                    color: App.subtitleBurner.previewState === "failed" ? Theme.danger
                                                                       : Theme.textTertiary
                    font.pixelSize: Theme.fontS
                }
            }

            Row {
                width: parent.width
                spacing: Theme.spacingM
                Text {
                    width: 130
                    height: 30
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Subtitle size")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                USlider {
                    width: 280
                    from: 12
                    to: 36
                    stepSize: 1
                    value: App.settings.burnFontSize
                    accessibleName: qsTr("Subtitle size")
                    onMoved: (v) => {
                        App.settings.burnFontSize = v
                        burnDialog.requestPreview()
                    }
                }
                Text {
                    width: 32
                    text: App.settings.burnFontSize
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontS
                }
            }

            Row {
                width: parent.width
                spacing: Theme.spacingM
                Text {
                    width: 130
                    height: 30
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Distance from the bottom")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                USlider {
                    width: 280
                    from: 10
                    to: 160
                    stepSize: 2
                    value: App.settings.burnMarginV
                    accessibleName: qsTr("Distance from the bottom")
                    onMoved: (v) => {
                        App.settings.burnMarginV = v
                        burnDialog.requestPreview()
                    }
                }
                Text {
                    width: 32
                    text: App.settings.burnMarginV
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontS
                }
            }

            Row {
                width: parent.width
                height: 30
                spacing: Theme.spacingM
                Text {
                    width: 130
                    height: 30
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Colors")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                Row {
                    height: 30
                    spacing: Theme.spacingS
                    ColorDot {
                        id: sourceColorDot
                        anchors.verticalCenter: parent.verticalCenter
                        dotColor: App.settings.subtitleSourceColor
                        accessibleName: qsTr("Original color")
                        onClicked: sourceColorDialog.openWith(sourceColorDot.dotColor)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Original")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontS
                    }
                }
                Row {
                    height: 30
                    spacing: Theme.spacingS
                    ColorDot {
                        id: translationColorDot
                        anchors.verticalCenter: parent.verticalCenter
                        dotColor: App.settings.subtitleTranslationColor
                        accessibleName: qsTr("Translation color")
                        onClicked: translationColorDialog.openWith(translationColorDot.dotColor)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Translation")
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontS
                    }
                }
                UFilterChip {
                    text: qsTr("Amber")
                    checked: Qt.colorEqual(App.settings.subtitleTranslationColor, "#FFD54F")
                    accessibleDescription: qsTr("Use the high-readability amber for the translation line.")
                    onClicked: {
                        App.settings.subtitleTranslationColor = "#FFD54F"
                        burnDialog.requestPreview()
                    }
                }
            }

            Row {
                width: parent.width
                height: 40
                spacing: Theme.spacingM
                Text {
                    width: 130
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("Line gap")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                }
                USlider {
                    width: 200
                    anchors.verticalCenter: parent.verticalCenter
                    from: 100
                    to: 250
                    stepSize: 5
                    value: App.settings.subtitleLineGap
                    accessibleName: qsTr("Line gap")
                    onMoved: (v) => {
                        App.settings.subtitleLineGap = v
                        burnDialog.requestPreview()
                    }
                }
                Text {
                    width: 44
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    text: App.settings.subtitleLineGap + "%"
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontS
                }
                UComboBox {
                    width: 190
                    anchors.verticalCenter: parent.verticalCenter
                    model: [qsTr("Original first"), qsTr("Translation first")]
                    currentIndex: App.settings.subtitleTranslationFirst ? 1 : 0
                    accessibleName: qsTr("Line order")
                    onActivated: (i) => {
                        App.settings.subtitleTranslationFirst = (i === 1)
                        burnDialog.requestPreview()
                    }
                }
            }

            RowLayout {
                width: parent.width
                spacing: Theme.spacingS
                UButton {
                    compact: true
                    variant: "tonal"
                    text: qsTr("Reset")
                    onClicked: {
                        App.settings.burnFontSize = 18
                        App.settings.burnMarginV = 30
                        App.settings.subtitleSourceColor = "#FFFFFF"
                        App.settings.subtitleTranslationColor = "#C8ACD6"
                        App.settings.subtitleLineGap = 135
                        App.settings.subtitleTranslationFirst = false
                        burnDialog.requestPreview()
                    }
                }
                Item { Layout.fillWidth: true }
                UButton {
                    compact: true
                    variant: "tonal"
                    text: qsTr("Cancel")
                    onClicked: burnDialog.close()
                }
                UButton {
                    compact: true
                    variant: "filled"
                    text: qsTr("Burn")
                    enabled: transcriptWindow.tx.canExport
                             && transcriptWindow.tx.segmentCount > 0
                             && (burnDialog.burnMode !== "bilingual"
                                 || burnDialog.bilingualAvailable)
                             && (burnDialog.burnMode !== "translation"
                                 || burnDialog.bilingualAvailable)
                             && (burnDialog.burnMode !== "pair"
                                 || (burnDialog.pairAvailable
                                     && burnDialog.burnTrackA !== ""
                                     && burnDialog.burnTrackB !== ""
                                     && burnDialog.burnTrackA !== burnDialog.burnTrackB))
                    onClicked: {
                        burnDialog.close()
                        App.subtitleBurner.burn(transcriptWindow.tx.filePath,
                                                transcriptWindow.tx.trackFilter,
                                                burnDialog.burnMode,
                                                burnDialog.burnSidecar,
                                                burnDialog.burnTrackA,
                                                burnDialog.burnTrackB)
                    }
                }
            }
        }

        UColorPopup {
            id: sourceColorDialog
            parent: Overlay.overlay
            showAlpha: false
            swatches: ["#FFFFFF", "#C8ACD6", "#FFD54F", "#FFEB3B", "#80DEEA"]
            onPicked: (c) => {
                App.settings.subtitleSourceColor = String(c)
                burnDialog.requestPreview()
            }
        }
        UColorPopup {
            id: translationColorDialog
            parent: Overlay.overlay
            showAlpha: false
            swatches: ["#C8ACD6", "#FFD54F", "#FFEB3B", "#80DEEA", "#FFFFFF"]
            onPicked: (c) => {
                App.settings.subtitleTranslationColor = String(c)
                burnDialog.requestPreview()
            }
        }
    }

    // BL1: translate the open transcript and write the sidecar plus the
    // bilingual SRT/VTT. The target starts at Settings > General > Translation
    // but the choice here is one-off; only the transcript text is sent, never
    // the recording. The dialog stays open through the job so progress, a
    // failed batch and the Open button are all in one place.
    Popup {
        id: translateDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        width: Math.min(560, transcriptWindow.width - 2 * Theme.spacingXL)
        padding: Theme.spacingL
        property string targetText: ""
        readonly property var translator: App.transcriptTranslator
        readonly property bool consenting: translator.privacyHost !== ""

        function openFor() {
            if (!translator.working && !consenting
                && translator.recordingPath !== transcriptWindow.tx.filePath)
                translator.clearResult()
            targetText = App.settings.translationTarget
            targetField.text = targetText
            open()
        }
        function startTranslation() {
            if (!translator.configured || targetText.trim() === "")
                return
            translator.translate(transcriptWindow.tx.filePath, targetText,
                                 transcriptWindow.tx.trackFilter)
        }
        onOpened: {
            targetField.forceFocus()
        }
        onClosed: {
            if (translator.working)
                translator.cancel()
            else if (consenting)
                translator.cancelPrivacy()
        }
        Overlay.modal: Rectangle { color: Theme.modalScrim }
        background: Rectangle {
            radius: Theme.radiusL
            color: Theme.surface
            border.width: 1
            border.color: Theme.divider
        }
        contentItem: Column {
            id: translateColumn
            width: translateDialog.availableWidth
            spacing: Theme.spacingM
            Accessible.role: Accessible.Dialog
            Accessible.name: qsTr("Translate subtitles")

            Text {
                width: parent.width
                text: qsTr("Translate subtitles")
                color: Theme.textPrimary
                font.pixelSize: Theme.fontL
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                visible: text !== ""
                text: {
                    var parts = []
                    if (transcriptWindow.sourceLanguageName() !== "")
                        parts.push(qsTr("Source: %1").arg(transcriptWindow.sourceLanguageName()))
                    if (transcriptWindow.tx.trackFilter !== "")
                        parts.push(qsTr("Track: %1").arg(transcriptWindow.tx.trackFilter))
                    else if (transcriptWindow.tx.tracks.length > 1)
                        parts.push(qsTr("All tracks"))
                    return parts.join(", ")
                }
                color: Theme.textSecondary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                text: qsTr("Target language")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontS
            }
            UTextField {
                id: targetField
                width: parent.width
                enabled: !translateDialog.translator.working && !translateDialog.consenting
                placeholder: qsTr("For example Simplified Chinese")
                accessibleName: qsTr("Target language")
                onEdited: (t) => translateDialog.targetText = t
                onAccepted: translateDialog.startTranslation()
            }
            Flow {
                width: parent.width
                spacing: Theme.spacingS
                visible: !translateDialog.translator.working
                         && !translateDialog.consenting
                Repeater {
                    model: transcriptWindow.translationPresetList
                    delegate: UFilterChip {
                        text: modelData
                        checked: targetField.text === modelData
                        onClicked: {
                            targetField.text = modelData
                            translateDialog.targetText = modelData
                        }
                    }
                }
            }
            Text {
                width: parent.width
                text: qsTr("This choice is used for this translation only. Only the transcript text is sent, never the recording.")
                color: Theme.textTertiary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                visible: !translateDialog.translator.configured
                text: translateDialog.translator.configurationHint !== ""
                      ? translateDialog.translator.configurationHint
                      : qsTr("Set the translation endpoint and model in Settings > General, then try again.")
                color: Theme.danger
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            Column {
                width: parent.width
                spacing: Theme.spacingS
                visible: translateDialog.consenting
                Text {
                    width: parent.width
                    text: qsTr("Send the transcript to %1?").arg(translateDialog.translator.privacyHost)
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontM
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                }
                Text {
                    width: parent.width
                    text: qsTr("Only the transcript text is sent, never the recording. This is asked once for this host.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
            }
            Column {
                width: parent.width
                spacing: Theme.spacingS
                visible: translateDialog.translator.working
                Rectangle {
                    width: parent.width
                    height: 6
                    radius: 3
                    color: Theme.surfaceHi
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, translateDialog.translator.progress))
                        height: parent.height
                        radius: 3
                        color: Theme.accent
                        Behavior on width {
                            NumberAnimation { duration: Theme.animFast }
                        }
                    }
                }
                Text {
                    width: parent.width
                    text: translateDialog.translator.statusText
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontS
                    wrapMode: Text.WordWrap
                }
            }
            Text {
                width: parent.width
                visible: translateDialog.translator.error !== ""
                text: translateDialog.translator.error
                color: Theme.danger
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                visible: translateDialog.translator.warning !== ""
                text: translateDialog.translator.warning
                color: Theme.textSecondary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            Text {
                width: parent.width
                visible: (translateDialog.translator.state === "done"
                          || translateDialog.translator.state === "cancelled")
                         && translateDialog.translator.statusText !== ""
                text: translateDialog.translator.statusText
                color: Theme.textSecondary
                font.pixelSize: Theme.fontS
                wrapMode: Text.WordWrap
            }
            // Both portable shapes the job wrote: the target language alone,
            // and the original with the translation under it.
            Row {
                width: parent.width
                spacing: Theme.spacingS
                UButton {
                    compact: true
                    variant: "tonal"
                    iconName: "document-open"
                    text: qsTr("Open the translated SRT")
                    visible: translateDialog.translator.translatedSrtPath !== ""
                    onClicked: App.openFile(translateDialog.translator.translatedSrtPath)
                }
                UButton {
                    compact: true
                    variant: "tonal"
                    iconName: "document-open"
                    text: qsTr("Open the bilingual SRT")
                    visible: translateDialog.translator.bilingualSrtPath !== ""
                    onClicked: App.openFile(translateDialog.translator.bilingualSrtPath)
                }
            }
            RowLayout {
                width: parent.width
                spacing: Theme.spacingS
                Item { Layout.fillWidth: true }
                UButton {
                    compact: true
                    variant: "tonal"
                    text: qsTr("Cancel")
                    visible: translateDialog.translator.working || translateDialog.consenting
                    onClicked: {
                        if (translateDialog.consenting)
                            translateDialog.translator.cancelPrivacy()
                        else
                            translateDialog.translator.cancel()
                    }
                }
                UButton {
                    compact: true
                    variant: "filled"
                    text: qsTr("Send")
                    visible: translateDialog.consenting
                    onClicked: translateDialog.translator.confirmPrivacy()
                }
                UButton {
                    compact: true
                    variant: "filled"
                    text: qsTr("Translate")
                    visible: !translateDialog.translator.working && !translateDialog.consenting
                    enabled: translateDialog.translator.configured
                             && translateDialog.targetText.trim() !== ""
                             && transcriptWindow.tx.canExport
                    onClicked: translateDialog.startTranslation()
                }
                UButton {
                    compact: true
                    variant: "tonal"
                    text: qsTr("Close")
                    visible: !translateDialog.translator.working && !translateDialog.consenting
                    onClicked: translateDialog.close()
                }
            }
        }
    }

    UWindowResizer {
        active: !App.settings.useSystemDecoration
    }
}
