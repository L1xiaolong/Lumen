import QtQuick
import QtQuick.Controls

Button {
    id: root
    property bool primary: false
    property bool destructive: false

    implicitHeight: 28
    implicitWidth: Math.max(68, label.implicitWidth + 24)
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
        font.pixelSize: 12
        font.weight: (root.primary || root.destructive) ? Theme.emphasisFontWeight : Theme.bodyFontWeight
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: 6
        color: root.primary
               ? (root.down ? Theme.primaryButtonPressed : root.hovered ? Theme.primaryButtonHover : Theme.primaryButton)
               : root.destructive
                 ? (root.down ? Theme.dangerButtonPressed : root.hovered ? Theme.dangerButtonHover : Theme.dangerButton)
                 : (root.down ? Theme.pressedSurface : root.hovered ? Theme.softHover : Theme.raisedSurface)
        border.width: root.visualFocus ? 2 : (root.primary || root.destructive) ? 0 : 1
        border.color: root.visualFocus ? Theme.probeBlue : Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }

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
