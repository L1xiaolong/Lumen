pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

AppMenu {
    id: root
    objectName: "imageOperationsMenu"
    required property var controller
    readonly property bool multipleSelected: controller.selectionCount > 1
    signal resizeRequested()

    title: multipleSelected ? qsTr("Batch image operations") : qsTr("Image operations")
    enabled: controller.canTransform

    AppMenuItem {
        iconName: "rotate-ccw-square"
        text: qsTr("Rotate 90° counterclockwise")
        onTriggered: root.controller.rotateSelectedCounterClockwise()
    }
    AppMenuItem {
        iconName: "rotate-cw-square"
        text: qsTr("Rotate 90° clockwise")
        onTriggered: root.controller.rotateSelectedClockwise()
    }
    AppMenuItem {
        iconName: "fit"
        text: root.multipleSelected ? qsTr("Resize images…") : qsTr("Resize image…")
        onTriggered: root.resizeRequested()
    }
}
