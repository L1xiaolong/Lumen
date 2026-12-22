pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Rectangle {
    property alias text: badgeLabel.text
    property alias textColor: badgeLabel.color

    implicitWidth: badgeLabel.implicitWidth + 8
    implicitHeight: 16
    radius: 4

    Text {
        id: badgeLabel
        anchors.centerIn: parent
        textFormat: Text.PlainText
        font.family: Theme.uiFont
        font.pixelSize: 10
        font.weight: Font.DemiBold
    }
}
