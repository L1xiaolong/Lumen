pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

Item {
    id: root
    objectName: "comparePage"

    required property var controller
    property var undoController: null
    property var settingsController: null
    property bool smoothDisplay: (!settingsController ||
                                  settingsController.smoothDisplay === undefined)
                                 ? true : settingsController.smoothDisplay
    property bool externalModalVisible: false
    property var paths: []
    property var pixelValues: []
    property bool hasPixelSample: false
    property string transientMessage: ""
    property bool transientError: false
    property int selectedSlot: 0
    property bool slotFocusVisible: false
    readonly property string studioIconPrefix: "image://icons/dark/"
    property real titleBarHeight: Theme.toolbarHeight
    property real captionButtonsWidth: 0
    readonly property rect titleBarLeftControls: Qt.rect(leftGroup.x, 0,
                                                       leftGroup.width + 8, toolbar.height)
    readonly property rect titleBarCenterControls: Qt.rect(centerGroup.x - 4, 0,
                                                         centerGroup.width + 8, toolbar.height)
    readonly property rect titleBarRightControls: Qt.rect(rightGroup.x - 8, 0,
                                                        rightGroup.width + 16, toolbar.height)
    readonly property var comparisonCanvas: comparisonCanvasLoader.item
    readonly property int activeHudCount:
        (root.controller.fileInformationVisible ? 1 : 0) +
        (root.controller.exifVisible ? 1 : 0) +
        (root.controller.histogramVisible ? 1 : 0) +
        (root.controller.pixelValueVisible ? 1 : 0) +
        (root.controller.thumbnailVisible ? 1 : 0)

    function slotColor(slot) {
        return Theme.slotAccent(slot)
    }

    function flashSlotFocus(slot) {
        selectedSlot = slot
        if (paths.length > 1 && controller && controller.presentationMode === 0) {
            slotFocusVisible = true
            slotFocusTimer.restart()
        } else {
            slotFocusVisible = false
            slotFocusTimer.stop()
        }
    }

    Timer {
        id: slotFocusTimer
        interval: 1400
        onTriggered: root.slotFocusVisible = false
    }

    signal closeRequested()

    function setSmoothDisplay(enabled) {
        if (root.settingsController && root.settingsController.smoothDisplay !== undefined)
            root.settingsController.smoothDisplay = enabled
        else
            root.smoothDisplay = enabled
    }

    function open(selectedPaths) {
        paths = selectedPaths
        pixelValues = []
        hasPixelSample = false
        transientMessage = ""
        transientError = false
        selectedSlot = 0
        slotFocusVisible = selectedPaths.length > 1
        if (slotFocusVisible) slotFocusTimer.restart()
        else slotFocusTimer.stop()
        root.controller.setHoldCandidate(false)
        root.controller.setPresentationMode(0)
        root.controller.setSplitAmount(0.5)
        root.controller.setSynchronized(true)
        root.controller.setPaths(selectedPaths)
        root.controller.fitAll()
        if (root.controller.pixelValueVisible)
            initializePixelPlaceholders()
        forceActiveFocus()
    }

    function initializePixelPlaceholders() {
        root.controller.clearPixelTexts()
        hasPixelSample = false
        pixelValues = []
    }

    function showTransientMessage(message, isError) {
        transientMessage = message
        transientError = isError
        transientMessageTimer.restart()
    }

    function comparisonFileText(slot, navigationData) {
        const currentRevision = root.controller.revision
        const fileText = root.controller.fileText(slot) || qsTr("Loading…")
        return fileText + " · " + (navigationData.zoom || "—%")
    }

    function comparisonExifText(slot) {
        const currentRevision = root.controller.revision
        return root.controller.cameraText(slot)
    }

    function comparisonColumns() {
        return root.paths.length === 4 ? 2 : Math.max(1, root.paths.length)
    }

    function comparisonRows() {
        return root.paths.length === 4 ? 2 : 1
    }

    function cellX(slot, availableWidth) {
        if (root.controller.presentationMode !== 0)
            return 0
        const columns = comparisonColumns()
        const availableCellWidth = (availableWidth - 1 * (columns - 1)) / columns
        return (slot % columns) * (availableCellWidth + 1)
    }

    function cellY(slot, availableHeight) {
        if (root.controller.presentationMode !== 0)
            return 0
        const rows = comparisonRows()
        const availableCellHeight = (availableHeight - 1 * (rows - 1)) / rows
        return Math.floor(slot / comparisonColumns()) * (availableCellHeight + 1)
    }

    function cellWidth(availableWidth) {
        if (root.controller.presentationMode !== 0)
            return availableWidth
        return (availableWidth - 1 * (comparisonColumns() - 1)) / comparisonColumns()
    }

    function cellHeight(availableHeight) {
        if (root.controller.presentationMode !== 0)
            return availableHeight
        return (availableHeight - 1 * (comparisonRows() - 1)) / comparisonRows()
    }

    function requestHistograms() {
        for (let slot = 0; slot < root.paths.length; ++slot)
            root.controller.requestHistogram(slot)
    }

    ShortcutContext { id: shortcutContext; targetWindow: root.Window.window }
    readonly property bool hasBlockingModal: false
    readonly property bool imageShortcutsEnabled: root.visible && !externalModalVisible &&
        !shortcutContext.textInputFocused
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Esc"; onActivated: root.closeRequested() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "F"; onActivated: root.controller.fitAll() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "1"; onActivated: root.controller.actualPixelsAll() }
    Shortcut {
        enabled: root.imageShortcutsEnabled && !!root.undoController && root.undoController.canUndoOperation
        sequences: [StandardKey.Undo]
        onActivated: root.undoController.undoOperation()
    }
    Shortcut {
        sequences: PlatformInfo.redoSequences
        enabled: root.imageShortcutsEnabled && !!root.undoController && root.undoController.canRedoOperation
        onActivated: root.undoController.redoOperation()
    }
    Connections {
        target: root.undoController
        function onUndoOperationFinished(message, failed) {
            if (root.visible) root.showTransientMessage(message, failed)
        }
    }
    Keys.onPressed: function(event) {
        if (root.imageShortcutsEnabled && event.key === Qt.Key_B && event.modifiers === Qt.NoModifier && !event.isAutoRepeat) {
            root.controller.setHoldCandidate(true)
            event.accepted = true
        }
    }
    Keys.onReleased: function(event) {
        if (event.key === Qt.Key_B && root.controller.holdCandidate && !event.isAutoRepeat) {
            root.controller.setHoldCandidate(false)
            event.accepted = true
        }
    }

    Connections {
        target: root.controller

        function onPathsChanged() {
            root.paths = root.controller.paths
            root.selectedSlot = Math.min(root.selectedSlot, Math.max(0, root.paths.length - 1))
            if (root.controller.pixelValueVisible) root.initializePixelPlaceholders()
        }

        function onFrameChanged(slot, fullResolution) {
            if (root.controller.histogramVisible)
                root.controller.requestHistogram(slot)
        }

        function onHistogramVisibleChanged() {
            if (root.controller.histogramVisible)
                root.requestHistograms()
        }

        function onPixelValueVisibleChanged() {
            if (root.controller.pixelValueVisible && !root.hasPixelSample)
                root.initializePixelPlaceholders()
        }

        function onPixelTextsChanged(sourceSlot, pixel) {
            if (root.controller.pixelValueVisible) {
                root.hasPixelSample = true
                root.pixelValues = root.controller.pixelTexts(sourceSlot, pixel.x, pixel.y)
            }
        }

        function onRotationFinished(slot, path, error) {
            if (error.length > 0) root.showTransientMessage(error, true)
            else root.showTransientMessage(qsTr("Image rotated and saved"), false)
        }
    }

    Connections {
        target: root.Window.window

        function onActiveChanged() {
            if (root.Window.window && !root.Window.window.active)
                root.controller.setHoldCandidate(false)
        }
    }

    Timer {
        id: transientMessageTimer
        interval: 3000
        onTriggered: root.transientMessage = ""
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.canvasBackground
    }

    Rectangle {
        id: toolbar
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.titleBarHeight
        color: Theme.studioToolbar

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.studioDivider
        }

        // Left zone: Back button + comparison context summary pill
        RowLayout {
            id: leftGroup
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            Button {
                id: backButton
                objectName: "compareBackButton"
                Layout.preferredHeight: 30
                Layout.preferredWidth: backRow.implicitWidth + 16
                padding: 0
                hoverEnabled: true
                Accessible.name: qsTr("Back to browse")
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: qsTr("Back to browse") + " · Esc"
                ToolTip.delay: 500
                onClicked: root.closeRequested()
                background: Rectangle {
                    radius: 6
                    color: backButton.down ? "#2F2F38" : backButton.hovered ? "#24242C" : "transparent"
                    border.width: backButton.visualFocus ? 1 : 0
                    border.color: Theme.accent
                }
                contentItem: Item {
                    Row {
                        id: backRow
                        anchors.centerIn: parent
                        spacing: 5
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 16
                            height: 16
                            source: root.studioIconPrefix + "back.svg"
                            sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Back")
                            color: "#E8E8EE"
                            font.family: Theme.uiFont
                            font.pixelSize: 13
                            font.weight: Theme.emphasisFontWeight
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: escLabel.implicitWidth + 8
                            height: 16
                            radius: 4
                            color: "#22222A"
                            border.width: 1
                            border.color: "#32323E"
                            Text {
                                id: escLabel
                                anchors.centerIn: parent
                                text: "Esc"
                                color: "#8E8E99"
                                font.family: Theme.monoFont
                                font.pixelSize: 10
                            }
                        }
                    }
                }
            }

            Rectangle {
                visible: root.width >= 960
                Layout.preferredHeight: 22
                Layout.preferredWidth: summaryLabel.implicitWidth + 14
                radius: 5
                color: "#1C1C22"
                border.width: 1
                border.color: "#282831"
                Text {
                    id: summaryLabel
                    anchors.centerIn: parent
                    text: root.controller.presentationMode === 1
                          ? qsTr("%1 images · Split").arg(root.paths.length)
                          : (root.controller.synchronized
                             ? qsTr("%1 images · Synced").arg(root.paths.length)
                             : qsTr("%1 images · Free pan").arg(root.paths.length))
                    color: "#9E9EA8"
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                }
            }
        }

        // Center zone: Presentation mode segmented pill + Fit/1:1 + Sync
        RowLayout {
            id: centerGroup
            readonly property real minX: leftGroup.x + leftGroup.width + 10
            readonly property real maxX: rightGroup.x - 10
            readonly property real availableWidth: Math.max(0, maxX - minX)
            width: Math.min(implicitWidth, availableWidth)
            clip: width < implicitWidth
            x: Math.max(minX, Math.min(maxX - width, (parent.width - root.captionButtonsWidth - width) / 2))
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            Rectangle {
                Layout.preferredHeight: 30
                Layout.preferredWidth: modeSegRow.implicitWidth + 4
                radius: 8
                color: "#1D1D23"
                border.width: 1
                border.color: "#2B2B34"

                Row {
                    id: modeSegRow
                    anchors.centerIn: parent
                    spacing: 2

                    Button {
                        id: sideBySideBtn
                        readonly property bool active: root.controller.presentationMode === 0
                        height: 26
                        width: sbsRow.implicitWidth + 14
                        padding: 0
                        hoverEnabled: true
                        Accessible.name: qsTr("Side by side")
                        Accessible.checkable: true
                        Accessible.checked: active
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Side by side · Hold %1 while zooming or panning to adjust one image")
                            .arg(PlatformInfo.modifierKeyLabel)
                        ToolTip.delay: 500
                        onClicked: root.controller.setPresentationMode(0)
                        background: Rectangle {
                            radius: 5
                            color: sideBySideBtn.active ? "#2E2E3A"
                                 : sideBySideBtn.hovered ? "#25252E" : "transparent"
                            border.width: sideBySideBtn.visualFocus ? 1 : 0
                            border.color: Theme.accent
                        }
                        contentItem: Item {
                            Row {
                                id: sbsRow
                                anchors.centerIn: parent
                                spacing: 5
                                Image {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 15; height: 15
                                    source: root.studioIconPrefix + "side-by-side.svg"
                                    sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: root.width >= 1120
                                    text: qsTr("Side by side")
                                    color: sideBySideBtn.active ? "#F4F4F6" : "#9E9EA8"
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                    font.weight: sideBySideBtn.active ? Theme.emphasisFontWeight : Font.Normal
                                }
                            }
                        }
                    }

                    Button {
                        id: splitModeBtn
                        readonly property bool active: root.controller.presentationMode === 1
                        height: 26
                        width: splitRow.implicitWidth + 14
                        padding: 0
                        enabled: root.paths.length === 2
                        opacity: enabled ? 1.0 : 0.42
                        hoverEnabled: true
                        Accessible.name: qsTr("Vertical split")
                        Accessible.checkable: true
                        Accessible.checked: active
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Vertical split")
                        ToolTip.delay: 500
                        onClicked: root.controller.setPresentationMode(1)
                        background: Rectangle {
                            radius: 5
                            color: splitModeBtn.active ? "#2E2E3A"
                                 : splitModeBtn.hovered ? "#25252E" : "transparent"
                            border.width: splitModeBtn.visualFocus ? 1 : 0
                            border.color: Theme.accent
                        }
                        contentItem: Item {
                            Row {
                                id: splitRow
                                anchors.centerIn: parent
                                spacing: 5
                                Image {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 15; height: 15
                                    source: root.studioIconPrefix + "split-vertical.svg"
                                    sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: root.width >= 1120
                                    text: qsTr("Split")
                                    color: splitModeBtn.active ? "#F4F4F6" : "#9E9EA8"
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                    font.weight: splitModeBtn.active ? Theme.emphasisFontWeight : Font.Normal
                                }
                            }
                        }
                    }

                    Button {
                        id: holdCandidateBtn
                        readonly property bool active: root.controller.holdCandidate
                        height: 26
                        width: holdRow.implicitWidth + 14
                        padding: 0
                        enabled: root.paths.length === 2 && root.controller.presentationMode === 0
                        opacity: enabled ? 1.0 : 0.42
                        hoverEnabled: true
                        Accessible.name: qsTr("Hold to preview")
                        Accessible.checkable: true
                        Accessible.checked: active
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Hold to preview the second image")
                        ToolTip.delay: 500
                        onPressed: root.controller.setHoldCandidate(true)
                        onReleased: root.controller.setHoldCandidate(false)
                        onCanceled: root.controller.setHoldCandidate(false)
                        background: Rectangle {
                            radius: 5
                            color: holdCandidateBtn.active ? "#2B2F52"
                                 : holdCandidateBtn.hovered ? "#25252E" : "transparent"
                            border.width: holdCandidateBtn.visualFocus ? 1 : 0
                            border.color: Theme.accent
                        }
                        contentItem: Item {
                            Row {
                                id: holdRow
                                anchors.centerIn: parent
                                spacing: 5
                                Image {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 15; height: 15
                                    source: root.studioIconPrefix + "cover.svg"
                                    sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: root.width >= 820
                                    text: qsTr("Hold to preview")
                                    color: holdCandidateBtn.active ? "#B4BAFF" : "#9E9EA8"
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                    font.weight: holdCandidateBtn.active ? Theme.emphasisFontWeight : Font.Normal
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                implicitWidth: 1
                implicitHeight: 18
                color: Theme.studioDivider
            }

            AppIconButton {
                controlSize: 30
                renderedIconSize: 16
                forceDark: true
                iconSource: root.studioIconPrefix + "fit.svg"
                toolTipText: qsTr("Fit all images")
                shortcutText: "F"
                onClicked: root.controller.fitAll()
            }
            AppIconButton {
                controlSize: 30
                renderedIconSize: 16
                forceDark: true
                iconSource: root.studioIconPrefix + "actual-size.svg"
                toolTipText: qsTr("100% (1:1)")
                shortcutText: "1"
                onClicked: root.controller.actualPixelsAll()
            }

            Button {
                id: syncButton
                objectName: "compareSynchronizedButton"
                readonly property bool active: root.controller.synchronized
                Layout.preferredHeight: 30
                Layout.preferredWidth: syncRow.implicitWidth + 14
                padding: 0
                hoverEnabled: true
                Accessible.name: qsTr("Sync")
                Accessible.checkable: true
                Accessible.checked: active
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: qsTr("Synchronize zoom and pan · Hold %1 to adjust one image")
                    .arg(PlatformInfo.modifierKeyLabel)
                ToolTip.delay: 500
                onClicked: root.controller.setSynchronized(!root.controller.synchronized)
                background: Rectangle {
                    radius: 6
                    color: syncButton.active
                           ? (syncButton.hovered ? "#343966" : "#2A2E52")
                           : (syncButton.hovered ? "#25252E" : "transparent")
                    border.width: syncButton.visualFocus || syncButton.active ? 1 : 0
                    border.color: syncButton.visualFocus ? Theme.accent : "#4B5399"
                }
                contentItem: Item {
                    Row {
                        id: syncRow
                        anchors.centerIn: parent
                        spacing: 5
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 15; height: 15
                            source: root.studioIconPrefix + "sync.svg"
                            sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Sync")
                            color: syncButton.active ? "#C4C9FF" : "#9E9EA8"
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                            font.weight: syncButton.active ? Theme.emphasisFontWeight : Font.Normal
                        }
                    }
                }
            }
        }

        // Right zone: HUD & Tools popover
        RowLayout {
            id: rightGroup
            anchors.right: parent.right
            anchors.rightMargin: 10 + root.captionButtonsWidth
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5

            Button {
                id: hudMenuButton
                objectName: "compareHudMenuButton"
                Layout.preferredHeight: 30
                Layout.preferredWidth: hudBtnRow.implicitWidth + 16
                padding: 0
                hoverEnabled: true
                Accessible.name: qsTr("HUD")
                Accessible.checkable: true
                Accessible.checked: hudPopup.visible
                ToolTip.visible: (hovered || visualFocus) && !hudPopup.visible
                ToolTip.text: qsTr("HUD overlays, smooth display & rotate tools")
                ToolTip.delay: 500
                onClicked: {
                    if (hudPopup.visible) hudPopup.close()
                    else hudPopup.open()
                }
                background: Rectangle {
                    radius: 6
                    color: hudPopup.visible ? "#2E2E3A"
                         : hudMenuButton.hovered ? "#24242C" : "#1D1D23"
                    border.width: 1
                    border.color: hudMenuButton.visualFocus ? Theme.accent
                                : hudPopup.visible ? "#4B5399" : "#2B2B34"
                }
                contentItem: Item {
                    Row {
                        id: hudBtnRow
                        anchors.centerIn: parent
                        spacing: 5
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 15; height: 15
                            source: root.studioIconPrefix + "histogram.svg"
                            sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("HUD")
                            color: "#E8E8EE"
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                            font.weight: Theme.emphasisFontWeight
                        }
                        Rectangle {
                            visible: root.activeHudCount > 0
                            anchors.verticalCenter: parent.verticalCenter
                            width: 16
                            height: 16
                            radius: 8
                            color: "#2E335A"
                            Text {
                                anchors.centerIn: parent
                                text: String(root.activeHudCount)
                                color: "#B4BAFF"
                                font.family: Theme.monoFont
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                            }
                        }
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 10; height: 10
                            source: root.studioIconPrefix + "chevron-down.svg"
                            sourceSize: Theme.iconSourceSize(10, 10, Screen.devicePixelRatio)
                            opacity: 0.7
                        }
                    }
                }
            }
        }
    }

    // Dark Studio HUD & Transform Popover
    Popup {
        id: hudPopup
        parent: hudMenuButton
        x: Math.max(-rightGroup.x - hudMenuButton.x + 8, hudMenuButton.width - width)
        y: hudMenuButton.height + 6
        width: 244
        padding: 8
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        onClosed: Qt.callLater(function() { if (root.visible) root.forceActiveFocus() })
        background: Rectangle {
            radius: 10
            color: "#18181D"
            border.width: 1
            border.color: "#2C2C36"
        }
        contentItem: Column {
            spacing: 3

            component HudToggleRow: Button {
                id: hudRowBtn
                property string iconName: ""
                property bool active: false
                width: parent ? parent.width : 228
                height: 30
                padding: 0
                hoverEnabled: true
                background: Rectangle {
                    radius: 6
                    color: hudRowBtn.down ? "#2B2B34" : hudRowBtn.hovered ? "#23232B" : "transparent"
                }
                contentItem: Item {
                    Image {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 15; height: 15
                        source: hudRowBtn.iconName.length > 0 ? root.studioIconPrefix + hudRowBtn.iconName : ""
                        sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                        opacity: hudRowBtn.active ? 1.0 : 0.65
                    }
                    Text {
                        x: 31
                        anchors.right: toggleIndicator.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: hudRowBtn.text
                        color: hudRowBtn.active ? "#F4F4F6" : "#A6A6B2"
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        id: toggleIndicator
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 28
                        height: 16
                        radius: 8
                        color: hudRowBtn.active ? Theme.accent : "#2C2C36"
                        Rectangle {
                            x: hudRowBtn.active ? parent.width - width - 2 : 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            radius: 6
                            color: "#FFFFFF"
                            Behavior on x { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
                        }
                    }
                }
            }

            Text {
                leftPadding: 8
                topPadding: 2
                bottomPadding: 2
                text: qsTr("OVERLAYS")
                color: "#9898A6"
                font.family: Theme.uiFont
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }

            HudToggleRow {
                iconName: "info.svg"
                text: qsTr("File information")
                active: root.controller.fileInformationVisible
                onClicked: root.controller.setFileInformationVisible(!active)
            }
            HudToggleRow {
                iconName: "exif.svg"
                text: qsTr("EXIF information")
                active: root.controller.exifVisible
                onClicked: root.controller.setExifVisible(!active)
            }
            HudToggleRow {
                iconName: "histogram.svg"
                text: qsTr("Luma histogram")
                active: root.controller.histogramVisible
                onClicked: root.controller.setHistogramVisible(!active)
            }
            HudToggleRow {
                iconName: "pixel-probe.svg"
                text: qsTr("Pixel values")
                active: root.controller.pixelValueVisible
                onClicked: root.controller.setPixelValueVisible(!active)
            }
            HudToggleRow {
                objectName: "compareThumbnailButton"
                iconName: "thumbnail-preview.svg"
                text: qsTr("Thumbnail")
                active: root.controller.thumbnailVisible
                onClicked: root.controller.setThumbnailVisible(!active)
            }

            Rectangle {
                width: parent.width
                height: 1
                color: "#26262F"
            }

            HudToggleRow {
                objectName: "compareSmoothDisplayButton"
                iconName: "smooth-display.svg"
                text: qsTr("Smooth display")
                active: root.smoothDisplay
                onClicked: root.setSmoothDisplay(!root.smoothDisplay)
            }

            Rectangle {
                width: parent.width
                height: 1
                color: "#26262F"
            }

            Item {
                width: parent.width
                height: 32
                Text {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Rotate selected image")
                    color: "#A6A6B2"
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                }
                Row {
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
                    readonly property bool slotEditable: {
                        const rev = root.controller.revision
                        return root.paths.length > 0 && root.controller.canRotateSlot(root.selectedSlot)
                    }
                    AppIconButton {
                        objectName: "compareRotateCounterClockwiseButton"
                        controlSize: 26
                        renderedIconSize: 15
                        forceDark: true
                        enabled: parent.slotEditable
                        iconSource: root.studioIconPrefix + "rotate-ccw-square.svg"
                        toolTipText: parent.slotEditable
                                     ? qsTr("Rotate selected image 90° counterclockwise")
                                     : qsTr("This format is read-only and cannot be rotated")
                        onClicked: {
                            const error = root.controller.rotateCounterClockwise(root.selectedSlot)
                            if (error.length > 0) root.showTransientMessage(error, true)
                        }
                    }
                    AppIconButton {
                        objectName: "compareRotateClockwiseButton"
                        controlSize: 26
                        renderedIconSize: 15
                        forceDark: true
                        enabled: parent.slotEditable
                        iconSource: root.studioIconPrefix + "rotate-cw-square.svg"
                        toolTipText: parent.slotEditable
                                     ? qsTr("Rotate selected image 90° clockwise")
                                     : qsTr("This format is read-only and cannot be rotated")
                        onClicked: {
                            const error = root.controller.rotateClockwise(root.selectedSlot)
                            if (error.length > 0) root.showTransientMessage(error, true)
                        }
                    }
                }
            }
        }
    }

    Item {
        id: stage
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        clip: true

        Loader {
            id: comparisonCanvasLoader
            anchors.fill: parent
            active: root.visible
            source: Qt.resolvedUrl("../Mvp/ProductionCompareCanvas.qml")
            onLoaded: {
                const canvas = root.comparisonCanvas
                if (canvas) {
                    canvas.controller = root.controller
                    canvas.settingsController = root.settingsController
                }
            }
        }

        Connections {
            target: root.comparisonCanvas
            ignoreUnknownSignals: true
            function onPixelHovered(sourceSlot, pixel, valueText, valid) {
                if (valid) {
                    root.hasPixelSample = true
                    root.pixelValues = root.controller.pixelTexts(sourceSlot, pixel.x, pixel.y)
                } else {
                    root.initializePixelPlaceholders()
                }
            }
            function onSlotActivated(slot) {
                root.flashSlotFocus(slot)
                Qt.callLater(function() { if (root.visible && !hudPopup.visible) root.forceActiveFocus() })
            }
        }

        Rectangle {
            visible: root.controller.presentationMode === 0 && root.comparisonColumns() > 1
            x: root.cellWidth(parent.width)
            width: 1
            height: parent.height
            color: Theme.studioDivider
        }
        Rectangle {
            visible: root.controller.presentationMode === 0 && root.paths.length === 3
            x: root.cellWidth(parent.width) * 2 + 1
            width: 1
            height: parent.height
            color: Theme.studioDivider
        }
        Rectangle {
            visible: root.controller.presentationMode === 0 && root.paths.length === 4
            y: root.cellHeight(parent.height)
            width: parent.width
            height: 1
            color: Theme.studioDivider
        }
        Item {
            visible: root.controller.presentationMode === 1 && root.paths.length === 2
            x: root.comparisonCanvas ? root.comparisonCanvas.dividerPosition - 12 : -12
            width: 24
            height: parent.height
            z: 25

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 2
                height: parent.height
                color: "#80000000"
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: "#CCFFFFFF"
                }
            }

            Rectangle {
                anchors.centerIn: parent
                width: 22
                height: 36
                radius: 11
                color: Theme.inspectionOverlay
                border.width: 1
                border.color: Theme.inspectionOverlayBorder
                Row {
                    anchors.centerIn: parent
                    spacing: 3
                    Rectangle { width: 1.5; height: 14; radius: 0.75; color: Theme.inspectionText }
                    Rectangle { width: 1.5; height: 14; radius: 0.75; color: Theme.inspectionText }
                }
            }
        }

        Repeater {
            model: root.paths

            delegate: Item {
                id: comparisonCell

                required property int index
                readonly property int displayedSlot: root.controller.holdCandidate && index === 0 ? 1 : index
                readonly property bool splitMode: root.controller.presentationMode === 1
                readonly property string cellError: {
                    const rev = root.controller.revision
                    return root.controller.slotError(displayedSlot)
                }
                readonly property bool cellLoading: {
                    const rev = root.controller.revision
                    return root.controller.slotLoading(displayedSlot)
                }
                property var navigationData: {
                    if (!root.comparisonCanvas)
                        return { "visible": false }
                    const currentNavigationRevision = root.comparisonCanvas.navigationRevision
                    return root.comparisonCanvas.navigationState(comparisonCell.index)
                }

                x: splitMode ? 0 : root.cellX(comparisonCell.index, stage.width)
                y: root.cellY(comparisonCell.index, stage.height)
                width: splitMode ? stage.width : root.cellWidth(stage.width)
                height: root.cellHeight(stage.height)
                visible: root.controller.presentationMode === 0
                         || (root.controller.presentationMode === 1
                             && comparisonCell.index < 2)
                clip: true

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 2
                    border.color: root.slotColor(comparisonCell.displayedSlot)
                    opacity: !comparisonCell.splitMode && root.slotFocusVisible && root.selectedSlot === comparisonCell.index ? 0.9 : 0.0
                    visible: opacity > 0.01
                    Behavior on opacity { NumberAnimation { duration: 280; easing.type: Easing.OutCubic } }
                    z: 20
                }

                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 8
                    visible: root.controller.holdCandidate && comparisonCell.index === 0
                    width: candidateLabel.implicitWidth + 12
                    height: 20
                    radius: 4
                    color: Theme.inspectionOverlay
                    border.width: 1
                    border.color: Theme.inspectionOverlayBorder
                    z: 21
                    Text {
                        id: candidateLabel
                        anchors.centerIn: parent
                        text: qsTr("Preview")
                        color: Theme.inspectionAccentText
                        font.family: Theme.uiFont
                        font.pixelSize: Theme.metadataFontSize
                        font.weight: Theme.emphasisFontWeight
                    }
                }

                ViewportMinimap {
                    objectName: "compareNavigationOverlay_" + comparisonCell.index
                    visible: root.controller.thumbnailVisible
                             && comparisonCell.navigationData.visible === true
                             && (!comparisonCell.splitMode || comparisonCell.index === 0)
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                    width: comparisonCell.navigationData.width || 0
                    height: comparisonCell.navigationData.height || 0
                    path: root.paths[comparisonCell.displayedSlot] || ""
                    smoothDisplay: root.smoothDisplay
                    viewportRectangles: [comparisonCell.navigationData.viewport || Qt.rect(0, 0, 0, 0)]
                }

                Column {
                    readonly property bool alignRight: comparisonCell.splitMode && comparisonCell.index === 1
                    readonly property real maxHudWidth: comparisonCell.splitMode
                        ? Math.max(0, stage.width * 0.46 - 16)
                        : Math.max(0, comparisonCell.width - 16)
                    anchors.left: alignRight ? undefined : parent.left
                    anchors.right: alignRight ? parent.right : undefined
                    anchors.top: parent.top
                    anchors.margins: 8
                    spacing: Theme.unit

                    ImageReadout {
                        objectName: "compareFileInformation_" + comparisonCell.index
                        anchors.right: parent.alignRight ? parent.right : undefined
                        visible: root.controller.fileInformationVisible
                        width: Math.min(implicitWidth, parent.maxHudWidth)
                        text: root.comparisonFileText(comparisonCell.displayedSlot,
                                                      comparisonCell.navigationData)
                        elide: Text.ElideRight
                    }

                    ImageReadout {
                        objectName: "compareExifInformation_" + comparisonCell.index
                        anchors.right: parent.alignRight ? parent.right : undefined
                        visible: root.controller.exifVisible
                        width: Math.min(implicitWidth, parent.maxHudWidth)
                        text: root.comparisonExifText(comparisonCell.displayedSlot)
                        elide: Text.ElideRight
                    }

                    CompareLumaHistogram {
                        objectName: "compareLumaHistogram_" + comparisonCell.index
                        anchors.right: parent.alignRight ? parent.right : undefined
                        controller: root.controller
                        visible: root.controller.histogramVisible
                        width: Math.min(implicitWidth, parent.maxHudWidth)
                        height: implicitHeight
                        slot: comparisonCell.displayedSlot

                        Component.onCompleted: {
                            if (visible)
                                request()
                        }
                        onVisibleChanged: {
                            if (visible)
                                request()
                        }
                    }
                }

                Rectangle {
                    visible: comparisonCell.cellLoading || comparisonCell.cellError.length > 0
                    anchors.centerIn: parent
                    width: Math.min(360, Math.max(0, comparisonCell.width - 32))
                    height: statusCol.implicitHeight + 22
                    radius: Theme.popupRadius
                    color: Theme.inspectionOverlay
                    border.width: 1
                    border.color: comparisonCell.cellError.length > 0
                                  ? Theme.dangerBorder : Theme.inspectionOverlayBorder
                    z: 18

                    Column {
                        id: statusCol
                        anchors.centerIn: parent
                        width: parent.width - 24
                        spacing: 4
                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: comparisonCell.cellError.length > 0
                                  ? comparisonCell.cellError
                                  : qsTr("Loading…")
                            color: comparisonCell.cellError.length > 0 ? "#F17A7A" : Theme.inspectionText
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                        }
                    }
                }

                ImageReadout {
                    objectName: "comparePixelValue_" + comparisonCell.index
                    monospace: true
                    visible: root.controller.pixelValueVisible
                             && (!root.hasPixelSample || Boolean(root.pixelValues[comparisonCell.displayedSlot]))
                             && (!comparisonCell.splitMode || comparisonCell.index === 1)
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                    width: Math.min(implicitWidth, Math.max(0, parent.width - 16))
                    text: root.hasPixelSample
                          ? (root.pixelValues[comparisonCell.displayedSlot] || "")
                          : qsTr("Move over an image")
                    elide: Text.ElideRight
                }
            }
        }

        Rectangle {
            visible: root.transientMessage.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.topMargin: 10
            width: Math.min(transientLabel.implicitWidth + 22, Math.max(0, parent.width - 32))
            height: Math.max(28, transientLabel.implicitHeight + 12)
            radius: Theme.popupRadius
            color: root.transientError ? Theme.dangerButton : Theme.inspectionOverlay
            border.width: Theme.popupBorderWidth
            border.color: root.transientError ? Theme.dangerBorder : Theme.inspectionOverlayBorder
            z: 40

            Label {
                id: transientLabel
                anchors.centerIn: parent
                width: Math.min(implicitWidth, Math.max(0, parent.width - 22))
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.transientMessage
                color: "white"
                font.family: Theme.uiFont
                font.pixelSize: Theme.metadataFontSize
            }
        }
    }

    Shortcut {
        enabled: root.imageShortcutsEnabled && !!root.comparisonCanvas
        sequences: ["+", "="]
        onActivated: root.comparisonCanvas.zoomBy(1.25, root.selectedSlot)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && !!root.comparisonCanvas
        sequence: "-"
        onActivated: root.comparisonCanvas.zoomBy(0.8, root.selectedSlot)
    }
}
