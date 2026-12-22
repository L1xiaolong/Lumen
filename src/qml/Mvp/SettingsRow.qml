pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Item {
    id: root
    property url leadingIcon: ""
    signal iconClicked()
    property string iconLabel: ""
    property string title: ""
    property string description: ""
    property int controlWidth: 210
    default property alias controls: controlHost.data
    width: parent ? parent.width : 600
    implicitHeight: Math.max(root.description.length > 0 ? 56 : 48, labels.implicitHeight + 14, controlHost.childrenRect.height + 14)
    height: implicitHeight
    data: [Loader {
        active: root.leadingIcon.toString().length > 0
        visible: active
        x: 10
        anchors.verticalCenter: parent.verticalCenter
        sourceComponent: Component {
            AppIconButton {
                controlSize: 36
                renderedIconSize: 32
                iconSource: root.leadingIcon
                toolTipText: root.iconLabel
                onClicked: root.iconClicked()
            }
        }
    }, Column {
        id: labels
        anchors.left: parent.left
        anchors.leftMargin: root.leadingIcon.toString().length > 0 ? 54 : 14
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, parent.width - root.controlWidth - anchors.leftMargin - 28)
        spacing: 4
        Text {
            width: parent.width
            text: root.title
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.bodyFontSize
            font.weight: Theme.bodyFontWeight
            wrapMode: Text.Wrap
        }
        Text {
            width: parent.width
            text: root.description
            visible: text.length > 0
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
            font.weight: Theme.bodyFontWeight
            wrapMode: Text.Wrap
            lineHeight: Theme.descriptionLineHeight
        }
    }, Item {
        id: controlHost
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        width: root.controlWidth
        height: childrenRect.height
    }
    ]
}
