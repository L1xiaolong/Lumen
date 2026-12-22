pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

ToolTip {
    id: control
    property string path: ""
    property string fileName: path.split(/[\\/]/).pop() || path
    property string technicalLabel: ""
    property string modifiedText: ""
    property bool directory: false
    readonly property string details: {
        let summary = technicalLabel
        if (directory) {
            const separatorIndex = Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\"))
            summary = separatorIndex >= 0 ? path.slice(0, separatorIndex) : ""
        }
        return [summary, modifiedText].filter(entry => entry.length > 0).join(" · ")
    }
    text: details.length > 0 ? fileName + "\n" + details : fileName
    delay: 650
    timeout: 8000
    leftPadding: 10
    rightPadding: 10
    topPadding: 6
    bottomPadding: 6
    margins: 8
    implicitWidth: Math.min(380, Math.max(nameLabel.implicitWidth, detailsLabel.implicitWidth) + 20)
    contentItem: Column {
        spacing: 2
        Text {
            id: nameLabel
            width: parent.width
            text: control.fileName
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: Theme.darkMode ? Theme.inspectionText : Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
            font.weight: Font.Medium
        }
        Text {
            id: detailsLabel
            width: parent.width
            text: control.details
            textFormat: Text.PlainText
            elide: Text.ElideRight
            visible: text.length > 0
            color: Theme.darkMode ? Theme.inspectionMutedText : Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.metadataFontSize
        }
    }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1.0; duration: Theme.motionFast; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
    }
    background: Rectangle {
        color: Theme.darkMode ? Theme.inspectionOverlay : Theme.raisedSurface
        radius: Theme.radiusMd
        border.width: 1
        border.color: Theme.darkMode ? Theme.inspectionOverlayBorder : Theme.borderStrong
    }
}
