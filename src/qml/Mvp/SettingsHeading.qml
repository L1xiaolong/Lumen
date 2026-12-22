pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Text {
    width: parent ? parent.width : implicitWidth
    topPadding: 20
    bottomPadding: 6
    color: Theme.mutedInk
    font.family: Theme.uiFont
    font.pixelSize: 12
    font.weight: Font.Medium
    wrapMode: Text.Wrap
}
