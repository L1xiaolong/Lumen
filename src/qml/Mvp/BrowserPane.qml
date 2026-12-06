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
    signal smoothDisplayToggled(bool enabled)
    signal newFolderRequested
    signal imageResizeRequested()
    signal imageExportRequested()

    color: Theme.sensorWhite
    border.width: multiplePanes ? 1 : 0
    border.color: Theme.opticalGray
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

    Rectangle {
        id: focusRail
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.multiplePanes ? 2 : 0
        color: Theme.activePaneAccent
        opacity: root.active ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
    }

    PaneHeader {
        id: paneHeader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: focusRail.bottom
        controller: root.controller
        workspaceController: root.workspaceController
        paneIndex: root.paneIndex
        settingsController: root.settingsController
        searchReturnTarget: contactSheet
        iconPrefix: root.iconPrefix
    }

    Item {
        id: blankState
        visible: root.controller.currentDirectory.length === 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: paneHeader.bottom
        anchors.bottom: parent.bottom

        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, 300)
            spacing: 10
            Image {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 34
                height: 34
                source: root.iconPrefix + "folder-pane-plus.svg"
                sourceSize: Qt.size(68, 68)
                opacity: 0.58
            }
            Text {
                width: parent.width
                text: blankDropArea.containsDrag ? qsTr("Drop to open here")
                      : root.active ? qsTr("Choose a folder from the sidebar")
                                    : qsTr("Select this area to choose a folder")
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.graphiteInk
                font.family: Theme.uiFont
                font.pixelSize: 13
                font.weight: Font.Medium
            }
            Text {
                width: parent.width
                text: root.active ? qsTr("The file tree and toolbar now control this pane")
                                  : qsTr("This pane keeps its own folder and view settings")
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.mutedInk
                font.family: Theme.uiFont
                font.pixelSize: 11
            }
        }
        MouseArea {
            anchors.fill: parent
            onClicked: root.activate()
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
                    root.controller.openDroppedUrls(drop.urls)
                    drop.acceptProposedAction()
                }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 7
                visible: blankDropArea.containsDrag
                radius: 6
                color: "#127893A6"
                border.color: Theme.primaryButton
                border.width: 1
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
        onEntered: function(drag) {
            if (drag.hasUrls) {
                root.activate()
                drag.acceptProposedAction()
            }
        }
        onDropped: function(drop) {
            if (drop.hasUrls) {
                root.controller.copyDroppedUrls(drop.urls)
                drop.acceptProposedAction()
            }
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 7
            visible: paneDropArea.containsDrag
            color: "#0A7893A6"
            border.color: Theme.primaryButton
            border.width: 1
            radius: 6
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
        objectName: "paneEmptyState"
        z: 2
        anchors.centerIn: contactSheet
        width: Math.min(contactSheet.width - 32, 360)
        visible: contactSheet.visible && contactSheet.count === 0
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
            text: root.controller.filterText.length > 0
                  ? qsTr("No files match “%1”").arg(root.controller.filterText)
                  : qsTr("No supported images in this folder\nChoose another folder or drop images here")
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WrapAnywhere
            color: Theme.mutedInk
            font.family: Theme.uiFont
            font.pixelSize: 13
            lineHeight: 1.45
        }
        AppIconButton {
            objectName: "clearEmptySearchButton"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: root.controller.filterText.length > 0
            text: qsTr("Clear search")
            onClicked: {
                root.activate()
                root.controller.setFilterText("")
            }
        }
        SettingsButton {
            objectName: "emptyOpenFolderButton"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: root.controller.filterText.length === 0
            text: qsTr("Open folder…")
            onClicked: {
                root.activate()
                root.controller.chooseDirectory()
            }
        }
    }


    QtObject {
        id: browserDetailsColumns
        readonly property int rowHeight: Qt.platform.os === "osx" ? 26 : 28
        readonly property int scrollbarGutter: 12
        readonly property int availableWidth: Math.max(0, contactSheet.width - scrollbarGutter)
        readonly property int defaultDateWidth: availableWidth >= 250 ? 144 : 0
        readonly property int defaultTypeWidth: availableWidth >= 420 ? 76 : 0
        readonly property int defaultSizeWidth: availableWidth >= 340 ? 84 : 0
        readonly property int defaultNameWidth: availableWidth - defaultDateWidth - defaultTypeWidth - defaultSizeWidth
        readonly property int nameWidth: preferredWidth(0, defaultNameWidth)
        readonly property int dateWidth: defaultDateWidth > 0 ? preferredWidth(1, defaultDateWidth) : 0
        readonly property int typeWidth: defaultTypeWidth > 0 ? preferredWidth(3, defaultTypeWidth) : 0
        readonly property int sizeWidth: defaultSizeWidth > 0 ? preferredWidth(2, defaultSizeWidth) : 0
        readonly property int width: Math.max(availableWidth, nameWidth + dateWidth + typeWidth + sizeWidth)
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
        color: Theme.sensorWhite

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
                    DetailsColumnHeader { id: nameHeader; width: browserDetailsColumns.nameWidth; sortMode: 0; text: qsTr("Name") }
                    DetailsColumnHeader { id: dateHeader; width: browserDetailsColumns.dateWidth; sortMode: 1; text: qsTr("Date modified") }
                    DetailsColumnHeader { id: typeHeader; width: browserDetailsColumns.typeWidth; sortMode: 3; text: qsTr("Type") }
                    DetailsColumnHeader { id: sizeHeader; width: browserDetailsColumns.sizeWidth; sortMode: 2; text: qsTr("Size"); alignRight: true }
                }
                DetailsColumnGrip { column: nameHeader; minimumWidth: 100 }
                DetailsColumnGrip { column: dateHeader; minimumWidth: 104 }
                DetailsColumnGrip { column: typeHeader; minimumWidth: 56 }
                DetailsColumnGrip { column: sizeHeader; minimumWidth: 64 }
            }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.opticalGray
        }
    }

    component DetailsColumnHeader: Button {
        id: headerButton
        required property int sortMode
        property bool alignRight: false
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
                anchors.leftMargin: 8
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
        required property DetailsColumnHeader column
        required property int minimumWidth
        property real startX
        property int startWidth
        objectName: "fileDetailsGrip-" + column.sortMode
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
            browserDetailsColumns.resizingColumn = column.sortMode
        }
        onReleased: {
            if (browserDetailsColumns.resizingColumn === column.sortMode && column.width !== startWidth)
                root.controller.setDetailsColumnWidth(column.sortMode, column.width)
            browserDetailsColumns.resizingColumn = -1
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
        anchors.top: root.detailsMode ? detailsHeader.bottom : paneHeader.bottom
        anchors.bottom: parent.bottom
        anchors.margins: 16
        anchors.leftMargin: root.detailsMode ? 8 : 16
        anchors.rightMargin: root.detailsMode ? 4 : 16
        anchors.topMargin: root.detailsMode ? 0 : 16
        anchors.bottomMargin: root.detailsMode ? (browserDetailsColumns.overflowing ? detailsScrollBar.height : 0) : 16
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
        readonly property bool keyboardFocusVisible: activeFocus && keyboardNavigating
        function isBlankAt(x, y) {
            const item = itemAt(x + contentX, y + contentY)
            return !item || !item.containsThumbnailPoint(x, y)
        }
        onActiveFocusChanged: keyboardNavigating = activeFocus
        Keys.onPressed: function(event) {
            if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].indexOf(event.key) >= 0) {
                keyboardNavigating = true
                root.activate()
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
            readonly property bool thumbnailReady: thumbnailTile.thumbnailReady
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

        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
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
        anchors.margins: 20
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
        AppMenuSeparator {}
        AppMenuItem {
            text: qsTr("New folder…")
            shortcutText: Qt.platform.os === "osx" ? "⇧⌘N" : "Ctrl+Shift+N"
            onTriggered: root.newFolderRequested()
        }
        AppMenuSeparator {}
        SortMenu {
            controller: root.controller
        }
        AppMenuSeparator {}
        AppMenuItem {
            objectName: "paneSmoothDisplayAction"
            text: root.smoothDisplay ? qsTranslate("BrowsePage", "Disable smooth display")
                                     : qsTranslate("BrowsePage", "Enable smooth display")
            onTriggered: root.smoothDisplayToggled(!root.smoothDisplay)
        }
    }

}
