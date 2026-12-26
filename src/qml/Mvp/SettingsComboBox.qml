pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import MvpViewQml

ComboBox {
    id: root
    // Keep selection intact when QQmlEngine::retranslate() replaces a translated JS array model,
    // which otherwise causes QQuickComboBox to reset currentIndex to 0.
    property int selectedIndex: -1
    function syncSelectedIndex() {
        if (selectedIndex >= 0 && selectedIndex < count && currentIndex !== selectedIndex)
            currentIndex = selectedIndex
    }
    onSelectedIndexChanged: syncSelectedIndex()
    onModelChanged: syncSelectedIndex()
    onCountChanged: syncSelectedIndex()
    Component.onCompleted: syncSelectedIndex()
    implicitHeight: 32
    implicitWidth: 200
    leftPadding: 10
    rightPadding: 26
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : Theme.disabledOpacity

    contentItem: Text {
        text: root.displayText
        color: Theme.graphiteInk
        font.family: Theme.uiFont
        font.pixelSize: 12
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Image {
        x: root.width - width - 8
        y: (root.height - height) / 2
        width: 10
        height: 10
        opacity: 0.6
        source: Theme.iconPrefix + "chevron-down.svg"
        sourceSize: Theme.iconSourceSize(10, 10, Screen.devicePixelRatio)
        fillMode: Image.PreserveAspectFit
        smooth: true
        mipmap: true
    }
    background: Rectangle {
        radius: 6
        color: root.down ? Theme.pressedSurface : root.hovered ? Theme.softHover : Theme.raisedSurface
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus ? Theme.probeBlue : root.hovered ? Theme.searchFieldHoverBorder : Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
    }
    delegate: ItemDelegate {
        id: option
        required property int index
        required property var modelData
        readonly property bool isCurrent: root.currentIndex === index
        width: root.popup.availableWidth
        height: 28
        leftPadding: 8
        rightPadding: 8
        highlighted: root.highlightedIndex === index
        contentItem: Item {
            Text {
                anchors.left: parent.left
                anchors.right: checkMark.visible ? checkMark.left : parent.right
                anchors.rightMargin: checkMark.visible ? 6 : 0
                anchors.verticalCenter: parent.verticalCenter
                text: option.modelData
                color: option.isCurrent ? Theme.accent : Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                font.weight: option.isCurrent ? Theme.emphasisFontWeight : Theme.bodyFontWeight
                elide: Text.ElideRight
            }
            Text {
                id: checkMark
                visible: option.isCurrent
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: "✓"
                color: Theme.accent
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                font.weight: Font.DemiBold
            }
        }
        background: Rectangle {
            radius: Theme.radiusSm
            color: option.highlighted ? Theme.softHover
                 : option.isCurrent ? Theme.accentSurface : "transparent"
        }
    }
    popup: Popup {
        y: root.height + 4
        width: root.width
        implicitHeight: Math.min(contentItem.implicitHeight + topPadding + bottomPadding, 210)
        padding: 4
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            ScrollBar.vertical: AppScrollBar {}
        }
        background: ElevatedSurface { level: 1 }
    }
}
