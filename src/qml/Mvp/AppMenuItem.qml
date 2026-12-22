pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

MenuItem {
    id: control
    property string iconName: ""
    property bool reserveIcon: iconName.length > 0
    property string shortcutText: ""
    property bool destructive: false
    property bool showCheckSlot: false
    property bool checkedMark: false

    // QQuickMenu still accounts for an invisible item's implicit size when calculating its
    // content height. Conditional actions must collapse completely instead of leaving a blank row.
    implicitHeight: visible ? 30 : 0
    implicitWidth: visible
        ? Math.ceil(leftPadding + rightPadding + (reserveIcon ? 24 : 0) + (showCheckSlot ? 18 : 0) + titleLabel.implicitWidth
                    + (subMenu ? 24 : (shortcutText.length > 0 ? shortcutLabel.implicitWidth + 16 : 0)))
        : 0
    height: implicitHeight
    leftPadding: 10
    rightPadding: 10
    topPadding: 0
    bottomPadding: 0

    arrow: Item {
        visible: !!control.subMenu
        implicitWidth: 12
        implicitHeight: 12
        anchors.right: parent.right
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter

        Image {
            anchors.centerIn: parent
            width: 12
            height: 12
            rotation: -90
            source: Theme.iconPrefix + "chevron-down.svg"
            sourceSize: Theme.iconSourceSize(12, 12, Screen.devicePixelRatio)
            fillMode: Image.PreserveAspectFit
            opacity: control.enabled ? 0.55 : 0.25
            smooth: true
            mipmap: true
        }
    }

    contentItem: Item {
        Image {
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            height: 16
            sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
            source: control.iconName ? Theme.iconPrefix + control.iconName + ".svg" : ""
            opacity: control.enabled ? 1 : 0.4
        }
        Rectangle {
            visible: control.showCheckSlot && control.checkedMark
            x: 4
            width: 6
            height: 6
            radius: 3
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.accent
        }

        Text {
            id: titleLabel
            anchors.left: parent.left
            anchors.leftMargin: (control.showCheckSlot ? 18 : 0) + (control.reserveIcon ? 24 : 0)
            anchors.right: parent.right
            anchors.rightMargin: control.subMenu ? 18 : (control.shortcutText.length > 0 ? shortcutLabel.implicitWidth + 10 : 0)
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            elide: Text.ElideRight
            color: !control.enabled ? Theme.faintInk
                  : control.destructive ? Theme.danger : Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: 13
        }
        Text {
            id: shortcutLabel
            visible: control.shortcutText.length > 0 && !control.subMenu
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: control.shortcutText
            color: Theme.faintInk
            font.family: Theme.monoFont
            font.pixelSize: 11
        }
    }

    background: Rectangle {
        radius: 6
        color: control.highlighted && control.enabled ? (control.destructive ? Theme.dangerSurface : Theme.softHover) : "transparent"
    }
}
