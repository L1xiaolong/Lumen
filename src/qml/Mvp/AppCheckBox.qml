pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

// Styled checkbox for dialog option rows. Uses the shared input tokens so it
// reads as part of the same control family as AppTextField and SettingsButton.
CheckBox {
    id: root

    spacing: 8
    implicitHeight: 32
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    font.family: Theme.uiFont
    font.pixelSize: Theme.captionFontSize

    indicator: Rectangle {
        implicitWidth: 18
        implicitHeight: 18
        x: root.leftPadding
        y: parent.height / 2 - height / 2
        radius: 4
        color: root.checked ? Theme.primaryButton : Theme.searchFieldSurface
        border.width: 1
        border.color: root.checked ? Theme.primaryButton
                    : root.hovered ? Theme.searchFieldHoverBorder : Theme.searchFieldBorder
        Rectangle {
            visible: root.visualFocus
            anchors.fill: parent
            anchors.margins: -3
            radius: parent.radius + 3
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
        }
        Item {
            anchors.centerIn: parent
            visible: root.checked
            width: 12
            height: 12
            // Vector checkmark built from two antialiased strokes (replaces heavyweight 2D Canvas).
            Rectangle {
                x: 1.5
                y: 6.5
                width: 4.5
                height: 1.9
                radius: 0.95
                rotation: 45
                transformOrigin: Item.Center
                antialiasing: true
                color: Theme.primaryButtonText
            }
            Rectangle {
                x: 3.7
                y: 5.2
                width: 7.4
                height: 1.9
                radius: 0.95
                rotation: -50
                transformOrigin: Item.Center
                antialiasing: true
                color: Theme.primaryButtonText
            }
        }
    }

    contentItem: Text {
        text: root.text
        color: Theme.graphiteInk
        font.family: root.font.family
        font.pixelSize: root.font.pixelSize
        verticalAlignment: Text.AlignVCenter
        leftPadding: root.indicator.width + root.spacing
    }
}
