import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

Rectangle {
    id: root
    width: 1440
    height: Theme.toolbarHeight
    color: Theme.raisedSurface

    readonly property int toolbarButtonSize: 28
    readonly property int toolbarIconSize: 16

    property string iconPrefix: Theme.iconPrefix
    property int displayMode: 0
    property int sortMode: 0
    property string currentFolderName: ""
    property int compareSelectionCount: 0
    property string commandPaletteShortcutText: Qt.platform.os === "osx" ? "⌘K" : "Ctrl+K"
    property string searchShortcutText: Qt.platform.os === "osx" ? "⌘F" : "Ctrl+F"
    property string openFolderShortcutText: ""
    property string compareShortcutText: ""
    property string navigatorShortcutText: ""
    property bool navigatorVisible: true
    property bool compareEnabled: false
    property bool activePaneAvailable: true
    property bool activeDirectoryAvailable: true
    property bool canAddPane: true
    property bool gridEnabled: true
    property bool galleryEnabled: true
    property real navigationWidth: Theme.sidebarWidth
    property real captionButtonsWidth: 0
    readonly property rect leftControlsBounds: Qt.rect(0, 0, leftGroup.x + leftGroup.width + 8, height)
    readonly property rect centerControlsBounds: commandPaletteCapsule.visible
        ? Qt.rect(commandPaletteCapsule.x, 0, commandPaletteCapsule.width, height)
        : Qt.rect(0, 0, 0, 0)
    readonly property rect rightControlsBounds: Qt.rect(rightGroup.x - 8, 0, rightGroup.width + 16, height)

    property alias navigatorControl: navigatorToggleButton
    property alias openFolderControl: openFolderButton
    property alias folderCompareControl: folderCompareButton
    property alias commandPaletteControl: commandPaletteCapsule
    property alias gridControl: gridModeButton
    property alias listControl: listModeButton
    property alias galleryControl: galleryModeButton
    property alias sortControl: sortButton
    property alias compareControl: compareButton

    // Left: Structure & Navigation
    RowLayout {
        id: leftGroup
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2

        AppIconButton {
            id: navigatorToggleButton
            objectName: "navigatorToggleButton"
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            checkable: true
            checked: root.navigatorVisible
            iconSource: root.iconPrefix + "sidebar.svg"
            toolTipText: root.navigatorVisible ? qsTr("Hide sidebar") : qsTr("Show sidebar")
            shortcutText: root.navigatorShortcutText
        }
        AppIconButton {
            id: openFolderButton
            objectName: "openFolderButton"
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            enabled: root.activePaneAvailable
            iconSource: root.iconPrefix + "folder-open.svg"
            toolTipText: qsTr("Open folder")
            shortcutText: root.openFolderShortcutText
        }
        AppIconButton {
            id: folderCompareButton
            objectName: "folderCompareButton"
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            enabled: root.canAddPane
            iconSource: root.iconPrefix + "folder-pane-plus.svg"
            toolTipText: enabled ? qsTr("Add browser pane") : qsTr("Maximum 4 browser panes")
        }
    }

    // Center: Linear / VS Code style Command & Quick-Jump Capsule
    Button {
        id: commandPaletteCapsule
        objectName: "commandPaletteCapsule"
        readonly property real minX: leftGroup.x + leftGroup.width + 16
        readonly property real maxX: rightGroup.x - 16
        readonly property real availableSpan: Math.max(0, maxX - minX)
        visible: availableSpan >= 180
        width: Math.min(340, availableSpan)
        height: 26
        x: Math.max(minX, Math.min(maxX - width, (root.width - width) / 2))
        anchors.verticalCenter: parent.verticalCenter
        padding: 0
        hoverEnabled: true
        Accessible.name: qsTr("Command palette")
        ToolTip.visible: hovered || visualFocus
        ToolTip.text: qsTr("Command palette") + " · " + root.commandPaletteShortcutText
        ToolTip.delay: 500

        background: Rectangle {
            radius: 7
            color: commandPaletteCapsule.down ? Theme.pressedSurface
                 : commandPaletteCapsule.hovered ? Theme.softHover : Theme.paperWhite
            border.width: 1
            border.color: commandPaletteCapsule.visualFocus ? Theme.accent
                        : commandPaletteCapsule.hovered ? Theme.borderStrong : Theme.borderSubtle
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -2
                z: -1
                radius: 9
                color: "transparent"
                border.width: 2
                border.color: Theme.elevationHalo
            }
        }

        contentItem: Item {
            Image {
                id: capsuleSearchIcon
                anchors.left: parent.left
                anchors.leftMargin: 9
                anchors.verticalCenter: parent.verticalCenter
                width: 13
                height: 13
                source: root.iconPrefix + "search.svg"
                sourceSize: Qt.size(26, 26)
                opacity: 0.65
            }
            Text {
                anchors.left: capsuleSearchIcon.right
                anchors.leftMargin: 7
                anchors.right: shortcutBadge.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                text: root.currentFolderName.length > 0
                      ? root.currentFolderName + "  ·  " + qsTr("Search commands…")
                      : qsTr("Search commands or jump to folder…")
                elide: Text.ElideRight
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 12
            }
            Rectangle {
                id: shortcutBadge
                anchors.right: parent.right
                anchors.rightMargin: 5
                anchors.verticalCenter: parent.verticalCenter
                width: shortcutBadgeText.implicitWidth + 10
                height: 18
                radius: 4
                color: Theme.raisedSurface
                border.width: 1
                border.color: Theme.borderSubtle

                Text {
                    id: shortcutBadgeText
                    anchors.centerIn: parent
                    text: root.commandPaletteShortcutText
                    color: Theme.faintInk
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                }
            }
        }
    }

    // Right: View Mode, Sort & Primary Compare CTA
    RowLayout {
        id: rightGroup
        anchors.right: parent.right
        anchors.rightMargin: 16 + root.captionButtonsWidth
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Rectangle {
            id: viewModeSegmented
            Layout.preferredWidth: viewModeRow.implicitWidth + 4
            Layout.preferredHeight: root.toolbarButtonSize + 2
            radius: 7
            color: Theme.paperWhite
            border.width: 1
            border.color: Theme.borderSubtle

            Rectangle {
                id: viewModePill
                readonly property Item targetButton:
                    root.displayMode === 0 ? gridModeButton
                    : root.displayMode === 1 ? listModeButton : galleryModeButton
                x: targetButton.x + 2
                y: 2
                width: targetButton.width
                height: parent.height - 4
                radius: 5
                color: Theme.raisedSurface
                border.width: 1
                border.color: Theme.borderStrong
                visible: root.activePaneAvailable && root.activeDirectoryAvailable
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -1
                    z: -1
                    radius: 6
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.elevationHalo
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 1
                    anchors.rightMargin: 1
                    height: 1
                    radius: 1
                    color: Theme.darkMode ? "#1AFFFFFF" : "#80FFFFFF"
                }
                Behavior on x { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
            }

            RowLayout {
                id: viewModeRow
                anchors.centerIn: parent
                spacing: 2
                AppIconButton {
                    id: gridModeButton
                    objectName: "gridModeButton"
                    controlSize: root.toolbarButtonSize - 2
                    renderedIconSize: root.toolbarIconSize
                    suppressCheckedBackground: true
                    checkable: true
                    checked: root.displayMode === 0
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.gridEnabled
                    iconSource: root.iconPrefix + "grid.svg"
                    toolTipText: root.gridEnabled ? qsTr("Grid view") : qsTr("Grid view is available with up to 2 browser panes")
                }
                AppIconButton {
                    id: listModeButton
                    objectName: "listModeButton"
                    controlSize: root.toolbarButtonSize - 2
                    renderedIconSize: root.toolbarIconSize
                    suppressCheckedBackground: true
                    checkable: true
                    checked: root.displayMode === 1
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable
                    iconSource: root.iconPrefix + "list.svg"
                    toolTipText: qsTr("List view")
                }
                AppIconButton {
                    id: galleryModeButton
                    objectName: "galleryModeButton"
                    controlSize: root.toolbarButtonSize - 2
                    renderedIconSize: root.toolbarIconSize
                    suppressCheckedBackground: true
                    checkable: true
                    checked: root.displayMode === 2
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.galleryEnabled
                    iconSource: root.iconPrefix + "gallery.svg"
                    toolTipText: root.galleryEnabled ? qsTr("Gallery view") : qsTr("Gallery view is available with 1 browser pane")
                }
            }
        }

        AppIconButton {
            id: sortButton
            objectName: "sortButton"
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            enabled: root.activePaneAvailable && root.activeDirectoryAvailable
            iconSource: root.iconPrefix + "sort.svg"
            toolTipText: [qsTr("Sort by name"), qsTr("Sort by modified time"),
                          qsTr("Sort by file size"), qsTr("Sort by file type")][root.sortMode]
        }

        Button {
            id: compareButton
            objectName: "compareButton"
            Layout.preferredWidth: compareRow.implicitWidth + 20
            Layout.preferredHeight: root.toolbarButtonSize
            padding: 0
            enabled: root.compareEnabled
            hoverEnabled: true
            opacity: root.compareEnabled ? 1.0 : 0.72
            scale: compareButton.down ? 0.96 : 1.0
            Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
            Accessible.name: qsTr("Compare")
            ToolTip.visible: hovered || visualFocus
            ToolTip.text: (enabled ? qsTr("Compare selected images") : qsTr("Select 2–4 images to compare"))
                          + (root.compareShortcutText.length > 0 ? " · " + root.compareShortcutText : "")
            ToolTip.delay: 500

            background: Rectangle {
                radius: 7
                color: root.compareEnabled
                       ? (compareButton.down || compareButton.hovered ? Theme.primaryButtonHover : Theme.primaryButton)
                       : Theme.paperWhite
                border.width: compareButton.visualFocus ? 1 : (root.compareEnabled ? 0 : 1)
                border.color: compareButton.visualFocus ? Theme.probeBlue : Theme.borderSubtle
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                Rectangle {
                    visible: root.compareEnabled
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 1
                    anchors.rightMargin: 1
                    height: 1
                    radius: 1
                    color: "#26FFFFFF"
                }
            }

            contentItem: Item {
                Row {
                    id: compareRow
                    anchors.centerIn: parent
                    spacing: 5
                    Image {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 14
                        height: 14
                        source: root.compareEnabled
                                ? (Theme.darkMode ? "qrc:/icons/ui/compare.svg" : "qrc:/icons/ui-dark/compare.svg")
                                : root.iconPrefix + "compare.svg"
                        sourceSize: Qt.size(28, 28)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.compareEnabled && root.compareSelectionCount >= 2
                              ? qsTr("Compare (%1)").arg(root.compareSelectionCount)
                              : qsTr("Compare")
                        color: root.compareEnabled ? Theme.primaryButtonText : Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Theme.emphasisFontWeight
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Theme.borderSubtle
    }
}
