pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import "../Mvp"
import MvpViewQml

Item {
    id: root
    objectName: "fullScreenPage"

    required property var controller
    property var propertiesController: null
    property var rawController: null
    property var settingsController: null
    readonly property string renameShortcut: {
        const revision = settingsController ? settingsController.shortcutsRevision : 0
        return settingsController ? settingsController.shortcutFor("rename") : FileShortcuts.bindings.rename[0]
    }
    property bool externalModalVisible: false
    property bool smoothDisplay: (!settingsController ||
                                  settingsController.smoothDisplay === undefined)
                                 ? true : settingsController.smoothDisplay
    property string iconPrefix: Theme.iconPrefix
    readonly property string studioIconPrefix: "qrc:/icons/ui-dark/"
    property string pixelText: qsTr("Move over the image")
    property bool hasPixelReadout: false
    property bool chromeRevealed: false
    property real lastPointerX: -1
    property real lastPointerY: -1
    property bool topEdgeActive: false
    property bool leftEdgeActive: false
    property bool rightEdgeActive: false
    readonly property bool popupBlockingChrome:
        fullScreenContextMenu.visible || propertiesDialog.visible || renameDialog.visible ||
        trashDialog.visible || (rawDialogLoader.item && rawDialogLoader.item.visible) ||
        frameExportDialog.blockingPopupVisible
    readonly property bool chromeVisible:
        root.visible && !popupBlockingChrome &&
        (chromeRevealed || topEdgeActive || controlBarHover.hovered ||
         prevArrowHover.hovered || nextArrowHover.hovered)
    property string inspectedPath: ""
    property bool fileInformationVisible: true
    property bool thumbnailVisible: true
    property bool pixelValueVisible: true
    readonly property var imageCanvas: canvasLoader.item
    readonly property var panoramaCanvas: panoramaLoader.item
    readonly property bool panoramaActive: root.controller.panoramaEnabled
    readonly property int frameIndex: root.controller.frameIndex
    readonly property int frameCount: root.controller.frameCount
    onFrameIndexChanged: {
        pixelText = qsTr("Move over the image")
        hasPixelReadout = false
    }
    readonly property string imageError: panoramaActive
        ? (panoramaCanvas ? panoramaCanvas.errorText : "") : controller.errorText
    property Item messageParent: root
    property var undoController: null
    property bool loadingMessageVisible: false
    readonly property bool imageLoading: root.visible && root.controller.loading
    onImageLoadingChanged: loadingMessageVisible = false
    onVisibleChanged: {
        if (visible)
            return
        // The menu lives in the window overlay, which stays visible when this page is hidden.
        fullScreenContextMenu.dismiss()
        propertiesDialog.close()
        if (rawDialogLoader.item) rawDialogLoader.item.close()
    }
    signal imageFrameReady()

    Timer {
        interval: 180
        running: root.imageLoading
        onTriggered: root.loadingMessageVisible = true
    }
    readonly property var navigationData: {
        if (!imageCanvas)
            return ({ "visible": false })
        const currentNavigationRevision = imageCanvas.navigationRevision
        return imageCanvas.navigationState(0)
    }
    readonly property string resolutionText:
        controller.imageSize && controller.imageSize.width > 0 && controller.imageSize.height > 0
            ? controller.imageSize.width + "*" + controller.imageSize.height : "—*—"
    readonly property string zoomText: panoramaActive
        ? (panoramaCanvas ? Math.round(panoramaCanvas.horizontalFieldOfView) + "° × "
                            + Math.round(panoramaCanvas.verticalFieldOfView) + "°" : "")
        : (navigationData.zoom || "—%")

    signal closeRequested()

    function setSmoothDisplay(enabled) {
        if (root.settingsController && root.settingsController.smoothDisplay !== undefined)
            root.settingsController.smoothDisplay = enabled
        else
            root.smoothDisplay = enabled
    }

    function requestMoveCurrentToTrash() {
        if (!root.settingsController || root.settingsController.confirmTrash) {
            trashDialog.showConfirmation()
            return
        }
        const error = root.controller.moveCurrentToTrash()
        if (error.length > 0) {
            trashDialog.showConfirmation()
            trashDialog.complete(error)
        }
    }

    function open(paths, initialIndex) {
        propertiesDialog.close()
        pixelText = qsTr("Move over the image")
        hasPixelReadout = false
        inspectedPath = ""
        chromeRevealed = true
        topEdgeActive = false
        leftEdgeActive = false
        rightEdgeActive = false
        chromeHideTimer.restart()
        controller.open(paths, initialIndex)
        forceActiveFocus()
    }

    function showPropertiesDialog() {
        inspectedPath = controller.currentPath
        propertiesDialog.openForPath(inspectedPath)
    }

    ShortcutContext { id: shortcutContext; targetWindow: root.Window.window }
    readonly property bool imageShortcutsEnabled: root.visible && !externalModalVisible &&
        !propertiesDialog.visible && !renameDialog.visible && !trashDialog.visible &&
        !(rawDialogLoader.item && rawDialogLoader.item.visible) && !frameExportDialog.blockingPopupVisible &&
        !fullScreenContextMenu.visible && !shortcutContext.textInputFocused

    function editRawParameters() {
        if (!rawController || !root.controller.rawFile) return
        rawDialogLoader.active = true
        if (rawDialogLoader.item)
            rawDialogLoader.item.openForPath(root.controller.currentPath)
    }

    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Esc"; onActivated: root.closeRequested() }
    Shortcut {
        enabled: root.imageShortcutsEnabled && !!root.undoController && root.undoController.canUndoOperation
        sequences: [StandardKey.Undo]
        onActivated: root.undoController.undoOperation()
    }

    Connections {
        target: root.undoController
        function onUndoOperationFinished(message, failed) {
            if (!root.visible) return
            undoNotice.text = message
            undoNotice.color = failed ? "#FFFFFF" : Theme.inspectionText
            undoNotice.isError = failed
            undoNoticeTimer.restart()
        }
    }
    Label {
        id: undoNotice
        property bool isError: false
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 24
        visible: undoNoticeTimer.running
        z: 10002
        width: Math.min(520, parent.width - 32)
        padding: 10
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        background: Rectangle {
            color: undoNotice.isError ? Theme.dangerButton : Theme.inspectionOverlay
            radius: Theme.popupRadius
            border.width: 1
            border.color: undoNotice.isError ? Theme.dangerBorder : Theme.inspectionOverlayBorder
        }
        Timer { id: undoNoticeTimer; interval: 5000 }
    }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Left"; onActivated: {
        if (root.panoramaActive && root.panoramaCanvas) root.panoramaCanvas.turn(-1, 0)
        else root.controller.showPrevious()
    } }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Right"; onActivated: {
        if (root.panoramaActive && root.panoramaCanvas) root.panoramaCanvas.turn(1, 0)
        else root.controller.showNext()
    } }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "Space"; onActivated: root.controller.showNext() }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.frameCount > 1
        sequences: ["Up", "["]
        onActivated: root.controller.showFrame(root.frameIndex - 1)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.frameCount > 1
        sequences: ["Down", "]"]
        onActivated: root.controller.showFrame(root.frameIndex + 1)
    }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "F"; onActivated: root.controller.fitImage() }
    Shortcut { enabled: root.imageShortcutsEnabled && !root.panoramaActive; sequence: "1"; onActivated: root.controller.actualPixels() }
    Shortcut { enabled: root.imageShortcutsEnabled && !!root.panoramaCanvas; sequence: "Up"; onActivated: root.panoramaCanvas.turn(0, 1) }
    Shortcut { enabled: root.imageShortcutsEnabled && !!root.panoramaCanvas; sequence: "Down"; onActivated: root.panoramaCanvas.turn(0, -1) }
    Shortcut { enabled: root.imageShortcutsEnabled && !!root.panoramaCanvas; sequences: ["+", "="]; onActivated: root.panoramaCanvas.zoom(1) }
    Shortcut { enabled: root.imageShortcutsEnabled && !!root.panoramaCanvas; sequence: "-"; onActivated: root.panoramaCanvas.zoom(-1) }
    Shortcut { enabled: root.imageShortcutsEnabled && root.controller.panoramaAvailable; sequence: "V";
        onActivated: root.controller.setPanoramaEnabled(!root.panoramaActive) }

    Rectangle { anchors.fill: parent; color: Theme.canvasBackground }

    Loader {
        id: canvasLoader
        anchors.fill: parent
        active: root.visible && !root.panoramaActive
        source: Qt.resolvedUrl("../Mvp/ProductionFullScreenCanvas.qml")
        onLoaded: if (item) {
            item.controller = root.controller
            item.settingsController = root.settingsController
        }
    }

    Loader {
        id: panoramaLoader
        anchors.fill: parent
        active: root.visible && root.panoramaActive
        source: Qt.resolvedUrl("../Mvp/ProductionPanoramaCanvas.qml")
        onLoaded: Qt.callLater(function() {
            if (panoramaLoader.item) panoramaLoader.item.controller = root.controller
        })
    }

    Connections {
        target: root.panoramaCanvas
        ignoreUnknownSignals: true
        function onImageFrameRendered() { root.imageFrameReady() }
        function onContextMenuRequested(position) { fullScreenContextMenu.popup(position.x, position.y) }
        // Double-click on the canvas exits, gated exactly like the Escape shortcut.
        function onCloseRequested() {
            if (root.imageShortcutsEnabled)
                root.closeRequested()
        }
    }

    Binding {
        target: root.panoramaCanvas
        property: "pixelInspectionEnabled"
        value: root.pixelValueVisible && !navigationHover.hovered
    }

    Timer {
        id: chromeHideTimer
        interval: 2200
        onTriggered: {
            if (!controlBarHover.hovered && !prevArrowHover.hovered &&
                    !nextArrowHover.hovered && !root.topEdgeActive)
                root.chromeRevealed = false
        }
    }

    HoverHandler {
        id: canvasActivityHover
        enabled: root.visible && !root.popupBlockingChrome
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        blocking: false
        onHoveredChanged: {
            if (!hovered) {
                root.topEdgeActive = false
                root.leftEdgeActive = false
                root.rightEdgeActive = false
            }
        }
        onPointChanged: {
            const px = point.position.x
            const py = point.position.y
            root.topEdgeActive = py <= 76
            root.leftEdgeActive = px <= 88
            root.rightEdgeActive = px >= root.width - 88
            if (root.lastPointerX < 0 ||
                    Math.abs(px - root.lastPointerX) + Math.abs(py - root.lastPointerY) >= 2) {
                root.lastPointerX = px
                root.lastPointerY = py
                root.chromeRevealed = true
                chromeHideTimer.restart()
            }
        }
    }

    Rectangle {
        id: fullScreenControlBar
        objectName: "fullScreenControlBar"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 16
        height: 34
        width: controlBarRow.implicitWidth + 10
        radius: 8
        z: 30
        color: Theme.inspectionOverlay
        border.width: 1
        border.color: Theme.inspectionOverlayBorder
        opacity: root.chromeVisible ? 1.0 : 0.0
        visible: opacity > 0.01
        enabled: root.chromeVisible
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }

        HoverHandler {
            id: controlBarHover
            onHoveredChanged: {
                if (!hovered && root.chromeRevealed)
                    chromeHideTimer.restart()
            }
        }

        Row {
            id: controlBarRow
            anchors.centerIn: parent
            spacing: 2

            AppIconButton {
                objectName: "fullScreenFitButton"
                visible: !root.panoramaActive
                controlSize: 26
                renderedIconSize: 15
                forceDark: true
                iconSource: root.studioIconPrefix + "fit.svg"
                toolTipText: qsTr("Fit to window")
                shortcutText: "F"
                onClicked: root.controller.fitImage()
            }
            AppIconButton {
                objectName: "fullScreenActualPixelsButton"
                visible: !root.panoramaActive
                controlSize: 26
                renderedIconSize: 15
                forceDark: true
                iconSource: root.studioIconPrefix + "actual-size.svg"
                toolTipText: qsTr("100% (1:1)")
                shortcutText: "1"
                onClicked: root.controller.actualPixels()
            }
            AppIconButton {
                objectName: "fullScreenSmoothButton"
                visible: !root.panoramaActive
                controlSize: 26
                renderedIconSize: 15
                forceDark: true
                toggleSemantic: true
                activeState: root.smoothDisplay
                iconSource: root.studioIconPrefix + "smooth-display.svg"
                toolTipText: qsTranslate("ComparePage", "Smooth display")
                onClicked: root.setSmoothDisplay(!root.smoothDisplay)
            }
            AppIconButton {
                objectName: "fullScreenPropertiesButton"
                visible: !!root.propertiesController && root.controller.currentPath.length > 0
                controlSize: 26
                renderedIconSize: 15
                forceDark: true
                iconSource: root.studioIconPrefix + "info.svg"
                toolTipText: qsTr("Properties")
                shortcutText: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1))
                onClicked: root.showPropertiesDialog()
            }

            Item {
                visible: !root.panoramaActive || (!!root.propertiesController && root.controller.currentPath.length > 0)
                anchors.verticalCenter: parent.verticalCenter
                width: 9
                height: 16
                Rectangle {
                    anchors.centerIn: parent
                    width: 1
                    height: 16
                    color: Theme.studioDivider
                }
            }

            Button {
                id: exitFullScreenButton
                objectName: "fullScreenExitButton"
                height: 26
                width: exitRow.implicitWidth + 14
                padding: 0
                hoverEnabled: true
                Accessible.name: qsTr("Exit full screen")
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: qsTr("Exit full screen") + " · Esc"
                ToolTip.delay: 500
                onClicked: root.closeRequested()
                background: Rectangle {
                    radius: 6
                    color: exitFullScreenButton.down ? "#363640"
                         : exitFullScreenButton.hovered ? "#282832" : "transparent"
                    border.width: exitFullScreenButton.visualFocus ? 1 : 0
                    border.color: Theme.accent
                }
                contentItem: Item {
                    Row {
                        id: exitRow
                        anchors.centerIn: parent
                        spacing: 5
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 13
                            height: 13
                            source: root.studioIconPrefix + "close.svg"
                            sourceSize: Qt.size(26, 26)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Exit")
                            color: Theme.inspectionText
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                            font.weight: Theme.emphasisFontWeight
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: exitKeyLabel.implicitWidth + 8
                            height: 16
                            radius: 4
                            color: "#22222A"
                            border.width: 1
                            border.color: "#32323E"
                            Text {
                                id: exitKeyLabel
                                anchors.centerIn: parent
                                text: "Esc"
                                color: Theme.inspectionMutedText
                                font.family: Theme.monoFont
                                font.pixelSize: 10
                            }
                        }
                    }
                }
            }
        }
    }

    Button {
        id: previousImageButton
        objectName: "fullScreenPreviousButton"
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        width: 38
        height: 52
        padding: 0
        z: 28
        hoverEnabled: true
        readonly property bool available: !root.panoramaActive && root.controller.canGoPrevious
        readonly property bool shown: available && !root.popupBlockingChrome &&
                                      (root.chromeVisible || root.leftEdgeActive || prevArrowHover.hovered)
        opacity: shown ? 1.0 : 0.0
        visible: available && opacity > 0.01
        enabled: shown
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        Accessible.name: qsTr("Previous image")
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Previous image") + " · ←"
        ToolTip.delay: 500
        onClicked: root.controller.showPrevious()
        HoverHandler {
            id: prevArrowHover
            onHoveredChanged: if (!hovered && root.chromeRevealed) chromeHideTimer.restart()
        }
        background: Rectangle {
            radius: 10
            color: previousImageButton.down ? "#E62A2A34"
                 : previousImageButton.hovered ? "#E0202028" : Theme.inspectionOverlay
            border.width: 1
            border.color: previousImageButton.visualFocus ? Theme.accent : Theme.inspectionOverlayBorder
        }
        contentItem: Item {
            Image {
                anchors.centerIn: parent
                width: 18
                height: 18
                source: root.studioIconPrefix + "back.svg"
                sourceSize: Qt.size(36, 36)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
        }
    }

    Button {
        id: nextImageButton
        objectName: "fullScreenNextButton"
        anchors.right: parent.right
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        width: 38
        height: 52
        padding: 0
        z: 28
        hoverEnabled: true
        readonly property bool available: !root.panoramaActive && root.controller.canGoNext
        readonly property bool shown: available && !root.popupBlockingChrome &&
                                      (root.chromeVisible || root.rightEdgeActive || nextArrowHover.hovered)
        opacity: shown ? 1.0 : 0.0
        visible: available && opacity > 0.01
        enabled: shown
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
        Accessible.name: qsTr("Next image")
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Next image") + " · →"
        ToolTip.delay: 500
        onClicked: root.controller.showNext()
        HoverHandler {
            id: nextArrowHover
            onHoveredChanged: if (!hovered && root.chromeRevealed) chromeHideTimer.restart()
        }
        background: Rectangle {
            radius: 10
            color: nextImageButton.down ? "#E62A2A34"
                 : nextImageButton.hovered ? "#E0202028" : Theme.inspectionOverlay
            border.width: 1
            border.color: nextImageButton.visualFocus ? Theme.accent : Theme.inspectionOverlayBorder
        }
        contentItem: Item {
            Image {
                anchors.centerIn: parent
                width: 18
                height: 18
                source: root.studioIconPrefix + "forward.svg"
                sourceSize: Qt.size(36, 36)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
        }
    }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        width: enterPanorama.implicitWidth
        height: enterPanorama.implicitHeight
        radius: 8
        z: 26
        visible: root.controller.panoramaAvailable && !root.panoramaActive
        color: Theme.inspectionOverlay
        border.width: 1
        border.color: Theme.inspectionOverlayBorder

        AppIconButton {
            id: enterPanorama
            objectName: "openPanoramaPreview"
            anchors.fill: parent
            forceDark: true
            text: qsTr("View in 360°")
            iconSource: root.studioIconPrefix + "panorama.svg"
            shortcutText: "V"
            onClicked: root.controller.setPanoramaEnabled(true)
        }
    }

    Rectangle {
        objectName: "frameNavigator"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 40
        width: frameControls.implicitWidth + 8
        height: frameControls.implicitHeight + 8
        radius: 8
        z: 26
        visible: root.frameCount > 1
        color: Theme.inspectionOverlay
        border.width: 1
        border.color: Theme.inspectionOverlayBorder

        Row {
            id: frameControls
            anchors.centerIn: parent
            spacing: 6

            AppIconButton {
                objectName: "previousFrame"
                forceDark: true
                toolTipText: qsTr("Previous frame")
                shortcutText: qsTr("Up")
                iconSource: root.studioIconPrefix + "up.svg"
                enabled: root.frameIndex > 0
                onClicked: root.controller.showFrame(root.frameIndex - 1)
            }

            Label {
                objectName: "framePosition"
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: Text.AlignHCenter
                text: (root.frameIndex + 1) + "/" + root.frameCount
                Accessible.name: qsTr("Frame %1 / %2").arg(root.frameIndex + 1).arg(root.frameCount)
                color: Theme.inspectionText
                font.family: Theme.monoFont
                font.pixelSize: 13
            }

            AppIconButton {
                objectName: "nextFrame"
                forceDark: true
                toolTipText: qsTr("Next frame")
                shortcutText: qsTr("Down")
                iconSource: root.studioIconPrefix + "down.svg"
                enabled: root.frameIndex + 1 < root.frameCount
                onClicked: root.controller.showFrame(root.frameIndex + 1)
            }
        }
    }

    Connections {
        target: root.imageCanvas
        ignoreUnknownSignals: true
        function onPixelHovered(sourceSlot, pixel, valueText, valid) {
            if (!valid) {
                root.pixelText = qsTr("Move over the image")
                root.hasPixelReadout = false
                return
            }
            root.hasPixelReadout = true
            root.pixelText = "(" + pixel.x + "," + pixel.y + ") " + valueText
        }
        function onContextMenuRequested(position) {
            fullScreenContextMenu.popup(position.x, position.y)
        }
        function onImageFrameRendered() { root.imageFrameReady() }
        // Double-click on the canvas exits, gated exactly like the Escape shortcut.
        function onCloseRequested() {
            if (root.imageShortcutsEnabled)
                root.closeRequested()
        }
    }

    Connections {
        target: root.controller
        function onCloseRequested() { root.closeRequested() }
        function onStateChanged() {
            if (propertiesDialog.opened &&
                    root.controller.currentPath !== root.inspectedPath) {
                root.inspectedPath = root.controller.currentPath
                if (root.propertiesController)
                    root.propertiesController.loadPath(root.inspectedPath)
            }
        }
    }

    Item {
        objectName: "fullScreenImageInfo"
        visible: root.fileInformationVisible
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 16
        width: Math.min(imageName.implicitWidth,
                        Math.max(0, parent.width - 32 - (fullScreenControlBar.visible ? fullScreenControlBar.width + 12 : 0)))
        height: imageName.implicitHeight
        z: 25

        ImageReadout {
            id: imageName
            objectName: "fullScreenImageInfoText"
            anchors.left: parent.left
            anchors.right: parent.right
            text: {
                const position = root.controller.positionText
                const fileName = root.controller.fileName
                const heading = position.length > 0 ? "[" + position + "] " + fileName : fileName
                return [heading, root.resolutionText, root.controller.fileSizeText, root.zoomText]
                    .filter(function(part) { return part && String(part).length > 0 })
                    .join(", ")
            }
            elide: Text.ElideRight
        }
    }

    Item {
        id: pixelInfo
        objectName: "fullScreenPixelInfo"
        visible: root.pixelValueVisible &&
                 (root.panoramaActive
                  ? Boolean(root.panoramaCanvas && root.panoramaCanvas.pixelReadout)
                  : root.hasPixelReadout)
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 16
        width: Math.min(pixelLabel.implicitWidth, Math.max(0, parent.width - 32))
        height: pixelLabel.implicitHeight
        z: 25

        ImageReadout {
            id: pixelLabel
            objectName: "fullScreenPixelInfoText"
            monospace: true
            anchors.left: parent.left
            anchors.right: parent.right
            text: root.panoramaActive
                  ? ((root.panoramaCanvas && root.panoramaCanvas.pixelReadout) || "")
                  : root.pixelText
            elide: Text.ElideRight
        }
    }

    Rectangle {
        id: navigationOverlay
        objectName: "fullScreenNavigationOverlay"
        readonly property bool panorama: root.panoramaActive
        readonly property var viewportRectangles: panorama
            ? (root.panoramaCanvas ? root.panoramaCanvas.navigationRectangles : [])
            : [root.navigationData.viewport || Qt.rect(0, 0, 0, 0)]
        visible: root.thumbnailVisible && (panorama
                 ? root.panoramaCanvas && root.panoramaCanvas.navigationReady
                 : root.navigationData.visible === true)
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 16
        width: panorama ? 96 : (root.navigationData.width || 0)
        height: panorama ? 51 : (root.navigationData.height || 0)
        radius: 3
        color: "#991E2227"
        border.width: 1
        border.color: "#80FFFFFF"
        z: 25

        NavigationThumbnail {
            id: navigationImage
            anchors.fill: parent
            anchors.margins: 3
            path: root.controller.currentPath || ""
            frameIndex: root.frameCount > 1 ? root.frameIndex : -1
            sourceSize: Qt.size(90, 65)
            fillMode: Image.Stretch
            smooth: root.smoothDisplay
            mipmap: root.smoothDisplay
            opacity: 0.72
        }
        Repeater {
            model: 2
            Rectangle {
                required property int index
                readonly property rect viewport: navigationOverlay.viewportRectangles[index] || Qt.rect(0, 0, 0, 0)
                visible: width > 0 && height > 0
                x: navigationImage.x + viewport.x * navigationImage.width
                y: navigationImage.y + viewport.y * navigationImage.height
                width: viewport.width * navigationImage.width
                height: viewport.height * navigationImage.height
                color: "#18FFFFFF"
                border.width: 1
                border.color: "white"
            }
        }
        HoverHandler {
            id: navigationHover
            parent: navigationImage
            enabled: navigationOverlay.visible && navigationOverlay.panorama
            cursorShape: Qt.PointingHandCursor
        }
        TapHandler {
            parent: navigationImage
            enabled: navigationHover.enabled
            onTapped: function(eventPoint) {
                const position = eventPoint.position
                root.panoramaCanvas.lookAtSource(position.x / navigationImage.width,
                                                 position.y / navigationImage.height)
                root.forceActiveFocus()
            }
        }
    }

    ImagePropertiesDialog {
        id: propertiesDialog
        parent: root
        controller: root.propertiesController
        iconPrefix: root.iconPrefix
        // Popup focus restoration is inconsistent after clicking the close button on macOS.
        // Return focus explicitly so the page-level Escape/navigation handlers keep working.
        onClosed: Qt.callLater(function() { root.forceActiveFocus() })
    }

    Loader {
        id: rawDialogLoader
        active: false
        sourceComponent: RawParametersDialog {
            parent: root
            controller: root.rawController
            onClosed: Qt.callLater(function() { root.forceActiveFocus() })
        }
    }

    ImageExportDialog {
        id: frameExportDialog
        modalParent: root
    }

    Rectangle {
        objectName: "fullScreenLoadingMessage"
        parent: root.messageParent
        z: 10001
        visible: root.visible && ((root.imageLoading && root.loadingMessageVisible)
                                 || root.imageError.length > 0)
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 32)
        height: Math.max(42, messageContent.implicitHeight + 20)
        radius: Theme.popupRadius
        color: Theme.inspectionOverlay
        border.width: Theme.popupBorderWidth
        border.color: root.imageError.length > 0 ? Theme.dangerBorder : Theme.inspectionOverlayBorder
        Column {
            id: messageContent
            anchors.centerIn: parent
            width: parent.width - 24
            spacing: 8
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.imageError.length > 0
                      ? root.imageError : qsTr("Loading %1…").arg(root.controller.fileName)
                color: root.imageError.length > 0 ? "#F17A7A" : Theme.inspectionText
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
            SettingsButton {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.controller.rawParametersRequired && !!root.rawController
                text: qsTr("Set RAW/YUV parameters")
                primary: true
                onClicked: root.editRawParameters()
            }
        }
    }

    AppMenu {
        id: fullScreenContextMenu
        objectName: "fullScreenContextMenu"
        // Hiding the viewer can stop its render loop before an exit transition completes.
        exit: null
        // Menu.visible opens the popup. Hide the submenu's entry in its parent instead.
        delegate: AppMenuItem {
            visible: subMenu !== scaleMenu || !root.panoramaActive
        }
        onClosed: Qt.callLater(function() {
            if (root.imageShortcutsEnabled)
                root.forceActiveFocus()
        })
        AppMenuItem { text: qsTr("Cut"); shortcutText: Qt.platform.os === "osx" ? "" : "Ctrl+X"; onTriggered: root.controller.copyCurrent(true) }
        AppMenuItem { text: qsTr("Copy"); shortcutText: Qt.platform.os === "osx" ? "⌘C" : "Ctrl+C"; onTriggered: root.controller.copyCurrent(false) }
        AppMenuItem {
            objectName: "saveAllFramesAction"
            visible: root.frameCount > 1
            text: qsTr("Save frames…")
            onTriggered: frameExportDialog.openForFrames(root.controller)
        }
        AppMenuItem {
            visible: root.controller.rawFile && !!root.rawController
            text: qsTr("Set RAW/YUV parameters")
            onTriggered: root.editRawParameters()
        }
        AppMenuItem {
            text: qsTr("Rename…")
            shortcutText: FileShortcuts.label([root.renameShortcut])
            onTriggered: renameDialog.openWith(root.controller.fileName)
        }
        AppMenuItem {
            text: qsTr("Move to Trash")
            shortcutText: FileShortcuts.label(FileShortcuts.bindings.trash.slice(0, 1))
            destructive: true
            onTriggered: root.requestMoveCurrentToTrash()
        }
        AppMenuSeparator {}
        AppMenuItem { text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : qsTr("Show in File Explorer"); onTriggered: root.controller.revealCurrent() }
        AppMenuSeparator {}
        AppMenu {
            title: qsTr("Display")
            objectName: "fullScreenDisplayMenu"
            exit: null
            AppMenuItem {
                objectName: "toggleFullScreenFileInformationAction"
                text: root.fileInformationVisible ? qsTr("Hide file information")
                                                  : qsTr("Show file information")
                onTriggered: root.fileInformationVisible = !root.fileInformationVisible
            }
            AppMenuItem {
                objectName: "toggleFullScreenThumbnailAction"
                text: root.thumbnailVisible ? qsTr("Hide thumbnail") : qsTr("Show thumbnail")
                onTriggered: root.thumbnailVisible = !root.thumbnailVisible
            }
            AppMenuItem {
                objectName: "toggleFullScreenPixelValueAction"
                text: root.pixelValueVisible ? qsTr("Hide pixel value")
                                             : qsTr("Show pixel value")
                onTriggered: root.pixelValueVisible = !root.pixelValueVisible
            }
        }
        AppMenuItem {
            visible: root.controller.panoramaAvailable
            text: root.panoramaActive ? qsTr("Switch to flat view") : qsTr("View in 360°")
            shortcutText: "V"
            onTriggered: root.controller.setPanoramaEnabled(!root.panoramaActive)
        }
        AppMenu {
            id: scaleMenu
            title: qsTr("Scale")
            objectName: "fullScreenScaleMenu"
            exit: null
            AppMenuItem {
                objectName: "fullScreenFitAction"
                text: qsTr("Fit to window")
                shortcutText: "F"
                onTriggered: root.controller.fitImage()
            }
            AppMenuItem {
                objectName: "fullScreenActualPixelsAction"
                text: qsTr("100% (1:1)")
                shortcutText: "1"
                onTriggered: root.controller.actualPixels()
            }
        }
        AppMenuSeparator {}
        AppMenuItem {
            objectName: "fullScreenPropertiesAction"
            text: qsTr("Properties")
            shortcutText: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1))
            onTriggered: root.showPropertiesDialog()
        }
    }

    AppTextInputDialog {
        id: renameDialog
        objectName: "fullScreenRenameDialog"
        parent: root
        dialogTitle: qsTr("Rename image")
        description: qsTr("Enter a new name for the current image")
        acceptText: qsTr("Rename")
        selectFileBaseName: true
        onSubmitted: function(text) { complete(root.controller.renameCurrentTo(text)) }
    }

    AppConfirmDialog {
        id: trashDialog
        objectName: "fullScreenTrashConfirmationDialog"
        parent: root
        dialogTitle: qsTr("Move to Trash?")
        message: qsTr("The current image will be moved to the system Trash.")
        confirmText: qsTr("Move")
        destructive: true
        onConfirmed: complete(root.controller.moveCurrentToTrash())
    }

    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "PgUp"; onActivated: root.controller.showPrevious() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "PgDown"; onActivated: root.controller.showNext() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequences: [StandardKey.Copy]; onActivated: root.controller.copyCurrent(false) }
    Shortcut { enabled: root.imageShortcutsEnabled && Qt.platform.os !== "osx"; sequences: [StandardKey.Cut]; onActivated: root.controller.copyCurrent(true) }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.controller.currentPath.length > 0
        sequences: FileShortcuts.bindings.trash
        autoRepeat: false
        onActivated: root.requestMoveCurrentToTrash()
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.controller.currentPath.length > 0
        sequence: root.renameShortcut
        onActivated: renameDialog.openWith(root.controller.fileName)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && !!root.propertiesController && root.controller.currentPath.length > 0
        sequences: FileShortcuts.bindings.properties
        onActivated: root.showPropertiesDialog()
    }
}
