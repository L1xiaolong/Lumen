pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

// Single sort-mode menu shared by the toolbar control and the workspace context
// menu, so both always offer the same wording and mode order.
AppMenu {
    id: root

    required property var controller
    property var workspaceController: null

    function applySort(mode, descending) {
        const desc = descending === undefined
            ? (root.controller ? root.controller.sortDescending : false)
            : descending
        if (root.workspaceController && root.workspaceController.setWorkspaceSortOrder !== undefined)
            root.workspaceController.setWorkspaceSortOrder(mode, desc)
        else if (root.workspaceController && root.workspaceController.setWorkspaceSortMode !== undefined)
            root.workspaceController.setWorkspaceSortMode(mode)
        else if (root.controller)
            root.controller.setSortOrder(mode, desc)
    }

    title: qsTr("Sort by")

    AppMenuItem {
        objectName: "sortByNameAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 0
        text: qsTr("Name")
        onTriggered: root.applySort(0)
    }
    AppMenuItem {
        objectName: "sortByModifiedAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 1
        text: qsTr("Modified time")
        onTriggered: root.applySort(1)
    }
    AppMenuItem {
        objectName: "sortBySizeAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 2
        text: qsTr("File size")
        onTriggered: root.applySort(2)
    }
    AppMenuItem {
        objectName: "sortByTypeAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 3
        text: qsTr("File type")
        onTriggered: root.applySort(3)
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "sortAscendingAction"
        showCheckSlot: true
        checkedMark: !root.controller.sortDescending
        text: qsTr("Ascending")
        onTriggered: root.applySort(root.controller.sortMode, false)
    }
    AppMenuItem {
        objectName: "sortDescendingAction"
        showCheckSlot: true
        checkedMark: root.controller.sortDescending
        text: qsTr("Descending")
        onTriggered: root.applySort(root.controller.sortMode, true)
    }
}
