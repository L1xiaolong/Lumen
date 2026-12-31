pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Rectangle {
    id: root
    objectName: "browsePage"
    color: Theme.shellSurface
    property var controller: null
    property var workspaceController: controller
    property var services: null
    property var propertiesController: null
    property var rawController: null
    property var settingsController: null
    readonly property bool macOS: PlatformInfo.isMacOS
    readonly property string openFolderShortcut: configuredShortcut("openFolder", "Ctrl+O")
    readonly property bool openShortcutUsesSelection: macOS && openFolderShortcut === "Ctrl+O" &&
                                                       !!controller && controller.selectionCount > 0
    property bool smoothDisplay: (!settingsController ||
                                  settingsController.smoothDisplay === undefined)
                                 ? true : settingsController.smoothDisplay
    property string inspectorMode: ""
    // Each inspector panel is created on its own first use and kept alive afterwards,
    // so opening Properties does not instantiate RawParametersPanel or its controller.
    property bool propertiesUsed: false
    property bool rawParametersUsed: false
    readonly property bool propertiesVisible: inspectorMode === "properties"
    readonly property bool rawParametersVisible: inspectorMode === "raw"
    readonly property bool inspectorVisible: inspectorMode.length > 0
    property real inspectorWidth: 360
    readonly property real minimumWorkspaceWidth:
        root.workspaceController.paneCount >= 3 ? 560
        : root.workspaceController.paneCount === 2 ? 420 : 418
    readonly property bool inspectorOverlaysWorkspace:
        inspectorVisible && (width - (navigatorVisible ? 208 : 0) - 320) < minimumWorkspaceWidth
    readonly property real inspectorMaximumWidth: Math.min(480, Math.max(320,
        width - (inspectorOverlaysWorkspace ? 120 : minimumWorkspaceWidth) - (navigatorVisible ? 200 : 0)))
    readonly property real effectiveInspectorWidth: inspectorVisible
        ? Math.min(inspectorWidth, inspectorMaximumWidth) : 0
    readonly property var rawParametersPanel: rawParametersPanelLoader.item
    readonly property var propertiesPanel: propertiesPanelLoader.item
    readonly property var imageResizeDialog: imageResizeDialogLoader.item
    readonly property var imageExportDialog: imageExportDialogLoader.item
    readonly property var organizeDialog: organizeDialogLoader.item
    readonly property var newFolderDialog: newFolderDialogLoader.item
    readonly property var batchRenameDialog: batchRenameLoader.item
    readonly property var renameDialog: renameDialogLoader.item
    readonly property var trashDialog: trashDialogLoader.item
    readonly property var directoryErrorDialog: directoryErrorDialogLoader.item
    readonly property var directoryAccessDialog: directoryAccessDialogLoader.item
    readonly property var missingRecentDirectoryDialog: missingRecentDirectoryDialogLoader.item
    function finishRawParameterEditing() {
        if (rawParametersPanel) rawParametersPanel.finishEditing()
    }
    function showProperties() {
        propertiesUsed = true
        finishRawParameterEditing()
        inspectorMode = "properties"
        if (propertiesPanel) propertiesPanel.synchronize()
    }
    function showRawParameters() {
        rawParametersUsed = true
        inspectorMode = "raw"
        if (rawParametersPanel) rawParametersPanel.synchronize()
    }
    function closeInspector() {
        finishRawParameterEditing()
        inspectorMode = ""
        if (paneWorkspace.visible) paneWorkspace.forceActiveFocus()
        else root.forceActiveFocus()
    }
    property bool navigatorVisible: true
    property real navigatorWidth: Theme.sidebarWidth
    property int displayMode: controller ? controller.displayMode : 0
    readonly property bool galleryActive:
        root.displayMode === 2 && root.workspaceController.paneCount === 1 &&
        !!root.controller && root.controller.currentDirectory.length > 0
    readonly property var galleryView: galleryLoader.item
    readonly property var galleryItemContextMenu: itemContextMenuLoader.item
    readonly property var workspaceMenu: workspaceContextMenuLoader.item
    readonly property bool galleryPreviewAvailable:
        Boolean(root.galleryActive && root.galleryView &&
                root.galleryView.currentPreviewPath.length > 0)
    property string galleryContextPath: ""
    property bool galleryContextIsDirectory: false
    function ensureLoaded(loader) {
        if (!loader.active) loader.active = true
        return loader.item
    }
    function findSortButton(item) {
        if (!item || !item.visible) return null
        if (item.objectName === "sortButton") return item
        const children = item.children || []
        for (let i = 0; i < children.length; ++i) {
            const match = findSortButton(children[i])
            if (match) return match
        }
        return null
    }
    function openSortMenu() {
        const menu = ensureLoaded(sortMenuLoader)
        if (!menu) return
        const anchor = toolbar.visible ? toolbar.sortControl : findSortButton(root)
        if (anchor && anchor.visible) {
            const pt = anchor.mapToItem(root, 0, anchor.height + 4)
            const menuWidth = menu.implicitWidth > 0 ? Math.min(340, menu.implicitWidth) : 220
            const clampedX = Math.max(8, Math.min(pt.x + anchor.width - menuWidth, root.width - menuWidth - 8))
            menu.popup(clampedX, pt.y)
        } else {
            menu.popup()
        }
    }
    function openImageResize(paneController) {
        const dlg = ensureLoaded(imageResizeDialogLoader)
        if (dlg) dlg.openForSelection(paneController)
    }
    function openImageExport(paneController) {
        const dlg = ensureLoaded(imageExportDialogLoader)
        if (dlg) dlg.openForSelection(paneController)
    }
    function openWorkspaceContextMenu(x, y) {
        const menu = ensureLoaded(workspaceContextMenuLoader)
        if (menu) menu.popup(x, y)
    }
    function openGalleryItemMenu(x, y) {
        if (!root.controller || root.controller.selectionCount === 0) return
        const menu = ensureLoaded(itemContextMenuLoader)
        if (menu) menu.popup(x, y)
    }
    function closeGalleryItemMenu() {
        if (galleryItemContextMenu) galleryItemContextMenu.close()
    }
    function openNewFolder(path) {
        if (!path) return
        const dlg = ensureLoaded(newFolderDialogLoader)
        if (dlg) dlg.openIn(path)
    }
    function openRename(folderPath, selectFileBaseName, currentName) {
        const dlg = ensureLoaded(renameDialogLoader)
        if (!dlg) return
        dlg.folderPath = folderPath
        dlg.selectFileBaseName = selectFileBaseName
        dlg.openWith(currentName)
    }
    function openBatchRename() {
        const dlg = ensureLoaded(batchRenameLoader)
        if (dlg) dlg.begin(root.controller)
    }
    function openOrganize(move, group) {
        const dlg = ensureLoaded(organizeDialogLoader)
        if (dlg) dlg.begin(root.controller, root.controller.selectedPaths, move, group)
    }
    function openTrashFolder(path) {
        const dlg = ensureLoaded(trashDialogLoader)
        if (!dlg) return
        dlg.folderPath = path
        dlg.message = qsTr("Move “%1” and all its contents to the system Trash?").arg(path)
        dlg.previewPaths = []
        dlg.previewDetail = ""
        dlg.showConfirmation()
    }
    property string iconPrefix: Theme.iconPrefix
    property real titleBarHeight: Theme.toolbarHeight
    property real captionButtonsWidth: 0
    readonly property bool multiPaneMode: root.workspaceController.paneCount !== undefined &&
                                          root.workspaceController.paneCount > 1
    readonly property bool useTopWindowBar: multiPaneMode || captionButtonsWidth > 0
    readonly property rect titleBarLeftControls: useTopWindowBar
        ? (navigatorVisible
           ? Qt.rect(0, 0, navigator.width, toolbar.height)
           : Qt.rect(0, 0, toolbar.x + toolbar.leftControlsBounds.x + toolbar.leftControlsBounds.width, toolbar.height))
        : Qt.rect(0, 0, (navigatorVisible ? navigator.width + 8 : 0) + 360, 52)
    readonly property rect titleBarCenterControls: Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarRightControls: useTopWindowBar
        ? Qt.rect(toolbar.x + toolbar.rightControlsBounds.x, 0, toolbar.rightControlsBounds.width, toolbar.height)
        : Qt.rect(Math.max(0, width - 480 - captionButtonsWidth), 0, 480 + captionButtonsWidth, 52)
    function toggleInspectorPanel() {
        if (root.inspectorVisible) {
            root.closeInspector()
        } else if (root.controller && root.controller.canEditRaw) {
            root.showRawParameters()
        } else {
            root.showProperties()
        }
    }
    signal fullScreenRequested(var paths, int initialIndex)
    signal settingsRequested(int section)
    signal aboutRequested()
    signal checkForUpdatesRequested()
    // Use visible, not opened: block input throughout popup enter/exit transitions.
    property bool externalModalVisible: false
    readonly property bool hasBlockingModal:
        Boolean(rawParametersPanel && rawParametersPanel.blockingPopupVisible) ||
        Boolean(imageResizeDialog && imageResizeDialog.visible) ||
        Boolean(imageExportDialog && imageExportDialog.blockingPopupVisible) ||
        Boolean(organizeDialog && organizeDialog.visible) ||
        Boolean(newFolderDialog && newFolderDialog.visible) ||
        Boolean(batchRenameDialog && batchRenameDialog.visible) ||
        inlineRename.visible ||
        Boolean(renameDialog && renameDialog.visible) ||
        Boolean(trashDialog && trashDialog.visible) ||
        transferStatus.conflictPending ||
        Boolean(directoryErrorDialog && directoryErrorDialog.visible) ||
        Boolean(directoryAccessDialog && directoryAccessDialog.visible) ||
        Boolean(missingRecentDirectoryDialog && missingRecentDirectoryDialog.visible) ||
        folderPicker.visible
    readonly property bool contentInteractionEnabled: root.visible && !externalModalVisible && !hasBlockingModal
    readonly property bool fileShortcutsEnabled: (workspaceController.hasActivePane === undefined ||
                                                  workspaceController.hasActivePane) &&
                                                  !shortcutContext.textInputFocused &&
                                                  !(propertiesPanel && propertiesPanel.textSelectionActive) &&
                                                  !(root.rawParametersVisible && rawParametersPanel &&
                                                    rawParametersPanel.inputFocused) &&
                                                  root.contentInteractionEnabled
    ShortcutContext { id: shortcutContext; targetWindow: root.Window.window }
    readonly property bool dualTransfer: workspaceController.paneCount === 2 && controller.selectionCount > 0
    function renameLabel(item, path) {
        if (!item.visible) return null
        if (item.renamePath === path) {
            let inside = true
            for (let ancestor = item.parent; ancestor; ancestor = ancestor.parent) {
                if (ancestor.clip || ancestor === root) {
                    const position = item.mapToItem(ancestor, 0, 0, item.width, item.height)
                    if (position.x < 0 || position.y < 0 ||
                            position.x + position.width > ancestor.width ||
                            position.y + position.height > ancestor.height) {
                        inside = false
                        break
                    }
                }
                if (ancestor === root) break
            }
            if (inside) return item
        }
        for (const child of item.children) {
            const match = renameLabel(child, path)
            if (match) return match
        }
        return null
    }

    function activePaneHeader(item) {
        const candidate = item || root
        if (candidate.visible && candidate.objectName === "paneHeader-" + root.workspaceController.activePaneIndex)
            return candidate
        const children = candidate.children || []
        for (let i = 0; i < children.length; ++i) {
            const result = activePaneHeader(children[i])
            if (result) return result
        }
        return null
    }

    function maybeCancelLocationEdit(editor: var, position: point) {
        if (editor && typeof editor.cancelLocationEdit === "function" &&
                !editor.contains(editor.mapFromItem(null, position)))
            editor.cancelLocationEdit()
    }
    Connections {
        target: AppRuntime.windowChrome
        enabled: root.visible && root.enabled
        function onMousePressed(position) {
            root.maybeCancelLocationEdit(root.Window.window ? root.Window.window.activeFocusItem : null, position)
        }
    }
    function paneController(index) {
        const availablePanes = root.workspaceController.panes
        return availablePanes && index >= 0 && index < availablePanes.length
                ? availablePanes[index] : root.controller
    }
    function configuredShortcut(action, fallback) {
        const revision = root.settingsController
                ? root.settingsController.shortcutsRevision : 0
        return root.settingsController
                ? root.settingsController.shortcutFor(action) : fallback
    }
    function configuredShortcutLabel(action, fallback) {
        const revision = root.settingsController ? root.settingsController.shortcutsRevision : 0
        const entries = root.settingsController ? root.settingsController.shortcutEntries : []
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].id === action) return entries[i].nativeSequence
        }
        return fallback
    }
    function setSmoothDisplay(enabled) {
        if (root.settingsController && root.settingsController.smoothDisplay !== undefined)
            root.settingsController.smoothDisplay = enabled
        else
            root.smoothDisplay = enabled
    }


    TopToolbar {
        id: toolbar
        objectName: "topToolbar"
        visible: root.useTopWindowBar
        enabled: root.contentInteractionEnabled
        anchors.left: gutter.right
        anchors.leftMargin: root.navigatorVisible ? 0 : 8
        anchors.right: parent.right
        anchors.top: parent.top
        height: visible ? root.titleBarHeight : 0
        settingsController: root.settingsController
        captionButtonsWidth: root.captionButtonsWidth
        iconPrefix: root.iconPrefix
        onAboutRequested: root.aboutRequested()
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
        displayMode: root.displayMode
        sortMode: root.controller.sortMode
        currentFolderName: root.controller ? root.controller.currentFolderName : ""
        paneCount: root.workspaceController.paneCount !== undefined
                   ? root.workspaceController.paneCount : 1
        compareSelectionCount: root.workspaceController.workspaceSelectionCount !== undefined
                               ? root.workspaceController.workspaceSelectionCount : 0
        openFolderShortcutText: root.openShortcutUsesSelection ? ""
            : root.configuredShortcutLabel("openFolder", root.macOS ? "⌘O" : "Ctrl+O")
        compareShortcutText: root.configuredShortcutLabel("compare", "C")
        navigatorVisible: root.navigatorVisible
        inspectorVisible: root.inspectorVisible
        rawInspectorHint: !!root.controller && !!root.controller.canEditRaw
        navigatorShortcutText: root.configuredShortcutLabel("toggleNavigator", root.macOS ? "⌥⌘S" : "Ctrl+B")
        compareEnabled: root.workspaceController.canCompare
        activePaneAvailable: root.workspaceController.hasActivePane === undefined
                             ? true : root.workspaceController.hasActivePane
        activeDirectoryAvailable: {
            if (root.controller && root.controller.currentDirectory.length > 0) return true
            const dirs = root.workspaceController && root.workspaceController.paneDirectories !== undefined
                ? root.workspaceController.paneDirectories : []
            for (let i = 0; i < dirs.length; ++i) {
                if (String(dirs[i].path || "").length > 0) return true
            }
            return false
        }
        canAddPane: root.workspaceController.canAddPane === undefined
                    ? true : root.workspaceController.canAddPane
        gridEnabled: root.workspaceController.paneCount === undefined ||
                     root.workspaceController.paneCount <= 2
        galleryEnabled: root.workspaceController.paneCount === undefined ||
                        root.workspaceController.paneCount === 1
        navigationWidth: root.navigatorWidth
    }

    Connections {
        target: toolbar.gridControl
        function onClicked() { root.workspaceController.setActiveDisplayMode(0); }
    }
    Connections {
        target: toolbar.listControl
        function onClicked() { root.workspaceController.setActiveDisplayMode(1); }
    }
    Connections {
        target: toolbar.galleryControl
        function onClicked() {
            root.workspaceController.setActiveDisplayMode(2)
        }
    }
    Connections {
        target: toolbar.sortControl
        function onClicked() { root.openSortMenu(); }
    }
    Connections {
        target: toolbar.openFolderControl
        function onClicked() { root.controller.chooseDirectory(); }
    }
    Connections {
        target: toolbar.folderCompareControl
        function onClicked() { root.workspaceController.addFileManagerPane(); }
    }
    Connections {
        target: toolbar.navigatorControl
        function onClicked() { root.navigatorVisible = !root.navigatorVisible; }
    }
    Connections {
        target: toolbar.inspectorControl
        function onClicked() { root.toggleInspectorPanel(); }
    }
    Connections {
        target: toolbar.compareControl
        function onClicked() { root.workspaceController.compareSelected(); }
    }
    Connections {
        target: root.controller
        function onGalleryPixelProbeChanged() {
            if (root.galleryView) root.galleryView.refreshPixelProbe()
        }
        function onGalleryImageChanged() {
            if (root.galleryView) root.galleryView.handleGalleryImageChanged()
        }
        function onCurrentDirectoryChanged() {
            // Delegates from the next thumbnail-model reset will select that folder's first image.
            // Clear the retained URL now so the previous folder cannot keep owning the preview.
            if (root.galleryView) root.galleryView.resetPreview()
        }
        function onSelectionChanged() {
            if (root.galleryView) root.galleryView.scheduleSyncSelection()
        }
    }
    Loader {
        id: sortMenuLoader
        active: false
        sourceComponent: Component {
            SortMenu {
                parent: root
                controller: root.controller
                workspaceController: root.workspaceController
            }
        }
    }

    Loader {
        id: imageResizeDialogLoader
        active: false
        sourceComponent: Component {
            ImageResizeDialog {
                parent: Overlay.overlay
            }
        }
    }

    Loader {
        id: imageExportDialogLoader
        active: false
        sourceComponent: Component {
            ImageExportDialog {
                modalParent: Overlay.overlay
            }
        }
    }

    // Codex full-height Project Navigator (reaches top edge; collapses with Cmd/Ctrl+B).
    FolderNavigator {
        id: navigator
        visible: width > 0
        enabled: root.navigatorVisible && !transferStatus.conflictPending
        onNewFolderRequested: path => root.openNewFolder(path)
        onRenameFolderRequested: (path, name) => root.openRename(path, false, name)
        onTrashFolderRequested: path => root.openTrashFolder(path)
        objectName: "folderNavigator"
        controller: root.controller
        workspaceController: root.workspaceController
        settingsController: root.settingsController
        browsingEnabled: root.workspaceController.hasActivePane === undefined ||
                         root.workspaceController.hasActivePane
        iconPrefix: root.iconPrefix
        topBarOffset: root.useTopWindowBar ? 0 : 8
        topBarHeight: root.useTopWindowBar ? root.titleBarHeight : Theme.toolbarHeight
        openFolderShortcutText: root.openShortcutUsesSelection ? ""
            : root.configuredShortcutLabel("openFolder", root.macOS ? "⌘O" : "Ctrl+O")
        navigatorShortcutText: root.configuredShortcutLabel("toggleNavigator", root.macOS ? "⌥⌘S" : "Ctrl+B")
        onOpenFolderRequested: root.controller.chooseDirectory()
        onAddPaneRequested: root.workspaceController.addFileManagerPane()
        onToggleSidebarRequested: root.navigatorVisible = !root.navigatorVisible
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onAboutRequested: root.aboutRequested()
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: statusRail.top
        width: root.navigatorVisible ? Math.min(root.navigatorWidth,
            Math.max(176, root.width - root.effectiveInspectorWidth - 418)) : 0
        opacity: root.navigatorVisible ? 1 : 0
        Behavior on width {
            enabled: !resizeMouse.pressed && !root.inspectorVisible
            NumberAnimation {
                duration: Theme.normal
                easing.type: Easing.OutCubic
            }
        }
        Behavior on opacity {
            NumberAnimation {
                duration: Theme.fast
            }
        }
    }

    Item {
        id: gutter
        anchors.left: navigator.right
        anchors.top: parent.top
        anchors.bottom: statusRail.top
        width: root.navigatorVisible ? 8 : 0
        z: 20

        Rectangle {
            anchors.centerIn: parent
            width: 2
            height: Math.max(0, parent.height - 24)
            radius: 1
            color: resizeMouse.containsMouse || resizeMouse.pressed ? Theme.accent : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }

        MouseArea {
            id: resizeMouse
            anchors.centerIn: parent
            width: 10
            height: parent.height
            enabled: root.navigatorVisible
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            property real lastRootX: 0

            onDoubleClicked: root.navigatorWidth = Theme.sidebarWidth
            onPressed: function (mouse) {
                lastRootX = mapToItem(root, mouse.x, mouse.y).x;
            }
            onPositionChanged: function (mouse) {
                if (!pressed)
                    return;
                const currentRootX = mapToItem(root, mouse.x, mouse.y).x;
                const maximumWidth = Math.max(208, Math.min(420, root.width - 560));
                root.navigatorWidth = Math.max(176, Math.min(maximumWidth,
                                                             root.navigatorWidth + currentRootX - lastRootX));
                lastRootX = currentRootX;
            }
        }
    }

    // Flat inset rounded workspace card (single-pane starts cleanly at topMargin: 8 with ONE unified header).
    Rectangle {
        id: workspaceCard
        objectName: "workspaceCard"
        anchors.left: gutter.right
        anchors.leftMargin: root.navigatorVisible ? 0 : 8
        anchors.right: root.inspectorOverlaysWorkspace ? parent.right : inspectorResizeHandle.left
        anchors.rightMargin: (root.inspectorVisible && !root.inspectorOverlaysWorkspace) ? 0 : 8
        anchors.top: toolbar.visible ? toolbar.bottom : parent.top
        anchors.topMargin: toolbar.visible ? 0 : 8
        anchors.bottom: statusRail.top
        radius: Theme.workspaceRadius
        color: Theme.canvasSurface
        border.width: 1
        border.color: Theme.borderSubtle
        clip: true

        // The production workspace keeps every folder session in the main window.
        // SplitView is recreated when the pane count changes, which intentionally
        // restores equal proportions after add/close operations.
        PaneSplitLayout {
            id: paneWorkspace
            objectName: "paneWorkspace"
            enabled: root.contentInteractionEnabled
            visible: !root.galleryActive
            anchors.fill: parent
            workspaceController: root.workspaceController
            settingsController: root.settingsController
            paneControllerProvider: root.paneController
            iconPrefix: root.iconPrefix
            contentInteractionEnabled: root.contentInteractionEnabled
            smoothDisplay: root.smoothDisplay
            sidebarVisible: root.navigatorVisible
            inspectorVisible: root.inspectorVisible
            rawInspectorHint: !!root.controller && !!root.controller.canEditRaw
            topToolbarVisible: root.useTopWindowBar
            captionButtonsWidth: root.useTopWindowBar ? 0 : root.captionButtonsWidth
            openFolderShortcutText: root.openShortcutUsesSelection ? ""
                : root.configuredShortcutLabel("openFolder", root.macOS ? "⌘O" : "Ctrl+O")
            navigatorShortcutText: root.configuredShortcutLabel("toggleNavigator", root.macOS ? "⌥⌘S" : "Ctrl+B")
            compareShortcutText: root.configuredShortcutLabel("compare", "C")
            onNewFolderRequested: function(directory) { root.openNewFolder(directory) }
            onSmoothDisplayToggled: function(enabled) { root.setSmoothDisplay(enabled) }
            onImageResizeRequested: function(paneController) { root.openImageResize(paneController) }
            onImageExportRequested: function(paneController) { root.openImageExport(paneController) }
            onToggleSidebarRequested: root.navigatorVisible = !root.navigatorVisible
            onOpenFolderRequested: root.controller.chooseDirectory()
            onAddPaneRequested: root.workspaceController.addFileManagerPane()
            onSortMenuRequested: root.openSortMenu()
            onInspectorToggleRequested: root.toggleInspectorPanel()
            onAboutRequested: root.aboutRequested()
            onSettingsRequested: function(section) { root.settingsRequested(section) }
            onCheckForUpdatesRequested: root.checkForUpdatesRequested()
        }

        // Gallery view: instantiated on demand only when displayMode === 2 in single-pane mode.
        Loader {
            id: galleryLoader
            anchors.fill: parent
            active: root.galleryActive
            visible: active
            sourceComponent: Component {
                GalleryStage {
                    controller: root.controller
                    workspaceController: root.workspaceController
                    settingsController: root.settingsController
                    menuCoordinateTarget: root
                    iconPrefix: root.iconPrefix
                    displayMode: root.displayMode
                    contentInteractionEnabled: root.contentInteractionEnabled
                    smoothDisplay: root.smoothDisplay
                    macOS: root.macOS
                    navigatorVisible: root.navigatorVisible
                    inspectorVisible: root.inspectorVisible
                    useTopWindowBar: root.useTopWindowBar
                    captionButtonsWidth: root.captionButtonsWidth
                    openFolderShortcutText: root.openShortcutUsesSelection ? ""
                        : root.configuredShortcutLabel("openFolder", root.macOS ? "⌘O" : "Ctrl+O")
                    navigatorShortcutText: root.configuredShortcutLabel("toggleNavigator", root.macOS ? "⌥⌘S" : "Ctrl+B")
                    compareShortcutText: root.configuredShortcutLabel("compare", "C")
                    contextMenusOpen: Boolean((root.galleryItemContextMenu && root.galleryItemContextMenu.visible) ||
                                              (root.workspaceMenu && root.workspaceMenu.visible))
                    onNewFolderRequested: function(directory) { root.openNewFolder(directory) }
                    onToggleSidebarRequested: root.navigatorVisible = !root.navigatorVisible
                    onSortMenuRequested: root.openSortMenu()
                    onToggleInspectorRequested: root.toggleInspectorPanel()
                    onAboutRequested: root.aboutRequested()
                    onSettingsRequested: function(section) { root.settingsRequested(section) }
                    onCheckForUpdatesRequested: root.checkForUpdatesRequested()
                    onWorkspaceContextMenuRequested: function(x, y) { root.openWorkspaceContextMenu(x, y) }
                    onGalleryItemMenuRequested: function(path, isDir, x, y) {
                        root.galleryContextPath = path
                        root.galleryContextIsDirectory = isDir
                        root.openGalleryItemMenu(x, y)
                    }
                    onGalleryItemMenuCloseRequested: root.closeGalleryItemMenu()
                    onGalleryContextCleared: {
                        root.galleryContextPath = ""
                        root.galleryContextIsDirectory = false
                    }
                }
            }
        }

        // Floating Compare Staging Dock: created only while there is a selection outside Gallery mode.
        Loader {
            id: compareStagingDockLoader
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 14
            active: !root.galleryActive && root.workspaceController.workspaceSelectionCount > 0
            visible: active
            sourceComponent: Component {
                CompareStagingDock {
                    workspaceController: root.workspaceController
                    availableWidth: Math.max(0, workspaceCard.width - 32)
                    compareShortcutText: root.configuredShortcutLabel("compare", "C")
                    iconPrefix: root.iconPrefix
                }
            }
        }
    }

    // One window-wide external drop target preserves the original behavior in every view mode,
    // including the large gallery preview. Internal thumbnail drags are intentionally ignored.
    DropArea {
        id: workspaceDropArea
        enabled: root.contentInteractionEnabled && root.galleryActive
        property bool externalDragActive: false
        anchors.fill: workspaceCard
        anchors.topMargin: root.galleryView ? root.galleryView.headerHeight : 0
        z: 80
        onEntered: function (drag) {
            externalDragActive = drag.source === null && drag.hasUrls && !root.controller.isInternalFileDrag(drag.urls);
            if (externalDragActive)
                drag.acceptProposedAction();
        }
        onExited: externalDragActive = false
        onDropped: function (drop) {
            if (drop.source === null && drop.hasUrls && !root.controller.isInternalFileDrag(drop.urls)) {
                if (root.workspaceController.openDroppedUrls !== undefined)
                    root.workspaceController.openDroppedUrls(drop.urls, 0);
                else
                    root.controller.openDroppedUrls(drop.urls);
                drop.acceptProposedAction();
            }
            externalDragActive = false;
        }
        DropHighlightOverlay {
            visible: workspaceDropArea.externalDragActive
        }
    }

    Rectangle {
        id: statusRail
        objectName: "statusRail"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 28
        color: Theme.shellSurface
        property string undoMessage: ""
        property bool undoFailed: false
        Timer { id: undoStatusTimer; interval: 5000 }
        Rectangle {
            id: statusPaneBadge
            visible: root.multiPaneMode && root.workspaceController && root.workspaceController.activePaneIndex >= 0
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            width: statusPaneLabel.implicitWidth + 10
            height: 17
            radius: 4
            color: root.workspaceController && root.workspaceController.activePaneIndex === 1
                   ? Theme.paneSecondarySurface : Theme.accentSurface
            Text {
                id: statusPaneLabel
                anchors.centerIn: parent
                text: "P" + ((root.workspaceController ? root.workspaceController.activePaneIndex : 0) + 1)
                color: root.workspaceController && root.workspaceController.activePaneIndex === 1
                       ? Theme.paneSecondaryAccent : Theme.accent
                font.family: Theme.monoFont
                font.pixelSize: 10
                font.weight: Font.DemiBold
            }
        }
        Text {
            objectName: "browserStatusLabel"
            anchors.right: statusUndoButton.visible ? statusUndoButton.left
                         : statusColorBadge.visible ? statusColorBadge.left : parent.right
            anchors.rightMargin: 10
            elide: Text.ElideRight
            anchors.left: statusPaneBadge.visible ? statusPaneBadge.right : parent.left
            anchors.leftMargin: statusPaneBadge.visible ? 8 : 14
            anchors.verticalCenter: parent.verticalCenter
            text: undoStatusTimer.running ? statusRail.undoMessage : root.workspaceController.statusText
            color: undoStatusTimer.running && statusRail.undoFailed ? Theme.danger : Theme.mutedInk
            textFormat: Text.PlainText
            font.family: Theme.uiFont
            font.pixelSize: 12
        }
        Rectangle {
            id: statusUndoButton
            objectName: "statusUndoButton"
            visible: !!root.controller && root.controller.canUndoOperation
            anchors.right: statusColorBadge.visible ? statusColorBadge.left : parent.right
            anchors.rightMargin: statusColorBadge.visible ? 6 : 10
            anchors.verticalCenter: parent.verticalCenter
            width: statusUndoLabel.implicitWidth + 14
            height: 18
            radius: 5
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Undo")
            color: statusUndoMouse.containsMouse ? Theme.accentHoverSurface : Theme.accentSurface
            border.width: 1
            border.color: Theme.borderSubtle
            Text {
                id: statusUndoLabel
                anchors.centerIn: parent
                text: qsTr("Undo") + " · " + (root.macOS ? "⌘Z" : "Ctrl+Z")
                color: Theme.accent
                font.family: Theme.uiFont
                font.pixelSize: 10
                font.weight: Theme.emphasisFontWeight
            }
            MouseArea {
                id: statusUndoMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.controller.undoOperation()
            }
        }
        Rectangle {
            id: statusColorBadge
            objectName: "statusColorBadge"
            visible: !!root.settingsController
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: statusColorLabel.implicitWidth + 14
            height: 18
            radius: 5
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Display color space · Click to configure")
            color: statusColorMouse.containsMouse ? Theme.softHover : "transparent"
            border.width: 1
            border.color: Theme.borderSubtle
            ToolTip.visible: statusColorMouse.containsMouse
            ToolTip.delay: 450
            ToolTip.text: qsTr("Display color space · Click to configure")
            Text {
                id: statusColorLabel
                anchors.centerIn: parent
                text: root.settingsController ? root.settingsController.resolvedDisplayColorSpace : ""
                color: Theme.mutedInk
                font.family: Theme.monoFont
                font.pixelSize: 10
            }
            MouseArea {
                id: statusColorMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.settingsRequested(1)
            }
        }
    }

    Loader {
        id: workspaceContextMenuLoader
        active: false
        sourceComponent: Component {
            AppMenu {
                id: workspaceContextMenu
                objectName: "workspaceContextMenu"
                parent: root
                AppMenuItem {
                    text: PlatformInfo.isMacOS ? qsTr("Open in Finder")
                        : (PlatformInfo.isWindows ? qsTr("Open in File Explorer") : qsTr("Open in File Manager"))
                    onTriggered: root.controller.openCurrentDirectoryInFileManager()
                }
                AppMenuSeparator {}
                AppMenuItem {
                    text: qsTr("Refresh")
                    shortcutText: PlatformInfo.shortcut("⌘R", "Ctrl+R")
                    onTriggered: root.controller.refresh()
                }
                AppMenuItem {
                    text: qsTr("Select all")
                    shortcutText: PlatformInfo.shortcut("⌘A", "Ctrl+A")
                    onTriggered: root.controller.selectAll()
                }
                AppMenuItem {
                    text: qsTr("Paste")
                    shortcutText: PlatformInfo.shortcut("⌘V", "Ctrl+V")
                    enabled: root.controller.canPaste
                    onTriggered: root.controller.pasteItems()
                }
                AppMenuItem {
                    visible: PlatformInfo.supportsMoveHere
                    text: qsTranslate("FolderNavigator", "Move here")
                    enabled: root.controller.canPaste && root.controller.currentDirectory.length > 0
                    shortcutText: "⌥⌘V"
                    onTriggered: root.controller.pasteItems(true)
                }
                AppMenuItem {
                    visible: !!root.controller && root.controller.canUndoOperation
                    text: qsTr("Undo")
                    shortcutText: PlatformInfo.shortcut("⌘Z", "Ctrl+Z")
                    onTriggered: root.controller.undoOperation()
                }
                AppMenuItem {
                    visible: !!root.controller && root.controller.canRedoOperation
                    text: qsTranslate("BrowsePage", "Redo")
                    shortcutText: PlatformInfo.shortcut("⇧⌘Z", "Ctrl+Y")
                    onTriggered: root.controller.redoOperation()
                }
                AppMenuSeparator {}
                AppMenuItem {
                    text: qsTr("New folder…")
                    enabled: root.controller.currentDirectory.length > 0
                    shortcutText: PlatformInfo.shortcut("⇧⌘N", "Ctrl+Shift+N")
                    onTriggered: root.openNewFolder(root.controller.currentDirectory)
                }
                AppMenuSeparator {}
                SortMenu {
                    controller: root.controller
                    workspaceController: root.workspaceController
                }
                AppMenuSeparator {}
                AppMenuItem {
                    objectName: "workspaceSmoothDisplayAction"
                    text: root.smoothDisplay ? qsTr("Disable smooth display") : qsTr("Enable smooth display")
                    onTriggered: root.setSmoothDisplay(!root.smoothDisplay)
                }
            }
        }
    }

    // Shared item context menu for the gallery view. Its flavor follows the item
    // under the pointer: regular image, RAW/YUV file, or folder.
    Loader {
        id: itemContextMenuLoader
        active: false
        sourceComponent: Component {
            ItemContextMenu {
                id: itemContextMenu
                parent: root
                objectName: root.galleryContextIsDirectory ? "galleryFolderContextMenu"
                         : itemContextMenu.isRawFile ? "galleryRawFileContextMenu"
                         : "galleryFileContextMenu"
                controller: root.controller
                workspaceController: root.workspaceController
                itemPath: root.galleryContextPath
                isFolder: root.galleryContextIsDirectory
                onOpenRequested: root.controller.activatePath(root.galleryContextPath)
                onResizeRequested: root.openImageResize(root.controller)
                onExportRequested: root.openImageExport(root.controller)
            }
        }
    }

    InlineRename { id: inlineRename }
    Loader {
        id: batchRenameLoader
        active: false
        sourceComponent: Component {
            BatchRenameDialog { parent: root }
        }
    }
    Loader {
        id: organizeDialogLoader
        active: false
        sourceComponent: Component {
            OrganizeDialog { parent: root; workspace: root.workspaceController }
        }
    }
    TransferStatus { id: transferStatus; workspace: root.workspaceController }

    NativeFileDialog {
        id: folderPicker
        objectName: "folderPicker"
        property BrowseController targetController: null
        mode: NativeFileDialog.SelectFolder
        title: qsTr("Open folder")
        onAccepted: if (targetController) targetController.openDirectoryUrl(selectedFolder)
    }

    Loader {
        id: newFolderDialogLoader
        active: false
        sourceComponent: Component {
            AppTextInputDialog {
                id: newFolderDialog
                objectName: "newFolderDialog"
                parent: root
                dialogTitle: qsTr("New folder")
                property string directory: ""
                description: qsTr("Create a folder in %1").arg(directory)
                function openIn(path) {
                    if (!path) return
                    directory = path
                    openWith(root.controller.suggestedFolderName(path, qsTr("New folder")))
                }
                acceptText: qsTr("Create")
                onSubmitted: function(text) {
                    const error = root.controller.createFolderIn(directory, text)
                    if (!error) navigator.setExpanded(directory, true)
                    complete(error)
                }
            }
        }
    }

    Loader {
        id: renameDialogLoader
        active: false
        sourceComponent: Component {
            AppTextInputDialog {
                id: renameDialog
                property string folderPath: ""
                objectName: "renameDialog"
                parent: root
                dialogTitle: qsTr("Rename item")
                description: folderPath || qsTr("Enter a new name for the selected item")
                acceptText: qsTr("Rename")
                onSubmitted: function(text) {
                    complete(folderPath ? root.controller.renameFolder(folderPath, text) : root.controller.renameSelectedTo(text))
                }
            }
        }
    }

    Loader {
        id: directoryErrorDialogLoader
        active: false
        sourceComponent: Component {
            AppConfirmDialog {
                objectName: "directoryErrorDialog"
                parent: root
            }
        }
    }

    Loader {
        id: directoryAccessDialogLoader
        active: false
        sourceComponent: Component {
            AppConfirmDialog {
                objectName: "directoryAccessDialog"
                parent: root
                property string path: ""
                dialogTitle: qsTr("Folder access denied")
                message: qsTr("macOS denied access to %1. Choose this folder again to grant access. You can also enable access for Lumen in System Settings → Privacy & Security → Files & Folders.").arg(path)
                confirmText: qsTr("Choose Folder…")
                onConfirmed: {
                    close()
                    root.controller.chooseDirectory(path)
                }
            }
        }
    }

    Loader {
        id: missingRecentDirectoryDialogLoader
        active: false
        sourceComponent: Component {
            AppConfirmDialog {
                objectName: "missingRecentDirectoryDialog"
                parent: root
                property string path: ""
                dialogTitle: qsTr("Folder no longer exists")
                message: path
                confirmText: qsTr("OK")
                showCancelButton: false
                onConfirmed: {
                    root.controller.removeRecentDirectory(path)
                    close()
                }
            }
        }
    }

    Loader {
        id: trashDialogLoader
        active: false
        sourceComponent: Component {
            AppConfirmDialog {
                property string folderPath: ""
                objectName: "trashConfirmationDialog"
                parent: root
                dialogTitle: qsTr("Move to Trash?")
                iconName: "trash"
                allowSkip: !folderPath && !!root.settingsController
                confirmText: qsTranslate("ItemContextMenu", "Move to Trash")
                destructive: true
                onConfirmed: {
                    const error = folderPath ? root.controller.trashFolder(folderPath) : root.controller.moveSelectedToTrashConfirmed()
                    if (!folderPath && !error && skipNextTime && root.settingsController)
                        root.settingsController.confirmTrash = false
                    complete(error)
                }
            }
        }
    }

    Rectangle {
        visible: root.inspectorVisible && root.inspectorOverlaysWorkspace && inspectorArea.width > 0
        x: inspectorArea.x - 10
        y: inspectorArea.y + 4
        width: inspectorArea.width + 14
        height: inspectorArea.height
        radius: Theme.workspaceRadius + 6
        z: inspectorArea.z - 1
        color: Theme.shadowAmbient
        opacity: 0.45
    }
    Rectangle {
        id: inspectorArea
        visible: width > 0
        enabled: root.inspectorVisible && !root.externalModalVisible
        anchors.right: parent.right
        anchors.rightMargin: root.inspectorVisible ? 8 : 0
        anchors.top: workspaceCard.top
        anchors.bottom: statusRail.top
        width: root.effectiveInspectorWidth
        z: root.inspectorOverlaysWorkspace ? 55 : 0
        radius: Theme.workspaceRadius
        color: Theme.canvasSurface
        border.width: root.inspectorVisible ? 1 : 0
        border.color: root.inspectorOverlaysWorkspace ? Theme.borderStrong : Theme.borderSubtle
        opacity: root.inspectorVisible ? 1 : 0
        clip: true
        Behavior on width {
            enabled: !inspectorResizeMouse.pressed
            NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
        Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }

        // Unified Inspector top mode switcher (Properties <-> RAW / YUV)
        Rectangle {
            id: inspectorModeBar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 38
            color: Theme.subtleSurface

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                Button {
                    id: inspectorPropsTab
                    objectName: "inspectorModePropertiesButton"
                    height: 26
                    leftPadding: 10
                    rightPadding: 10
                    hoverEnabled: true
                    onClicked: root.showProperties()
                    background: Rectangle {
                        radius: 6
                        color: root.propertiesVisible ? Theme.canvasSurface
                             : inspectorPropsTab.hovered ? Theme.softHover : "transparent"
                        border.width: root.propertiesVisible ? 1 : 0
                        border.color: Theme.borderSubtle
                    }
                    contentItem: Text {
                        text: qsTr("Properties")
                        color: root.propertiesVisible ? Theme.graphiteInk : Theme.mutedInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: root.propertiesVisible ? Theme.emphasisFontWeight : Font.Normal
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    id: inspectorRawTab
                    objectName: "inspectorModeRawButton"
                    height: 26
                    leftPadding: 10
                    rightPadding: 10
                    hoverEnabled: true
                    onClicked: root.showRawParameters()
                    background: Rectangle {
                        radius: 6
                        color: root.rawParametersVisible ? Theme.canvasSurface
                             : inspectorRawTab.hovered ? Theme.softHover : "transparent"
                        border.width: root.rawParametersVisible ? 1 : 0
                        border.color: Theme.borderSubtle
                    }
                    contentItem: Row {
                        spacing: 5
                        Rectangle {
                            visible: !!root.controller && !!root.controller.canEditRaw
                            anchors.verticalCenter: parent.verticalCenter
                            width: 6
                            height: 6
                            radius: 3
                            color: Theme.exposureAmber
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("RAW / YUV")
                            color: root.rawParametersVisible ? Theme.graphiteInk : Theme.mutedInk
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                            font.weight: root.rawParametersVisible ? Theme.emphasisFontWeight : Font.Normal
                        }
                    }
                }
            }

            AppIconButton {
                objectName: "closeInspectorButton"
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                controlSize: 26
                renderedIconSize: 14
                iconSource: root.iconPrefix + "close.svg"
                toolTipText: qsTr("Close inspector")
                onClicked: root.closeInspector()
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.borderSubtle
            }
        }

        // Each inspector is created independently on first use and stays alive afterwards.
        Loader {
            id: propertiesPanelLoader
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: inspectorModeBar.bottom
            anchors.bottom: parent.bottom
            active: root.propertiesUsed
            sourceComponent: Component {
                ImagePropertiesPanel {
                    anchors.fill: parent
                    compactHeader: true
                    visible: root.propertiesVisible
                    inspectionActive: visible && root.visible
                    browseController: root.controller
                    hasActivePane: root.workspaceController.hasActivePane === undefined || root.workspaceController.hasActivePane
                    controller: root.propertiesController || (root.services ? root.services.imagePropertiesController : null)
                    iconPrefix: root.iconPrefix
                    enabled: !root.externalModalVisible
                    onCloseRequested: root.closeInspector()
                }
            }
        }
        Loader {
            id: rawParametersPanelLoader
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: inspectorModeBar.bottom
            anchors.bottom: parent.bottom
            active: root.rawParametersUsed
            sourceComponent: Component {
                RawParametersPanel {
                    anchors.fill: parent
                    compactHeader: true
                    visible: root.rawParametersVisible
                    inspectionActive: visible && root.visible
                    browseController: root.controller
                    hasActivePane: root.workspaceController.hasActivePane === undefined || root.workspaceController.hasActivePane
                    controller: root.rawController || (root.services ? root.services.rawParametersController : null)
                    modalParent: root
                    iconPrefix: root.iconPrefix
                    enabled: !root.externalModalVisible
                    onCloseRequested: root.closeInspector()
                }
            }
        }
    }
    Item {
        id: inspectorResizeHandle
        objectName: "inspectorResizeHandle"
        anchors.right: inspectorArea.left
        anchors.top: workspaceCard.top
        anchors.bottom: statusRail.top
        width: root.inspectorVisible ? 8 : 0
        z: 25
        Rectangle {
            anchors.centerIn: parent
            width: 2
            height: Math.max(0, parent.height - 24)
            radius: 1
            color: inspectorResizeMouse.containsMouse || inspectorResizeMouse.pressed ? Theme.accent : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
        MouseArea {
            id: inspectorResizeMouse
            anchors.centerIn: parent
            width: 10; height: parent.height
            enabled: root.inspectorVisible && !root.externalModalVisible
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            property real startX: 0
            property real startWidth: 360
            onPressed: function(mouse) {
                startX = mapToItem(root, mouse.x, mouse.y).x
                startWidth = root.effectiveInspectorWidth
            }
            onPositionChanged: function(mouse) {
                if (!pressed) return
                root.inspectorWidth = Math.max(320, Math.min(root.inspectorMaximumWidth,
                    startWidth + startX - mapToItem(root, mouse.x, mouse.y).x))
            }
        }
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true

        function onDirectorySelectionRequested(initialFolder) {
            folderPicker.targetController = root.controller
            folderPicker.currentFolder = initialFolder
            folderPicker.open()
        }

        function onOrganizeRequested(move, group) {
            root.openOrganize(move, group)
        }
        function onClipboardMessage(message) {
            statusRail.undoMessage = message
            statusRail.undoFailed = false
            undoStatusTimer.restart()
        }
        function onBatchRenameRequested() { root.openBatchRename() }
        function onRenameRequested(currentName, isFile) {
            const target = root.renameLabel(root, root.controller.selectedPaths[0])
            if (target) {
                inlineRename.begin(root.controller, target, currentName, isFile)
                return
            }
            root.openRename("", isFile, currentName)
        }

        function onTrashConfirmationRequested(itemCount) {
            if (root.settingsController && !root.settingsController.confirmTrash) {
                const error = root.controller.moveSelectedToTrashConfirmed()
                if (error.length > 0) {
                    const dlg = root.ensureLoaded(trashDialogLoader)
                    if (dlg) {
                        dlg.folderPath = ""
                        dlg.showConfirmation()
                        dlg.complete(error)
                    }
                }
                return
            }
            const dlg = root.ensureLoaded(trashDialogLoader)
            if (!dlg) return
            dlg.folderPath = ""
            dlg.message = itemCount === 1
                    ? qsTr("The selected item will be moved to the system Trash.")
                    : qsTr("%1 selected items will be moved to the system Trash.").arg(itemCount)
            dlg.previewPaths = root.controller.selectedImagePaths()
            const size = dlg.previewPaths.length === 1 ? root.controller.selectedImageSize : null
            dlg.previewDetail = size && size.width > 0 ? size.width + " × " + size.height + " px" : ""
            dlg.showConfirmation()
        }

        function onPropertiesRequested(path) {
            root.showProperties()
        }

        function onFullScreenRequested(paths, initialIndex) {
            root.fullScreenRequested(paths, initialIndex)
        }

        function onRawParametersRequested(path) {
            root.showRawParameters()
        }
    }

    Connections {
        target: root.workspaceController
        ignoreUnknownSignals: true

        function onUndoOperationFinished(message, failed) {
            statusRail.undoMessage = message
            statusRail.undoFailed = failed
            undoStatusTimer.restart()
        }

        function onDirectoryOpenFailed(path, message) {
            const dlg = root.ensureLoaded(directoryErrorDialogLoader)
            if (!dlg) return
            dlg.showConfirmation()
            dlg.complete(message)
        }

        function onDirectoryAccessDenied(path) {
            const dlg = root.ensureLoaded(directoryAccessDialogLoader)
            if (!dlg) return
            dlg.path = path
            dlg.showConfirmation()
        }

        function onRecentDirectoryMissing(path) {
            const dlg = root.ensureLoaded(missingRecentDirectoryDialogLoader)
            if (!dlg) return
            dlg.path = path
            dlg.showConfirmation()
        }
    }

    Shortcut {
        sequence: "F"
        enabled: root.fileShortcutsEnabled && root.galleryPreviewAvailable
        onActivated: if (root.galleryView) root.galleryView.fitImage()
    }
    Shortcut {
        sequence: "1"
        enabled: root.fileShortcutsEnabled && root.galleryPreviewAvailable
        onActivated: if (root.galleryView) root.galleryView.showActualPixels()
    }
    Shortcut {
        sequences: ["+", "="]
        enabled: root.fileShortcutsEnabled && root.galleryPreviewAvailable
        onActivated: if (root.galleryView) root.galleryView.zoomBy(1.25)
    }
    Shortcut {
        sequence: "-"
        enabled: root.fileShortcutsEnabled && root.galleryPreviewAvailable
        onActivated: if (root.galleryView) root.galleryView.zoomBy(1.0 / 1.25)
    }
    Shortcut {
        sequence: "0"
        enabled: root.fileShortcutsEnabled && root.galleryPreviewAvailable
        onActivated: if (root.galleryView) root.galleryView.fitImage()
    }
    Shortcut {
        sequence: root.openFolderShortcut
        enabled: root.contentInteractionEnabled && !shortcutContext.textInputFocused &&
                 !(root.openShortcutUsesSelection && root.fileShortcutsEnabled)
        onActivated: root.controller.chooseDirectory()
    }
    Shortcut {
        sequences: [root.configuredShortcut("find", "Ctrl+F")].concat(FileShortcuts.bindings.findAlternatives)
        enabled: root.contentInteractionEnabled
        onActivated: {
            const header = root.activePaneHeader()
            if (header) header.focusSearch()
        }
    }
    Shortcut {
        sequences: [StandardKey.Copy]
        enabled: root.fileShortcutsEnabled
        onActivated: root.controller.copySelected(false)
    }
    Shortcut {
        sequences: [StandardKey.Cut]
        enabled: root.fileShortcutsEnabled && !root.macOS
        onActivated: root.controller.copySelected(true)
    }
    Shortcut {
        sequences: [StandardKey.Paste]
        enabled: root.fileShortcutsEnabled
        onActivated: root.controller.pasteItems()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.moveHere
        enabled: root.fileShortcutsEnabled && root.macOS
        onActivated: root.controller.pasteItems(true)
    }
    Shortcut {
        sequence: "Ctrl+D"
        enabled: root.fileShortcutsEnabled && root.controller.selectionCount > 0
        autoRepeat: false
        onActivated: root.controller.duplicateSelected()
    }
    Shortcut {
        sequence: "F5"
        enabled: root.fileShortcutsEnabled && root.dualTransfer
        autoRepeat: false
        onActivated: root.workspaceController.transferToOtherPane(false)
    }
    Shortcut {
        sequence: "F6"
        enabled: root.fileShortcutsEnabled && root.dualTransfer
        autoRepeat: false
        onActivated: root.workspaceController.transferToOtherPane(true)
    }
    Shortcut {
        sequences: root.macOS ? ["Ctrl+Shift+Z"] : ["Ctrl+Y", "Ctrl+Shift+Z"]
        enabled: root.fileShortcutsEnabled && !!root.controller && root.controller.canRedoOperation
        onActivated: root.controller.redoOperation()
    }
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: root.fileShortcutsEnabled && !!root.controller && !!root.controller.canUndoOperation
        onActivated: root.controller.undoOperation()
    }
    Shortcut {
        sequence: root.configuredShortcut("toggleNavigator", root.macOS ? "Ctrl+Alt+S" : "Ctrl+B")
        enabled: root.contentInteractionEnabled && !shortcutContext.textInputFocused
        onActivated: root.navigatorVisible = !root.navigatorVisible
    }
    Shortcut {
        sequence: root.configuredShortcut("rename", FileShortcuts.bindings.rename[0])
        enabled: root.fileShortcutsEnabled && root.controller.selectionCount > 0
        onActivated: root.controller.renameSelected()
    }
    Shortcut {
        sequence: root.configuredShortcut("compare", "C")
        enabled: root.fileShortcutsEnabled && root.workspaceController.canCompare
        onActivated: root.workspaceController.compareSelected()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.trash
        autoRepeat: false
        enabled: root.fileShortcutsEnabled && root.controller.selectionCount > 0
        onActivated: root.controller.moveSelectedToTrash()
    }
    Shortcut {
        sequences: [StandardKey.SelectAll]
        enabled: root.fileShortcutsEnabled
        onActivated: root.controller.selectAll()
    }
    Shortcut {
        sequence: root.configuredShortcut("newFolder", "Ctrl+Shift+N")
        enabled: root.fileShortcutsEnabled && root.controller.currentDirectory.length > 0
        onActivated: root.openNewFolder(root.controller.currentDirectory)
    }
    Shortcut {
        sequences: FileShortcuts.bindings.back
        enabled: root.fileShortcutsEnabled && root.controller.canGoBack
        onActivated: root.controller.navigateBack()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.forward
        enabled: root.fileShortcutsEnabled && root.controller.canGoForward
        onActivated: root.controller.navigateForward()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.parentFolder
        enabled: root.fileShortcutsEnabled && root.controller.canGoUp
        onActivated: root.controller.navigateUp()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.properties
        enabled: root.fileShortcutsEnabled && (root.inspectorVisible || (!!root.controller && root.controller.currentDirectory.length > 0))
        onActivated: root.toggleInspectorPanel()
    }
    Shortcut {
        sequences: root.dualTransfer ? ["Ctrl+R"] : FileShortcuts.bindings.refresh
        enabled: root.fileShortcutsEnabled
        onActivated: root.controller.refresh()
    }
    Shortcut {
        sequences: FileShortcuts.bindings.open
        enabled: root.fileShortcutsEnabled && (root.macOS ? root.controller.selectionCount > 0
                 : root.controller.selectionCount === 1 && !(root.galleryView && root.galleryView.stripActiveFocus))
        onActivated: root.controller.activatePath(root.controller.selectedPaths[0])
    }
    Shortcut {
        sequences: FileShortcuts.bindings.location
        enabled: root.contentInteractionEnabled
        onActivated: {
            const header = root.activePaneHeader()
            if (header) header.beginLocationEdit()
        }
    }
}
