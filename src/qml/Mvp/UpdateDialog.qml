pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

Dialog {
    id: root
    objectName: "updateDialog"
    required property var controller
    readonly property string stateName: controller.updateState
    readonly property bool busy: ["checking", "downloading", "verifying", "ready", "installing"].includes(stateName)
    readonly property bool showNotes: stateName === "available"
    readonly property bool isError: stateName === "error"
    readonly property bool hasDownloadProgress: stateName === "downloading" && controller.updateDownloadProgress >= 0

    anchors.centerIn: parent
    width: Math.min(showNotes ? 560 : 420, parent ? parent.width - 48 : 560)
    height: Math.min(layout.implicitHeight + topPadding + bottomPadding,
                     parent ? parent.height - 48 : 640)
    padding: 30
    modal: true
    focus: true
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    onOpened: Qt.callLater(root.focusStateAction)
    onStateNameChanged: {
        if (showNotes)
            notesFlickable.contentY = 0
        if (opened)
            Qt.callLater(root.focusStateAction)
    }
    function focusStateAction() {
        if (!opened)
            return
        if (cancelButton.visible)
            cancelButton.forceActiveFocus()
        else if (installButton.visible)
            installButton.forceActiveFocus()
        else if (openInstallerButton.visible)
            openInstallerButton.forceActiveFocus()
        else if (retryButton.visible)
            retryButton.forceActiveFocus()
        else if (laterButton.visible)
            laterButton.forceActiveFocus()
        else if (closeButton.visible)
            closeButton.forceActiveFocus()
        else
            layout.forceActiveFocus()
    }

    Overlay.modal: Rectangle { color: Theme.overlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
            NumberAnimation { property: "scale"; from: 1.0; to: 0.97; duration: Theme.motionFast; easing.type: Easing.InCubic }
        }
    }

    background: Rectangle {
        radius: 14
        color: Theme.raisedSurface
        border.color: Theme.borderSubtle
        border.width: 1

        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            z: -1
            radius: 18
            color: "transparent"
            border.width: 4
            border.color: Theme.elevationHalo
        }
    }

    contentItem: ColumnLayout {
        id: layout
        spacing: 20

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Rectangle {
                visible: root.isError
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                Layout.alignment: Qt.AlignVCenter
                radius: 14
                color: Theme.dangerSurface
                border.width: 1
                border.color: Theme.dangerBorder
                Text {
                    anchors.centerIn: parent
                    text: "!"
                    color: Theme.danger
                    font.family: Theme.uiFont
                    font.pixelSize: 15
                    font.weight: Font.Bold
                }
            }

            Image {
                visible: !root.isError
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
                Layout.alignment: Qt.AlignVCenter
                sourceSize.width: 56
                sourceSize.height: 56
                smooth: true
                source: "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 512 512' fill='none'><path fill='%235B5BD6' d='M244 64C250 61 256 65 256 72V246H220V358L84 428C73 434 64 428 64 415V168C64 150 73 136 90 128L244 64Z'/><path fill='%23A5A5FF' d='M428 86C438 81 448 88 448 100V356C448 374 439 387 422 393L256 448C246 452 238 448 238 438V270H274V158L428 86Z'/></svg>"
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Text {
                        Layout.fillWidth: !root.showNotes
                        Layout.maximumWidth: root.showNotes ? 340 : 480
                        text: {
                            switch (root.stateName) {
                            case "available": return qsTr("Lumen %1 is available").arg(root.controller.latestVersion)
                            case "downloaded": return qsTr("Download complete")
                            case "error": return qsTr("Update failed")
                            case "latest": return qsTr("Lumen is up to date.")
                            default: return qsTr("Updating Lumen")
                            }
                        }
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                    }

                    Rectangle {
                        visible: root.showNotes
                        implicitWidth: versionPillText.implicitWidth + 12
                        implicitHeight: 20
                        radius: 5
                        color: Theme.accentSurface

                        Text {
                            id: versionPillText
                            anchors.centerIn: parent
                            text: root.controller.applicationVersion + " → " + root.controller.latestVersion
                            textFormat: Text.PlainText
                            color: Theme.accent
                            font.family: Theme.monoFont
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }
                    }

                    Item { Layout.fillWidth: true }
                }

                Text {
                    Layout.fillWidth: true
                    visible: !root.showNotes && ((root.busy && root.stateName !== "checking") ||
                             root.stateName === "downloaded")
                    text: qsTr("Version %1").arg(root.controller.latestVersion)
                    textFormat: Text.PlainText
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    wrapMode: Text.Wrap
                }
            }

            AppIconButton {
                id: closeButton
                Layout.alignment: Qt.AlignVCenter
                visible: !root.busy
                iconSource: Theme.iconPrefix + "close.svg"
                toolTipText: qsTr("Close")
                onClicked: root.close()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            visible: root.showNotes
            color: Theme.borderSubtle
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(340, Math.max(96, notesText.implicitHeight + 4))
            visible: root.showNotes

            Flickable {
                id: notesFlickable
                anchors.fill: parent
                clip: true
                contentWidth: width
                contentHeight: notesText.implicitHeight + 4
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                ScrollBar.vertical: ScrollBar {
                    id: notesScrollBar
                    policy: notesFlickable.contentHeight > notesFlickable.height
                            ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
                    implicitWidth: 6
                    padding: 1
                    contentItem: Rectangle {
                        implicitWidth: 4
                        radius: 2
                        color: notesScrollBar.pressed ? Theme.mutedInk : Theme.faintInk
                        opacity: notesScrollBar.active ? 0.8 : 0.35
                        Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                    }
                }

                activeFocusOnTab: contentHeight > height
                Keys.onPressed: function(event) {
                    let offset
                    switch (event.key) {
                    case Qt.Key_Up: offset = -Theme.touchTarget; break
                    case Qt.Key_Down: offset = Theme.touchTarget; break
                    case Qt.Key_PageUp: offset = -height; break
                    case Qt.Key_PageDown: offset = height; break
                    default: return
                    }
                    contentY = Math.max(0, Math.min(contentHeight - height, contentY + offset))
                    event.accepted = true
                }

                Text {
                    id: notesText
                    x: 0
                    y: 2
                    width: Math.max(0, notesFlickable.width - (notesScrollBar.visible ? 14 : 0))
                    text: root.controller.releaseNotes || qsTr("This release has no update notes.")
                    textFormat: root.controller.releaseNotes ? Text.RichText : Text.PlainText
                    wrapMode: Text.Wrap
                    color: Theme.graphiteInk
                    linkColor: Theme.accent
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    onLinkActivated: function(link) {
                        if (link.startsWith("https://")) Qt.openUrlExternally(link)
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: (statusLabel.text.length > 0 && !root.showNotes) ||
                     (root.showNotes && !root.controller.canStartUpdate) || root.busy
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Text {
                    id: statusLabel
                    Layout.fillWidth: true
                    text: {
                        switch (root.stateName) {
                        case "available":
                            if (!root.controller.canStartUpdate)
                                return qsTr("No compatible installer is available for this version.")
                            return root.controller.canInstallUpdate
                                ? qsTr("Lumen will restart when the update is ready.")
                                : qsTr("The installer will be ready to open after downloading.")
                        case "checking": return qsTr("Checking for updates…")
                        case "downloading": return qsTr("Downloading update…")
                        case "verifying": return qsTr("Verifying the update…")
                        case "ready": return qsTr("Waiting for file operations to finish…")
                        case "installing": return qsTr("Installing and restarting Lumen…")
                        case "downloaded": return qsTr("Open the installer to finish updating Lumen.")
                        case "error": return root.controller.updateError || qsTr("Couldn’t check for updates. Check your connection and try again.")
                        default: return ""
                        }
                    }
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    lineHeight: Theme.descriptionLineHeight
                    color: root.isError ? Theme.danger : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: root.showNotes ? Theme.captionFontSize : Theme.bodyFontSize
                }

                Text {
                    visible: root.hasDownloadProgress
                    text: qsTr("%1%").arg(root.controller.updateDownloadProgress)
                    color: Theme.graphiteInk
                    font.family: Theme.monoFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: Font.DemiBold
                }
            }

            ProgressBar {
                id: progressBar
                objectName: "inAppUpdateProgress"
                Layout.fillWidth: true
                visible: root.busy
                indeterminate: !root.hasDownloadProgress
                from: 0
                to: 100
                value: Math.max(0, root.controller.updateDownloadProgress)
                implicitHeight: 3
                Accessible.name: qsTr("Update progress")

                background: Rectangle {
                    implicitHeight: 3
                    radius: 1.5
                    color: Theme.opticalGray
                }

                contentItem: Item {
                    implicitHeight: 3
                    clip: true

                    Rectangle {
                        visible: !progressBar.indeterminate
                        width: progressBar.visualPosition * parent.width
                        height: parent.height
                        radius: 1.5
                        color: Theme.accent
                        Behavior on width { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                    }

                    Rectangle {
                        id: indeterminateRunner
                        visible: progressBar.indeterminate && root.busy
                        width: Math.max(48, parent.width * 0.32)
                        height: parent.height
                        radius: 1.5
                        color: Theme.accent
                        SequentialAnimation on x {
                            running: indeterminateRunner.visible
                            loops: Animation.Infinite
                            NumberAnimation {
                                from: -indeterminateRunner.width
                                to: progressBar.width
                                duration: 1100
                                easing.type: Easing.InOutQuad
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: ["available", "error", "downloading", "downloaded"].includes(root.stateName)
            spacing: 6

            Button {
                id: ignoreButton
                objectName: "ignoreInAppUpdateButton"
                visible: root.showNotes
                implicitHeight: 28
                leftPadding: 6
                rightPadding: 6
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                text: qsTr("Skip this version")
                onClicked: {
                    root.controller.ignoreUpdate()
                    root.close()
                }
                contentItem: Text {
                    text: ignoreButton.text
                    color: ignoreButton.hovered ? Theme.graphiteInk : Theme.faintInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
                background: Rectangle {
                    radius: 6
                    color: ignoreButton.down ? Theme.pressedSurface
                         : ignoreButton.hovered ? Theme.softHover : "transparent"
                    border.width: ignoreButton.visualFocus ? 2 : 0
                    border.color: Theme.keyboardFocus
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
            }

            Item { Layout.fillWidth: true }

            Button {
                id: laterButton
                visible: root.showNotes
                implicitHeight: 28
                leftPadding: 12
                rightPadding: 12
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                text: qsTr("Later")
                onClicked: root.close()
                contentItem: Text {
                    text: laterButton.text
                    color: laterButton.hovered ? Theme.graphiteInk : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Theme.bodyFontWeight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
                background: Rectangle {
                    radius: 6
                    color: laterButton.down ? Theme.pressedSurface
                         : laterButton.hovered ? Theme.softHover : "transparent"
                    border.width: laterButton.visualFocus ? 2 : 0
                    border.color: Theme.keyboardFocus
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
            }

            SettingsButton {
                id: installButton
                objectName: "installInAppUpdateButton"
                visible: root.showNotes && root.controller.canStartUpdate
                text: qsTr("Update now")
                primary: true
                onClicked: root.controller.startUpdate()
            }

            SettingsButton {
                visible: root.showNotes && !root.controller.canStartUpdate &&
                         root.controller.releaseUrl.toString().length > 0
                text: qsTr("View on GitHub")
                primary: true
                onClicked: Qt.openUrlExternally(root.controller.releaseUrl)
            }

            SettingsButton {
                id: retryButton
                objectName: "retryInAppUpdateButton"
                visible: root.stateName === "error"
                text: qsTr("Try again")
                primary: true
                onClicked: {
                    if (root.controller.canStartUpdate)
                        root.controller.startUpdate()
                    else
                        root.controller.checkForUpdates(true)
                }
            }

            SettingsButton {
                id: cancelButton
                objectName: "cancelInAppUpdateButton"
                visible: root.stateName === "downloading"
                text: qsTr("Cancel download")
                onClicked: root.controller.cancelUpdateDownload()
            }

            SettingsButton {
                id: openInstallerButton
                objectName: "openDownloadedInstallerButton"
                visible: root.stateName === "downloaded"
                text: qsTr("Open installer")
                primary: true
                onClicked: root.controller.openDownloadedUpdate()
            }
        }
    }
}
