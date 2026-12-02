import QtQuick
import "."

Text {
    property bool monospace: false

    color: Theme.inspectionText
    font.family: monospace ? Theme.monoFont : Theme.uiFont
    font.pixelSize: 11
    font.weight: Font.Medium
    textFormat: Text.PlainText
}
