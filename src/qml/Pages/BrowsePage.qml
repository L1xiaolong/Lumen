pragma ComponentBehavior: Bound
// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import MvpViewQml
import "../Mvp"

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
    function finishRawParameterEditing() {
        const panel = rawParametersPanelLoader.item
        if (panel) panel.finishEditing()
    }
    function showProperties() {
        propertiesUsed = true
        finishRawParameterEditing()
        inspectorMode = "properties"
        const panel = propertiesPanelLoader.item
        if (panel) panel.synchronize()
    }
    function showRawParameters() {
        rawParametersUsed = true
        inspectorMode = "raw"
        const panel = rawParametersPanelLoader.item
        if (panel) panel.synchronize()
    }
    function closeInspector() {
        finishRawParameterEditing()
        inspectorMode = ""
        const pane = paneLayoutLoader.item
        if (pane) pane.forceActiveFocus()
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
    function openSortMenu() {
        const menu = ensureLoaded(sortMenuLoader)
        if (menu) menu.popup()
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
        if (itemContextMenuLoader.item) itemContextMenuLoader.item.close()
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
        Boolean(rawParametersPanelLoader.item && rawParametersPanelLoader.item.blockingPopupVisible) ||
        Boolean(imageResizeDialogLoader.item && imageResizeDialogLoader.item.visible) ||
        Boolean(imageExportDialogLoader.item && imageExportDialogLoader.item.blockingPopupVisible) ||
        Boolean(organizeDialogLoader.item && organizeDialogLoader.item.visible) ||
        Boolean(newFolderDialogLoader.item && newFolderDialogLoader.item.visible) ||
        Boolean(batchRenameLoader.item && batchRenameLoader.item.visible) ||
        inlineRename.visible ||
        Boolean(renameDialogLoader.item && renameDialogLoader.item.visible) ||
        Boolean(trashDialogLoader.item && trashDialogLoader.item.visible) ||
        transferStatus.conflictPending ||
        Boolean(directoryErrorDialogLoader.item && directoryErrorDialogLoader.item.visible) ||
        Boolean(directoryAccessDialogLoader.item && directoryAccessDialogLoader.item.visible) ||
        Boolean(missingRecentDirectoryDialogLoader.item && missingRecentDirectoryDialogLoader.item.visible) ||
        folderPicker.visible
    readonly property bool contentInteractionEnabled: root.visible && !externalModalVisible && !hasBlockingModal
    readonly property bool fileShortcutsEnabled: (workspaceController.hasActivePane === undefined ||
                                                  workspaceController.hasActivePane) &&
                                                  !shortcutContext.textInputFocused &&
                                                  !(propertiesPanelLoader.item &&
                                                    propertiesPanelLoader.item.textSelectionActive) &&
                                                  !(root.rawParametersVisible && rawParametersPanelLoader.item &&
                                                    rawParametersPanelLoader.item.inputFocused) &&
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

    Connections {
        target: typeof windowChrome !== "undefined" ? windowChrome : null
        enabled: root.visible && root.enabled
        function onMousePressed(position) {
            const editor = root.Window.window ? root.Window.window.activeFocusItem : null
            if (editor && typeof editor.cancelLocationEdit === "function" &&
                    !editor.contains(editor.mapFromItem(null, position)))
                editor.cancelLocationEdit()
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

    component WorkspaceBrowserPane: BrowserPane {
        id: pane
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
        onSmoothDisplayToggled: function(enabled) { root.setSmoothDisplay(enabled) }
        onImageResizeRequested: root.openImageResize(pane.controller)
        onImageExportRequested: root.openImageExport(pane.controller)
        onToggleSidebarRequested: root.navigatorVisible = !root.navigatorVisible
        onOpenFolderRequested: root.controller.chooseDirectory()
        onAddPaneRequested: root.workspaceController.addFileManagerPane()
        onSortMenuRequested: root.openSortMenu()
        onInspectorToggleRequested: root.toggleInspectorPanel()
        onAboutRequested: root.aboutRequested()
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
    }

    // Codex full-height Project Navigator (reaches top edge; collapses with Cmd/Ctrl+B).
    FolderNavigator {
        id: navigator
        enabled: !transferStatus.conflictPending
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
        Item {
            id: paneWorkspace
            objectName: "paneWorkspace"
            enabled: root.contentInteractionEnabled
            visible: !root.galleryActive
            anchors.fill: parent

            Loader {
                id: paneLayoutLoader
                anchors.fill: parent
                sourceComponent: {
                    const count = root.workspaceController.paneCount
                    if (count <= 1) return singlePaneComponent
                    if (count === 2) return twoPaneComponent
                    if (count === 3) return threePaneComponent
                    return fourPaneComponent
                }
            }
        }

        // Gallery view: instantiated on demand only when displayMode === 2 in single-pane mode.
        Loader {
            id: galleryLoader
            anchors.fill: parent
            active: root.galleryActive
            visible: active
            sourceComponent: Component {
                Item {
                    id: galleryContainer
                    readonly property real headerHeight: galleryPaneHeader.height
                    readonly property string currentPreviewPath: galleryWorkspace.currentPreviewPath
                    readonly property bool stripActiveFocus: galleryStrip.visible && galleryStrip.activeFocus
                    function refreshPixelProbe() { galleryWorkspace.refreshPixelProbe() }
                    function handleGalleryImageChanged() {
                        if (root.controller.galleryImageReady && galleryProbeArea.containsMouse) {
                            Qt.callLater(function() {
                                galleryWorkspace.refreshPixelProbe()
                            })
                        } else if (galleryWorkspace.pixelProbeText === qsTr("Loading pixel data…")) {
                            galleryWorkspace.pixelProbeText = ""
                        }
                    }
                    function resetPreview() { galleryWorkspace.resetPreview() }
                    function scheduleSyncSelection() { Qt.callLater(galleryStrip.syncSelectionToCurrent) }
                    function fitImage() { galleryWorkspace.fitImage() }
                    function showActualPixels() { galleryWorkspace.showActualPixels() }
                    function zoomBy(factor) { galleryWorkspace.zoomBy(factor) }
                    Component.onCompleted: Qt.callLater(galleryStrip.syncSelectionToCurrent)
                    Component.onDestruction: {
                        if (root.controller) root.controller.setGalleryPath("")
                        root.closeGalleryItemMenu()
                    }

        // Gallery view: full-width dark optical canvas with bottom horizontal filmstrip.
        PaneHeader {
            id: galleryPaneHeader
            onNewFolderRequested: root.openNewFolder(root.controller.currentDirectory)
            searchReturnTarget: galleryStrip
            enabled: root.contentInteractionEnabled
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            controller: root.controller
            workspaceController: root.workspaceController
            paneIndex: 0
            settingsController: root.settingsController
            iconPrefix: root.iconPrefix
            sidebarVisible: root.navigatorVisible
            inspectorVisible: root.inspectorVisible
            rawInspectorHint: !!root.controller && !!root.controller.canEditRaw
            topToolbarVisible: root.useTopWindowBar
            captionButtonsWidth: root.useTopWindowBar ? 0 : root.captionButtonsWidth
            openFolderShortcutText: root.openShortcutUsesSelection ? ""
                : root.configuredShortcutLabel("openFolder", root.macOS ? "⌘O" : "Ctrl+O")
            navigatorShortcutText: root.configuredShortcutLabel("toggleNavigator", root.macOS ? "⌥⌘S" : "Ctrl+B")
            compareShortcutText: root.configuredShortcutLabel("compare", "C")
            onToggleSidebarRequested: root.navigatorVisible = !root.navigatorVisible
            onOpenFolderRequested: root.controller.chooseDirectory()
            onAddPaneRequested: root.workspaceController.addFileManagerPane()
            onSortMenuRequested: root.openSortMenu()
            onInspectorToggleRequested: root.toggleInspectorPanel()
            onAboutRequested: root.aboutRequested()
            onSettingsRequested: function(section) { root.settingsRequested(section) }
            onCheckForUpdatesRequested: root.checkForUpdatesRequested()
        }

        Item {
            id: galleryWorkspace
            objectName: "galleryWorkspace"
            enabled: root.contentInteractionEnabled
            property url currentPreviewUrl: ""
            property string currentPreviewPath: ""
            property string currentPreviewName: ""
            property string currentPreviewTechnicalLabel: ""
            property string pixelProbeText: ""
            property bool actualPixels: false
            property real manualZoom: 1.0
            readonly property bool fullResolutionAvailable:
                root.controller.galleryFullResolution === undefined
                    ? false : root.controller.galleryFullResolution
            readonly property bool useFullResolutionTexture:
                fullResolutionAvailable && !root.controller.galleryHasRaster && actualPixels && manualZoom >= 1.0 &&
                !root.smoothDisplay
            function fitImage() {
                actualPixels = false
                manualZoom = 1.0
                galleryFlick.contentX = 0
                galleryFlick.contentY = 0
            }
            function showActualPixels() {
                actualPixels = true
                manualZoom = 1.0
                Qt.callLater(function() {
                    galleryFlick.contentX = Math.max(0, (galleryFlick.contentWidth - galleryFlick.width) / 2)
                    galleryFlick.contentY = Math.max(0, (galleryFlick.contentHeight - galleryFlick.height) / 2)
                })
            }
            function zoomBy(factor) {
                if (!root.controller.galleryImageReady)
                    return;
                const sourceSize = root.controller.galleryImageSize;
                if (sourceSize.width <= 0 || sourceSize.height <= 0 ||
                        galleryImage.displayWidth <= 0 || galleryImage.displayHeight <= 0)
                    return;
                const centerX = galleryFlick.width / 2;
                const centerY = galleryFlick.height / 2;
                const imagePoint = galleryFlick.mapToItem(galleryImage, centerX, centerY);
                const imageLeft = (galleryImage.width - galleryImage.displayWidth) / 2;
                const imageTop = (galleryImage.height - galleryImage.displayHeight) / 2;
                const sourceX = Math.max(0, Math.min(sourceSize.width,
                    (imagePoint.x - imageLeft) * sourceSize.width / galleryImage.displayWidth));
                const sourceY = Math.max(0, Math.min(sourceSize.height,
                    (imagePoint.y - imageTop) * sourceSize.height / galleryImage.displayHeight));
                const oldScale = galleryImage.displayWidth / sourceSize.width;
                const newScale = Math.max(0.02, Math.min(32.0, oldScale * factor));
                actualPixels = true;
                manualZoom = newScale;
                Qt.callLater(function () {
                    galleryFlick.contentX = Math.max(0, Math.min(galleryFlick.contentWidth - galleryFlick.width,
                        galleryImage.x + sourceX * newScale - centerX));
                    galleryFlick.contentY = Math.max(0, Math.min(galleryFlick.contentHeight - galleryFlick.height,
                        galleryImage.y + sourceY * newScale - centerY));
                    refreshPixelProbe();
                });
            }

            function updatePixelProbe(viewportX, viewportY) {
                if (!root.controller.galleryImageReady || galleryImage.displayWidth <= 0 ||
                        galleryImage.displayHeight <= 0 ||
                        (useFullResolutionTexture && galleryImage.status !== Image.Ready)) {
                    pixelProbeText = qsTr("Loading pixel data…")
                    return
                }
                const point = galleryFlick.mapToItem(galleryImage, viewportX, viewportY)
                const left = (galleryImage.width - galleryImage.displayWidth) / 2
                const top = (galleryImage.height - galleryImage.displayHeight) / 2
                const sourceSize = root.controller.galleryImageSize
                const px = Math.floor((point.x - left) * sourceSize.width /
                                      galleryImage.displayWidth)
                const py = Math.floor((point.y - top) * sourceSize.height /
                                      galleryImage.displayHeight)
                const value = root.controller.probeGalleryPixel(px, py)
                pixelProbeText = value.length > 0 ? value : qsTr("Outside image")
            }
            function refreshPixelProbe() {
                if (!galleryProbeArea.containsMouse)
                    return
                const point = galleryProbeArea.mapToItem(galleryFlick,
                                                         galleryProbeArea.mouseX,
                                                         galleryProbeArea.mouseY)
                updatePixelProbe(point.x, point.y)
            }
            function showPreview(path, previewUrl, fileName, technicalLabel, directory) {
                if (directory)
                    return;
                currentPreviewPath = path;
                currentPreviewUrl = previewUrl;
                currentPreviewName = fileName;
                currentPreviewTechnicalLabel = technicalLabel;
                pixelProbeText = "";
                actualPixels = false;
                manualZoom = 1.0;
                if (visible) root.controller.setGalleryPath(path);
            }
            function resetPreview() {
                root.closeGalleryItemMenu()
                currentPreviewPath = "";
                currentPreviewUrl = "";
                currentPreviewName = "";
                currentPreviewTechnicalLabel = "";
                root.galleryContextPath = "";
                root.galleryContextIsDirectory = false;
                pixelProbeText = "";
                actualPixels = false;
                manualZoom = 1.0;
                root.controller.setGalleryPath("");
            }
            function showImageMenu(x, y) {
                root.openGalleryItemMenu(x, y)
            }
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: galleryPaneHeader.bottom
            anchors.bottom: parent.bottom

            // Slim metadata & live pixel probe readout strip above the optical canvas
            Rectangle {
                id: galleryInfoRail
                objectName: "galleryInfoRail"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 30
                color: Theme.subtleSurface

                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.right: galleryPixelProbeLabel.visible ? galleryPixelProbeLabel.left : galleryCounterPill.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 10

                    Text {
                        id: galleryFileNameText
                        objectName: "galleryFileNameText"
                        visible: galleryWorkspace.currentPreviewName.length > 0
                        width: Math.min(implicitWidth, Math.max(80, parent.width * 0.42))
                        anchors.verticalCenter: parent.verticalCenter
                        text: galleryWorkspace.currentPreviewName
                        elide: Text.ElideMiddle
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Theme.emphasisFontWeight
                    }

                    Text {
                        objectName: "galleryInfoText"
                        width: Math.max(0, parent.width - (galleryFileNameText.visible ? galleryFileNameText.width + 10 : 0))
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.controller.galleryInfoText.length > 0
                              ? root.controller.galleryInfoText
                              : galleryWorkspace.currentPreviewPath.length > 0 ? qsTr("Loading image information…")
                                                                               : qsTr("No image selected")
                        elide: Text.ElideRight
                        color: Theme.mutedInk
                        font.family: Theme.monoFont
                        font.pixelSize: Theme.metadataFontSize
                    }
                }
                Text {
                    id: galleryPixelProbeLabel
                    objectName: "galleryPixelProbeLabel"
                    visible: galleryWorkspace.pixelProbeText.length > 0
                    anchors.right: galleryCounterPill.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? Math.min(240, implicitWidth) : 0
                    text: galleryWorkspace.pixelProbeText
                    elide: Text.ElideRight
                    color: Theme.accent
                    font.family: Theme.monoFont
                    font.pixelSize: Theme.metadataFontSize
                }
                Rectangle {
                    id: galleryCounterPill
                    visible: galleryStrip.count > 0
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? galleryCounterText.implicitWidth + 12 : 0
                    height: 18
                    radius: 9
                    color: Theme.softHover
                    Text {
                        id: galleryCounterText
                        anchors.centerIn: parent
                        text: (Math.max(0, galleryStrip.currentIndex) + 1) + " / " + galleryStrip.count
                        color: Theme.mutedInk
                        font.family: Theme.monoFont
                        font.pixelSize: 10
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

            // Full-width optical image stage
            Rectangle {
                id: galleryImageWell
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: galleryInfoRail.bottom
                anchors.bottom: galleryStripPanel.top
                color: Theme.canvasBackground
                clip: true

                Image {
                    anchors.fill: parent
                    visible: Theme.canvasBackgroundMode === "dark"
                             && galleryWorkspace.visible
                             && galleryWorkspace.currentPreviewUrl.toString().length > 0
                    source: visible ? galleryWorkspace.currentPreviewUrl.toString() + "&purpose=gallery-thumbnail" : ""
                    sourceSize: Qt.size(24, 24)
                    asynchronous: true
                    cache: true
                    fillMode: Image.PreserveAspectCrop
                    smooth: true
                    opacity: status === Image.Ready ? (Theme.darkMode ? 0.12 : 0.08) : 0.0
                    Behavior on opacity { NumberAnimation { duration: Theme.motionSlow; easing.type: Easing.OutCubic } }
                }

                Flickable {
                    id: galleryFlick
                    anchors.fill: parent
                    clip: true
                    interactive: root.contentInteractionEnabled
                    boundsBehavior: Flickable.StopAtBounds
                    onInteractiveChanged: {
                        if (!interactive)
                            cancelFlick()
                    }
                    onContentXChanged: galleryWorkspace.refreshPixelProbe()
                    onContentYChanged: galleryWorkspace.refreshPixelProbe()
                    contentWidth: galleryWorkspace.actualPixels
                                  ? Math.max(width, galleryImage.width + 36) : width
                    contentHeight: galleryWorkspace.actualPixels
                                   ? Math.max(height, galleryImage.height + 36) : height

                    Image {
                        objectName: "galleryThumbnailPlaceholder"
                        x: galleryImage.x
                        y: galleryImage.y
                        width: galleryImage.width
                        height: galleryImage.height
                        visible: !galleryRasterViewport.visible && galleryImage.status !== Image.Ready && !galleryWorkspace.actualPixels
                        source: galleryWorkspace.visible && galleryWorkspace.currentPreviewUrl.toString().length > 0
                                ? galleryWorkspace.currentPreviewUrl.toString() + "&purpose=gallery-thumbnail" : ""
                        sourceSize: Qt.size(320, 240)
                        asynchronous: true
                        cache: true
                        fillMode: Image.PreserveAspectFit
                        smooth: root.smoothDisplay
                    }

                    Image {
                        id: galleryImage
                        objectName: "galleryImage"
                        visible: !galleryRasterViewport.visible
                        readonly property bool directPreview: root.controller.galleryHasRasterPreview
                        readonly property real displayWidth: directPreview ? width : paintedWidth
                        readonly property real displayHeight: directPreview ? height : paintedHeight
                        readonly property bool fitPresentation: !galleryWorkspace.actualPixels &&
                            (directPreview || root.controller.galleryHasPresentationSize)
                        readonly property real availableWidth: Math.max(1, galleryFlick.width - 36)
                        readonly property real availableHeight: Math.max(1, galleryFlick.height - 36)
                        readonly property real fitScale: fitPresentation
                            ? Math.min(availableWidth / root.controller.galleryImageSize.width,
                                       availableHeight / root.controller.galleryImageSize.height) : 1
                        x: galleryWorkspace.actualPixels || fitPresentation
                           ? Math.max(18, (galleryFlick.width - width) / 2) : 18
                        y: galleryWorkspace.actualPixels || fitPresentation
                           ? Math.max(18, (galleryFlick.height - height) / 2) : 18
                        width: galleryWorkspace.actualPixels && root.controller.galleryImageSize.width > 0
                               ? root.controller.galleryImageSize.width * galleryWorkspace.manualZoom
                               : fitPresentation ? root.controller.galleryImageSize.width * fitScale : availableWidth
                        height: galleryWorkspace.actualPixels && root.controller.galleryImageSize.height > 0
                                ? root.controller.galleryImageSize.height * galleryWorkspace.manualZoom
                                : fitPresentation ? root.controller.galleryImageSize.height * fitScale : availableHeight
                        source: !directPreview && galleryWorkspace.visible && galleryWorkspace.currentPreviewUrl.toString().length > 0
                                ? galleryWorkspace.currentPreviewUrl.toString() +
                                  (galleryWorkspace.useFullResolutionTexture
                                   ? "&purpose=gallery-full" : "&purpose=gallery")
                                : ""
                        sourceSize: Qt.size(2048, 2048)
                        asynchronous: true
                        cache: true
                        property string readyPath: ""
                        retainWhileLoading: readyPath === galleryWorkspace.currentPreviewPath
                        smooth: root.smoothDisplay
                        mipmap: root.smoothDisplay
                        fillMode: galleryWorkspace.actualPixels || fitPresentation
                                  ? Image.Stretch : Image.PreserveAspectFit
                        onStatusChanged: {
                            if (status === Image.Ready) readyPath = galleryWorkspace.currentPreviewPath
                            if (status === Image.Ready && galleryProbeArea.containsMouse)
                                galleryWorkspace.refreshPixelProbe()
                        }
                    }

                    PngViewport {
                        id: galleryRasterViewport
                        objectName: "galleryRasterViewport"
                        visible: galleryImage.directPreview || (galleryWorkspace.actualPixels && root.controller.galleryHasRaster)
                        preview: root.controller.galleryRasterPreview
                        x: galleryFlick.contentX
                        y: galleryFlick.contentY
                        width: galleryFlick.width
                        height: galleryFlick.height
                        raster: root.controller.galleryRaster
                        imageRect: Qt.rect(galleryImage.x - x, galleryImage.y - y,
                                           galleryImage.width, galleryImage.height)
                        smooth: root.smoothDisplay
                    }

                    MouseArea {
                        id: galleryProbeArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: (galleryFlick.contentWidth > galleryFlick.width
                                      || galleryFlick.contentHeight > galleryFlick.height)
                                     ? (galleryFlick.dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
                                     : Qt.ArrowCursor
                        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
                        preventStealing: false
                        onPositionChanged: function (mouse) {
                            const point = mapToItem(galleryFlick, mouse.x, mouse.y)
                            galleryWorkspace.updatePixelProbe(point.x, point.y)
                        }
                        onExited: {
                            root.controller.probeGalleryPixel(-1, -1)
                            galleryWorkspace.pixelProbeText = ""
                        }
                        onWheel: function (wheel) {
                            if (!root.controller.galleryImageReady)
                                return;
                            const sourceSize = root.controller.galleryImageSize;
                            if (sourceSize.width <= 0 || sourceSize.height <= 0 ||
                                    galleryImage.displayWidth <= 0 || galleryImage.displayHeight <= 0)
                                return;
                            const imagePoint = mapToItem(galleryImage, wheel.x, wheel.y);
                            const imageLeft = (galleryImage.width - galleryImage.displayWidth) / 2;
                            const imageTop = (galleryImage.height - galleryImage.displayHeight) / 2;
                            const sourceX = Math.max(0, Math.min(sourceSize.width,
                                (imagePoint.x - imageLeft) * sourceSize.width / galleryImage.displayWidth));
                            const sourceY = Math.max(0, Math.min(sourceSize.height,
                                (imagePoint.y - imageTop) * sourceSize.height / galleryImage.displayHeight));
                            const oldScale = galleryImage.displayWidth / sourceSize.width;
                            const factor = Math.pow(1.2, wheel.angleDelta.y / 120.0);
                            const newScale = Math.max(0.02, Math.min(32.0, oldScale * factor));
                            const viewportPoint = mapToItem(galleryFlick, wheel.x, wheel.y);
                            galleryWorkspace.actualPixels = true;
                            galleryWorkspace.manualZoom = newScale;
                            Qt.callLater(function () {
                                galleryFlick.contentX = Math.max(0, Math.min(galleryFlick.contentWidth - galleryFlick.width,
                                    galleryImage.x + sourceX * newScale - viewportPoint.x));
                                galleryFlick.contentY = Math.max(0, Math.min(galleryFlick.contentHeight - galleryFlick.height,
                                    galleryImage.y + sourceY * newScale - viewportPoint.y));
                                galleryWorkspace.updatePixelProbe(viewportPoint.x, viewportPoint.y)
                            });
                            wheel.accepted = true;
                        }
                        onClicked: function (mouse) {
                            if (mouse.button === Qt.BackButton) {
                                root.controller.navigateBack();
                                return;
                            }
                            if (mouse.button === Qt.ForwardButton) {
                                root.controller.navigateForward();
                                return;
                            }
                            if (mouse.button === Qt.RightButton && galleryWorkspace.currentPreviewPath.length > 0) {
                                if (root.controller.selectedPaths.indexOf(galleryWorkspace.currentPreviewPath) < 0)
                                    root.controller.selectPath(galleryWorkspace.currentPreviewPath);
                                root.galleryContextPath = galleryWorkspace.currentPreviewPath;
                                root.galleryContextIsDirectory = false;
                                const point = mapToItem(root, mouse.x, mouse.y);
                                galleryWorkspace.showImageMenu(point.x, point.y);
                            } else if (mouse.button === Qt.RightButton) {
                                const blankPoint = mapToItem(root, mouse.x, mouse.y);
                                root.openWorkspaceContextMenu(blankPoint.x, blankPoint.y);
                            } else if (galleryWorkspace.currentPreviewPath.length > 0) {
                                galleryStrip.keyboardNavigating = false;
                                galleryStrip.forceActiveFocus(Qt.MouseFocusReason);
                                root.controller.selectPath(galleryWorkspace.currentPreviewPath);
                            }
                        }
                        onDoubleClicked: {
                            if (galleryWorkspace.currentPreviewPath.length > 0)
                                root.controller.activatePath(galleryWorkspace.currentPreviewPath);
                        }
                    }
                }

                Column {
                    objectName: "galleryEmptyState"
                    z: 10
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 360)
                    visible: galleryStrip.count === 0
                    spacing: 12

                    Text {
                        width: parent.width
                        readonly property bool formatFiltered: (root.controller.formatFilter || "all") !== "all"
                        text: root.controller.scanning
                              ? qsTranslate("BrowserPane", "Scanning folder…")
                              : root.controller.filterText.length > 0
                                ? qsTranslate("BrowserPane", "No files match “%1”").arg(root.controller.filterText)
                                : formatFiltered
                                  ? qsTranslate("BrowserPane", "No matching images for this format filter")
                                  : qsTranslate("BrowserPane", "No supported images in this folder\nChoose another folder or drop images here")
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: Theme.inspectionMutedText
                        font.family: Theme.uiFont
                        font.pixelSize: 13
                        lineHeight: 1.45
                    }
                    AppIconButton {
                        anchors.horizontalCenter: parent.horizontalCenter
                        forceDark: true
                        visible: !root.controller.scanning &&
                                 (root.controller.filterText.length > 0 || (root.controller.formatFilter || "all") !== "all")
                        text: root.controller.filterText.length > 0
                              ? qsTranslate("BrowserPane", "Clear search")
                              : qsTranslate("BrowserPane", "Show all formats")
                        onClicked: {
                            root.controller.setFilterText("")
                            if (root.controller.setFormatFilter !== undefined)
                                root.controller.setFormatFilter("all")
                        }
                    }
                    SettingsButton {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: !root.controller.scanning &&
                                 root.controller.filterText.length === 0 && (root.controller.formatFilter || "all") === "all"
                        text: qsTranslate("BrowserPane", "Open folder…")
                        onClicked: root.controller.chooseDirectory()
                    }
                }

                // Dark translucent floating zoom & fullscreen HUD pill over the optical stage
                Rectangle {
                    id: galleryFloatingHud
                    visible: galleryWorkspace.currentPreviewPath.length > 0
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 12
                    width: galleryControls.implicitWidth + 12
                    height: 32
                    radius: 16
                    color: Theme.inspectionOverlay
                    border.width: 1
                    border.color: Theme.inspectionOverlayBorder
                    z: 20

                    Row {
                        id: galleryControls
                        anchors.centerIn: parent
                        spacing: 2

                        AppIconButton {
                            objectName: "galleryZoomOutButton"
                            controlSize: 26
                            renderedIconSize: 15
                            forceDark: true
                            iconSource: "image://icons/dark/zoom-out.svg"
                            toolTipText: qsTr("Zoom out")
                            enabled: galleryWorkspace.currentPreviewPath.length > 0 && root.controller.galleryImageReady
                            onClicked: galleryWorkspace.zoomBy(1.0 / 1.25)
                        }
                        Text {
                            id: galleryZoomLabel
                            anchors.verticalCenter: parent.verticalCenter
                            width: 48
                            horizontalAlignment: Text.AlignHCenter
                            text: {
                                if (!root.controller.galleryImageReady || root.controller.galleryImageSize.width <= 0)
                                    return "—";
                                if (galleryWorkspace.actualPixels)
                                    return Math.round(galleryWorkspace.manualZoom * 100) + "%";
                                const scale = Math.min(galleryImage.displayWidth / root.controller.galleryImageSize.width,
                                                       galleryImage.displayHeight / root.controller.galleryImageSize.height);
                                return Math.round(scale * 100) + "%";
                            }
                            color: Theme.inspectionText
                            font.family: Theme.monoFont
                            font.pixelSize: 11
                        }
                        AppIconButton {
                            objectName: "galleryZoomInButton"
                            controlSize: 26
                            renderedIconSize: 15
                            forceDark: true
                            iconSource: "image://icons/dark/zoom-in.svg"
                            toolTipText: qsTr("Zoom in")
                            enabled: galleryWorkspace.currentPreviewPath.length > 0 && root.controller.galleryImageReady
                            onClicked: galleryWorkspace.zoomBy(1.25)
                        }
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 1
                            height: 14
                            color: Theme.inspectionOverlayBorder
                        }
                        AppIconButton {
                            id: actualPixelsButton
                            objectName: "galleryActualPixelsButton"
                            controlSize: 26
                            renderedIconSize: 15
                            forceDark: true
                            iconSource: "image://icons/dark/actual-size.svg"
                            toolTipText: qsTr("100% (1:1)")
                            enabled: galleryWorkspace.currentPreviewPath.length > 0
                            toggleSemantic: true
                            activeState: galleryWorkspace.actualPixels &&
                                         Math.abs(galleryWorkspace.manualZoom - 1.0) < 0.001
                            shortcutText: "1"
                            onClicked: galleryWorkspace.showActualPixels()
                        }
                        AppIconButton {
                            id: fitButton
                            objectName: "galleryFitButton"
                            controlSize: 26
                            renderedIconSize: 15
                            forceDark: true
                            iconSource: "image://icons/dark/fit.svg"
                            toolTipText: qsTr("Fit to window")
                            enabled: galleryWorkspace.currentPreviewPath.length > 0
                            toggleSemantic: true
                            activeState: !galleryWorkspace.actualPixels
                            shortcutText: "F"
                            onClicked: galleryWorkspace.fitImage()
                        }
                        AppIconButton {
                            id: fullScreenButton
                            objectName: "galleryFullScreenButton"
                            controlSize: 26
                            renderedIconSize: 15
                            forceDark: true
                            iconSource: "image://icons/dark/fullscreen.svg"
                            toolTipText: qsTr("Open full screen")
                            enabled: galleryWorkspace.currentPreviewPath.length > 0
                            onClicked: root.controller.activatePath(galleryWorkspace.currentPreviewPath)
                        }
                    }
                }
            }

            // Bottom horizontal contact filmstrip (Linear / Lightroom filmstrip ergonomics)
            Rectangle {
                id: galleryStripPanel
                objectName: "galleryStripPanel"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 102
                color: Theme.subtleSurface

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: Theme.borderSubtle
                }

                GridView {
                    id: galleryStrip
                    acceptedButtons: Qt.NoButton
                    objectName: "galleryStrip"
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    clip: true
                    flow: GridView.FlowTopToBottom
                    flickableDirection: Flickable.HorizontalFlick
                    function isBlankAt(x, y) {
                        const item = itemAt(x + contentX, y + contentY);
                        if (!item) return true;
                        const localX = x + contentX - item.x;
                        const localY = y + contentY - item.y;
                        return localX < 3 || localX >= item.width - 3 || localY < 3 || localY >= item.height - 3;
                    }
                    model: root.displayMode === 2 && root.workspaceController.paneCount === 1
                           ? root.controller.thumbnails : null
                    currentIndex: 0
                    cellWidth: 108
                    cellHeight: Math.max(72, height)
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: root.contentInteractionEnabled
                    reuseItems: true
                    keyNavigationEnabled: true
                    activeFocusOnTab: true
                    property bool keyboardNavigating: false
                    property bool keyboardSelectPending: false
                    property bool keyboardExtendSelection: false
                    property bool keyboardKeepSelection: false
                    function applyPendingKeyboardSelection() {
                        if (!keyboardSelectPending || !currentItem)
                            return
                        const keepOnly = keyboardKeepSelection
                        const extend = keyboardExtendSelection
                        keyboardSelectPending = false
                        keyboardExtendSelection = false
                        keyboardKeepSelection = false
                        positionViewAtIndex(currentIndex, GridView.Contain)
                        galleryWorkspace.showPreview(currentItem.path,
                                                     currentItem.thumbnailUrl,
                                                     currentItem.fileName,
                                                     currentItem.technicalLabel,
                                                     currentItem.isDirectory)
                        if (!keepOnly)
                            root.controller.selectPath(currentItem.path, extend, false)
                    }
                    function syncSelectionToCurrent() {
                        if (!galleryWorkspace.visible || !root.controller)
                            return;
                        const selected = root.controller.selectedPaths;
                        let index = -1;
                        let targetPath = "";
                        if (selected && selected.length > 0) {
                            targetPath = String(selected[0]);
                            index = root.controller.thumbnailIndexForPath(targetPath);
                        }
                        if (index < 0 && count > 0)
                            index = 0;
                        if (index >= 0) {
                            keyboardNavigating = false;
                            currentIndex = index;
                            positionViewAtIndex(index, GridView.Contain);
                            const item = itemAtIndex(index) || currentItem;
                            if (item && !item.isDirectory) {
                                if (galleryWorkspace.currentPreviewPath !== item.path) {
                                    galleryWorkspace.showPreview(item.path,
                                                                 item.thumbnailUrl,
                                                                 item.fileName,
                                                                 item.technicalLabel,
                                                                 item.isDirectory);
                                }
                            } else if (targetPath.length > 0 && galleryWorkspace.currentPreviewPath !== targetPath) {
                                galleryWorkspace.showPreview(
                                    targetPath,
                                    "image://thumbnail/" + encodeURIComponent(targetPath) + "?v=0",
                                    "", "", false);
                            }
                        }
                    }
                    onCountChanged: {
                        if (!galleryWorkspace.visible)
                            return
                        if (count === 0) {
                            galleryWorkspace.resetPreview()
                        } else if (galleryWorkspace.currentPreviewPath.length === 0) {
                            Qt.callLater(syncSelectionToCurrent)
                        }
                    }
                    onActiveFocusChanged: {
                        if (!activeFocus) {
                            keyboardNavigating = false
                            keyboardSelectPending = false
                        }
                    }
                    onCurrentItemChanged: {
                        if (keyboardSelectPending) {
                            applyPendingKeyboardSelection()
                        } else if (keyboardNavigating && currentItem) {
                            positionViewAtIndex(currentIndex, GridView.Contain)
                            galleryWorkspace.showPreview(currentItem.path,
                                                         currentItem.thumbnailUrl,
                                                         currentItem.fileName,
                                                         currentItem.technicalLabel,
                                                         currentItem.isDirectory)
                            if (!keyboardKeepSelection)
                                root.controller.selectPath(currentItem.path, false, false)
                        }
                    }
                    Keys.onPressed: function (event) {
                        if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].indexOf(event.key) >= 0) {
                            keyboardNavigating = true
                            const keepOnly = Boolean((event.modifiers & Qt.ControlModifier)
                                                     || (event.modifiers & Qt.MetaModifier))
                            const extend = Boolean(event.modifiers & Qt.ShiftModifier) && !keepOnly
                            keyboardKeepSelection = keepOnly
                            keyboardExtendSelection = extend
                            keyboardSelectPending = true
                            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                                if (count > 0) {
                                    currentIndex = event.key === Qt.Key_Home ? 0 : count - 1
                                    positionViewAtIndex(currentIndex, GridView.Contain)
                                    applyPendingKeyboardSelection()
                                }
                                keyboardSelectPending = false
                                event.accepted = true
                                return
                            }
                            Qt.callLater(function() { galleryStrip.keyboardSelectPending = false })
                            event.accepted = false
                        } else if ((event.key === Qt.Key_Space || (!root.macOS &&
                                    (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))) && currentItem) {
                            keyboardNavigating = true;
                            galleryWorkspace.showPreview(currentItem.path,
                                                         currentItem.thumbnailUrl,
                                                         currentItem.fileName,
                                                         currentItem.technicalLabel,
                                                         currentItem.isDirectory);
                            root.controller.selectPath(currentItem.path, false, event.key === Qt.Key_Space);
                            if (event.key !== Qt.Key_Space)
                                root.controller.activatePath(currentItem.path);
                            event.accepted = true;
                        }
                    }
                    onInteractiveChanged: {
                        if (!interactive)
                            cancelFlick()
                    }

                    cacheBuffer: Math.max(0, width)
                    ThumbnailViewport { view: galleryStrip; controller: root.controller }

                    WheelHandler {
                        id: filmstripWheel
                        enabled: root.contentInteractionEnabled
                        onWheel: function(wheel) {
                            const delta = Math.abs(wheel.angleDelta.x) > Math.abs(wheel.angleDelta.y)
                                          ? wheel.angleDelta.x : wheel.angleDelta.y
                            if (delta === 0) return
                            const maxX = Math.max(0, galleryStrip.contentWidth - galleryStrip.width)
                            galleryStrip.contentX = Math.max(0, Math.min(maxX, galleryStrip.contentX - delta * 0.75))
                            wheel.accepted = true
                        }
                    }

                    delegate: Item {
                        property bool thumbnailDemand: false
                        id: galleryDelegate
                        objectName: "galleryDelegate-" + galleryDelegate.index
                        required property int index
                        required property string path
                        required property string fileName
                        required property string technicalLabel
                        required property url thumbnailUrl
                        required property bool isDirectory
                        required property bool isSelected
                        required property int selectionOrdinal
                        required property bool panoramaCandidate

                        readonly property bool isActivePreview: galleryWorkspace.currentPreviewPath === path
                        readonly property int compareOrdinal:
                            root.workspaceController && root.workspaceController.workspaceSelectionCount > 1
                            ? selectionOrdinal : 0

                        property url previewUrl: thumbnailUrl

                        onTechnicalLabelChanged: {
                            if (galleryWorkspace.currentPreviewPath === galleryDelegate.path)
                                galleryWorkspace.currentPreviewTechnicalLabel = technicalLabel;
                        }
                        onThumbnailUrlChanged: {
                            if (galleryWorkspace.currentPreviewPath === galleryDelegate.path)
                                galleryWorkspace.currentPreviewUrl = thumbnailUrl;
                        }

                        Component.onCompleted: {
                            if (galleryWorkspace.visible && galleryDelegate.isSelected &&
                                    root.controller.selectionCount === 1 &&
                                    galleryWorkspace.currentPreviewPath !== galleryDelegate.path) {
                                galleryStrip.currentIndex = galleryDelegate.index;
                                galleryWorkspace.showPreview(galleryDelegate.path, galleryDelegate.thumbnailUrl,
                                                             galleryDelegate.fileName,
                                                             galleryDelegate.technicalLabel,
                                                             galleryDelegate.isDirectory);
                            } else if (galleryWorkspace.visible && galleryDelegate.index === 0 &&
                                       root.controller.selectionCount === 0 &&
                                       galleryWorkspace.currentPreviewPath.length === 0) {
                                galleryWorkspace.showPreview(galleryDelegate.path, galleryDelegate.thumbnailUrl,
                                                             galleryDelegate.fileName,
                                                             galleryDelegate.technicalLabel,
                                                             galleryDelegate.isDirectory);
                            }
                        }

                        width: galleryStrip.cellWidth
                        height: galleryStrip.cellHeight

                        Rectangle {
                            id: galleryCard
                            objectName: "galleryCard-" + galleryDelegate.index
                            anchors.fill: parent
                            anchors.leftMargin: 3
                            anchors.rightMargin: 3
                            anchors.topMargin: 1
                            anchors.bottomMargin: 1
                            radius: 6
                            color: galleryDelegate.isSelected || galleryDelegate.isActivePreview
                                   ? Theme.fileSelectionSurface
                                   : galleryMouse.containsMouse ? Theme.softHover : "transparent"
                            border.color: galleryDelegate.isActivePreview
                                          ? Theme.accent
                                          : galleryStrip.activeFocus && galleryDelegate.GridView.isCurrentItem
                                            ? Theme.keyboardFocus
                                            : galleryDelegate.isSelected ? Theme.fileSelectionBorder : "transparent"
                            border.width: galleryDelegate.isActivePreview ? 2 : 1
                            FileToolTip {
                                objectName: "galleryFileToolTip"
                                parent: galleryCard
                                path: galleryDelegate.path
                                fileName: galleryDelegate.fileName
                                technicalLabel: galleryDelegate.technicalLabel
                                directory: galleryDelegate.isDirectory
                                visible: galleryMouse.containsMouse && !galleryDragHandler.active && galleryDelegate.path.length > 0
                            }
                            Rectangle {
                                id: filmThumbWell
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 4
                                height: Math.max(44, parent.height - 24)
                                visible: !galleryDelegate.isDirectory
                                radius: 4
                                color: Theme.thumbnailWell
                                clip: true

                                Image {
                                    objectName: "galleryStripPreview-" + galleryDelegate.index
                                    id: galleryPreview
                                    anchors.fill: parent
                                    readonly property bool cropToFill: !root.settingsController || root.settingsController.thumbnailPresentation !== "fit"
                                    source: galleryDelegate.thumbnailDemand && !galleryDelegate.isDirectory
                                            ? galleryDelegate.thumbnailUrl.toString() + "&shape=strip"
                                              + (cropToFill ? "-fill" : "") : ""
                                    visible: !galleryDelegate.isDirectory
                                    sourceSize: Qt.size(220, 160)
                                    asynchronous: true
                                    cache: true
                                    fillMode: cropToFill ? Image.PreserveAspectCrop : Image.PreserveAspectFit
                                    smooth: root.smoothDisplay
                                    mipmap: root.smoothDisplay
                                }
                                PanoramaBadge {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.margins: 3
                                    visible: galleryDelegate.panoramaCandidate
                                }
                                Rectangle {
                                    visible: galleryDelegate.compareOrdinal > 0
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 3
                                    width: 18
                                    height: 16
                                    radius: 8
                                    color: galleryDelegate.compareOrdinal === 2 ? Theme.paneSecondaryAccent : Theme.primaryButton
                                    Text {
                                        anchors.centerIn: parent
                                        text: "#" + galleryDelegate.compareOrdinal
                                        color: galleryDelegate.compareOrdinal === 2 ? Theme.paneSecondaryOnAccent : Theme.primaryButtonText
                                        font.family: Theme.monoFont
                                        font.pixelSize: 9
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                            Image {
                                objectName: "galleryFolderIcon-" + galleryDelegate.index
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.top: parent.top
                                anchors.topMargin: 10
                                width: 42
                                height: 42
                                source: galleryDelegate.isDirectory ? galleryDelegate.thumbnailUrl : ""
                                visible: galleryDelegate.isDirectory
                                sourceSize: Qt.size(128, 128)
                                asynchronous: true
                                cache: true
                                fillMode: Image.PreserveAspectFit
                                smooth: true
                                mipmap: true
                            }
                            Text {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                anchors.leftMargin: 5
                                anchors.rightMargin: 5
                                anchors.bottomMargin: 3
                                readonly property string renamePath: galleryDelegate.path
                                text: galleryDelegate.fileName
                                elide: Text.ElideMiddle
                                horizontalAlignment: Text.AlignHCenter
                                color: galleryDelegate.isActivePreview ? Theme.accent : Theme.mutedInk
                                font.family: Theme.uiFont
                                font.pixelSize: 11
                                font.weight: galleryDelegate.isActivePreview ? Theme.emphasisFontWeight : Font.Normal
                            }
                            MouseArea {
                                id: galleryMouse
                                objectName: "galleryMouse-" + galleryDelegate.index
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
                                onClicked: function (mouse) {
                                    if (mouse.button === Qt.BackButton) {
                                        root.controller.navigateBack();
                                        return;
                                    }
                                    if (mouse.button === Qt.ForwardButton) {
                                        root.controller.navigateForward();
                                        return;
                                    }
                                    galleryStrip.keyboardNavigating = false;
                                    galleryStrip.forceActiveFocus(Qt.MouseFocusReason);
                                    galleryStrip.currentIndex = galleryDelegate.index;
                                    galleryWorkspace.showPreview(galleryDelegate.path,
                                                                 galleryDelegate.thumbnailUrl,
                                                                 galleryDelegate.fileName,
                                                                 galleryDelegate.technicalLabel,
                                                                 galleryDelegate.isDirectory);
                                    if (mouse.button === Qt.RightButton) {
                                        if (!galleryDelegate.isSelected)
                                            root.controller.selectPath(galleryDelegate.path);
                                        root.galleryContextPath = galleryDelegate.path;
                                        root.galleryContextIsDirectory = galleryDelegate.isDirectory;
                                        const point = mapToItem(root, mouse.x, mouse.y);
                                        galleryWorkspace.showImageMenu(point.x, point.y);
                                        return;
                                    }
                                    const toggle = (mouse.modifiers & Qt.ControlModifier) || (mouse.modifiers & Qt.MetaModifier);
                                    const extend = (mouse.modifiers & Qt.ShiftModifier);
                                    root.controller.selectPath(galleryDelegate.path, extend, toggle);
                                }
                                onDoubleClicked: root.controller.activatePath(galleryDelegate.path)
                            }
                            DragHandler {
                                id: galleryDragHandler
                                enabled: root.contentInteractionEnabled &&
                                         !(root.galleryItemContextMenu && root.galleryItemContextMenu.visible) &&
                                         !(root.workspaceMenu && root.workspaceMenu.visible)
                                acceptedButtons: Qt.LeftButton
                                target: null
                                onActiveChanged: {
                                    if (!active) return
                                    if (!galleryDelegate.isSelected)
                                        root.controller.selectPath(galleryDelegate.path);
                                    const edge = galleryDelegate.thumbnailDemand && !galleryDelegate.isDirectory ? 256 : 0
                                    root.controller.startFileDrag(galleryDelegate.path, Qt.size(edge, edge),
                                        Qt.point(galleryDelegate.width / 2, Math.min(galleryDelegate.height / 2, 40)))
                                }
                            }
                        }
                    }

                    ScrollBar.horizontal: ScrollBar {
                        policy: ScrollBar.AsNeeded
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: root.contentInteractionEnabled
                        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
                        onPressed: function(mouse) {
                            mouse.accepted = mouse.button === Qt.BackButton || mouse.button === Qt.ForwardButton ||
                                             galleryStrip.isBlankAt(mouse.x, mouse.y);
                        }
                        onClicked: function (mouse) {
                            if (mouse.button === Qt.BackButton) {
                                root.controller.navigateBack();
                                return;
                            }
                            if (mouse.button === Qt.ForwardButton) {
                                root.controller.navigateForward();
                                return;
                            }
                            if (!galleryStrip.isBlankAt(mouse.x, mouse.y)) return;
                            if (mouse.button === Qt.RightButton) {
                                const point = mapToItem(root, mouse.x, mouse.y);
                                root.openWorkspaceContextMenu(point.x, point.y);
                                return;
                            }
                            root.workspaceController.clearSelection();
                            galleryStrip.forceActiveFocus(Qt.MouseFocusReason);
                        }
                    }
                }
            }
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
                    compareShortcutText: root.configuredShortcutLabel("compare", "C")
                    iconPrefix: root.iconPrefix
                }
            }
        }
    }

    Component {
        id: singlePaneComponent
        WorkspaceBrowserPane {
            controller: root.paneController(0)
            workspaceController: root.workspaceController
            settingsController: root.settingsController
            paneIndex: 0
            iconPrefix: root.iconPrefix
            contentInteractionEnabled: root.contentInteractionEnabled
            onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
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
            handle: Rectangle {
                objectName: "horizontalPaneHandle"
                implicitWidth: 5
                color: "transparent"
                property bool handlePressed: SplitHandle.pressed
                property real pressCoordinate: 0
                property double lastClickAt: 0
                onHandlePressedChanged: {
                    if (handlePressed) { pressCoordinate = x; return }
                    if (Math.abs(x - pressCoordinate) > 1) { lastClickAt = 0; return }
                    const now = Date.now()
                    if (now - lastClickAt <= 500) { twoSplit.resetEqual(); lastClickAt = 0 }
                    else { lastClickAt = now }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: SplitHandle.pressed || SplitHandle.hovered ? 2 : 1
                    height: parent.height
                    color: SplitHandle.pressed || SplitHandle.hovered ? Theme.accent : Theme.borderSubtle
                }
            }
            WorkspaceBrowserPane {
                id: leftPane
                controller: root.paneController(0)
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                paneIndex: 0
                iconPrefix: root.iconPrefix
                contentInteractionEnabled: root.contentInteractionEnabled
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (twoSplit.width - 5) / 2
                onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
            }
            WorkspaceBrowserPane {
                id: rightPane
                controller: root.paneController(1)
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                paneIndex: 1
                iconPrefix: root.iconPrefix
                contentInteractionEnabled: root.contentInteractionEnabled
                SplitView.fillWidth: true
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (twoSplit.width - 5) / 2
                onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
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
            handle: Rectangle {
                objectName: "horizontalPaneHandle"
                implicitWidth: 5
                color: "transparent"
                property bool handlePressed: SplitHandle.pressed
                property real pressCoordinate: 0
                property double lastClickAt: 0
                onHandlePressedChanged: {
                    if (handlePressed) { pressCoordinate = x; return }
                    if (Math.abs(x - pressCoordinate) > 1) { lastClickAt = 0; return }
                    const now = Date.now()
                    if (now - lastClickAt <= 500) { threeSplit.resetEqual(); lastClickAt = 0 }
                    else { lastClickAt = now }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: SplitHandle.pressed || SplitHandle.hovered ? 2 : 1
                    height: parent.height
                    color: SplitHandle.pressed || SplitHandle.hovered ? Theme.accent : Theme.borderSubtle
                }
            }
            WorkspaceBrowserPane {
                id: paneA
                controller: root.paneController(0)
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                paneIndex: 0
                iconPrefix: root.iconPrefix
                contentInteractionEnabled: root.contentInteractionEnabled
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
                onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
            }
            WorkspaceBrowserPane {
                id: paneB
                controller: root.paneController(1)
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                paneIndex: 1
                iconPrefix: root.iconPrefix
                contentInteractionEnabled: root.contentInteractionEnabled
                SplitView.fillWidth: false
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
                onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
            }
            WorkspaceBrowserPane {
                id: paneC
                controller: root.paneController(2)
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                paneIndex: 2
                iconPrefix: root.iconPrefix
                contentInteractionEnabled: root.contentInteractionEnabled
                SplitView.fillWidth: true
                SplitView.minimumWidth: 190
                SplitView.preferredWidth: (threeSplit.width - 10) / 3
                onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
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
            handle: Rectangle {
                objectName: "verticalPaneHandle"
                implicitHeight: 5
                color: "transparent"
                property bool handlePressed: SplitHandle.pressed
                property real pressCoordinate: 0
                property double lastClickAt: 0
                onHandlePressedChanged: {
                    if (handlePressed) {
                        pressCoordinate = y
                        return
                    }
                    if (Math.abs(y - pressCoordinate) > 1) {
                        lastClickAt = 0
                        return
                    }
                    const now = Date.now()
                    if (now - lastClickAt <= 500) {
                        verticalSplit.resetEqual()
                        lastClickAt = 0
                    } else {
                        lastClickAt = now
                    }
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width
                    height: SplitHandle.pressed || SplitHandle.hovered ? 2 : 1
                    color: SplitHandle.pressed || SplitHandle.hovered ? Theme.accent : Theme.borderSubtle
                }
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
                handle: Rectangle {
                    objectName: "topRowPaneHandle"
                    implicitWidth: 5
                    color: "transparent"
                    property bool handlePressed: SplitHandle.pressed
                    property real pressCoordinate: 0
                    property double lastClickAt: 0
                    onHandlePressedChanged: {
                        if (handlePressed) {
                            pressCoordinate = x
                            return
                        }
                        if (Math.abs(x - pressCoordinate) > 1) {
                            lastClickAt = 0
                            return
                        }
                        const now = Date.now()
                        if (now - lastClickAt <= 500) {
                            topRow.resetEqual()
                            lastClickAt = 0
                        } else {
                            lastClickAt = now
                        }
                    }
                    Rectangle { anchors.centerIn: parent; width: SplitHandle.pressed || SplitHandle.hovered ? 2 : 1; height: parent.height; color: SplitHandle.pressed || SplitHandle.hovered ? Theme.accent : Theme.borderSubtle }
                }
                WorkspaceBrowserPane {
                    id: topLeft
                    controller: root.paneController(0)
                    workspaceController: root.workspaceController
                    settingsController: root.settingsController
                    paneIndex: 0
                    iconPrefix: root.iconPrefix
                    contentInteractionEnabled: root.contentInteractionEnabled
                    SplitView.fillWidth: false
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (topRow.width - 5) / 2
                    onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
                }
                WorkspaceBrowserPane {
                    id: topRight
                    controller: root.paneController(1)
                    workspaceController: root.workspaceController
                    settingsController: root.settingsController
                    paneIndex: 1
                    iconPrefix: root.iconPrefix
                    contentInteractionEnabled: root.contentInteractionEnabled
                    SplitView.fillWidth: true
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (topRow.width - 5) / 2
                    onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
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
                handle: Rectangle {
                    objectName: "bottomRowPaneHandle"
                    implicitWidth: 5
                    color: "transparent"
                    property bool handlePressed: SplitHandle.pressed
                    property real pressCoordinate: 0
                    property double lastClickAt: 0
                    onHandlePressedChanged: {
                        if (handlePressed) {
                            pressCoordinate = x
                            return
                        }
                        if (Math.abs(x - pressCoordinate) > 1) {
                            lastClickAt = 0
                            return
                        }
                        const now = Date.now()
                        if (now - lastClickAt <= 500) {
                            bottomRow.resetEqual()
                            lastClickAt = 0
                        } else {
                            lastClickAt = now
                        }
                    }
                    Rectangle { anchors.centerIn: parent; width: SplitHandle.pressed || SplitHandle.hovered ? 2 : 1; height: parent.height; color: SplitHandle.pressed || SplitHandle.hovered ? Theme.accent : Theme.borderSubtle }
                }
                WorkspaceBrowserPane {
                    id: bottomLeft
                    controller: root.paneController(2)
                    workspaceController: root.workspaceController
                    settingsController: root.settingsController
                    paneIndex: 2
                    iconPrefix: root.iconPrefix
                    contentInteractionEnabled: root.contentInteractionEnabled
                    SplitView.fillWidth: false
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (bottomRow.width - 5) / 2
                    onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
                }
                WorkspaceBrowserPane {
                    id: bottomRight
                    controller: root.paneController(3)
                    workspaceController: root.workspaceController
                    settingsController: root.settingsController
                    paneIndex: 3
                    iconPrefix: root.iconPrefix
                    contentInteractionEnabled: root.contentInteractionEnabled
                    SplitView.fillWidth: true
                    SplitView.minimumWidth: 190
                    SplitView.preferredWidth: (bottomRow.width - 5) / 2
                    onNewFolderRequested: root.openNewFolder(controller.currentDirectory)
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
        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            visible: workspaceDropArea.externalDragActive
            color: Theme.dropHighlightOverlay
            border.color: Theme.dropHighlightBorder
            border.width: 2
            radius: Theme.workspaceRadius - 2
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
        property QtObject targetController: null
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
        id: inspectorArea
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
