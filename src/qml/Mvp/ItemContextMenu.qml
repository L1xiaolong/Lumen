import QtQuick
import MvpViewQml
import "."

AppMenu {
    id: root

    required property var controller
    property var workspaceController: controller
    property string itemPath: ""
    property bool isFolder: false
    readonly property int exportCount: controller && controller.exportableSelection
                                       ? controller.exportableSelection.length : 0
    readonly property bool isRawFile: {
        const path = itemPath.toLowerCase()
        return !isFolder && (path.endsWith(".raw") || path.endsWith(".yuv"))
    }
    readonly property bool folderIsFavorite: isFolder && !!workspaceController &&
        !!workspaceController.favoriteFolders && workspaceController.favoriteFolders.length > 0 &&
        workspaceController.isFavoriteFolder(itemPath)
    signal openRequested()
    signal resizeRequested()
    signal exportRequested()

    // Menu.visible controls the popup. Filter the entry in its parent instead.
    delegate: AppMenuItem {
        visible: subMenu !== imageOperations || !root.isFolder
    }

    AppMenuItem {
        visible: !root.isFolder
        text: qsTr("Open full screen")
        onTriggered: root.openRequested()
    }
    AppMenuItem {
        visible: root.isFolder
        text: qsTr("Open folder")
        onTriggered: root.openRequested()
    }
    AppMenuItem {
        visible: !root.isFolder
        text: qsTr("Compare selected")
        enabled: root.workspaceController.canCompare
        onTriggered: root.workspaceController.compareSelected()
    }
    AppMenuItem {
        visible: root.isRawFile
        text: qsTr("RAW/YUV parameters…")
        enabled: root.controller.canEditRaw
        onTriggered: root.controller.editSelectedRawParameters()
    }
    AppMenuItem {
        objectName: "imageExportAction"
        visible: !root.isFolder
        enabled: root.exportCount > 0
        text: root.exportCount > 1 ? qsTr("Export selected images…") : qsTr("Save As…")
        onTriggered: root.exportRequested()
    }
    ImageOperationsMenu {
        id: imageOperations
        controller: root.controller
        onResizeRequested: root.resizeRequested()
    }
    AppMenuItem {
        visible: !root.isFolder && root.controller.canRestoreSelected
        text: qsTr("Restore original")
        onTriggered: root.controller.restoreSelected()
    }
    AppMenuItem {
        visible: root.isFolder
        text: qsTr("Paste into folder")
        enabled: root.controller.canPaste
        onTriggered: root.controller.pasteItemsInto(root.itemPath)
    }
    AppMenuItem {
        objectName: "itemPinFolderAction"
        visible: root.isFolder && !!root.workspaceController && !!root.workspaceController.favoriteFolderModel
        text: root.folderIsFavorite ? qsTranslate("FolderNavigator", "Unpin from Favorites")
                                    : qsTranslate("FolderNavigator", "Pin to Favorites")
        onTriggered: root.workspaceController.setFolderFavorite(root.itemPath, !root.folderIsFavorite)
    }
    AppMenuSeparator {}
    AppMenuItem {
        text: qsTr("Cut")
        shortcutText: Qt.platform.os === "osx" ? "" : "Ctrl+X"
        onTriggered: root.controller.copySelected(true)
    }
    AppMenuItem {
        text: qsTr("Copy")
        shortcutText: Qt.platform.os === "osx" ? "⌘C" : "Ctrl+C"
        onTriggered: root.controller.copySelected(false)
    }
    AppMenuItem {
        text: qsTr("Rename…")
        enabled: root.controller.selectionCount === 1
        onTriggered: root.controller.renameSelected()
    }
    AppMenuItem {
        text: qsTr("Move to Trash")
        shortcutText: FileShortcuts.label(FileShortcuts.bindings.trash.slice(0, 1))
        destructive: true
        onTriggered: root.controller.moveSelectedToTrash()
    }
    AppMenuSeparator {}
    AppMenuItem {
        text: (Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : qsTr("Show in File Explorer"))
        enabled: root.controller.selectionCount === 1
        onTriggered: root.controller.revealSelected()
    }
    AppMenuItem {
        text: qsTr("Properties")
        shortcutText: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1))
        enabled: root.controller.selectionCount === 1
        onTriggered: root.controller.showSelectedProperties()
    }
}
