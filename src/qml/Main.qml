pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import MvpViewQml

ApplicationWindow {
    id: window
    objectName: "qmlMainWindow"
    // C++ shows the window after restoring its last normal/maximized state.
    visible: false
    width: 1440
    height: 900
    minimumWidth: 980
    minimumHeight: 640
    title: qsTr("Lumen")
    flags: AppRuntime.windowChrome && AppRuntime.windowChrome.supported
           ? AppRuntime.windowChrome.customWindowFlags
           : Qt.Window
    topPadding: 0
    readonly property real unifiedTitleBarHeight: AppRuntime.windowChrome && AppRuntime.windowChrome.supported ? 44 : 0
    readonly property rect titleBarLeftControls: showingCompare && comparePage
        ? comparePage.titleBarLeftControls
        : browsePage ? browsePage.titleBarLeftControls : Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarCenterControls: showingCompare && comparePage
        ? comparePage.titleBarCenterControls
        : browsePage ? browsePage.titleBarCenterControls : Qt.rect(0, 0, 0, 0)
    readonly property rect titleBarRightControls: showingCompare && comparePage
        ? comparePage.titleBarRightControls
        : browsePage ? browsePage.titleBarRightControls : Qt.rect(0, 0, 0, 0)
    color: Theme.shellSurface
    palette.window: Theme.shellSurface
    palette.windowText: Theme.graphiteInk
    palette.base: Theme.canvasSurface
    palette.alternateBase: Theme.raisedSurface
    palette.text: Theme.graphiteInk
    palette.button: Theme.raisedSurface
    palette.buttonText: Theme.graphiteInk
    palette.highlight: Theme.explorerSelectionBg
    palette.highlightedText: Theme.graphiteInk
    palette.placeholderText: Theme.faintInk
    palette.mid: Theme.opticalGray
    palette.dark: Theme.opticalGray
    palette.toolTipBase: Theme.raisedSurface
    palette.toolTipText: Theme.graphiteInk
    palette.link: Theme.probeBlue
    property var comparePage: compareLoader.item
    property var fullScreenPage: fullScreenLoader.item
    property var settingsCard: settingsLoader.item
    property var aboutDialog: aboutLoader.item
    // The browse page composes asynchronously after the window is on screen, so the first
    // frame presents the shell immediately instead of waiting for the whole workspace.
    property var browsePage: browseLoader.item
    property bool browseActivated: false
    readonly property bool browseReadyForRestore: browseLoader.status === Loader.Ready
                                                   && browseLoader.visible && !showingFullScreen
    // Any of the three notice sources can require the notices column: an installed-update
    // banner, a diagnostic report from the previous session, or an asynchronously discovered
    // update. When none can, the column's whole subtree stays uninstantiated.
    readonly property bool noticeContentPossible:
        (AppRuntime.appSettings && AppRuntime.appSettings.installedUpdateVersion.length > 0) ||
        (AppRuntime.diagnosticsController &&
         AppRuntime.diagnosticsController.previousExit.length > 0) ||
        (AppRuntime.appSettings && AppRuntime.appSettings.automaticUpdateAvailable)
    readonly property var updateDialog: updateDialogLoader.item
    readonly property bool modalVisible:
        Boolean(updateDialog && updateDialog.visible) ||
        Boolean(settingsCard && settingsCard.visible) ||
        Boolean(aboutDialog && aboutDialog.visible)
    readonly property bool pageModalVisible:
        Boolean(browsePage && browsePage.visible && browsePage.hasBlockingModal) ||
        Boolean(fullScreenPage && fullScreenPage.visible && fullScreenPage.hasBlockingModal) ||
        Boolean(comparePage && comparePage.visible && comparePage.hasBlockingModal)
    readonly property bool anyModalVisible: modalVisible || pageModalVisible
    property var pendingComparePaths: []
    property int pendingSettingsSection: 0
    property Item settingsReturnFocus: null
    property Item aboutReturnFocus: null
    property Item updateReturnFocus: null
    function restoreDialogFocus(savedTarget) {
        if (savedTarget && savedTarget.visible && savedTarget.enabled && savedTarget.parent)
            savedTarget.forceActiveFocus()
        else if (window.showingFullScreen && window.fullScreenPage && window.fullScreenPage.visible)
            window.fullScreenPage.forceActiveFocus()
        else if (window.showingCompare && window.comparePage && window.comparePage.visible)
            window.comparePage.forceActiveFocus()
        else if (window.browsePage && window.browsePage.visible)
            window.browsePage.forceActiveFocus()
    }
    function openCompare(paths) {
        pendingComparePaths = paths
        showingCompare = true
        compareLoader.active = true
        if (comparePage) { comparePage.open(paths); pendingComparePaths = [] }
    }
    function openSettings(section) {
        if (settingsCard && settingsCard.visible)
            return
        settingsReturnFocus = presentationWindow.activeFocusItem
        pendingSettingsSection = section === undefined ? 0 : section
        settingsLoader.active = true
        if (settingsCard) { settingsCard.currentSection = pendingSettingsSection; settingsCard.open() }
    }
    function openAbout() {
        if (aboutDialog && aboutDialog.visible)
            return
        aboutReturnFocus = presentationWindow.activeFocusItem
        aboutLoader.active = true
        if (aboutDialog) aboutDialog.open()
    }
    function openUpdateDialog() {
        if (!updateDialog || !updateDialog.visible)
            updateReturnFocus = presentationWindow.activeFocusItem
        updateDialogLoader.active = true
        if (updateDialog) updateDialog.open()
    }
    function checkForUpdatesFromMenu() {
        if (AppRuntime.appSettings && ["available", "downloaded", "ready"].indexOf(AppRuntime.appSettings.updateState) >= 0) {
            window.openUpdateDialog()
        } else {
            if (AppRuntime.appSettings)
                AppRuntime.appSettings.checkForUpdates(true)
            openSettings(0)
        }
    }
    property bool showingCompare: false
    property bool showingFullScreen: false
    property bool fullScreenTransitioning: false
    property bool fullScreenUsesWindow: false
    property int browserVisibilityBeforePresentation: Window.Windowed
    property Window imageViewer: null
    readonly property Window presentationWindow: fullScreenUsesWindow && imageViewer ? imageViewer : window
    readonly property Item presentationOverlay: fullScreenUsesWindow && imageViewer
        ? imageViewer.Overlay.overlay : window.Overlay.overlay
    property var pendingFullScreenPaths: []
    property int pendingFullScreenIndex: 0
    property BrowseController fullScreenSourcePane: null
    property bool forceApplicationClose: false
    property bool applicationExitPending: false
    // Coalesces focus-recovery attempts for the viewer window so activation changes
    // cannot ping-pong the foreground between the two windows.
    property real viewerActivationStamp: 0
    signal quitApplicationRequested()

    function screenAtWindowCenter() {
        const centerX = x + width / 2
        const centerY = y + height / 2
        const screens = Application.screens
        for (let i = 0; i < screens.length; ++i) {
            const candidate = screens[i]
            if (centerX >= candidate.virtualX && centerX < candidate.virtualX + candidate.width
                    && centerY >= candidate.virtualY
                    && centerY < candidate.virtualY + candidate.height)
                return candidate
        }
        return screen
    }

    function beginFullScreenView() {
        if (!fullScreenTransitioning || showingFullScreen || !fullScreenPage)
            return

        // The canvas is laid out at its final size before it draws the first image.
        fullScreenPage.open(pendingFullScreenPaths, pendingFullScreenIndex)
        pendingFullScreenPaths = []
        showingFullScreen = true
        if (fullScreenUsesWindow) {
            // Cocoa already considers the borderless screen-sized window zoomed. Request that
            // state so Qt does not unzoom it as it would with showNormal/show.
            if (PlatformInfo.fullScreenShowsMaximized)
                imageViewer.showMaximized()
            else
                imageViewer.showFullScreen()
            imageViewer.raise()
            imageViewer.requestActivate()
            // The browser window stays fully covered by the viewer, yet Qt Quick keeps
            // rendering it (there is no occlusion tracking): every covered present can
            // stall in the graphics driver and drag the whole GUI thread down with it,
            // which froze the fullscreen image for tens of seconds with large folders.
            // Hiding the covered window stops its rendering for the whole presentation;
            // as a bonus the thumbnail pipeline of the browse page pauses as well.
            window.hide()
        }
        fullScreenPage.forceActiveFocus()
        if (!fullScreenPage.imageLoading &&
                (fullScreenPage.imageError.length > 0 || AppRuntime.workspaceServices.fullScreenRawParametersRequired()))
            fullScreenTransitioning = false
    }

    function openFullScreen(paths, initialIndex, sourcePane) {
        if (!paths || paths.length === 0 || showingFullScreen || fullScreenTransitioning)
            return
        showingCompare = false
        fullScreenSourcePane = sourcePane
        pendingFullScreenPaths = paths
        pendingFullScreenIndex = initialIndex
        if (visibility !== Window.FullScreen) {
            browserVisibilityBeforePresentation = visibility
            // A hidden viewer can still have RHI nodes connected to screenChanged after
            // its canvas was destroyed. Set the screen on a new window before adding the canvas.
            imageViewer = imageViewerComponent.createObject(window, { screen: screenAtWindowCenter() })
            if (imageViewer)
                AppRuntime.workspaceServices.fullScreenPresentation.prepare(imageViewer)
        }
        fullScreenUsesWindow = imageViewer !== null
        fullScreenTransitioning = true
        fullScreenLoader.active = true
        if (fullScreenPage)
            beginFullScreenView()
    }

    function closeCompare() {
        if (!showingCompare)
            return
        AppRuntime.workspaceServices.closeCompareSession()
        showingCompare = false
        compareLoader.active = false
        Qt.callLater(function() {
            AppRuntime.workspaceServices.trimQmlEngineCache()
            if (browsePage) browsePage.forceActiveFocus()
        })
    }

    function closeFullScreen() {
        if (!showingFullScreen && !fullScreenTransitioning)
            return

        const lastViewedPath = AppRuntime.workspaceServices.currentFullScreenPath()
        const sourcePane = fullScreenSourcePane
        const viewer = imageViewer
        if (viewer)
            viewer.hide()
        fullScreenSourcePane = null
        showingFullScreen = false
        fullScreenTransitioning = false
        pendingFullScreenPaths = []
        if (settingsCard && settingsCard.visible)
            settingsCard.close()
        AppRuntime.workspaceServices.closeFullScreenSession()
        if (viewer) {
            // The viewer presentation kept the browser window hidden so it could not
            // render while covered. Restore it before handing activation back, and keep
            // its saved maximized/normal state through the hidden period.
            if (browserVisibilityBeforePresentation === Window.Maximized)
                window.showMaximized()
            else
                window.showNormal()
            window.requestActivate()
        }
        fullScreenUsesWindow = false
        imageViewer = null
        fullScreenLoader.active = false
        if (viewer)
            viewer.destroy()
        if (sourcePane && lastViewedPath.length > 0)
            sourcePane.selectViewedImage(lastViewedPath)
        Qt.callLater(function() {
            AppRuntime.workspaceServices.trimQmlEngineCache()
            if (browsePage) browsePage.forceActiveFocus()
        })
    }

    function beginApplicationExit() {
        if (applicationExitPending)
            return
        applicationExitPending = true
        AppRuntime.workspaceServices.closeCompareSession()
        AppRuntime.workspaceServices.closeFullScreenSession()
        pendingFullScreenPaths = []
        fullScreenTransitioning = false
        if (imageViewer)
            imageViewer.hide()
        showingCompare = false
        showingFullScreen = false
        quitApplicationRequested()
    }

    onClosing: function(close) {
        if (!forceApplicationClose && !applicationExitPending && (showingFullScreen || fullScreenTransitioning)) {
            close.accepted = false
            Qt.callLater(function() { window.closeFullScreen() })
            return
        }
        if (!forceApplicationClose && !applicationExitPending && showingCompare) {
            close.accepted = false
            // Leave the native close callback before replacing the compare page. On Windows,
            // changing the window contents synchronously from this callback can hide the native
            // window even though the close event was rejected.
            Qt.callLater(function() { window.closeCompare() })
            return
        }

        close.accepted = true
        if (!forceApplicationClose && !applicationExitPending &&
                AppRuntime.standaloneViewer && AppRuntime.standaloneViewer.active) {
            AppRuntime.workspaceServices.closeCompareSession()
            AppRuntime.workspaceServices.closeFullScreenSession()
            pendingFullScreenPaths = []
            fullScreenTransitioning = false
            if (imageViewer)
                imageViewer.hide()
            showingCompare = false
            showingFullScreen = false
            applicationExitPending = true
            return
        }
        beginApplicationExit()
    }
    onVisibilityChanged: {
        if (showingFullScreen && !fullScreenUsesWindow
                && (visibility === Window.Windowed || visibility === Window.Maximized))
            closeFullScreen()
    }
    onActiveChanged: {
        const viewer = imageViewer
        if (active && viewer && viewer.visible && !viewer.active)
            Qt.callLater(function() {
                // The browser window stays hidden while the viewer presents, so this only
                // recovers focus the viewer genuinely lost. The stamp debounces bursts of
                // activation changes instead of answering every one of them.
                if (viewer && window.imageViewer === viewer && window.active && viewer.visible && !viewer.active
                        && Date.now() - window.viewerActivationStamp >= 400) {
                    window.viewerActivationStamp = Date.now()
                    viewer.requestActivate()
                }
            })
    }

    Component {
        id: imageViewerComponent
        ApplicationWindow {
            id: viewer
            objectName: "imageViewerWindow"
            // An owned window would hide together with the browser on Windows and Cocoa.
            transientParent: null
            title: window.title
            flags: Qt.Window | Qt.FramelessWindowHint
            color: Theme.canvasBackground
            topPadding: 0
            palette: window.palette
            visible: false
            onVisibleChanged: {
                if (window.imageViewer === viewer)
                    AppRuntime.workspaceServices.fullScreenPresentation.setActive(visible)
            }
            onClosing: function(close) {
                if (window.forceApplicationClose || window.applicationExitPending)
                    return
                close.accepted = false
                Qt.callLater(function() {
                    if (window.imageViewer === viewer)
                        window.closeFullScreen()
                })
            }
        }
    }

    Component.onCompleted: {
        if (AppRuntime.appSettings && AppRuntime.appSettings.updateState === "error" && AppRuntime.appSettings.latestVersion.length > 0)
            Qt.callLater(window.openUpdateDialog)
        if (AppRuntime.initialFullScreenPaths.length > 0)
            Qt.callLater(function() { window.openFullScreen(AppRuntime.initialFullScreenPaths, 0, null) })
        else if (AppRuntime.initialComparePaths.length >= 2)
            window.openCompare(AppRuntime.initialComparePaths)
        if (AppRuntime.showSettingsOnStartup) {
            window.openSettings(AppRuntime.settingsStartupSection)
        }
    }
    Connections {
        target: AppRuntime.browseController
        function onCompareRequested(paths) {
            window.openCompare(paths)
        }
    }

    // The browse page is the largest QML subtree in the application. Composing it after the
    // window is on screen lets the first frame present the shell immediately; the workspace
    // then appears chunk by chunk (asynchronous Loader) instead of delaying the window itself.
    // Activation latches once: hiding the browser window during a full-screen presentation
    // must never destroy the page that owns scroll positions and inspector state.
    Loader {
        id: browseLoader
        anchors.fill: parent
        active: window.browseActivated
        asynchronous: !AppRuntime.uiTestSynchronousStartup
        visible: (!window.showingCompare || compareLoader.status !== Loader.Ready) && (!window.showingFullScreen || window.fullScreenUsesWindow)
        sourceComponent: Component {
            BrowsePage {
                id: browsePage
                anchors.fill: parent
                titleBarHeight: window.unifiedTitleBarHeight || Theme.toolbarHeight
                captionButtonsWidth: AppRuntime.windowChrome ? AppRuntime.windowChrome.captionButtonsWidth : 0
                controller: AppRuntime.browseController.activePane
                enabled: !window.fullScreenUsesWindow
                workspaceController: AppRuntime.browseController
                services: AppRuntime.workspaceServices
                settingsController: AppRuntime.appSettings
                visible: (!window.showingCompare || compareLoader.status !== Loader.Ready) && (!window.showingFullScreen || window.fullScreenUsesWindow)
                externalModalVisible: window.modalVisible
                onFullScreenRequested: function(paths, initialIndex) {
                    window.openFullScreen(paths, initialIndex, browsePage.controller)
                }
                onSettingsRequested: function(section) { window.openSettings(section) }
                onAboutRequested: window.openAbout()
                onCheckForUpdatesRequested: window.checkForUpdatesFromMenu()
            }
        }
    }
    onVisibleChanged: if (visible) browseActivated = true
    Binding {
        target: AppRuntime.windowChrome
        property: "modalActive"
        value: window.anyModalVisible
    }
    Binding {
        target: AppRuntime.windowChrome
        property: "captionButtonsEnabled"
        value: !window.showingFullScreen && !window.anyModalVisible
    }
    Loader {
        id: captionButtonsLoader
        anchors.top: parent.top
        anchors.right: parent.right
        z: 200
        active: AppRuntime.windowChrome && AppRuntime.windowChrome.supported
        visible: active && window.visibility !== Window.FullScreen
        sourceComponent: Component {
            WindowCaptionButtons {
                objectName: "windowCaptionButtons"
                controller: AppRuntime.windowChrome
                enabled: !window.fullScreenUsesWindow && !window.anyModalVisible
                maximized: window.visibility === Window.Maximized
            }
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: browseLoader.status !== Loader.Ready && !window.showingCompare && !window.showingFullScreen
        color: Theme.shellSurface
    }
    Loader {
        id: compareLoader
        anchors.fill: parent
        active: false
        asynchronous: true
        visible: window.showingCompare && compareLoader.status === Loader.Ready && !window.showingFullScreen
        onLoaded: {
            const page = window.comparePage
            if (page && window.pendingComparePaths.length >= 2) {
                page.open(window.pendingComparePaths)
                window.pendingComparePaths = []
            }
        }
        sourceComponent: Component {
    ComparePage {
        titleBarHeight: window.unifiedTitleBarHeight || Theme.toolbarHeight
        captionButtonsWidth: AppRuntime.windowChrome ? AppRuntime.windowChrome.captionButtonsWidth : 0
        controller: AppRuntime.workspaceServices.compareController
        undoController: AppRuntime.browseController.activePane
        externalModalVisible: window.modalVisible
        settingsController: AppRuntime.appSettings
        onCloseRequested: window.closeCompare()
    }

        }
    }
    Loader {
        id: fullScreenLoader
        parent: window.presentationWindow.contentItem
        anchors.fill: parent
        active: false
        asynchronous: true
        visible: window.showingFullScreen
        onLoaded: window.beginFullScreenView()
        sourceComponent: Component {
            FullScreenPage {
                controller: AppRuntime.workspaceServices.fullScreenController
                workspaceController: AppRuntime.browseController
                undoController: AppRuntime.browseController.activePane
                rawController: AppRuntime.workspaceServices.fullScreenRawParametersController
                externalModalVisible: window.modalVisible
                propertiesController: AppRuntime.workspaceServices.fullScreenPropertiesController
                settingsController: AppRuntime.appSettings
                messageParent: window.presentationWindow.contentItem
                onCloseRequested: window.closeFullScreen()
                onImageFrameReady: window.fullScreenTransitioning = false
                onImageErrorChanged: {
                    if (imageError.length > 0)
                        window.fullScreenTransitioning = false
                }
                onImageLoadingChanged: {
                    if (!imageLoading && (imageError.length > 0 || controller.rawParametersRequired))
                        window.fullScreenTransitioning = false
                }
            }
        }
    }

    // The notices column instantiates only when a notice can actually appear. Its Texts,
    // buttons and icons would otherwise pay the first-text and first-button initialization
    // cost on the startup critical path for every launch that shows no notice at all.
    // Activation is a superset of the internal visibility rules: the update state can flip
    // asynchronously once the delayed update check finishes, so the binding stays live.
    Loader {
        objectName: "applicationNotices"
        parent: window.contentItem
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: 16
        anchors.topMargin: (window.unifiedTitleBarHeight || Theme.toolbarHeight) + 14
        width: Math.min(380, parent.width - 32)
        z: 100
        active: window.noticeContentPossible
        visible: active && !window.showingFullScreen && !window.fullScreenTransitioning
        sourceComponent: Component {
            ApplicationNotices {
                updatesVisible: !window.showingFullScreen && !window.anyModalVisible
                noticesVisible: !window.showingFullScreen && !window.anyModalVisible
                settingsController: AppRuntime.appSettings
                diagnostics: AppRuntime.diagnosticsController
                onDiagnosticsRequested: window.openSettings(3)
                onUpdatesRequested: window.openUpdateDialog()
            }
        }
    }

    Loader {
        id: updateDialogLoader
        active: false
        sourceComponent: Component {
            UpdateDialog {
                parent: window.presentationOverlay
                controller: AppRuntime.appSettings
                onClosed: {
                    const target = window.updateReturnFocus
                    window.updateReturnFocus = null
                    window.restoreDialogFocus(target)
                    Qt.callLater(function() {
                        if (window.updateDialog && !window.updateDialog.visible) {
                            updateDialogLoader.active = false
                            AppRuntime.workspaceServices.trimQmlEngineCache()
                        }
                    })
                }
            }
        }
    }
    Connections {
        target: AppRuntime.appSettings
        function onUpdateDetailsRequested() { window.openUpdateDialog() }
    }

    Loader {
        id: aboutLoader
        active: false
        asynchronous: true
        onLoaded: {
            if (window.aboutDialog) window.aboutDialog.open()
        }
        sourceComponent: Component {
            AboutDialog {
                parent: window.presentationOverlay
                settingsController: AppRuntime.appSettings
                onCheckForUpdatesRequested: window.checkForUpdatesFromMenu()
                onClosed: {
                    const target = window.aboutReturnFocus
                    window.aboutReturnFocus = null
                    window.restoreDialogFocus(target)
                    Qt.callLater(function() {
                        if (window.aboutDialog && !window.aboutDialog.visible) {
                            aboutLoader.active = false
                            AppRuntime.workspaceServices.trimQmlEngineCache()
                        }
                    })
                }
            }
        }
    }

    Loader {
        id: settingsLoader
        active: false
        asynchronous: true
        onLoaded: {
            if (window.settingsCard) {
                window.settingsCard.currentSection = window.pendingSettingsSection
                window.settingsCard.open()
            }
        }
        sourceComponent: Component {
            SettingsCard {
                parent: window.presentationOverlay
                settingsController: AppRuntime.appSettings
                onUpdateDetailsRequested: window.openUpdateDialog()
                onClosed: {
                    const target = window.settingsReturnFocus
                    window.settingsReturnFocus = null
                    window.restoreDialogFocus(target)
                    Qt.callLater(function() {
                        if (window.settingsCard && !window.settingsCard.visible) {
                            settingsLoader.active = false
                            AppRuntime.workspaceServices.trimQmlEngineCache()
                        }
                    })
                }
                diagnostics: AppRuntime.diagnosticsController
            }
        }
    }

    ShortcutContext { id: shortcutContext; targetWindow: window.presentationWindow }
    Shortcut {
        context: Qt.ApplicationShortcut
        enabled: window.presentationWindow.active &&
                  !window.anyModalVisible && !shortcutContext.textInputFocused
        sequence: {
            const revision = AppRuntime.appSettings ? AppRuntime.appSettings.shortcutsRevision : 0
            return AppRuntime.appSettings ? AppRuntime.appSettings.shortcutFor("settings") : ""
        }
        onActivated: window.openSettings()
    }
}
