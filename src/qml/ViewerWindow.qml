pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MvpViewQml

ApplicationWindow {
    id: viewer
    objectName: "standaloneViewerWindow"
    required property var host
    required property var viewerController
    required property var viewerProperties
    required property var viewerRawParameters
    required property var viewerClipboard
    readonly property var imageCanvas: canvas.item
    readonly property var controlsItem: controls.item
    readonly property Item presentationOverlay: Overlay.overlay
    readonly property bool windowedMode: !host.fullScreen
    readonly property real topBarHeight: host.windowChrome.supported ? 40 : 38
    readonly property real unifiedTitleBarHeight: (host.windowChrome.supported && windowedMode) ? topBarHeight : 0
    readonly property rect titleBarLeftControls: Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarCenterControls: Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarRightControls:
        (host.windowChrome.supported && windowedMode)
        ? Qt.rect(topRightGroup.x - 6, 0, topRightGroup.width + 12, topBarHeight)
        : Qt.rect(0, 0, 0, 0)
    readonly property bool isSmallImage:
        Boolean(viewerController.imageSize && viewerController.imageSize.width > 0
                && viewerController.imageSize.height > 0
                && viewerController.imageSize.width <= 540
                && viewerController.imageSize.height <= 420)
    readonly property bool canCompareSelection:
        !host.includeSiblings && viewerController.paths.length >= 2 && viewerController.paths.length <= 4
    readonly property var canvasNavigation: {
        if (!imageCanvas)
            return ({ "visible": false, "zoom": "—%", "fit": true })
        const revision = imageCanvas.navigationRevision
        const state = imageCanvas.navigationState(0)
        return state || ({ "visible": false, "zoom": "—%", "fit": true })
    }
    readonly property string zoomLabel:
        (canvasNavigation && canvasNavigation.zoom) ? String(canvasNavigation.zoom) : "—%"
    readonly property bool canvasInFitMode:
        !canvasNavigation || canvasNavigation.fit !== false
    readonly property string windowTitleText: viewerController.fileName || qsTr("Lumen")
    readonly property string studioIconPrefix: "image://icons/dark/"

    property bool hudMotionAwake: false
    readonly property bool hudHovered:
        topOverlayHover.hovered || bottomPillHover.hovered || host.windowChrome.hoveredCaptionButton >= 0
    readonly property bool hudModalHeld:
        displayMenu.visible || Boolean(controlsItem &&
            (controlsItem.hasBlockingModal || controlsItem.externalModalVisible))
    readonly property bool hudVisible:
        visible && windowedMode && (hudMotionAwake || hudHovered || hudModalHeld)

    property var pendingContextMenuPosition: null
    property bool pendingOpenFilePicker: false
    property bool pendingShowProperties: false
    property bool pendingEditRawParameters: false
    property string pendingDisplayToggle: ""

    minimumWidth: 540
    minimumHeight: 420
    flags: host.windowChrome.supported
           ? Qt.Window | Qt.FramelessWindowHint | Qt.WindowSystemMenuHint
             | Qt.WindowMinimizeButtonHint | Qt.WindowMaximizeButtonHint
             | Qt.WindowCloseButtonHint
           : (PlatformInfo.isMacOS
              ? Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint
              : Qt.Window)
    title: windowTitleText
    color: Theme.canvasBackground
    palette.window: Theme.shellSurface
    palette.windowText: Theme.graphiteInk
    palette.base: Theme.canvasSurface
    palette.text: Theme.graphiteInk
    palette.button: Theme.raisedSurface
    palette.buttonText: Theme.graphiteInk
    palette.highlight: Theme.explorerSelectionBg
    palette.highlightedText: Theme.graphiteInk
    topPadding: 0
    visible: false

    function wakeHud(durationMs) {
        if (!viewer.windowedMode || !viewer.visible)
            return
        viewer.hudMotionAwake = true
        hudIdleTimer.interval = durationMs === undefined ? 1800 : durationMs
        hudIdleTimer.restart()
    }

    function prepareForImages() {
        displayMenu.dismiss()
        if (viewer.controlsItem)
            viewer.controlsItem.prepareForImages()
    }

    function returnFocusToViewer() {
        if (viewer.controlsItem)
            viewer.controlsItem.forceActiveFocus()
    }

    function ensureControlsLoaded() {
        if (viewer.controlsItem)
            return viewer.controlsItem
        controls.asynchronous = false
        controls.active = true
        return viewer.controlsItem
    }

    function triggerProperties() {
        const loaded = ensureControlsLoaded()
        if (loaded)
            loaded.showPropertiesDialog()
        else
            viewer.pendingShowProperties = true
    }

    function triggerRawParameters() {
        const loaded = ensureControlsLoaded()
        if (loaded)
            loaded.editRawParameters()
        else
            viewer.pendingEditRawParameters = true
    }

    function toggleDisplayOption(option) {
        const loaded = ensureControlsLoaded()
        if (!loaded) {
            viewer.pendingDisplayToggle = option
            return
        }
        if (option === "thumbnail")
            loaded.thumbnailVisible = !loaded.thumbnailVisible
        else if (option === "pixel")
            loaded.pixelValueVisible = !loaded.pixelValueVisible
        returnFocusToViewer()
    }

    onHudVisibleChanged: viewer.host.setHudVisible(viewer.hudVisible)
    onWindowedModeChanged: if (windowedMode) wakeHud(1400)

    Connections {
        target: viewer.host.windowChrome
        function onCaptionStateChanged() {
            if (viewer.host.windowChrome.hoveredCaptionButton >= 0)
                viewer.wakeHud(1800)
        }
    }

    Timer {
        id: hudIdleTimer
        interval: 1800
        running: viewer.windowedMode && viewer.hudMotionAwake && !viewer.hudHovered && !viewer.hudModalHeld
        onTriggered: viewer.hudMotionAwake = false
    }

    Binding {
        target: viewer.host.windowChrome
        property: "modalActive"
        value: viewer.hudModalHeld
    }

    Item {
        id: viewerRoot
        anchors.fill: parent

        HoverHandler {
            id: windowHover
            enabled: viewer.visible && viewer.windowedMode
            blocking: false
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onPointChanged: viewer.wakeHud(1800)
            onHoveredChanged: {
                if (hovered) {
                    viewer.wakeHud(1800)
                } else {
                    hudIdleTimer.stop()
                    viewer.hudMotionAwake = false
                }
            }
        }

        // Full-bleed optical canvas stage: fills 100% of the window frame edge-to-edge.
        Item {
            id: viewerStage
            anchors.fill: parent

            Loader {
                id: canvas
                anchors.fill: parent
                active: viewer.visible && !viewer.viewerController.panoramaEnabled
                sourceComponent: ProductionFullScreenCanvas {
                    controller: viewer.viewerController
                    settingsController: AppRuntime.appSettings
                    dragWindowWhenFit: viewer.windowedMode
                    preventFitUpscale: viewer.windowedMode && viewer.isSmallImage
                    preventZoomBelowFit: viewer.windowedMode
                    pixelValueEnabled: viewer.controlsItem ? viewer.controlsItem.pixelValueVisible : false
                    onImageFrameRendered: {
                        viewer.host.reportImageDrawn()
                        controls.active = true
                    }
                    onCloseRequested: {
                        if (!viewer.controlsItem)
                            viewer.host.toggleFullScreen()
                    }
                    onContextMenuRequested: function(position) {
                        if (viewer.controlsItem)
                            return
                        viewer.pendingContextMenuPosition = position
                        controls.asynchronous = false
                        controls.active = true
                        if (viewer.controlsItem) {
                            const pos = viewer.pendingContextMenuPosition
                            viewer.pendingContextMenuPosition = null
                            viewer.controlsItem.showContextMenuAt(pos)
                        }
                    }
                }
            }

            // Defer the inspector and menus until pixels are ready or the user needs them.
            Loader {
                id: controls
                anchors.fill: parent
                active: false
                asynchronous: true
                Component.onCompleted: setSource("StandaloneViewerControls.qml", { viewerWindow: viewer })
                onLoaded: {
                    const loadedControls = viewer.controlsItem
                    if (!loadedControls)
                        return
                    loadedControls.forceActiveFocus()
                    if (viewer.viewerController.rawParametersRequired || viewer.pendingEditRawParameters) {
                        viewer.pendingEditRawParameters = false
                        loadedControls.editRawParameters()
                    }
                    if (viewer.pendingShowProperties) {
                        viewer.pendingShowProperties = false
                        loadedControls.showPropertiesDialog()
                    }
                    if (viewer.pendingDisplayToggle.length > 0) {
                        const option = viewer.pendingDisplayToggle
                        viewer.pendingDisplayToggle = ""
                        if (option === "thumbnail")
                            loadedControls.thumbnailVisible = !loadedControls.thumbnailVisible
                        else if (option === "pixel")
                            loadedControls.pixelValueVisible = !loadedControls.pixelValueVisible
                    }
                    if (viewer.pendingContextMenuPosition !== null) {
                        const pos = viewer.pendingContextMenuPosition
                        viewer.pendingContextMenuPosition = null
                        loadedControls.showContextMenuAt(pos)
                    }
                    if (viewer.pendingOpenFilePicker) {
                        viewer.pendingOpenFilePicker = false
                        loadedControls.openFilePickerRequested()
                    }
                }
            }

            Loader {
                id: loadingIndicator
                anchors.centerIn: parent
                visible: viewer.visible && !controls.item && viewer.viewerController.loading
                active: false
                sourceComponent: Rectangle {
                    implicitWidth: Math.min(viewerStage.width, label.implicitWidth + 32)
                    implicitHeight: label.implicitHeight + 20
                    radius: Theme.popupRadius
                    color: Theme.inspectionOverlay
                    Text {
                        id: label
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.margins: 16
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTranslate("FullScreenPage", "Loading %1…").arg(viewer.viewerController.fileName)
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: Theme.inspectionText
                        font.family: Theme.uiFont
                        font.pixelSize: 12
                    }
                }
            }
        }

        // Always-live top drag zone on macOS/Linux so grabbing the top edge moves the window
        // even after the floating chrome has faded out.
        Item {
            id: topDragZone
            visible: viewer.windowedMode && !viewer.host.windowChrome.supported
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.rightMargin: viewer.hudVisible ? parent.width - topRightGroup.x : 0
            height: viewer.topBarHeight
            z: 45

            DragHandler {
                target: null
                acceptedButtons: Qt.LeftButton
                onActiveChanged: if (active) viewer.startSystemMove()
            }
            TapHandler {
                acceptedButtons: Qt.LeftButton
                onDoubleTapped: {
                    if (viewer.visibility === Window.Maximized)
                        viewer.showNormal()
                    else
                        viewer.showMaximized()
                }
            }
        }

        // Top soft vignette chrome: no solid slab, dissolves completely when idle.
        Rectangle {
            id: topOverlay
            objectName: "standaloneViewerTopOverlay"
            visible: viewer.windowedMode && opacity > 0.001
            opacity: viewer.hudVisible ? 1.0 : 0.0
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 58
            z: 50

            Behavior on opacity {
                NumberAnimation {
                    duration: viewer.hudVisible ? 160 : 280
                    easing.type: viewer.hudVisible ? Easing.OutCubic : Easing.InOutCubic
                }
            }

            gradient: Gradient {
                GradientStop { position: 0.0; color: "#7A0A0A0D" }
                GradientStop { position: 0.55; color: "#360A0A0D" }
                GradientStop { position: 1.0; color: "#000A0A0D" }
            }

            HoverHandler {
                id: topOverlayHover
                enabled: viewer.windowedMode
                blocking: false
            }

            Item {
                id: topHeaderBar
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: viewer.topBarHeight

                Text {
                    id: topTitleText
                    objectName: "standaloneViewerTitleText"
                    anchors.left: parent.left
                    anchors.leftMargin: PlatformInfo.isMacOS ? 78 : 14
                    anchors.right: topRightGroup.left
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: viewer.windowTitleText
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    color: "#F4F4F6"
                    font.family: Theme.uiFont
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }

                RowLayout {
                    id: topRightGroup
                    enabled: viewer.hudVisible
                    anchors.right: parent.right
                    anchors.rightMargin: 10 + (viewer.host.windowChrome.supported ? viewer.host.windowChrome.captionButtonsWidth : 0)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    // Conditional: Compare opened 2-4 images
                    Button {
                        id: compareButton
                        objectName: "viewerCompareButton"
                        visible: viewer.canCompareSelection
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: compareRow.implicitWidth + 14
                        padding: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTranslate("FullScreenPage", "Compare opened images")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTranslate("FullScreenPage", "Compare opened images")
                        ToolTip.delay: 500
                        onClicked: viewer.host.openCompare()
                        background: Rectangle {
                            radius: 13
                            color: compareButton.down ? "#CC383D6E"
                                 : compareButton.hovered ? "#C42E335C" : "#A6232645"
                            border.width: 1
                            border.color: "#558E97FF"
                        }
                        contentItem: Item {
                            Row {
                                id: compareRow
                                anchors.centerIn: parent
                                spacing: 5
                                Image {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 14; height: 14
                                    source: viewer.studioIconPrefix + "compare.svg"
                                    sourceSize: Theme.iconSourceSize(14, 14, Screen.devicePixelRatio)
                                }
                                Text {
                                    visible: viewer.width >= 680
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("Compare")
                                    color: Theme.studioAccentText
                                    font.family: Theme.uiFont
                                    font.pixelSize: 12
                                    font.weight: Theme.emphasisFontWeight
                                }
                            }
                        }
                    }

                    // Conditional: RAW / YUV parameters
                    Button {
                        id: rawParametersButton
                        objectName: "viewerRawParametersButton"
                        visible: viewer.viewerController.rawFile
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: rawRow.implicitWidth + 14
                        padding: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTranslate("FullScreenPage", "Set RAW/YUV parameters")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTranslate("FullScreenPage", "Set RAW/YUV parameters")
                        ToolTip.delay: 500
                        onClicked: viewer.triggerRawParameters()
                        background: Rectangle {
                            radius: 13
                            color: rawParametersButton.down ? "#CC2C2C34"
                                 : rawParametersButton.hovered ? "#B824242B" : "#9016161B"
                            border.width: 1
                            border.color: "#33FFFFFF"
                        }
                        contentItem: Item {
                            Row {
                                id: rawRow
                                anchors.centerIn: parent
                                spacing: 4
                                Image {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 13; height: 13
                                    source: viewer.studioIconPrefix + "settings.svg"
                                    sourceSize: Theme.iconSourceSize(13, 13, Screen.devicePixelRatio)
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: qsTr("RAW")
                                    color: "#F0F0F4"
                                    font.family: Theme.uiFont
                                    font.pixelSize: 11
                                    font.weight: Theme.emphasisFontWeight
                                }
                            }
                        }
                    }

                    // Conditional: 360° panorama view toggle
                    AppIconButton {
                        id: panoramaButton
                        objectName: "viewerPanoramaButton"
                        visible: viewer.viewerController.panoramaAvailable
                        controlSize: 28
                        renderedIconSize: 15
                        forceDark: true
                        focusPolicy: Qt.NoFocus
                        toggleSemantic: true
                        activeState: viewer.viewerController.panoramaEnabled
                        iconSource: viewer.studioIconPrefix + "panorama.svg"
                        toolTipText: viewer.viewerController.panoramaEnabled
                            ? qsTranslate("FullScreenPage", "Switch to flat view")
                            : qsTranslate("FullScreenPage", "View in 360°")
                        shortcutText: "V"
                        onClicked: {
                            viewer.viewerController.setPanoramaEnabled(!viewer.viewerController.panoramaEnabled)
                            viewer.returnFocusToViewer()
                        }
                    }

                    // Core 1: Open in Lumen workspace
                    AppIconButton {
                        id: workspaceButton
                        objectName: "viewerWorkspaceButton"
                        controlSize: 28
                        renderedIconSize: 15
                        forceDark: true
                        focusPolicy: Qt.NoFocus
                        enabled: viewer.viewerController.currentPath.length > 0
                        iconSource: viewer.studioIconPrefix + "grid.svg"
                        toolTipText: qsTranslate("FullScreenPage", "Open in Lumen workspace")
                        onClicked: viewer.host.openInWorkspace()
                    }

                    // Core 2: Enter full screen
                    AppIconButton {
                        id: fullScreenButton
                        objectName: "viewerFullScreenButton"
                        controlSize: 28
                        renderedIconSize: 15
                        forceDark: true
                        focusPolicy: Qt.NoFocus
                        iconSource: viewer.studioIconPrefix + "fullscreen.svg"
                        toolTipText: qsTranslate("FullScreenPage", "Enter full screen")
                        shortcutText: PlatformInfo.shortcut("⌃⌘F", "F11")
                        onClicked: {
                            viewer.host.toggleFullScreen()
                            viewer.returnFocusToViewer()
                        }
                    }
                }

                WindowCaptionButtons {
                    id: captionButtons
                    captionFont: {
                        if (!viewer.host.windowChrome.supported)
                            return ""
                        const families = Qt.fontFamilies()
                        if (families.includes("Segoe Fluent Icons"))
                            return "Segoe Fluent Icons"
                        return families.includes("Segoe MDL2 Assets") ? "Segoe MDL2 Assets" : ""
                    }
                    anchors.top: parent.top
                    anchors.right: parent.right
                    height: parent.height
                    visible: viewer.host.windowChrome.supported && viewer.windowedMode
                    controller: viewer.host.windowChrome
                    maximized: viewer.visibility === Window.Maximized
                    forceDark: true
                }
            }
        }

        // Bottom floating optical capsule: navigation, zoom readout, display layers, properties.
        Rectangle {
            id: bottomPill
            objectName: "standaloneViewerBottomPill"
            readonly property bool pillAllowed:
                viewer.windowedMode && !viewer.viewerController.panoramaEnabled
            readonly property bool shown: pillAllowed && viewer.hudVisible
            visible: pillAllowed && opacity > 0.001
            opacity: shown ? 1.0 : 0.0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: shown ? 18 : 14
            width: bottomPillRow.implicitWidth + 14
            height: 36
            radius: 18
            color: "#D8141418"
            border.width: 1
            border.color: "#28FFFFFF"
            z: 50

            Behavior on opacity {
                NumberAnimation {
                    duration: bottomPill.shown ? 160 : 280
                    easing.type: bottomPill.shown ? Easing.OutCubic : Easing.InOutCubic
                }
            }
            Behavior on anchors.bottomMargin {
                NumberAnimation {
                    duration: bottomPill.shown ? 180 : 280
                    easing.type: Easing.OutCubic
                }
            }

            // Crisp dark outer hairline so the capsule retains definition on pure white images.
            Rectangle {
                anchors.fill: parent
                anchors.margins: -1
                radius: parent.radius + 1
                color: "transparent"
                border.width: 1
                border.color: "#44000000"
                z: -1
            }

            HoverHandler {
                id: bottomPillHover
                enabled: bottomPill.pillAllowed
                blocking: false
            }

            RowLayout {
                id: bottomPillRow
                enabled: viewer.hudVisible
                anchors.centerIn: parent
                spacing: 4

                // Navigation (only shown when more than 1 image is in the sequence)
                AppIconButton {
                    id: prevImageButton
                    objectName: "viewerPrevButton"
                    visible: viewer.viewerController.paths.length > 1
                    controlSize: 26
                    renderedIconSize: 14
                    forceDark: true
                    focusPolicy: Qt.NoFocus
                    enabled: viewer.viewerController.canGoPrevious
                    iconSource: viewer.studioIconPrefix + "back.svg"
                    toolTipText: qsTr("Previous image")
                    shortcutText: "←"
                    onClicked: {
                        viewer.viewerController.showPrevious()
                        viewer.returnFocusToViewer()
                    }
                }

                Text {
                    id: positionReadout
                    visible: viewer.viewerController.paths.length > 1 && viewer.viewerController.positionText.length > 0
                    text: viewer.viewerController.positionText
                    textFormat: Text.PlainText
                    color: "#C8C8D2"
                    font.family: Theme.monoFont
                    font.pixelSize: 11
                    Layout.leftMargin: 2
                    Layout.rightMargin: 2
                }

                AppIconButton {
                    id: nextImageButton
                    objectName: "viewerNextButton"
                    visible: viewer.viewerController.paths.length > 1
                    controlSize: 26
                    renderedIconSize: 14
                    forceDark: true
                    focusPolicy: Qt.NoFocus
                    enabled: viewer.viewerController.canGoNext
                    iconSource: viewer.studioIconPrefix + "forward.svg"
                    toolTipText: qsTr("Next image")
                    shortcutText: "→"
                    onClicked: {
                        viewer.viewerController.showNext()
                        viewer.returnFocusToViewer()
                    }
                }

                Rectangle {
                    visible: viewer.viewerController.paths.length > 1
                    implicitWidth: 1
                    implicitHeight: 14
                    color: "#26FFFFFF"
                    Layout.leftMargin: 2
                    Layout.rightMargin: 2
                }

                // Zoom percentage readout & Fit <-> 1:1 toggle
                Button {
                    id: zoomToggleButton
                    objectName: "viewerZoomToggleButton"
                    enabled: viewer.viewerController.currentPath.length > 0
                        && (!viewer.canvasInFitMode || viewer.canvasNavigation.actualPixelsAllowed === true)
                    Layout.preferredHeight: 26
                    Layout.preferredWidth: Math.max(48, zoomLabelText.implicitWidth + 14)
                    padding: 0
                    hoverEnabled: true
                    focusPolicy: Qt.NoFocus
                    Accessible.name: viewer.canvasInFitMode
                        ? qsTranslate("FullScreenPage", "100% (1:1)")
                        : qsTranslate("FullScreenPage", "Fit to window")
                    ToolTip.visible: hovered
                    ToolTip.text: viewer.canvasInFitMode
                        ? qsTranslate("FullScreenPage", "100% (1:1)") + " · 1"
                        : qsTranslate("FullScreenPage", "Fit to window") + " · F"
                    ToolTip.delay: 500
                    onClicked: {
                        if (viewer.canvasInFitMode)
                            viewer.viewerController.actualPixels()
                        else
                            viewer.viewerController.fitImage()
                        viewer.returnFocusToViewer()
                    }
                    background: Rectangle {
                        radius: 13
                        color: zoomToggleButton.down ? Theme.studioPressed
                             : zoomToggleButton.hovered ? Theme.studioHover : "transparent"
                    }
                    contentItem: Text {
                        id: zoomLabelText
                        text: viewer.zoomLabel
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: viewer.canvasInFitMode ? "#E6E6EB" : Theme.studioAccentText
                        font.family: Theme.monoFont
                        font.pixelSize: 12
                    }
                }

                Rectangle {
                    implicitWidth: 1
                    implicitHeight: 14
                    color: "#26FFFFFF"
                    Layout.leftMargin: 2
                    Layout.rightMargin: 2
                }

                // Display layers popover trigger
                AppIconButton {
                    id: displayMenuButton
                    objectName: "viewerDisplayMenuButton"
                    readonly property bool anyLayerActive:
                        Boolean(viewer.controlsItem &&
                                (viewer.controlsItem.thumbnailVisible || viewer.controlsItem.pixelValueVisible))
                    controlSize: 28
                    renderedIconSize: 15
                    forceDark: true
                    focusPolicy: Qt.NoFocus
                    toggleSemantic: true
                    activeState: displayMenu.visible || anyLayerActive
                    iconSource: viewer.studioIconPrefix + "pixel-probe.svg"
                    toolTipText: qsTr("Display layers")
                    onClicked: {
                        if (displayMenu.visible) {
                            displayMenu.dismiss()
                        } else {
                            const pt = displayMenuButton.mapToItem(viewerRoot, 0, 0)
                            const menuHeight = displayMenu.implicitHeight > 0 ? displayMenu.implicitHeight : 112
                            displayMenu.popup(pt.x, Math.max(8, pt.y - menuHeight - 8))
                        }
                    }
                }

                // Image properties inspector trigger
                AppIconButton {
                    id: propertiesButton
                    objectName: "viewerPropertiesButton"
                    controlSize: 28
                    renderedIconSize: 15
                    forceDark: true
                    focusPolicy: Qt.NoFocus
                    enabled: viewer.viewerController.currentPath.length > 0
                    iconSource: viewer.studioIconPrefix + "info.svg"
                    toolTipText: qsTranslate("FullScreenPage", "Properties")
                    shortcutText: FileShortcuts.label(FileShortcuts.bindings.properties.slice(0, 1))
                    onClicked: viewer.triggerProperties()
                }
            }
        }
    }

    AppMenu {
        id: displayMenu
        objectName: "viewerDisplayMenu"
        exit: null
        onClosed: Qt.callLater(viewer.returnFocusToViewer)

        AppMenuItem {
            objectName: "viewerToggleThumbnailAction"
            showCheckSlot: true
            checkedMark: Boolean(viewer.controlsItem && viewer.controlsItem.thumbnailVisible)
            text: qsTranslate("FullScreenPage", "Show thumbnail")
            onTriggered: viewer.toggleDisplayOption("thumbnail")
        }
        AppMenuItem {
            objectName: "viewerTogglePixelValueAction"
            showCheckSlot: true
            checkedMark: Boolean(viewer.controlsItem && viewer.controlsItem.pixelValueVisible)
            text: qsTranslate("FullScreenPage", "Show pixel value")
            onTriggered: viewer.toggleDisplayOption("pixel")
        }
        AppMenuSeparator { visible: !viewer.viewerController.panoramaEnabled }
        AppMenuItem {
            objectName: "viewerToggleSmoothDisplayAction"
            visible: !viewer.viewerController.panoramaEnabled
            showCheckSlot: true
            checkedMark: !AppRuntime.appSettings || AppRuntime.appSettings.smoothDisplay
            text: qsTranslate("ComparePage", "Smooth display")
            onTriggered: {
                if (AppRuntime.appSettings)
                    AppRuntime.appSettings.smoothDisplay = !AppRuntime.appSettings.smoothDisplay
                viewer.returnFocusToViewer()
            }
        }
    }

    Timer {
        interval: 180
        running: loadingIndicator.visible && !loadingIndicator.active
        onTriggered: loadingIndicator.active = true
    }

    Shortcut {
        enabled: viewer.visible && !controls.item
        sequence: "Esc"
        onActivated: {
            if (viewer.host.fullScreen)
                viewer.host.exitFullScreen()
            else
                viewer.host.close()
        }
    }
    Shortcut {
        enabled: viewer.visible && !controls.item
        sequences: [StandardKey.Close]
        onActivated: viewer.host.close()
    }
    Shortcut {
        enabled: viewer.visible && !controls.item
        sequences: [StandardKey.FullScreen]
        onActivated: viewer.host.toggleFullScreen()
    }
    Shortcut {
        enabled: viewer.visible && !controls.item
        sequences: [StandardKey.Open]
        onActivated: {
            viewer.pendingOpenFilePicker = true
            controls.asynchronous = false
            controls.active = true
            if (viewer.controlsItem) {
                viewer.pendingOpenFilePicker = false
                viewer.controlsItem.openFilePickerRequested()
            }
        }
    }
    Shortcut {
        enabled: viewer.visible && !controls.item && !viewer.viewerController.panoramaEnabled
        sequences: ["Left", "PgUp"]
        onActivated: viewer.viewerController.showPrevious()
    }
    Shortcut {
        enabled: viewer.visible && !controls.item && !viewer.viewerController.panoramaEnabled
        sequences: ["Right", "PgDown", "Space"]
        onActivated: viewer.viewerController.showNext()
    }

    onVisibleChanged: {
        if (visible) {
            viewer.wakeHud(1400)
            return
        }
        hudIdleTimer.stop()
        viewer.hudMotionAwake = false
        displayMenu.dismiss()
        viewer.pendingContextMenuPosition = null
        viewer.pendingOpenFilePicker = false
        viewer.pendingShowProperties = false
        viewer.pendingEditRawParameters = false
        viewer.pendingDisplayToggle = ""
        loadingIndicator.active = false
        if (controls.status === Loader.Loading)
            controls.active = false
    }

    readonly property bool needsControls: viewer.viewerController.panoramaEnabled
        || viewer.viewerController.rawParametersRequired || viewer.viewerController.errorText.length > 0
    onNeedsControlsChanged: {
        if (needsControls)
            controls.active = true
    }
    readonly property bool rawParametersRequired: viewerController.rawParametersRequired
    onRawParametersRequiredChanged: {
        if (rawParametersRequired && visible && viewer.controlsItem)
            viewer.controlsItem.editRawParameters()
    }
}
