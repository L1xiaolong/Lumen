pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import "."

Item {
    id: root
    required property Item modalParent
    readonly property bool blockingPopupVisible: selecting || exportDialog.visible
    property var targetController: null
    property list<string> sourcePaths: []
    property int frameCount: 0
    readonly property bool batch: frameCount > 1 || sourcePaths.length > 1
    readonly property int itemCount: frameCount > 1 ? frameCount : sourcePaths.length
    property bool selecting: false
    property bool running: false
    property bool cancelling: false
    property bool finishing: false
    property int completed: 0
    property string feedbackTitle: ""
    property string feedbackDetails: ""
    property string destinationFolderPath: ""
    property url destinationFolderUrl: ""

    function folderUrlFromDestination(destination, isBatch) {
        const raw = destination ? destination.toString() : ""
        if (raw.length === 0) return ""
        if (isBatch) return raw
        const slash = raw.lastIndexOf("/")
        return slash > 0 ? raw.slice(0, slash) : raw
    }

    function openForSelection(controller) {
        if (blockingPopupVisible) return
        const paths = controller.exportableSelection
        if (paths.length === 0) return
        targetController = controller
        frameCount = 0
        sourcePaths = paths
        feedbackTitle = ""
        feedbackDetails = ""
        selecting = true
        controller.openImageExportPicker(sourcePaths, root.Window.window)
    }

    function openForFrames(controller) {
        if (blockingPopupVisible || controller.frameCount < 2) return
        targetController = controller
        sourcePaths = [controller.currentPath]
        frameCount = controller.frameCount
        feedbackTitle = ""
        feedbackDetails = ""
        selecting = true
        controller.openFrameExportPicker(root.Window.window)
    }

    function showError(error) {
        feedbackTitle = batch ? qsTr("Could not export images") : qsTr("Could not save image")
        feedbackDetails = error
        exportDialog.open()
    }

    Connections {
        target: root.targetController
        function onImageExportPickerFinished(destination, format, overwrite, error) {
            if (!root.selecting) return
            root.selecting = false
            if (error) {
                root.showError(error)
                return
            }
            if (!format) return
            root.destinationFolderUrl = root.folderUrlFromDestination(destination, root.batch)
            root.destinationFolderPath = decodeURIComponent(root.destinationFolderUrl.toString().replace(/^file:\/\//, ""))
            root.completed = 0
            root.cancelling = false
            root.running = true
            const startError = root.frameCount > 1
                ? root.targetController.startFrameExport(root.sourcePaths[0], destination, format)
                : root.targetController.startImageExport(root.sourcePaths, destination, format, overwrite)
            if (startError) {
                root.running = false
                root.showError(startError)
            } else {
                exportDialog.open()
            }
        }
        function onImageExportProgress(completed) {
            if (root.running) root.completed = completed
        }
        function onImageExportFinished(summary, errors) {
            if (!root.running || root.finishing) return
            root.finishing = true
            if (!root.cancelling) root.completed = root.itemCount
            root.feedbackTitle = root.batch || errors.length > 0 ? summary : ""
            root.feedbackDetails = errors.join("\n")
            finishAnimation.restart()
        }
    }

    Timer {
        id: finishAnimation
        interval: Theme.motionSlow + 16
        onTriggered: {
            root.running = false
            root.cancelling = false
            root.finishing = false
            if (root.feedbackTitle.length > 0) closeButton.forceActiveFocus()
            else exportDialog.close()
        }
    }

    Dialog {
        id: exportDialog
        objectName: "imageExportDialog"
        parent: root.modalParent
        modal: true
        focus: true
        width: Math.min(520, parent ? parent.width - 48 : 520)
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        padding: 20
        closePolicy: root.running ? Popup.NoAutoClose : Popup.CloseOnEscape
        onOpened: if (!root.running) closeButton.forceActiveFocus()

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
        contentItem: Column {
            spacing: 12
            Text {
                width: parent.width
                text: !root.running && root.feedbackTitle ? root.feedbackTitle
                    : root.frameCount > 1 ? qsTr("Save %1 frames").arg(root.frameCount)
                    : root.batch ? qsTr("Export %1 images").arg(root.itemCount) : qsTr("Save Image As")
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.titleFontSize
                font.weight: Theme.emphasisFontWeight
            }
            Column {
                visible: root.running
                width: parent.width
                spacing: 8
                Label {
                    text: root.cancelling ? qsTr("Cancelling…")
                        : root.batch ? qsTr("%1 of %2 processed").arg(root.completed).arg(root.itemCount)
                                     : qsTr("Saving image…")
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.bodyFontSize
                }
                ProgressBar {
                    id: progress
                    objectName: "imageExportProgress"
                    width: parent.width
                    height: 6
                    padding: 0
                    to: Math.max(1, root.itemCount)
                    value: root.completed
                    indeterminate: !root.batch && root.completed === 0
                    Accessible.name: qsTr("Export progress")

                    background: Rectangle {
                        radius: height / 2
                        color: Theme.opticalGray
                    }
                    contentItem: Item {
                        Rectangle {
                            id: completedFill
                            objectName: "imageExportCompletedFill"
                            width: parent.width * progress.position
                            height: parent.height
                            radius: height / 2
                            color: Theme.primaryButton
                            Behavior on width {
                                enabled: root.running && progress.value > 0
                                NumberAnimation { duration: Theme.motionSlow; easing.type: Easing.OutCubic }
                            }
                        }
                        Item {
                            id: activeTrack
                            x: completedFill.width
                            width: Math.min(parent.width - x, parent.width / progress.to)
                            height: parent.height

                            Rectangle {
                                id: activity
                                objectName: "imageExportActivity"
                                property real phase: 0
                                width: Math.min(132, activeTrack.width * (root.batch ? 0.18 + 0.37 * phase : 0.55))
                                height: activeTrack.height
                                x: root.batch ? -Math.min(completedFill.width, height / 2)
                                              : (activeTrack.width - width) * phase
                                opacity: root.finishing ? 0 : Math.sin(Math.PI * phase) * (root.batch ? 0.5 : 1)
                                radius: height / 2
                                color: Theme.primaryButton
                                NumberAnimation on phase {
                                    from: 0
                                    to: 1
                                    duration: 1150
                                    loops: Animation.Infinite
                                    running: root.running && !root.finishing && activeTrack.width >= 6
                                }
                            }
                        }
                    }
                }
            }
            ScrollView {
                visible: !root.running && root.feedbackDetails.length > 0
                width: parent.width
                height: Math.min(details.contentHeight + details.topPadding + details.bottomPadding, 192)
                contentWidth: availableWidth
                TextArea {
                    id: details
                    readOnly: true
                    selectByMouse: true
                    text: root.feedbackDetails
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    padding: 2
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    background: null
                }
            }
            Text {
                visible: !root.running && root.destinationFolderPath.length > 0 && root.feedbackTitle.length > 0
                width: parent.width
                text: root.destinationFolderPath
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                color: Theme.mutedInk
                font.family: Theme.monoFont
                font.pixelSize: Theme.metadataFontSize
            }
            Flow {
                visible: root.running && root.batch
                width: parent.width
                layoutDirection: Qt.RightToLeft
                spacing: 8
                SettingsButton {
                    objectName: "imageExportCancel"
                    text: root.cancelling ? qsTr("Cancelling…") : qsTr("Cancel")
                    enabled: !root.cancelling && !root.finishing
                    onClicked: {
                        root.cancelling = true
                        if (root.targetController && root.targetController.cancelImageExport)
                            root.targetController.cancelImageExport()
                    }
                }
            }
            Flow {
                visible: !root.running
                width: parent.width
                layoutDirection: Qt.RightToLeft
                spacing: 8
                SettingsButton {
                    id: closeButton
                    objectName: "imageExportClose"
                    primary: true
                    text: qsTr("Close")
                    onClicked: exportDialog.close()
                }
                SettingsButton {
                    objectName: "imageExportOpenFolder"
                    visible: root.destinationFolderUrl.toString().length > 0 && root.feedbackTitle.length > 0
                    text: qsTr("Open folder")
                    onClicked: Qt.openUrlExternally(root.destinationFolderUrl)
                }
            }
        }
    }
}
