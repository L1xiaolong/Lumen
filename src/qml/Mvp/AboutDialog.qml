import QtQuick
import QtQuick.Controls
import "."

// Minimalist About card opened from the Brand Menu.
Dialog {
    id: root
    objectName: "aboutDialog"
    property var settingsController: null
    signal checkForUpdatesRequested()

    readonly property bool updateAvailable:
        !!settingsController && ["available", "downloaded", "ready"].indexOf(settingsController.updateState) >= 0
    readonly property string versionLabel:
        settingsController && settingsController.applicationVersion ? ("v" + settingsController.applicationVersion) : ""

    modal: true
    focus: true
    width: Math.min(360, parent ? parent.width - 48 : 360)
    height: contentColumn.implicitHeight + topPadding + bottomPadding
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onOpened: closeButton.forceActiveFocus()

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
        radius: Theme.radiusXl
        color: Theme.raisedSurface
        border.width: Theme.popupBorderWidth
        border.color: Theme.borderStrong

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            z: -1
            radius: Theme.radiusXl + 3
            color: "transparent"
            border.width: 3
            border.color: Theme.elevationHalo
        }
    }

    contentItem: Item {
        implicitWidth: 312
        implicitHeight: contentColumn.implicitHeight

        AppIconButton {
            objectName: "aboutCloseTopButton"
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.rightMargin: -6
            anchors.topMargin: -6
            controlSize: 26
            renderedIconSize: 13
            iconSource: Theme.iconPrefix + "close.svg"
            toolTipText: qsTr("Close")
            onClicked: root.close()
        }

        Column {
            id: contentColumn
            width: parent.width
            spacing: 12

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 60
                height: 60
                radius: 15
                color: Theme.subtleSurface
                border.width: 1
                border.color: Theme.borderSubtle

                Image {
                    anchors.centerIn: parent
                    width: 38
                    height: 38
                    source: "qrc:/brand/logo.svg"
                    sourceSize: Qt.size(76, 76)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }
            }

            Column {
                width: parent.width
                spacing: 4

                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 8

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Lumen"
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                    }

                    Rectangle {
                        visible: root.versionLabel.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: verText.implicitWidth + 12
                        height: 20
                        radius: 6
                        color: Theme.subtleSurface
                        border.width: 1
                        border.color: Theme.borderSubtle

                        Text {
                            id: verText
                            anchors.centerIn: parent
                            text: root.versionLabel
                            color: Theme.mutedInk
                            font.family: Theme.monoFont
                            font.pixelSize: 11
                        }
                    }
                }

                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: qsTr("Fast, color-accurate image viewer and comparison studio.")
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    lineHeight: Theme.descriptionLineHeight
                }
            }

            Rectangle {
                visible: root.updateAvailable
                anchors.horizontalCenter: parent.horizontalCenter
                width: updateRow.implicitWidth + 18
                height: 26
                radius: 13
                color: updatePillMouse.containsMouse ? Theme.accentHoverSurface : Theme.accentSurface
                border.width: 1
                border.color: Theme.accentBorder

                Row {
                    id: updateRow
                    anchors.centerIn: parent
                    spacing: 6
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 6
                        height: 6
                        radius: 3
                        color: Theme.accent
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Update %1 available").arg(root.settingsController ? root.settingsController.latestVersion : "")
                        color: Theme.accent
                        font.family: Theme.uiFont
                        font.pixelSize: 11
                        font.weight: Theme.emphasisFontWeight
                    }
                }
                MouseArea {
                    id: updatePillMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        root.close()
                        root.checkForUpdatesRequested()
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 1
                color: Theme.borderSubtle
            }

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8

                SettingsButton {
                    objectName: "aboutCheckUpdatesButton"
                    text: qsTr("Check for updates")
                    enabled: !!root.settingsController
                    onClicked: {
                        root.close()
                        root.checkForUpdatesRequested()
                    }
                }
                SettingsButton {
                    objectName: "aboutGitHubButton"
                    text: qsTr("GitHub ↗")
                    enabled: !!root.settingsController
                    onClicked: if (root.settingsController) root.settingsController.openRepository()
                }
                SettingsButton {
                    id: closeButton
                    objectName: "aboutCloseButton"
                    text: qsTr("Close")
                    onClicked: root.close()
                }
            }
        }
    }
}
