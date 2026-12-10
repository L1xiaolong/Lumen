pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "."

Dialog {
    id: root
    objectName: "rawParametersDialog"
    property var controller: null
    property string iconPrefix: Theme.iconPrefix
    property point dragPointerOrigin: Qt.point(0, 0)
    property point dragDialogOrigin: Qt.point(0, 0)
    modal: true
    focus: true
    width: parent ? Math.min(600, parent.width - 48) : 600
    height: parent ? Math.min(680, parent.height - 40) : 680
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: Theme.popupBorderWidth
    closePolicy: Popup.CloseOnEscape
    // Keep the underlying image un-dimmed so real-time white balance / gamma edits stay accurate.
    Overlay.modal: Rectangle { color: "transparent" }
    background: Rectangle {
        color: Theme.paperWhite
        radius: Theme.popupRadius
        border.color: Theme.borderStrong
        border.width: Theme.popupBorderWidth

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            z: -1
            radius: Theme.popupRadius + 3
            color: "transparent"
            border.width: 3
            border.color: Theme.elevationHalo
        }
    }
    function openForPath(path) {
        content.finishEditing()
        if (controller) controller.loadPath(path)
        open()
    }
    function clampPosition() {
        if (!parent) return
        x = Math.max(0, Math.min(Math.max(0, parent.width - width), x))
        y = Math.max(0, Math.min(Math.max(0, parent.height - height), y))
    }
    onAboutToShow: {
        x = parent ? Math.round((parent.width - width) / 2) : 0
        y = parent ? Math.round((parent.height - height) / 2) : 0
    }
    onWidthChanged: if (visible) clampPosition()
    onHeightChanged: if (visible) clampPosition()
    Connections {
        target: root.parent
        function onWidthChanged() { if (root.visible) root.clampPosition() }
        function onHeightChanged() { if (root.visible) root.clampPosition() }
    }
    onClosed: { content.finishEditing(); if (controller) controller.clear() }
    contentItem: RawParametersContent {
        id: content
        color: "transparent"
        modalParent: root.parent
        controller: root.controller
        iconPrefix: root.iconPrefix
        inspectionActive: root.visible
        draggable: true
        onHeaderDragStarted: function(position) {
            root.dragPointerOrigin = position
            root.dragDialogOrigin = Qt.point(root.x, root.y)
        }
        onHeaderDragMoved: function(position) {
            root.x = root.dragDialogOrigin.x + position.x - root.dragPointerOrigin.x
            root.y = root.dragDialogOrigin.y + position.y - root.dragPointerOrigin.y
            root.clampPosition()
        }
        onCloseRequested: root.close()
    }
}
