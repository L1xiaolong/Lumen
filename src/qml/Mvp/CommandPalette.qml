pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml
import "."

Popup {
    id: root
    objectName: "commandPalettePopup"

    property var controller: null
    property var workspaceController: null
    property var settingsController: null
    property bool navigatorVisible: true
    property bool smoothDisplay: true
    property string iconPrefix: Theme.iconPrefix
    property var modalParent: null

    property var allItems: []
    property var filteredItems: []
    property int selectedIndex: 0

    signal toggleNavigatorRequested()
    signal toggleSmoothDisplayRequested()
    signal newFolderRequested()
    signal imageResizeRequested()
    signal imageExportRequested()
    signal settingsRequested()

    parent: modalParent || Overlay.overlay
    modal: true
    dim: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    width: Math.min(560, Math.max(320, (parent ? parent.width : 1000) - 32))
    height: Math.min(440, 52 + (filteredItems.length > 0 ? Math.min(360, filteredItems.length * 40 + 12) : 72))
    x: Math.round(((parent ? parent.width : 1000) - width) / 2)
    y: Math.round((parent ? parent.height : 800) * 0.18)

    Overlay.modal: Rectangle {
        color: Theme.overlay
    }

    background: Rectangle {
        radius: 10
        color: Theme.raisedSurface
        border.width: Theme.popupBorderWidth
        border.color: Theme.borderStrong
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
    }

    function shortcutLabel(action, fallback) {
        if (!settingsController) return fallback
        const entries = settingsController.shortcutEntries || []
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].id === action) return entries[i].nativeSequence
        }
        return fallback
    }

    function pathLabel(path) {
        const parts = String(path).split(/[\\/]/)
        for (let i = parts.length - 1; i >= 0; --i) {
            if (parts[i].length > 0) return parts[i]
        }
        return String(path)
    }

    function buildItems() {
        const items = []
        const hasSelection = !!controller && controller.selectionCount > 0
        const hasSingleSelection = !!controller && controller.selectionCount === 1
        const canCompare = !!workspaceController && workspaceController.canCompare
        const canTransform = !!controller && controller.canTransform
        const canExport = !!controller && controller.exportableSelection && controller.exportableSelection.length > 0
        const canEditRaw = !!controller && controller.canEditRaw
        const paneCount = workspaceController && workspaceController.paneCount !== undefined ? workspaceController.paneCount : 1
        const canAddPane = !workspaceController || workspaceController.canAddPane === undefined ? true : workspaceController.canAddPane
        const hasDir = !!controller && controller.currentDirectory.length > 0

        // 1. Image actions (pinned to top when images are selected)
        if (hasSelection) {
            if (canCompare) {
                items.push({
                    id: "compare",
                    category: qsTr("Image"),
                    title: qsTr("Compare selected images"),
                    subtitle: "",
                    icon: "compare.svg",
                    shortcut: shortcutLabel("compare", "C"),
                    keywords: "compare duibi db 对比 比较",
                    action: function() { workspaceController.compareSelected() }
                })
            }
            items.push({
                id: "fullscreen",
                category: qsTr("Image"),
                title: qsTr("View full screen"),
                subtitle: "",
                icon: "fullscreen.svg",
                shortcut: "Space",
                keywords: "fullscreen quanping qp 全屏 查看 大图",
                action: function() { controller.openSelected() }
            })
            if (canTransform) {
                items.push({
                    id: "rotate_cw",
                    category: qsTr("Image"),
                    title: qsTr("Rotate 90° clockwise"),
                    subtitle: "",
                    icon: "rotate-cw-square.svg",
                    shortcut: "",
                    keywords: "rotate clockwise xuanzhuan xz 顺时针 旋转 90",
                    action: function() { controller.rotateSelectedClockwise() }
                })
                items.push({
                    id: "rotate_ccw",
                    category: qsTr("Image"),
                    title: qsTr("Rotate 90° counter-clockwise"),
                    subtitle: "",
                    icon: "rotate-ccw-square.svg",
                    shortcut: "",
                    keywords: "rotate counter clockwise nishizhen xz 逆时针 旋转 90",
                    action: function() { controller.rotateSelectedCounterClockwise() }
                })
                items.push({
                    id: "resize",
                    category: qsTr("Image"),
                    title: qsTr("Resize image…"),
                    subtitle: "",
                    icon: "image-resize.svg",
                    shortcut: "",
                    keywords: "resize tiaozheng daxiao tzdx 调整大小 缩放 尺寸",
                    action: function() { root.imageResizeRequested() }
                })
            }
            if (canExport) {
                items.push({
                    id: "export",
                    category: qsTr("Image"),
                    title: qsTr("Export as…"),
                    subtitle: "",
                    icon: "cover.svg",
                    shortcut: "",
                    keywords: "export daochu dc 导出 保存",
                    action: function() { root.imageExportRequested() }
                })
            }
            if (hasSingleSelection) {
                items.push({
                    id: "exif",
                    category: qsTr("Image"),
                    title: qsTr("Inspect EXIF & properties"),
                    subtitle: "",
                    icon: "exif.svg",
                    shortcut: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1)),
                    keywords: "exif properties info shuxing sx 属性 信息 参数",
                    action: function() { controller.showSelectedProperties() }
                })
            }
            if (canEditRaw) {
                items.push({
                    id: "raw_params",
                    category: qsTr("Image"),
                    title: qsTr("Edit RAW parameters"),
                    subtitle: "",
                    icon: "settings.svg",
                    shortcut: "",
                    keywords: "raw parameters bayer yuv canshu cs 参数",
                    action: function() { controller.editSelectedRawParameters() }
                })
            }
        }

        // 2. Quick Jump: Favorites & Recent folders
        const seenPaths = ({})
        const favorites = workspaceController && workspaceController.favoriteFolders ? workspaceController.favoriteFolders : []
        for (let i = 0; i < favorites.length; ++i) {
            const favPath = String(favorites[i])
            const key = Qt.platform.os === "windows" ? favPath.toLowerCase() : favPath
            if (seenPaths[key]) continue
            seenPaths[key] = true
            items.push({
                id: "fav:" + favPath,
                category: qsTr("Favorite"),
                title: pathLabel(favPath),
                subtitle: favPath,
                icon: "folder.svg",
                shortcut: "",
                keywords: "jump favorite shoucang sc 收藏 跳转 文件夹 " + favPath,
                action: function() { controller.openDirectory(favPath) }
            })
        }
        const recents = controller && controller.recentFolders ? controller.recentFolders : []
        for (let i = 0; i < recents.length; ++i) {
            const recPath = String(recents[i])
            const key = Qt.platform.os === "windows" ? recPath.toLowerCase() : recPath
            if (seenPaths[key]) continue
            seenPaths[key] = true
            items.push({
                id: "recent:" + recPath,
                category: qsTr("Recent"),
                title: pathLabel(recPath),
                subtitle: recPath,
                icon: "folder-open.svg",
                shortcut: "",
                keywords: "jump recent zuijin zj 最近 跳转 文件夹 " + recPath,
                action: function() { controller.openRecentDirectory(recPath) }
            })
        }

        // 3. View & Layout
        if (hasDir && paneCount <= 2) {
            items.push({
                id: "view_grid",
                category: qsTr("View"),
                title: qsTr("Switch to Grid view"),
                subtitle: "",
                icon: "grid.svg",
                shortcut: "",
                keywords: "grid view wangge wg 网格 视图",
                action: function() { workspaceController.setActiveDisplayMode(0) }
            })
        }
        if (hasDir) {
            items.push({
                id: "view_list",
                category: qsTr("View"),
                title: qsTr("Switch to List view"),
                subtitle: "",
                icon: "list.svg",
                shortcut: "",
                keywords: "list view liebiao lb 列表 视图",
                action: function() { workspaceController.setActiveDisplayMode(1) }
            })
        }
        if (hasDir && paneCount === 1) {
            items.push({
                id: "view_gallery",
                category: qsTr("View"),
                title: qsTr("Switch to Gallery view"),
                subtitle: "",
                icon: "gallery.svg",
                shortcut: "",
                keywords: "gallery view hualang hl 画廊 视图",
                action: function() { workspaceController.setActiveDisplayMode(2) }
            })
        }
        if (canAddPane) {
            items.push({
                id: "add_pane",
                category: qsTr("Layout"),
                title: qsTr("Add browser pane"),
                subtitle: "",
                icon: "folder-pane-plus.svg",
                shortcut: "",
                keywords: "add pane split chuangge cg 新增 窗格 分屏",
                action: function() { workspaceController.addFileManagerPane() }
            })
        }
        if (paneCount > 1 && workspaceController) {
            items.push({
                id: "close_pane",
                category: qsTr("Layout"),
                title: qsTr("Close current pane"),
                subtitle: "",
                icon: "close.svg",
                shortcut: "",
                keywords: "close pane guanbi chuangge gbcg 关闭 窗格",
                action: function() { workspaceController.closePane(workspaceController.activePaneIndex) }
            })
        }
        items.push({
            id: "toggle_sidebar",
            category: qsTr("Layout"),
            title: root.navigatorVisible ? qsTr("Hide sidebar") : qsTr("Show sidebar"),
            subtitle: "",
            icon: "sidebar.svg",
            shortcut: shortcutLabel("toggleNavigator", Qt.platform.os === "osx" ? "⌥⌘S" : "Ctrl+B"),
            keywords: "sidebar navigator cebianlan cbl 侧边栏 导航",
            action: function() { root.toggleNavigatorRequested() }
        })
        items.push({
            id: "toggle_smooth",
            category: qsTr("View"),
            title: root.smoothDisplay ? qsTr("Disable smooth display") : qsTr("Enable smooth display"),
            subtitle: "",
            icon: "smooth-display.svg",
            shortcut: "",
            keywords: "smooth display pinghua ph 平滑 显示 缩放",
            action: function() { root.toggleSmoothDisplayRequested() }
        })
        if (hasDir) {
            items.push({
                id: "new_folder",
                category: qsTr("Folder"),
                title: qsTr("New folder…"),
                subtitle: "",
                icon: "folder-plus.svg",
                shortcut: shortcutLabel("newFolder", Qt.platform.os === "osx" ? "⇧⌘N" : "Ctrl+Shift+N"),
                keywords: "new folder xinjian wenjianjia xjwjj 新建 文件夹",
                action: function() { root.newFolderRequested() }
            })
        }
        items.push({
            id: "open_folder",
            category: qsTr("Folder"),
            title: qsTr("Open folder…"),
            subtitle: "",
            icon: "folder-open.svg",
            shortcut: Qt.platform.os === "osx" && hasSelection &&
                      (!settingsController || settingsController.shortcutFor("openFolder") === "Ctrl+O") ? ""
                      : shortcutLabel("openFolder", Qt.platform.os === "osx" ? "⌘O" : "Ctrl+O"),
            keywords: "open folder dakai dk 打开 文件夹",
            action: function() { if (controller) controller.chooseDirectory() }
        })

        // Theme & Canvas Background
        if (settingsController) {
            items.push({
                id: "toggle_theme",
                category: qsTr("Appearance"),
                title: Theme.darkMode ? qsTr("Switch to Light theme") : qsTr("Switch to Dark theme"),
                subtitle: "",
                icon: Theme.darkMode ? "sun.svg" : "moon.svg",
                shortcut: "",
                keywords: "theme dark light zhuti shense qianse zt 主题 深色 浅色 暗黑",
                action: function() { settingsController.theme = Theme.darkMode ? "light" : "dark" }
            })
            const backgrounds = [
                { mode: "dark", label: qsTr("Canvas background: Dark gray"), kw: "canvas background dark gray shenhui sh 画布 背景 深灰" },
                { mode: "black", label: qsTr("Canvas background: Pure black"), kw: "canvas background black chunhei ch 画布 背景 纯黑" },
                { mode: "neutral", label: qsTr("Canvas background: Neutral gray"), kw: "canvas background neutral zhonghui zh 画布 背景 中灰" },
                { mode: "white", label: qsTr("Canvas background: Pure white"), kw: "canvas background white chunbai cb 画布 背景 纯白" }
            ]
            for (let i = 0; i < backgrounds.length; ++i) {
                const bg = backgrounds[i]
                items.push({
                    id: "bg_" + bg.mode,
                    category: qsTr("Appearance"),
                    title: bg.label,
                    subtitle: "",
                    icon: "panorama.svg",
                    shortcut: "",
                    keywords: bg.kw,
                    action: function() { settingsController.canvasBackground = bg.mode }
                })
            }
        }
        items.push({
            id: "settings",
            category: qsTr("Application"),
            title: qsTr("Open settings"),
            subtitle: "",
            icon: "settings.svg",
            shortcut: shortcutLabel("settings", Qt.platform.os === "osx" ? "⌘," : "Ctrl+,"),
            keywords: "settings preferences shezhi sz 设置 偏好",
            action: function() { root.settingsRequested() }
        })

        allItems = items
        applyFilter(paletteSearch.text)
    }

    function matchScore(query, item) {
        if (query.length === 0) return 1
        const q = query.toLowerCase()
        const haystack = (item.title + " " + item.subtitle + " " + item.category + " " + item.keywords).toLowerCase()
        const titleLower = item.title.toLowerCase()
        if (titleLower.indexOf(q) === 0) return 100
        if (titleLower.indexOf(q) >= 0) return 80
        if (haystack.indexOf(q) >= 0) return 60
        // Subsequence fuzzy match
        let qi = 0
        for (let hi = 0; hi < haystack.length && qi < q.length; ++hi) {
            if (haystack[hi] === q[qi]) qi++
        }
        return qi === q.length ? 30 : 0
    }

    function applyFilter(rawQuery) {
        const q = String(rawQuery || "").trim()
        if (q.length === 0) {
            filteredItems = allItems.slice(0)
            selectedIndex = 0
            return
        }
        const scored = []
        for (let i = 0; i < allItems.length; ++i) {
            const score = matchScore(q, allItems[i])
            if (score > 0) scored.push({ item: allItems[i], score: score })
        }
        scored.sort(function(a, b) { return b.score - a.score })
        const result = []
        for (let i = 0; i < scored.length; ++i) result.push(scored[i].item)
        filteredItems = result
        selectedIndex = 0
    }

    function executeItem(item) {
        if (!item || typeof item.action !== "function") return
        root.close()
        Qt.callLater(item.action)
    }

    onOpened: {
        paletteSearch.clear()
        buildItems()
        paletteSearch.forceActiveFocus()
    }

    contentItem: Column {
        anchors.fill: parent
        spacing: 0

        Item {
            width: parent.width
            height: 46

            Image {
                id: searchIcon
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                width: 15
                height: 15
                source: root.iconPrefix + "search.svg"
                sourceSize: Qt.size(30, 30)
                opacity: 0.7
            }

            TextField {
                id: paletteSearch
                objectName: "commandPaletteSearchField"
                anchors.left: searchIcon.right
                anchors.leftMargin: 10
                anchors.right: escBadge.left
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                height: 34
                placeholderText: qsTr("Type a command or jump to folder…")
                color: Theme.graphiteInk
                placeholderTextColor: Theme.faintInk
                selectionColor: Theme.primaryButton
                selectedTextColor: Theme.primaryButtonText
                font.family: Theme.uiFont
                font.pixelSize: 14
                verticalAlignment: TextInput.AlignVCenter
                background: Item {}
                onTextEdited: root.applyFilter(text)
                Keys.onUpPressed: function(event) {
                    if (root.filteredItems.length > 0)
                        root.selectedIndex = (root.selectedIndex - 1 + root.filteredItems.length) % root.filteredItems.length
                    commandList.positionViewAtIndex(root.selectedIndex, ListView.Contain)
                    event.accepted = true
                }
                Keys.onDownPressed: function(event) {
                    if (root.filteredItems.length > 0)
                        root.selectedIndex = (root.selectedIndex + 1) % root.filteredItems.length
                    commandList.positionViewAtIndex(root.selectedIndex, ListView.Contain)
                    event.accepted = true
                }
                Keys.onReturnPressed: function(event) {
                    if (root.filteredItems.length > 0 && root.selectedIndex >= 0 && root.selectedIndex < root.filteredItems.length)
                        root.executeItem(root.filteredItems[root.selectedIndex])
                    event.accepted = true
                }
                Keys.onEnterPressed: function(event) {
                    if (root.filteredItems.length > 0 && root.selectedIndex >= 0 && root.selectedIndex < root.filteredItems.length)
                        root.executeItem(root.filteredItems[root.selectedIndex])
                    event.accepted = true
                }
                Keys.onEscapePressed: function(event) {
                    root.close()
                    event.accepted = true
                }
            }

            Rectangle {
                id: escBadge
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                width: escText.implicitWidth + 12
                height: 20
                radius: 4
                color: Theme.paperWhite
                border.width: 1
                border.color: Theme.borderSubtle

                Text {
                    id: escText
                    anchors.centerIn: parent
                    text: "Esc"
                    color: Theme.faintInk
                    font.family: Theme.monoFont
                    font.pixelSize: 10
                }
            }
        }

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.borderSubtle
        }

        Item {
            width: parent.width
            height: root.height - 47

            Text {
                anchors.centerIn: parent
                visible: root.filteredItems.length === 0
                text: qsTr("No matching commands or folders")
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 13
            }

            ListView {
                id: commandList
                anchors.fill: parent
                anchors.topMargin: 6
                anchors.bottomMargin: 6
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                visible: root.filteredItems.length > 0
                model: root.filteredItems
                currentIndex: root.selectedIndex
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: Item {
                    id: rowItem
                    required property var modelData
                    required property int index
                    readonly property bool isSelected: index === root.selectedIndex
                    width: commandList.width
                    height: 40

                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        anchors.topMargin: 1
                        anchors.bottomMargin: 1
                        radius: 6
                        color: rowItem.isSelected ? Theme.explorerSelectionBg
                             : rowMouse.containsMouse ? Theme.softHover : "transparent"
                    }

                    Image {
                        id: itemIcon
                        x: 16
                        anchors.verticalCenter: parent.verticalCenter
                        width: 15
                        height: 15
                        source: root.iconPrefix + rowItem.modelData.icon
                        sourceSize: Qt.size(30, 30)
                        opacity: rowItem.isSelected ? 0.95 : 0.72
                    }

                    Row {
                        anchors.left: itemIcon.right
                        anchors.leftMargin: 10
                        anchors.right: itemShortcutBadge.visible ? itemShortcutBadge.left : categoryBadge.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 8

                        Text {
                            id: titleText
                            anchors.verticalCenter: parent.verticalCenter
                            text: rowItem.modelData.title
                            elide: Text.ElideRight
                            width: rowItem.modelData.subtitle.length > 0
                                   ? Math.min(implicitWidth, parent.width * 0.45) : parent.width
                            color: rowItem.isSelected ? Theme.accent : Theme.graphiteInk
                            font.family: Theme.uiFont
                            font.pixelSize: 13
                            font.weight: rowItem.isSelected ? Theme.emphasisFontWeight : Font.Normal
                        }

                        Text {
                            visible: rowItem.modelData.subtitle.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.max(0, parent.width - titleText.width - 8)
                            text: rowItem.modelData.subtitle
                            elide: Text.ElideMiddle
                            color: Theme.faintInk
                            font.family: Theme.uiFont
                            font.pixelSize: 11
                        }
                    }

                    Text {
                        id: categoryBadge
                        anchors.right: itemShortcutBadge.visible ? itemShortcutBadge.left : parent.right
                        anchors.rightMargin: itemShortcutBadge.visible ? 8 : 16
                        anchors.verticalCenter: parent.verticalCenter
                        text: rowItem.modelData.category
                        color: Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 11
                    }

                    Rectangle {
                        id: itemShortcutBadge
                        visible: rowItem.modelData.shortcut.length > 0
                        anchors.right: parent.right
                        anchors.rightMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        width: itemShortcutText.implicitWidth + 12
                        height: 20
                        radius: 4
                        color: Theme.paperWhite
                        border.width: 1
                        border.color: Theme.borderSubtle

                        Text {
                            id: itemShortcutText
                            anchors.centerIn: parent
                            text: rowItem.modelData.shortcut
                            color: Theme.mutedInk
                            font.family: Theme.monoFont
                            font.pixelSize: 11
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onEntered: root.selectedIndex = rowItem.index
                        onClicked: root.executeItem(rowItem.modelData)
                    }
                }
            }
        }
    }
}
