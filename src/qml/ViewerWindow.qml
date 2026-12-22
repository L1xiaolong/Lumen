pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

ApplicationWindow {
    id: viewer
    objectName: "standaloneViewerWindow"
    required property var host
    required property var viewerController
    required property var viewerProperties
    required property var viewerRawParameters
    required property var viewerClipboard
    readonly property var imageCanvas: canvas.item
    readonly property var controlsItem: controls.item
    readonly property Item presentationOverlay: Overlay.overlay
    property var pendingContextMenuPosition: null
    property bool pendingOpenFilePicker: false

    flags: Qt.Window | Qt.FramelessWindowHint
    title: viewerController.fileName || qsTr("Lumen")
    color: Theme.canvasBackground
    palette.window: Theme.shellSurface
    palette.windowText: Theme.graphiteInk
    palette.base: Theme.canvasSurface
    palette.text: Theme.graphiteInk
    palette.button: Theme.raisedSurface
    palette.buttonText: Theme.graphiteInk
    palette.highlight: Theme.explorerSelectionBg
    palette.highlightedText: Theme.graphiteInk
    topPadding: 0
    visible: false

    function prepareForImages() {
        if (viewer.controlsItem)
            viewer.controlsItem.prepareForImages()
    }

    Loader {
        id: canvas
        anchors.fill: parent
        active: viewer.visible && !viewer.viewerController.panoramaEnabled
        sourceComponent: ProductionFullScreenCanvas {
            controller: viewer.viewerController
            settingsController: AppRuntime.appSettings
            pixelValueEnabled: viewer.controlsItem ? viewer.controlsItem.pixelValueVisible : false
            onImageFrameRendered: {
                viewer.host.reportImageDrawn()
                controls.active = true
            }
            onCloseRequested: {
                if (!viewer.controlsItem)
                    viewer.host.close()
            }
            onContextMenuRequested: function(position) {
                if (viewer.controlsItem)
                    return
                viewer.pendingContextMenuPosition = position
                controls.asynchronous = false
                controls.active = true
                if (viewer.controlsItem) {
                    const pos = viewer.pendingContextMenuPosition
                    viewer.pendingContextMenuPosition = null
                    viewer.controlsItem.showContextMenuAt(pos)
                }
            }
        }
    }

    // Defer the inspector and menus until pixels are ready or the user needs them.
    Loader {
        id: controls
        anchors.fill: parent
        active: false
        asynchronous: true
        Component.onCompleted: setSource("StandaloneViewerControls.qml", { viewerWindow: viewer })
        onLoaded: {
            const loadedControls = viewer.controlsItem
            if (!loadedControls)
                return
            loadedControls.forceActiveFocus()
            if (viewer.viewerController.rawParametersRequired)
                loadedControls.editRawParameters()
            if (viewer.pendingContextMenuPosition !== null) {
                const pos = viewer.pendingContextMenuPosition
                viewer.pendingContextMenuPosition = null
                loadedControls.showContextMenuAt(pos)
            }
            if (viewer.pendingOpenFilePicker) {
                viewer.pendingOpenFilePicker = false
                loadedControls.openFilePickerRequested()
            }
        }
    }

    Loader {
        id: loadingIndicator
        anchors.centerIn: parent
        visible: viewer.visible && !controls.item && viewer.viewerController.loading
        active: false
        sourceComponent: Rectangle {
            implicitWidth: Math.min(viewer.width, label.implicitWidth + 32)
            implicitHeight: label.implicitHeight + 20
            radius: Theme.popupRadius
            color: Theme.inspectionOverlay
            Text {
                id: label
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 16
                anchors.verticalCenter: parent.verticalCenter
                text: qsTranslate("FullScreenPage", "Loading %1…").arg(viewer.viewerController.fileName)
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.inspectionText
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
        }
    }
    Timer {
        interval: 180
        running: loadingIndicator.visible && !loadingIndicator.active
        onTriggered: loadingIndicator.active = true
    }

    Shortcut {
        enabled: viewer.visible && !controls.item
        sequences: ["Esc", StandardKey.Close]
        onActivated: viewer.host.close()
    }
    Shortcut {
        enabled: viewer.visible && !controls.item
        sequences: [StandardKey.Open]
        onActivated: {
            viewer.pendingOpenFilePicker = true
            controls.asynchronous = false
            controls.active = true
            if (viewer.controlsItem) {
                viewer.pendingOpenFilePicker = false
                viewer.controlsItem.openFilePickerRequested()
            }
        }
    }
    Shortcut {
        enabled: viewer.visible && !controls.item && !viewer.viewerController.panoramaEnabled
        sequences: ["Left", "PgUp"]
        onActivated: viewer.viewerController.showPrevious()
    }
    Shortcut {
        enabled: viewer.visible && !controls.item && !viewer.viewerController.panoramaEnabled
        sequences: ["Right", "PgDown", "Space"]
        onActivated: viewer.viewerController.showNext()
    }

    onVisibleChanged: {
        if (visible)
            return
        viewer.pendingContextMenuPosition = null
        viewer.pendingOpenFilePicker = false
        loadingIndicator.active = false
        if (controls.status === Loader.Loading)
            controls.active = false
    }

    readonly property bool needsControls: viewer.viewerController.panoramaEnabled
        || viewer.viewerController.rawParametersRequired || viewer.viewerController.errorText.length > 0
    onNeedsControlsChanged: {
        if (needsControls)
            controls.active = true
    }
    readonly property bool rawParametersRequired: viewerController.rawParametersRequired
    onRawParametersRequiredChanged: {
        if (rawParametersRequired && visible && viewer.controlsItem)
            viewer.controlsItem.editRawParameters()
    }
}
