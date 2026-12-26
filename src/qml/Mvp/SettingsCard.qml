pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import MvpViewQml

Popup {
    id: root
    objectName: "settingsCard"
    width: Math.min(860, parent ? parent.width - 48 : 860)
    height: Math.min(620, parent ? parent.height - 48 : 620)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: 0
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    Overlay.modal: Rectangle { color: Theme.overlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 220; easing.type: Easing.OutQuint }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.InCubic }
    }
    background: ElevatedSurface { level: 3; color: Theme.sensorWhite }

    property int currentSection: 0
    property var settingsController: null
    signal updateDetailsRequested()
    property var diagnostics: null
    property var scrollPositions: [0, 0, 0, 0]
    property int loadedSection: -1
    property var shortcutReturnFocus: null
    property string recordingAction: ""
    property string candidateSequence: ""
    property string candidateLabel: ""
    property string shortcutValidationResult: ""
    property string shortcutMessageKind: ""
    property string generalMessageKind: ""
    readonly property string shortcutError: shortcutValidationMessage(shortcutValidationResult)
    readonly property string shortcutMessage: shortcutMessageKind === "saved" ? qsTr("Shortcut saved.")
        : shortcutMessageKind === "resetOne" ? qsTr("Shortcut reset to default.")
        : shortcutMessageKind === "resetAll" ? qsTr("Default shortcuts restored.") : ""
    readonly property string generalMessage: generalMessageKind === "restored" ? qsTr("Default settings restored.") : ""
    readonly property var sections: [
        { label: qsTr("General"), description: qsTr("Language, startup, file operations, and updates.") },
        { label: qsTr("Display"), description: qsTr("Theme, canvas background, color management, and image presentation.") },
        { label: qsTr("Shortcuts"), description: qsTr("View all shortcuts and change customizable bindings.") },
        { label: qsTr("Logs & diagnostics"), description: qsTr("Diagnostics stay on this device. Nothing is uploaded automatically.") }
    ]

    function shortcutLabel(action) {
        const labels = {
            "openFolder": qsTr("Open folder"), "find": qsTr("Find files"),
            "settings": qsTr("Open settings"), "toggleNavigator": qsTr("Show or hide sidebar"),
            "compare": qsTr("Compare selected images"), "rename": qsTr("Rename selected item"),
            "newFolder": qsTr("Create new folder")
        }
        return labels[action] || action
    }
    function nativeShortcut(sequence) {
        return root.settingsController ? root.settingsController.nativeShortcutText(sequence) : sequence
    }
    function standardShortcut(key) {
        return root.settingsController ? root.settingsController.standardShortcutText(key) : ""
    }
    readonly property var fixedShortcutGroups: [
        { title: qsTr("File operations"), entries: [
            { id: "copy", label: qsTr("Copy"), keys: standardShortcut(StandardKey.Copy), scope: qsTr("Browse and full screen") },
            { id: "cut", label: qsTr("Cut"), keys: PlatformInfo.supportsFileCut ? standardShortcut(StandardKey.Cut) : "", scope: qsTr("Browse and full screen") },
            { id: "paste", label: qsTr("Paste"), keys: standardShortcut(StandardKey.Paste), scope: qsTr("Browse") },
            { id: "moveHere", label: qsTr("Move copied items here"), keys: FileShortcuts.label(FileShortcuts.bindings.moveHere), scope: qsTr("Browse") },
            { id: "undoOperation", label: qsTr("Undo last operation"), keys: standardShortcut(StandardKey.Undo), scope: qsTr("Browse, comparison, and full screen") },
            { id: "selectAll", label: qsTr("Select all"), keys: standardShortcut(StandardKey.SelectAll), scope: qsTr("Browse") },
            { id: "trash", label: qsTr("Move to Trash"), keys: FileShortcuts.label(FileShortcuts.bindings.trash), scope: qsTr("Browse and full screen") },
            { id: "properties", label: qsTr("Properties"), keys: FileShortcuts.label(FileShortcuts.bindings.properties), scope: qsTr("Browse and full screen; select one item") },
            { id: "refresh", label: qsTr("Refresh"), keys: FileShortcuts.label(FileShortcuts.bindings.refresh), scope: qsTr("Browse") }
        ].filter(entry => entry.keys.length > 0) },
        { title: qsTr("Folder navigation and selection"), entries: [
            { id: "back", label: qsTr("Back"), keys: FileShortcuts.label(FileShortcuts.bindings.back.filter(key => key !== "Back")), scope: qsTr("Browse") },
            { id: "forward", label: qsTr("Forward"), keys: FileShortcuts.label(FileShortcuts.bindings.forward.filter(key => key !== "Forward")), scope: qsTr("Browse") },
            { id: "parent", label: qsTr("Parent folder"), keys: FileShortcuts.label(FileShortcuts.bindings.parentFolder), scope: qsTr("Browse") },
            { id: "open", label: qsTr("Open selected item"), keys: FileShortcuts.label(FileShortcuts.bindings.open), scope: qsTr("Browse") },
            { id: "location", label: qsTr("Focus folder location"), keys: FileShortcuts.label(FileShortcuts.bindings.location), scope: qsTr("Browse") },
            { id: "findAlternatives", label: qsTr("Find files"), keys: FileShortcuts.label(FileShortcuts.bindings.findAlternatives), scope: qsTr("Browse") },
            { id: "moveSelection", label: qsTr("Move between items"), keys: "← / → / ↑ / ↓", scope: qsTr("Browser panes") },
            { id: "firstLast", label: qsTr("First / last item"), keys: nativeShortcut("Home") + " / " + nativeShortcut("End"), scope: qsTr("Browser panes") },
            { id: "toggleSelection", label: qsTr("Toggle item selection"), keys: nativeShortcut("Space"), scope: qsTr("Browser panes") },
            { id: "clickSelection", label: qsTr("Toggle selection with a click"), keys: PlatformInfo.isMacOS ? qsTr("Cmd / Ctrl + click") : qsTr("Ctrl + click"), scope: qsTr("Browse") },
            { id: "rangeSelection", label: qsTr("Select a range"), keys: qsTr("Shift + click"), scope: qsTr("Browse") },
            { id: "thumbnailSize", label: qsTr("Adjust thumbnail size"), keys: PlatformInfo.isMacOS ? qsTr("Cmd / Ctrl + wheel / pinch") : qsTr("Ctrl + wheel / pinch"), scope: PlatformInfo.isMacOS ? qsTr("Grid view; hold Cmd or Ctrl while scrolling or pinching") : qsTr("Grid view; hold Ctrl while scrolling or pinching") }
        ].filter(entry => entry.keys.length > 0) },
        { title: qsTr("Image viewing"), entries: [
            { id: "fit", label: qsTr("Fit to window"), keys: "F", scope: qsTr("Gallery view, full screen and comparison") },
            { id: "actualPixels", label: qsTr("100% (1:1)"), keys: "1", scope: qsTr("Gallery view, full screen and comparison") },
            { id: "previousImage", label: qsTr("Previous image"), keys: "← / " + nativeShortcut("PgUp"), scope: qsTr("Full screen") },
            { id: "nextImage", label: qsTr("Next image"), keys: "→ / " + nativeShortcut("PgDown") + " / " + nativeShortcut("Space"), scope: qsTr("Full screen") }
        ] },
        { title: qsTr("Image comparison"), entries: [
            { id: "holdCandidate", label: qsTr("Show candidate over reference"), keys: qsTr("Hold B"), scope: qsTr("Two images, side by side; release to restore") },
            { id: "independentView", label: qsTr("Adjust one image independently"), keys: PlatformInfo.isMacOS ? qsTr("Hold Cmd / Ctrl") : qsTr("Hold Ctrl"), scope: qsTr("Hold while zooming or panning in comparison") }
        ] },
        { title: qsTr("Focus and dismissal"), entries: [
            { id: "focus", label: qsTr("Next / previous control"), keys: nativeShortcut("Tab") + " / " + nativeShortcut("Shift+Tab"), scope: qsTr("Keyboard focus") },
            { id: "dismiss", label: qsTr("Close the current view or popup"), keys: nativeShortcut("Esc"), scope: qsTr("Exit full screen or comparison; close search, inspectors and dialogs") }
        ] }
    ]
    component ShortcutReferenceRow: SettingsRow {
        id: referenceRow
        required property var entry
        objectName: "fixedShortcut-" + entry.id
        title: entry.label
        description: entry.scope
        controlWidth: 250
        ShortcutKeycaps {
            objectName: "fixedShortcutKeys-" + referenceRow.entry.id
            width: parent.width
            sequence: referenceRow.entry.keys
        }
    }
    function beginShortcut(action, returnFocus) {
        root.shortcutReturnFocus = returnFocus || null
        root.recordingAction = action
        root.candidateSequence = ""
        root.candidateLabel = ""
        root.shortcutValidationResult = ""
        shortcutRecorder.open()
        captureArea.forceActiveFocus()
    }
    function shortcutValidationMessage(result) {
        if (result === "invalid" || result === "unknown")
            return qsTr("Press a valid keyboard shortcut.")
        if (result === "reserved")
            return qsTr("This shortcut is reserved for an existing action.")
        if (result.length > 0)
            return qsTr("This shortcut is already assigned to “%1”.").arg(root.shortcutLabel(result))
        return ""
    }
    function saveShortcut() {
        if (!root.settingsController || root.candidateSequence.length === 0)
            return
        const result = root.settingsController.setShortcut(root.recordingAction, root.candidateSequence)
        root.shortcutValidationResult = result
        if (result.length === 0) {
            root.shortcutMessageKind = "saved"
            shortcutRecorder.close()
        }
    }
    function selectSection(section) {
        if (root.loadedSection >= 0)
            root.scrollPositions[root.loadedSection] = pageFlickable.contentY
        root.currentSection = section
    }
    function updateStatusText() {
        if (!root.settingsController) return qsTr("Update service is unavailable.")
        switch (root.settingsController.updateState) {
        case "checking": return qsTr("Checking GitHub Releases…")
        case "available": return qsTr("Version %1 is available.").arg(root.settingsController.latestVersion)
        case "downloading": return root.settingsController.updateDownloadProgress >= 0
                    ? qsTr("Downloading version %1… %2%").arg(root.settingsController.latestVersion).arg(root.settingsController.updateDownloadProgress)
                    : qsTr("Downloading version %1…").arg(root.settingsController.latestVersion)
        case "verifying": return qsTr("Verifying the downloaded installer…")
        case "ready": return qsTr("Waiting for file operations to finish…")
        case "installing": return qsTr("Installing and restarting Lumen…")
        case "downloaded": return qsTr("Version %1 was downloaded. Open the installer to finish updating.").arg(root.settingsController.latestVersion)
        case "latest": return qsTr("You’re up to date. Version %1 is the latest release.").arg(root.settingsController.latestVersion)
        case "error": return root.settingsController.updateError.length > 0
                    ? qsTr("Update failed: %1").arg(root.settingsController.updateError)
                    : qsTr("Couldn’t check for updates. Check your connection and try again.")
        default: return qsTr("Check for a newer published version of Lumen.")
        }
    }
    onAboutToShow: {
        scrollPositions = [0, 0, 0, 0]
        loadedSection = -1
        shortcutMessageKind = ""
        generalMessageKind = ""
        pageFlickable.contentY = 0
    }
    onClosed: {
        shortcutRecorder.close()
    }

    component SettingGroup: Rectangle {
        default property alias rows: groupColumn.data
        width: parent.width
        height: groupColumn.implicitHeight + 2
        radius: 10
        color: Theme.subtleSurface
        border.color: Theme.borderSubtle
        data: Column {
            id: groupColumn
            x: 1
            y: 1
            width: parent.width - 2
        }
    }
    component BodyText: Text {
        width: parent ? parent.width : 400
        color: Theme.mutedInk
        font.family: Theme.uiFont
        font.pixelSize: 12
        wrapMode: Text.Wrap
        lineHeight: Theme.descriptionLineHeight
    }

    Rectangle {
        id: sidebar
        x: Theme.popupBorderWidth
        y: Theme.popupBorderWidth
        width: 214
        height: parent.height - 2 * Theme.popupBorderWidth
        radius: 13
        color: Theme.shellSurface
        Rectangle { anchors.right: parent.right; width: 8; height: parent.height; color: parent.color }
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.borderSubtle }
        Text {
            x: 20; y: 22
            text: qsTr("Settings")
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: 18
            font.weight: Theme.emphasisFontWeight
        }
        Column {
            x: 12; y: 66
            width: parent.width - 24
            spacing: 4
            Repeater {
                model: root.sections
                delegate: Button {
                    id: nav
                    required property int index
                    required property var modelData
                    width: parent.width
                    height: 34
                    topInset: 0; bottomInset: 0
                    text: modelData.label
                    Accessible.name: text
                    objectName: "settingsSection-" + index
                    hoverEnabled: true
                    focusPolicy: Qt.StrongFocus
                    onClicked: root.selectSection(index)
                    contentItem: Text {
                        leftPadding: 34
                        Image {
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            width: 16
                            height: 16
                            source: Theme.iconPrefix + ["settings", "fullscreen", "keyboard", "histogram"][nav.index] + ".svg"
                            sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
                        }
                        rightPadding: 8
                        text: nav.text
                        elide: Text.ElideRight
                        color: root.currentSection === nav.index ? Theme.accent : Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 13
                        font.weight: root.currentSection === nav.index ? Theme.emphasisFontWeight : Font.Normal
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: 8
                        color: root.currentSection === nav.index ? Theme.explorerSelectionBg : nav.hovered ? Theme.softHover : "transparent"
                        border.width: nav.visualFocus ? 2 : 0
                        border.color: Theme.probeBlue
                    }
                }
            }
        }

    }
    Item {
        id: header
        anchors.left: sidebar.right
        anchors.right: parent.right
        anchors.top: parent.top
        height: Math.max(86, headerLabels.implicitHeight + 40)
        Column {
            id: headerLabels
            x: 24; y: 22
            width: parent.width - 72
            spacing: 6
            Text {
                text: root.sections[root.currentSection].label
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: 18
                font.weight: Theme.emphasisFontWeight
            }
            BodyText { text: root.sections[root.currentSection].description }
        }
        AppIconButton {
            objectName: "settingsHeaderCloseButton"
            anchors.right: parent.right
            anchors.rightMargin: 16
            anchors.top: parent.top
            anchors.topMargin: 18
            controlSize: 28
            renderedIconSize: 14
            iconSource: Theme.iconPrefix + "close.svg"
            toolTipText: qsTr("Close")
            shortcutText: "Esc"
            onClicked: root.close()
        }
        Rectangle { visible: pageFlickable.contentY > 0; x: 24; width: parent.width - 48; anchors.bottom: parent.bottom; height: 1; color: Theme.borderSubtle }
    }
    Flickable {
        id: pageFlickable
        objectName: "settingsScroll"
        anchors.left: sidebar.right
        anchors.right: parent.right
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        contentWidth: width
        contentHeight: Math.max(height, pageLoader.y + (pageLoader.pageItem ? pageLoader.pageItem.implicitHeight : 0) + 24)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {
            id: settingsScrollBar
            policy: pageFlickable.contentHeight > pageFlickable.height + 1
                    ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            implicitWidth: 8
            padding: 2
            contentItem: Rectangle {
                implicitWidth: 4
                radius: 2
                color: settingsScrollBar.pressed ? Theme.mutedInk : Theme.faintInk
                opacity: settingsScrollBar.active || settingsScrollBar.hovered ? 0.85 : 0.42
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            }
        }
        Loader {
            id: pageLoader
            objectName: "settingsPageLoader"
            readonly property Item pageItem: item as Item
            active: root.visible
            x: 24; y: 0
            width: parent.width - 48
            sourceComponent: [generalPage, displayPage, shortcutsPage, diagnosticsPage][root.currentSection]
            onLoaded: {
                root.loadedSection = root.currentSection
                pageFlickable.contentY = Math.min(root.scrollPositions[root.currentSection], Math.max(0, pageItem.implicitHeight + 24 - pageFlickable.height))
            }
        }
    }
    Component {
        id: generalPage
        Column {
            width: pageLoader.width
            SettingsHeading { text: qsTr("Language") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Interface language")
                    SettingsComboBox {
                        objectName: "settingsLanguage"
                        width: parent.width
                        model: [qsTr("Use system language"), "简体中文", "English"]
                        selectedIndex: !root.settingsController || root.settingsController.language === "system" ? 0 : root.settingsController.language === "zh_CN" ? 1 : 2
                        onActivated: if (root.settingsController) root.settingsController.language = ["system", "zh_CN", "en"][currentIndex]
                    }
                }
            }
            SettingsHeading { text: qsTr("Startup") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Restore the last opened folder")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsRestoreDirectory"
                        text: qsTr("Restore the last opened folder")
                        checked: root.settingsController ? root.settingsController.restoreLastDirectory : true
                        onToggled: if (root.settingsController) root.settingsController.restoreLastDirectory = checked
                    }
                }
                SettingsRow {
                    visible: PlatformInfo.supportsBackgroundViewer
                    title: qsTr("Keep Lumen running after closing the standalone viewer")
                    description: qsTr("Reopen images faster from your file manager. Quit Lumen to end the background session.")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsKeepViewerRunning"
                        text: qsTr("Keep Lumen running after closing the standalone viewer")
                        checked: root.settingsController ? root.settingsController.keepViewerRunning : false
                        onToggled: if (root.settingsController) root.settingsController.keepViewerRunning = checked
                    }
                }
            }
            SettingsHeading { text: qsTr("File operations") }
            SettingGroup {
                SettingsRow {
                    visible: PlatformInfo.supportsDefaultViewerSettings
                    title: qsTr("Default image viewer")
                    description: PlatformInfo.isMacOS
                        ? qsTr("In Finder, choose Get Info for an image, select Lumen under Open with, then click Change All.")
                        : qsTr("Choose which image types open with Lumen in Windows Settings.")
                    SettingsButton {
                        visible: PlatformInfo.isWindows
                        text: qsTr("Default apps")
                        onClicked: Qt.openUrlExternally("ms-settings:defaultapps")
                    }
                    controlWidth: PlatformInfo.isWindows ? 160 : 0
                }
                SettingsRow {
                    title: qsTr("Ask before moving files to the Trash")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsConfirmTrash"
                        text: qsTr("Ask before moving files to the Trash")
                        checked: root.settingsController ? root.settingsController.confirmTrash : true
                        onToggled: if (root.settingsController) root.settingsController.confirmTrash = checked
                    }
                }
            }
            SettingsHeading { text: qsTr("Updates") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Automatically check for updates")
                    description: qsTr("Updating requires your confirmation.")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsAutoUpdates"
                        text: qsTr("Automatically check for updates")
                        checked: root.settingsController ? root.settingsController.automaticUpdateChecks : true
                        onToggled: if (root.settingsController) root.settingsController.automaticUpdateChecks = checked
                    }
                }
            }
            Item { width: 1; height: 8 }
            SettingGroup {
                SettingsRow {
                    leadingIcon: "qrc:/brand/app_icon.png"
                    iconLabel: qsTr("Open GitHub project")
                    onIconClicked: if (root.settingsController) root.settingsController.openRepository()
                    title: "Lumen " + (root.settingsController ? root.settingsController.applicationVersion : "")
                    description: root.updateStatusText()
                    controlWidth: updateActions.implicitWidth
                    Row {
                        id: updateActions
                        spacing: 6
                        SettingsButton {
                            objectName: "checkUpdateButton"
                            text: root.settingsController && root.settingsController.updateState === "error" ? qsTr("Try again") : qsTr("Check now")
                            enabled: root.settingsController && ["checking", "downloading", "verifying", "ready", "installing"].indexOf(root.settingsController.updateState) < 0
                            onClicked: root.settingsController.checkForUpdates(true)
                        }
                        SettingsButton {
                            objectName: "viewUpdateButton"
                            visible: root.settingsController && ["available", "downloaded"].includes(root.settingsController.updateState)
                            primary: true
                            text: qsTr("View update")
                            onClicked: root.updateDetailsRequested()
                        }
                    }
                }
                AppProgressBar {
                    objectName: "settingsUpdateProgress"
                    width: parent.width
                    visible: root.settingsController && ["checking", "downloading", "verifying", "installing"].indexOf(root.settingsController.updateState) >= 0
                    indeterminate: root.settingsController && (root.settingsController.updateState !== "downloading" || root.settingsController.updateDownloadProgress < 0)
                    from: 0; to: 100
                    value: root.settingsController ? Math.max(0, root.settingsController.updateDownloadProgress) : 0
                }
            }
            SettingsHeading { text: qsTr("Reset") }
            SettingsButton {
                objectName: "settingsRestoreButton"
                text: qsTr("Restore default settings…")
                onClicked: restoreDialog.showConfirmation()
            }
            Item { width: 1; height: root.generalMessage.length > 0 ? 12 : 0 }
            SettingsNotice { text: root.generalMessage; severity: "success" }
        }
    }
    Component {
        id: displayPage
        Column {
            width: pageLoader.width
            SettingsHeading { text: qsTr("Appearance") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Interface theme")
                    SettingsComboBox {
                        objectName: "settingsTheme"
                        width: parent.width
                        model: [qsTr("System"), qsTr("Light"), qsTr("Dark")]
                        selectedIndex: root.settingsController ? Math.max(0, ["system", "light", "dark"].indexOf(root.settingsController.theme)) : 0
                        onActivated: if (root.settingsController) root.settingsController.theme = ["system", "light", "dark"][currentIndex]
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Canvas background")
                    SettingsComboBox {
                        objectName: "settingsCanvasBackground"
                        width: parent.width
                        model: [qsTr("Neutral gray"), qsTr("Dark gray"), qsTr("Black"), qsTr("White")]
                        selectedIndex: root.settingsController ? Math.max(0, ["neutral", "dark", "black", "white"].indexOf(root.settingsController.canvasBackground)) : 0
                        onActivated: if (root.settingsController) root.settingsController.canvasBackground = ["neutral", "dark", "black", "white"][currentIndex]
                    }
                }
            }
            SettingsHeading { text: qsTr("Color management") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Display color space")
                    description: qsTr("Currently active: %1").arg(root.settingsController ? root.settingsController.resolvedDisplayColorSpace : "sRGB")
                    SettingsComboBox {
                        objectName: "settingsDisplayColorSpace"
                        width: parent.width
                        model: [qsTr("Auto (follow display)"), "sRGB", "Display P3", "Adobe RGB (1998)", "BT.2020"]
                        selectedIndex: root.settingsController ? Math.max(0, ["auto", "srgb", "display-p3", "adobe-rgb", "bt2020"].indexOf(root.settingsController.displayColorSpace)) : 0
                        onActivated: if (root.settingsController) root.settingsController.displayColorSpace = ["auto", "srgb", "display-p3", "adobe-rgb", "bt2020"][currentIndex]
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Apply embedded ICC color profiles")
                    description: root.settingsController && !root.settingsController.colorManagementAvailable ? qsTr("Color profile conversion is unavailable in this build.") : ""
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsApplyColorProfiles"
                        text: qsTr("Apply embedded ICC color profiles")
                        enabled: root.settingsController && root.settingsController.colorManagementAvailable
                        checked: root.settingsController ? root.settingsController.applyEmbeddedColorProfiles : true
                        onToggled: if (root.settingsController) root.settingsController.applyEmbeddedColorProfiles = checked
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Preserve high bit depth when available")
                    description: qsTr("Keep 16-bit and floating-point samples instead of using an 8-bit display buffer.")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsPreserveHighBitDepth"
                        text: qsTr("Preserve high bit depth when available")
                        checked: root.settingsController ? root.settingsController.preserveHighBitDepth : true
                        onToggled: if (root.settingsController) root.settingsController.preserveHighBitDepth = checked
                    }
                }
            }
            SettingsHeading { text: qsTr("Image presentation") }
            SettingGroup {
                SettingsRow {
                    title: qsTr("Thumbnail presentation")
                    controlWidth: 210
                    SettingsComboBox {
                        objectName: "settingsThumbnailPresentation"
                        width: parent.width
                        Accessible.name: qsTr("Thumbnail presentation")
                        model: [qsTr("Complete image"), qsTr("Fill preview frame")]
                        selectedIndex: root.settingsController && root.settingsController.thumbnailPresentation === "fill" ? 1 : 0
                        onActivated: if (root.settingsController) root.settingsController.thumbnailPresentation = currentIndex === 1 ? "fill" : "fit"
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Show thumbnail format badges")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsShowThumbnailFormatBadges"
                        text: qsTr("Show thumbnail format badges")
                        checked: root.settingsController ? root.settingsController.showThumbnailFormatBadges : true
                        onToggled: if (root.settingsController) root.settingsController.showThumbnailFormatBadges = checked
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Honor EXIF orientation")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsHonorExifOrientation"
                        text: qsTr("Honor EXIF orientation")
                        checked: root.settingsController ? root.settingsController.honorExifOrientation : true
                        onToggled: if (root.settingsController) root.settingsController.honorExifOrientation = checked
                    }
                }
                Rectangle { x: 14; width: parent.width - 28; height: 1; color: Theme.borderSubtle }
                SettingsRow {
                    title: qsTr("Smooth display")
                    controlWidth: 40
                    SettingsToggle {
                        objectName: "settingsSmoothDisplay"
                        text: qsTr("Smooth display")
                        checked: root.settingsController ? root.settingsController.smoothDisplay : true
                        onToggled: if (root.settingsController) root.settingsController.smoothDisplay = checked
                    }
                }
            }
            Item { width: 1; height: 16 }
            SettingsButton {
                id: colorDetails
                text: (checked ? "▾ " : "▸ ") + qsTr("About color processing")
                checkable: true
            }
            Item { width: 1; height: 8; visible: colorDetails.checked }
            BodyText {
                visible: colorDetails.checked
                text: qsTr("Auto follows the color space reported for the window surface. ICC conversion, canvas encoding, and color readouts use the selected display space. A fixed space that does not match your display may change how colors appear. These settings do not modify your source images.")
            }
        }
    }
    Component {
        id: shortcutsPage
        Column {
            width: pageLoader.width
            SettingsHeading { text: qsTr("Customizable shortcuts") }
            Repeater {
                model: root.settingsController ? root.settingsController.shortcutEntries : []
                delegate: SettingsRow {
                    id: shortcutRow
                    required property var modelData
                    title: root.shortcutLabel(modelData.id)
                    description: modelData.id === "settings" ? qsTr("All views")
                        : modelData.id === "rename" ? qsTr("Browse and full screen")
                        : modelData.id === "openFolder" && PlatformInfo.isMacOS && modelData.sequence === "Ctrl+O"
                          ? qsTr("Browse; no selection") : qsTr("Browse")
                    controlWidth: 290
                    Row {
                        width: parent.width
                        spacing: 8
                        ShortcutKeycaps {
                            width: parent.width - editButton.width - (resetButton.visible ? resetButton.width + 8 : 0) - 8
                            anchors.verticalCenter: parent.verticalCenter
                            sequence: shortcutRow.modelData.nativeSequence
                        }
                        SettingsButton {
                            id: resetButton
                            objectName: "resetShortcut-" + shortcutRow.modelData.id
                            visible: !shortcutRow.modelData.isDefault
                            text: qsTr("Reset")
                            Accessible.name: qsTr("Reset shortcut: %1").arg(shortcutRow.title)
                            onClicked: {
                                if (root.settingsController) {
                                    root.settingsController.resetShortcut(shortcutRow.modelData.id)
                                    root.shortcutMessageKind = "resetOne"
                                }
                            }
                        }
                        SettingsButton {
                            id: editButton
                            objectName: "editShortcut-" + shortcutRow.modelData.id
                            text: qsTr("Record")
                            Accessible.name: qsTr("Change shortcut: %1").arg(shortcutRow.title)
                            onClicked: root.beginShortcut(shortcutRow.modelData.id, editButton)
                        }
                    }
                }
            }
            Item { width: 1; height: 16 }
            SettingsButton { text: qsTr("Restore default shortcuts…"); onClicked: resetShortcutsDialog.showConfirmation() }
            Item { width: 1; height: 12 }
            SettingsNotice { text: root.shortcutMessage; severity: "success" }
            Item { width: 1; height: 16 }
            SettingsButton {
                id: fixedShortcutsToggle
                objectName: "fixedShortcutsToggle"
                text: (checked ? "▾ " : "▸ ") + qsTr("Fixed shortcuts")
                checkable: true
            }
            Column {
                width: parent.width
                visible: fixedShortcutsToggle.checked
                Item { width: 1; height: 12 }
                BodyText {
                    width: parent.width
                    text: qsTr("These keys follow the current platform and cannot be changed here. Shortcuts apply in the contexts shown; text fields keep their editing keys.")
                }
                Repeater {
                    model: root.fixedShortcutGroups
                    delegate: Column {
                        required property var modelData
                        width: parent.width
                        Item { width: 1; height: 16 }
                        SettingsHeading { text: parent.modelData.title }
                        Repeater {
                            model: parent.modelData.entries
                            delegate: ShortcutReferenceRow { required property var modelData; entry: modelData }
                        }
                    }
                }
            }
        }
    }
    Component {
        id: diagnosticsPage
        DiagnosticsPage { width: pageLoader.width; settingsController: root.settingsController; diagnostics: root.diagnostics }
    }

    Popup {
        id: shortcutRecorder
        objectName: "shortcutRecorder"
        parent: Overlay.overlay
        width: Math.min(440, parent ? parent.width - 48 : 440)
        height: recorderContent.implicitHeight + 40
        x: parent ? (parent.width - width) / 2 : 0
        y: parent ? (parent.height - height) / 2 : 0
        modal: true
        focus: true
        padding: 20
        closePolicy: Popup.CloseOnEscape
        Overlay.modal: Rectangle { color: Theme.overlay }
        background: Rectangle {
            color: Theme.paperWhite
            radius: Theme.popupRadius
            border.color: Theme.borderStrong
            border.width: Theme.popupBorderWidth
        }
        onClosed: {
            if (root.shortcutReturnFocus)
                root.shortcutReturnFocus.forceActiveFocus()
            else
                pageFlickable.forceActiveFocus()
        }
        contentItem: Column {
            id: recorderContent
            spacing: 14
            Text { width: parent.width; text: root.shortcutLabel(root.recordingAction); color: Theme.graphiteInk; font.family: Theme.uiFont; font.pixelSize: 18; font.weight: Theme.emphasisFontWeight; wrapMode: Text.Wrap }
            BodyText { text: qsTr("Press the keys you want to use, then click Save. Esc cancels.") }
            Rectangle {
                id: captureArea
                objectName: "shortcutCaptureArea"
                width: parent.width
                height: 64
                focus: true
                activeFocusOnTab: true
                radius: Theme.radius
                color: Theme.raisedSurface
                border.width: activeFocus ? 2 : 1
                border.color: activeFocus ? Theme.probeBlue : Theme.opticalGray
                Accessible.role: Accessible.EditableText
                Accessible.name: qsTr("Record keyboard shortcut")
                Text { anchors.centerIn: parent; text: root.candidateLabel || qsTr("Press a shortcut"); color: root.candidateLabel ? Theme.graphiteInk : Theme.mutedInk; font.family: Theme.monoFont; font.pixelSize: 16 }
                MouseArea { anchors.fill: parent; onClicked: captureArea.forceActiveFocus() }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Escape) {
                        event.accepted = true
                        shortcutRecorder.close()
                        return
                    }
                    // Allow Tab / Shift+Tab focus traversal out of the capture area so keyboard users are not trapped.
                    if ((event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) &&
                            (event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) === 0) {
                        event.accepted = false
                        return
                    }
                    event.accepted = true
                    if (event.isAutoRepeat || !root.settingsController) return
                    const candidate = root.settingsController.shortcutSequenceForKey(event.key, event.modifiers)
                    if (!candidate.sequence) return
                    root.candidateSequence = candidate.sequence
                    root.candidateLabel = candidate.nativeSequence
                    const validation = root.settingsController.validateShortcut(root.recordingAction, candidate.sequence)
                    root.shortcutValidationResult = validation
                }
            }
            SettingsNotice { text: root.shortcutError; severity: "error" }
            Row {
                anchors.right: parent.right
                spacing: 8
                SettingsButton { text: qsTr("Cancel"); onClicked: shortcutRecorder.close() }
                SettingsButton {
                    objectName: "saveShortcutButton"
                    text: qsTr("Save")
                    primary: true
                    enabled: root.candidateSequence.length > 0 && root.shortcutError.length === 0
                    onClicked: root.saveShortcut()
                }
            }
        }
    }
    AppConfirmDialog {
        id: resetShortcutsDialog
        objectName: "resetShortcutsDialog"
        parent: Overlay.overlay
        dialogTitle: qsTr("Restore default shortcuts?")
        message: qsTr("Your custom keyboard shortcuts will be replaced with the defaults.")
        confirmText: qsTr("Restore")
        onConfirmed: {
            if (root.settingsController) root.settingsController.resetShortcuts()
            root.shortcutMessageKind = "resetAll"
            close()
        }
    }
    AppConfirmDialog {
        id: restoreDialog
        objectName: "settingsRestoreDialog"
        parent: Overlay.overlay
        dialogTitle: qsTr("Restore default settings?")
        message: qsTr("Language, theme, color, shortcuts, updates, diagnostics, startup, and file operation preferences will be reset. Your image files are not changed.")
        confirmText: qsTr("Restore")
        onConfirmed: {
            if (root.settingsController) root.settingsController.restoreDefaults()
            root.generalMessageKind = "restored"
            close()
        }
    }
}
