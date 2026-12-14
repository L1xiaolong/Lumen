pragma ComponentBehavior: Bound
// qmllint disable unqualified
import QtQuick
import QtQuick.Controls
import "."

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

    Item {
        id: blankState
        visible: root.controller.currentDirectory.length === 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom

        readonly property var openPaneDirs: root.workspaceController && root.workspaceController.paneDirectories !== undefined
            ? root.workspaceController.paneDirectories : []
        readonly property var projectSuggestions: {
            const list = root.workspaceController && root.workspaceController.projects !== undefined
                ? root.workspaceController.projects : []
            const openSet = ({})
            for (let j = 0; j < openPaneDirs.length; ++j) {
                const p = String(openPaneDirs[j].path || "")
                if (p.length > 0) openSet[Qt.platform.os === "windows" ? p.toLowerCase() : p] = true
            }
            const out = []
            for (let i = 0; i < list.length && out.length < 6; ++i) {
                const sp = String(list[i].path || "")
                const key = Qt.platform.os === "windows" ? sp.toLowerCase() : sp
                if (!openSet[key]) out.push(list[i])
            }
            return out
        }
        readonly property var recentList: {
            const raw = root.controller.recentFolders || []
            const openSet = ({})
            for (let j = 0; j < openPaneDirs.length; ++j) {
                const p = String(openPaneDirs[j].path || "")
                if (p.length > 0) openSet[Qt.platform.os === "windows" ? p.toLowerCase() : p] = true
            }
            const out = []
            for (let i = 0; i < raw.length && out.length < 5; ++i) {
                const sp = String(raw[i] || "")
                const key = Qt.platform.os === "windows" ? sp.toLowerCase() : sp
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
                if (drag.hasUrls) {
                    root.activate()
                    drag.acceptProposedAction()
                }
            }
            onDropped: function(drop) {
                if (drop.hasUrls) {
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

    DropArea {
        id: paneDropArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom
        enabled: root.controller.currentDirectory.length > 0
        function isSelfDirectoryDrop(urls) {
            if (!urls || urls.length === 0) return false
            const cur = String(root.controller.currentDirectory || "").replace(/\\/g, "/").replace(/\/+$/, "")
            if (cur.length === 0) return false
            const normalize = function(p) {
                const s = String(p).replace(/\\/g, "/").replace(/\/+$/, "")
                return Qt.platform.os === "windows" ? s.toLowerCase() : s
            }
            const normCur = normalize(cur)
            for (let i = 0; i < urls.length; ++i) {
                const raw = decodeURIComponent(String(urls[i]).replace(/^file:\/\//, ""))
                const slash = raw.lastIndexOf("/")
                const parentDir = slash > 0 ? raw.slice(0, slash) : ""
                if (normalize(parentDir) !== normCur) return false
            }
            return true
        }
        onEntered: function(drag) {
            if (drag.hasUrls && !isSelfDirectoryDrop(drag.urls)) {
                root.activate()
                drag.acceptProposedAction()
            }
        }
        onDropped: function(drop) {
            if (drop.hasUrls && !isSelfDirectoryDrop(drop.urls)) {
                root.controller.copyDroppedUrls(drop.urls)
                drop.acceptProposedAction()
            }
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 7
            visible: paneDropArea.containsDrag
            color: Theme.dropHighlightOverlay
            border.color: Theme.dropHighlightBorder
            border.width: 2
            radius: Theme.radiusMd
            Rectangle {
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, dropHintText.implicitWidth + 24)
                height: dropHintText.implicitHeight + 14
                radius: 6
                color: Theme.raisedSurface
                border.color: Theme.primaryButton
                border.width: 1
                Text {
                    id: dropHintText
                    anchors.centerIn: parent
                    width: parent.width - 20
                    text: qsTr("Drop to copy into “%1”").arg(root.controller.currentFolderName)
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.graphiteInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                    font.weight: Theme.emphasisFontWeight
                }
            }
        }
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
                sourceSize: Qt.size(44, 44)
                fillMode: Image.PreserveAspectFit
                opacity: 0.85
            }
        }
        Text {
            objectName: "paneEmptyMessage"
            width: parent.width
            readonly property bool formatFiltered: (root.controller.formatFilter || "all") !== "all"
            text: root.controller.filterText.length > 0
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
        AppIconButton {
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

    // Compact Subfolder Chip Strip in Grid Mode (replaces giant gray folder tiles!)
    Rectangle {
        id: subfolderStrip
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
        visible: !root.detailsMode && root.controller.currentDirectory.length > 0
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
                    model: subfolderStrip.subfolders
                    delegate: Rectangle {
                        id: subChip
                        required property var modelData
                        anchors.verticalCenter: parent.verticalCenter
                        width: subChipRow.implicitWidth + 18
                        height: 28
                        radius: 7
                        color: subDrop.containsDrag ? Theme.accentSurface
                             : subMouse.pressed ? Theme.pressedSurface
                             : subMouse.containsMouse ? Theme.softHover : Theme.subtleSurface
                        border.width: 1
                        border.color: subDrop.containsDrag ? Theme.accent
                                    : subMouse.containsMouse ? Theme.borderStrong : Theme.borderSubtle

                        Row {
                            id: subChipRow
                            anchors.centerIn: parent
                            spacing: 6
                            Image {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 13; height: 13
                                source: root.iconPrefix + "folder.svg"
                                opacity: 0.72
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: subChip.modelData.name
                                color: Theme.graphiteInk
                                font.family: Theme.uiFont
                                font.pixelSize: 12
                                font.weight: Theme.emphasisFontWeight
                            }
                        }

                        ToolTip.visible: subMouse.containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: subChip.modelData.name + " · " + (Qt.platform.os === "osx"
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
                                    root.workspaceController.selectPath(root.paneIndex, subChip.modelData.path, false, false)
                                    subChipMenu.itemPath = subChip.modelData.path
                                    const pt = subChip.mapToItem(root, mouse.x, mouse.y)
                                    subChipMenu.popup(pt.x, pt.y)
                                    return
                                }
                                if ((mouse.modifiers & Qt.AltModifier) && root.workspaceController &&
                                        root.workspaceController.openDirectoryInNewPane !== undefined) {
                                    root.workspaceController.openDirectoryInNewPane(subChip.modelData.path)
                                } else {
                                    root.controller.openDirectory(subChip.modelData.path)
                                }
                            }
                        }

                        DropArea {
                            id: subDrop
                            anchors.fill: parent
                            onEntered: function(drag) { if (drag.hasUrls) drag.acceptProposedAction() }
                            onDropped: function(drop) {
                                if (!drop.hasUrls) return
                                root.controller.copyDroppedUrlsInto(drop.urls, subChip.modelData.path)
                                drop.acceptProposedAction()
                            }
                        }
                    }
                }
            }
        }
    }


    QtObject {
        id: browserDetailsColumns
        readonly property int rowHeight: Qt.platform.os === "osx" ? 30 : 32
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
        cacheBuffer: Math.max(0, height)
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
        function applyPendingKeyboardSelection() {
            if (!keyboardSelectPending || !currentItem || !currentItem.fileTile)
                return
            const keepOnly = keyboardKeepSelection
            const extend = keyboardExtendSelection
            keyboardSelectPending = false
            keyboardExtendSelection = false
            keyboardKeepSelection = false
            positionViewAtIndex(currentIndex, GridView.Contain)
            if (!keepOnly)
                root.workspaceController.selectPath(root.paneIndex, currentItem.fileTile.path, extend, false)
        }
        function isBlankAt(x, y) {
            const item = itemAt(x + contentX, y + contentY)
            return !item || !item.containsThumbnailPoint(x, y)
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
            } else if ((event.key === Qt.Key_Space || (Qt.platform.os !== "osx" &&
                        (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))) && currentItem) {
                keyboardNavigating = true
                root.activate()
                const tile = currentItem.fileTile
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
                path: parent.path
                fileName: parent.fileName
                technicalLabel: parent.technicalLabel
                fileType: parent.fileType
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
            }
        }

        ScrollBar.vertical: AppScrollBar {}
        ScrollBar.horizontal: ScrollBar {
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
        }


        MouseArea {
            anchors.fill: parent
            enabled: root.contentInteractionEnabled
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
            // Hand thumbnail presses to normal Qt hit testing. Composed event
            // propagation can reach a pooled delegate after a row is removed.
            onPressed: function(mouse) {
                mouse.accepted = mouse.button === Qt.BackButton || mouse.button === Qt.ForwardButton ||
                                 contactSheet.isBlankAt(mouse.x, mouse.y)
            }
            onClicked: function(mouse) {
                root.activate()
                if (mouse.button === Qt.BackButton) {
                    root.controller.navigateBack()
                    return
                }
                if (mouse.button === Qt.ForwardButton) {
                    root.controller.navigateForward()
                    return
                }
                if (!contactSheet.isBlankAt(mouse.x, mouse.y)) return
                if (mouse.button === Qt.RightButton) {
                    workspaceMenu.popup(mouse.x, mouse.y)
                    return
                }
                root.workspaceController.clearSelection()
            }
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
        ThumbnailWheel { enabled: zoomArea.enabled && Qt.platform.os === "osx"; acceptedModifiers: Qt.MetaModifier }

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
        ThumbnailPinch { enabled: zoomArea.enabled && Qt.platform.os === "osx"; acceptedModifiers: Qt.MetaModifier }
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
            text: Qt.platform.os === "osx" ? qsTr("Open in Finder")
                                          : qsTr("Open in File Explorer")
            onTriggered: root.controller.openCurrentDirectoryInFileManager()
        }
        AppMenuSeparator {}
        AppMenuItem {
            text: qsTr("Refresh")
            shortcutText: Qt.platform.os === "osx" ? "⌘R" : "Ctrl+R"
            onTriggered: root.controller.refresh()
        }
        AppMenuItem {
            text: qsTr("Select all")
            shortcutText: Qt.platform.os === "osx" ? "⌘A" : "Ctrl+A"
            onTriggered: root.controller.selectAll()
        }
        AppMenuItem {
            text: qsTr("Paste")
            shortcutText: Qt.platform.os === "osx" ? "⌘V" : "Ctrl+V"
            enabled: root.controller.canPaste
            onTriggered: root.controller.pasteItems()
        }
        AppMenuItem {
            visible: !!root.controller && root.controller.canUndoOperation
            text: qsTr("Undo")
            shortcutText: Qt.platform.os === "osx" ? "⌘Z" : "Ctrl+Z"
            onTriggered: root.controller.undoOperation()
        }
        AppMenuSeparator {}
        AppMenuItem {
            text: qsTr("New folder…")
            shortcutText: Qt.platform.os === "osx" ? "⇧⌘N" : "Ctrl+Shift+N"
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

    ItemContextMenu {
        id: subChipMenu
        objectName: "subfolderChipContextMenu"
        controller: root.controller
        workspaceController: root.workspaceController
        isFolder: true
        onOpenRequested: root.controller.openDirectory(itemPath)
    }

}
