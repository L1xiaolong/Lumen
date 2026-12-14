pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "."

Rectangle {
    id: root
    required property var controller
    required property var workspaceController
    required property int paneIndex
    property var settingsController: null
    property var searchReturnTarget: null
    property string iconPrefix: Theme.iconPrefix
    property bool sidebarVisible: true
    property bool inspectorVisible: false
    property bool rawInspectorHint: false
    property bool topToolbarVisible: false
    property real captionButtonsWidth: 0
    property string openFolderShortcutText: ""
    property string navigatorShortcutText: ""
    property string compareShortcutText: "C"
    readonly property bool multiplePanes: workspaceController.paneCount !== undefined && workspaceController.paneCount > 1
    readonly property bool unifiedHeaderMode: !multiplePanes && !topToolbarVisible
    readonly property int displayMode: controller ? controller.displayMode : 0
    readonly property int sortMode: controller ? controller.sortMode : 0
    readonly property bool activeDirectoryAvailable: !!controller && controller.currentDirectory.length > 0
    readonly property var availableFormatFilters: controller && controller.availableFormatFilters !== undefined
        ? controller.availableFormatFilters : []
    readonly property string activeFormatFilter: controller && controller.formatFilter !== undefined
        ? (controller.formatFilter || "all") : "all"
    readonly property var activeFormatMeta: {
        for (let i = 0; i < availableFormatFilters.length; ++i) {
            if (availableFormatFilters[i].id === activeFormatFilter) return availableFormatFilters[i]
        }
        return null
    }
    readonly property int folderImageCount: controller && controller.imageCount !== undefined
        ? controller.imageCount : 0
    readonly property bool active: workspaceController.activePaneIndex === paneIndex
    signal toggleSidebarRequested()
    signal newFolderRequested()
    signal openFolderRequested()
    signal addPaneRequested()
    signal sortMenuRequested()
    signal inspectorToggleRequested()
    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()
    objectName: "paneHeader-" + paneIndex
    function activate() { workspaceController.activatePane(paneIndex) }
    function submitLocation() {
        activate()
        const error = controller.navigateToTypedPath(locationField.text)
        locationField.locationError = error
        if (error.length === 0) {
            locationField.text = controller.currentDirectory
            locationField.focus = false
            locationFrame.editingLocation = false
        } else {
            locationField.forceActiveFocus()
            locationField.selectAll()
        }
    }
    function beginLocationEdit() {
        activate()
        locationFrame.editingLocation = true
        locationField.forceActiveFocus()
        locationField.selectAll()
    }
    function openBreadcrumbMenu(anchorItem, folderPath, activeChildPath) {
        activate()
        if (!controller || controller.childFolders === undefined) return
        const items = controller.childFolders(folderPath)
        breadcrumbSubfolderPopup.activeChildPath = activeChildPath || ""
        breadcrumbSubfolderPopup.subfolders = items
        const pos = anchorItem.mapToItem(root, 0, anchorItem.height + 4)
        breadcrumbSubfolderPopup.x = Math.max(4, Math.min(pos.x, root.width - breadcrumbSubfolderPopup.width - 4))
        breadcrumbSubfolderPopup.y = pos.y
        breadcrumbSubfolderPopup.open()
    }
    function normalizeForCompare(p) {
        let s = String(p || "").replace(/\\/g, "/")
        while (s.length > 1 && s.endsWith("/")) s = s.slice(0, -1)
        return Qt.platform.os === "windows" ? s.toLowerCase() : s
    }
    function breadcrumbSegments(rawPath, projectList) {
        const path = String(rawPath || "").trim()
        if (path.length === 0) return []
        const segments = []
        if (path.startsWith("\\\\") || path.startsWith("//")) {
            const cleaned = path.replace(/[\\/]+$/, "")
            const parts = cleaned.slice(2).split(/[\\/]+/).filter(function(p) { return p.length > 0 })
            let acc = "\\\\"
            for (let i = 0; i < parts.length; ++i) {
                acc = i === 0 ? "\\\\" + parts[i] : acc + "\\" + parts[i]
                segments.push({ label: parts[i], fullPath: acc })
            }
        } else {
            const winDrive = /^([A-Za-z]:)(?:[\\/](.*))?$/.exec(path)
            if (winDrive) {
                const drive = winDrive[1]
                segments.push({ label: drive, fullPath: drive + "/" })
                const rest = (winDrive[2] || "").split(/[\\/]+/).filter(function(p) { return p.length > 0 })
                let acc = drive
                for (let i = 0; i < rest.length; ++i) {
                    acc += "/" + rest[i]
                    segments.push({ label: rest[i], fullPath: acc })
                }
            } else {
                const isAbsolute = path.startsWith("/")
                const parts = path.split(/[\\/]+/).filter(function(p) { return p.length > 0 })
                if (isAbsolute) {
                    segments.push({ label: "/", fullPath: "/" })
                }
                let acc = ""
                for (let i = 0; i < parts.length; ++i) {
                    acc = isAbsolute ? (acc + "/" + parts[i]) : (i === 0 ? parts[i] : acc + "/" + parts[i])
                    segments.push({ label: parts[i], fullPath: acc })
                }
            }
        }
        // Project-relative display: if inside an opened Project, slice from that Project root
        // so "/Users/li/code/Lumen/test_images" displays crisply as "test_images" (full path on hover/click).
        const projects = projectList || []
        const normCurrent = normalizeForCompare(path)
        let bestMatchIndex = -1
        for (let i = 0; i < projects.length; ++i) {
            const projNorm = normalizeForCompare(projects[i].path)
            if (projNorm.length === 0) continue
            if (normCurrent === projNorm || normCurrent.indexOf(projNorm + "/") === 0) {
                for (let s = 0; s < segments.length; ++s) {
                    if (normalizeForCompare(segments[s].fullPath) === projNorm) {
                        if (s > bestMatchIndex) bestMatchIndex = s
                        break
                    }
                }
            }
        }
        if (bestMatchIndex >= 0) {
            return segments.slice(bestMatchIndex)
        }
        return segments.length > 3 ? segments.slice(segments.length - 3) : segments
    }
    function focusSearch() {
        if (controller.currentDirectory.length === 0) return
        activate()
        searchPopup.open()
        paneSearch.forceActiveFocus()
        paneSearch.selectAll()
    }
    function closeSearch() {
        searchPopup.clearOnClose = true
        searchPopup.close()
        // Popup's default restoration can focus a different pane's search.
        // Return explicitly to the file view belonging to this header.
        if (root.visible && searchReturnTarget && searchReturnTarget.visible) {
            activate()
            searchReturnTarget.forceActiveFocus(Qt.ShortcutFocusReason)
        }
    }
    onVisibleChanged: {
        if (!visible) {
            searchPopup.clearOnClose = false
            searchPopup.close()
        }
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true
        function onTypedDirectoryOpenFailed(path, message) {
            if (!root.active || !root.visible) return
            root.beginLocationEdit()
            locationField.text = path
            locationField.locationError = message
            locationField.selectAll()
        }
    }

        height: root.unifiedHeaderMode ? Theme.toolbarHeight : 38
        color: root.multiplePanes ? (root.active ? Theme.canvasSurface : Theme.subtleSurface) : Theme.canvasSurface
        Behavior on color { ColorAnimation { duration: Theme.motionFast } }

        // Crisp 2px top focus indicator bar in multi-pane mode so active pane is immediately unmistakable
        Rectangle {
            id: activePaneFocusBar
            visible: root.multiplePanes
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 2
            z: 15
            color: root.active
                   ? (root.paneIndex === 1 ? Theme.paneSecondaryAccent : Theme.accent)
                   : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.borderSubtle
        }

        // Dropping folder(s) onto a pane header opens them (2-4 folders auto-split!).
        DropArea {
            id: headerDropArea
            anchors.fill: parent
            z: -1
            onEntered: function(drag) {
                if (drag.hasUrls && !drag.source && !root.controller.isInternalFileDrag(drag.urls)) {
                    root.activate()
                    drag.acceptProposedAction()
                } else drag.accepted = false
            }
            onDropped: function(drop) {
                if (drop.hasUrls && !drop.source && !root.controller.isInternalFileDrag(drop.urls) && root.workspaceController && root.workspaceController.openDroppedUrls !== undefined) {
                    if (root.workspaceController.openDroppedUrls(drop.urls, root.paneIndex))
                        drop.acceptProposedAction()
                }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 2
                radius: 6
                visible: headerDropArea.containsDrag
                color: Theme.accentSurface
                opacity: 0.75
                border.width: 1
                border.color: Theme.accent
            }
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.activate()
        }

        // Collapsed-sidebar fallback controls in single-pane unified mode
        Row {
            id: collapsedSidebarFallback
            visible: root.unifiedHeaderMode && !root.sidebarVisible
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Button {
                id: paneCollapsedBrandButton
                objectName: "paneBrandButton"
                height: 30
                width: paneBrandRow.implicitWidth + 12
                padding: 0
                hoverEnabled: true
                focusPolicy: Qt.StrongFocus
                Accessible.name: "Lumen"
                onClicked: {
                    if (paneBrandMenu.visible) {
                        paneBrandMenu.close()
                    } else {
                        const pt = paneCollapsedBrandButton.mapToItem(root, 0, paneCollapsedBrandButton.height + 4)
                        paneBrandMenu.popup(pt.x, pt.y)
                    }
                }
                background: Rectangle {
                    radius: 6
                    color: paneBrandMenu.visible ? Theme.pressedSurface
                         : paneCollapsedBrandButton.down ? Theme.pressedSurface
                         : paneCollapsedBrandButton.hovered ? Theme.softHover : "transparent"
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                    Rectangle {
                        visible: paneCollapsedBrandButton.visualFocus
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
                        id: paneBrandRow
                        anchors.centerIn: parent
                        spacing: 4
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 18
                            height: 18
                            source: "qrc:/brand/logo.svg"
                            sourceSize: Qt.size(36, 36)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                        }
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 10
                            height: 10
                            source: root.iconPrefix + "chevron-down.svg"
                            sourceSize: Qt.size(20, 20)
                            fillMode: Image.PreserveAspectFit
                            smooth: true
                            mipmap: true
                            opacity: (paneCollapsedBrandButton.hovered || paneBrandMenu.visible) ? 0.85 : 0.48
                        }
                    }
                }
            }

            AppIconButton {
                objectName: "navigatorToggleButton"
                controlSize: 30
                renderedIconSize: 16
                iconSource: root.iconPrefix + "sidebar.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "Show sidebar")
                shortcutText: root.navigatorShortcutText
                onClicked: root.toggleSidebarRequested()
            }
            AppIconButton {
                objectName: "openFolderButton"
                controlSize: 30
                renderedIconSize: 16
                iconSource: root.iconPrefix + "folder-open.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "Open folder")
                shortcutText: root.openFolderShortcutText
                onClicked: root.openFolderRequested()
            }
            AppIconButton {
                objectName: "folderCompareButton"
                controlSize: 30
                renderedIconSize: 16
                iconSource: root.iconPrefix + "folder-pane-plus.svg"
                toolTipText: qsTranslate("TopToolbar.ui", "Add browser pane for cross-folder comparison")
                onClicked: root.addPaneRequested()
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 18
                color: Theme.borderSubtle
            }
        }

        Rectangle {
            id: paneIdentityPill
            visible: root.multiplePanes
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: paneIdLabel.implicitWidth + 10
            height: 18
            radius: 4
            color: root.active
                   ? (root.paneIndex === 1 ? Theme.paneSecondaryAccent : Theme.primaryButton)
                   : (root.paneIndex === 1 ? Theme.paneSecondarySurface : Theme.softHover)
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            Text {
                id: paneIdLabel
                anchors.centerIn: parent
                text: "P" + (root.paneIndex + 1)
                color: root.active
                       ? (root.paneIndex === 1 ? Theme.paneSecondaryOnAccent : Theme.primaryButtonText)
                       : (root.paneIndex === 1 ? Theme.paneSecondaryAccent : Theme.mutedInk)
                font.family: Theme.monoFont
                font.pixelSize: 10
                font.weight: Font.DemiBold
            }
        }

        Row {
            id: navigationButtons
            visible: root.activeDirectoryAvailable || root.controller.canGoBack ||
                     root.controller.canGoForward || root.controller.canGoUp
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: collapsedSidebarFallback.visible ? collapsedSidebarFallback.right
                        : paneIdentityPill.visible ? paneIdentityPill.right : parent.left
            anchors.leftMargin: collapsedSidebarFallback.visible ? 4
                              : paneIdentityPill.visible ? 4 : 8
            spacing: 0

            AppIconButton {
                objectName: "paneBackButton-" + root.paneIndex
                width: 30
                height: 30
                controlSize: 30
                renderedIconSize: 16
                enabled: root.controller.canGoBack
                iconSource: root.iconPrefix + "back.svg"
                toolTipText: qsTranslate("BrowserPane", "Back")
                onClicked: {
                    root.activate()
                    root.controller.navigateBack()
                }
            }
            AppIconButton {
                objectName: "paneForwardButton-" + root.paneIndex
                width: 30
                height: 30
                controlSize: 30
                renderedIconSize: 16
                enabled: root.controller.canGoForward
                iconSource: root.iconPrefix + "forward.svg"
                toolTipText: qsTranslate("BrowserPane", "Forward")
                onClicked: {
                    root.activate()
                    root.controller.navigateForward()
                }
            }
            AppIconButton {
                objectName: "paneUpButton-" + root.paneIndex
                width: 30
                height: 30
                controlSize: 30
                renderedIconSize: 16
                enabled: root.controller.canGoUp
                iconSource: root.iconPrefix + "up.svg"
                toolTipText: qsTranslate("BrowserPane", "Parent folder")
                onClicked: {
                    root.activate()
                    root.controller.navigateUp()
                }
            }
            AppIconButton {
                objectName: "paneNewFolderButton-" + root.paneIndex
                controlSize: 30
                renderedIconSize: 17
                enabled: root.activeDirectoryAvailable
                iconSource: root.iconPrefix + "folder-new.svg"
                toolTipText: qsTranslate("BrowsePage", "New folder")
                onClicked: {
                    root.activate()
                    root.newFolderRequested()
                }
            }
        }

        Rectangle {
            id: locationFrame
            objectName: "paneLocationFrame-" + root.paneIndex
            property bool editingLocation: false
            readonly property bool showTextInput: editingLocation || locationField.activeFocus
            visible: root.activeDirectoryAvailable || showTextInput
            anchors.left: navigationButtons.visible ? navigationButtons.right
                        : collapsedSidebarFallback.visible ? collapsedSidebarFallback.right
                        : paneIdentityPill.visible ? paneIdentityPill.right : parent.left
            anchors.leftMargin: 4
            anchors.right: searchTriggerButton.visible ? searchTriggerButton.left
                         : formatFilterBar.visible ? formatFilterBar.left
                         : unifiedControlsRow.visible ? unifiedControlsRow.left
                         : selectionCount.visible ? selectionCount.left
                         : closeButton.visible ? closeButton.left : parent.right
            anchors.rightMargin: (searchTriggerButton.visible || formatFilterBar.visible || unifiedControlsRow.visible || selectionCount.visible || closeButton.visible) ? 6 : 10
            anchors.verticalCenter: parent.verticalCenter
            height: 30
            radius: 6
            color: showTextInput ? Theme.searchFieldSurface
                 : (!root.multiplePanes && !locationHover.hovered && !locationPopup.opened)
                   ? Qt.rgba(Theme.paperWhite.r, Theme.paperWhite.g, Theme.paperWhite.b, 0)
                 : Theme.paperWhite
            border.width: 1
            border.color: locationField.locationError.length > 0 ? Theme.danger
                        : locationField.activeFocus ? Theme.searchFieldFocusBorder
                        : locationHover.hovered || locationPopup.opened ? Theme.searchFieldHoverBorder
                        : root.multiplePanes || showTextInput ? Theme.borderSubtle
                        : Qt.rgba(Theme.searchFieldHoverBorder.r, Theme.searchFieldHoverBorder.g, Theme.searchFieldHoverBorder.b, 0)
            Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }

            HoverHandler { id: locationHover }

            Flickable {
                id: breadcrumbFlickable
                visible: !locationFrame.showTextInput
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 27
                clip: true
                contentWidth: Math.max(width, breadcrumbRow.implicitWidth)
                contentHeight: height
                boundsBehavior: Flickable.StopAtBounds
                function scrollToEnd() {
                    contentX = Math.max(0, contentWidth - width)
                }
                onWidthChanged: Qt.callLater(scrollToEnd)
                onContentWidthChanged: Qt.callLater(scrollToEnd)

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.IBeamCursor
                    onClicked: root.beginLocationEdit()
                }

                Row {
                    id: breadcrumbRow
                    readonly property var cachedSegments: root.breadcrumbSegments(
                        root.controller.currentDirectory,
                        root.workspaceController && root.workspaceController.projects !== undefined
                        ? root.workspaceController.projects : [])
                    height: parent.height
                    spacing: 1
                    Repeater {
                        model: breadcrumbRow.cachedSegments
                        delegate: Row {
                            id: crumbDelegate
                            required property var modelData
                            required property int index
                            readonly property bool isLast: index === breadcrumbRow.cachedSegments.length - 1
                            readonly property string nextPath: index + 1 < breadcrumbRow.cachedSegments.length
                                                               ? breadcrumbRow.cachedSegments[index + 1].fullPath : ""
                            height: breadcrumbRow.height
                            spacing: 1

                            Rectangle {
                                id: crumbPill
                                FileDropArea {
                                    anchors.fill: parent
                                    controller: root.controller
                                    directory: crumbDelegate.modelData.fullPath
                                    z: 1
                                }
                                anchors.verticalCenter: parent.verticalCenter
                                width: crumbLabel.implicitWidth + 10
                                height: 24
                                radius: 5
                                color: crumbMouse.pressed ? Theme.pressedSurface
                                     : crumbMouse.containsMouse ? Theme.softHover : "transparent"

                                Text {
                                    id: crumbLabel
                                    anchors.centerIn: parent
                                    text: crumbDelegate.modelData.label
                                    color: crumbDelegate.isLast
                                           ? (root.multiplePanes && !root.active ? Theme.mutedInk : Theme.graphiteInk)
                                           : Theme.mutedInk
                                    font.family: Theme.uiFont
                                    font.pixelSize: root.unifiedHeaderMode ? 13 : 12
                                    font.weight: crumbDelegate.isLast ? Font.DemiBold : Font.Normal
                                }

                                ToolTip.visible: crumbMouse.containsMouse
                                ToolTip.delay: 550
                                ToolTip.text: crumbDelegate.modelData.fullPath

                                MouseArea {
                                    id: crumbMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (crumbDelegate.isLast) {
                                            root.beginLocationEdit()
                                        } else {
                                            root.activate()
                                            if (root.controller.navigateToDirectory !== undefined)
                                                root.controller.navigateToDirectory(crumbDelegate.modelData.fullPath)
                                            else
                                                root.controller.navigateToTypedPath(crumbDelegate.modelData.fullPath)
                                        }
                                    }
                                }
                            }

                            Rectangle {
                                id: crumbChevron
                                visible: !crumbDelegate.isLast ||
                                         (root.controller.currentSubfolders !== undefined &&
                                          root.controller.currentSubfolders.length > 0)
                                anchors.verticalCenter: parent.verticalCenter
                                width: 18
                                height: 24
                                radius: 5
                                color: chevronMouse.pressed ? Theme.pressedSurface
                                     : chevronMouse.containsMouse ? Theme.softHover : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "›"
                                    color: chevronMouse.containsMouse ? Theme.graphiteInk : Theme.faintInk
                                    font.family: Theme.uiFont
                                    font.pixelSize: 13
                                }

                                MouseArea {
                                    id: chevronMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.openBreadcrumbMenu(crumbChevron, crumbDelegate.modelData.fullPath, crumbDelegate.nextPath)
                                }
                            }
                        }
                    }

                    // Quiet folder item count right next to the current folder name in single-pane mode
                    Text {
                        visible: root.unifiedHeaderMode && root.folderImageCount > 0
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 4
                        text: qsTr("%1 items").arg(root.folderImageCount)
                        color: Theme.faintInk
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                    }
                }
            }

            TextField {
                id: locationField
                objectName: "paneLocationField-" + root.paneIndex
                property string locationError: ""
                function cancelLocationEdit() {
                    text = root.controller.currentDirectory
                    locationError = ""
                    focus = false
                    locationFrame.editingLocation = false
                }
                visible: locationFrame.showTextInput
                anchors.fill: parent
                anchors.rightMargin: 25
                placeholderText: qsTranslate("BrowserPane", "Enter a folder path")
                selectByMouse: true
                leftPadding: 9
                rightPadding: 5
                topPadding: 0
                bottomPadding: 0
                verticalAlignment: TextInput.AlignVCenter
                color: Theme.graphiteInk
                selectionColor: Theme.primaryButton
                selectedTextColor: Theme.primaryButtonText
                font.family: Theme.uiFont
                font.pixelSize: 13
                font.weight: Font.Normal
                background: Item {}
                onActiveFocusChanged: {
                    if (!activeFocus) {
                        locationFrame.editingLocation = false
                        locationError = ""
                    }
                }
                onTextEdited: locationError = ""
                onAccepted: root.submitLocation()
                Keys.onEscapePressed: function(event) {
                    cancelLocationEdit()
                    event.accepted = true
                }
                ToolTip.visible: activeFocus && locationError.length > 0
                ToolTip.text: locationError
                ToolTip.delay: 0
            }

            Binding {
                target: locationField
                property: "text"
                value: root.controller.currentDirectory
                when: !locationField.activeFocus
                restoreMode: Binding.RestoreNone
            }

            AppIconButton {
                id: locationDropButton
                objectName: "paneLocationDropButton-" + root.paneIndex
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 28
                height: 30
                controlSize: 28
                renderedIconSize: 15
                visible: locationFrame.showTextInput && root.controller.recentLocations.length > 0
                enabled: root.controller.recentLocations.length > 0
                checked: locationPopup.opened
                iconSource: root.iconPrefix + "chevron-down.svg"
                toolTipText: qsTranslate("BrowserPane", "Recent folders")
                onClicked: {
                    root.activate()
                    if (locationPopup.opened)
                        locationPopup.close()
                    else
                        locationPopup.open()
                }
            }

            Connections {
                target: root.controller
                function onCurrentDirectoryChanged() {
                    locationField.locationError = ""
                }
            }

            Popup {
                id: locationPopup
                objectName: "paneLocationPopup-" + root.paneIndex
                x: 0
                y: locationFrame.height + 4
                width: Math.max(locationFrame.width, Math.min(360, root.width - 8))
                height: Math.min(286, recentLocationColumn.implicitHeight + 10)
                padding: 5
                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

                background: ElevatedSurface { level: 1 }
                enter: Transition {
                    ParallelAnimation {
                        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
                        NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
                    }
                }
                exit: Transition {
                    NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
                }

                contentItem: Flickable {
                    contentWidth: width
                    contentHeight: recentLocationColumn.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Column {
                        id: recentLocationColumn
                        width: parent.width
                        spacing: 2

                        Text {
                            width: parent.width
                            height: 25
                            leftPadding: 8
                            verticalAlignment: Text.AlignVCenter
                            text: qsTranslate("BrowserPane", "Recent folders")
                            color: Theme.mutedInk
                            font.family: Theme.uiFont
                            font.pixelSize: Theme.metadataFontSize
                            font.weight: Theme.emphasisFontWeight
                        }

                        Repeater {
                            model: root.controller.recentLocations
                            delegate: Button {
                                id: recentLocationButton
                                required property string modelData
                                width: recentLocationColumn.width
                                height: 32
                                text: modelData
                                hoverEnabled: true
                                ToolTip.visible: hovered && recentPathLabel.truncated
                                ToolTip.delay: 500
                                ToolTip.text: modelData

                                background: Rectangle {
                                    color: recentLocationButton.hovered || recentLocationButton.visualFocus
                                           ? Theme.softHover : "transparent"
                                    radius: 4
                                }
                                contentItem: Text {
                                    id: recentPathLabel
                                    text: recentLocationButton.text
                                    textFormat: Text.PlainText
                                    elide: Text.ElideMiddle
                                    verticalAlignment: Text.AlignVCenter
                                    leftPadding: 8
                                    rightPadding: 8
                                    color: Theme.graphiteInk
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                }
                                onClicked: {
                                    root.activate()
                                    locationPopup.close()
                                    root.controller.openRecentDirectory(modelData)
                                }
                            }
                        }

                        Rectangle {
                            width: parent.width
                            height: 1
                            color: Theme.opticalGray
                        }
                        Button {
                            id: clearRecentButton
                            objectName: "clearRecentLocations-" + root.paneIndex
                            width: parent.width
                            height: 29
                            flat: true
                            text: qsTranslate("BrowserPane", "Clear recent folders")
                            onClicked: {
                                root.controller.clearRecentLocations()
                                locationPopup.close()
                            }
                            background: Rectangle {
                                color: clearRecentButton.hovered ? Theme.softHover : "transparent"
                                radius: 4
                            }
                            contentItem: Text {
                                text: clearRecentButton.text
                                color: Theme.mutedInk
                                verticalAlignment: Text.AlignVCenter
                                horizontalAlignment: Text.AlignLeft
                                leftPadding: 8
                                font.family: Theme.uiFont
                                font.pixelSize: 11
                            }
                        }
                    }
                }
            }
        }

        Popup {
            id: breadcrumbSubfolderPopup
            objectName: "paneBreadcrumbSubfolderPopup-" + root.paneIndex
            property var subfolders: []
            property string activeChildPath: ""
            popupType: Popup.Item
            width: 240
            height: subfolders.length === 0 ? 44 : Math.min(300, subfolderList.contentHeight + 10)
            padding: 5
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

            background: ElevatedSurface { level: 1 }
            enter: Transition {
                ParallelAnimation {
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
                    NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
                }
            }
            exit: Transition {
                NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
            }

            contentItem: Item {
                Text {
                    anchors.centerIn: parent
                    visible: breadcrumbSubfolderPopup.subfolders.length === 0
                    text: qsTranslate("BrowserPane", "No subfolders")
                    color: Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: Theme.captionFontSize
                }
                ListView {
                    id: subfolderList
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    visible: breadcrumbSubfolderPopup.subfolders.length > 0
                    model: breadcrumbSubfolderPopup.subfolders
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    delegate: Item {
                        id: subfolderRow
                        required property var modelData
                        readonly property bool isCurrentChild: {
                            const left = String(modelData.path).replace(/[\\/]+$/, "")
                            const right = String(breadcrumbSubfolderPopup.activeChildPath).replace(/[\\/]+$/, "")
                            return Qt.platform.os === "windows"
                                ? left.toLowerCase() === right.toLowerCase()
                                : left === right
                        }
                        width: subfolderList.width
                        height: 30

                        Rectangle {
                            anchors.fill: parent
                            radius: 5
                            color: subfolderMouse.containsMouse ? Theme.explorerSelectionBg : "transparent"
                        }

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 8

                            Image {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 15
                                height: 15
                                source: root.iconPrefix + "folder.svg"
                            }

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 24
                                text: subfolderRow.modelData.name
                                elide: Text.ElideRight
                                color: subfolderRow.isCurrentChild ? Theme.accent : Theme.graphiteInk
                                font.family: Theme.uiFont
                                font.pixelSize: 12
                                font.weight: subfolderRow.isCurrentChild ? Theme.emphasisFontWeight : Font.Normal
                            }
                        }

                        MouseArea {
                            id: subfolderMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                breadcrumbSubfolderPopup.close()
                                root.activate()
                                root.controller.navigateToTypedPath(subfolderRow.modelData.path)
                            }
                        }
                    }
                }
            }
        }

        Popup {
            id: searchPopup
            objectName: "paneSearchPopup-" + root.paneIndex
            property bool clearOnClose: false
            parent: root
            popupType: Popup.Item
            x: Math.max(8, root.width - width - 8)
            y: root.height + 6
            width: Math.max(0, Math.min(360, root.width - 16))
            height: 44
            padding: 6
            modal: false
            dim: false
            focus: true
            closePolicy: Popup.NoAutoClose
            onOpened: {
                clearOnClose = false
                paneSearch.forceActiveFocus()
                paneSearch.selectAll()
            }
            onClosed: {
                searchDebounce.stop()
                if (clearOnClose) {
                    clearOnClose = false
                    paneSearch.clear()
                    if (root.controller) root.controller.setFilterText("")
                }
            }
            background: ElevatedSurface { level: 1 }
            enter: Transition {
                ParallelAnimation {
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast; easing.type: Easing.OutCubic }
                    NumberAnimation { property: "scale"; from: 0.96; to: 1.0; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
                }
            }
            exit: Transition {
                NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast; easing.type: Easing.InCubic }
            }
            contentItem: Item {
                TextField {
                    id: paneSearch
                    objectName: "paneSearchField-" + root.paneIndex
                    anchors.left: parent.left
                    anchors.right: closeSearchButton.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    height: 30
                    enabled: root.controller.currentDirectory.length > 0
                    selectByMouse: true
                    placeholderText: qsTranslate("TopToolbar.ui", "Search files")
                    Accessible.name: placeholderText
                    leftPadding: 28
                    rightPadding: 8
                    topPadding: 0
                    bottomPadding: 0
                    verticalAlignment: TextInput.AlignVCenter
                    color: Theme.graphiteInk
                    placeholderTextColor: Theme.faintInk
                    font.family: Theme.uiFont
                    font.pixelSize: 13
                    onActiveFocusChanged: if (activeFocus) root.activate()
                    onTextEdited: { root.activate(); searchDebounce.restart() }
                    Keys.onEscapePressed: function(event) {
                        root.closeSearch()
                        event.accepted = true
                    }
                    background: Rectangle {
                        radius: 4
                        color: Theme.searchFieldSurface
                        border.width: paneSearch.activeFocus ? 2 : 1
                        border.color: paneSearch.activeFocus ? Theme.searchFieldFocusBorder
                            : paneSearch.hovered ? Theme.searchFieldHoverBorder : Theme.searchFieldBorder
                        Image {
                            x: 8
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14; height: 14
                            source: root.iconPrefix + "search.svg"
                        }
                    }
                }
                AppIconButton {
                    id: closeSearchButton
                    objectName: "paneCloseSearchButton-" + root.paneIndex
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    controlSize: 28
                    renderedIconSize: 14
                    iconSource: root.iconPrefix + "close.svg"
                    toolTipText: qsTr("Close search") + " · Esc"
                    onClicked: root.closeSearch()
                }
            }
        }
        Shortcut {
            sequence: "Esc"
            enabled: root.visible && root.active && searchPopup.visible
            onActivated: root.closeSearch()
        }
        Timer {
            id: searchDebounce
            interval: 120
            onTriggered: root.controller.setFilterText(paneSearch.text)
        }
        Connections {
            target: root.controller
            function onFilterTextChanged() {
                if (paneSearch.text !== root.controller.filterText) paneSearch.text = root.controller.filterText
            }
        }
        Component.onCompleted: paneSearch.text = root.controller.filterText

        // Search trigger: quiet 26x26 icon at rest; expands into a crisp removable
        // chip ("🔍 query ×") when a filter is active and the search popup is closed.
        Rectangle {
            id: searchTriggerButton
            objectName: "paneSearchButton-" + root.paneIndex
            readonly property bool hasActiveFilter: root.controller.filterText.length > 0
            readonly property bool chipMode: hasActiveFilter && !searchPopup.visible
            visible: root.controller.currentDirectory.length > 0
            anchors.right: formatFilterBar.visible ? formatFilterBar.left
                         : unifiedControlsRow.visible ? unifiedControlsRow.left
                         : selectionCount.visible ? selectionCount.left
                         : closeButton.visible ? closeButton.left : parent.right
            anchors.rightMargin: (formatFilterBar.visible || unifiedControlsRow.visible || selectionCount.visible || closeButton.visible) ? 6 : 8
            anchors.verticalCenter: parent.verticalCenter
            width: chipMode ? Math.min(168, searchChipRow.implicitWidth + 16) : 30
            height: 30
            radius: 7
            color: (chipMode || searchPopup.visible)
                   ? (searchTriggerMouse.containsMouse ? Theme.accentHoverSurface : Theme.accentSurface)
                   : (searchTriggerMouse.pressed ? Theme.pressedSurface
                      : searchTriggerMouse.containsMouse ? Theme.softHover : "transparent")
            border.width: chipMode ? 1 : 0
            border.color: Theme.accentBorder
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            Accessible.role: Accessible.Button
            Accessible.name: hasActiveFilter
                             ? qsTr("Filtering: “%1”").arg(root.controller.filterText)
                             : qsTranslate("TopToolbar.ui", "Search files")
            ToolTip.visible: searchTriggerMouse.containsMouse && !clearSearchChipMouse.containsMouse
            ToolTip.delay: 500
            ToolTip.text: (hasActiveFilter
                           ? qsTr("Filtering: “%1”").arg(root.controller.filterText)
                           : qsTranslate("TopToolbar.ui", "Search files"))
                          + " · " + (Qt.platform.os === "osx" ? "⌘F" : "Ctrl+F")

            MouseArea {
                id: searchTriggerMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    if (searchPopup.visible) {
                        searchPopup.clearOnClose = false
                        searchPopup.close()
                    } else {
                        root.focusSearch()
                    }
                }
            }

            Row {
                id: searchChipRow
                anchors.centerIn: parent
                spacing: 4
                z: 1

                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    source: root.iconPrefix + "search.svg"
                    sourceSize: Qt.size(32, 32)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                }

                Text {
                    visible: searchTriggerButton.chipMode
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, 96)
                    text: root.controller.filterText
                    elide: Text.ElideRight
                    color: Theme.accent
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: Theme.emphasisFontWeight
                }

                Rectangle {
                    id: clearSearchChipBtn
                    visible: searchTriggerButton.chipMode
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    radius: 8
                    color: clearSearchChipMouse.containsMouse ? Theme.accentHoverSurface : "transparent"
                    z: 2
                    Text {
                        anchors.centerIn: parent
                        text: "×"
                        color: Theme.accent
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Font.Medium
                    }
                    MouseArea {
                        id: clearSearchChipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: function(mouse) {
                            mouse.accepted = true
                            root.activate()
                            paneSearch.text = ""
                            root.controller.setFilterText("")
                        }
                    }
                }
            }
        }

        // Smart Linear-Style Format Filter (ONLY shown when folder mixes 2+ format types!)
        // Unfiltered: quiet "Filter ▾" trigger; Filtered: crisp Indigo removable chip "RAW · 6 ×"
        Rectangle {
            id: formatFilterBar
            objectName: "paneFormatFilterBar-" + root.paneIndex
            readonly property bool isFiltered: root.activeFormatFilter !== "all" && root.activeFormatMeta !== null
            visible: root.controller.currentDirectory.length > 0 &&
                     root.availableFormatFilters.length > 0 &&
                     (isFiltered || root.width >= (root.unifiedHeaderMode ? 500 : 340))
            anchors.right: unifiedControlsRow.visible ? unifiedControlsRow.left
                         : selectionCount.visible ? selectionCount.left
                         : closeButton.visible ? closeButton.left : parent.right
            anchors.rightMargin: unifiedControlsRow.visible ? 8
                               : (selectionCount.visible || closeButton.visible) ? 6 : 8
            anchors.verticalCenter: parent.verticalCenter
            width: filterTriggerRow.implicitWidth + (isFiltered ? 12 : 16)
            height: 28
            radius: 7
            color: isFiltered ? Theme.accentSurface
                 : (filterBtnMouse.containsMouse || formatFilterPopup.visible ? Theme.softHover : "transparent")
            border.width: 1
            border.color: isFiltered ? Theme.accentBorder
                        : (filterBtnMouse.containsMouse || formatFilterPopup.visible ? Theme.borderStrong : Theme.borderSubtle)
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }

            Row {
                id: filterTriggerRow
                anchors.centerIn: parent
                spacing: 4
                z: 1

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: formatFilterBar.isFiltered
                          ? (root.activeFormatMeta.label + " · " + root.activeFormatMeta.count)
                          : qsTr("Filter")
                    color: formatFilterBar.isFiltered ? Theme.accent : Theme.mutedInk
                    font.family: Theme.uiFont
                    font.pixelSize: 12
                    font.weight: formatFilterBar.isFiltered ? Theme.emphasisFontWeight : Font.Normal
                }

                Image {
                    visible: !formatFilterBar.isFiltered
                    anchors.verticalCenter: parent.verticalCenter
                    width: 11
                    height: 11
                    source: root.iconPrefix + "chevron-down.svg"
                    sourceSize: Qt.size(22, 22)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: true
                    opacity: filterBtnMouse.containsMouse || formatFilterPopup.visible ? 0.85 : 0.6
                }

                Rectangle {
                    id: clearFilterBtn
                    visible: formatFilterBar.isFiltered
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    radius: 8
                    color: clearFilterMouse.containsMouse ? Theme.accentHoverSurface : "transparent"
                    z: 2
                    Text {
                        anchors.centerIn: parent
                        text: "×"
                        color: Theme.accent
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                        font.weight: Font.Medium
                    }
                    MouseArea {
                        id: clearFilterMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: function(mouse) {
                            mouse.accepted = true
                            root.activate()
                            root.controller.setFormatFilter("all")
                        }
                    }
                }
            }

            MouseArea {
                id: filterBtnMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    root.activate()
                    if (formatFilterPopup.visible) formatFilterPopup.close()
                    else formatFilterPopup.open()
                }
            }

            Popup {
                id: formatFilterPopup
                x: Math.max(-formatFilterBar.x + 8, formatFilterBar.width - width)
                y: formatFilterBar.height + 5
                width: 186
                padding: 5
                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                background: ElevatedSurface { level: 1 }
                contentItem: Column {
                    spacing: 2
                    Repeater {
                        model: root.availableFormatFilters
                        delegate: Button {
                            id: fmtOptionBtn
                            required property var modelData
                            readonly property bool selectedOpt: root.activeFormatFilter === modelData.id
                            width: parent ? parent.width : 176
                            height: 28
                            padding: 0
                            hoverEnabled: true
                            onClicked: {
                                root.activate()
                                root.controller.setFormatFilter(fmtOptionBtn.modelData.id)
                                formatFilterPopup.close()
                            }
                            background: Rectangle {
                                radius: 6
                                color: fmtOptionBtn.selectedOpt ? Theme.accentSurface
                                     : fmtOptionBtn.hovered ? Theme.softHover : "transparent"
                            }
                            contentItem: Item {
                                Text {
                                    x: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 12
                                    text: fmtOptionBtn.selectedOpt ? "✓" : ""
                                    color: Theme.accent
                                    font.family: Theme.uiFont
                                    font.pixelSize: 11
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    x: 24
                                    anchors.right: optCountLbl.left
                                    anchors.rightMargin: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: fmtOptionBtn.modelData.label
                                    elide: Text.ElideRight
                                    color: fmtOptionBtn.selectedOpt ? Theme.accent : Theme.graphiteInk
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                    font.weight: fmtOptionBtn.selectedOpt ? Theme.emphasisFontWeight : Font.Normal
                                }
                                Text {
                                    id: optCountLbl
                                    anchors.right: parent.right
                                    anchors.rightMargin: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: String(fmtOptionBtn.modelData.count)
                                    color: fmtOptionBtn.selectedOpt ? Theme.accent : Theme.faintInk
                                    font.family: Theme.monoFont
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }
                }
            }
        }

        // Unified single-pane right controls: shared WorkspaceViewControls
        WorkspaceViewControls {
            id: unifiedControlsRow
            visible: root.unifiedHeaderMode && root.activeDirectoryAvailable
            anchors.right: parent.right
            anchors.rightMargin: 10 + (root.unifiedHeaderMode ? root.captionButtonsWidth : 0)
            anchors.verticalCenter: parent.verticalCenter
            iconPrefix: root.iconPrefix
            displayMode: root.displayMode
            sortMode: root.sortMode
            activePaneAvailable: true
            activeDirectoryAvailable: root.activeDirectoryAvailable
            gridEnabled: true
            galleryEnabled: true
            inspectorVisible: root.inspectorVisible
            rawInspectorHint: root.rawInspectorHint
            compareEnabled: !!root.workspaceController && root.workspaceController.canCompare
            compareSelectionCount: root.workspaceController ? root.workspaceController.workspaceSelectionCount : 0
            showLeadingDivider: formatFilterBar.visible
            compareObjectName: "compareButton"
            onGridRequested: root.workspaceController.setActiveDisplayMode(0)
            onListRequested: root.workspaceController.setActiveDisplayMode(1)
            onGalleryRequested: root.workspaceController.setActiveDisplayMode(2)
            onSortRequested: root.sortMenuRequested()
            onInspectorRequested: root.inspectorToggleRequested()
            onCompareRequested: root.workspaceController.compareSelected()
        }

        Rectangle {
            id: selectionCount
            visible: root.multiplePanes && root.width >= 260 && root.controller.selectionCount > 0
            anchors.right: closeButton.visible ? closeButton.left : parent.right
            anchors.rightMargin: closeButton.visible ? 6 : 8
            anchors.verticalCenter: parent.verticalCenter
            width: selectionCountLabel.implicitWidth + 12
            height: 20
            radius: 5
            color: root.paneIndex === 1 ? Theme.paneSecondarySurface : Theme.accentSurface
            Text {
                id: selectionCountLabel
                anchors.centerIn: parent
                text: qsTranslate("BrowserPane", "%1 selected").arg(root.controller.selectionCount)
                color: root.paneIndex === 1 ? Theme.paneSecondaryAccent : Theme.accent
                font.family: Theme.monoFont
                font.pixelSize: 11
                font.weight: Font.Medium
            }
        }
        AppIconButton {
            id: closeButton
            objectName: "closePaneButton-" + root.paneIndex
            visible: root.multiplePanes
            enabled: !root.controller.transformBusy
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            width: 28
            height: 28
            controlSize: 28
            renderedIconSize: 15
            iconSource: root.iconPrefix + "close.svg"
            toolTipText: qsTranslate("BrowserPane", "Close browser pane")
            onClicked: root.workspaceController.closePane(root.paneIndex)
        }

        AppBrandMenu {
            id: paneBrandMenu
            settingsController: root.settingsController
            onAboutRequested: root.aboutRequested()
            onSettingsRequested: function(section) { root.settingsRequested(section) }
            onCheckForUpdatesRequested: root.checkForUpdatesRequested()
        }
}
