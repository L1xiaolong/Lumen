pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Item {
    id: root
    property int level: 2
    property color color: Theme.raisedSurface
    property real radius: level === 1 ? 10 : 14

    // Soft multi-layer elevation shadow rendered with batched rectangles so
    // popups stay crisp without linking QtQuick.Effects or allocating FBOs.
    Rectangle {
        readonly property real spread: root.level === 1 ? 5 : 11
        x: -spread
        y: (root.level === 1 ? 6 : 14) - spread * 0.4
        width: parent.width + spread * 2
        height: parent.height + spread * 2
        radius: root.radius + spread
        color: Theme.shadowAmbient
        opacity: 0.20
    }
    Rectangle {
        readonly property real spread: root.level === 1 ? 2.5 : 6
        x: -spread
        y: (root.level === 1 ? 3.5 : 8) - spread * 0.35
        width: parent.width + spread * 2
        height: parent.height + spread * 2
        radius: root.radius + spread
        color: Theme.shadowAmbient
        opacity: 0.32
    }
    Rectangle {
        readonly property real spread: root.level === 1 ? 1 : 2.5
        x: -spread
        y: (root.level === 1 ? 2 : 4) - spread * 0.25
        width: parent.width + spread * 2
        height: parent.height + spread * 2
        radius: root.radius + spread
        color: Theme.shadowAmbient
        opacity: 0.42
    }
    Rectangle {
        x: -1
        y: 1
        width: parent.width + 2
        height: parent.height + 2
        radius: root.radius + 1
        color: Theme.shadowContact
        opacity: 0.72
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.color
        border.color: Theme.popupBorder
        Rectangle {
            visible: Theme.darkMode
            anchors.horizontalCenter: parent.horizontalCenter
            y: 1
            width: Math.max(0, parent.width - 2 * parent.radius)
            height: 1
            color: "#0DFFFFFF"
        }
    }
}
