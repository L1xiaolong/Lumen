pragma ComponentBehavior: Bound
// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import "."

// Codex-style minimalist sidebar:
// Top quick-action command stack (Open Folder, Split Pane, Command Palette) +
// curated "Projects" tree showing ONLY folders the user has opened, with expandable
// sub-projects, safe manual removal (+ Undo), auto-pruning of deleted local folders,
// and automatic temporary hiding of offline NAS/removable volumes.
Rectangle {
    id: root
    objectName: "folderNavigator"
    required property var controller
    required property var workspaceController
    property var settingsController: null
    property bool browsingEnabled: true
    property string iconPrefix: Theme.iconPrefix
    property string openFolderShortcutText: Qt.platform.os === "osx" ? "⌘O" : "Ctrl+O"
    property string navigatorShortcutText: Qt.platform.os === "osx" ? "⌥⌘S" : "Ctrl+B"

    signal openFolderRequested()
    signal addPaneRequested()
    signal toggleSidebarRequested()
    signal settingsRequested()

    color: Theme.shellSurface
    clip: true

    readonly property bool macOS: Qt.platform.os === "osx"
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

    property var expandedPaths: ({})
    property var childrenCache: ({})
    property int treeRevision: 0

    property string contextPath: ""
    property bool contextIsRoot: false
    property bool contextPinned: false

    function normalizePath(path) {
        let s = String(path || "").replace(/\\/g, "/")
        while (s.length > 1 && s.endsWith("/")) s = s.slice(0, -1)
        return Qt.platform.os === "windows" ? s.toLowerCase() : s
    }

    function pathsMatch(a, b) {
        const na = normalizePath(a)
        const nb = normalizePath(b)
        return na.length > 0 && na === nb
    }

    function isPathInside(candidate, ancestor) {
        const nc = normalizePath(candidate)
        const na = normalizePath(ancestor)
        if (nc.length === 0 || na.length === 0) return false
        if (nc === na) return true
        return nc.indexOf(na + "/") === 0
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
                // Expand each ancestor segment from proj.path down to cur's parent.
                const next = Object.assign({}, expandedPaths)
                const rel = cur.slice(proj.path.length).replace(/^\/+/, "")
                const parts = rel.split("/").filter(function(p) { return p.length > 0 })
                let walk = proj.path
                const rootKey = normalizePath(walk)
                if (!next[rootKey]) {
                    next[rootKey] = true
                    refreshNodeChildren(walk)
                }
                for (let j = 0; j < parts.length - 1; ++j) {
                    walk = walk + "/" + parts[j]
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
                const hasKids = cachedKids !== undefined ? cachedKids.length > 0 : !!kid.hasChildren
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
            const hasKids = cachedKids !== undefined ? cachedKids.length > 0 : !!p.hasSubfolders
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

    onCurrentPathChanged: revealCurrentPathInProjects()
    onProjectItemsChanged: revealCurrentPathInProjects()

    Connections {
        target: root.workspaceController
        ignoreUnknownSignals: true
        function onProjectChildrenLoaded(path, children, available) {
            const key = root.normalizePath(path)
            const next = Object.assign({}, root.childrenCache)
            if (available) {
                next[key] = children || []
            } else {
                delete next[key]
            }
            root.childrenCache = next
            root.treeRevision += 1
        }
    }

    // Reusable Codex-style top action row button
    component SidebarActionButton: Button {
        id: actionBtn
        property string iconName: ""
        property string badgeText: ""
        property bool badgeAccent: false
        property string shortcutHint: ""
        width: parent ? parent.width : 208
        height: 29
        padding: 0
        hoverEnabled: true
        opacity: enabled ? 1.0 : Theme.disabledOpacity
        background: Rectangle {
            radius: 6
            color: actionBtn.down ? Theme.pressedSurface
                 : actionBtn.hovered ? Theme.softHover : "transparent"
            border.width: actionBtn.visualFocus ? 1 : 0
            border.color: Theme.keyboardFocus
        }
        contentItem: Item {
            Image {
                id: actIcon
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 14
                height: 14
                source: actionBtn.iconName.length > 0 ? root.iconPrefix + actionBtn.iconName : ""
                sourceSize: Qt.size(28, 28)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                opacity: actionBtn.badgeAccent || actionBtn.hovered ? 0.92 : 0.68
            }
            Text {
                anchors.left: actIcon.right
                anchors.leftMargin: 8
                anchors.right: rightIndicator.left
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                text: actionBtn.text
                color: actionBtn.hovered ? Theme.graphiteInk : Theme.sidebarActionInk
                font.family: Theme.uiFont
                font.pixelSize: 12
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Item {
                id: rightIndicator
                anchors.right: parent.right
                anchors.rightMargin: 6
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

    // 0. Compact Sidebar Utility Bar (collapse toggle on left; theme & settings on right — zero brand clutter)
    Item {
        id: sidebarBrandRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: 8
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        height: 30

        AppIconButton {
            id: sidebarCollapseButton
            objectName: "sidebarCollapseButton"
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            controlSize: 26
            renderedIconSize: 15
            iconSource: root.iconPrefix + "sidebar.svg"
            toolTipText: qsTranslate("TopToolbar.ui", "Hide sidebar")
            shortcutText: root.navigatorShortcutText
            onClicked: root.toggleSidebarRequested()
        }

        Row {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            AppIconButton {
                id: themeToggleButton
                objectName: "themeToggleButton"
                visible: !!root.settingsController
                controlSize: 26
                renderedIconSize: 15
                iconSource: root.iconPrefix + (Theme.darkMode ? "sun.svg" : "moon.svg")
                toolTipText: Theme.darkMode ? qsTranslate("BrowsePage", "Switch to light theme")
                                            : qsTranslate("BrowsePage", "Switch to dark theme")
                onClicked: {
                    if (root.settingsController)
                        root.settingsController.theme = Theme.darkMode ? "light" : "dark"
                }
            }

            AppIconButton {
                id: sidebarSettingsButton
                objectName: "settingsButton"
                controlSize: 26
                renderedIconSize: 15
                iconSource: root.iconPrefix + "settings.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "Settings")
                onClicked: root.settingsRequested()
            }
        }
    }

    // 1. Codex Top Quick-Action Stack (ONLY the 2 high-frequency folder/split actions)
    Column {
        id: actionStack
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: sidebarBrandRow.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 8
        spacing: 2

        SidebarActionButton {
            id: sidebarOpenFolderButton
            objectName: "sidebarOpenFolderButton"
            iconName: "folder-open.svg"
            text: qsTr("Open folder")
            shortcutHint: root.openFolderShortcutText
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
        anchors.topMargin: 8
        height: 1
        color: Theme.borderSubtle
    }

    // 2. Projects Section Header
    Item {
        id: projectsHeader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: stackDivider.bottom
        anchors.topMargin: 6
        height: 26

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Projects")
                color: Theme.faintInk
                font.family: Theme.uiFont
                font.pixelSize: 11
                font.weight: Font.DemiBold
            }

            Text {
                visible: root.projectItems.length > 0
                anchors.verticalCenter: parent.verticalCenter
                text: String(root.projectItems.length)
                color: Theme.faintInk
                font.family: Theme.monoFont
                font.pixelSize: 10
            }
        }

        Button {
            id: addProjectInlineBtn
            objectName: "sidebarAddProjectButton"
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            height: 22
            padding: 0
            hoverEnabled: true
            enabled: root.browsingEnabled
            onClicked: root.openFolderRequested()
            ToolTip.visible: hovered
            ToolTip.delay: 450
            ToolTip.text: qsTr("Add project folder…")
            background: Rectangle {
                radius: 5
                color: addProjectInlineBtn.down ? Theme.pressedSurface
                     : addProjectInlineBtn.hovered ? Theme.softHover : "transparent"
            }
            contentItem: Text {
                text: "+"
                color: addProjectInlineBtn.hovered ? Theme.graphiteInk : Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 14
                font.weight: Font.Medium
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    // 3. Curated Projects & Sub-Projects Tree
    ListView {
        id: projectListView
        objectName: "projectsListView"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: projectsHeader.bottom
        anchors.bottom: undoBanner.visible ? undoBanner.top : parent.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.topMargin: 2
        anchors.bottomMargin: undoBanner.visible ? 6 : 4
        clip: true
        spacing: 1
        boundsBehavior: Flickable.StopAtBounds
        model: root.flattenedNodes
        visible: root.projectItems.length > 0
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        delegate: Item {
            id: nodeItem
            required property var modelData
            required property int index

            readonly property int openPaneNum: root.paneNumberForPath(modelData.path)
            readonly property bool isCurrentActive: root.pathsMatch(root.currentPath, modelData.path)
            readonly property bool isMultiPaneOpen: root.paneCount > 1 && openPaneNum > 0
            readonly property bool rowHovered: nodeHover.hovered
            readonly property bool isRootProject: modelData.isRoot

            width: projectListView.width
            height: isRootProject ? 28 : 26

            // Subtle vertical indent guides for nested sub-projects
            Repeater {
                model: nodeItem.modelData.depth
                delegate: Rectangle {
                    required property int index
                    x: 13 + index * 16
                    y: 0
                    width: 1
                    height: nodeItem.height
                    color: Theme.explorerIndentGuide
                }
            }

            Rectangle {
                id: rowBg
                anchors.fill: parent
                radius: 6
                color: {
                    if (nodeItem.isMultiPaneOpen)
                        return nodeItem.openPaneNum === 2 ? Theme.paneSecondarySurface : Theme.accentSurface
                    if (nodeItem.isCurrentActive)
                        return Theme.explorerSelectionBg
                    if (nodeItem.rowHovered)
                        return Theme.explorerHoverBg
                    return "transparent"
                }

                // Expand/Collapse Chevron (hidden cleanly on leaf projects)
                Item {
                    id: chevronHit
                    x: 4 + nodeItem.modelData.depth * 16
                    width: 16
                    height: parent.height
                    visible: nodeItem.modelData.hasChildren
                    z: 3

                    Text {
                        anchors.centerIn: parent
                        text: nodeItem.modelData.expanded ? "▾" : "▸"
                        color: chevronMouse.containsMouse ? Theme.graphiteInk : Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 10
                    }

                    MouseArea {
                        id: chevronMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: function(mouse) {
                            mouse.accepted = true
                            root.toggleExpanded(nodeItem.modelData.path)
                        }
                    }
                }

                // Folder icon
                Image {
                    id: folderIcon
                    x: (nodeItem.isRootProject && !nodeItem.modelData.hasChildren
                        ? 8 : 21) + nodeItem.modelData.depth * 16
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    source: root.iconPrefix + ((nodeItem.isCurrentActive || nodeItem.modelData.expanded)
                                               ? "folder-open.svg" : "folder.svg")
                    sourceSize: Qt.size(28, 28)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    opacity: nodeItem.isCurrentActive || nodeItem.isMultiPaneOpen ? 0.9 : (nodeItem.isRootProject ? 0.72 : 0.62)
                }

                // Folder name
                Text {
                    id: folderLabel
                    anchors.left: folderIcon.right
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
                    font.pixelSize: 12
                    font.weight: (nodeItem.isCurrentActive || nodeItem.isMultiPaneOpen)
                                 ? Font.DemiBold : (nodeItem.isRootProject ? Font.Medium : Font.Normal)
                }

                // Right slot: Hover quick actions (Split / Remove) OR steady-state badges (Pin / P1-P4)
                Item {
                    id: rightSlot
                    anchors.right: parent.right
                    anchors.rightMargin: 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: hoverActionsRow.visible ? hoverActionsRow.implicitWidth : steadyRow.implicitWidth
                    height: 22
                    z: 4

                    Row {
                        id: steadyRow
                        visible: !nodeItem.rowHovered
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4

                        Rectangle {
                            visible: nodeItem.modelData.pinned && !paneBadge.visible
                            anchors.verticalCenter: parent.verticalCenter
                            width: 5
                            height: 5
                            radius: 3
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

                    Row {
                        id: hoverActionsRow
                        visible: nodeItem.rowHovered
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3

                        // Quick Split-Open icon button
                        Rectangle {
                            visible: root.canAddPane || root.paneCount > 1
                            width: 20
                            height: 20
                            radius: 5
                            color: splitHoverMouse.containsMouse ? Theme.accentSurface : Theme.canvasSurface
                            border.width: 1
                            border.color: splitHoverMouse.containsMouse ? Theme.accent : Theme.borderSubtle
                            Image {
                                anchors.centerIn: parent
                                width: 12
                                height: 12
                                source: root.iconPrefix + "folder-pane-plus.svg"
                                sourceSize: Qt.size(24, 24)
                            }
                            MouseArea {
                                id: splitHoverMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: function(mouse) {
                                    mouse.accepted = true
                                    root.openFolder(nodeItem.modelData.path, true)
                                }
                            }
                            ToolTip.visible: splitHoverMouse.containsMouse
                            ToolTip.delay: 400
                            ToolTip.text: root.macOS
                                ? qsTr("Open in split pane (⌥+Click)")
                                : qsTr("Open in split pane (Alt+Click)")
                        }

                        // Manual Remove from Projects (root projects only; never deletes disk files)
                        Rectangle {
                            visible: nodeItem.isRootProject
                            width: 20
                            height: 20
                            radius: 5
                            color: removeHoverMouse.containsMouse ? Theme.dangerSurface : Theme.canvasSurface
                            border.width: 1
                            border.color: removeHoverMouse.containsMouse ? Theme.dangerBorder : Theme.borderSubtle
                            Image {
                                anchors.centerIn: parent
                                width: 11
                                height: 11
                                source: root.iconPrefix + "close.svg"
                                sourceSize: Qt.size(22, 22)
                                opacity: removeHoverMouse.containsMouse ? 1.0 : 0.72
                            }
                            MouseArea {
                                id: removeHoverMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: function(mouse) {
                                    mouse.accepted = true
                                    if (root.workspaceController && root.workspaceController.removeProject !== undefined)
                                        root.workspaceController.removeProject(nodeItem.modelData.path)
                                }
                            }
                            ToolTip.visible: removeHoverMouse.containsMouse
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Remove from Projects (keeps files on disk)")
                        }
                    }
                }

                MouseArea {
                    id: rowClickArea
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.RightButton) {
                            root.contextPath = nodeItem.modelData.path
                            root.contextIsRoot = nodeItem.isRootProject
                            root.contextPinned = nodeItem.modelData.pinned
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
                    onDoubleClicked: {
                        if (nodeItem.modelData.hasChildren) {
                            root.toggleExpanded(nodeItem.modelData.path)
                        }
                    }
                }

                HoverHandler { id: nodeHover }

                ToolTip.visible: nodeHover.hovered && !splitHoverMouse.containsMouse && !removeHoverMouse.containsMouse
                ToolTip.delay: 700
                ToolTip.text: nodeItem.modelData.path
            }
        }
    }

    // 4. Clean Empty State when user has 0 opened projects
    Item {
        visible: root.projectItems.length === 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: projectsHeader.bottom
        anchors.bottom: undoBanner.visible ? undoBanner.top : parent.bottom
        anchors.margins: 10

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 8
            height: emptyCol.implicitHeight + 28
            radius: 9
            color: Theme.subtleSurface
            border.width: 1
            border.color: Theme.borderSubtle

            Column {
                id: emptyCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 6

                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No opened projects")
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Theme.emphasisFontWeight
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("Drop folders here or click Open folder above")
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: 11
                    lineHeight: 1.35
                }
            }
        }
    }

    // 5. Undo Manual Project Removal Toast inside Sidebar
    Rectangle {
        id: undoBanner
        visible: root.lastRemovedName.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.bottomMargin: 6
        height: 32
        radius: 7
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

    // 6. Right-click Context Menu for Projects & Sub-projects
    AppMenu {
        id: projectContextMenu
        AppMenuItem {
            text: qsTr("Open in split pane")
            shortcutText: root.macOS ? "⌥+Click" : "Alt+Click"
            enabled: root.canAddPane || root.paneCount > 1
            onTriggered: root.openFolder(root.contextPath, true)
        }
        AppMenuItem {
            visible: root.contextIsRoot
            height: visible ? implicitHeight : 0
            text: root.contextPinned ? qsTr("Unpin project") : qsTr("Pin project to top")
            onTriggered: {
                if (root.workspaceController && root.workspaceController.setProjectPinned !== undefined)
                    root.workspaceController.setProjectPinned(root.contextPath, !root.contextPinned)
            }
        }
        AppMenuItem {
            text: qsTr("Refresh subfolders")
            onTriggered: root.refreshNodeChildren(root.contextPath)
        }
        AppMenuItem {
            text: root.macOS ? qsTr("Reveal in Finder") : qsTr("Reveal in File Explorer")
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
            text: qsTr("Remove from Projects")
            onTriggered: {
                if (root.workspaceController && root.workspaceController.removeProject !== undefined)
                    root.workspaceController.removeProject(root.contextPath)
            }
        }
    }

    // 7. Drag-and-drop external folders directly onto sidebar to add as Projects
    DropArea {
        id: sidebarDropArea
        anchors.fill: parent
        property bool dragHovering: false
        onEntered: function(drag) {
            dragHovering = drag.source === null && drag.hasUrls
            if (dragHovering) drag.acceptProposedAction()
        }
        onExited: dragHovering = false
        onDropped: function(drop) {
            if (drop.source === null && drop.hasUrls && root.workspaceController &&
                    root.workspaceController.openDroppedUrls !== undefined) {
                root.workspaceController.openDroppedUrls(drop.urls, -1)
                drop.acceptProposedAction()
            }
            dragHovering = false
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 6
            visible: sidebarDropArea.dragHovering
            radius: 9
            color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.08)
            border.width: 2
            border.color: Theme.accent
            z: 30
        }
    }
}
