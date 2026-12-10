import QtQuick
import QtQuick.Controls
import "."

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
        Canvas {
            anchors.centerIn: parent
            visible: root.checked
            width: 12
            height: 12
            antialiasing: true
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = Theme.primaryButtonText
                ctx.lineWidth = 2
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.beginPath()
                ctx.moveTo(2.2, 6.2)
                ctx.lineTo(4.9, 9.0)
                ctx.lineTo(9.8, 3.2)
                ctx.stroke()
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
