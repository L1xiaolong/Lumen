pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

Rectangle {
    id: root
    objectName: "browserPane-" + paneIndex
    required property var controller
    required property var workspaceController
    required property int paneIndex
    property var settingsController: null
    readonly property bool multiplePanes: workspaceController.paneCount !== undefined && workspaceController.paneCount > 1
    property bool active: workspaceController.activePaneIndex === paneIndex
    property bool contentInteractionEnabled: true
    property string iconPrefix: Theme.iconPrefix
    property int displayMode: controller.displayMode
    readonly property bool detailsMode: displayMode === 1
    property bool smoothDisplay: true
    property bool sidebarVisible: true
    property bool inspectorVisible: false
    property bool rawInspectorHint: false
    property bool topToolbarVisible: false
    property real captionButtonsWidth: 0
    property string openFolderShortcutText: ""
    property string navigatorShortcutText: ""
    property string compareShortcutText: "C"
    signal smoothDisplayToggled(bool enabled)
    signal newFolderRequested
    signal imageResizeRequested()
    signal imageExportRequested()
    signal toggleSidebarRequested()
    signal openFolderRequested()
    signal addPaneRequested()
    signal sortMenuRequested()
    signal inspectorToggleRequested()
    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()

    color: Theme.canvasSurface
    border.width: 0
    clip: true

    function activate() { workspaceController.activatePane(paneIndex) }

    function resizeThumbnails(delta, position) {
        const width = Math.max(144, Math.min(320, controller.gridCellWidth + delta))
        if (width === controller.gridCellWidth) return
        // Keep the file under the pointer near the same vertical position on reflow.
        contactSheet.cancelFlick()
        const point = position === undefined ? Qt.point(0, 0) : position
        const row = Math.max(0, (contactSheet.contentY + point.y - contactSheet.originY) / contactSheet.cellHeight)
        const hitIndex = contactSheet.indexAt(point.x + contactSheet.contentX, point.y + contactSheet.contentY)
        const index = hitIndex >= 0 ? hitIndex : Math.floor(row) * contactSheet.gridColumns
        const fraction = row - Math.floor(row)
        activate()
        controller.gridCellWidth = width
        contactSheet.forceLayout()
        contactSheet.contentY = contactSheet.originY + Math.max(0, Math.min(
            (Math.floor(index / contactSheet.gridColumns) + fraction) * contactSheet.cellHeight - point.y,
            contactSheet.contentHeight - contactSheet.height))
        thumbnailSizeFeedback.restart()
    }

    Timer { id: thumbnailSizeFeedback; interval: 1200 }

    PaneHeader {
        id: paneHeader
        onNewFolderRequested: root.newFolderRequested()
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        controller: root.controller
        workspaceController: root.workspaceController
        paneIndex: root.paneIndex
        settingsController: root.settingsController
        searchReturnTarget: contactSheet
        iconPrefix: root.iconPrefix
        sidebarVisible: root.sidebarVisible
        inspectorVisible: root.inspectorVisible
        rawInspectorHint: root.rawInspectorHint
        topToolbarVisible: root.topToolbarVisible
        captionButtonsWidth: root.captionButtonsWidth
        openFolderShortcutText: root.openFolderShortcutText
        navigatorShortcutText: root.navigatorShortcutText
        compareShortcutText: root.compareShortcutText
        onToggleSidebarRequested: root.toggleSidebarRequested()
        onOpenFolderRequested: root.openFolderRequested()
        onAddPaneRequested: root.addPaneRequested()
        onSortMenuRequested: root.sortMenuRequested()
        onInspectorToggleRequested: root.inspectorToggleRequested()
        onAboutRequested: root.aboutRequested()
        onSettingsRequested: function(section) { root.settingsRequested(section) }
        onCheckForUpdatesRequested: root.checkForUpdatesRequested()
    }

    Loader {
        id: blankStateLoader
        active: root.controller.currentDirectory.length === 0
        visible: active
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom
        sourceComponent: Component {
            Item {
                id: blankState
                anchors.fill: parent

        readonly property var openPaneDirs: root.workspaceController && root.workspaceController.paneDirectories !== undefined
            ? root.workspaceController.paneDirectories : []
        readonly property var projectSuggestions: {
            const list = root.workspaceController && root.workspaceController.projects !== undefined
                ? root.workspaceController.projects : []
            const openSet = ({})
            for (let j = 0; j < openPaneDirs.length; ++j) {
                const p = String(openPaneDirs[j].path || "")
                if (p.length > 0) openSet[PlatformInfo.canonicalPathKey(p)] = true
            }
            const out = []
            for (let i = 0; i < list.length && out.length < 6; ++i) {
                const sp = String(list[i].path || "")
                const key = PlatformInfo.canonicalPathKey(sp)
                if (!openSet[key]) out.push(list[i])
            }
            return out
        }
        readonly property var recentList: {
            const raw = root.controller.recentFolders || []
            const openSet = ({})
            for (let j = 0; j < openPaneDirs.length; ++j) {
                const p = String(openPaneDirs[j].path || "")
                if (p.length > 0) openSet[PlatformInfo.canonicalPathKey(p)] = true
            }
            const out = []
            for (let i = 0; i < raw.length && out.length < 5; ++i) {
                const sp = String(raw[i] || "")
                const key = PlatformInfo.canonicalPathKey(sp)
                if (sp.length > 0 && !openSet[key]) out.push(sp)
            }
            return out
        }

        function folderBaseName(path) {
            const parts = String(path).split(/[\\/]/)
            for (let i = parts.length - 1; i >= 0; --i) {
                if (parts[i].length > 0) return parts[i]
            }
            return String(path)
        }

        function submitBlankPath() {
            const raw = blankPathField.text.trim()
            if (raw.length === 0) return
            root.activate()
            const err = root.controller.navigateToTypedPath(raw)
            blankPathError.text = err
            if (err.length === 0) blankPathField.text = ""
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.activate()
        }

        Flickable {
            anchors.fill: parent
            contentWidth: width
            contentHeight: Math.max(height, quickLaunchColumn.implicitHeight + 48)
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: quickLaunchColumn
                anchors.centerIn: parent
                width: Math.min(parent.width - 40, root.multiplePanes ? 380 : 540)
                spacing: 14

                // Header
                Column {
                    width: parent.width
                    spacing: 4
                    Text {
                        width: parent.width
                        text: blankDropArea.containsDrag
                              ? qsTr("Drop to open here")
                              : root.multiplePanes
                                ? qsTr("Choose a folder for Pane %1").arg(root.paneIndex + 1)
                                : qsTr("Open a folder to browse or compare")
                        horizontalAlignment: root.multiplePanes ? Text.AlignHCenter : Text.AlignLeft
                        wrapMode: Text.Wrap
                        color: Theme.graphiteInk
                        font.family: Theme.uiFont
                        font.pixelSize: root.multiplePanes ? 14 : 16
                        font.weight: Font.DemiBold
                    }
                    Text {
                        width: parent.width
                        text: root.multiplePanes
                              ? qsTr("Pick a project, paste a path, or drop a folder here")
                              : qsTr("Paste a path, drop 1–4 folders to split-compare, or pick a project")
                        horizontalAlignment: root.multiplePanes ? Text.AlignHCenter : Text.AlignLeft
                        wrapMode: Text.Wrap
                        color: Theme.mutedInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                    }
                }

                // Direct Path Paste Input
                Column {
                    width: parent.width
                    spacing: 4
                    Rectangle {
                        width: parent.width
                        height: 36
                        radius: 8
                        color: Theme.subtleSurface
                        border.width: 1
                        border.color: blankPathField.activeFocus ? Theme.accent : Theme.borderStrong

                        TextField {
                            id: blankPathField
                            objectName: "blankPanePathField-" + root.paneIndex
                            anchors.left: parent.left
                            anchors.right: blankPathGoBtn.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: 10
                            anchors.rightMargin: 6
                            placeholderText: qsTr("Paste a folder path and press Enter…")
                            color: Theme.graphiteInk
                            placeholderTextColor: Theme.faintInk
                            font.family: Theme.monoFont
                            font.pixelSize: 12
                            verticalAlignment: TextInput.AlignVCenter
                            background: Item {}
                            onTextEdited: blankPathError.text = ""
                            onAccepted: blankState.submitBlankPath()
                        }

                        Button {
                            id: blankPathGoBtn
                            anchors.right: parent.right
                            anchors.rightMargin: 4
                            anchors.verticalCenter: parent.verticalCenter
                            height: 26
                            leftPadding: 10
                            rightPadding: 10
                            hoverEnabled: true
                            onClicked: blankState.submitBlankPath()
                            background: Rectangle {
                                radius: 5
                                color: blankPathGoBtn.hovered ? Theme.pressedSurface : Theme.softHover
                            }
                            contentItem: Text {
                                text: qsTr("Open")
                                color: Theme.graphiteInk
                                font.family: Theme.uiFont
                                font.pixelSize: 12
                                font.weight: Theme.emphasisFontWeight
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                    Text {
                        id: blankPathError
                        visible: text.length > 0
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: Theme.danger
                        font.family: Theme.uiFont
                        font.pixelSize: 11
                    }
                }

                // Opened Projects Quick-Pick (clean curated projects, zero sibling repo clutter)
                Column {
                    visible: blankState.projectSuggestions.length > 0
                    width: parent.width
                    spacing: 6
                    Text {
                        text: qsTr("Projects")
                        color: Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 11
                        font.weight: Font.Medium
                    }
                    Repeater {
                        model: blankState.projectSuggestions
                        delegate: Button {
                            id: projPickBtn
                            required property var modelData
                            width: parent.width
                            height: 36
                            padding: 0
                            hoverEnabled: true
                            onClicked: {
                                root.activate()
                                root.controller.openDirectory(projPickBtn.modelData.path)
                            }
                            background: Rectangle {
                                radius: 8
                                color: projPickBtn.hovered ? Theme.softHover : Theme.subtleSurface
                                border.width: 1
                                border.color: projPickBtn.hovered ? Theme.borderStrong : Theme.borderSubtle
                            }
                            contentItem: Item {
                                Image {
                                    x: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 15; height: 15
                                    source: root.iconPrefix + "folder.svg"
                                    sourceSize: Theme.iconSourceSize(15, 15, Screen.devicePixelRatio)
                                    opacity: 0.78
                                }
                                Text {
                                    x: 32
                                    width: parent.width - 78
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: projPickBtn.modelData.name
                                    elide: Text.ElideRight
                                    color: Theme.graphiteInk
                                    font.family: Theme.uiFont
                                    font.pixelSize: 13
                                    font.weight: Theme.emphasisFontWeight
                                }
                                Text {
                                    anchors.right: parent.right
                                    anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("Open →")
                                    color: root.multiplePanes ? Theme.paneSecondaryAccent : Theme.accent
                                    font.family: Theme.uiFont
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                }
                            }
                        }
                    }
                }

                // Recent Folders Quick Chips
                Column {
                    visible: blankState.recentList.length > 0
                    width: parent.width
                    spacing: 6
                    Text {
                        text: qsTr("Recent folders")
                        color: Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 11
                        font.weight: Font.Medium
                    }
                    Flow {
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: blankState.recentList
                            delegate: Button {
                                id: recChip
                                required property string modelData
                                height: 30
                                leftPadding: 10
                                rightPadding: 10
                                hoverEnabled: true
                                ToolTip.visible: hovered
                                ToolTip.delay: 450
                                ToolTip.text: modelData
                                onClicked: {
                                    root.activate()
                                    root.controller.openRecentDirectory(recChip.modelData)
                                }
                                background: Rectangle {
                                    radius: 7
                                    color: recChip.hovered ? Theme.softHover : Theme.subtleSurface
                                    border.width: 1
                                    border.color: recChip.hovered ? Theme.borderStrong : Theme.borderSubtle
                                }
                                contentItem: Row {
                                    spacing: 6
                                    Image {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 13; height: 13
                                        source: root.iconPrefix + "folder.svg"
                                        sourceSize: Theme.iconSourceSize(13, 13, Screen.devicePixelRatio)
                                        opacity: 0.72
                                    }
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: blankState.folderBaseName(recChip.modelData)
                                        color: Theme.graphiteInk
                                        font.family: Theme.uiFont
                                        font.pixelSize: 12
                                    }
                                }
                            }
                        }
                    }
                }

                // Browse local folder button
                Row {
                    spacing: 8
                    SettingsButton {
                        text: qsTr("Choose folder…")
                        primary: true
                        onClicked: {
                            root.activate()
                            root.controller.chooseDirectory()
                        }
                    }
                }
            }
        }

        DropArea {
            id: blankDropArea
            anchors.fill: parent
            onEntered: function(drag) {
                if (drag.hasUrls && !drag.source && !root.controller.isInternalFileDrag(drag.urls)) {
                    root.activate()
                    drag.acceptProposedAction()
                } else drag.accepted = false
            }
            onDropped: function(drop) {
                if (drop.hasUrls && !drop.source && !root.controller.isInternalFileDrag(drop.urls)) {
                    if (root.workspaceController && root.workspaceController.openDroppedUrls !== undefined)
                        root.workspaceController.openDroppedUrls(drop.urls, root.paneIndex)
                    else
                        root.controller.openDroppedUrls(drop.urls)
                    drop.acceptProposedAction()
                }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 10
                visible: blankDropArea.containsDrag
                radius: 8
                color: Theme.dropHighlightOverlay
                border.color: Theme.dropHighlightBorder
                border.width: 2
            }
        }
            }
        }
    }

    FileDropArea {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom
        controller: root.controller
        directory: root.controller.currentDirectory
        showDropLabel: true
        enabled: root.contentInteractionEnabled && directory.length > 0
        onHoveringChanged: if (hovering) root.activate()
    }

    Column {
        objectName: "paneLoadingState"
        z: 2
        anchors.centerIn: contactSheet
        width: Math.min(contactSheet.width - 32, 320)
        visible: contactSheet.visible && contactSheet.count === 0 && !!root.controller.scanning
        spacing: 10

        Text {
            width: parent.width
            text: qsTr("Scanning folder…")
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: 13
        }
    }

    Column {
        objectName: "paneEmptyState"
        z: 2
        anchors.centerIn: contactSheet
        width: Math.min(contactSheet.width - 32, 360)
        visible: contactSheet.visible && contactSheet.count === 0 && !root.controller.scanning
        spacing: 12

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 48
            height: 48
            radius: 12
            color: Theme.accentSurface
            border.width: 1
            border.color: Theme.borderSubtle
            Image {
                anchors.centerIn: parent
                width: 22
                height: 22
                source: Theme.iconPrefix + (root.controller.filterText.length > 0 ? "search.svg" : "folder-open.svg")
                sourceSize: Theme.iconSourceSize(22, 22, Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectFit
                opacity: 0.85
            }
        }
        Text {
            objectName: "paneEmptyMessage"
            width: parent.width
            readonly property bool formatFiltered: (root.controller.formatFilter || "all") !== "all"
            text: subfolderStrip.visible ? qsTr("Open a subfolder above to browse its images")
                  : root.controller.filterText.length > 0
                  ? qsTr("No files match “%1”").arg(root.controller.filterText)
                  : formatFiltered
                    ? qsTr("No matching images for this format filter")
                    : qsTr("No supported images in this folder\nChoose another folder or drop images here")
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: 13
            lineHeight: 1.45
        }
        SettingsButton {
            objectName: "clearEmptySearchButton"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: root.controller.filterText.length > 0 || (root.controller.formatFilter || "all") !== "all"
            text: root.controller.filterText.length > 0 ? qsTr("Clear search") : qsTr("Show all formats")
            onClicked: {
                root.activate()
                root.controller.setFilterText("")
                if (root.controller.setFormatFilter !== undefined)
                    root.controller.setFormatFilter("all")
            }
        }
        SettingsButton {
            objectName: "emptyOpenFolderButton"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: root.controller.filterText.length === 0 && (root.controller.formatFilter || "all") === "all"
            text: qsTr("Open folder…")
            onClicked: {
                root.activate()
                root.controller.chooseDirectory()
            }
        }
    }

    // Grid mode keeps folders in a separate strip above the images.
    Rectangle {
        id: subfolderStrip
        function revealSelection() {
            if (!visible || root.controller.selectedPaths.length !== 1) return
            const path = root.controller.selectedPaths[0]
            const index = subfolders.findIndex(folder => folder.path === path)
            const chip = index < 0 ? null : subfolderRepeater.itemAt(index)
            if (!chip) return
            const first = subfolderFlick.contentX
            const last = first + subfolderFlick.width
            if (chip.x < first) subfolderFlick.contentX = chip.x
            else if (chip.x + chip.width > last)
                subfolderFlick.contentX = chip.x + chip.width - subfolderFlick.width
        }
        onSubfoldersChanged: Qt.callLater(revealSelection)
        Connections {
            target: root.controller
            function onSelectionChanged() { Qt.callLater(subfolderStrip.revealSelection) }
        }
        objectName: "paneSubfolderStrip-" + root.paneIndex
        readonly property var allSubfolders: root.controller && root.controller.currentSubfolders !== undefined
            ? root.controller.currentSubfolders : []
        readonly property var subfolders: {
            const query = root.controller ? String(root.controller.filterText || "").trim().toLowerCase() : ""
            if (query.length === 0) return allSubfolders
            return allSubfolders.filter(function(item) {
                return String(item.name || "").toLowerCase().indexOf(query) >= 0
            })
        }
        visible: root.displayMode === 0 && root.controller.currentDirectory.length > 0
                 && subfolders.length > 0
                 && (root.controller.formatFilter || "all") === "all"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        height: visible ? 40 : 0
        color: Theme.canvasSurface
        z: 2

        Flickable {
            id: subfolderFlick
            acceptedButtons: Qt.NoButton
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            contentWidth: subfolderRow.implicitWidth
            contentHeight: height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.HorizontalFlick

            WheelHandler {
                enabled: root.contentInteractionEnabled && subfolderFlick.contentWidth > subfolderFlick.width
                onWheel: function(wheel) {
                    const delta = Math.abs(wheel.angleDelta.x) > Math.abs(wheel.angleDelta.y)
                                  ? wheel.angleDelta.x : wheel.angleDelta.y
                    if (delta === 0) return
                    const maxX = Math.max(0, subfolderFlick.contentWidth - subfolderFlick.width)
                    subfolderFlick.contentX = Math.max(0, Math.min(maxX, subfolderFlick.contentX - delta * 0.75))
                    wheel.accepted = true
                }
            }

            Row {
                id: subfolderRow
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Folders")
                    color: Theme.faintInk
                    font.family: Theme.uiFont
                    font.pixelSize: 11
                    rightPadding: 2
                }

                Repeater {
                    id: subfolderRepeater
                    model: subfolderStrip.subfolders
                    delegate: Rectangle {
                        id: subChip
                        required property var modelData
                        anchors.verticalCenter: parent.verticalCenter
                        width: subChipRow.implicitWidth + 18
                        height: 28
                        radius: 7
                        readonly property bool selected: root.controller.selectedPaths.includes(modelData.path)
                        DragHandler {
                            target: null
                            enabled: root.contentInteractionEnabled
                            acceptedButtons: Qt.LeftButton
                            onActiveChanged: {
                                if (!active) return
                                if (!subChip.selected)
                                    root.workspaceController.selectPath(root.paneIndex, subChip.modelData.path, false, false)
                                root.controller.startFileDrag(subChip.modelData.path, Qt.size(0, 0), Qt.point(0, 0))
                            }
                        }
                        color: selected || subDrop.hovering ? Theme.accentSurface
                             : subMouse.pressed ? Theme.pressedSurface
                             : subMouse.containsMouse ? Theme.softHover : Theme.subtleSurface
                        border.width: 1
                        border.color: selected || subDrop.hovering ? Theme.accent
                                    : subMouse.containsMouse ? Theme.borderStrong : Theme.borderSubtle

                        Row {
                            id: subChipRow
                            anchors.centerIn: parent
                            spacing: 6
                            Image {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 13; height: 13
                                source: root.iconPrefix + "folder.svg"
                                sourceSize: Theme.iconSourceSize(13, 13, Screen.devicePixelRatio)
                                opacity: 0.72
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                readonly property string renamePath: root.active ? subChip.modelData.path : ""
                                text: subChip.modelData.name
                                color: Theme.graphiteInk
                                font.family: Theme.uiFont
                                font.pixelSize: 12
                                font.weight: Theme.emphasisFontWeight
                            }
                        }

                        ToolTip.visible: subMouse.containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: subChip.modelData.name + " · " + (PlatformInfo.isMacOS
                            ? qsTr("Click to open · ⌥+Click for split pane")
                            : qsTr("Click to open · Alt+Click for split pane"))

                        MouseArea {
                            id: subMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: Qt.PointingHandCursor
                            onClicked: function(mouse) {
                                root.activate()
                                if (mouse.button === Qt.RightButton) {
                                    if (!subChip.selected)
                                        root.workspaceController.selectPath(root.paneIndex, subChip.modelData.path, false, false)
                                    subChipMenu.itemPath = subChip.modelData.path
                                    const pt = subChip.mapToItem(root, mouse.x, mouse.y)
                                    subChipMenu.popup(pt.x, pt.y)
                                    return
                                }
                                if (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) {
                                    root.workspaceController.selectPath(root.paneIndex, subChip.modelData.path, false, true)
                                } else if ((mouse.modifiers & Qt.AltModifier) && root.workspaceController &&
                                        root.workspaceController.openDirectoryInNewPane !== undefined) {
                                    root.workspaceController.openDirectoryInNewPane(subChip.modelData.path)
                                } else {
                                    root.controller.openDirectory(subChip.modelData.path)
                                }
                            }
                        }

                        FileDropArea {
                            id: subDrop
                            enabled: root.contentInteractionEnabled
                            anchors.fill: parent
                            controller: root.controller
                            directory: subChip.modelData.path
                        }
                    }
                }
            }
        }
    }


    QtObject {
        id: browserDetailsColumns
        readonly property int rowHeight: PlatformInfo.listRowHeight
        readonly property int scrollbarGutter: 12
        readonly property int availableWidth: Math.max(0, contactSheet.width - scrollbarGutter)
        readonly property int defaultResolutionWidth: availableWidth >= 460 ? 104 : 0
        readonly property int defaultDateWidth: availableWidth >= 340 ? 132 : 0
        readonly property int defaultTypeWidth: availableWidth >= 260 ? 72 : 0
        readonly property int defaultSizeWidth: availableWidth >= 300 ? 82 : 0
        readonly property int defaultNameWidth: Math.max(140, availableWidth - defaultResolutionWidth - defaultDateWidth - defaultTypeWidth - defaultSizeWidth)
        readonly property int nameWidth: preferredWidth(0, defaultNameWidth)
        readonly property int resolutionWidth: defaultResolutionWidth > 0 ? preferredWidth(4, defaultResolutionWidth) : 0
        readonly property int dateWidth: defaultDateWidth > 0 ? preferredWidth(1, defaultDateWidth) : 0
        readonly property int typeWidth: defaultTypeWidth > 0 ? preferredWidth(3, defaultTypeWidth) : 0
        readonly property int sizeWidth: defaultSizeWidth > 0 ? preferredWidth(2, defaultSizeWidth) : 0
        readonly property int width: Math.max(availableWidth, nameWidth + resolutionWidth + dateWidth + typeWidth + sizeWidth)
        readonly property bool overflowing: width > availableWidth
        property int resizingColumn: -1
        property int resizingWidth: 0

        function preferredWidth(column, defaultWidth) {
            return resizingColumn === column ? resizingWidth
                                             : root.controller.detailsColumnWidths[column] ?? defaultWidth
        }
    }

    Rectangle {
        id: detailsHeader
        objectName: "fileDetailsHeader"
        visible: root.detailsMode && root.controller.currentDirectory.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        height: 28
        color: Theme.canvasSurface

        Item {
            x: contactSheet.x
            width: contactSheet.width
            height: parent.height - 1
            clip: true

            Item {
                x: -contactSheet.contentX
                width: browserDetailsColumns.width + browserDetailsColumns.scrollbarGutter
                height: parent.height
                Row {
                    height: parent.height
                    DetailsColumnHeader { id: nameHeader; width: browserDetailsColumns.nameWidth; sortMode: 0; text: qsTr("Name"); textLeftMargin: 56 }
                    Item {
                        id: resolutionHeader
                        visible: browserDetailsColumns.resolutionWidth > 0
                        width: browserDetailsColumns.resolutionWidth
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            text: qsTr("Resolution")
                            color: Theme.mutedInk
                            font.family: Theme.uiFont
                            font.pixelSize: 12
                            font.weight: Theme.emphasisFontWeight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    DetailsColumnHeader { id: typeHeader; width: browserDetailsColumns.typeWidth; sortMode: 3; text: qsTr("Format") }
                    DetailsColumnHeader { id: sizeHeader; width: browserDetailsColumns.sizeWidth; sortMode: 2; text: qsTr("Size"); alignRight: true }
                    DetailsColumnHeader { id: dateHeader; width: browserDetailsColumns.dateWidth; sortMode: 1; text: qsTr("Date modified") }
                }
                DetailsColumnGrip { column: nameHeader; columnKey: 0; minimumWidth: 120 }
                DetailsColumnGrip { column: resolutionHeader; columnKey: 4; minimumWidth: 76 }
                DetailsColumnGrip { column: typeHeader; columnKey: 3; minimumWidth: 56 }
                DetailsColumnGrip { column: sizeHeader; columnKey: 2; minimumWidth: 64 }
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

    component DetailsColumnHeader: Button {
        id: headerButton
        required property int sortMode
        property bool alignRight: false
        property int textLeftMargin: 8
        readonly property bool sorted: root.controller.sortMode === sortMode
        objectName: "fileDetailsColumn-" + sortMode
        height: parent.height
        visible: width > 0
        enabled: root.contentInteractionEnabled
        focusPolicy: Qt.TabFocus
        padding: 0
        hoverEnabled: true
        Accessible.description: !sorted ? "" : root.controller.sortDescending ? qsTr("Descending") : qsTr("Ascending")
        onClicked: {
            root.activate()
            root.controller.sortByColumn(sortMode)
        }

        background: Rectangle {
            color: headerButton.down ? Theme.pressedSurface
                                     : headerButton.hovered ? Theme.softHover
                                     : headerButton.sorted ? Theme.paperWhite : "transparent"
            border.width: headerButton.visualFocus ? 1 : 0
            border.color: Theme.keyboardFocus
        }
        contentItem: Item {
            Text {
                anchors.fill: parent
                anchors.leftMargin: headerButton.textLeftMargin
                anchors.rightMargin: sortArrow.visible ? 20 : 8
                text: headerButton.text
                color: headerButton.sorted ? Theme.graphiteInk : Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: Theme.captionFontSize
                font.weight: Theme.emphasisFontWeight
                horizontalAlignment: headerButton.alignRight ? Text.AlignRight : Text.AlignLeft
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
            Image {
                id: sortArrow
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                width: 12
                height: 12
                visible: headerButton.sorted
                source: visible ? root.iconPrefix + "chevron-down.svg" : ""
                sourceSize: Theme.iconSourceSize(12, 12, Screen.devicePixelRatio)
                rotation: root.controller.sortDescending ? 0 : 180
            }
        }
    }

    component DetailsColumnGrip: MouseArea {
        id: grip
        required property Item column
        required property int columnKey
        required property int minimumWidth
        property real startX
        property int startWidth
        objectName: "fileDetailsGrip-" + columnKey
        x: column.x + column.width - width / 2
        width: 10
        height: parent.height
        visible: column.visible
        enabled: root.contentInteractionEnabled
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.SplitHCursor

        Rectangle {
            anchors.centerIn: parent
            width: 1
            height: parent.height - 10
            color: grip.pressed ? Theme.accent : grip.containsMouse ? Theme.mutedInk : Theme.opticalGray
        }

        onPressed: function(mouse) {
            root.activate()
            startX = mapToItem(detailsHeader, mouse.x, mouse.y).x
            startWidth = column.width
        }
        onPositionChanged: function(mouse) {
            if (!pressed) return
            const delta = Math.round(mapToItem(detailsHeader, mouse.x, mouse.y).x - startX)
            browserDetailsColumns.resizingWidth = Math.max(minimumWidth, startWidth + delta)
            browserDetailsColumns.resizingColumn = columnKey
        }
        onReleased: {
            if (browserDetailsColumns.resizingColumn === columnKey && column.width !== startWidth)
                root.controller.setDetailsColumnWidth(columnKey, column.width)
            browserDetailsColumns.resizingColumn = -1
        }
        onDoubleClicked: {
            browserDetailsColumns.resizingColumn = -1
            root.controller.setDetailsColumnWidth(columnKey, 0)
        }
        onCanceled: browserDetailsColumns.resizingColumn = -1
    }

    GridView {
        id: contactSheet
        acceptedButtons: Qt.NoButton
        objectName: "paneContactSheet-" + root.paneIndex
        visible: root.controller.currentDirectory.length > 0
        z: 1
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: root.detailsMode ? detailsHeader.bottom
                   : subfolderStrip.visible ? subfolderStrip.bottom : paneHeader.bottom
        anchors.bottom: parent.bottom
        anchors.margins: 14
        anchors.leftMargin: root.detailsMode ? 8 : 14
        anchors.rightMargin: root.detailsMode ? 4 : 14
        anchors.topMargin: root.detailsMode ? 0 : (subfolderStrip.visible ? 4 : 12)
        anchors.bottomMargin: root.detailsMode ? (browserDetailsColumns.overflowing ? detailsScrollBar.height : 0) : 0
        footer: Item {
            width: 1
            height: root.workspaceController && root.workspaceController.workspaceSelectionCount > 0 ? 74 : 12
        }
        clip: true
        model: root.controller.thumbnails
        // Choose the closest density instead of always stretching fewer, larger cards.
        // Keep cards at least 144px wide when the pane has room for that minimum.
        readonly property int gridColumns: Math.max(1, Math.min(
            Math.floor((width + 12) / 156),
            Math.round((width + 12) / (Math.max(144, root.controller.gridCellWidth) + 12))))
        readonly property int visualCellWidth: Math.max(1, Math.floor(width / gridColumns) - 12)
        // The details grid stays one column wide while its rows can extend past the viewport.
        contentWidth: root.detailsMode ? browserDetailsColumns.width + browserDetailsColumns.scrollbarGutter : -1
        cellWidth: root.detailsMode ? width : Math.floor(width / gridColumns)
        cellHeight: root.detailsMode ? browserDetailsColumns.rowHeight
                                     : Math.round(visualCellWidth * 0.75) + 52
        boundsBehavior: Flickable.StopAtBounds
        interactive: root.contentInteractionEnabled
        reuseItems: true
        cacheBuffer: Math.round(Math.max(0, height) * 0.5)
        keyNavigationEnabled: root.active
        activeFocusOnTab: true
        onContentYChanged: if (!moving) root.controller.rememberViewportScroll(contentY)
        onMovementEnded: root.controller.rememberViewportScroll(contentY)
        Component.onCompleted: tryRestoreStartupScroll()
        Connections {
            target: root.controller
            function onContentSettled() { contactSheet.tryRestoreStartupScroll() }
            function onViewedImageSelected(path) {
                if (!contactSheet.visible)
                    return
                const index = root.controller.thumbnailIndexForPath(path)
                if (index < 0)
                    return
                contactSheet.cancelFlick()
                contactSheet.currentIndex = index
                contactSheet.positionViewAtIndex(index, GridView.Contain)
            }
        }
        // Restore exactly once per launch, for the startup folder. Whichever arrives later
        // wins: the asynchronously composed pane, or the settle signal of its content.
        function tryRestoreStartupScroll() {
            if (contactSheet.count === 0 || !contactSheet.atYBeginning) return
            const saved = root.controller.consumeSavedViewportScroll()
            if (saved <= 0) return
            contactSheet.cancelFlick()
            contactSheet.forceLayout()
            const maximum = Math.max(contactSheet.originY,
                                      contactSheet.contentHeight - contactSheet.height)
            contactSheet.contentY = Math.max(contactSheet.originY, Math.min(saved, maximum))
        }
        property bool keyboardNavigating: false
        property bool keyboardSelectPending: false
        property bool keyboardExtendSelection: false
        property bool keyboardKeepSelection: false
        readonly property bool keyboardFocusVisible: activeFocus && keyboardNavigating
        readonly property var currentCell: currentItem
        function cellAt(x: real, y: real) : var {
            return itemAt(x + contentX, y + contentY)
        }
        function applyPendingKeyboardSelection() {
            const cell = currentCell
            if (!keyboardSelectPending || !cell || !cell.fileTile)
                return
            const keepOnly = keyboardKeepSelection
            const extend = keyboardExtendSelection
            keyboardSelectPending = false
            keyboardExtendSelection = false
            keyboardKeepSelection = false
            positionViewAtIndex(currentIndex, GridView.Contain)
            if (!keepOnly)
                root.workspaceController.selectPath(root.paneIndex, cell.fileTile.path, extend, false)
        }
        function isBlankAt(x, y) {
            const cell = cellAt(x, y)
            return !cell || !cell.containsThumbnailPoint(x, y)
        }
        onActiveFocusChanged: {
            keyboardNavigating = activeFocus
            if (!activeFocus)
                keyboardSelectPending = false
        }
        onCurrentItemChanged: applyPendingKeyboardSelection()
        Keys.onPressed: function(event) {
            if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].indexOf(event.key) >= 0) {
                keyboardNavigating = true
                root.activate()
                const keepOnly = Boolean((event.modifiers & Qt.ControlModifier) || (event.modifiers & Qt.MetaModifier))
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
                Qt.callLater(function() { contactSheet.keyboardSelectPending = false })
                event.accepted = false
            } else if ((event.key === Qt.Key_Space || (PlatformInfo.supportsEnterToOpen &&
                        (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))) && currentCell) {
                keyboardNavigating = true
                root.activate()
                const tile = currentCell.fileTile
                root.workspaceController.selectPath(root.paneIndex, tile.path, false, event.key === Qt.Key_Space)
                if (event.key !== Qt.Key_Space) root.controller.activatePath(tile.path)
                event.accepted = true
            }
        }
        onInteractiveChanged: {
            if (!interactive)
                cancelFlick()
        }
        ThumbnailViewport { view: contactSheet; controller: root.controller }
        delegate: Item {
            readonly property alias fileTile: thumbnailTile
            function containsThumbnailPoint(x, y) {
                const point = thumbnailTile.mapFromItem(contactSheet, x, y)
                return point.x >= 0 && point.x < thumbnailTile.width &&
                       point.y >= 0 && point.y < thumbnailTile.height
            }
            property bool thumbnailDemand: false
            required property int index
            required property string path
            required property string fileName
            required property string technicalLabel
            required property string fileType
            required property string formatBadge
            required property bool isRawFile
            required property var dimensions
            required property bool panoramaCandidate
            required property int bitDepth
            required property bool rawParametersRequired
            required property string fileSizeText
            required property date modifiedAt
            required property url thumbnailUrl
            required property bool isDirectory
            required property bool isSelected
            required property int selectionOrdinal
            width: root.detailsMode ? contactSheet.contentWidth : contactSheet.cellWidth
            height: contactSheet.cellHeight
            ThumbnailTile {
                id: thumbnailTile
                x: root.detailsMode ? 0 : 6
                width: root.detailsMode ? browserDetailsColumns.width : contactSheet.visualCellWidth
                height: root.detailsMode ? parent.height : parent.height - 6
                displayMode: root.displayMode
                detailsColumns: browserDetailsColumns
                alternateRow: parent.index % 2 === 1
                activePane: root.active
                controller: root.controller
                workspaceController: root.workspaceController
                settingsController: root.settingsController
                contentInteractionEnabled: root.contentInteractionEnabled
                contextMenuVisible: Boolean(root.paneItemMenu && root.paneItemMenu.visible)
                path: parent.path
                fileName: parent.fileName
                technicalLabel: parent.technicalLabel
                fileType: parent.fileType
                formatBadge: parent.formatBadge
                isRawFile: parent.isRawFile
                dimensions: parent.dimensions
                panoramaCandidate: parent.panoramaCandidate
                bitDepth: parent.bitDepth
                rawParametersRequired: parent.rawParametersRequired
                fileSizeText: parent.fileSizeText
                modifiedAt: parent.modifiedAt
                requestThumbnail: parent.thumbnailDemand
                thumbnailUrl: parent.thumbnailUrl
                directory: parent.isDirectory
                keyboardCurrent: contactSheet.keyboardFocusVisible && parent.GridView.isCurrentItem
                selected: parent.isSelected
                selectionOrdinal: parent.selectionOrdinal
                onSelectionRequested: function(extend, toggle) {
                    contactSheet.currentIndex = parent.index
                    contactSheet.forceActiveFocus(Qt.MouseFocusReason)
                    contactSheet.keyboardNavigating = false
                    root.workspaceController.selectPath(root.paneIndex, path, extend, toggle)
                }
                onActivated: {
                    root.activate()
                    root.controller.activatePath(path)
                }
                onImageResizeRequested: root.imageResizeRequested()
                onImageExportRequested: root.imageExportRequested()
                onContextMenuRequested: function(tile, localX, localY) {
                    root.openTileContextMenu(tile, localX, localY)
                }
                onHoverStateChanged: function(tile, hovered) {
                    if (hovered) root.hoveredTile = tile
                    else if (root.hoveredTile === tile) root.hoveredTile = null
                }
            }
        }

        ScrollBar.vertical: AppScrollBar {}
        ScrollBar.horizontal: AppScrollBar {
            id: detailsScrollBar
            objectName: "fileDetailsHorizontalScrollBar"
            parent: root
            z: 2
            anchors.left: contactSheet.left
            anchors.right: contactSheet.right
            anchors.rightMargin: browserDetailsColumns.scrollbarGutter
            anchors.bottom: parent.bottom
            height: implicitHeight
            enabled: root.contentInteractionEnabled
            visible: root.detailsMode && contactSheet.visible && browserDetailsColumns.overflowing
            policy: ScrollBar.AlwaysOn
            alwaysVisibleWhenOverflow: true
        }


    }

    MouseArea {
        id: marquee
        objectName: "paneSelectionArea-" + root.paneIndex
        anchors.fill: contactSheet
        anchors.leftMargin: -8
        z: 1
        clip: true
        visible: contactSheet.visible
        enabled: root.contentInteractionEnabled
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
        preventStealing: true
        propagateComposedEvents: true
        // The band owns the click after a blank-area drag. Only double-clicks
        // need to pass through to the thumbnails below.
        onClicked: mouse => { mouse.accepted = true }
        onDoubleClicked: mouse => { mouse.accepted = false }
        property bool selecting: false
        property bool additive: false
        property var initial: []
        property real startX: 0
        property real startY: 0
        readonly property real offset: contactSheet.contentY - contactSheet.originY
        readonly property real endY: mouseY + offset
        readonly property real topY: Math.min(startY, endY)
        readonly property real bottomY: Math.max(startY, endY)

        function updateBand() {
            const columns = root.detailsMode ? 1 : contactSheet.gridColumns
            const cell = contactSheet.cellWidth
            const row = contactSheet.cellHeight
            const x1 = Math.min(startX, mouseX) - 8
            const x2 = Math.max(startX, mouseX) - 8
            const first = root.detailsMode ? 0 : Math.floor((x1 + 6) / cell)
            const last = root.detailsMode ? 0 : Math.floor((x2 - 6) / cell)
            root.controller.selectRectangle(columns, Math.floor((topY + (root.detailsMode ? 0 : 6)) / row),
                Math.floor(bottomY / row), first, last, initial)
        }
        onPressed: mouse => {
            const x = mouse.x - 8
            mouse.accepted = mouse.button === Qt.BackButton || mouse.button === Qt.ForwardButton ||
                (x < contactSheet.width - 10 && (x < 0 || contactSheet.isBlankAt(x, mouse.y)))
            if (!mouse.accepted) return
            root.activate()
            selecting = false
            startX = mouse.x
            startY = mouse.y + offset
            additive = !!(mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.ShiftModifier))
            initial = additive ? root.controller.selectedPaths.slice() : []
        }
        onPositionChanged: mouse => {
            if (!(pressedButtons & Qt.LeftButton)) return
            if (!selecting) {
                if (Math.hypot(mouse.x - startX, endY - startY) < PlatformInfo.startDragDistance) return
                selecting = true
                contactSheet.forceActiveFocus(Qt.MouseFocusReason)
                contactSheet.keyboardNavigating = false
                if (!additive) root.workspaceController.clearSelection()
            }
            updateBand()
        }
        onReleased: mouse => {
            if (selecting) {
                updateBand()
                selecting = false
            } else if (mouse.button === Qt.BackButton) root.controller.navigateBack()
            else if (mouse.button === Qt.ForwardButton) root.controller.navigateForward()
            else if (mouse.button === Qt.RightButton) {
                const point = mapToItem(root, mouse.x, mouse.y)
                workspaceMenu.popup(point.x, point.y)
            } else if (!additive) root.workspaceController.clearSelection()
        }
        onCanceled: selecting = false
        Timer {
            interval: 30
            repeat: true
            running: marquee.selecting && (marquee.mouseY < 20 || marquee.mouseY > marquee.height - 20)
            onTriggered: {
                const step = marquee.mouseY < 20 ? -16 : 16
                contactSheet.contentY = contactSheet.originY + Math.max(0, Math.min(
                    contactSheet.contentHeight - contactSheet.height, marquee.offset + step))
                marquee.updateBand()
            }
        }
        Rectangle {
            visible: marquee.selecting
            x: Math.min(marquee.startX, marquee.mouseX)
            y: marquee.topY - marquee.offset
            width: Math.abs(marquee.mouseX - marquee.startX)
            height: marquee.bottomY - marquee.topY
            color: Theme.dropHighlightOverlay
            border.color: Theme.accent
            radius: 3
        }
    }

    Item {
        id: zoomArea
        objectName: "thumbnailZoomArea"
        z: 2
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom
        enabled: root.contentInteractionEnabled && root.displayMode === 0 &&
                 root.controller.currentDirectory.length > 0

        component ThumbnailWheel: WheelHandler {
            target: null
            enabled: zoomArea.enabled
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            property real remainder: 0
            onActiveChanged: if (!active) remainder = 0
            onWheel: function(wheel) {
                if (wheel.angleDelta.y === 0 && wheel.pixelDelta.y === 0) {
                    remainder = 0
                    wheel.accepted = false
                    return
                }
                remainder += wheel.angleDelta.y !== 0 ? wheel.angleDelta.y / 120
                                                      : wheel.pixelDelta.y / 40
                const steps = remainder > 0 ? Math.floor(remainder) : Math.ceil(remainder)
                if (steps !== 0) {
                    remainder -= steps
                    root.resizeThumbnails(steps * 16, zoomArea.mapToItem(contactSheet, wheel.x, wheel.y))
                }
                wheel.accepted = true
            }
        }
        ThumbnailWheel { acceptedModifiers: Qt.ControlModifier }
        ThumbnailWheel { enabled: zoomArea.enabled && PlatformInfo.supportsMetaModifierZoom; acceptedModifiers: Qt.MetaModifier }

        component ThumbnailPinch: PinchHandler {
            target: null
            enabled: zoomArea.enabled
            acceptedDevices: PointerDevice.TouchPad
            xAxis.enabled: false
            yAxis.enabled: false
            rotationAxis.enabled: false
            property real thumbnailWidth: 144
            onActiveChanged: if (active) {
                thumbnailWidth = root.controller.gridCellWidth
                contactSheet.cancelFlick()
                root.activate()
            }
            onScaleChanged: function(delta) {
                if (!active || delta === 1) return
                thumbnailWidth = Math.max(144, Math.min(320, thumbnailWidth * delta))
                root.resizeThumbnails(Math.round(thumbnailWidth) - root.controller.gridCellWidth,
                    zoomArea.mapToItem(contactSheet, centroid.position.x, centroid.position.y))
            }
        }
        ThumbnailPinch { acceptedModifiers: Qt.ControlModifier }
        // Qt maps the physical Control key to MetaModifier on macOS.
        ThumbnailPinch { enabled: zoomArea.enabled && PlatformInfo.supportsMetaModifierZoom; acceptedModifiers: Qt.MetaModifier }
    }

    Rectangle {
        objectName: "thumbnailSizeFeedback"
        visible: thumbnailSizeFeedback.running
        z: 3
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 20
        anchors.bottomMargin: root.workspaceController && root.workspaceController.workspaceSelectionCount > 0 ? 74 : 20
        width: sizeLabel.implicitWidth + 24
        height: 32
        radius: Theme.radius
        color: Theme.raisedSurface
        border.color: Theme.opticalGray
        Text {
            id: sizeLabel
            anchors.centerIn: parent
            text: qsTr("Thumbnails: %1 px").arg(root.controller.gridCellWidth)
            color: Theme.graphiteInk
            font.family: Theme.uiFont
            font.pixelSize: Theme.captionFontSize
        }
    }

    AppMenu {
        id: workspaceMenu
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
            onTriggered: root.newFolderRequested()
        }
        AppMenuSeparator {}
        SortMenu {
            controller: root.controller
            workspaceController: root.workspaceController
        }
        AppMenuSeparator {}
        AppMenuItem {
            objectName: "paneSmoothDisplayAction"
            text: root.smoothDisplay ? qsTranslate("BrowsePage", "Disable smooth display")
                                     : qsTranslate("BrowsePage", "Enable smooth display")
            onTriggered: root.smoothDisplayToggled(!root.smoothDisplay)
        }
    }

    property var hoveredTile: null
    property string tileContextPath: ""
    property bool tileContextIsDirectory: false
    readonly property var paneItemMenu: paneItemContextMenuLoader.item

    function openTileContextMenu(tile, localX, localY) {
        if (!tile || !tile.path) return
        root.tileContextPath = tile.path
        root.tileContextIsDirectory = tile.directory
        if (!paneItemContextMenuLoader.active) paneItemContextMenuLoader.active = true
        const menu = root.paneItemMenu
        if (!menu) return
        const pos = tile.mapToItem(root, localX, localY)
        menu.popup(pos.x, pos.y)
    }

    // Pane-level singleton tooltip shared across all thumbnail delegates (eliminates per-tile FileToolTip).
    FileToolTip {
        objectName: "thumbnailFileToolTip"
        parent: root.hoveredTile || root
        path: root.hoveredTile ? root.hoveredTile.path : ""
        fileName: root.hoveredTile ? root.hoveredTile.fileName : ""
        technicalLabel: root.hoveredTile ? root.hoveredTile.technicalLabel : ""
        modifiedText: root.hoveredTile ? root.hoveredTile.modifiedText : ""
        directory: Boolean(root.hoveredTile && root.hoveredTile.directory)
        visible: Boolean(root.hoveredTile && !root.hoveredTile.draggingActive &&
                         root.hoveredTile.path.length > 0 &&
                         (root.displayMode !== 0 || root.hoveredTile.textTruncated))
    }

    // Pane-level singleton lazy item context menu shared across all thumbnail delegates.
    Loader {
        id: paneItemContextMenuLoader
        objectName: "thumbnailContextMenuLoader"
        active: false
        sourceComponent: Component {
            ItemContextMenu {
                id: itemMenu
                parent: root
                objectName: root.tileContextIsDirectory ? "folderContextMenu"
                         : itemMenu.isRawFile ? "rawContextMenu" : "imageContextMenu"
                controller: root.controller
                workspaceController: root.workspaceController
                itemPath: root.tileContextPath
                isFolder: root.tileContextIsDirectory
                onOpenRequested: {
                    root.activate()
                    root.controller.activatePath(root.tileContextPath)
                }
                onResizeRequested: root.imageResizeRequested()
                onExportRequested: root.imageExportRequested()
            }
        }
    }

    ItemContextMenu {
        id: subChipMenu
        objectName: "subfolderChipContextMenu"
        controller: root.controller
        workspaceController: root.workspaceController
        isFolder: true
        onOpenRequested: root.controller.openDirectory(itemPath)
    }

}
