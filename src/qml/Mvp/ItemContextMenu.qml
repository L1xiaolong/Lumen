pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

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
        return !isFolder && (path.endsWith(".raw") || path.endsWith(".yuv") || path.endsWith(".rkraw"))
    }
    signal openRequested()
    signal resizeRequested()
    signal exportRequested()

    WindowTrashShortcut {
        targetWindow: root.opened && root.parent ? root.parent.Window.window : null
        enabled: root.opened && root.controller.selectionCount > 0
        onActivated: {
            root.dismiss()
            root.controller.moveSelectedToTrash()
        }
    }

    // Menu.visible controls the popup. Filter the entry in its parent instead.
    delegate: AppMenuItem {
        iconName: subMenu === copyAsMenu ? "copy" : subMenu === imageOperations ? "fit" : ""
        visible: subMenu !== imageOperations || !root.isFolder
    }

    AppMenuItem {
        visible: root.controller.selectionCount > 1
        enabled: false
        text: qsTr("%1 items selected").arg(root.controller.selectionCount)
    }
    AppMenuItem {
        iconName: "fullscreen"
        visible: !root.isFolder
        text: qsTr("Open full screen")
        onTriggered: root.openRequested()
    }
    AppMenuItem {
        iconName: "folder-open"
        visible: root.isFolder
        text: qsTr("Open folder")
        onTriggered: root.openRequested()
    }
    AppMenuItem {
        iconName: "compare"
        visible: !root.isFolder
        text: qsTr("Compare selected")
        enabled: root.workspaceController.canCompare
        onTriggered: root.workspaceController.compareSelected()
    }
    AppMenuItem {
        iconName: "settings"
        visible: root.isRawFile
        text: qsTr("RAW/YUV parameters…")
        enabled: root.controller.canEditRaw
        onTriggered: root.controller.editSelectedRawParameters()
    }
    AppMenuItem {
        iconName: "save"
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
        iconName: "rotate-ccw-square"
        visible: !root.isFolder && root.controller.canRestoreSelected
        text: qsTr("Restore original")
        onTriggered: root.controller.restoreSelected()
    }
    AppMenuItem {
        iconName: "folder-open"
        visible: root.isFolder
        text: qsTr("Paste into folder")
        enabled: root.controller.canPaste
        onTriggered: root.controller.pasteItemsInto(root.itemPath)
    }
    AppMenuItem {
        iconName: "folder-move"
        visible: root.isFolder && PlatformInfo.supportsMoveHere
        text: qsTranslate("FolderNavigator", "Move here")
        enabled: root.controller.canPaste
        onTriggered: root.controller.pasteItemsInto(root.itemPath, true)
    }
    AppMenuItem {
        iconName: "folder-pane-plus"
        objectName: "itemAddProjectAction"
        visible: root.isFolder && !!root.workspaceController && root.workspaceController.addProject !== undefined
        text: qsTr("Add to Projects")
        onTriggered: root.workspaceController.addProject(root.itemPath, true)
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "folder-new"
        text: qsTr("New folder with selection…")
        onTriggered: root.controller.organizeRequested(true, true)
    }
    AppMenuItem {
        iconName: "folder-move"
        text: qsTr("Move to…")
        onTriggered: root.controller.organizeRequested(true, false)
    }
    AppMenuItem {
        iconName: "folder-copy"
        text: qsTr("Copy to…")
        onTriggered: root.controller.organizeRequested(false, false)
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "cut"
        visible: PlatformInfo.supportsFileCut
        text: qsTr("Cut")
        shortcutText: PlatformInfo.shortcut("", "Ctrl+X")
        onTriggered: root.controller.copySelected(true)
    }
    AppMenuItem {
        iconName: "copy"
        text: qsTr("Copy")
        shortcutText: PlatformInfo.shortcut("⌘C", "Ctrl+C")
        onTriggered: root.controller.copySelected(false)
    }
    AppMenuItem {
        iconName: "duplicate"
        text: qsTr("Duplicate")
        shortcutText: PlatformInfo.shortcut("⌘D", "Ctrl+D")
        onTriggered: root.controller.duplicateSelected()
    }
    AppMenu {
        id: copyAsMenu
        title: qsTr("Copy as")
        AppMenuItem {
            iconName: "link"
            text: qsTr("Copy path")
            onTriggered: root.controller.copyNames(root.controller.selectedPaths, true)
        }
        AppMenuItem {
            iconName: "file-text"
            text: qsTr("Copy filename")
            onTriggered: root.controller.copyNames(root.controller.selectedPaths, false)
        }
        AppMenuItem {
            iconName: "thumbnail-preview"
            text: qsTr("Copy image")
            enabled: !root.isFolder && root.controller.selectionCount === 1
            onTriggered: root.controller.copyImage(root.itemPath)
        }
    }
    AppMenuItem {
        iconName: "pane-copy"
        visible: root.workspaceController.paneCount === 2
        text: qsTr("Copy to other pane")
        shortcutText: "F5"
        onTriggered: root.workspaceController.transferToOtherPane(false)
    }
    AppMenuItem {
        iconName: "pane-move"
        visible: root.workspaceController.paneCount === 2
        text: qsTr("Move to other pane")
        shortcutText: "F6"
        onTriggered: root.workspaceController.transferToOtherPane(true)
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "rename"
        text: root.controller.selectionCount > 1 ? qsTr("Batch rename…") : qsTr("Rename…")
        enabled: root.controller.selectionCount > 0
        onTriggered: root.controller.renameSelected()
    }
    AppMenuItem {
        iconName: "trash"
        text: qsTr("Move to Trash")
        shortcutText: FileShortcuts.label(FileShortcuts.bindings.trash.slice(0, 1))
        destructive: true
        onTriggered: root.controller.moveSelectedToTrash()
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "folder-open"
        text: PlatformInfo.isMacOS ? qsTr("Reveal in Finder")
            : (PlatformInfo.isWindows ? qsTr("Show in File Explorer") : qsTr("Show in File Manager"))
        enabled: root.controller.selectionCount === 1
        onTriggered: root.controller.revealSelected()
    }
    AppMenuItem {
        iconName: "info"
        text: qsTr("Properties")
        shortcutText: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1))
        enabled: root.controller.selectionCount === 1
        onTriggered: root.controller.showSelectedProperties()
    }
}
