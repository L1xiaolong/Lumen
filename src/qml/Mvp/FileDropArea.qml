import QtQuick
import QtQuick.Controls
import "."

DropArea {
    id: area
    required property var controller
    required property string directory
    property int action: Qt.IgnoreAction
    property bool forceCopy: false
    readonly property bool hovering: containsDrag && action !== Qt.IgnoreAction

    function copyRequested(event) {
        return !(event.supportedActions & Qt.MoveAction) ||
               controller.copyModifierPressed()
    }

    function updateAction(event, refresh) {
        const copy = copyRequested(event)
        if (refresh || copy !== forceCopy) {
            forceCopy = copy
            action = event.hasUrls ? controller.fileDropAction(event.urls, directory, copy) : Qt.IgnoreAction
            if (!(action & event.supportedActions)) action = Qt.IgnoreAction
        }
        if (!event.hasUrls) event.accepted = false
        else event.accept(action)
    }

    onEntered: drag => updateAction(drag, true)
    onPositionChanged: drag => updateAction(drag, false)
    onDropped: drop => {
        updateAction(drop, true)
        if (action !== Qt.IgnoreAction)
            controller.dropFiles(drop.urls, directory, forceCopy)
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusMd
        visible: area.hovering
        color: Theme.dropHighlightOverlay
        border.color: Theme.dropHighlightBorder
        border.width: 2
    }
    ToolTip.visible: hovering
    ToolTip.text: (action === Qt.MoveAction ? qsTr("Move to %1") : qsTr("Copy to %1"))
        .arg(directory.split("/").pop() || directory)
}
