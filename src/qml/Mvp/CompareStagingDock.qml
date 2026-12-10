pragma ComponentBehavior: Bound
// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import "."

Rectangle {
    id: root
    objectName: "compareStagingDock"
    required property var workspaceController
    property string compareShortcutText: "C"
    property string iconPrefix: Theme.iconPrefix

    readonly property var selectedPaths: workspaceController ? (workspaceController.workspaceSelectedPaths || []) : []
    readonly property int selectedCount: selectedPaths.length
    readonly property bool canCompare: !!workspaceController && workspaceController.canCompare
    readonly property var crossPaneMatch: {
        const rev = selectedCount
        const paths = selectedPaths
        return workspaceController && workspaceController.findCrossPaneMatch !== undefined
            ? workspaceController.findCrossPaneMatch() : ({})
    }
    readonly property bool hasMatchSuggestion: !!crossPaneMatch && String(crossPaneMatch.path || "").length > 0

    visible: selectedCount > 0
    width: Math.min(parent ? parent.width - 32 : 760, dockRow.implicitWidth + 18)
    readonly property bool compactMode: (parent ? parent.width - 32 : 760) < 460
    readonly property bool ultraCompactMode: (parent ? parent.width - 32 : 760) < 360
    readonly property int maxVisibleSlots: ultraCompactMode ? 2 : 4
    height: 46
    radius: 23
    color: Theme.dockSurface
    border.width: 1
    border.color: Theme.dockBorder
    clip: true
    z: 40

    function thumbnailSource(path) {
        const rev = workspaceController && workspaceController.thumbnailRevision !== undefined
            ? workspaceController.thumbnailRevision : 0
        if (workspaceController && workspaceController.thumbnailUrlForPath !== undefined)
            return workspaceController.thumbnailUrlForPath(String(path))
        return "image://thumbnail/" + encodeURIComponent(String(path)) + "?v=" + rev + "&shape=grid-fill"
    }

    function fileNameOf(path) {
        const parts = String(path).split(/[\\/]/)
        return parts.length > 0 ? parts[parts.length - 1] : String(path)
    }

    Row {
        id: dockRow
        anchors.centerIn: parent
        spacing: 7

        // Queued image slots (#1..#4)
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5
            Repeater {
                model: root.selectedPaths.slice(0, root.maxVisibleSlots)
                delegate: Item {
                    id: slotItem
                    required property string modelData
                    required property int index
                    width: 32
                    height: 32
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Remove %1 from compare queue").arg(root.fileNameOf(modelData))

                    Rectangle {
                        anchors.fill: parent
                        radius: 8
                        color: Theme.thumbnailWell
                        border.width: 2
                        border.color: slotItem.index === 1 ? Theme.paneSecondaryAccent : Theme.accent
                        clip: true

                        Image {
                            anchors.fill: parent
                            anchors.margins: 2
                            source: root.thumbnailSource(slotItem.modelData)
                            sourceSize: Qt.size(64, 64)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            cache: true
                        }

                        // Hover remove scrim
                        Rectangle {
                            anchors.fill: parent
                            radius: 8
                            color: "#B3121216"
                            visible: slotMouse.containsMouse
                            Text {
                                anchors.centerIn: parent
                                text: "×"
                                color: "#FFFFFF"
                                font.family: Theme.uiFont
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }
                        }
                    }

                    // Ordinal badge
                    Rectangle {
                        visible: !slotMouse.containsMouse
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.rightMargin: -2
                        anchors.bottomMargin: -2
                        width: 15
                        height: 15
                        radius: 7.5
                        color: slotItem.index === 1 ? Theme.paneSecondaryAccent : Theme.primaryButton
                        Text {
                            anchors.centerIn: parent
                            text: String(slotItem.index + 1)
                            color: slotItem.index === 1 ? Theme.paneSecondaryOnAccent : Theme.primaryButtonText
                            font.family: Theme.monoFont
                            font.pixelSize: 9
                            font.weight: Font.DemiBold
                        }
                    }

                    ToolTip.visible: slotMouse.containsMouse
                    ToolTip.delay: 350
                    ToolTip.text: root.fileNameOf(slotItem.modelData) + " · " + qsTr("Click to remove")

                    MouseArea {
                        id: slotMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (root.workspaceController && root.workspaceController.removeFromSelection !== undefined)
                                root.workspaceController.removeFromSelection(slotItem.modelData)
                        }
                    }
                }
            }

            Rectangle {
                visible: root.selectedCount > root.maxVisibleSlots
                width: 28
                height: 28
                anchors.verticalCenter: parent.verticalCenter
                radius: 14
                color: Theme.softHover
                border.width: 1
                border.color: Theme.borderSubtle
                Text {
                    anchors.centerIn: parent
                    text: "+" + (root.selectedCount - root.maxVisibleSlots)
                    color: Theme.mutedInk
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                }
            }
        }

        // Cross-Pane Same-Name Auto-Match Suggestion Pill
        Button {
            id: matchBtn
            visible: root.hasMatchSuggestion
            anchors.verticalCenter: parent.verticalCenter
            height: 28
            leftPadding: 10
            rightPadding: 10
            hoverEnabled: true
            onClicked: {
                if (root.workspaceController && root.hasMatchSuggestion) {
                    root.workspaceController.selectPath(root.crossPaneMatch.paneIndex,
                                                        root.crossPaneMatch.path, false, true)
                }
            }
            background: Rectangle {
                radius: 14
                color: matchBtn.hovered ? Theme.paneSecondarySurface : Qt.rgba(
                    Theme.paneSecondarySurface.r, Theme.paneSecondarySurface.g, Theme.paneSecondarySurface.b, 0.8)
                border.width: 1
                border.color: Theme.borderSubtle
            }
            contentItem: Text {
                text: qsTr("+ Match P%1").arg((root.crossPaneMatch.paneIndex || 0) + 1)
                color: Theme.paneSecondaryAccent
                font.family: Theme.uiFont
                font.pixelSize: 12
                font.weight: Theme.emphasisFontWeight
                verticalAlignment: Text.AlignVCenter
            }
            ToolTip.visible: hovered
            ToolTip.delay: 350
            ToolTip.text: root.hasMatchSuggestion
                ? qsTr("Add matching file from %1: %2").arg(root.crossPaneMatch.folderName).arg(root.crossPaneMatch.fileName)
                : ""
        }

        Rectangle {
            width: 1
            height: 20
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.borderStrong
        }

        // Swap A <-> B order
        Button {
            id: swapBtn
            visible: !root.compactMode && root.selectedCount >= 2 && root.selectedCount <= 4
            anchors.verticalCenter: parent.verticalCenter
            height: 28
            leftPadding: 8
            rightPadding: 8
            hoverEnabled: true
            onClicked: {
                if (root.workspaceController && root.workspaceController.swapSelectionOrder !== undefined)
                    root.workspaceController.swapSelectionOrder(0, 1)
            }
            background: Rectangle {
                radius: 14
                color: swapBtn.down ? Theme.pressedSurface : swapBtn.hovered ? Theme.softHover : "transparent"
            }
            contentItem: Text {
                text: "A↔B"
                color: Theme.mutedInk
                font.family: Theme.monoFont
                font.pixelSize: 11
                verticalAlignment: Text.AlignVCenter
            }
            ToolTip.visible: hovered
            ToolTip.delay: 400
            ToolTip.text: qsTr("Swap reference (A) and candidate (B) order")
        }

        Button {
            id: clearBtn
            anchors.verticalCenter: parent.verticalCenter
            height: 28
            leftPadding: 8
            rightPadding: 8
            hoverEnabled: true
            onClicked: if (root.workspaceController) root.workspaceController.clearSelection()
            background: Rectangle {
                radius: 14
                color: clearBtn.down ? Theme.pressedSurface : clearBtn.hovered ? Theme.softHover : "transparent"
            }
            contentItem: Text {
                text: qsTr("Clear")
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 12
                verticalAlignment: Text.AlignVCenter
            }
        }

        Button {
            id: goCompareBtn
            objectName: "dockCompareButton"
            anchors.verticalCenter: parent.verticalCenter
            height: 32
            leftPadding: 13
            rightPadding: 11
            enabled: root.canCompare
            hoverEnabled: true
            opacity: enabled ? 1.0 : 0.5
            onClicked: if (root.workspaceController) root.workspaceController.compareSelected()
            background: Rectangle {
                radius: 16
                color: root.canCompare
                       ? (goCompareBtn.down || goCompareBtn.hovered ? Theme.primaryButtonHover : Theme.primaryButton)
                       : Theme.softHover
            }
            contentItem: Row {
                spacing: 6
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.canCompare
                          ? qsTr("Compare (%1)").arg(root.selectedCount)
                          : (root.selectedCount > 4 ? qsTr("Max 4 images") : qsTr("Select 1 more"))
                    color: root.canCompare ? Theme.primaryButtonText : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Theme.emphasisFontWeight
                }
                Rectangle {
                    visible: !root.compactMode && root.canCompare && root.compareShortcutText.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: keyLabel.implicitWidth + 8
                    height: 16
                    radius: 4
                    color: "#33FFFFFF"
                    Text {
                        id: keyLabel
                        anchors.centerIn: parent
                        text: root.compareShortcutText
                        color: "#FFFFFF"
                        font.family: Theme.monoFont
                        font.pixelSize: 10
                    }
                }
            }
        }
    }
}
