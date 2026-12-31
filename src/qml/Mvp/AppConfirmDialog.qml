pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Dialog {
    id: root
    property string dialogTitle: ""
    property string message: ""
    property string confirmText: qsTr("Confirm")
    property bool showCancelButton: true
    property bool destructive: false
    property bool completedWithError: false
    property string tone: destructive ? "danger" : "info"
    property string iconName: "info"
    property var previewPaths: []
    property string previewDetail: ""
    property bool allowSkip: false
    readonly property bool skipNextTime: skipCheck.checked
    signal confirmed()

    modal: true
    focus: true
    width: Math.min(400, parent ? parent.width - 48 : 400)
    height: Math.min(dialogContent.implicitHeight + topPadding + bottomPadding,
                     parent ? Math.max(180, parent.height - 48) : 600)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    topPadding: 24
    leftPadding: 24
    rightPadding: 24
    bottomPadding: 1
    closePolicy: Popup.CloseOnEscape
    onOpened: {
        if (destructive && showCancelButton && !completedWithError)
            cancelButton.forceActiveFocus()
        else
            confirmButton.forceActiveFocus()
    }
    function showConfirmation() {
        skipCheck.checked = false
        completedWithError = false
        errorLabel.text = ""
        open()
    }
    function confirmAction() {
        if (completedWithError) close()
        else confirmed()
    }
    function complete(errorMessage) {
        const error = String(errorMessage || "")
        if (error.length === 0) close()
        else {
            errorLabel.text = error
            completedWithError = true
        }
    }
    Overlay.modal: Rectangle { color: Theme.overlay }
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: 220; easing.type: Easing.OutQuint }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.InCubic }
    }
    background: ElevatedSurface {}
    contentItem: Column {
        id: dialogContent
        spacing: 16
        Keys.onReturnPressed: function(event) {
            if (root.completedWithError || !root.destructive) {
                event.accepted = true
                root.confirmAction()
            }
        }
        Keys.onEnterPressed: function(event) {
            if (root.completedWithError || !root.destructive) {
                event.accepted = true
                root.confirmAction()
            }
        }
        Row {
            width: parent.width
            spacing: 12
            Rectangle {
                width: 40
                height: 40
                radius: 20
                color: root.tone === "danger" || root.completedWithError ? Theme.dangerSurface : Theme.accentSurface
                Image {
                    anchors.centerIn: parent
                    width: 20
                    height: 20
                    source: Theme.iconPrefix + (root.completedWithError ? "info" : root.iconName) + ".svg"
                    sourceSize: Theme.iconSourceSize(20, 20, Screen.devicePixelRatio)
                }
            }
            Column {
                width: parent.width - 52
                spacing: 6
                Text {
                    width: parent.width
                    text: root.completedWithError ? qsTr("Operation incomplete") : root.dialogTitle
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: root.completedWithError ? errorLabel.text : root.message
                    textFormat: Text.PlainText
                    color: root.completedWithError ? Theme.danger : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: 13
                    lineHeight: 1.4
                    wrapMode: Text.Wrap
                }
            }
        }
        SelectionPreview {
            width: parent.width
            visible: root.visible && !root.completedWithError && paths.length > 0
            paths: root.previewPaths
            detail: root.previewDetail
        }
        AppCheckBox {
            id: skipCheck
            visible: root.allowSkip && !root.completedWithError
            text: qsTr("Don’t ask again")
        }
        Text { id: errorLabel; visible: false }
        Item {
            x: -root.leftPadding + 1
            width: root.width - 2
            height: 58
            Rectangle {
                anchors.fill: parent
                radius: 13
                color: Theme.subtleSurface
                Rectangle { width: parent.width; height: 13; color: parent.color }
                Rectangle { width: parent.width; height: 1; color: Theme.borderSubtle }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 24
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                SettingsButton {
                    id: cancelButton
                    visible: root.showCancelButton && !root.completedWithError
                    text: qsTr("Cancel")
                    onClicked: root.close()
                }
                SettingsButton {
                    id: confirmButton
                    text: root.completedWithError ? qsTr("Close") : root.confirmText
                    primary: !root.destructive || root.completedWithError
                    destructive: root.destructive && !root.completedWithError
                    onClicked: root.confirmAction()
                }
            }
        }
    }
}
