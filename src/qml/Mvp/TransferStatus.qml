pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import MvpViewQml

Column {
    id: root
    required property var workspace
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.top: parent.top
    anchors.topMargin: 60
    width: Math.min(510, parent.width - 24)
    spacing: 6
    z: 10000
    readonly property var panes: workspace ? (workspace.panes.length ? workspace.panes : [workspace.activePane]) : []
    readonly property var pendingConflicts: panes.filter(pane => pane && pane.transferState.conflict)
    readonly property bool conflictPending: pendingConflicts.length > 0

    Rectangle {
        parent: root.parent
        anchors.fill: parent
        z: root.z - 1
        visible: root.visible && root.conflictPending
        color: Theme.overlay
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: wheel => { wheel.accepted = true }
        }
    }
    Shortcut {
        sequence: "Esc"
        enabled: root.visible && root.enabled && root.conflictPending
        onActivated: root.pendingConflicts[0].resolveTransfer("cancel")
    }

    Repeater {
        model: root.panes
        delegate: Rectangle {
            id: panel
            required property var modelData
            readonly property var job: modelData ? modelData.transferState : ({})
            readonly property bool conflict: !!job.conflict
            visible: !!job.total
            width: root.width
            height: body.implicitHeight + 24
            radius: Theme.radiusMd
            color: Theme.raisedSurface
            border.color: Theme.borderStrong
            MouseArea { anchors.fill: parent }
            ColumnLayout {
                id: body
                anchors.centerIn: parent
                width: parent.width - 24
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    elide: Text.ElideMiddle
                    text: panel.conflict ? qsTr("“%1” already exists").arg(panel.job.conflict)
                        : (panel.job.move ? qsTr("Moving %1 of %2") : qsTr("Copying %1 of %2"))
                            .arg(Math.min((panel.job.done || 0) + 1, panel.job.total || 0)).arg(panel.job.total || 0)
                            + "   " + (panel.job.name || "")
                }
                Text {
                    Layout.fillWidth: true
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    elide: Text.ElideMiddle
                    text: panel.job.target || ""
                }
                Text {
                    Layout.fillWidth: true
                    visible: panel.conflict
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    wrapMode: Text.Wrap
                    text: qsTr("Apply to all conflicts. Replace sends existing items to Trash.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    AppProgressBar {
                        Layout.fillWidth: true
                        visible: !panel.conflict
                        indeterminate: panel.job.total === 1 || !panel.job.name
                        to: panel.job.total || 1
                        value: panel.job.done || 0
                    }
                    SettingsButton {
                        text: panel.job.cancelling ? qsTr("Cancelling…") : qsTr("Cancel")
                        enabled: !panel.job.cancelling
                        onClicked: panel.modelData.resolveTransfer("cancel")
                    }
                    Item { visible: panel.conflict; Layout.fillWidth: true }
                    SettingsButton {
                        visible: panel.conflict
                        text: qsTr("Replace")
                        onClicked: panel.modelData.resolveTransfer("replace")
                    }
                    SettingsButton {
                        visible: panel.conflict
                        text: qsTr("Skip")
                        onClicked: panel.modelData.resolveTransfer("skip")
                    }
                    SettingsButton {
                        id: keepBothButton
                        visible: panel.conflict
                        primary: true
                        text: qsTr("Keep both")
                        onClicked: panel.modelData.resolveTransfer("keep")
                        onVisibleChanged: if (visible && panel.visible) Qt.callLater(keepBothButton.forceActiveFocus)
                    }
                }
            }
        }
    }
}
