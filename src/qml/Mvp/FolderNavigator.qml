pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

// Minimalist Codex/Linear-style sidebar:
// - Top bar aligned with right-hand PaneHeader (collapse toggle only)
// - Compact quick-action stack (Open folder, Add split pane)
// - Collapsible "Projects" tree with strictly aligned icons, hover-reveal SVG
//   disclosure chevron, subtle active indicator, and clean '...' overflow menu
// - Grounded bottom footer for low-frequency global utilities (Settings + Theme)
Rectangle {
    id: root
    objectName: "folderNavigator"
    required property var controller
    required property var workspaceController
    property var settingsController: null
    property bool browsingEnabled: true
    property string iconPrefix: Theme.iconPrefix
    property real topBarOffset: 8
    property real topBarHeight: Theme.toolbarHeight
    property string openFolderShortcutText: PlatformInfo.shortcut("⌘O", "Ctrl+O")
    property string navigatorShortcutText: PlatformInfo.shortcut("⌥⌘S", "Ctrl+B")

    signal newFolderRequested(string path)
    signal renameFolderRequested(string path, string name)
    signal trashFolderRequested(string path)
    signal openFolderRequested()
    signal addPaneRequested()
    signal toggleSidebarRequested()
    signal settingsRequested(int section)
    signal aboutRequested()
    signal checkForUpdatesRequested()

    color: Theme.shellSurface
    clip: true

    readonly property bool macOS: PlatformInfo.isMacOS
    readonly property string currentPath: controller ? controller.currentDirectory : ""
    readonly property int paneCount: workspaceController && workspaceController.paneCount !== undefined
        ? workspaceController.paneCount : 1
    readonly property bool canAddPane: !workspaceController || workspaceController.canAddPane === undefined
        ? true : workspaceController.canAddPane
    readonly property var projectItems: workspaceController && workspaceController.projects !== undefined
        ? workspaceController.projects : []
    readonly property var openPaneDirs: workspaceController && workspaceController.paneDirectories !== undefined
        ? workspaceController.paneDirectories : []
    readonly property string lastRemovedName: workspaceController && workspaceController.lastRemovedProjectName !== undefined
        ? workspaceController.lastRemovedProjectName : ""

    property bool projectsCollapsed: false
    property var expandedPaths: ({})
    property var childrenCache: ({})
    property string menuOpenPath: ""
    property int treeRevision: 0

    property string contextName: ""
    property string contextPath: ""
    property bool contextIsRoot: false
    property bool contextPinned: false

    function normalizePath(path) {
        return PlatformInfo.canonicalPathKey(String(path || ""))
    }

    function pathsMatch(a, b) {
        return PlatformInfo.samePath(String(a || ""), String(b || ""))
    }

    function isPathInside(candidate, ancestor) {
        return PlatformInfo.isPathInside(String(candidate || ""), String(ancestor || ""))
    }

    function paneNumberForPath(path) {
        if (!openPaneDirs || openPaneDirs.length === 0) return 0
        for (let i = 0; i < openPaneDirs.length; ++i) {
            if (pathsMatch(openPaneDirs[i].path, path)) return i + 1
        }
        return 0
    }

    function isExpanded(path) {
        const rev = treeRevision
        return !!expandedPaths[normalizePath(path)]
    }

    function setExpanded(path, expand) {
        const key = normalizePath(path)
        if (key.length === 0) return
        const next = Object.assign({}, expandedPaths)
        if (expand) {
            next[key] = true
            if (workspaceController && workspaceController.loadProjectChildren !== undefined) {
                workspaceController.loadProjectChildren(path)
            }
        } else {
            delete next[key]
        }
        expandedPaths = next
        treeRevision += 1
    }

    function toggleExpanded(path) {
        setExpanded(path, !isExpanded(path))
    }

    function refreshNodeChildren(path) {
        if (workspaceController && workspaceController.loadProjectChildren !== undefined) {
            workspaceController.loadProjectChildren(path)
        }
    }

    function revealCurrentPathInProjects() {
        const cur = currentPath
        if (cur.length === 0 || !projectItems || projectItems.length === 0) return
        for (let i = 0; i < projectItems.length; ++i) {
            const proj = projectItems[i]
            if (!pathsMatch(cur, proj.path) && isPathInside(cur, proj.path)) {
                const next = Object.assign({}, expandedPaths)
                const parts = PlatformInfo.relativePathSegments(cur, proj.path)
                let walk = PlatformInfo.normalizePath(proj.path)
                const rootKey = normalizePath(walk)
                if (!next[rootKey]) {
                    next[rootKey] = true
                    refreshNodeChildren(walk)
                }
                for (let j = 0; j < parts.length - 1; ++j) {
                    walk = PlatformInfo.joinPath(walk, parts[j])
                    const wk = normalizePath(walk)
                    if (!next[wk]) {
                        next[wk] = true
                        refreshNodeChildren(walk)
                    }
                }
                expandedPaths = next
                treeRevision += 1
                break
            }
        }
    }

    function openFolder(path, inNewPane) {
        if (!path || path.length === 0) return
        if (inNewPane && workspaceController && workspaceController.openDirectoryInNewPane !== undefined) {
            workspaceController.openDirectoryInNewPane(path)
        } else if (controller) {
            if (controller.navigateToDirectory !== undefined)
                controller.navigateToDirectory(path)
            else
                controller.openDirectory(path)
        }
    }

    readonly property var flattenedNodes: {
        const rev = treeRevision
        const roots = projectItems || []
        const result = []

        function appendChildren(parentPath, depth) {
            if (depth > 8) return
            const key = normalizePath(parentPath)
            const kids = childrenCache[key] || []
            for (let i = 0; i < kids.length; ++i) {
                const kid = kids[i]
                const kKey = normalizePath(kid.path)
                const exp = !!expandedPaths[kKey]
                const cachedKids = childrenCache[kKey]
                const hasKids = exp && cachedKids !== undefined ? cachedKids.length > 0 : !!kid.hasChildren
                result.push({
                    path: kid.path,
                    name: kid.name,
                    depth: depth,
                    isRoot: false,
                    pinned: false,
                    hasChildren: hasKids,
                    expanded: exp
                })
                if (exp && hasKids) appendChildren(kid.path, depth + 1)
            }
        }

        for (let r = 0; r < roots.length; ++r) {
            const p = roots[r]
            const rKey = normalizePath(p.path)
            const exp = !!expandedPaths[rKey]
            const cachedKids = childrenCache[rKey]
            const hasKids = exp && cachedKids !== undefined ? cachedKids.length > 0 : !!p.hasSubfolders
            result.push({
                path: p.path,
                name: p.name,
                depth: 0,
                isRoot: true,
                pinned: !!p.pinned,
                hasChildren: hasKids,
                expanded: exp
            })
            if (exp && hasKids) appendChildren(p.path, 1)
        }
        return result
    }

    onFlattenedNodesChanged: {
        syncProjectTreeModel()
        if (workspaceController && workspaceController.watchExpandedFolders !== undefined) {
            const folders = flattenedNodes.filter(node => node.expanded).map(node => node.path)
            workspaceController.watchExpandedFolders(folders)
        }
    }
    onCurrentPathChanged: revealCurrentPathInProjects()
    onProjectItemsChanged: {
        pruneChildrenCache()
        revealCurrentPathInProjects()
    }

    function pruneChildrenCache() {
        const roots = []
        for (let i = 0; i < projectItems.length; ++i) {
            const p = normalizePath(projectItems[i].path)
            if (p.length > 0) roots.push(p)
        }
        const keys = Object.keys(childrenCache)
        if (keys.length === 0) return
        const next = {}
        let kept = 0
        let changed = false
        for (let i = 0; i < keys.length; ++i) {
            const k = keys[i]
            let belongs = false
            for (let r = 0; r < roots.length; ++r) {
                const rt = roots[r]
                if (k === rt || k.startsWith(rt + "/") || k.startsWith(rt + "\\")) {
                    belongs = true
                    break
                }
            }
            if (belongs) {
                next[k] = childrenCache[k]
                ++kept
            } else {
                changed = true
            }
        }
        if (kept > 128) {
            const keptKeys = Object.keys(next)
            for (let i = 0; i < keptKeys.length && kept > 128; ++i) {
                const k = keptKeys[i]
                if (!root.expandedPaths[k]) {
                    delete next[k]
                    --kept
                    changed = true
                }
            }
        }
        if (changed) childrenCache = next
    }

    Connections {
        target: root.workspaceController
        ignoreUnknownSignals: true
        function onProjectChildrenLoaded(path, children, available) {
            const key = root.normalizePath(path)
            const next = Object.assign({}, root.childrenCache)
            if (available) {
                next[key] = children || []
                const allKeys = Object.keys(next)
                if (allKeys.length > 128) {
                    let excess = allKeys.length - 128
                    for (let i = 0; i < allKeys.length && excess > 0; ++i) {
                        const candidate = allKeys[i]
                        if (candidate !== key && !root.expandedPaths[candidate]) {
                            delete next[candidate]
                            --excess
                        }
                    }
                }
            } else {
                delete next[key]
            }
            root.childrenCache = next
            root.treeRevision += 1
        }
    }

    component SidebarActionButton: Button {
        id: actionBtn
        property string iconName: ""
        property string badgeText: ""
        property bool badgeAccent: false
        property string shortcutHint: ""
        width: parent ? parent.width : 208
        height: 34
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        opacity: enabled ? 1.0 : Theme.disabledOpacity
        background: Rectangle {
            radius: 7
            color: actionBtn.down ? Theme.pressedSurface
                 : actionBtn.hovered ? Theme.softHover : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            Rectangle {
                visible: actionBtn.visualFocus
                anchors.fill: parent
                anchors.margins: -1
                radius: parent.radius + 1
                color: "transparent"
                border.width: 1.5
                border.color: Theme.focusRing
            }
        }
        contentItem: Item {
            Image {
                id: actIcon
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                source: actionBtn.iconName.length > 0 ? root.iconPrefix + actionBtn.iconName : ""
                sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                opacity: actionBtn.badgeAccent || actionBtn.hovered ? 0.92 : 0.7
            }
            Text {
                anchors.left: actIcon.right
                anchors.leftMargin: 9
                anchors.right: rightIndicator.left
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                text: actionBtn.text
                color: actionBtn.hovered ? Theme.graphiteInk : Theme.sidebarActionInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.bodyFontSize
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Item {
                id: rightIndicator
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                width: actionBtn.badgeText.length > 0
                       ? actBadge.width
                       : (actionBtn.shortcutHint.length > 0 ? actShortcut.width : 0)
                height: 18

                Rectangle {
                    id: actBadge
                    visible: actionBtn.badgeText.length > 0
                    anchors.centerIn: parent
                    width: actBadgeLbl.implicitWidth + 10
                    height: 17
                    radius: 5
                    color: actionBtn.badgeAccent ? Theme.accentSurface : Theme.softHover
                    Text {
                        id: actBadgeLbl
                        anchors.centerIn: parent
                        text: actionBtn.badgeText
                        color: actionBtn.badgeAccent ? Theme.accent : Theme.mutedInk
                        font.family: Theme.monoFont
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                }
                Text {
                    id: actShortcut
                    visible: actionBtn.badgeText.length === 0 && actionBtn.shortcutHint.length > 0
                    anchors.centerIn: parent
                    text: actionBtn.shortcutHint
                    color: Theme.faintInk
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                }
            }
        }
    }

    // 0. Linear / Codex-style Brand Top Bar — vertically baseline-aligned with TopToolbar
    // (Windows/multi-pane) or right-hand PaneHeader (macOS single-pane)
    Item {
        id: sidebarBrandRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: root.topBarOffset
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        height: root.topBarHeight

        readonly property bool updateAvailable:
            !!root.settingsController &&
            ["available", "downloaded", "ready"].indexOf(root.settingsController.updateState) >= 0

        Button {
            id: sidebarBrandButton
            objectName: "sidebarBrandButton"
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            height: 32
            width: Math.min(parent.width - 36, brandRow.implicitWidth + 14)
            padding: 0
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.name: "Lumen"
            onClicked: {
                if (brandMenu.visible) {
                    brandMenu.close()
                } else {
                    const pt = sidebarBrandButton.mapToItem(root, 0, sidebarBrandButton.height + 4)
                    brandMenu.popup(pt.x, pt.y)
                }
            }
            background: Rectangle {
                radius: 6
                color: brandMenu.visible ? Theme.pressedSurface
                     : sidebarBrandButton.down ? Theme.pressedSurface
                     : sidebarBrandButton.hovered ? Theme.softHover : "transparent"
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                Rectangle {
                    visible: sidebarBrandButton.visualFocus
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
                    id: brandRow
                    anchors.centerIn: parent
                    spacing: 7

                    Item {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 20
                        height: 20

                        Image {
                            anchors.fill: parent
                            source: "qrc:/brand/logo.svg"
                            sourceSize: Theme.iconSourceSize(20, 20, Screen.devicePixelRatio)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                        }

                        Rectangle {
                            visible: sidebarBrandRow.updateAvailable
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.rightMargin: -2
                            anchors.topMargin: -1
                            width: 6
                            height: 6
                            radius: 3
                            color: Theme.accent
                            border.width: 1
                            border.color: Theme.shellSurface
                        }
                    }

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Lumen"
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                    }

                    Image {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 11
                        height: 11
                        source: root.iconPrefix + "chevron-down.svg"
                        sourceSize: Theme.iconSourceSize(11, 11, Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        opacity: (sidebarBrandButton.hovered || brandMenu.visible) ? 0.85 : 0.48
                    }
                }
            }
        }

        AppIconButton {
            id: sidebarCollapseButton
            objectName: "sidebarCollapseButton"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            controlSize: 30
            renderedIconSize: 16
            iconSource: root.iconPrefix + "sidebar.svg"
            toolTipText: qsTranslate("TopToolbar", "Hide sidebar")
            shortcutText: root.navigatorShortcutText
            onClicked: root.toggleSidebarRequested()
        }
    }

    AppBrandMenu {
        id: brandMenu
        settingsController: root.settingsController
        onAboutRequested: root.aboutRequested()
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
    }

    // 1. Primary Quick-Action Stack (Open folder + Add split pane)
    Column {
        id: actionStack
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: sidebarBrandRow.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 4
        spacing: 2

        SidebarActionButton {
            id: sidebarOpenFolderButton
            objectName: "sidebarOpenFolderButton"
            iconName: "folder-open.svg"
            text: qsTr("Open folder")
            enabled: root.browsingEnabled
            onClicked: root.openFolderRequested()
        }

        SidebarActionButton {
            id: sidebarSplitPaneButton
            objectName: "sidebarSplitPaneButton"
            iconName: "folder-pane-plus.svg"
            text: qsTr("Add split pane")
            badgeText: root.paneCount > 1 ? qsTr("%1 Panes").arg(root.paneCount) : ""
            badgeAccent: root.paneCount > 1
            enabled: root.canAddPane
            onClicked: root.addPaneRequested()
        }
    }

    Rectangle {
        id: stackDivider
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: actionStack.bottom
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.topMargin: 10
        height: 1
        color: Theme.borderSubtle
    }

    // 2. Collapsible Projects Section Header (matches schematic "项目 ∨")
    Button {
        id: projectsHeader
        objectName: "sidebarProjectsHeader"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: stackDivider.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 8
        height: 26
        padding: 0
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.name: qsTr("Projects")
        Accessible.checkable: true
        Accessible.checked: !root.projectsCollapsed
        onClicked: root.projectsCollapsed = !root.projectsCollapsed
        background: Rectangle {
            radius: 6
            color: projectsHeader.hovered ? Theme.softHover : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
        contentItem: Item {
            Row {
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 5

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Projects")
                    color: projectsHeader.hovered ? Theme.mutedInk : Theme.faintInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Font.Medium
                }

                Text {
                    visible: root.projectItems.length > 1 || (root.projectsCollapsed && root.projectItems.length > 0)
                    anchors.verticalCenter: parent.verticalCenter
                    text: String(root.projectItems.length)
                    color: Theme.faintInk
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                }

                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 10
                    height: 10
                    source: root.iconPrefix + "chevron-down.svg"
                    sourceSize: Theme.iconSourceSize(10, 10, Screen.devicePixelRatio)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    opacity: projectsHeader.hovered ? 0.85 : 0.55
                    rotation: root.projectsCollapsed ? -90 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                }
            }
        }
    }

    AppIconButton {
        objectName: "sidebarNewFolderButton"
        anchors.right: projectsHeader.right
        anchors.verticalCenter: projectsHeader.verticalCenter
        controlSize: 26
        renderedIconSize: 16
        enabled: root.currentPath.length > 0
        iconSource: root.iconPrefix + "folder-new.svg"
        toolTipText: qsTranslate("BrowsePage", "New folder")
        onClicked: root.newFolderRequested(root.currentPath)
    }

    ListModel { id: projectTreeModel }

    function syncProjectTreeModel() {
        const nodes = root.flattenedNodes || []
        const savedY = projectListView.savedScrollY
        let i = 0
        while (i < nodes.length && i < projectTreeModel.count) {
            const target = nodes[i]
            const existingPath = projectTreeModel.get(i).path
            if (existingPath === target.path) {
                const row = projectTreeModel.get(i)
                if (row.name !== target.name) projectTreeModel.setProperty(i, "name", target.name)
                if (row.depth !== target.depth) projectTreeModel.setProperty(i, "depth", target.depth)
                if (row.isRoot !== target.isRoot) projectTreeModel.setProperty(i, "isRoot", target.isRoot)
                if (row.pinned !== target.pinned) projectTreeModel.setProperty(i, "pinned", target.pinned)
                if (row.hasChildren !== target.hasChildren) projectTreeModel.setProperty(i, "hasChildren", target.hasChildren)
                if (row.expanded !== target.expanded) projectTreeModel.setProperty(i, "expanded", target.expanded)
                ++i
            } else {
                // Check if target.path exists later (rows were collapsed/removed before it)
                let foundExisting = -1
                for (let j = i + 1; j < projectTreeModel.count; ++j) {
                    if (projectTreeModel.get(j).path === target.path) {
                        foundExisting = j
                        break
                    }
                }
                if (foundExisting > i) {
                    projectTreeModel.remove(i, foundExisting - i)
                } else {
                    projectTreeModel.insert(i, target)
                    ++i
                }
            }
        }
        if (projectTreeModel.count > nodes.length) {
            projectTreeModel.remove(nodes.length, projectTreeModel.count - nodes.length)
        }
        while (i < nodes.length) {
            projectTreeModel.append(nodes[i])
            ++i
        }
        if (savedY > 0 && projectListView.contentHeight > projectListView.height) {
            projectListView.contentY = Math.min(savedY, Math.max(0, projectListView.contentHeight - projectListView.height))
        }
    }

    Component.onCompleted: syncProjectTreeModel()

    // 3. Curated Projects & Sub-Projects Tree
    ListView {
        id: projectListView
        objectName: "projectsListView"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: projectsHeader.bottom
        anchors.bottom: undoBanner.visible ? undoBanner.top : sidebarFooter.top
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 4
        anchors.bottomMargin: undoBanner.visible ? 6 : 6
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        activeFocusOnTab: true
        keyNavigationEnabled: true
        keyNavigationWraps: false
        highlightFollowsCurrentItem: true
        model: projectTreeModel
        property real savedScrollY: 0
        onContentYChanged: if (!moving && contentHeight > height) savedScrollY = contentY
        visible: !root.projectsCollapsed && root.projectItems.length > 0
        Accessible.role: Accessible.Tree
        Accessible.name: qsTr("Projects")
        ScrollBar.vertical: AppScrollBar {}
        Keys.onReturnPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < root.flattenedNodes.length) {
                const node = root.flattenedNodes[currentIndex]
                root.openFolder(node.path, Boolean(event.modifiers & Qt.AltModifier))
                event.accepted = true
            }
        }
        Keys.onEnterPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < root.flattenedNodes.length) {
                const node = root.flattenedNodes[currentIndex]
                root.openFolder(node.path, Boolean(event.modifiers & Qt.AltModifier))
                event.accepted = true
            }
        }
        Keys.onSpacePressed: function(event) {
            if (currentIndex >= 0 && currentIndex < root.flattenedNodes.length) {
                const node = root.flattenedNodes[currentIndex]
                if (node.hasChildren) {
                    root.toggleExpanded(node.path)
                    event.accepted = true
                }
            }
        }
        Keys.onRightPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < root.flattenedNodes.length) {
                const node = root.flattenedNodes[currentIndex]
                if (node.hasChildren && !node.expanded) {
                    root.setExpanded(node.path, true)
                    event.accepted = true
                }
            }
        }
        Keys.onLeftPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < root.flattenedNodes.length) {
                const node = root.flattenedNodes[currentIndex]
                if (node.hasChildren && node.expanded) {
                    root.setExpanded(node.path, false)
                    event.accepted = true
                }
            }
        }

        delegate: Item {
            id: nodeItem
            required property var model
            readonly property var modelData: model
            required property int index
            Accessible.role: Accessible.TreeItem
            Accessible.name: modelData.name

            readonly property int openPaneNum: root.paneNumberForPath(modelData.path)
            readonly property bool isCurrentActive: root.pathsMatch(root.currentPath, modelData.path)
            readonly property bool isMultiPaneOpen: root.paneCount > 1 && openPaneNum > 0
            readonly property bool rowHovered: nodeHover.hovered
            readonly property bool menuOpen: projectContextMenu.visible && root.pathsMatch(root.menuOpenPath, modelData.path)
            readonly property bool isRootProject: modelData.isRoot
            readonly property bool showChevronOverIcon: modelData.hasChildren && (rowHovered || iconHitMouse.containsMouse)

            width: projectListView.width
            height: isRootProject ? 34 : 30

            FileDropArea {
                id: nodeDrop
                anchors.fill: parent
                controller: root.controller
                directory: nodeItem.modelData.path
                z: 5
                Timer {
                    interval: 650
                    running: nodeDrop.containsDrag && nodeItem.modelData.hasChildren && !nodeItem.modelData.expanded
                    onTriggered: root.setExpanded(nodeItem.modelData.path, true)
                }
            }

            // Subtle vertical indent guides for nested sub-projects
            Repeater {
                model: nodeItem.modelData.depth
                delegate: Rectangle {
                    required property int index
                    x: 17 + index * 16
                    y: 0
                    width: 1
                    height: nodeItem.height
                    color: Theme.explorerIndentGuide
                }
            }

            Rectangle {
                id: rowBg
                anchors.fill: parent
                radius: nodeItem.isRootProject ? 8 : 7
                border.width: projectListView.activeFocus && nodeItem.ListView.isCurrentItem ? 1.5 : 0
                border.color: Theme.focusRing
                color: {
                    if (nodeItem.isMultiPaneOpen)
                        return nodeItem.openPaneNum === 2 ? Theme.paneSecondarySurface : Theme.accentSurface
                    if (nodeItem.isCurrentActive)
                        return Theme.explorerSelectionBg
                    if (nodeItem.rowHovered || nodeItem.menuOpen)
                        return Theme.explorerHoverBg
                    return "transparent"
                }
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }

                // Crisp left accent indicator bar for the active folder in single-pane mode
                Rectangle {
                    visible: nodeItem.isCurrentActive && !nodeItem.isMultiPaneOpen
                    x: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 2.5
                    height: 16
                    radius: 1.25
                    color: Theme.accent
                }

                // Strictly aligned folder icon slot (hover swaps to rotating SVG chevron on expandable nodes)
                Item {
                    id: iconSlot
                    x: 10 + nodeItem.modelData.depth * 16
                    anchors.verticalCenter: parent.verticalCenter
                    width: 18
                    height: 22
                    z: 3

                    Image {
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        visible: !nodeItem.showChevronOverIcon
                        source: root.iconPrefix + ((nodeItem.isCurrentActive || nodeItem.modelData.expanded)
                                                   ? "folder-open.svg" : "folder.svg")
                        sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        opacity: nodeItem.isCurrentActive || nodeItem.isMultiPaneOpen ? 0.92 : (nodeItem.isRootProject ? 0.74 : 0.62)
                    }

                    Image {
                        anchors.centerIn: parent
                        width: 12
                        height: 12
                        visible: nodeItem.showChevronOverIcon
                        source: root.iconPrefix + "chevron-down.svg"
                        sourceSize: Theme.iconSourceSize(12, 12, Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                        opacity: iconHitMouse.containsMouse ? 0.95 : 0.72
                        rotation: nodeItem.modelData.expanded ? 0 : -90
                        Behavior on rotation { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                    }

                    MouseArea {
                        id: iconHitMouse
                        anchors.fill: parent
                        enabled: nodeItem.modelData.hasChildren
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: function(mouse) {
                            mouse.accepted = true
                            root.toggleExpanded(nodeItem.modelData.path)
                        }
                    }
                }

                // Folder name — stable right margin so hovering '...' never jarringly reflows text
                Text {
                    id: folderLabel
                    anchors.left: iconSlot.right
                    anchors.leftMargin: 7
                    anchors.right: rightSlot.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    text: nodeItem.modelData.name
                    elide: Text.ElideMiddle
                    color: {
                        if (nodeItem.isMultiPaneOpen)
                            return nodeItem.openPaneNum === 2 ? Theme.paneSecondaryAccent : Theme.accent
                        if (nodeItem.isCurrentActive)
                            return Theme.graphiteInk
                        if (nodeItem.isRootProject)
                            return Theme.sidebarActionInk
                        return Theme.mutedInk
                    }
                    font.family: Theme.uiFont
                    font.pixelSize: nodeItem.isRootProject ? Theme.bodyFontSize : Theme.captionFontSize
                    font.weight: (nodeItem.isCurrentActive || nodeItem.isMultiPaneOpen)
                                 ? Font.DemiBold : (nodeItem.isRootProject ? Font.Medium : Font.Normal)
                }

                // Right slot: minimal '...' button on hover/menu-open, or steady Pin / P1-P4 badges
                Item {
                    id: rightSlot
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(24, steadyRow.visible ? steadyRow.implicitWidth : 24)
                    height: 22
                    z: 4

                    Row {
                        id: steadyRow
                        visible: !nodeItem.rowHovered && !nodeItem.menuOpen
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 5

                        Rectangle {
                            visible: nodeItem.modelData.pinned
                            anchors.verticalCenter: parent.verticalCenter
                            width: 5
                            height: 5
                            radius: 2.5
                            color: Theme.accent
                        }

                        Rectangle {
                            id: paneBadge
                            visible: nodeItem.isMultiPaneOpen
                            anchors.verticalCenter: parent.verticalCenter
                            width: paneBadgeText.implicitWidth + 8
                            height: 16
                            radius: 4
                            color: nodeItem.openPaneNum === 2 ? Theme.paneSecondaryAccent : Theme.primaryButton
                            Text {
                                id: paneBadgeText
                                anchors.centerIn: parent
                                text: "P" + nodeItem.openPaneNum
                                color: nodeItem.openPaneNum === 2 ? Theme.paneSecondaryOnAccent : Theme.primaryButtonText
                                font.family: Theme.monoFont
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                            }
                        }
                    }

                    // Minimalist '...' overflow action button (all project/folder actions live here)
                    Rectangle {
                        id: moreActionsBtn
                        objectName: "projectMoreActionsButton"
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 24
                        height: 22
                        radius: 6
                        opacity: (nodeItem.rowHovered || nodeItem.menuOpen) ? 1.0 : 0.0
                        visible: opacity > 0.01
                        Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("More actions")
                        color: nodeItem.menuOpen ? Theme.pressedSurface
                             : moreHoverMouse.containsMouse ? Theme.softHover : "transparent"
                        Row {
                            anchors.centerIn: parent
                            spacing: 2.5
                            Repeater {
                                model: 3
                                Rectangle {
                                    width: 2.5
                                    height: 2.5
                                    radius: 1.25
                                    color: (nodeItem.menuOpen || moreHoverMouse.containsMouse)
                                           ? Theme.graphiteInk : Theme.mutedInk
                                }
                            }
                        }
                        MouseArea {
                            id: moreHoverMouse
                            anchors.fill: parent
                            enabled: nodeItem.rowHovered || nodeItem.menuOpen
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: function(mouse) {
                                mouse.accepted = true
                                root.contextPath = nodeItem.modelData.path
                                root.contextName = nodeItem.modelData.name
                                root.contextIsRoot = nodeItem.isRootProject
                                root.contextPinned = nodeItem.modelData.pinned
                                root.menuOpenPath = nodeItem.modelData.path
                                const pt = moreActionsBtn.mapToItem(root, 0, moreActionsBtn.height + 2)
                                projectContextMenu.popup(pt.x, pt.y)
                            }
                        }
                        ToolTip.visible: moreHoverMouse.containsMouse && !nodeItem.menuOpen
                        ToolTip.delay: 450
                        ToolTip.text: qsTr("More actions")
                    }
                }

                MouseArea {
                    id: rowClickArea
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: function(mouse) {
                        projectListView.currentIndex = nodeItem.index
                        if (mouse.button === Qt.RightButton) {
                            root.contextPath = nodeItem.modelData.path
                            root.contextName = nodeItem.modelData.name
                            root.contextIsRoot = nodeItem.isRootProject
                            root.contextPinned = nodeItem.modelData.pinned
                            root.menuOpenPath = nodeItem.modelData.path
                            const pt = mapToItem(root, mouse.x, mouse.y)
                            projectContextMenu.popup(pt.x, pt.y)
                            return
                        }
                        const splitMod = Boolean(mouse.modifiers & Qt.AltModifier)
                        root.openFolder(nodeItem.modelData.path, splitMod)
                        if (!splitMod && nodeItem.modelData.hasChildren && !nodeItem.modelData.expanded) {
                            root.setExpanded(nodeItem.modelData.path, true)
                        }
                    }
                }

                HoverHandler { id: nodeHover }

                ToolTip.visible: nodeHover.hovered && !moreHoverMouse.containsMouse && !iconHitMouse.containsMouse && !nodeItem.menuOpen
                ToolTip.delay: 700
                ToolTip.text: nodeItem.modelData.path
            }
        }
    }

    // 4. Lightweight Clickable Empty State when user has 0 opened projects
    Item {
        visible: !root.projectsCollapsed && root.projectItems.length === 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: projectsHeader.bottom
        anchors.bottom: undoBanner.visible ? undoBanner.top : sidebarFooter.top
        anchors.margins: 10

        Rectangle {
            id: emptyDropCard
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 6
            height: emptyCol.implicitHeight + 28
            radius: 10
            color: emptyMouse.containsMouse ? Theme.softHover : "transparent"
            border.width: 1
            border.color: emptyMouse.containsMouse ? Theme.borderStrong : Theme.borderSubtle
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }

            Column {
                id: emptyCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 5

                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No opened projects")
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: Theme.emphasisFontWeight
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("Drop folders here or click to open")
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.metadataFontSize
                    lineHeight: 1.35
                }
            }

            MouseArea {
                id: emptyMouse
                anchors.fill: parent
                enabled: root.browsingEnabled
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.openFolderRequested()
            }
        }
    }

    // 5. Undo Manual Project Removal Toast inside Sidebar
    Rectangle {
        id: undoBanner
        visible: root.lastRemovedName.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: sidebarFooter.top
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.bottomMargin: 6
        height: 34
        radius: 8
        color: Theme.raisedSurface
        border.width: 1
        border.color: Theme.borderStrong

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.right: undoBtn.left
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Removed %1").arg(root.lastRemovedName)
            elide: Text.ElideRight
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: 11
        }
        Button {
            id: undoBtn
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            height: 24
            leftPadding: 8
            rightPadding: 8
            hoverEnabled: true
            onClicked: {
                if (root.workspaceController && root.workspaceController.undoRemoveProject !== undefined)
                    root.workspaceController.undoRemoveProject()
            }
            background: Rectangle {
                radius: 5
                color: undoBtn.hovered ? Theme.accentSurface : "transparent"
            }
            contentItem: Text {
                text: qsTr("Undo")
                color: Theme.accent
                font.family: Theme.uiFont
                font.pixelSize: 11
                font.weight: Theme.emphasisFontWeight
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    // 6. Grounded Bottom Utility Footer (Settings + Theme Toggle)
    Item {
        id: sidebarFooter
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 44

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            height: 1
            color: Theme.borderSubtle
        }

        Button {
            id: sidebarSettingsButton
            objectName: "settingsButton"
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.right: themeToggleButton.visible ? themeToggleButton.left : parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            height: 32
            padding: 0
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            text: qsTranslate("TopToolbar", "Settings")
            Accessible.name: text
            onClicked: root.settingsRequested(0)
            background: Rectangle {
                radius: 7
                color: sidebarSettingsButton.down ? Theme.pressedSurface
                     : sidebarSettingsButton.hovered ? Theme.softHover : "transparent"
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                Rectangle {
                    visible: sidebarSettingsButton.visualFocus
                    anchors.fill: parent
                    anchors.margins: -1
                    radius: parent.radius + 1
                    color: "transparent"
                    border.width: 1.5
                    border.color: Theme.focusRing
                }
            }
            contentItem: Item {
                Image {
                    id: settingsIcon
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    source: root.iconPrefix + "settings.svg"
                    sourceSize: Theme.iconSourceSize(16, 16, Screen.devicePixelRatio)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    opacity: sidebarSettingsButton.hovered ? 0.92 : 0.68
                }
                Text {
                    anchors.left: settingsIcon.right
                    anchors.leftMargin: 9
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: sidebarSettingsButton.text
                    color: sidebarSettingsButton.hovered ? Theme.graphiteInk : Theme.sidebarActionInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
            }
        }

        AppIconButton {
            id: themeToggleButton
            objectName: "themeToggleButton"
            visible: !!root.settingsController
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            controlSize: 32
            renderedIconSize: 16
            iconSource: root.iconPrefix + (Theme.darkMode ? "sun.svg" : "moon.svg")
            toolTipText: Theme.darkMode ? qsTranslate("BrowsePage", "Switch to light theme")
                                        : qsTranslate("BrowsePage", "Switch to dark theme")
            onClicked: {
                if (root.settingsController)
                    root.settingsController.theme = Theme.darkMode ? "light" : "dark"
            }
        }
    }

    // 7. Actions Menu for Projects & Sub-projects (opened via '...' button or right-click)
    AppMenu {
        id: projectContextMenu
        onClosed: root.menuOpenPath = ""
        AppMenuItem {
            iconName: "folder-new"
            text: qsTranslate("BrowsePage", "New folder…")
            onTriggered: root.newFolderRequested(root.contextPath)
        }
        AppMenuItem {
            iconName: "rename"
            text: qsTranslate("BrowsePage", "Rename")
            onTriggered: root.renameFolderRequested(root.contextPath, root.contextName)
        }
        AppMenuItem {
            iconName: "folder-copy"
            text: qsTr("Paste into folder")
            enabled: !!root.controller && root.controller.canPaste
            onTriggered: root.controller.pasteItemsInto(root.contextPath, false)
        }
        AppMenuItem {
            iconName: "folder-move"
            text: qsTr("Move here")
            enabled: !!root.controller && root.controller.canPaste
            onTriggered: root.controller.pasteItemsInto(root.contextPath, true)
        }
        AppMenuItem {
            iconName: "link"
            text: qsTr("Copy folder path")
            onTriggered: root.controller.copyFolderPath(root.contextPath)
        }
        AppMenuItem {
            iconName: "trash"
            destructive: true
            text: qsTranslate("ItemContextMenu", "Move to Trash")
            onTriggered: root.trashFolderRequested(root.contextPath)
        }
        AppMenuSeparator {}
        AppMenuItem {
            iconName: "folder-pane-plus"
            text: qsTr("Open in split pane")
            shortcutText: root.macOS ? qsTr("⌥+Click") : qsTr("Alt+Click")
            enabled: root.canAddPane || root.paneCount > 1
            onTriggered: root.openFolder(root.contextPath, true)
        }
        AppMenuItem {
            visible: root.contextIsRoot
            height: visible ? implicitHeight : 0
            iconName: "pin"
            text: root.contextPinned ? qsTr("Unpin project") : qsTr("Pin project to top")
            onTriggered: {
                if (root.workspaceController && root.workspaceController.setProjectPinned !== undefined)
                    root.workspaceController.setProjectPinned(root.contextPath, !root.contextPinned)
            }
        }
        AppMenuItem {
            iconName: "sync"
            text: qsTr("Refresh subfolders")
            onTriggered: root.refreshNodeChildren(root.contextPath)
        }
        AppMenuItem {
            iconName: "folder-open"
            text: PlatformInfo.isMacOS ? qsTr("Reveal in Finder")
                : (PlatformInfo.isWindows ? qsTr("Reveal in File Explorer") : qsTr("Show in File Manager"))
            onTriggered: {
                if (root.workspaceController && root.workspaceController.revealProjectInFileManager !== undefined)
                    root.workspaceController.revealProjectInFileManager(root.contextPath)
            }
        }
        AppMenuSeparator {
            visible: root.contextIsRoot
            height: visible ? implicitHeight : 0
        }
        AppMenuItem {
            visible: root.contextIsRoot
            height: visible ? implicitHeight : 0
            destructive: true
            iconName: "close"
            text: qsTr("Remove from Projects")
            onTriggered: {
                if (root.workspaceController && root.workspaceController.removeProject !== undefined)
                    root.workspaceController.removeProject(root.contextPath)
            }
        }
    }

    // 8. Drag-and-drop external folders directly onto sidebar to add as Projects
    DropArea {
        id: sidebarDropArea
        z: -1
        anchors.fill: parent
        property bool dragHovering: false
        onEntered: function(drag) {
            dragHovering = drag.source === null && drag.hasUrls && !root.controller.isInternalFileDrag(drag.urls)
            if (dragHovering) drag.acceptProposedAction()
        }
        onExited: dragHovering = false
        onDropped: function(drop) {
            if (drop.source === null && drop.hasUrls && !root.controller.isInternalFileDrag(drop.urls) && root.workspaceController &&
                    root.workspaceController.openDroppedUrls !== undefined) {
                root.workspaceController.openDroppedUrls(drop.urls, -1)
                drop.acceptProposedAction()
            }
            dragHovering = false
        }
    }
    // Keep visual highlight as a direct child of root at z: 30 so it renders above
    // the project list and controls instead of being trapped in sidebarDropArea's z: -1 layer.
    Rectangle {
        anchors.fill: parent
        anchors.margins: 6
        visible: sidebarDropArea.dragHovering
        radius: 10
        color: Theme.dropHighlightOverlay
        border.width: 2
        border.color: Theme.dropHighlightBorder
        z: 30

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(parent.width - 24, sidebarDropHint.implicitWidth + 22)
            height: sidebarDropHint.implicitHeight + 12
            radius: 7
            color: Theme.raisedSurface
            border.width: 1
            border.color: Theme.dropHighlightBorder
            Text {
                id: sidebarDropHint
                anchors.centerIn: parent
                width: parent.width - 16
                text: qsTr("Drop to add to Projects")
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                font.weight: Theme.emphasisFontWeight
            }
        }
    }
}
