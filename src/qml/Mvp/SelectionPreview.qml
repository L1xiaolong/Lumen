pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Row {
    id: root
    property var paths: []
    property int total: paths.length
    property string detail: ""
    spacing: 6
    Repeater {
        model: root.visible ? root.paths.slice(0, 3) : []
        delegate: Rectangle {
            required property string modelData
            width: 48
            height: 48
            radius: 6
            color: Theme.subtleSurface
            border.color: Theme.borderSubtle
            Image {
                anchors.fill: parent
                anchors.margins: 3
                source: "image://thumbnail/" + encodeURIComponent(parent.modelData)
                sourceSize: Qt.size(96, 96)
                asynchronous: true
                fillMode: Image.PreserveAspectFit
            }
        }
    }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, root.width - (48 + root.spacing) * Math.min(3, root.paths.length))
        text: root.total === 1 && root.paths.length ? root.paths[0].split(/[\\/]/).pop() +
                  (root.detail ? "\n" + root.detail : "") : root.total > 3 ? "+" + (root.total - 3) : ""
        textFormat: Text.PlainText
        color: Theme.mutedInk
        font.family: Theme.uiFont
        font.pixelSize: 12
        elide: Text.ElideMiddle
    }
}
