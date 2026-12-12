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
        iconName: "fit"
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
        iconName: "folder-pane-plus"
        objectName: "itemAddProjectAction"
        visible: root.isFolder && !!root.workspaceController && root.workspaceController.addProject !== undefined
        text: qsTr("Add to Projects")
        onTriggered: root.workspaceController.addProject(root.itemPath, true)
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "cut"
        text: qsTr("Cut")
        shortcutText: Qt.platform.os === "osx" ? "" : "Ctrl+X"
        onTriggered: root.controller.copySelected(true)
    }
    AppMenuItem {
        iconName: "copy"
        text: qsTr("Copy")
        shortcutText: Qt.platform.os === "osx" ? "⌘C" : "Ctrl+C"
        onTriggered: root.controller.copySelected(false)
    }
    AppMenuSeparator {}
    AppMenuItem {
        iconName: "rename"
        text: qsTr("Rename…")
        enabled: root.controller.selectionCount === 1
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
        text: (Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : qsTr("Show in File Explorer"))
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
