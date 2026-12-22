pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Text {
    id: readout
    property bool monospace: false

    leftPadding: 2 * Theme.unit
    rightPadding: leftPadding
    topPadding: Theme.unit
    bottomPadding: topPadding
    color: Theme.inspectionText
    font.family: monospace ? Theme.monoFont : Theme.uiFont
    font.pixelSize: 12
    font.weight: Font.Medium
    textFormat: Text.PlainText

    Rectangle {
        anchors.fill: parent
        z: -1
        visible: readout.text.length > 0
        radius: Theme.radius
        color: Theme.inspectionOverlay
        border.width: 1
        border.color: Theme.inspectionOverlayBorder
    }
}
