pragma ComponentBehavior: Bound
import QtQuick
import MvpViewQml

Column {
    id: root
    property var settingsController: null
    property var diagnostics: null
    property bool diagnosticDismissed: false
    property string dismissedVersion: ""
    property bool updatesVisible: true
    property bool noticesVisible: updatesVisible
    property bool updatedNoticeDismissed: false
    readonly property bool hasDiagnostic: noticesVisible && !diagnosticDismissed && diagnostics
                                          && diagnostics.previousExit.length > 0
    readonly property bool hasUpdate: updatesVisible && settingsController &&
                                      settingsController.automaticUpdateAvailable &&
                                      settingsController.latestVersion !== dismissedVersion
    signal diagnosticsRequested()
    signal updatesRequested()
    spacing: 8

    Rectangle {
        id: updatedNotice
        objectName: "updateInstalledNotice"
        width: root.width
        height: updatedNoticeText.implicitHeight + 24
        radius: Theme.popupRadius
        color: Theme.successSurface
        border.color: Theme.successBorder
        border.width: Theme.popupBorderWidth
        visible: root.updatesVisible && !root.updatedNoticeDismissed &&
                 root.settingsController && root.settingsController.installedUpdateVersion.length > 0

        Text {
            id: updatedNoticeText
            x: 14
            y: 12
            width: parent.width - 44
            text: updatedNotice.visible
                  ? qsTr("Updated to Lumen %1.").arg(root.settingsController.installedUpdateVersion) : ""
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: 12
            wrapMode: Text.Wrap
            lineHeight: Theme.descriptionLineHeight
        }
        AppIconButton {
            objectName: "dismissUpdatedNotice"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 6
            controlSize: 24
            renderedIconSize: 14
            iconSource: Theme.iconPrefix + "close.svg"
            toolTipText: qsTr("Dismiss")
            onClicked: root.updatedNoticeDismissed = true
        }
        HoverHandler { id: updatedNoticeHover }
        Timer {
            running: updatedNotice.visible && !updatedNoticeHover.hovered
            interval: 6000
            onTriggered: root.updatedNoticeDismissed = true
        }
    }

    Rectangle {
        id: diagnosticNotice
        objectName: "diagnosticNotice"
        width: root.width
        height: diagnosticContent.implicitHeight + 28
        visible: root.hasDiagnostic
        radius: Theme.popupRadius
        color: Theme.raisedSurface
        border.color: Theme.borderStrong
        border.width: Theme.popupBorderWidth
        Column {
            id: diagnosticContent
            x: 14; y: 14
            width: parent.width - 28
            spacing: 8
            Text {
                objectName: "diagnosticNoticeTitle"
                width: parent.width - 28
                text: qsTr("Diagnostic report available")
                wrapMode: Text.Wrap
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: 13
                font.weight: Font.Medium
            }
            Text {
                width: parent.width
                text: root.diagnostics && root.diagnostics.previousExit === "crash"
                    ? qsTr("A crash report from the previous session is available.")
                    : qsTr("The previous session ended unexpectedly. Diagnostic information may be available.")
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                lineHeight: Theme.descriptionLineHeight
            }
            SettingsButton {
                objectName: "noticeDiagnosticsButton"
                text: qsTr("Diagnostics / Export")
                onClicked: { root.diagnosticDismissed = true; root.diagnosticsRequested() }
            }
        }
        AppIconButton {
            objectName: "dismissDiagnosticNotice"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 8
            controlSize: 24
            renderedIconSize: 14
            iconSource: Theme.iconPrefix + "close.svg"
            toolTipText: qsTr("Dismiss")
            onClicked: root.diagnosticDismissed = true
        }
    }

    Rectangle {
        objectName: "updateNotice"
        width: root.width
        height: updateContent.implicitHeight + 28
        visible: root.hasUpdate
        radius: Theme.popupRadius
        color: Theme.raisedSurface
        border.color: Theme.borderStrong
        border.width: Theme.popupBorderWidth
        Column {
            id: updateContent
            x: 14; y: 14
            width: parent.width - 28
            spacing: 8
            Text {
                objectName: "updateNoticeTitle"
                width: parent.width - 28
                text: qsTr("Update available")
                wrapMode: Text.Wrap
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: 13
                font.weight: Font.Medium
            }
            Text {
                width: parent.width
                text: qsTr("Version %1 is available.").arg(root.settingsController ? root.settingsController.latestVersion : "")
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                lineHeight: Theme.descriptionLineHeight
            }
            SettingsButton {
                objectName: "noticeUpdateButton"
                text: qsTr("View update")
                onClicked: root.updatesRequested()
            }
        }
        AppIconButton {
            objectName: "dismissUpdateNotice"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 8
            controlSize: 24
            renderedIconSize: 14
            iconSource: Theme.iconPrefix + "close.svg"
            toolTipText: qsTr("Dismiss")
            onClicked: root.dismissedVersion = root.settingsController.latestVersion
        }
    }
}
