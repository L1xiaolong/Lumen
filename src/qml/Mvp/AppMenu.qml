pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Menu {
    id: control
    // Keep all custom menus attached to the Qt Quick window's input and focus routing.
    popupType: Popup.Item
    width: Math.min(340, implicitWidth)
    padding: 5
    topPadding: 5
    bottomPadding: 5
    margins: 8

    transformOrigin: y < 0 ? Item.BottomLeft : Item.TopLeft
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

    background: ElevatedSurface { level: 1; implicitWidth: 220 }
}
