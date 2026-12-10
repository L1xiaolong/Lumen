import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

Dialog {
    id: root

    property string dialogTitle: ""
    property string description: ""
    property string initialText: ""
    property string acceptText: qsTr("Save")
    property bool selectFileBaseName: false
    readonly property alias inputText: inputField.text

    signal submitted(string text)

    modal: true
    focus: true
    width: Math.min(400, parent ? parent.width - 48 : 400)
    // The content column decides the height, so long descriptions and error
    // messages wrap and grow the dialog instead of clipping or overlapping.
    height: contentLayout.implicitHeight + topPadding + bottomPadding
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: 20
    closePolicy: Popup.CloseOnEscape

    function openWith(value) {
        initialText = value
        errorLabel.text = ""
        open()
    }

    function submit() {
        if (inputField.text.trim().length > 0)
            submitted(inputField.text)
    }

    function complete(errorMessage) {
        const error = String(errorMessage || "")
        if (error.length === 0)
            close()
        else
            errorLabel.text = error
    }

    onOpened: {
        inputField.text = initialText
        errorLabel.text = ""
        inputField.forceActiveFocus()
        const suffixStart = initialText.lastIndexOf(".")
        if (selectFileBaseName && suffixStart > 0 && suffixStart < initialText.length - 1)
            inputField.select(0, suffixStart)
        else
            inputField.selectAll()
    }

    Overlay.modal: Rectangle {
        color: Theme.overlay
    }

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
        color: Theme.raisedSurface
        radius: Theme.popupRadius
        border.color: Theme.borderStrong
        border.width: Theme.popupBorderWidth

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            z: -1
            radius: Theme.popupRadius + 3
            color: "transparent"
            border.width: 3
            border.color: Theme.elevationHalo
        }
    }

    contentItem: ColumnLayout {
        id: contentLayout
        spacing: 12

        Text {
            Layout.fillWidth: true
            text: root.dialogTitle
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.titleFontSize
            font.weight: Theme.emphasisFontWeight
        }

        Text {
            Layout.fillWidth: true
            visible: root.description.length > 0
            text: root.description
            color: Theme.mutedInk
            wrapMode: Text.Wrap
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
        }

        AppTextField {
            id: inputField
            objectName: "appTextInputField"
            Layout.fillWidth: true
            invalid: errorLabel.text.length > 0
            onAccepted: root.submit()
            onTextEdited: errorLabel.text = ""
        }

        Text {
            id: errorLabel
            Layout.fillWidth: true
            visible: text.length > 0
            color: Theme.danger
            wrapMode: Text.Wrap
            font.family: Theme.uiFont
            font.pixelSize: Theme.metadataFontSize
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            Layout.topMargin: 2
            spacing: 8
            SettingsButton {
                id: cancelButton
                text: qsTr("Cancel")
                onClicked: root.close()
            }
            SettingsButton {
                id: acceptButton
                objectName: "appTextInputAcceptButton"
                text: root.acceptText
                primary: true
                enabled: inputField.text.trim().length > 0
                onClicked: root.submit()
            }
        }
    }
}
