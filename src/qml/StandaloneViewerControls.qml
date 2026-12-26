pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

FullScreenPage {
    id: page
    required property var viewerWindow

    visible: viewerWindow.visible
    controller: viewerWindow.viewerController
    propertiesController: viewerWindow.viewerProperties
    rawController: viewerWindow.viewerRawParameters
    settingsController: AppRuntime.appSettings
    undoController: viewerWindow.host
    clipboardController: viewerWindow.viewerClipboard
    messageParent: viewerWindow.presentationOverlay
    usesExternalCanvas: true
    externalCanvas: viewerWindow.imageCanvas
    standaloneMode: true
    windowedMode: !viewerWindow.host.fullScreen
    actualPixelsAllowed: !windowedMode || viewerWindow.canvasNavigation.actualPixelsAllowed === true
    canCompareSelection: !viewerWindow.host.includeSiblings
        && controller.paths.length >= 2 && controller.paths.length <= 4
    readonly property NativeFileDialog pickerDialog: picker.item as NativeFileDialog
    externalModalVisible: !!pickerDialog && pickerDialog.visible
    onImageFrameReady: viewerWindow.host.reportImageDrawn()
    onCloseRequested: viewerWindow.host.close()
    onToggleFullScreenRequested: viewerWindow.host.toggleFullScreen()
    onExitFullScreenRequested: viewerWindow.host.exitFullScreen()
    onOpenFilePickerRequested: {
        picker.active = true
        if (pickerDialog)
            pickerDialog.open()
    }
    onOpenInWorkspaceRequested: viewerWindow.host.openInWorkspace()
    onCompareRequested: viewerWindow.host.openCompare()

    function prepareForImages() {
        if (pickerDialog)
            pickerDialog.close()
        resetForOpen()
        forceActiveFocus()
    }

    Loader {
        id: picker
        active: false
        sourceComponent: NativeFileDialog {
            title: qsTranslate("FullScreenPage", "Open images…")
            mode: NativeFileDialog.OpenFiles
            nameFilters: page.viewerWindow.host.imageFilters()
            onAccepted: page.viewerWindow.host.openFiles(selectedFiles)
        }
    }

    Shortcut {
        enabled: page.visible && !page.externalModalVisible && !page.hasBlockingModal
        sequences: [StandardKey.Close]
        onActivated: page.viewerWindow.host.close()
    }
}
