pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

DropArea {
    id: area
    required property var controller
    required property string directory
    property bool showDropLabel: false
    readonly property string dropLabel: (action === Qt.MoveAction ? qsTr("Move to %1") : qsTr("Copy to %1"))
        .arg(directory.split(/[\\/]/).filter(part => part.length > 0).pop() || directory)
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
    Rectangle {
        parent: area.showDropLabel ? area.parent : area
        anchors.centerIn: area
        z: 4
        visible: area.showDropLabel && area.hovering
        width: Math.min(Math.max(0, area.width - 24), status.implicitWidth + 24)
        height: 30
        radius: height / 2
        color: Theme.raisedSurface
        border.color: Theme.dropHighlightBorder

        Text {
            id: status
            anchors.fill: parent
            anchors.margins: 10
            text: area.dropLabel
            textFormat: Text.PlainText
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideMiddle
        }
    }
    ToolTip.visible: hovering && !showDropLabel
    ToolTip.text: dropLabel
}
