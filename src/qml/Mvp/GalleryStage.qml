pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import MvpViewQml

// Standalone Gallery optical stage + horizontal contact filmstrip extracted from BrowsePage.
Item {
    id: stageRoot

    required property var controller
    required property var workspaceController
    required property var settingsController
    property Item menuCoordinateTarget: stageRoot
    property string iconPrefix: Theme.iconPrefix
    property int displayMode: 2
    property bool contentInteractionEnabled: true
    property bool smoothDisplay: true
    property bool macOS: PlatformInfo.isMacOS
    property bool navigatorVisible: true
    property bool inspectorVisible: false
    property bool useTopWindowBar: false
    property real captionButtonsWidth: 0
    property string openFolderShortcutText: ""
    property string navigatorShortcutText: ""
    property string compareShortcutText: ""
    property bool contextMenusOpen: false

    readonly property real headerHeight: galleryPaneHeader.height
    readonly property string currentPreviewPath: galleryWorkspace.currentPreviewPath
    readonly property bool stripActiveFocus: galleryStrip.visible && galleryStrip.activeFocus

    signal newFolderRequested(string directory)
    signal toggleSidebarRequested()
    signal sortMenuRequested()
    signal toggleInspectorRequested()
    signal aboutRequested()
    signal settingsRequested(int section)
    signal checkForUpdatesRequested()
    signal workspaceContextMenuRequested(real x, real y)
    signal galleryItemMenuRequested(string path, bool isDirectory, real x, real y)
    signal galleryItemMenuCloseRequested()
    signal galleryContextCleared()

    function refreshPixelProbe() { galleryWorkspace.refreshPixelProbe() }
    function handleGalleryImageChanged() {
        if (stageRoot.controller.galleryImageReady && galleryProbeArea.containsMouse) {
            Qt.callLater(function() {
                galleryWorkspace.refreshPixelProbe()
            })
        } else if (galleryWorkspace.pixelProbeText === qsTranslate("FileOperations", "Loading pixel data…")) {
            galleryWorkspace.pixelProbeText = ""
        }
    }
    function resetPreview() { galleryWorkspace.resetPreview() }
    function scheduleSyncSelection() { Qt.callLater(galleryStrip.syncSelectionToCurrent) }
    function fitImage() { galleryWorkspace.fitImage() }
    function showActualPixels() { galleryWorkspace.showActualPixels() }
    function zoomBy(factor: real) { galleryWorkspace.zoomBy(factor) }

    Component.onCompleted: Qt.callLater(galleryStrip.syncSelectionToCurrent)
    Component.onDestruction: {
        if (stageRoot.controller) stageRoot.controller.setGalleryPath("")
        stageRoot.galleryItemMenuCloseRequested()
    }

    PaneHeader {
        id: galleryPaneHeader
        onNewFolderRequested: stageRoot.newFolderRequested(stageRoot.controller.currentDirectory)
        searchReturnTarget: galleryStrip
        enabled: stageRoot.contentInteractionEnabled
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        controller: stageRoot.controller
        workspaceController: stageRoot.workspaceController
        paneIndex: 0
        settingsController: stageRoot.settingsController
        iconPrefix: stageRoot.iconPrefix
        sidebarVisible: stageRoot.navigatorVisible
        inspectorVisible: stageRoot.inspectorVisible
        rawInspectorHint: !!stageRoot.controller && !!stageRoot.controller.canEditRaw
        topToolbarVisible: stageRoot.useTopWindowBar
        captionButtonsWidth: stageRoot.useTopWindowBar ? 0 : stageRoot.captionButtonsWidth
        openFolderShortcutText: stageRoot.openFolderShortcutText
        navigatorShortcutText: stageRoot.navigatorShortcutText
        compareShortcutText: stageRoot.compareShortcutText
        onToggleSidebarRequested: stageRoot.toggleSidebarRequested()
        onOpenFolderRequested: stageRoot.controller.chooseDirectory()
        onAddPaneRequested: stageRoot.workspaceController.addFileManagerPane()
        onSortMenuRequested: stageRoot.sortMenuRequested()
        onInspectorToggleRequested: stageRoot.toggleInspectorRequested()
        onAboutRequested: stageRoot.aboutRequested()
        onSettingsRequested: function(section) { stageRoot.settingsRequested(section) }
        onCheckForUpdatesRequested: stageRoot.checkForUpdatesRequested()
    }

    Item {
        id: galleryWorkspace
        objectName: "galleryWorkspace"
        enabled: stageRoot.contentInteractionEnabled
        property url currentPreviewUrl: ""
        property string currentPreviewPath: ""
        property string currentPreviewName: ""
        property string currentPreviewTechnicalLabel: ""
        property string pixelProbeText: ""
        property bool actualPixels: false
        property real manualZoom: 1.0
        readonly property bool fullResolutionAvailable:
            stageRoot.controller.galleryFullResolution === undefined
                ? false : stageRoot.controller.galleryFullResolution
        readonly property bool useFullResolutionTexture:
            fullResolutionAvailable && !stageRoot.controller.galleryHasRaster && actualPixels && manualZoom >= 1.0 &&
            !stageRoot.smoothDisplay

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
        function applyZoom(newScale, sourceX, sourceY, viewportX, viewportY) {
            const sourceSize = stageRoot.controller.galleryImageSize
            const newW = sourceSize.width * newScale
            const newH = sourceSize.height * newScale
            const newImgX = Math.max(18, (galleryFlick.width - newW) / 2)
            const newImgY = Math.max(18, (galleryFlick.height - newH) / 2)
            const maxCX = Math.max(0, Math.max(galleryFlick.width, newW + 36) - galleryFlick.width)
            const maxCY = Math.max(0, Math.max(galleryFlick.height, newH + 36) - galleryFlick.height)
            actualPixels = true
            manualZoom = newScale
            galleryFlick.contentX = Math.max(0, Math.min(maxCX, newImgX + sourceX * newScale - viewportX))
            galleryFlick.contentY = Math.max(0, Math.min(maxCY, newImgY + sourceY * newScale - viewportY))
        }
        function zoomBy(factor: real) {
            if (!stageRoot.controller.galleryImageReady)
                return
            const sourceSize = stageRoot.controller.galleryImageSize
            if (sourceSize.width <= 0 || sourceSize.height <= 0 ||
                    galleryImage.displayWidth <= 0 || galleryImage.displayHeight <= 0)
                return
            const centerX = galleryFlick.width / 2
            const centerY = galleryFlick.height / 2
            const imagePoint = galleryFlick.mapToItem(galleryImage, centerX, centerY)
            const imageLeft = (galleryImage.width - galleryImage.displayWidth) / 2
            const imageTop = (galleryImage.height - galleryImage.displayHeight) / 2
            const sourceX = Math.max(0, Math.min(sourceSize.width,
                (imagePoint.x - imageLeft) * sourceSize.width / galleryImage.displayWidth))
            const sourceY = Math.max(0, Math.min(sourceSize.height,
                (imagePoint.y - imageTop) * sourceSize.height / galleryImage.displayHeight))
            const oldScale = galleryImage.displayWidth / sourceSize.width
            const newScale = Math.max(0.02, Math.min(32.0, oldScale * factor))
            applyZoom(newScale, sourceX, sourceY, centerX, centerY)
            refreshPixelProbe()
        }
        function updatePixelProbe(viewportX: real, viewportY: real) {
            if (!stageRoot.controller.galleryImageReady || galleryImage.displayWidth <= 0 ||
                    galleryImage.displayHeight <= 0 ||
                    (useFullResolutionTexture && galleryImage.status !== Image.Ready)) {
                pixelProbeText = qsTranslate("FileOperations", "Loading pixel data…")
                return
            }
            const point = galleryFlick.mapToItem(galleryImage, viewportX, viewportY)
            const left = (galleryImage.width - galleryImage.displayWidth) / 2
            const top = (galleryImage.height - galleryImage.displayHeight) / 2
            const sourceSize = stageRoot.controller.galleryImageSize
            const px = Math.floor((point.x - left) * sourceSize.width /
                                  galleryImage.displayWidth)
            const py = Math.floor((point.y - top) * sourceSize.height /
                                  galleryImage.displayHeight)
            const value = stageRoot.controller.probeGalleryPixel(px, py)
            pixelProbeText = value.length > 0 ? value : qsTranslate("BrowsePage", "Outside image")
        }
        function refreshPixelProbe() {
            if (!galleryProbeArea.containsMouse)
                return
            const point = galleryProbeArea.mapToItem(galleryFlick,
                                                     galleryProbeArea.mouseX,
                                                     galleryProbeArea.mouseY)
            updatePixelProbe(point.x, point.y)
        }
        function showPreview(path: string, previewUrl: url, fileName: string, technicalLabel: string, directory: bool) {
            if (directory)
                return
            currentPreviewPath = path
            currentPreviewUrl = previewUrl
            currentPreviewName = fileName
            currentPreviewTechnicalLabel = technicalLabel
            pixelProbeText = ""
            actualPixels = false
            manualZoom = 1.0
            if (visible) stageRoot.controller.setGalleryPath(path)
        }
        function resetPreview() {
            stageRoot.galleryItemMenuCloseRequested()
            currentPreviewPath = ""
            currentPreviewUrl = ""
            currentPreviewName = ""
            currentPreviewTechnicalLabel = ""
            stageRoot.galleryContextCleared()
            pixelProbeText = ""
            actualPixels = false
            manualZoom = 1.0
            stageRoot.controller.setGalleryPath("")
        }

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: galleryPaneHeader.bottom
        anchors.bottom: parent.bottom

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
                    text: stageRoot.controller.galleryInfoText.length > 0
                          ? stageRoot.controller.galleryInfoText
                          : galleryWorkspace.currentPreviewPath.length > 0 ? qsTranslate("BrowsePage", "Loading image information…")
                                                                           : qsTranslate("BrowsePage", "No image selected")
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
                interactive: stageRoot.contentInteractionEnabled
                boundsBehavior: Flickable.StopAtBounds
                onInteractiveChanged: {
                    if (!interactive) cancelFlick()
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
                    smooth: stageRoot.smoothDisplay
                }

                Image {
                    id: galleryImage
                    objectName: "galleryImage"
                    visible: !galleryRasterViewport.visible
                    readonly property bool directPreview: stageRoot.controller.galleryHasRasterPreview
                    readonly property real displayWidth: directPreview ? width : paintedWidth
                    readonly property real displayHeight: directPreview ? height : paintedHeight
                    readonly property bool fitPresentation: !galleryWorkspace.actualPixels &&
                        (directPreview || stageRoot.controller.galleryHasPresentationSize)
                    readonly property real availableWidth: Math.max(1, galleryFlick.width - 36)
                    readonly property real availableHeight: Math.max(1, galleryFlick.height - 36)
                    readonly property real fitScale: fitPresentation
                        ? Math.min(availableWidth / stageRoot.controller.galleryImageSize.width,
                                   availableHeight / stageRoot.controller.galleryImageSize.height) : 1
                    x: galleryWorkspace.actualPixels || fitPresentation
                       ? Math.max(18, (galleryFlick.width - width) / 2) : 18
                    y: galleryWorkspace.actualPixels || fitPresentation
                       ? Math.max(18, (galleryFlick.height - height) / 2) : 18
                    width: galleryWorkspace.actualPixels && stageRoot.controller.galleryImageSize.width > 0
                           ? stageRoot.controller.galleryImageSize.width * galleryWorkspace.manualZoom
                           : fitPresentation ? stageRoot.controller.galleryImageSize.width * fitScale : availableWidth
                    height: galleryWorkspace.actualPixels && stageRoot.controller.galleryImageSize.height > 0
                            ? stageRoot.controller.galleryImageSize.height * galleryWorkspace.manualZoom
                            : fitPresentation ? stageRoot.controller.galleryImageSize.height * fitScale : availableHeight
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
                    smooth: stageRoot.smoothDisplay
                    mipmap: stageRoot.smoothDisplay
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
                    visible: galleryImage.directPreview || (galleryWorkspace.actualPixels && stageRoot.controller.galleryHasRaster)
                    preview: stageRoot.controller.galleryRasterPreview
                    x: galleryFlick.contentX
                    y: galleryFlick.contentY
                    width: galleryFlick.width
                    height: galleryFlick.height
                    raster: stageRoot.controller.galleryRaster
                    imageRect: Qt.rect(galleryImage.x - x, galleryImage.y - y,
                                       galleryImage.width, galleryImage.height)
                    smooth: stageRoot.smoothDisplay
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
                    onPositionChanged: function(mouse) {
                        const point = mapToItem(galleryFlick, mouse.x, mouse.y)
                        galleryWorkspace.updatePixelProbe(point.x, point.y)
                    }
                    onExited: {
                        stageRoot.controller.probeGalleryPixel(-1, -1)
                        galleryWorkspace.pixelProbeText = ""
                    }
                    onWheel: function(wheel) {
                        if (!stageRoot.controller.galleryImageReady)
                            return
                        const sourceSize = stageRoot.controller.galleryImageSize
                        if (sourceSize.width <= 0 || sourceSize.height <= 0 ||
                                galleryImage.displayWidth <= 0 || galleryImage.displayHeight <= 0)
                            return
                        const imagePoint = mapToItem(galleryImage, wheel.x, wheel.y)
                        const imageLeft = (galleryImage.width - galleryImage.displayWidth) / 2
                        const imageTop = (galleryImage.height - galleryImage.displayHeight) / 2
                        const sourceX = Math.max(0, Math.min(sourceSize.width,
                            (imagePoint.x - imageLeft) * sourceSize.width / galleryImage.displayWidth))
                        const sourceY = Math.max(0, Math.min(sourceSize.height,
                            (imagePoint.y - imageTop) * sourceSize.height / galleryImage.displayHeight))
                        const oldScale = galleryImage.displayWidth / sourceSize.width
                        const factor = Math.pow(1.2, wheel.angleDelta.y / 120.0)
                        const newScale = Math.max(0.02, Math.min(32.0, oldScale * factor))
                        const viewportPoint = mapToItem(galleryFlick, wheel.x, wheel.y)
                        galleryWorkspace.applyZoom(newScale, sourceX, sourceY, viewportPoint.x, viewportPoint.y)
                        galleryWorkspace.updatePixelProbe(viewportPoint.x, viewportPoint.y)
                        wheel.accepted = true
                    }
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.BackButton) {
                            stageRoot.controller.navigateBack()
                            return
                        }
                        if (mouse.button === Qt.ForwardButton) {
                            stageRoot.controller.navigateForward()
                            return
                        }
                        if (mouse.button === Qt.RightButton && galleryWorkspace.currentPreviewPath.length > 0) {
                            if (stageRoot.controller.selectedPaths.indexOf(galleryWorkspace.currentPreviewPath) < 0)
                                stageRoot.controller.selectPath(galleryWorkspace.currentPreviewPath)
                            const point = mapToItem(stageRoot.menuCoordinateTarget, mouse.x, mouse.y)
                            stageRoot.galleryItemMenuRequested(galleryWorkspace.currentPreviewPath, false, point.x, point.y)
                        } else if (mouse.button === Qt.RightButton) {
                            const blankPoint = mapToItem(stageRoot.menuCoordinateTarget, mouse.x, mouse.y)
                            stageRoot.workspaceContextMenuRequested(blankPoint.x, blankPoint.y)
                        } else if (galleryWorkspace.currentPreviewPath.length > 0) {
                            galleryStrip.keyboardNavigating = false
                            galleryStrip.forceActiveFocus(Qt.MouseFocusReason)
                            stageRoot.controller.selectPath(galleryWorkspace.currentPreviewPath)
                        }
                    }
                    onDoubleClicked: {
                        if (galleryWorkspace.currentPreviewPath.length > 0)
                            stageRoot.controller.activatePath(galleryWorkspace.currentPreviewPath)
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
                    readonly property bool formatFiltered: (stageRoot.controller.formatFilter || "all") !== "all"
                    text: stageRoot.controller.scanning
                          ? qsTranslate("BrowserPane", "Scanning folder…")
                          : stageRoot.controller.filterText.length > 0
                            ? qsTranslate("BrowserPane", "No files match “%1”").arg(stageRoot.controller.filterText)
                            : formatFiltered
                              ? qsTranslate("BrowserPane", "No matching images for this format filter")
                              : qsTranslate("BrowserPane", "No supported images in this folder\nChoose another folder or drop images here")
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.canvasBackgroundMode === "white" ? Theme.mutedInk
                         : Theme.canvasDark ? (Theme.canvasBackgroundMode === "neutral" ? "#F4F4F6" : "#9E9EA8")
                         : "#18181B"
                    font.family: Theme.uiFont
                    font.pixelSize: 13
                    lineHeight: 1.45
                }
                SettingsButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !stageRoot.controller.scanning &&
                             (stageRoot.controller.filterText.length > 0 || (stageRoot.controller.formatFilter || "all") !== "all")
                    text: stageRoot.controller.filterText.length > 0
                          ? qsTranslate("BrowserPane", "Clear search")
                          : qsTranslate("BrowserPane", "Show all formats")
                    onClicked: {
                        stageRoot.controller.setFilterText("")
                        if (stageRoot.controller.setFormatFilter !== undefined)
                            stageRoot.controller.setFormatFilter("all")
                    }
                }
                SettingsButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !stageRoot.controller.scanning &&
                             stageRoot.controller.filterText.length === 0 && (stageRoot.controller.formatFilter || "all") === "all"
                    text: qsTranslate("BrowserPane", "Open folder…")
                    onClicked: stageRoot.controller.chooseDirectory()
                }
            }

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
                        iconSource: Theme.iconPrefix + "zoom-out.svg"
                        toolTipText: qsTranslate("BrowsePage", "Zoom out")
                        enabled: galleryWorkspace.currentPreviewPath.length > 0 && stageRoot.controller.galleryImageReady
                        onClicked: galleryWorkspace.zoomBy(1.0 / 1.25)
                    }
                    Text {
                        id: galleryZoomLabel
                        anchors.verticalCenter: parent.verticalCenter
                        width: 48
                        horizontalAlignment: Text.AlignHCenter
                        text: {
                            const sourceSize = stageRoot.controller.galleryImageSize
                            if (!stageRoot.controller.galleryImageReady || !sourceSize ||
                                    sourceSize.width <= 0 || sourceSize.height <= 0)
                                return "—"
                            if (galleryWorkspace.actualPixels)
                                return Math.round(galleryWorkspace.manualZoom * 100) + "%"
                            if (galleryImage.displayWidth <= 0 || galleryImage.displayHeight <= 0)
                                return "—"
                            const scale = Math.min(galleryImage.displayWidth / sourceSize.width,
                                                   galleryImage.displayHeight / sourceSize.height)
                            return Math.round(scale * 100) + "%"
                        }
                        color: Theme.inspectionText
                        font.family: Theme.monoFont
                        font.pixelSize: 11
                    }
                    AppIconButton {
                        objectName: "galleryZoomInButton"
                        controlSize: 26
                        renderedIconSize: 15
                        iconSource: Theme.iconPrefix + "zoom-in.svg"
                        toolTipText: qsTranslate("BrowsePage", "Zoom in")
                        enabled: galleryWorkspace.currentPreviewPath.length > 0 && stageRoot.controller.galleryImageReady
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
                        iconSource: Theme.iconPrefix + "actual-size.svg"
                        toolTipText: qsTranslate("BrowsePage", "100% (1:1)")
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
                        iconSource: Theme.iconPrefix + "fit.svg"
                        toolTipText: qsTranslate("BrowsePage", "Fit to window")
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
                        iconSource: Theme.iconPrefix + "fullscreen.svg"
                        toolTipText: qsTranslate("BrowsePage", "Open full screen")
                        enabled: galleryWorkspace.currentPreviewPath.length > 0
                        onClicked: stageRoot.controller.activatePath(galleryWorkspace.currentPreviewPath)
                    }
                }
            }
        }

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
                function isBlankAt(x: real, y: real): bool {
                    const item = itemAt(x + contentX, y + contentY)
                    if (!item) return true
                    const localX = x + contentX - item.x
                    const localY = y + contentY - item.y
                    return localX < 3 || localX >= item.width - 3 || localY < 3 || localY >= item.height - 3
                }
                model: stageRoot.displayMode === 2 && stageRoot.workspaceController.paneCount === 1
                       ? stageRoot.controller.thumbnails : null
                currentIndex: 0
                cellWidth: 108
                cellHeight: Math.max(72, height)
                boundsBehavior: Flickable.StopAtBounds
                interactive: stageRoot.contentInteractionEnabled
                reuseItems: true
                keyNavigationEnabled: true
                activeFocusOnTab: true
                property bool keyboardNavigating: false
                property bool keyboardSelectPending: false
                property bool keyboardExtendSelection: false
                property bool keyboardKeepSelection: false
                property Item hoveredDelegate: null
                property string hoveredPath: ""
                property string hoveredFileName: ""
                property string hoveredTechnicalLabel: ""
                property bool hoveredIsDirectory: false
                readonly property var currentTile: currentItem
                function tileAt(index: int) : var {
                    return itemAtIndex(index) || currentItem
                }

                function applyPendingKeyboardSelection() {
                    const activeItem = currentTile
                    if (!keyboardSelectPending || !activeItem)
                        return
                    const keepOnly = keyboardKeepSelection
                    const extend = keyboardExtendSelection
                    keyboardSelectPending = false
                    keyboardExtendSelection = false
                    keyboardKeepSelection = false
                    positionViewAtIndex(currentIndex, GridView.Contain)
                    galleryWorkspace.showPreview(activeItem.path,
                                                 activeItem.thumbnailUrl,
                                                 activeItem.fileName,
                                                 activeItem.technicalLabel,
                                                 activeItem.isDirectory)
                    if (!keepOnly)
                        stageRoot.controller.selectPath(activeItem.path, extend, false)
                }
                function syncSelectionToCurrent() {
                    if (!galleryWorkspace.visible || !stageRoot.controller)
                        return
                    const selected = stageRoot.controller.selectedPaths
                    let index = -1
                    let targetPath = ""
                    if (selected && selected.length > 0) {
                        targetPath = String(selected[0])
                        index = stageRoot.controller.thumbnailIndexForPath(targetPath)
                    }
                    if (index < 0 && count > 0)
                        index = 0
                    if (index >= 0) {
                        keyboardNavigating = false
                        currentIndex = index
                        positionViewAtIndex(index, GridView.Contain)
                        const item = tileAt(index)
                        if (item && !item.isDirectory) {
                            if (galleryWorkspace.currentPreviewPath !== item.path) {
                                galleryWorkspace.showPreview(item.path,
                                                             item.thumbnailUrl,
                                                             item.fileName,
                                                             item.technicalLabel,
                                                             item.isDirectory)
                            }
                        } else if (targetPath.length > 0 && galleryWorkspace.currentPreviewPath !== targetPath) {
                            galleryWorkspace.showPreview(
                                targetPath,
                                "image://thumbnail/" + encodeURIComponent(targetPath) + "?v=0",
                                "", "", false)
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
                    const activeItem = currentTile
                    if (keyboardSelectPending) {
                        applyPendingKeyboardSelection()
                    } else if (keyboardNavigating && activeItem) {
                        positionViewAtIndex(currentIndex, GridView.Contain)
                        galleryWorkspace.showPreview(activeItem.path,
                                                     activeItem.thumbnailUrl,
                                                     activeItem.fileName,
                                                     activeItem.technicalLabel,
                                                     activeItem.isDirectory)
                        if (!keyboardKeepSelection)
                            stageRoot.controller.selectPath(activeItem.path, false, false)
                    }
                }
                Keys.onPressed: function(event) {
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
                    } else if ((event.key === Qt.Key_Space || (!stageRoot.macOS &&
                                (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))) && currentTile) {
                        const activeItem = currentTile
                        keyboardNavigating = true
                        galleryWorkspace.showPreview(activeItem.path,
                                                     activeItem.thumbnailUrl,
                                                     activeItem.fileName,
                                                     activeItem.technicalLabel,
                                                     activeItem.isDirectory)
                        stageRoot.controller.selectPath(activeItem.path, false, event.key === Qt.Key_Space)
                        if (event.key !== Qt.Key_Space)
                            stageRoot.controller.activatePath(activeItem.path)
                        event.accepted = true
                    }
                }
                onInteractiveChanged: {
                    if (!interactive) cancelFlick()
                }

                cacheBuffer: Math.round(Math.max(0, width) * 0.5)
                ThumbnailViewport { view: galleryStrip; controller: stageRoot.controller }

                WheelHandler {
                    id: filmstripWheel
                    enabled: stageRoot.contentInteractionEnabled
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
                    id: galleryDelegate
                    property bool thumbnailDemand: false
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
                        stageRoot.workspaceController && stageRoot.workspaceController.workspaceSelectionCount > 1
                        ? selectionOrdinal : 0

                    property url previewUrl: thumbnailUrl

                    onTechnicalLabelChanged: {
                        if (galleryWorkspace.currentPreviewPath === galleryDelegate.path)
                            galleryWorkspace.currentPreviewTechnicalLabel = technicalLabel
                    }
                    onThumbnailUrlChanged: {
                        if (galleryWorkspace.currentPreviewPath === galleryDelegate.path)
                            galleryWorkspace.currentPreviewUrl = thumbnailUrl
                    }

                    Component.onCompleted: {
                        if (galleryWorkspace.visible && galleryDelegate.isSelected &&
                                stageRoot.controller.selectionCount === 1 &&
                                galleryWorkspace.currentPreviewPath !== galleryDelegate.path) {
                            galleryStrip.currentIndex = galleryDelegate.index
                            galleryWorkspace.showPreview(galleryDelegate.path, galleryDelegate.thumbnailUrl,
                                                         galleryDelegate.fileName,
                                                         galleryDelegate.technicalLabel,
                                                         galleryDelegate.isDirectory)
                        } else if (galleryWorkspace.visible && galleryDelegate.index === 0 &&
                                   stageRoot.controller.selectionCount === 0 &&
                                   galleryWorkspace.currentPreviewPath.length === 0) {
                            galleryWorkspace.showPreview(galleryDelegate.path, galleryDelegate.thumbnailUrl,
                                                         galleryDelegate.fileName,
                                                         galleryDelegate.technicalLabel,
                                                         galleryDelegate.isDirectory)
                        }
                    }

                    width: galleryStrip.cellWidth
                    height: galleryStrip.cellHeight

                    Component.onDestruction: {
                        if (galleryStrip.hoveredDelegate === galleryCard)
                            galleryStrip.hoveredDelegate = null
                    }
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
                                readonly property bool cropToFill: !stageRoot.settingsController || stageRoot.settingsController.thumbnailPresentation !== "fit"
                                source: galleryDelegate.thumbnailDemand && !galleryDelegate.isDirectory
                                        ? galleryDelegate.thumbnailUrl.toString() + "&shape=strip"
                                          + (cropToFill ? "-fill" : "") : ""
                                visible: !galleryDelegate.isDirectory
                                sourceSize: Qt.size(220, 160)
                                asynchronous: true
                                cache: false
                                fillMode: cropToFill ? Image.PreserveAspectCrop : Image.PreserveAspectFit
                                smooth: stageRoot.smoothDisplay
                                mipmap: stageRoot.smoothDisplay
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
                            onContainsMouseChanged: {
                                if (containsMouse) {
                                    galleryStrip.hoveredDelegate = galleryCard
                                    galleryStrip.hoveredPath = galleryDelegate.path
                                    galleryStrip.hoveredFileName = galleryDelegate.fileName
                                    galleryStrip.hoveredTechnicalLabel = galleryDelegate.technicalLabel
                                    galleryStrip.hoveredIsDirectory = galleryDelegate.isDirectory
                                } else if (galleryStrip.hoveredDelegate === galleryCard) {
                                    galleryStrip.hoveredDelegate = null
                                }
                            }
                            onClicked: function(mouse) {
                                if (mouse.button === Qt.BackButton) {
                                    stageRoot.controller.navigateBack()
                                    return
                                }
                                if (mouse.button === Qt.ForwardButton) {
                                    stageRoot.controller.navigateForward()
                                    return
                                }
                                galleryStrip.keyboardNavigating = false
                                galleryStrip.forceActiveFocus(Qt.MouseFocusReason)
                                galleryStrip.currentIndex = galleryDelegate.index
                                galleryWorkspace.showPreview(galleryDelegate.path,
                                                             galleryDelegate.thumbnailUrl,
                                                             galleryDelegate.fileName,
                                                             galleryDelegate.technicalLabel,
                                                             galleryDelegate.isDirectory)
                                if (mouse.button === Qt.RightButton) {
                                    if (!galleryDelegate.isSelected)
                                        stageRoot.controller.selectPath(galleryDelegate.path)
                                    const point = mapToItem(stageRoot.menuCoordinateTarget, mouse.x, mouse.y)
                                    stageRoot.galleryItemMenuRequested(galleryDelegate.path, galleryDelegate.isDirectory, point.x, point.y)
                                    return
                                }
                                const toggle = (mouse.modifiers & Qt.ControlModifier) || (mouse.modifiers & Qt.MetaModifier)
                                const extend = (mouse.modifiers & Qt.ShiftModifier)
                                stageRoot.controller.selectPath(galleryDelegate.path, extend, toggle)
                            }
                            onDoubleClicked: stageRoot.controller.activatePath(galleryDelegate.path)
                        }
                        DragHandler {
                            id: galleryDragHandler
                            enabled: stageRoot.contentInteractionEnabled && !stageRoot.contextMenusOpen
                            acceptedButtons: Qt.LeftButton
                            target: null
                            onActiveChanged: {
                                if (!active) return
                                if (galleryStrip.hoveredDelegate === galleryCard)
                                    galleryStrip.hoveredDelegate = null
                                if (!galleryDelegate.isSelected)
                                    stageRoot.controller.selectPath(galleryDelegate.path)
                                const edge = galleryDelegate.thumbnailDemand && !galleryDelegate.isDirectory ? 256 : 0
                                stageRoot.controller.startFileDrag(galleryDelegate.path, Qt.size(edge, edge),
                                    Qt.point(galleryDelegate.width / 2, Math.min(galleryDelegate.height / 2, 40)))
                            }
                        }
                    }
                }

                ScrollBar.horizontal: AppScrollBar {}

                // Shared strip tooltip avoids instantiating a Popup per delegate.
                FileToolTip {
                    objectName: "galleryFileToolTip"
                    parent: galleryStrip.hoveredDelegate ? galleryStrip.hoveredDelegate : galleryStrip
                    path: galleryStrip.hoveredPath
                    fileName: galleryStrip.hoveredFileName
                    technicalLabel: galleryStrip.hoveredTechnicalLabel
                    directory: galleryStrip.hoveredIsDirectory
                    visible: galleryStrip.visible && galleryStrip.hoveredDelegate !== null &&
                             galleryStrip.hoveredPath.length > 0 && !stageRoot.contextMenusOpen
                }

                MouseArea {
                    anchors.fill: parent
                    enabled: stageRoot.contentInteractionEnabled
                    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
                    onPressed: function(mouse) {
                        mouse.accepted = mouse.button === Qt.BackButton || mouse.button === Qt.ForwardButton ||
                                         galleryStrip.isBlankAt(mouse.x, mouse.y)
                    }
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.BackButton) {
                            stageRoot.controller.navigateBack()
                            return
                        }
                        if (mouse.button === Qt.ForwardButton) {
                            stageRoot.controller.navigateForward()
                            return
                        }
                        if (!galleryStrip.isBlankAt(mouse.x, mouse.y)) return
                        if (mouse.button === Qt.RightButton) {
                            const point = mapToItem(stageRoot.menuCoordinateTarget, mouse.x, mouse.y)
                            stageRoot.workspaceContextMenuRequested(point.x, point.y)
                            return
                        }
                        stageRoot.workspaceController.clearSelection()
                        galleryStrip.forceActiveFocus(Qt.MouseFocusReason)
                    }
                }
            }
        }
    }
}
