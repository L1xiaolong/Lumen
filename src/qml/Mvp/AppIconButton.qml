import QtQuick
import QtQuick.Controls
import "."

Button {
    id: control
    Accessible.name: text.length > 0 ? text : toolTipText
    Accessible.description: toolTipText
    Accessible.checkable: checkable || toggleSemantic
    Accessible.checked: visualActive
    Accessible.onPressAction: if (enabled) animateClick()

    property url iconSource
    property string toolTipText: text
    property string shortcutText: ""
    property bool compact: text.length === 0
    property bool activeState: false
    property bool toggleSemantic: false
    readonly property bool visualActive: checked || activeState
    property bool suppressCheckedBackground: false
    property bool forceDark: false
    property int controlSize: Theme.touchTarget
    property int renderedIconSize: Theme.iconSize

    implicitWidth: compact ? controlSize : contentRow.implicitWidth + 20
    implicitHeight: controlSize
    padding: 0
    opacity: enabled ? 1 : Theme.disabledOpacity
    scale: control.down ? 0.93 : 1.0
    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }

    background: Rectangle {
        color: (control.visualActive && !control.suppressCheckedBackground)
               ? (control.forceDark
                  ? (control.down || control.hovered ? "#383852" : "#2D2D43")
                  : (control.down || control.hovered ? Theme.accentHoverSurface : Theme.accentSurface))
               : control.forceDark
                 ? (control.down ? "#303037" : control.hovered ? "#28282E" : "transparent")
                 : (control.down ? Theme.pressedSurface : control.hovered ? Theme.softHover : "transparent")
        radius: 6
        border.width: control.visualFocus ? 1 : 0
        border.color: Theme.probeBlue
    }

    contentItem: Item {
        Row {
            id: contentRow
            spacing: control.compact ? 0 : 6
            anchors.centerIn: parent
            Image {
                objectName: "iconImage"
                width: control.renderedIconSize
                height: control.renderedIconSize
                source: control.iconSource
                sourceSize: Qt.size(control.renderedIconSize * 2,
                                    control.renderedIconSize * 2)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
            Text {
                visible: !control.compact
                text: control.text
                color: control.forceDark
                       ? (control.visualActive ? "#A5A5FF" : "#DDDDE2")
                       : (control.visualActive ? Theme.accent : Theme.graphiteInk)
                font.family: Theme.uiFont
                font.pixelSize: 13
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    ToolTip.visible: (hovered || visualFocus) && toolTipText.length > 0
    ToolTip.text: toolTipText + (shortcutText.length > 0 ? " · " + shortcutText : "")
    ToolTip.delay: 500
}
