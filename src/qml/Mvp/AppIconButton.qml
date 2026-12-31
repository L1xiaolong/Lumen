pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Button {
    id: control
    Accessible.name: text.length > 0 ? text : toolTipText
    Accessible.description: toolTipText
    Accessible.checkable: checkable || toggleSemantic
    Accessible.checked: visualActive
    Accessible.onPressAction: if (enabled) animateClick()

    property url iconSource
    readonly property bool hasIcon: iconSource.toString().length > 0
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
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity
    scale: control.down ? 0.93 : 1.0
    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }

    background: Rectangle {
        color: (control.visualActive && !control.suppressCheckedBackground)
               ? (control.forceDark
                  ? (control.down || control.hovered ? "#323558" : "#282A44")
                  : (control.down || control.hovered ? Theme.accentHoverSurface : Theme.accentSurface))
               : control.forceDark
                 ? (control.down ? "#24FFFFFF" : control.hovered ? "#18FFFFFF" : "transparent")
                 : (control.down ? Theme.pressedSurface : control.hovered ? Theme.softHover : "transparent")
        radius: Theme.radiusMd
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }

        Rectangle {
            visible: control.visualFocus
            anchors.fill: parent
            anchors.margins: -2
            radius: parent.radius + 2
            color: "transparent"
            border.width: 2
            border.color: Theme.focusRing
        }
    }

    contentItem: Item {
        Row {
            id: contentRow
            spacing: (control.compact || !control.hasIcon) ? 0 : 6
            anchors.centerIn: parent
            Image {
                objectName: "iconImage"
                visible: control.hasIcon
                width: control.hasIcon ? control.renderedIconSize : 0
                height: control.hasIcon ? control.renderedIconSize : 0
                source: control.iconSource
                sourceSize: Theme.iconSourceSize(control.renderedIconSize,
                                                 control.renderedIconSize,
                                                 Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
            Text {
                visible: !control.compact
                text: control.text
                color: control.forceDark
                       ? (control.visualActive ? "#8E97FF" : "#F4F4F6")
                       : (control.visualActive ? Theme.accent : Theme.graphiteInk)
                font.family: Theme.uiFont
                font.pixelSize: Theme.bodyFontSize
                font.weight: Font.Medium
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    ToolTip.visible: (control.hovered || control.visualFocus) && control.toolTipText.length > 0
    ToolTip.text: control.toolTipText + (control.shortcutText.length > 0 ? " · " + control.shortcutText : "")
    ToolTip.delay: 500
}
