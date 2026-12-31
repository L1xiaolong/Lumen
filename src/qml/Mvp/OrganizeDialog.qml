pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

Dialog {
    id: root
    required property var workspace
    property var controller
    property var paths: []
    property bool moving: true
    property bool grouping: false
    property string directory: ""
    property string lastTarget: ""
    property string error: ""
    property var destinations: []
    property var children: []
    modal: true
    focus: true
    padding: 20
    width: Math.min(500, parent ? parent.width - 32 : 500)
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

    function choose(path) {
        if (!path) return
        directory = path
        children = grouping ? [] : controller.childFolders(path)
        folders.positionViewAtBeginning()
        error = ""
    }
    function begin(pane, selection, move, group) {
        if (!pane || !selection.length) return
        controller = pane
        paths = selection.slice()
        moving = move
        grouping = group
        const current = pane.parentFolder(paths[0])
        const options = []
        function add(path) {
            if (path && options.indexOf(path) < 0) options.push(path)
        }
        if (pane.isAvailableFolder(lastTarget)) add(lastTarget)
        for (const other of workspace.panes) if (other !== pane) add(other.currentDirectory)
        add(current)
        for (const project of workspace.projects) add(project.path)
        for (const path of pane.recentFolders) add(path)
        destinations = options
        directory = ""
        choose(group ? current : options[0])
        nameField.text = group ? pane.suggestedFolderName(current, qsTranslate("BrowsePage", "New folder")) : ""
        open()
        if (grouping) {
            nameField.forceActiveFocus()
            nameField.selectAll()
        } else confirm.forceActiveFocus()
    }
    function submit() {
        if (grouping && !nameField.text.trim()) return
        error = controller.organize(paths, directory, moving, nameField.text.trim())
        if (error) return
        if (!grouping) lastTarget = directory
        close()
    }
    onOpened: {
        if (grouping) {
            nameField.forceActiveFocus()
            nameField.selectAll()
        } else confirm.forceActiveFocus()
    }
    NativeFileDialog {
        id: picker
        mode: NativeFileDialog.SelectFolder
        onAccepted: root.choose(root.controller.folderPath(selectedFolder))
    }
    contentItem: ColumnLayout {
        spacing: 12
        Text {
            Layout.fillWidth: true
            text: root.grouping ? qsTr("New folder with selection")
                : (root.moving ? qsTr("Move %1 item(s) to") : qsTr("Copy %1 item(s) to")).arg(root.paths.length)
            font.family: Theme.uiFont
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: Theme.graphiteInk
        }
        RowLayout {
            visible: !root.grouping
            AppIconButton {
                controlSize: 32
                iconSource: Theme.iconPrefix + "up.svg"
                toolTipText: qsTr("Parent folder")
                onClicked: root.choose(root.controller.parentFolder(root.directory))
            }
            SettingsComboBox {
                Layout.fillWidth: true
                model: root.destinations
                displayText: root.directory
                onActivated: index => root.choose(root.destinations[index])
            }
            SettingsButton {
                text: qsTr("Browse…")
                onClicked: {
                    picker.currentFolder = root.controller.folderUrl(root.directory)
                    picker.open()
                }
            }
        }
        Text {
            visible: root.grouping
            Layout.fillWidth: true
            text: root.directory
            elide: Text.ElideMiddle
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
        }
        ListView {
            id: folders
            visible: !root.grouping && count > 0
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(150, contentHeight)
            clip: true
            model: root.children
            ScrollBar.vertical: AppScrollBar {}
            delegate: ItemDelegate {
                id: folderDelegate
                required property var modelData
                width: folders.width
                height: 30
                hoverEnabled: true
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: folderDelegate.down ? Theme.pressedSurface
                         : folderDelegate.hovered || folderDelegate.highlighted ? Theme.softHover : "transparent"
                }
                contentItem: Text {
                    text: folderDelegate.modelData.name
                    elide: Text.ElideMiddle
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    color: Theme.graphiteInk
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: root.choose(folderDelegate.modelData.path)
            }
        }
        AppTextField {
            id: nameField
            Layout.fillWidth: true
            placeholderText: root.grouping ? qsTranslate("BrowsePage", "New folder") : qsTr("New subfolder (optional)")
            onAccepted: root.submit()
            onTextEdited: root.error = ""
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            text: root.error
            color: Theme.danger
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            SettingsButton { text: qsTr("Cancel"); onClicked: root.close() }
            SettingsButton {
                id: confirm
                primary: true
                enabled: !!root.directory && (!root.grouping || !!nameField.text.trim())
                text: root.grouping ? qsTr("Create and move") : root.moving ? qsTr("Move") : qsTr("Copy")
                onClicked: root.submit()
            }
        }
    }
}
