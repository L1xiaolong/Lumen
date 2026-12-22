pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

// Minimal top control strip shown in multi-pane (2-4 pane) split mode and on Windows
// (unified window chrome) so workspace cards and inspector panels sit cleanly below the
// system caption buttons with a generous draggable title bar region.
Rectangle {
    id: root
    width: 1180
    height: Theme.toolbarHeight
    color: Theme.shellSurface

    readonly property int toolbarButtonSize: 30
    readonly property int toolbarIconSize: 16

    property var settingsController: null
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
    readonly property bool updateAvailable:
        !!settingsController &&
        ["available", "downloaded", "ready"].indexOf(settingsController.updateState) >= 0

    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()

    readonly property rect leftControlsBounds:
        leftGroup.width > 0 ? Qt.rect(leftGroup.x, 0, leftGroup.width + 8, height)
                            : Qt.rect(0, 0, 0, height)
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

    // Left: Collapsed-sidebar brand + quick icons, and quiet split-pane indicator
    RowLayout {
        id: leftGroup
        anchors.left: parent.left
        anchors.leftMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2

        Button {
            id: collapsedBrandButton
            objectName: "topToolbarBrandButton"
            visible: !root.navigatorVisible
            Layout.preferredHeight: root.toolbarButtonSize
            Layout.preferredWidth: collapsedBrandRow.implicitWidth + 12
            padding: 0
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: "Lumen"
            onClicked: {
                if (topBrandMenu.visible) {
                    topBrandMenu.close()
                } else {
                    const pt = collapsedBrandButton.mapToItem(root, 0, collapsedBrandButton.height + 4)
                    topBrandMenu.popup(pt.x, pt.y)
                }
            }
            background: Rectangle {
                radius: 6
                color: topBrandMenu.visible ? Theme.pressedSurface
                     : collapsedBrandButton.down ? Theme.pressedSurface
                     : collapsedBrandButton.hovered ? Theme.softHover : "transparent"
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                Rectangle {
                    visible: collapsedBrandButton.visualFocus
                    anchors.fill: parent
                    anchors.margins: -1
                    radius: parent.radius + 1
                    color: "transparent"
                    border.width: 1.5
                    border.color: Theme.focusRing
                }
            }
            contentItem: Item {
                Row {
                    id: collapsedBrandRow
                    anchors.centerIn: parent
                    spacing: 4
                    Item {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 18
                        height: 18
                        Image {
                            anchors.fill: parent
                            source: "qrc:/brand/logo.svg"
                            sourceSize: Qt.size(18 * Screen.devicePixelRatio, 18 * Screen.devicePixelRatio)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                        }
                        Rectangle {
                            visible: root.updateAvailable
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.rightMargin: -2
                            anchors.topMargin: -1
                            width: 6
                            height: 6
                            radius: 3
                            color: Theme.accent
                        }
                    }
                    Image {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 10
                        height: 10
                        source: root.iconPrefix + "chevron-down.svg"
                        sourceSize: Qt.size(10 * Screen.devicePixelRatio, 10 * Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        opacity: (collapsedBrandButton.hovered || topBrandMenu.visible) ? 0.85 : 0.48
                    }
                }
            }
        }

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

    // Center (Windows single-pane): subtle non-interactive context title inside the draggable region
    Text {
        id: windowsCenteredTitle
        readonly property real leftClearance: leftGroup.x + leftGroup.width + 16
        readonly property real rightEdge: viewControls.visible ? viewControls.x - 16
                                                               : root.width - root.captionButtonsWidth - 16
        readonly property real availableSpan: Math.max(0, rightEdge - leftClearance)
        visible: root.captionButtonsWidth > 0 && root.paneCount === 1 && availableSpan >= 96
        x: Math.max(leftClearance, Math.min(rightEdge - width, Math.round((root.width - root.captionButtonsWidth - width) / 2)))
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth, availableSpan, 280)
        text: root.currentFolderName.length > 0 ? root.currentFolderName : "Lumen"
        elide: Text.ElideMiddle
        horizontalAlignment: Text.AlignHCenter
        color: Theme.faintInk
        font.family: Theme.uiFont
        font.pixelSize: 13
        font.weight: Font.Medium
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

    AppBrandMenu {
        id: topBrandMenu
        settingsController: root.settingsController
        onAboutRequested: root.aboutRequested()
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
    }
}
