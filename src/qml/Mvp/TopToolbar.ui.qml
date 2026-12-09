import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// Minimal top control strip shown in multi-pane (2-4 pane) split mode and on Windows
// (unified window chrome) so workspace cards and inspector panels sit cleanly below the
// system caption buttons with a generous draggable title bar region.
Rectangle {
    id: root
    width: 1180
    height: Theme.toolbarHeight
    color: Theme.shellSurface

    readonly property int toolbarButtonSize: 26
    readonly property int toolbarIconSize: 15

    property string iconPrefix: Theme.iconPrefix
    property int displayMode: 0
    property int sortMode: 0
    property string currentFolderName: ""
    property int paneCount: 2
    property int compareSelectionCount: 0
    property string openFolderShortcutText: ""
    property string compareShortcutText: ""
    property string navigatorShortcutText: ""
    property bool navigatorVisible: true
    property bool inspectorVisible: false
    property bool rawInspectorHint: false
    property bool compareEnabled: false
    property bool activePaneAvailable: true
    property bool activeDirectoryAvailable: true
    property bool canAddPane: true
    property bool gridEnabled: true
    property bool galleryEnabled: false
    property real navigationWidth: Theme.sidebarWidth
    property real captionButtonsWidth: 0
    readonly property rect leftControlsBounds:
        leftGroup.width > 0 ? Qt.rect(leftGroup.x, 0, leftGroup.width + 8, height)
                            : Qt.rect(0, 0, 0, height)
    readonly property rect centerControlsBounds: Qt.rect(0, 0, 0, 0)
    readonly property rect rightControlsBounds: Qt.rect(rightGroup.x - 8, 0, rightGroup.width + 16, height)

    property alias navigatorControl: navigatorToggleButton
    property alias openFolderControl: openFolderButton
    property alias folderCompareControl: folderCompareButton
    property alias gridControl: gridModeButton
    property alias listControl: listModeButton
    property alias galleryControl: galleryModeButton
    property alias sortControl: sortButton
    property alias inspectorControl: inspectorToggleButton
    property alias compareControl: galleryCompareButton

    // Left: Shown compactly when sidebar is collapsed; quiet split label when sidebar is open.
    RowLayout {
        id: leftGroup
        anchors.left: parent.left
        anchors.leftMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4

        AppIconButton {
            id: navigatorToggleButton
            objectName: "navigatorToggleButton"
            visible: !root.navigatorVisible
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            toggleSemantic: true
            activeState: root.navigatorVisible
            iconSource: root.iconPrefix + "sidebar.svg"
            toolTipText: qsTr("Show sidebar")
            shortcutText: root.navigatorShortcutText
        }
        AppIconButton {
            id: openFolderButton
            objectName: "openFolderButton"
            visible: !root.navigatorVisible
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            enabled: root.activePaneAvailable
            iconSource: root.iconPrefix + "folder-open.svg"
            toolTipText: qsTr("Open folder")
            shortcutText: root.openFolderShortcutText
        }
        Button {
            id: folderCompareButton
            objectName: "folderCompareButton"
            visible: !root.navigatorVisible
            Layout.preferredHeight: root.toolbarButtonSize
            Layout.preferredWidth: splitBtnRow.implicitWidth + 12
            padding: 0
            enabled: root.canAddPane
            hoverEnabled: true
            opacity: enabled ? 1.0 : Theme.disabledOpacity
            Accessible.name: qsTr("Add browser pane")
            ToolTip.visible: hovered || visualFocus
            ToolTip.text: enabled ? qsTr("Add browser pane for cross-folder comparison")
                                  : qsTr("Maximum 4 browser panes")
            ToolTip.delay: 500
            background: Rectangle {
                radius: 6
                color: folderCompareButton.hovered ? Theme.accentHoverSurface : Theme.accentSurface
                border.width: folderCompareButton.visualFocus ? 1 : 0
                border.color: Theme.keyboardFocus
            }
            contentItem: Item {
                Row {
                    id: splitBtnRow
                    anchors.centerIn: parent
                    spacing: 4
                    Image {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 14
                        height: 14
                        source: root.iconPrefix + "folder-pane-plus.svg"
                        sourceSize: Qt.size(28, 28)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.paneCount > 1
                              ? qsTr("%1 Panes").arg(root.paneCount)
                              : qsTranslate("FolderNavigator", "Add split pane")
                        color: Theme.accent
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Theme.emphasisFontWeight
                    }
                }
            }
        }
        Text {
            visible: root.navigatorVisible && root.paneCount > 1
            Layout.leftMargin: 4
            text: qsTr("%1 Panes").arg(root.paneCount)
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: 12
            font.weight: Font.Medium
        }
    }

    // Right: Focused View Mode, Sort & Inspector controls (no disabled grey Compare button;
    // the Floating Compare Staging Dock handles comparison seamlessly).
    RowLayout {
        id: rightGroup
        anchors.right: parent.right
        anchors.rightMargin: 10 + root.captionButtonsWidth
        anchors.verticalCenter: parent.verticalCenter
        spacing: 5

        Rectangle {
            id: viewModeSegmented
            Layout.preferredWidth: viewModeRow.implicitWidth + 4
            Layout.preferredHeight: root.toolbarButtonSize
            radius: 7
            color: Theme.softHover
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
                border.color: Theme.borderSubtle
                visible: root.activePaneAvailable && root.activeDirectoryAvailable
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
                    controlSize: root.toolbarButtonSize - 4
                    renderedIconSize: 14
                    suppressCheckedBackground: true
                    toggleSemantic: true
                    activeState: root.displayMode === 0
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.gridEnabled
                    iconSource: root.iconPrefix + "grid.svg"
                    toolTipText: root.gridEnabled ? qsTr("Grid view") : qsTr("Grid view is available with up to 2 browser panes")
                }
                AppIconButton {
                    id: listModeButton
                    objectName: "listModeButton"
                    controlSize: root.toolbarButtonSize - 4
                    renderedIconSize: 14
                    suppressCheckedBackground: true
                    toggleSemantic: true
                    activeState: root.displayMode === 1
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable
                    iconSource: root.iconPrefix + "list.svg"
                    toolTipText: qsTr("List view")
                }
                AppIconButton {
                    id: galleryModeButton
                    objectName: "galleryModeButton"
                    visible: root.galleryEnabled
                    controlSize: root.toolbarButtonSize - 4
                    renderedIconSize: 14
                    suppressCheckedBackground: true
                    toggleSemantic: true
                    activeState: root.displayMode === 2
                    enabled: root.activePaneAvailable && root.activeDirectoryAvailable && root.galleryEnabled
                    iconSource: root.iconPrefix + "gallery.svg"
                    toolTipText: qsTr("Gallery view")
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

        Item {
            Layout.preferredWidth: root.toolbarButtonSize
            Layout.preferredHeight: root.toolbarButtonSize

            AppIconButton {
                id: inspectorToggleButton
                objectName: "inspectorToggleButton"
                anchors.fill: parent
                controlSize: root.toolbarButtonSize
                renderedIconSize: root.toolbarIconSize
                toggleSemantic: true
                activeState: root.inspectorVisible
                enabled: root.activePaneAvailable && root.activeDirectoryAvailable
                iconSource: root.iconPrefix + "info.svg"
                toolTipText: root.inspectorVisible ? qsTr("Hide inspector") : qsTr("Show inspector (Properties, Histogram & RAW/YUV)")
                shortcutText: Qt.platform.os === "osx" ? "⌘I" : "Alt+Enter"
            }

            Rectangle {
                visible: root.rawInspectorHint && !root.inspectorVisible
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 4
                width: 6
                height: 6
                radius: 3
                color: Theme.exposureAmber
            }
        }

        Button {
            id: galleryCompareButton
            objectName: "topToolbarCompareButton"
            visible: root.displayMode === 2 && root.compareEnabled
            Layout.preferredHeight: root.toolbarButtonSize
            Layout.preferredWidth: galleryCompareBtnRow.implicitWidth + 16
            padding: 0
            hoverEnabled: true
            Accessible.name: qsTr("Compare (%1)").arg(root.compareSelectionCount)
            background: Rectangle {
                radius: 6
                color: galleryCompareButton.down ? Theme.primaryButtonPressed
                     : galleryCompareButton.hovered ? Theme.primaryButtonHover : Theme.primaryButton
            }
            contentItem: Item {
                Row {
                    id: galleryCompareBtnRow
                    anchors.centerIn: parent
                    spacing: 4
                    Image {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 13
                        height: 13
                        source: "qrc:/icons/ui-dark/compare.svg"
                        sourceSize: Qt.size(26, 26)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Compare (%1)").arg(root.compareSelectionCount)
                        color: Theme.primaryButtonText
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Theme.emphasisFontWeight
                    }
                }
            }
        }
    }
}
