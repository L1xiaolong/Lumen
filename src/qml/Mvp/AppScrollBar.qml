pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

ScrollBar {
    id: control
    property bool alwaysVisibleWhenOverflow: false

    policy: alwaysVisibleWhenOverflow
            ? (size < 1.0 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff)
            : ScrollBar.AsNeeded
    padding: 2
    implicitWidth: orientation === Qt.Vertical ? 8 : 0
    implicitHeight: orientation === Qt.Horizontal ? 8 : 0

    contentItem: Rectangle {
        implicitWidth: control.orientation === Qt.Vertical ? (control.hovered || control.pressed ? 6 : 4) : 100
        implicitHeight: control.orientation === Qt.Horizontal ? (control.hovered || control.pressed ? 6 : 4) : 100
        radius: Math.min(width, height) / 2
        color: control.pressed ? Theme.faintInk : Theme.borderStrong
        opacity: control.alwaysVisibleWhenOverflow
                 ? (control.size < 1.0 ? (control.hovered || control.pressed ? 0.95 : 0.65) : 0)
                 : (control.active ? (control.hovered || control.pressed ? 0.95 : 0.6) : 0)
        Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
        Behavior on implicitWidth { NumberAnimation { duration: Theme.motionFast } }
        Behavior on implicitHeight { NumberAnimation { duration: Theme.motionFast } }
    }
    background: Item {}
}
