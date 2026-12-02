import QtQuick
import "."

// Single sort-mode menu shared by the toolbar control and the workspace context
// menu, so both always offer the same wording and mode order.
AppMenu {
    id: root

    required property var controller

    title: qsTr("Sort by")

    AppMenuItem {
        objectName: "sortByNameAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 0
        text: qsTr("Name")
        onTriggered: root.controller.setSortMode(0)
    }
    AppMenuItem {
        objectName: "sortByModifiedAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 1
        text: qsTr("Modified time")
        onTriggered: root.controller.setSortMode(1)
    }
    AppMenuItem {
        objectName: "sortBySizeAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 2
        text: qsTr("File size")
        onTriggered: root.controller.setSortMode(2)
    }
    AppMenuItem {
        objectName: "sortByTypeAction"
        showCheckSlot: true
        checkedMark: root.controller.sortMode === 3
        text: qsTr("File type")
        onTriggered: root.controller.setSortMode(3)
    }
}
