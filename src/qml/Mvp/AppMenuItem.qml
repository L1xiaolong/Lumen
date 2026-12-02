import QtQuick
import QtQuick.Controls
import "."

MenuItem {
    id: control
    property string shortcutText: ""
    property bool destructive: false
    property bool showCheckSlot: false
    property bool checkedMark: false

    // QQuickMenu still accounts for an invisible item's implicit size when calculating its
    // content height. Conditional actions must collapse completely instead of leaving a blank row.
    implicitHeight: visible ? 30 : 0
    height: visible ? 30 : 0
    leftPadding: 10
    rightPadding: 10
    topPadding: 0
    bottomPadding: 0

    contentItem: Item {
        implicitHeight: labelText.implicitHeight
        implicitWidth: (control.showCheckSlot ? 18 : 0)
                       + labelText.implicitWidth
                       + (control.shortcutText.length > 0 ? shortcutLabel.implicitWidth + 20 : 0)
                       + (control.subMenu ? 16 : 0)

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
            id: labelText
            anchors.left: parent.left
            anchors.leftMargin: control.showCheckSlot ? 18 : 0
            anchors.right: shortcutLabel.visible ? shortcutLabel.left : parent.right
            anchors.rightMargin: shortcutLabel.visible ? 12 : (control.subMenu ? 16 : 0)
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            text: control.text
            elide: Text.ElideRight
            color: !control.enabled ? Theme.faintInk
                  : control.destructive ? Theme.danger : Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: 13
        }

        Text {
            id: shortcutLabel
            visible: control.shortcutText.length > 0
            anchors.right: parent.right
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            text: control.shortcutText
            color: Theme.faintInk
            font.family: Theme.monoFont
            font.pixelSize: 11
        }
    }

    background: Rectangle {
        radius: 5
        color: control.highlighted && control.enabled ? Theme.explorerSelectionBg : "transparent"
    }
}
