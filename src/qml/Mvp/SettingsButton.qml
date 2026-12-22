pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Button {
    id: root
    property bool primary: false
    property bool destructive: false

    implicitHeight: 32
    implicitWidth: Math.max(80, label.implicitWidth + 24)
    leftPadding: 12
    rightPadding: 12
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    scale: root.down ? 0.97 : 1.0
    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }

    contentItem: Text {
        id: label
        text: root.text
        color: (root.primary || root.destructive) ? "#FFFFFF" : Theme.graphiteInk
        font.family: Theme.uiFont
        font.pixelSize: 13
        font.weight: (root.primary || root.destructive) ? Theme.emphasisFontWeight : Theme.bodyFontWeight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: 7
        color: root.primary
               ? (root.down ? Theme.primaryButtonPressed : root.hovered ? Theme.primaryButtonHover : Theme.primaryButton)
               : root.destructive
                 ? (root.down ? Theme.dangerButtonPressed : root.hovered ? Theme.dangerButtonHover : Theme.dangerButton)
                 : (root.down ? Theme.pressedSurface : root.hovered ? Theme.softHover : Theme.raisedSurface)
        border.width: (root.primary || root.destructive) ? 0 : 1
        border.color: Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }

        // Outer focus ring remains visible on solid primary and destructive fills.
        Rectangle {
            visible: root.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: parent.radius + 3
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
        }

        // Subtle top inner highlight on filled action buttons
        Rectangle {
            visible: root.primary || root.destructive
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 1
            anchors.rightMargin: 1
            height: 1
            radius: 1
            color: "#26FFFFFF"
        }
    }
}
