pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Flow {
    id: root
    property string sequence: ""
    spacing: 3
    layoutDirection: Qt.RightToLeft
    Accessible.name: sequence
    // Keep named keys, alternatives and literal '+' keys readable.
    readonly property var keys: sequence.match(/[⌘⌥⇧⌃]|[^⌘⌥⇧⌃+]+|\+(?=\+|$)/g) || []
    Repeater {
        model: root.keys.slice().reverse()
        delegate: Rectangle {
            required property string modelData
            width: keyLabel.implicitWidth + 10
            height: 22
            radius: 4
            color: Theme.raisedSurface
            border.color: Theme.borderStrong
            Text {
                id: keyLabel
                anchors.centerIn: parent
                text: parent.modelData.trim()
                color: Theme.graphiteInk
                font.family: Theme.monoFont
                font.pixelSize: 11
            }
        }
    }
}
