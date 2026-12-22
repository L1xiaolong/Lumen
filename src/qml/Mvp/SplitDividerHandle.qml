pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import MvpViewQml

// Shared SplitView divider handle with hover/press accent and double-click equal reset.
Rectangle {
    id: handleRoot
    property bool horizontal: true
    property bool handlePressed: SplitHandle.pressed
    property bool handleHovered: SplitHandle.hovered
    property real pressCoordinate: 0
    property double lastClickAt: 0

    signal doubleClicked()

    implicitWidth: horizontal ? 5 : 0
    implicitHeight: horizontal ? 0 : 5
    color: "transparent"

    onHandlePressedChanged: {
        const coord = horizontal ? x : y
        if (handlePressed) {
            pressCoordinate = coord
            return
        }
        if (Math.abs(coord - pressCoordinate) > 1) {
            lastClickAt = 0
            return
        }
        const now = Date.now()
        if (now - lastClickAt <= 500) {
            doubleClicked()
            lastClickAt = 0
        } else {
            lastClickAt = now
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: handleRoot.horizontal ? (handleRoot.handlePressed || handleRoot.handleHovered ? 2 : 1) : parent.width
        height: handleRoot.horizontal ? parent.height : (handleRoot.handlePressed || handleRoot.handleHovered ? 2 : 1)
        color: handleRoot.handlePressed || handleRoot.handleHovered ? Theme.accent : Theme.borderSubtle
    }
}
