import QtQuick
import QtQuick.Controls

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
        width: 32
        height: 18
        radius: 9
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
            x: root.checked ? parent.width - width - 3 : 3
            y: 3
            width: 12
            height: 12
            radius: 6
            color: root.checked ? Theme.primaryButtonText : Theme.raisedSurface
            Behavior on x { NumberAnimation { duration: Theme.fast; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Item { }
}
