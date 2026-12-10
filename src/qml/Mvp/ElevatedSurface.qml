import QtQuick
import QtQuick.Effects

Item {
    id: root
    property int level: 2
    property color color: Theme.raisedSurface
    property real radius: level === 1 ? 10 : 14

    RectangularShadow {
        anchors.fill: parent
        radius: root.radius
        offset: Qt.vector2d(0, root.level === 1 ? 6 : 16)
        blur: root.level === 1 ? 18 : 40
        spread: -4
        color: Theme.shadowAmbient
    }
    RectangularShadow {
        anchors.fill: parent
        radius: root.radius
        offset: Qt.vector2d(0, 1)
        blur: 3
        color: Theme.shadowContact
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
