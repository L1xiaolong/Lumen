import QtQuick
import QtQuick.Controls

MenuSeparator {
    // Mirror AppMenuItem: an invisible row must collapse instead of reserving space.
    implicitHeight: visible ? 6 : 0
    height: visible ? 6 : 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    contentItem: Item {
        implicitHeight: 6
    }
}
