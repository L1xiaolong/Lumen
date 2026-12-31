pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Rectangle {
    id: root
    property string path: ""
    property int frameIndex: -1
    property bool smoothDisplay: true
    property var viewportRectangles: []
    property bool interactiveLook: false
    signal lookAtRequested(real normalizedX, real normalizedY)

    radius: 4
    color: Theme.inspectionOverlay
    border.width: 1
    border.color: Theme.inspectionOverlayBorder

    NavigationThumbnail {
        id: navImage
        anchors.fill: parent
        anchors.margins: 3
        path: root.path
        frameIndex: root.frameIndex
        sourceSize: Theme.iconSourceSize(90, 65, Screen.devicePixelRatio)
        fillMode: Image.Stretch
        smooth: root.smoothDisplay
        mipmap: root.smoothDisplay
        opacity: 0.78
    }

    Repeater {
        model: root.viewportRectangles.length
        Item {
            required property int index
            readonly property rect vp: root.viewportRectangles[index] || Qt.rect(0, 0, 0, 0)
            visible: vp.width > 0 && vp.height > 0
            x: navImage.x + vp.x * navImage.width
            y: navImage.y + vp.y * navImage.height
            width: vp.width * navImage.width
            height: vp.height * navImage.height

            // Dual-contrast outer dark halo + inner crisp white frame stays visible
            // on both bright snow/sky photos and dark night scenes.
            Rectangle {
                anchors.fill: parent
                anchors.margins: -1
                color: "transparent"
                border.width: 1
                border.color: "#B3000000"
            }
            Rectangle {
                anchors.fill: parent
                color: "#18FFFFFF"
                border.width: 1
                border.color: "#F5FFFFFF"
            }
        }
    }

    HoverHandler {
        id: navHover
        parent: navImage
        enabled: root.visible && root.interactiveLook
        cursorShape: Qt.PointingHandCursor
    }
    TapHandler {
        parent: navImage
        enabled: navHover.enabled
        onTapped: function(eventPoint) {
            if (navImage.width > 0 && navImage.height > 0) {
                root.lookAtRequested(eventPoint.position.x / navImage.width,
                                     eventPoint.position.y / navImage.height)
            }
        }
    }
}
