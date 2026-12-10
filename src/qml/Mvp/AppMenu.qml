import QtQuick
import QtQuick.Controls

Menu {
    id: control
    // Keep all custom menus attached to the Qt Quick window's input and focus routing.
    popupType: Popup.Item
    width: Math.min(340, implicitWidth)
    padding: 4
    topPadding: 4
    bottomPadding: 4
    margins: 8

    delegate: AppMenuItem {}

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
            NumberAnimation { property: "scale"; from: 1.0; to: 0.97; duration: Theme.motionFast; easing.type: Easing.InCubic }
        }
    }

    background: Rectangle {
        implicitWidth: 196
        color: Theme.raisedSurface
        radius: Theme.popupRadius
        border.color: Theme.borderStrong
        border.width: Theme.popupBorderWidth

        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            z: -1
            radius: Theme.popupRadius + 2
            color: "transparent"
            border.width: 2
            border.color: Theme.elevationHalo
        }
    }
}
