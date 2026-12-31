pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

Dialog {
    id: root
    objectName: "batchRenameDialog"
    property var controller
    property var paths: []
    property var preview: ({ rows: [], changed: 0, error: "" })
    property bool busy: false
    property string failure: ""
    readonly property var options: ({
        prefix: prefixField.text, suffix: suffixField.text,
        find: findField.text, replace: replacementField.text,
        number: numbering.checked, start: Number(startField.text), digits: Number(digitsField.text)
    })
    readonly property bool validNumber: !numbering.checked || (startField.acceptableInput && digitsField.acceptableInput)
    onOptionsChanged: if (visible) refresh.restart()
    Timer { id: refresh; interval: 120; onTriggered: root.updatePreview() }
    function updatePreview() {
        failure = ""
        preview = controller.previewRename(paths, options)
    }
    function submit() {
        if (busy || !validNumber) return
        refresh.stop()
        updatePreview()
        if (preview.error || preview.changed === 0) return
        busy = true
        controller.batchRename(paths, options)
    }
    function begin(pane) {
        controller = pane
        paths = pane.selectedPaths.slice()
        prefixField.clear()
        suffixField.clear()
        findField.clear()
        replacementField.clear()
        numbering.checked = false
        startField.text = "1"
        digitsField.text = "3"
        updatePreview()
        open()
        // Focus immediately so fast keyboard input works during the enter transition.
        prefixField.forceActiveFocus()
    }
    Connections {
        target: root.controller || null
        function onBatchRenameFinished(error) {
            root.busy = false
            if (!error) root.close()
            else root.failure = error
        }
    }
    modal: true
    focus: true
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    padding: 20
    width: Math.min(620, parent ? parent.width - 32 : 620)
    anchors.centerIn: parent
    background: ElevatedSurface {}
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
    onOpened: prefixField.forceActiveFocus()
    component Caption: Text {
        color: Theme.mutedInk
        font.family: Theme.uiFont
        font.pixelSize: Theme.captionFontSize
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
    }
    contentItem: ColumnLayout {
        spacing: 10
        enabled: !root.busy
        Caption {
            text: qsTr("Batch rename")
            font.pixelSize: 17
            font.weight: Font.DemiBold
            color: Theme.graphiteInk
        }
        GridLayout {
            columns: 2
            columnSpacing: 12
            rowSpacing: 6
            AppTextField { id: findField; Layout.fillWidth: true; placeholderText: qsTr("Find"); onAccepted: root.submit() }
            AppTextField { id: replacementField; Layout.fillWidth: true; placeholderText: qsTr("Replace with"); onAccepted: root.submit() }
            AppTextField { id: prefixField; objectName: "batchPrefix"; Layout.fillWidth: true; placeholderText: qsTr("Prefix"); onAccepted: root.submit() }
            AppTextField { id: suffixField; Layout.fillWidth: true; placeholderText: qsTr("Suffix"); onAccepted: root.submit() }
        }
        RowLayout {
            AppCheckBox { id: numbering; text: qsTr("Append sequence") }
            Item { Layout.fillWidth: true }
            Caption { text: qsTr("Start") }
            AppTextField {
                id: startField
                onAccepted: root.submit()
                enabled: numbering.checked
                Layout.preferredWidth: 92
                validator: IntValidator { bottom: 0; top: 999999999 }
            }
            Caption { text: qsTr("Digits") }
            AppTextField {
                id: digitsField
                onAccepted: root.submit()
                enabled: numbering.checked
                Layout.preferredWidth: 50
                validator: IntValidator { bottom: 1; top: 9 }
            }
        }
        Row {
            Layout.fillWidth: true
            Caption { width: parent.width / 2; text: qsTr("Original name") }
            Caption { width: parent.width / 2; text: qsTr("New name") }
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(230, Math.max(60, root.parent ? root.parent.height - 348 : 230))
            clip: true
            model: root.preview.rows
            ScrollBar.vertical: AppScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: list.width
                height: 28
                color: index % 2 ? "transparent" : Theme.softHover
                Row {
                    anchors.fill: parent
                    Caption { width: parent.width / 2 - 8; anchors.verticalCenter: parent.verticalCenter; text: row.modelData.before }
                    Caption {
                        width: parent.width / 2 - 10
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 8
                        text: row.modelData.after
                        color: text === row.modelData.before ? Theme.mutedInk : Theme.accent
                    }
                }
            }
        }
        Caption {
            Layout.fillWidth: true
            visible: text.length > 0
            color: Theme.danger
            text: root.failure || root.preview.error
            wrapMode: Text.Wrap
            maximumLineCount: 3
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            SettingsButton { text: qsTr("Cancel"); onClicked: root.close() }
            SettingsButton {
                primary: true
                text: root.busy ? qsTr("Renaming…") : qsTr("Rename %1 item(s)").arg(root.preview.changed)
                enabled: !refresh.running && root.validNumber && !root.preview.error && root.preview.changed > 0
                onClicked: root.submit()
            }
        }
    }
}
