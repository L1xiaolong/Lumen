pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Switch {
    id: root
    implicitWidth: 36
    implicitHeight: 28
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    indicator: Rectangle {
        x: root.width - width
        y: (root.height - height) / 2
        width: 36
        height: 20
        radius: 10
        color: root.checked
               ? (root.hovered ? Theme.primaryButtonHover : Theme.primaryButton)
               : (root.hovered ? (Theme.darkMode ? "#383840" : "#D4D4D8") : Theme.opticalGray)
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        Rectangle {
            visible: root.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: parent.radius + 3
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
        }

        Rectangle {
            x: root.checked ? parent.width - width - 2 : 2
            y: 2
            width: 16
            height: 16
            radius: 8
            color: root.checked ? Theme.primaryButtonText : Theme.raisedSurface
            Behavior on x { NumberAnimation { duration: Theme.fast; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Item { }
}
