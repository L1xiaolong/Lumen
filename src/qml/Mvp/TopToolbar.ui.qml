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
    readonly property rect rightControlsBounds:
        viewControls.visible ? Qt.rect(viewControls.x - 8, 0, viewControls.width + 16, height)
                             : Qt.rect(0, 0, 0, 0)

    property alias navigatorControl: navigatorToggleButton
    property alias openFolderControl: openFolderButton
    property alias folderCompareControl: folderCompareButton
    property alias gridControl: viewControls.gridControl
    property alias listControl: viewControls.listControl
    property alias galleryControl: viewControls.galleryControl
    property alias sortControl: viewControls.sortControl
    property alias inspectorControl: viewControls.inspectorControl
    property alias compareControl: viewControls.compareControl

    // Left: Collapsed-sidebar quick icons + quiet split-pane indicator
    RowLayout {
        id: leftGroup
        anchors.left: parent.left
        anchors.leftMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2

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
        AppIconButton {
            id: folderCompareButton
            objectName: "folderCompareButton"
            visible: !root.navigatorVisible
            controlSize: root.toolbarButtonSize
            renderedIconSize: root.toolbarIconSize
            enabled: root.canAddPane
            iconSource: root.iconPrefix + "folder-pane-plus.svg"
            toolTipText: enabled ? qsTr("Add browser pane for cross-folder comparison")
                                 : qsTr("Maximum 4 browser panes")
        }
        Text {
            visible: root.paneCount > 1
            Layout.leftMargin: root.navigatorVisible ? 4 : 6
            text: qsTr("%1 Panes").arg(root.paneCount)
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
            font.weight: Font.Medium
        }
    }

    // Right: Shared View Mode, Sort, Inspector (+ Windows caption separator)
    WorkspaceViewControls {
        id: viewControls
        visible: root.activeDirectoryAvailable
        anchors.right: parent.right
        anchors.rightMargin: (root.captionButtonsWidth > 0 ? 12 : 10) + root.captionButtonsWidth
        anchors.verticalCenter: parent.verticalCenter
        iconPrefix: root.iconPrefix
        displayMode: root.displayMode
        sortMode: root.sortMode
        activePaneAvailable: root.activePaneAvailable
        activeDirectoryAvailable: root.activeDirectoryAvailable
        gridEnabled: root.gridEnabled
        galleryEnabled: root.galleryEnabled
        inspectorVisible: root.inspectorVisible
        rawInspectorHint: root.rawInspectorHint
        compareEnabled: root.compareEnabled
        compareSelectionCount: root.compareSelectionCount
        showTrailingDivider: root.captionButtonsWidth > 0
        compareObjectName: "topToolbarCompareButton"
    }
}
