pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

MenuSeparator {
    // Mirror AppMenuItem: an invisible row must collapse instead of reserving space.
    implicitHeight: visible ? 9 : 0
    height: visible ? 9 : 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    contentItem: Item {
        implicitHeight: 9
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            height: 1
            color: Theme.borderSubtle
        }
    }
}
