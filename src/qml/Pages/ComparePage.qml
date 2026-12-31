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
    property real titleBarHeight: Theme.toolbarHeight
    property real captionButtonsWidth: 0
    readonly property rect titleBarLeftControls: Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarCenterControls: Qt.rect(centerGroup.x - 4, 0,
                                                         centerGroup.width + 8, toolbar.height)
    readonly property rect titleBarRightControls: Qt.rect(0, 0, 0, 0)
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
        if (paths.length > 1) {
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
        const columns = comparisonColumns()
        const availableCellWidth = (availableWidth - 1 * (columns - 1)) / columns
        return (slot % columns) * (availableCellWidth + 1)
    }

    function cellY(slot, availableHeight) {
        const rows = comparisonRows()
        const availableCellHeight = (availableHeight - 1 * (rows - 1)) / rows
        return Math.floor(slot / comparisonColumns()) * (availableCellHeight + 1)
    }

    function cellWidth(availableWidth) {
        return (availableWidth - 1 * (comparisonColumns() - 1)) / comparisonColumns()
    }

    function cellHeight(availableHeight) {
        return (availableHeight - 1 * (comparisonRows() - 1)) / comparisonRows()
    }

    function requestHistograms() {
        for (let slot = 0; slot < root.paths.length; ++slot)
            root.controller.requestHistogram(slot)
    }

    ShortcutContext { id: shortcutContext; targetWindow: root.Window.window }
    readonly property bool hasBlockingModal: false
    readonly property bool imageShortcutsEnabled: root.visible && !externalModalVisible &&
        !hudPopup.visible && !shortcutContext.textInputFocused
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Esc"; onActivated: root.closeRequested() }
    WindowTrashShortcut {
        targetWindow: root.Window.window
        sequences: ["Esc"]
        enabled: root.visible && !root.externalModalVisible && hudPopup.visible
        onActivated: hudPopup.close()
    }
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
        height: root.captionButtonsWidth > 0 ? root.titleBarHeight : 34
        color: Theme.studioToolbar

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.studioDivider
        }

        // Center zone: Comparison actions, zoom controls, and HUD popover
        RowLayout {
            id: centerGroup
            readonly property real maxWidth: Math.max(0, parent.width - root.captionButtonsWidth - 20)
            width: Math.min(implicitWidth, maxWidth)
            clip: width < implicitWidth
            x: Math.max(10, Math.min(parent.width - root.captionButtonsWidth - width - 10,
                                     (parent.width - root.captionButtonsWidth - width) / 2))
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3

            AppIconButton {
                id: holdCandidateBtn
                controlSize: 26
                renderedIconSize: 15
                toggleSemantic: true
                activeState: root.controller.holdCandidate
                enabled: root.paths.length === 2
                iconSource: Theme.iconPrefix + "cover.svg"
                Accessible.name: qsTr("Hold to preview")
                toolTipText: qsTr("Hold to preview the second image")
                shortcutText: "B"
                onPressed: root.controller.setHoldCandidate(true)
                onReleased: root.controller.setHoldCandidate(false)
                onCanceled: root.controller.setHoldCandidate(false)
            }

            AppIconButton {
                id: syncButton
                objectName: "compareSynchronizedButton"
                controlSize: 26
                renderedIconSize: 15
                toggleSemantic: true
                activeState: root.controller.synchronized
                iconSource: Theme.iconPrefix + "sync.svg"
                Accessible.name: qsTr("Sync")
                toolTipText: qsTr("Synchronize zoom and pan · Hold %1 to adjust one image")
                    .arg(PlatformInfo.modifierKeyLabel)
                onClicked: root.controller.setSynchronized(!root.controller.synchronized)
            }

            Rectangle {
                implicitWidth: 1
                implicitHeight: 12
                color: Theme.studioDivider
                Layout.leftMargin: 4
                Layout.rightMargin: 4
            }

            AppIconButton {
                controlSize: 26
                renderedIconSize: 15
                iconSource: Theme.iconPrefix + "fit.svg"
                toolTipText: qsTr("Fit all images")
                shortcutText: "F"
                onClicked: root.controller.fitAll()
            }

            AppIconButton {
                controlSize: 26
                renderedIconSize: 15
                iconSource: Theme.iconPrefix + "actual-size.svg"
                toolTipText: qsTr("100% (1:1)")
                shortcutText: "1"
                onClicked: root.controller.actualPixelsAll()
            }

            Rectangle {
                implicitWidth: 1
                implicitHeight: 12
                color: Theme.studioDivider
                Layout.leftMargin: 4
                Layout.rightMargin: 4
            }

            Item {
                id: hudMenuAnchor
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26

                AppIconButton {
                    id: hudMenuButton
                    objectName: "compareHudMenuButton"
                    anchors.fill: parent
                    controlSize: 26
                    renderedIconSize: 15
                    toggleSemantic: true
                    activeState: hudPopup.visible
                    iconSource: Theme.iconPrefix + "layers.svg"
                    Accessible.name: qsTr("HUD")
                    toolTipText: qsTr("HUD overlays, smooth display & rotate tools")
                    ToolTip.visible: (hovered || visualFocus) && !hudPopup.visible
                    onClicked: {
                        if (hudPopup.visible) hudPopup.close()
                        else hudPopup.open()
                    }
                }

                Rectangle {
                    visible: root.activeHudCount > 0
                    anchors.top: parent.top
                    anchors.right: parent.right
                    width: 13
                    height: 13
                    radius: 6.5
                    color: Theme.primaryButton
                    border.width: 1.5
                    border.color: Theme.studioToolbar
                    Text {
                        anchors.centerIn: parent
                        text: String(root.activeHudCount)
                        color: Theme.primaryButtonText
                        font.family: Theme.monoFont
                        font.pixelSize: 8
                        font.weight: Font.DemiBold
                    }
                }
            }
        }
    }

    // HUD & Transform Popover
    Popup {
        id: hudPopup
        parent: hudMenuButton
        x: Math.max(-centerGroup.x - hudMenuAnchor.x + 8,
                    Math.min(root.width - centerGroup.x - hudMenuAnchor.x - width - 8,
                             (hudMenuButton.width - width) / 2))
        y: hudMenuButton.height + 6
        width: 244
        padding: 8
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        onClosed: Qt.callLater(function() { if (root.visible) root.forceActiveFocus() })
        background: Rectangle {
            radius: 10
            color: Theme.raisedSurface
            border.width: 1
            border.color: Theme.popupBorder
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
                    color: hudRowBtn.down ? Theme.pressedSurface : hudRowBtn.hovered ? Theme.softHover : "transparent"
                }
                contentItem: Item {
                    Image {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 15; height: 15
                        source: hudRowBtn.iconName.length > 0 ? Theme.iconPrefix + hudRowBtn.iconName : ""
                        sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                        opacity: hudRowBtn.active ? 1.0 : 0.65
                    }
                    Text {
                        x: 31
                        anchors.right: toggleIndicator.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: hudRowBtn.text
                        color: hudRowBtn.active ? Theme.graphiteInk : Theme.mutedInk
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
                        color: hudRowBtn.active ? Theme.accent : Theme.opticalGray
                        Rectangle {
                            x: hudRowBtn.active ? parent.width - width - 2 : 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            radius: 6
                            color: hudRowBtn.active ? Theme.primaryButtonText : Theme.raisedSurface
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
                color: Theme.faintInk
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
                color: Theme.borderSubtle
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
                color: Theme.borderSubtle
            }

            Item {
                width: parent.width
                height: 32
                Text {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Rotate selected image")
                    color: Theme.mutedInk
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
                        enabled: parent.slotEditable
                        iconSource: Theme.iconPrefix + "rotate-ccw-square.svg"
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
                        enabled: parent.slotEditable
                        iconSource: Theme.iconPrefix + "rotate-cw-square.svg"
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
            visible: root.comparisonColumns() > 1
            x: root.cellWidth(parent.width)
            width: 1
            height: parent.height
            color: Theme.canvasDivider
        }
        Rectangle {
            visible: root.paths.length === 3
            x: root.cellWidth(parent.width) * 2 + 1
            width: 1
            height: parent.height
            color: Theme.canvasDivider
        }
        Rectangle {
            visible: root.paths.length === 4
            y: root.cellHeight(parent.height)
            width: parent.width
            height: 1
            color: Theme.canvasDivider
        }

        Repeater {
            model: root.paths

            delegate: Item {
                id: comparisonCell

                required property int index
                readonly property int displayedSlot: root.controller.holdCandidate && index === 0 ? 1 : index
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

                x: root.cellX(comparisonCell.index, stage.width)
                y: root.cellY(comparisonCell.index, stage.height)
                width: root.cellWidth(stage.width)
                height: root.cellHeight(stage.height)
                clip: true

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: 2
                    border.color: root.slotColor(comparisonCell.displayedSlot)
                    opacity: root.slotFocusVisible && root.selectedSlot === comparisonCell.index ? 0.9 : 0.0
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
                    readonly property real maxHudWidth: Math.max(0, comparisonCell.width - 16)
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 8
                    spacing: Theme.unit

                    ImageReadout {
                        objectName: "compareFileInformation_" + comparisonCell.index
                        visible: root.controller.fileInformationVisible
                        width: Math.min(implicitWidth, parent.maxHudWidth)
                        text: root.comparisonFileText(comparisonCell.displayedSlot,
                                                      comparisonCell.navigationData)
                        elide: Text.ElideRight
                    }

                    ImageReadout {
                        objectName: "compareExifInformation_" + comparisonCell.index
                        visible: root.controller.exifVisible
                        width: Math.min(implicitWidth, parent.maxHudWidth)
                        text: root.comparisonExifText(comparisonCell.displayedSlot)
                        elide: Text.ElideRight
                    }

                    CompareLumaHistogram {
                        objectName: "compareLumaHistogram_" + comparisonCell.index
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
                            color: comparisonCell.cellError.length > 0 ? Theme.danger : Theme.inspectionText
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
            width: Math.min(480, Math.max(0, stage.width - 32))
            height: Math.max(28, transientLabel.implicitHeight + 12)
            radius: Theme.popupRadius
            color: root.transientError ? Theme.dangerButton : Theme.inspectionOverlay
            border.width: Theme.popupBorderWidth
            border.color: root.transientError ? Theme.dangerBorder : Theme.inspectionOverlayBorder
            z: 40

            Label {
                id: transientLabel
                anchors.centerIn: parent
                width: Math.max(0, parent.width - 22)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.transientMessage
                color: root.transientError ? "#FFFFFF" : Theme.inspectionText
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
