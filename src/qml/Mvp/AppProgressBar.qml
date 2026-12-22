pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

ProgressBar {
    id: control
    implicitHeight: 4
    padding: 0

    background: Rectangle {
        radius: height / 2
        color: Theme.opticalGray
    }

    contentItem: Item {
        clip: true
        Rectangle {
            visible: !control.indeterminate
            width: parent.width * control.visualPosition
            height: parent.height
            radius: height / 2
            color: Theme.primaryButton
            Behavior on width {
                NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            }
        }
        Rectangle {
            id: pulse
            visible: control.indeterminate && control.visible
            property real phase: 0
            width: Math.max(36, parent.width * 0.28)
            height: parent.height
            x: (parent.width + width) * phase - width
            radius: height / 2
            color: Theme.primaryButton
            NumberAnimation on phase {
                from: 0
                to: 1
                duration: 1200
                loops: Animation.Infinite
                running: control.indeterminate && control.visible
                easing.type: Easing.InOutSine
            }
        }
    }
}
