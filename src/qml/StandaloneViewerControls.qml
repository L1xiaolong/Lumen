import QtQuick
import MvpViewQml
import "Pages"

FullScreenPage {
    id: page
    required property var viewerWindow

    visible: viewerWindow.visible
    controller: viewerWindow.viewerController
    propertiesController: viewerWindow.viewerProperties
    rawController: viewerWindow.viewerRawParameters
    settingsController: appSettings
    undoController: viewerWindow.host
    clipboardController: viewerWindow.viewerClipboard
    messageParent: viewerWindow.presentationOverlay
    usesExternalCanvas: true
    externalCanvas: viewerWindow.imageCanvas
    standaloneMode: true
    canCompareSelection: !viewerWindow.host.includeSiblings
        && controller.paths.length >= 2 && controller.paths.length <= 4
    externalModalVisible: !!picker.item && picker.item.visible
    onImageFrameReady: viewerWindow.host.reportImageDrawn()
    onCloseRequested: viewerWindow.host.close()
    onOpenFilePickerRequested: {
        picker.active = true
        picker.item.open()
    }
    onOpenInWorkspaceRequested: viewerWindow.host.openInWorkspace()
    onCompareRequested: viewerWindow.host.openCompare()

    function prepareForImages() {
        if (picker.item)
            picker.item.close()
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
