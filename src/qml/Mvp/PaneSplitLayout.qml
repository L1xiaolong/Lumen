pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import MvpViewQml

// Manages 1-4 pane split browser layouts with reusable double-click equal-reset dividers.
Item {
    id: layoutRoot

    required property var workspaceController
    required property var settingsController
    required property var paneControllerProvider
    property string iconPrefix: Theme.iconPrefix
    property bool contentInteractionEnabled: true
    property bool smoothDisplay: true
    property bool sidebarVisible: true
    property bool inspectorVisible: false
    property bool rawInspectorHint: false
    property bool topToolbarVisible: false
    property real captionButtonsWidth: 0
    property string openFolderShortcutText: ""
    property string navigatorShortcutText: ""
    property string compareShortcutText: ""

    signal newFolderRequested(string directory)
    signal smoothDisplayToggled(bool enabled)
    signal imageResizeRequested(var paneController)
    signal imageExportRequested(var paneController)
    signal toggleSidebarRequested()
    signal openFolderRequested()
    signal addPaneRequested()
    signal sortMenuRequested()
    signal inspectorToggleRequested()
    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()

    function paneControllerAt(index: int) : var {
        return paneControllerProvider ? paneControllerProvider(index) : null
    }

    component ManagedBrowserPane: BrowserPane {
        id: pane
        workspaceController: layoutRoot.workspaceController
        settingsController: layoutRoot.settingsController
        iconPrefix: layoutRoot.iconPrefix
        contentInteractionEnabled: layoutRoot.contentInteractionEnabled
        smoothDisplay: layoutRoot.smoothDisplay
        sidebarVisible: layoutRoot.sidebarVisible
        inspectorVisible: layoutRoot.inspectorVisible
        rawInspectorHint: layoutRoot.rawInspectorHint
        topToolbarVisible: layoutRoot.topToolbarVisible
        captionButtonsWidth: layoutRoot.captionButtonsWidth
        openFolderShortcutText: layoutRoot.openFolderShortcutText
        navigatorShortcutText: layoutRoot.navigatorShortcutText
        compareShortcutText: layoutRoot.compareShortcutText
        onNewFolderRequested: layoutRoot.newFolderRequested(pane.controller.currentDirectory)
        onSmoothDisplayToggled: function(enabled) { layoutRoot.smoothDisplayToggled(enabled) }
        onImageResizeRequested: layoutRoot.imageResizeRequested(pane.controller)
        onImageExportRequested: layoutRoot.imageExportRequested(pane.controller)
        onToggleSidebarRequested: layoutRoot.toggleSidebarRequested()
        onOpenFolderRequested: layoutRoot.openFolderRequested()
        onAddPaneRequested: layoutRoot.addPaneRequested()
        onSortMenuRequested: layoutRoot.sortMenuRequested()
        onInspectorToggleRequested: layoutRoot.inspectorToggleRequested()
        onAboutRequested: layoutRoot.aboutRequested()
        onSettingsRequested: function(section) { layoutRoot.settingsRequested(section) }
        onCheckForUpdatesRequested: layoutRoot.checkForUpdatesRequested()
    }

    Loader {
        id: paneLayoutLoader
        anchors.fill: parent
        sourceComponent: {
            const count = layoutRoot.workspaceController.paneCount
            if (count <= 1) return singlePaneComponent
            if (count === 2) return twoPaneComponent
            if (count === 3) return threePaneComponent
            return fourPaneComponent
        }
    }

    Component {
        id: singlePaneComponent
        ManagedBrowserPane {
            controller: layoutRoot.paneControllerAt(0)
            paneIndex: 0
        }
    }

    Component {
        id: twoPaneComponent
        SplitView {
            id: twoSplit
            orientation: Qt.Horizontal
            function resetEqual() {
                const equalWidth = (width - 5) / 2
                leftPane.SplitView.preferredWidth = equalWidth
                rightPane.SplitView.preferredWidth = equalWidth
            }
            handle: SplitDividerHandle {
                objectName: "horizontalPaneHandle"
                horizontal: true
                onDoubleClicked: twoSplit.resetEqual()
            }
            ManagedBrowserPane {
                id: leftPane
                controller: layoutRoot.paneControllerAt(0)
                paneIndex: 0
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (twoSplit.width - 5) / 2
            }
            ManagedBrowserPane {
                id: rightPane
                controller: layoutRoot.paneControllerAt(1)
                paneIndex: 1
                SplitView.fillWidth: true
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (twoSplit.width - 5) / 2
            }
        }
    }

    Component {
        id: threePaneComponent
        SplitView {
            id: threeSplit
            orientation: Qt.Horizontal
            function resetEqual() {
                const equalWidth = (width - 10) / 3
                paneA.SplitView.preferredWidth = equalWidth
                paneB.SplitView.preferredWidth = equalWidth
                paneC.SplitView.preferredWidth = equalWidth
            }
            handle: SplitDividerHandle {
                objectName: "horizontalPaneHandle"
                horizontal: true
                onDoubleClicked: threeSplit.resetEqual()
            }
            ManagedBrowserPane {
                id: paneA
                controller: layoutRoot.paneControllerAt(0)
                paneIndex: 0
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
            }
            ManagedBrowserPane {
                id: paneB
                controller: layoutRoot.paneControllerAt(1)
                paneIndex: 1
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
            }
            ManagedBrowserPane {
                id: paneC
                controller: layoutRoot.paneControllerAt(2)
                paneIndex: 2
                SplitView.fillWidth: true
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
            }
        }
    }

    Component {
        id: fourPaneComponent
        SplitView {
            id: verticalSplit
            orientation: Qt.Vertical
            function resetEqual() {
                const equalHeight = (verticalSplit.height - 5) / 2
                topRow.SplitView.preferredHeight = equalHeight
                bottomRow.SplitView.preferredHeight = equalHeight
            }
            handle: SplitDividerHandle {
                objectName: "verticalPaneHandle"
                horizontal: false
                onDoubleClicked: verticalSplit.resetEqual()
            }
            SplitView {
                id: topRow
                orientation: Qt.Horizontal
                SplitView.fillHeight: false
                SplitView.minimumHeight: 190
                SplitView.preferredHeight: (verticalSplit.height - 5) / 2
                function resetEqual() {
                    const equalWidth = (topRow.width - 5) / 2
                    topLeft.SplitView.preferredWidth = equalWidth
                    topRight.SplitView.preferredWidth = equalWidth
                }
                handle: SplitDividerHandle {
                    objectName: "topRowPaneHandle"
                    horizontal: true
                    onDoubleClicked: topRow.resetEqual()
                }
                ManagedBrowserPane {
                    id: topLeft
                    controller: layoutRoot.paneControllerAt(0)
                    paneIndex: 0
                    SplitView.fillWidth: false
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (topRow.width - 5) / 2
                }
                ManagedBrowserPane {
                    id: topRight
                    controller: layoutRoot.paneControllerAt(1)
                    paneIndex: 1
                    SplitView.fillWidth: true
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (topRow.width - 5) / 2
                }
            }
            SplitView {
                id: bottomRow
                orientation: Qt.Horizontal
                SplitView.fillHeight: true
                SplitView.minimumHeight: 190
                SplitView.preferredHeight: (verticalSplit.height - 5) / 2
                function resetEqual() {
                    const equalWidth = (bottomRow.width - 5) / 2
                    bottomLeft.SplitView.preferredWidth = equalWidth
                    bottomRight.SplitView.preferredWidth = equalWidth
                }
                handle: SplitDividerHandle {
                    objectName: "bottomRowPaneHandle"
                    horizontal: true
                    onDoubleClicked: bottomRow.resetEqual()
                }
                ManagedBrowserPane {
                    id: bottomLeft
                    controller: layoutRoot.paneControllerAt(2)
                    paneIndex: 2
                    SplitView.fillWidth: false
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (bottomRow.width - 5) / 2
                }
                ManagedBrowserPane {
                    id: bottomRight
                    controller: layoutRoot.paneControllerAt(3)
                    paneIndex: 3
                    SplitView.fillWidth: true
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (bottomRow.width - 5) / 2
                }
            }
        }
    }
}
