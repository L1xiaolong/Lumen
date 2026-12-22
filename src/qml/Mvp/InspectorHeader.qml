pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Item {
    id: root
    property string title: ""
    property string fileName: ""
    property string closeToolTip: qsTr("Close")
    property string iconPrefix: Theme.iconPrefix
    property bool draggable: false
    property bool compactMode: false
    property string dragObjectName: "inspectorDragHeader"
    property string closeObjectName: "closeInspectorButton"
    signal closeRequested()
    signal dragStarted(point position)
    signal dragMoved(point position)
    implicitHeight: compactMode ? 32 : 56
    height: implicitHeight
    MouseArea {
        objectName: root.dragObjectName
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: parent.width - (root.compactMode ? 0 : 44)
        enabled: root.draggable
        acceptedButtons: Qt.LeftButton
        preventStealing: true
        cursorShape: Qt.SizeAllCursor
        onPressed: function(mouse) { root.dragStarted(mapToItem(null, mouse.x, mouse.y)) }
        onPositionChanged: function(mouse) { if (pressed) root.dragMoved(mapToItem(null, mouse.x, mouse.y)) }
    }
    Text {
        visible: !root.compactMode
        x: 14; y: 7; height: 22
        width: parent.width - 56
        text: root.title
        verticalAlignment: Text.AlignVCenter
        color: Theme.graphiteInk
        font.family: Theme.uiFont
        font.pixelSize: 13
        font.weight: Theme.emphasisFontWeight
        elide: Text.ElideRight
    }
    Text {
        id: nameLabel
        x: 14
        y: root.compactMode ? 6 : 29
        height: 20
        width: parent.width - (root.compactMode ? 28 : 56)
        text: root.fileName
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideMiddle
        color: root.compactMode ? Theme.graphiteInk : Theme.mutedInk
        font.family: Theme.uiFont
        font.pixelSize: 12
        font.weight: root.compactMode ? Theme.emphasisFontWeight : Font.Normal
        HoverHandler { id: nameHover }
        ToolTip.visible: nameHover.hovered && truncated
        ToolTip.text: text
    }
    AppIconButton {
        visible: !root.compactMode
        objectName: root.closeObjectName
        anchors.right: parent.right; anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        controlSize: 28
        renderedIconSize: 15
        iconSource: root.iconPrefix + "close.svg"
        toolTipText: root.closeToolTip
        Accessible.name: toolTipText
        onClicked: root.closeRequested()
    }
}
