pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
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
    readonly property string studioIconPrefix: "image://icons/dark/"
    property string hoveredPixelText: ""
    readonly property string pixelText: hasPixelReadout ? hoveredPixelText : qsTr("Move over the image")
    property bool hasPixelReadout: false
    property string inspectedPath: ""
    property bool fileInformationVisible: true
    property bool thumbnailVisible: false
    property bool pixelValueVisible: false
    property bool usesExternalCanvas: false
    property var externalCanvas: null
    readonly property var imageCanvas: usesExternalCanvas ? externalCanvas : canvasLoader.item
    readonly property var panoramaCanvas: panoramaLoader.item
    readonly property bool panoramaActive: root.controller.panoramaEnabled
    readonly property int frameIndex: root.controller.frameIndex
    readonly property int frameCount: root.controller.frameCount
    onFrameIndexChanged: {
        hoveredPixelText = ""
        hasPixelReadout = false
    }
    readonly property string imageError: panoramaActive
        ? (panoramaCanvas ? panoramaCanvas.errorText : "") : controller.errorText
    property Item messageParent: root
    property var undoController: null
    property var workspaceController: null
    property var clipboardController: undoController
    property bool standaloneMode: false
    property bool windowedMode: false
    property bool actualPixelsAllowed: true
    property bool canCompareSelection: false
    signal openFilePickerRequested()
    signal openInWorkspaceRequested()
    signal compareRequested()
    signal toggleFullScreenRequested()
    signal exitFullScreenRequested()
    OrganizeDialog { id: organizeDialog; workspace: root.workspaceController }
    TransferStatus { id: transferStatus; workspace: root.workspaceController }
    property bool loadingMessageVisible: false
    readonly property bool imageLoading: root.visible && root.controller.loading
    onImageLoadingChanged: loadingMessageVisible = false
    readonly property var rawDialog: rawDialogLoader.item
    onVisibleChanged: {
        if (visible)
            return
        // The menu lives in the window overlay, which stays visible when this page is hidden.
        fullScreenContextMenu.dismiss()
        propertiesDialog.close()
        if (rawDialog) rawDialog.close()
    }
    signal imageFrameReady()

    Timer {
        interval: 180
        running: root.imageLoading
        onTriggered: root.loadingMessageVisible = true
    }
    readonly property var navigationData: {
        if (!thumbnailVisible || !imageCanvas)
            return ({ "visible": false })
        const currentNavigationRevision = imageCanvas.navigationRevision
        return imageCanvas.navigationState(0)
    }
    readonly property string resolutionText:
        controller.imageSize && controller.imageSize.width > 0 && controller.imageSize.height > 0
            ? controller.imageSize.width + " × " + controller.imageSize.height : "— × —"

    signal closeRequested()

    function setSmoothDisplay(enabled) {
        if (root.settingsController && root.settingsController.smoothDisplay !== undefined)
            root.settingsController.smoothDisplay = enabled
        else
            root.smoothDisplay = enabled
    }

    function requestMoveCurrentToTrash() {
        if (!root.settingsController || root.settingsController.confirmTrash) {
            trashDialog.previewPaths = [root.controller.currentPath]
            const size = trashDialog.previewPaths.length === 1 ? root.controller.imageSize : null
            trashDialog.previewDetail = size && size.width > 0 ? size.width + " × " + size.height + " px" : ""
            trashDialog.showConfirmation()
            return
        }
        const error = root.controller.moveCurrentToTrash()
        if (error.length > 0) {
            trashDialog.showConfirmation()
            trashDialog.complete(error)
        }
    }

    function resetForOpen() {
        fullScreenContextMenu.dismiss()
        propertiesDialog.close()
        if (standaloneMode) {
            renameDialog.close()
            trashDialog.close()
            frameExportDialog.dismissIfIdle()
            if (rawDialog) rawDialog.close()
        }
        hoveredPixelText = ""
        hasPixelReadout = false
        inspectedPath = ""
        fileInformationVisible = true
        thumbnailVisible = false
        pixelValueVisible = false
    }

    function open(paths, initialIndex) {
        resetForOpen()
        controller.open(paths, initialIndex)
        forceActiveFocus()
    }

    function showContextMenuAt(position) {
        fullScreenContextMenu.popup(position.x, position.y)
    }

    function showPropertiesDialog() {
        inspectedPath = controller.currentPath
        propertiesDialog.openForPath(inspectedPath)
    }

    ShortcutContext { id: shortcutContext; targetWindow: root.Window.window }
    readonly property bool hasBlockingModal:
        transferStatus.conflictPending || organizeDialog.visible || propertiesDialog.visible || renameDialog.visible || trashDialog.visible ||
        Boolean(rawDialog && rawDialog.visible) ||
        frameExportDialog.blockingPopupVisible
    readonly property bool acceptsImageInput: root.visible && !externalModalVisible &&
        !hasBlockingModal && !shortcutContext.textInputFocused
    readonly property bool imageShortcutsEnabled: acceptsImageInput && !fullScreenContextMenu.visible

    function editRawParameters() {
        if (!rawController || !root.controller.rawFile) return
        rawDialogLoader.active = true
        if (rawDialog)
            rawDialog.openForPath(root.controller.currentPath)
    }

    Shortcut {
        enabled: root.imageShortcutsEnabled && !root.standaloneMode && !!root.undoController && !!root.controller.currentPath
        sequence: "M"
        onActivated: organizeDialog.begin(root.undoController, [root.controller.currentPath], true, false)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && !root.standaloneMode && !!root.undoController && !!root.controller.currentPath
        sequence: "C"
        onActivated: organizeDialog.begin(root.undoController, [root.controller.currentPath], false, false)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled
        sequence: "Esc"
        onActivated: {
            if (root.standaloneMode && !root.windowedMode)
                root.exitFullScreenRequested()
            else
                root.closeRequested()
        }
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.standaloneMode
        sequences: [StandardKey.FullScreen]
        onActivated: root.toggleFullScreenRequested()
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.standaloneMode
        sequences: [StandardKey.Open]
        onActivated: root.openFilePickerRequested()
    }
    WindowTrashShortcut {
        // Popups do not always take keyboard focus, so intercept Escape at the window and close
        // the menu while keeping the viewer open. The exit shortcut above stays disabled.
        targetWindow: root.Window.window
        sequences: ["Esc"]
        enabled: root.visible && !root.externalModalVisible && !root.hasBlockingModal &&
                 fullScreenContextMenu.visible
        onActivated: fullScreenContextMenu.dismiss()
    }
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
        ignoreUnknownSignals: true
        function onTransferFinished(summary, failed) {
            root.showFileOperationNotice(summary, failed)
        }
        function onUndoOperationFinished(message, failed) {
            root.showFileOperationNotice(message, failed)
        }
    }
    Connections {
        target: root.clipboardController
        function onClipboardMessage(message) { root.showFileOperationNotice(message, false) }
    }
    function showFileOperationNotice(message, failed) {
        if (!visible) return
        undoNotice.text = message
        undoNotice.color = failed ? "#FFFFFF" : Theme.inspectionText
        undoNotice.isError = failed
        undoNoticeTimer.restart()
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
        enabled: root.imageShortcutsEnabled && root.frameCount > 1 && !root.panoramaActive
        sequences: ["Up", "["]
        onActivated: root.controller.showFrame(root.frameIndex - 1)
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled && root.frameCount > 1 && !root.panoramaActive
        sequences: ["Down", "]"]
        onActivated: root.controller.showFrame(root.frameIndex + 1)
    }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "F"; onActivated: root.controller.fitImage() }
    Shortcut { enabled: root.imageShortcutsEnabled && !root.panoramaActive && root.actualPixelsAllowed; sequence: "1"; onActivated: root.controller.actualPixels() }
    Shortcut { enabled: root.imageShortcutsEnabled && root.panoramaActive && !!root.panoramaCanvas; sequence: "Up"; onActivated: root.panoramaCanvas.turn(0, 1) }
    Shortcut { enabled: root.imageShortcutsEnabled && root.panoramaActive && !!root.panoramaCanvas; sequence: "Down"; onActivated: root.panoramaCanvas.turn(0, -1) }
    Shortcut {
        enabled: root.imageShortcutsEnabled
        sequences: ["+", "="]
        onActivated: {
            if (root.panoramaActive && root.panoramaCanvas) root.panoramaCanvas.zoom(1)
            else if (root.imageCanvas) root.imageCanvas.zoomBy(1.25, 0)
        }
    }
    Shortcut {
        enabled: root.imageShortcutsEnabled
        sequence: "-"
        onActivated: {
            if (root.panoramaActive && root.panoramaCanvas) root.panoramaCanvas.zoom(-1)
            else if (root.imageCanvas) root.imageCanvas.zoomBy(0.8, 0)
        }
    }
    Shortcut { enabled: root.imageShortcutsEnabled && root.controller.panoramaAvailable; sequence: "V";
        onActivated: root.controller.setPanoramaEnabled(!root.panoramaActive) }

    Rectangle { anchors.fill: parent; visible: !root.usesExternalCanvas; color: Theme.canvasBackground }

    Loader {
        id: canvasLoader
        anchors.fill: parent
        active: root.visible && !root.usesExternalCanvas && !root.panoramaActive
        source: Qt.resolvedUrl("../Mvp/ProductionFullScreenCanvas.qml")
        onLoaded: {
            const canvas = root.imageCanvas
            if (canvas) {
                canvas.controller = root.controller
                canvas.settingsController = root.settingsController
                canvas.pixelValueEnabled = Qt.binding(function() { return root.pixelValueVisible })
            }
        }
    }

    Loader {
        id: panoramaLoader
        anchors.fill: parent
        active: root.visible && root.panoramaActive
        source: Qt.resolvedUrl("../Mvp/ProductionPanoramaCanvas.qml")
        onLoaded: Qt.callLater(function() {
            const panorama = root.panoramaCanvas
            if (panorama) panorama.controller = root.controller
        })
    }

    Connections {
        target: root.panoramaCanvas
        ignoreUnknownSignals: true
        function onImageFrameRendered() { root.imageFrameReady() }
        function onContextMenuRequested(position) { root.showContextMenuAt(position) }
        // Double-click toggles fullscreen in standalone mode, or exits fullscreen in workspace mode.
        function onCloseRequested() {
            if (!root.imageShortcutsEnabled)
                return
            if (root.standaloneMode)
                root.toggleFullScreenRequested()
            else
                root.closeRequested()
        }
    }

    Binding {
        target: root.panoramaCanvas
        property: "pixelInspectionEnabled"
        value: root.pixelValueVisible && !navigationHover.hovered
    }

    Rectangle {
        objectName: "frameNavigator"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.standaloneMode && root.windowedMode ? 64 : 40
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
                root.hoveredPixelText = ""
                root.hasPixelReadout = false
                return
            }
            root.hasPixelReadout = true
            root.hoveredPixelText = "(" + pixel.x + "," + pixel.y + ") " + valueText
        }
        function onContextMenuRequested(position) {
            root.showContextMenuAt(position)
        }
        function onImageFrameRendered() { root.imageFrameReady() }
        // Double-click toggles fullscreen in standalone mode, or exits fullscreen in workspace mode.
        function onCloseRequested() {
            if (!root.imageShortcutsEnabled)
                return
            if (root.standaloneMode)
                root.toggleFullScreenRequested()
            else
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
        visible: root.fileInformationVisible && !root.windowedMode
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 16
        width: Math.min(imageName.implicitWidth, Math.max(0, parent.width - 32))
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
                return [heading, root.resolutionText, root.controller.fileSizeText]
                    .filter(function(part) { return part && String(part).length > 0 })
                    .join(" · ")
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
        anchors.rightMargin: 16
        anchors.bottomMargin: root.panoramaActive && root.width < 920 ? 64 : 16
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

    ViewportMinimap {
        id: navigationOverlay
        objectName: "fullScreenNavigationOverlay"
        readonly property bool panorama: root.panoramaActive
        visible: root.thumbnailVisible && (panorama
                 ? root.panoramaCanvas && root.panoramaCanvas.navigationReady
                 : root.navigationData.visible === true)
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 16
        width: panorama ? 96 : (root.navigationData.width || 0)
        height: panorama ? 51 : (root.navigationData.height || 0)
        z: 25
        path: root.controller.currentPath || ""
        frameIndex: root.frameCount > 1 ? root.frameIndex : -1
        smoothDisplay: root.smoothDisplay
        viewportRectangles: panorama
            ? (root.panoramaCanvas ? root.panoramaCanvas.navigationRectangles : [])
            : [root.navigationData.viewport || Qt.rect(0, 0, 0, 0)]
        interactiveLook: panorama
        HoverHandler {
            id: navigationHover
            enabled: navigationOverlay.visible && navigationOverlay.panorama && root.pixelValueVisible
            blocking: false
        }
        onLookAtRequested: function(nx, ny) {
            if (root.panoramaCanvas) {
                root.panoramaCanvas.lookAtSource(nx, ny)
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
        AppMenuItem {
            visible: root.standaloneMode
            text: root.windowedMode ? qsTr("Enter full screen") : qsTr("Exit full screen")
            shortcutText: PlatformInfo.shortcut("⌃⌘F", "F11")
            onTriggered: root.toggleFullScreenRequested()
        }
        AppMenuItem {
            visible: root.standaloneMode
            text: qsTr("Open images…")
            onTriggered: root.openFilePickerRequested()
        }
        AppMenuItem {
            visible: root.standaloneMode
            enabled: !!root.controller.currentPath
            text: qsTr("Open in Lumen workspace")
            onTriggered: root.openInWorkspaceRequested()
        }
        AppMenuItem {
            visible: root.standaloneMode && root.canCompareSelection
            text: qsTr("Compare opened images")
            onTriggered: root.compareRequested()
        }
        AppMenuSeparator { visible: root.standaloneMode }
        AppMenuItem {
            visible: !root.standaloneMode
            text: qsTranslate("ItemContextMenu", "Move to…")
            shortcutText: "M"
            enabled: !!root.undoController && !!root.controller.currentPath
            onTriggered: organizeDialog.begin(root.undoController, [root.controller.currentPath], true, false)
        }
        AppMenuItem {
            visible: !root.standaloneMode
            text: qsTranslate("ItemContextMenu", "Copy to…")
            shortcutText: "C"
            enabled: !!root.undoController && !!root.controller.currentPath
            onTriggered: organizeDialog.begin(root.undoController, [root.controller.currentPath], false, false)
        }
        AppMenuItem { visible: PlatformInfo.supportsFileCut; text: qsTr("Cut"); shortcutText: PlatformInfo.shortcut("", "Ctrl+X"); onTriggered: root.controller.copyCurrent(true) }
        AppMenu {
            title: qsTr("Copy")
            exit: null
            AppMenuItem { text: qsTr("Copy"); shortcutText: PlatformInfo.shortcut("⌘C", "Ctrl+C"); onTriggered: root.controller.copyCurrent(false) }
            AppMenuItem {
                text: qsTranslate("ItemContextMenu", "Copy image")
                onTriggered: root.clipboardController.copyImage(root.controller.currentPath, root.controller.frameIndex)
            }
            AppMenuItem {
                text: qsTranslate("ItemContextMenu", "Copy path")
                onTriggered: root.clipboardController.copyNames([root.controller.currentPath], true)
            }
            AppMenuItem {
                text: qsTranslate("ItemContextMenu", "Copy filename")
                onTriggered: root.clipboardController.copyNames([root.controller.currentPath], false)
            }
        }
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
        AppMenuItem { text: PlatformInfo.isMacOS ? qsTr("Reveal in Finder") : (PlatformInfo.isWindows ? qsTr("Show in File Explorer") : qsTr("Show in File Manager")); onTriggered: root.controller.revealCurrent() }
        AppMenuSeparator {}
        AppMenu {
            title: qsTr("Display")
            objectName: "fullScreenDisplayMenu"
            exit: null
            AppMenuItem {
                objectName: "toggleFullScreenFileInformationAction"
                visible: !root.windowedMode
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
            AppMenuItem {
                visible: !root.panoramaActive
                text: qsTranslate("ComparePage", "Smooth display")
                showCheckSlot: true
                checkedMark: root.smoothDisplay
                onTriggered: root.setSmoothDisplay(!root.smoothDisplay)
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
                enabled: root.actualPixelsAllowed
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
        onClosed: Qt.callLater(function() { if (root.visible) root.forceActiveFocus() })
    }

    AppConfirmDialog {
        id: trashDialog
        objectName: "fullScreenTrashConfirmationDialog"
        parent: root
        dialogTitle: qsTr("Move to Trash?")
        message: qsTr("The current image will be moved to the system Trash.")
        iconName: "trash"
        allowSkip: !!root.settingsController
        confirmText: qsTranslate("ItemContextMenu", "Move to Trash")
        destructive: true
        onConfirmed: {
            const error = root.controller.moveCurrentToTrash()
            if (!error && skipNextTime && root.settingsController)
                root.settingsController.confirmTrash = false
            complete(error)
        }
        onClosed: Qt.callLater(function() { if (root.visible) root.forceActiveFocus() })
    }

    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "PgUp"; onActivated: root.controller.showPrevious() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequence: "PgDown"; onActivated: root.controller.showNext() }
    Shortcut { enabled: root.imageShortcutsEnabled; sequences: [StandardKey.Copy]; onActivated: root.controller.copyCurrent(false) }
    Shortcut { enabled: root.imageShortcutsEnabled && PlatformInfo.supportsFileCut; sequences: [StandardKey.Cut]; onActivated: root.controller.copyCurrent(true) }
    WindowTrashShortcut {
        targetWindow: root.Window.window
        enabled: root.acceptsImageInput && root.controller.currentPath.length > 0
        onActivated: {
            if (fullScreenContextMenu.visible)
                fullScreenContextMenu.dismiss()
            root.requestMoveCurrentToTrash()
        }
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
