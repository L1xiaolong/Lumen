#include "qml/app_entry.h"

#include "browser/file_clipboard.h"
#include "diagnostics/diagnostics.h"
#include "diagnostics/diagnostics_controller.h"
#include "io/default_image_decoder.h"
#include "platform/full_screen_presentation_controller.h"
#include "platform/legacy_compat.h"
#include "qml/app_context.h"
#include "qml/app_runtime.h"
#include "qml/app_settings.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"
#include "qml/cli_parser.h"
#include "qml/compare_controller.h"
#include "qml/file_operations_service.h"
#include "qml/full_screen_controller.h"
#include "qml/icon_image_provider.h"
#include "qml/image_properties_controller.h"
#include "qml/launch_intent.h"
#include "qml/preferences_store.h"
#include "qml/raw_parameters_controller.h"
#include "qml/standalone_viewer.h"
#include "qml/thumbnail_image_provider.h"
#include "qml/window_chrome_controller.h"
#include "qml/workspace_services.h"
#include "render/qml_image_canvas.h"
#include "render/rhi_diagnostics.h"

#ifdef Q_OS_MACOS
#include "platform/macos_launch_probe.h"
#endif

#ifdef Q_OS_WIN
#include "qml/windows_launch_bridge.h"
#include "qml/windows_startup_preview.h"
#elif defined(Q_OS_LINUX)
#include "qml/linux_launch_bridge.h"
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <utility>

Q_IMPORT_QML_PLUGIN(MvpViewQmlPlugin)

static void initLumenStaticResources() {
    Q_INIT_RESOURCE(mvpview_qml_icons);
    Q_INIT_RESOURCE(mvpview_brand_assets);
    Q_INIT_RESOURCE(lumen_app_translations);
}

namespace {

void traceStartup(const char* stage) {
    if (qEnvironmentVariableIsSet("LUMEN_STARTUP_TRACE"))
        qInfo().noquote() << stage << mvpview::diagnostics::startupElapsedMs() << "ms";
}

class LaunchApplication final : public QGuiApplication {
  public:
    using QGuiApplication::QGuiApplication;
    std::function<void(const QString&)> fileOpened;
    QStringList pendingFiles;
    bool explicitQuitRequested = false;

  protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::Quit) {
            explicitQuitRequested = true;
            return QGuiApplication::event(event);
        }
        if (event->type() != QEvent::FileOpen) return QGuiApplication::event(event);
        traceStartup("startup.file_open_event");
        const auto* request = static_cast<QFileOpenEvent*>(event);
        const auto url = request->url();
        const QString path = url.isEmpty() ? request->file() : url.toLocalFile();
        if (path.isEmpty()) return true;
        if (fileOpened) fileOpened(path);
        else pendingFiles.append(path);
        return true;
    }
};

struct Startup {
#ifdef Q_OS_WIN
    mvpview::WindowsStartupPreview preview;
#endif
};

int runApplication(int argc,
                   char* argv[],
                   mvpview::diagnostics::Service& diagnosticService,
                   [[maybe_unused]] Startup& launch,
                   const mvpview::UiTestHooks* testHooks) {
    traceStartup("startup.qt_begin");
    LaunchApplication app(argc, argv);
#ifdef Q_OS_WIN
    const auto shutdownPreview = qScopeGuard([&] { launch.preview.shutdown(); });
#endif
    traceStartup("startup.qt_ready");
    constexpr int minimumImageAllocationLimitMiB = 512;
    const int imageAllocationLimitMiB = QImageReader::allocationLimit();
    if (imageAllocationLimitMiB > 0 && imageAllocationLimitMiB < minimumImageAllocationLimitMiB) {
        QImageReader::setAllocationLimit(minimumImageAllocationLimitMiB);
    }
#ifdef Q_OS_WIN
    launch.preview.guiReady();
#endif
    mvpview::FileClipboard::initialize();
#ifdef Q_OS_WIN
    // Qt defaults to D3D11 on Windows. Some Intel drivers crash while Qt Quick creates
    // or migrates RHI resources during full-screen and cross-monitor transitions.
    // OpenGL avoids that driver path while preserving hardware-accelerated rendering.
    // Honor Qt's backend override for driver troubleshooting. An explicit C++
    // API request takes precedence over QSG_RHI_BACKEND in Qt.
    if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND") &&
        qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    }
#endif
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QCoreApplication::setApplicationName(QStringLiteral("Lumen"));
    QCoreApplication::setOrganizationName(QStringLiteral("MvpView"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MVPVIEW_PROJECT_VERSION));
#ifdef Q_OS_WIN
    // Match Explorer, shortcuts and the installer, including every DPI size.
    app.setWindowIcon(QIcon(QStringLiteral(":/brand/Lumen.ico")));
#elif !defined(Q_OS_MACOS)
    // macOS should keep the icon declared by CFBundleIconFile for the whole
    // application lifetime. Setting the generic runtime PNG here replaces the
    // padded macOS artwork in the Dock after launch.
    app.setWindowIcon(QIcon(QStringLiteral(":/brand/app_icon.png")));
#endif

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    // Destruction order matters:
    //   1. connectionScope disconnects every lambda capturing stack locals first.
    //   2. teardownGuard destroys viewer + QML engine windows while controllers & services live.
    //   3. workspaceObjects destroys controllers while loader_ & settings_ inside context live.
    //   4. context destroys loader_, diagnosticsController_, settings_, and resets AppRuntime.
    mvpview::AppContext context(app, diagnosticService);
    QObject workspaceObjects;
    auto& appSettings = context.settings();
    traceStartup("startup.settings_ready");
    bool lastMainWindowStateWasMaximized = mvpview::PreferencesStore::windowMaximized();

    const bool hasTestHarness = testHooks != nullptr;
    auto cli = mvpview::parseCliArguments(app.arguments(), hasTestHarness);
    if (!cli.valid) {
        qWarning("Use Lumen [--workspace] [folder], Lumen [--viewer] image..., or Lumen --compare image1 image2 [image3 image4]");
        return 1;
    }
    QString initialDirectory = std::move(cli.initialDirectory);
    QStringList positionalArguments = std::move(cli.positionalArguments);
    QString screenshotPath = std::move(cli.screenshotPath);
    QString selectedPath = std::move(cli.selectedPath);
    QStringList initialComparePaths = std::move(cli.initialComparePaths);
    QStringList initialFullScreenPaths = std::move(cli.initialFullScreenPaths);
    QString displayMode = std::move(cli.displayMode);
    int initialFileManagerCount = cli.initialFileManagerCount;
    bool nativeScreenshot = cli.nativeScreenshot;
    bool showSettings = cli.showSettings;
    int settingsStartupSection = cli.settingsStartupSection;
    int screenshotDelay = cli.screenshotDelay;
    const bool legacyLaunch = cli.legacyLaunch;
    mvpview::LaunchIntent startup = std::move(cli.startup);
    const auto workspaceDirectory = [&appSettings](QString directory) {
        if (directory.isEmpty() && !appSettings.restoreLastDirectory() &&
            appSettings.installedUpdateVersion().isEmpty())
            directory = QDir::homePath();
        return directory;
    };
#ifdef Q_OS_WIN
    mvpview::WindowsLaunchBridge launchBridge;
    bool mergeStartupFiles = false;
    if (!legacyLaunch && screenshotPath.isEmpty()) {
        using Bridge = mvpview::WindowsLaunchBridge;
        startup.requestedAtMs = Bridge::processStartMs();
        const auto result = launchBridge.start(startup);
        if (result == Bridge::Result::Forwarded) return 0;
        if (result == Bridge::Result::Unconfirmed) return 1;
        mergeStartupFiles = result == Bridge::Result::Primary &&
                            startup.mode == mvpview::LaunchMode::Viewer && startup.paths.size() == 1;
    }
#elif defined(Q_OS_LINUX)
    mvpview::LinuxLaunchBridge launchBridge;
    if (!legacyLaunch && screenshotPath.isEmpty() &&
        (!testHooks || !testHooks->disableLinuxLaunchBridge)) {
        using Bridge = mvpview::LinuxLaunchBridge;
        startup.requestedAtMs = QDateTime::currentMSecsSinceEpoch();
        const auto result = launchBridge.start(startup);
        if (result == Bridge::Result::Forwarded) return 0;
        if (result == Bridge::Result::Unconfirmed) return 1;
    }
#endif
    if (testHooks && testHooks->configureSession) {
        if (!testHooks->configureSession(appSettings, startup, initialDirectory, displayMode,
                                         lastMainWindowStateWasMaximized)) {
            return 1;
        }
    }
    // The browse page can use the software scene graph for deterministic CI
    // captures. ComparePage contains a QQuickRhiItem and therefore must keep a
    // hardware RHI backend even when --screenshot-native was not specified.
    if (!screenshotPath.isEmpty() && !nativeScreenshot && initialComparePaths.isEmpty() &&
        initialFullScreenPaths.isEmpty() && startup.mode != mvpview::LaunchMode::Viewer) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }

    auto& loader = context.imageLoader();
    if (testHooks && testHooks->runShortCircuit) {
        const int shortCircuitExit = testHooks->runShortCircuit(loader, initialDirectory);
        if (shortCircuitExit >= 0) return shortCircuitExit;
    }

    auto& engine = context.engine();
    context.initializeEngine();
    traceStartup("startup.qml_engine_ready");
    QPointer<QQuickWindow> workspaceWindow;
    mvpview::BrowseWorkspaceController* workspaceController = nullptr;
    std::unique_ptr<mvpview::StandaloneViewer> viewer;
    auto* runtime = mvpview::AppRuntime::instance();
    runtime->setStandaloneViewer(nullptr);
    const auto teardownGuard = qScopeGuard([&] {
        app.fileOpened = nullptr;
        runtime->setStandaloneViewer(nullptr);
        viewer.reset();
        context.shutdownEngine();
    });
    // Reset first by disconnectConnectionsGuard (below all captured locals) so every
    // signal/observer lambda disconnects before any local state or controller unwinds.
    std::unique_ptr<QObject> connectionScope = std::make_unique<QObject>();
    auto* const connectionScopePtr = connectionScope.get();

    const auto startStartupServices = [&] {
        context.startDeferredStartupServices();
    };
    bool firstFrameSeen = false;
    const auto trackWindow = [&](QQuickWindow* window) {
        QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, [window] {
            QJsonObject rhiContext = mvpview::collectRhiDiagnostics(window);
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::render(),
                QStringLiteral("scenegraph.initialized"), mvpview::diagnostics::startupContext(std::move(rhiContext)), true);
        }, Qt::DirectConnection);
        // Qt reports the surface colour space after the native window exists. Only the
        // foreground presentation should change the shared automatic display target.
        const auto applySurfaceColorSpace = [&app, &appSettings, window] {
            const auto* focused = app.focusWindow();
            if (window->isVisible() && (!focused || focused == window))
                appSettings.setSurfaceColorSpace(window->format().colorSpace());
        };
        QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window,
                         applySurfaceColorSpace, Qt::QueuedConnection);
        QObject::connect(window, &QWindow::activeChanged, window, applySurfaceColorSpace);
        QObject::connect(window, &QWindow::visibleChanged, window, applySurfaceColorSpace);
        QObject::connect(window, &QWindow::visibilityChanged, window, [](QWindow::Visibility visibility) {
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::render(),
                QStringLiteral("window.visibility"), {{"visibility", static_cast<int>(visibility)}}, true);
        });
        QObject::connect(window, &QQuickWindow::frameSwapped, connectionScopePtr, [&, window] {
            if (firstFrameSeen) return;
            firstFrameSeen = true;
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(),
                QStringLiteral("startup.first_frame"), mvpview::diagnostics::startupContext(), true);
            if (window->objectName() == QStringLiteral("standaloneViewerWindow")) {
                // Keep helper startup off the first-image path. A failed or slow decode
                // still gets diagnostics and updates after the loading window is usable.
                QTimer::singleShot(1000, connectionScopePtr, startStartupServices);
            } else {
                startStartupServices();
            }
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    };
#ifdef Q_OS_WIN
    QTimer previewPoll;
    QString previewPath;
    const auto watchPreview = [&](const QString& path) {
        if (!launch.preview.running()) return;
        previewPath = path;
        if (viewer && viewer->window()) launch.preview.attach(viewer->window());
        previewPoll.start(16);
    };
    QObject::connect(&previewPoll, &QTimer::timeout, &app, [&] {
        if (!viewer || viewer->currentPath() != previewPath) launch.preview.finish();
        if (!launch.preview.running()) previewPoll.stop();
        else if (launch.preview.dismissed() && viewer) viewer->close();
    });
#endif
    const auto createWorkspace = [&](const QString& directory) -> bool {
        if (workspaceWindow) return true;
        // Restoration waits until the browser has rendered, even when a viewer opened first.
        auto& browseController = *new mvpview::BrowseWorkspaceController(
            &loader, workspaceDirectory(directory), true, &workspaceObjects);
        workspaceController = &browseController;
        while (browseController.paneCount() < initialFileManagerCount)
            browseController.addFileManagerPane();
        auto& windowChrome = *new mvpview::WindowChromeController(&workspaceObjects);
        runtime->setWindowChrome(&windowChrome);
        QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                         &browseController, &mvpview::BrowseWorkspaceController::retranslate);
        auto& workspaceServices = *new mvpview::WorkspaceServices(
            &loader, &appSettings, &browseController,
            [&trackWindow](QWindow* window) {
                if (auto* quickWindow = qobject_cast<QQuickWindow*>(window)) trackWindow(quickWindow);
            },
            &workspaceObjects);
        runtime->setBrowseController(&browseController);
        runtime->setWorkspaceServices(&workspaceServices);
        runtime->setInitialComparePaths(initialComparePaths);
        runtime->setInitialFullScreenPaths(initialFullScreenPaths);
        runtime->setShowSettingsOnStartup(showSettings, settingsStartupSection);
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(), QStringLiteral("qml.loading"),
            mvpview::diagnostics::startupContext(), true);
        if (testHooks && testHooks->synchronousWorkspaceStartup)
            runtime->setUiTestSynchronousStartup(true);
        engine.load(QUrl(QStringLiteral("qrc:/MvpViewQml/Main.qml")));
        if (engine.rootObjects().isEmpty()) {
            return false;
        }
        auto* mainWindow = qobject_cast<QQuickWindow*>(engine.rootObjects().constLast());
        if (!mainWindow) {
            return false;
        }
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(), QStringLiteral("qml.loaded"),
            mvpview::diagnostics::startupContext(), true);
        workspaceWindow = mainWindow;
        trackWindow(mainWindow);
        mainWindow->create();
        windowChrome.attach(mainWindow);
        const auto synchronizeChromeVisibility = [mainWindow, &windowChrome] {
            windowChrome.setSuspended(mainWindow->visibility() == QWindow::FullScreen);
        };
        QObject::connect(mainWindow, &QWindow::visibilityChanged,
                         &windowChrome, synchronizeChromeVisibility);
        QObject::connect(mainWindow, SIGNAL(quitApplicationRequested()), &app, SLOT(quit()),
                         Qt::QueuedConnection);
        auto browseFrameConnection = std::make_shared<QMetaObject::Connection>();
        *browseFrameConnection = QObject::connect(
            mainWindow, &QQuickWindow::afterAnimating, mainWindow,
            [mainWindow, &browseController, browseFrameConnection] {
                if (!mainWindow->property("browseReadyForRestore").toBool()) return;
                QObject::disconnect(*browseFrameConnection);
                // The first window frame may contain only the shell. Wait for a frame containing
                // the browser before a protected folder can trigger the macOS permission dialog.
                QObject::connect(mainWindow, &QQuickWindow::frameSwapped, &browseController,
                    &mvpview::BrowseWorkspaceController::startDeferredInitialDirectory,
                    Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
            });
        if (testHooks && testHooks->resizeWindowedToMinimum)
            mainWindow->resize(mainWindow->minimumSize());
        if (lastMainWindowStateWasMaximized) {
            mainWindow->showMaximized();
        } else {
            mainWindow->showNormal();
        }
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(),
            QStringLiteral("window.shown"), mvpview::diagnostics::startupContext(), true);
        // Remember the most recent stable state so closing from the taskbar still restores to
        // normal/maximized instead of starting minimized.
        // The Hidden fallback is gated by applicationExitPending so rejecting a compare/full-screen
        // close can never terminate the process.
        QObject::connect(
            mainWindow, &QWindow::visibilityChanged, connectionScopePtr,
            [mainWindow, &browseController, &lastMainWindowStateWasMaximized, &app, &viewer](QWindow::Visibility visibility) {
                if (visibility == QWindow::Hidden
                    && mainWindow->property("applicationExitPending").toBool()) {
                    mvpview::PreferencesStore::setWindowMaximized(lastMainWindowStateWasMaximized);
                    if (const auto* pane = browseController.activeBrowsePane();
                        pane && !pane->currentDirectory().isEmpty()) {
                        mvpview::PreferencesStore::setLastDirectory(pane->currentDirectory());
                    }
#ifdef Q_OS_WIN
                    if (app.explicitQuitRequested || !viewer || !viewer->isActive()) {
                        QCoreApplication::quit();
                        return;
                    }
#else
                    Q_UNUSED(app);
                    Q_UNUSED(viewer);
#endif
                }
                if (mainWindow->property("fullScreenUsesWindow").toBool()) return;
                if (visibility == QWindow::Maximized) {
                    lastMainWindowStateWasMaximized = true;
                } else if (visibility == QWindow::Windowed) {
                    lastMainWindowStateWasMaximized = false;
                }
            });
        if (!displayMode.isEmpty()) {
            const int mode = displayMode == QStringLiteral("list")
                                 ? 1
                                 : displayMode == QStringLiteral("gallery") ? 2 : 0;
            browseController.setActiveDisplayMode(mode);
        }

        if (!selectedPath.isEmpty()) {
            if (auto* pane = browseController.activeBrowsePane()) {
                auto selectConnection = std::make_shared<QMetaObject::Connection>();
                *selectConnection = QObject::connect(
                    pane, &mvpview::BrowseController::contentSettled, pane,
                    [pane, selectedPath, selectConnection] {
                        QObject::disconnect(*selectConnection);
                        pane->selectPath(selectedPath);
                    });
            }
        }

        if (testHooks && testHooks->onWorkspaceWindowShown)
            testHooks->onWorkspaceWindowShown(app, *mainWindow, appSettings);
        return true;
    };
    const auto showWorkspace = [&](const QString& directory, const QString& image, const QStringList& compare) {
        const bool existing = !workspaceWindow.isNull();
        if (!createWorkspace(directory)) return false;
        if (existing) {
            workspaceWindow->setProperty("applicationExitPending", false);
            workspaceWindow->setProperty("forceApplicationClose", false);
        }
        if (existing && workspaceWindow->property("showingFullScreen").toBool()) {
            if (directory.isEmpty() && image.isEmpty() && compare.isEmpty()) {
                auto* window = workspaceWindow->property("presentationWindow").value<QQuickWindow*>();
                if (window) { window->raise(); window->requestActivate(); }
                return true;
            }
            QMetaObject::invokeMethod(workspaceWindow, "closeFullScreen");
        }
        if (auto* pane = workspaceController->activeBrowsePane()) {
            if (!image.isEmpty()) {
                if (mvpview::DirectoryScanner::isSupportedImageFile(image))
                    pane->openDroppedUrls({QUrl::fromLocalFile(image)});
                else if (existing && !directory.isEmpty())
                    pane->openDirectory(directory);
            } else if (existing && !directory.isEmpty()) {
                pane->openDirectory(directory);
            }
        }
        if (!compare.isEmpty())
            QMetaObject::invokeMethod(workspaceWindow, "openCompare", Q_ARG(QVariant, QVariant(compare)));
        if (workspaceWindow->visibility() == QWindow::Minimized ||
            (existing && !workspaceWindow->isVisible() &&
             !workspaceWindow->property("showingFullScreen").toBool())) {
            if (lastMainWindowStateWasMaximized) workspaceWindow->showMaximized();
            else workspaceWindow->showNormal();
        }
        workspaceWindow->raise();
        workspaceWindow->requestActivate();
        return true;
    };

    QTimer waitForSystemOpen;
    waitForSystemOpen.setSingleShot(true);
    // Open the first system file immediately. Keep a short grouping window for
    // subsequent Finder events / Explorer processes without gating the first image.
    QTimer systemSelectionTimer;
    systemSelectionTimer.setSingleShot(true);
    systemSelectionTimer.setInterval(100);
    qint64 selectionStartedAt = 0;
    QStringList systemSelection;
    bool quitting = false;

    const auto workspaceIsActive = [&] {
        return workspaceWindow &&
            (workspaceWindow->isVisible() || workspaceWindow->property("showingFullScreen").toBool());
    };
    const auto checkLastViewerClosed = [&] {
        if (quitting || workspaceIsActive() || (viewer && viewer->isActive()) || waitForSystemOpen.isActive()) return;
        bool canReceiveOpen = false;
#ifdef Q_OS_MACOS
        canReceiveOpen = bool(app.fileOpened);
#elif defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        canReceiveOpen = launchBridge.isListening();
#endif
        if (testHooks && testHooks->forceAllowStandbyOnClose) canReceiveOpen = true;
        if (app.explicitQuitRequested || !canReceiveOpen || !appSettings.keepViewerRunning()) {
            app.quit();
        } else if (!loader.viewerStandby()) {
            if (viewer) viewer->releaseForStandby();
            loader.setViewerStandby(true);
            traceStartup("viewer.standby");
        }
    };
    const auto ensureViewer = [&]() -> mvpview::StandaloneViewer& {
        if (!viewer) {
            viewer = std::make_unique<mvpview::StandaloneViewer>(engine, &loader, appSettings);
            auto* viewerPtr = viewer.get();
            runtime->setStandaloneViewer(viewerPtr);
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::windowPreparing, connectionScopePtr, trackWindow);
#ifdef Q_OS_WIN
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::windowPreparing, connectionScopePtr, [&](QQuickWindow* window) {
                QObject::connect(window, &QWindow::visibleChanged, connectionScopePtr, [&, window](bool visible) {
                    if (visible) launch.preview.attach(window);
                    else launch.preview.finish();
                });
            });
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::sessionImageDrawn, connectionScopePtr, [&] {
                if (launch.preview.running() && viewer)
                    viewer->queueInitialNavigation(launch.preview.takeNavigation());
                launch.preview.finish();
            });
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::closed, connectionScopePtr, [&] {
                launch.preview.finish();
            });
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::startupPreviewCancelled, connectionScopePtr, [&] {
                launch.preview.finish();
            });
#endif
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::firstImageDrawn, connectionScopePtr,
                             startStartupServices, Qt::QueuedConnection);
            if (testHooks && testHooks->onViewerCreated)
                testHooks->onViewerCreated(*viewerPtr);
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::workspaceRequested, connectionScopePtr, [&](const QString& path) {
                // Release app-level macOS Dock/menu bar hiding before showing the normal workspace window.
                if (viewer) viewer->setPresentationActive(false);
                // Pass the folder at construction so deferred restore cannot race the explicit selection.
                if (showWorkspace(QFileInfo(path).absolutePath(), path, {})) {
                    if (viewer) viewer->close();
                } else if (viewer && viewer->window() && viewer->window()->isVisible()) {
                    viewer->setPresentationActive(true);
                }
            });
            QObject::connect(viewerPtr, &mvpview::StandaloneViewer::closed, connectionScopePtr, [&] {
                systemSelectionTimer.stop();
                systemSelection.clear();
                if (!quitting) QTimer::singleShot(0, connectionScopePtr, checkLastViewerClosed);
            });
        }
        return *viewer;
    };

    const auto dispatch = [&](const mvpview::LaunchIntent& intent) {
        if (quitting) return false;
#ifdef Q_OS_WIN
        const bool forwarded = intent.requestedAtMs > 0 &&
            intent.requestedAtMs != startup.requestedAtMs;
        if ((viewer && viewer->isActive()) || forwarded) launch.preview.finish();
        // Standalone viewer launches open in windowed mode by default; skip starting the
        // borderless full-screen GDI preview so launches never flash full-screen first.
#endif
        const bool waking = loader.viewerStandby();
        if (waking) loader.setViewerStandby(false);
        bool opened;
        if (intent.mode == mvpview::LaunchMode::Viewer)
            opened = ensureViewer().open(intent.paths, intent.firstFile);
        else if (intent.mode == mvpview::LaunchMode::Compare)
            opened = showWorkspace({}, {}, intent.paths);
        else
            opened = showWorkspace(intent.paths.value(0), {}, {});
#ifdef Q_OS_WIN
        if (!opened) launch.preview.finish();
        else if (intent.mode == mvpview::LaunchMode::Viewer && intent.paths.size() == 1)
            watchPreview(intent.paths.constFirst());
#endif
        if (waking && !opened) checkLastViewerClosed();
        return opened;
    };
    QObject::connect(&appSettings, &mvpview::AppSettings::keepViewerRunningChanged, connectionScopePtr, [&] {
        if (loader.viewerStandby()) checkLastViewerClosed();
    });
#ifdef Q_OS_MACOS
    QTimer openWorkspaceOnActivation;
    openWorkspaceOnActivation.setSingleShot(true);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, connectionScopePtr,
                     [&](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && loader.viewerStandby())
            openWorkspaceOnActivation.start(150);
    });
    QObject::connect(&openWorkspaceOnActivation, &QTimer::timeout, connectionScopePtr, [&] {
        // Finder may activate the app before sending the file. A plain activation
        // from the Dock can still open the workspace and make Settings reachable.
        if (loader.viewerStandby() && app.applicationState() == Qt::ApplicationActive)
            dispatch({});
    });
#endif
    const auto openSystemIntent = [&](const mvpview::LaunchIntent& intent) {
        if (!intent.valid || quitting) return false;
        // Measure Explorer's grouping interval at process creation. Two launches
        // can arrive together after hundreds of milliseconds of GUI initialization.
        const auto requestedAt = intent.requestedAtMs > 0
            ? intent.requestedAtMs : QDateTime::currentMSecsSinceEpoch();
        if (intent.mode == mvpview::LaunchMode::Viewer && systemSelectionTimer.isActive() &&
            qAbs(requestedAt - selectionStartedAt) <= systemSelectionTimer.interval() &&
            viewer && viewer->isActive() && systemSelection.contains(viewer->currentPath())) {
            viewer->extendSystemSelection(systemSelection, intent.paths);
            return true;
        }
        // Stop the startup workspace fallback timer BEFORE dispatch(intent), because
        // dispatch() may pump a nested event loop while awaiting async QML preloading.
        const bool wasWaitingForSystemOpen = waitForSystemOpen.isActive();
        waitForSystemOpen.stop();
        if (!dispatch(intent)) {
            if (wasWaitingForSystemOpen && !workspaceWindow) waitForSystemOpen.start(120);
            return false;
        }
        systemSelectionTimer.stop();
        if (intent.mode == mvpview::LaunchMode::Viewer) {
            systemSelection = intent.paths;
            selectionStartedAt = intent.requestedAtMs > 0 ? requestedAt : QDateTime::currentMSecsSinceEpoch();
            systemSelectionTimer.start();
        }
        return true;
    };
    const auto openSystemFile = [&](const QString& path) {
        if (path.isEmpty() || quitting) return;
        openSystemIntent(mvpview::launchIntent({path}, true));
    };
    if (!legacyLaunch && screenshotPath.isEmpty()) app.fileOpened = openSystemFile;
    if (testHooks && testHooks->enableSyntheticFileOpen) app.fileOpened = openSystemFile;
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
    QObject::connect(&launchBridge,
#ifdef Q_OS_WIN
                     &mvpview::WindowsLaunchBridge::launchRequested,
#else
                     &mvpview::LinuxLaunchBridge::launchRequested,
#endif
                     connectionScopePtr, [&](const mvpview::LaunchIntent& request) {
        if (request.mode == mvpview::LaunchMode::Viewer) {
            auto intent = mvpview::launchIntent(request.paths, true);
            intent.requestedAtMs = request.requestedAtMs;
            openSystemIntent(intent);
        } else {
            QStringList arguments{request.mode == mvpview::LaunchMode::Compare
                ? QStringLiteral("--compare") : QStringLiteral("--workspace")};
            arguments.append(request.paths);
            const auto intent = mvpview::launchIntent(arguments);
            if (intent.valid) openSystemIntent(intent);
        }
    });
#endif

    bool updateInstallScheduled = false;
    // Destroy connectionScope first on every return path, before any stack local
    // captured by connected lambdas above is destroyed.
    const auto disconnectConnectionsGuard = qScopeGuard([&] { connectionScope.reset(); });
    const auto tryInstallPreparedUpdate = [&] {
        if (appSettings.updateState() != QStringLiteral("ready")) return;
        if (mvpview::FileOperationsService::instance().hasPendingOperations()) return;
        if (updateInstallScheduled) return;
        updateInstallScheduled = true;
        QMetaObject::invokeMethod(connectionScopePtr, [&] {
            updateInstallScheduled = false;
            if (appSettings.updateState() != QStringLiteral("ready") ||
                mvpview::FileOperationsService::instance().hasPendingOperations()) {
                return;
            }
            if (workspaceWindow) {
                const auto* pane = workspaceController->activeBrowsePane();
                if (pane && !pane->currentDirectory().isEmpty())
                    mvpview::PreferencesStore::setLastDirectory(pane->currentDirectory());
                workspaceWindow->setProperty("forceApplicationClose", true);
            }
            appSettings.installPreparedUpdate();
        }, Qt::QueuedConnection);
    };
    QObject::connect(&appSettings, &mvpview::AppSettings::updateStateChanged, connectionScopePtr, [&] {
        if (appSettings.updateState() == QStringLiteral("ready")) {
            tryInstallPreparedUpdate();
        }
        if (workspaceWindow && appSettings.updateState() == QStringLiteral("error"))
            workspaceWindow->setProperty("forceApplicationClose", false);
    });
    mvpview::FileOperationsService::instance().addHistoryObserver(connectionScopePtr, tryInstallPreparedUpdate);
    QObject::connect(&appSettings, &mvpview::AppSettings::quitForUpdateRequested, connectionScopePtr, [&] {
        if (workspaceWindow) QMetaObject::invokeMethod(workspaceWindow, "beginApplicationExit");
        else app.quit();
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, connectionScopePtr, [&] {
        quitting = true;
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        launchBridge.setAccepting(false);
        launchBridge.close();
#endif
        if (workspaceWindow) {
            workspaceWindow->setProperty("forceApplicationClose", true);
            workspaceWindow->setProperty("applicationExitPending", true);
            mvpview::PreferencesStore::setWindowMaximized(lastMainWindowStateWasMaximized);
        }
        for (auto* window : QGuiApplication::allWindows())
            if (window != workspaceWindow) window->close();
    });

    bool waitForFinder = false;
    bool syntheticFileOpenTest = false;
#ifdef Q_OS_MACOS
    waitForFinder = !legacyLaunch && screenshotPath.isEmpty() && positionalArguments.isEmpty();
#endif
    if (testHooks && testHooks->waitForSyntheticFinder) {
        waitForFinder = true;
        syntheticFileOpenTest = true;
    }
#ifdef Q_OS_WIN
    if (mergeStartupFiles) {
        if (launch.preview.dismissed()) return 0;
        if (!openSystemIntent(startup)) return 1;
        if (launch.preview.dismissed() && viewer) viewer->close();
    } else
#endif
    if (waitForFinder) {
        QObject::connect(&waitForSystemOpen, &QTimer::timeout, connectionScopePtr, [&] {
            if (!createWorkspace(initialDirectory)) app.exit(1);
        });
#ifdef Q_OS_MACOS
        const bool openingDocs = mvpview::macosCurrentAppleEventOpensDocuments() || !app.pendingFiles.isEmpty();
        if (openingDocs || syntheticFileOpenTest) {
            // Load the viewer component on Qt's QML loader thread while AppKit delivers its file event.
            ensureViewer().preloadWindow();
            waitForSystemOpen.start(120);
        } else {
            // Normal Dock / Spotlight launch: open workspace right after AppKit finishes
            // initial AppleEvent delivery (0-3 ms) instead of blocking on a fixed 120 ms timer.
            waitForSystemOpen.start(120);
            const QPointer<QObject> aliveScope(connectionScopePtr);
            mvpview::notifyWhenMacosLaunchEventsDelivered([&, aliveScope] {
                if (!aliveScope || !waitForSystemOpen.isActive()) return;
                waitForSystemOpen.stop();
                if (!createWorkspace(initialDirectory)) app.exit(1);
            });
        }
#else
        Q_UNUSED(syntheticFileOpenTest);
        waitForSystemOpen.start(120);
#endif
    } else if (startup.mode == mvpview::LaunchMode::Viewer) {
        if (!ensureViewer().open(startup.paths, startup.firstFile)) return 1;
    } else if (!createWorkspace(initialDirectory)) {
        return 1;
    }

    if (app.fileOpened && !app.pendingFiles.isEmpty())
        openSystemIntent(mvpview::launchIntent(std::exchange(app.pendingFiles, {}), true));
    app.pendingFiles.clear();

    if (!screenshotPath.isEmpty()) {
        QTimer::singleShot(screenshotDelay, connectionScopePtr, [&] {
            auto* window = viewer ? viewer->window() : nullptr;
            if (workspaceWindow) {
                auto* presentation = workspaceWindow->property("presentationWindow").value<QQuickWindow*>();
                window = presentation && presentation->isVisible() ? presentation : workspaceWindow.data();
                workspaceWindow->setProperty("forceApplicationClose", true);
            }
            app.exit(window && window->grabWindow().save(screenshotPath) ? 0 : 2);
        });
    }
    if (testHooks && testHooks->beforeEventLoop)
        testHooks->beforeEventLoop(app, ensureViewer, loader, appSettings);
    traceStartup("startup.event_loop");
    return app.exec();
}

} // namespace

namespace mvpview {

int runLumenApplication(int argc, char* argv[], const UiTestHooks* testHooks) {
    initLumenStaticResources();
    // Anchor the shared startup clock before any other work so every milestone below shares
    // one timeline from process start.
    (void) diagnostics::startupElapsedMs();
    if (qEnvironmentVariableIsSet("LUMEN_STARTUP_TRACE"))
        qInfo() << "startup.process_entry_epoch_ms" << QDateTime::currentMSecsSinceEpoch();
    QCoreApplication::setApplicationName(QStringLiteral("Lumen"));
    QCoreApplication::setOrganizationName(QStringLiteral("MvpView"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MVPVIEW_PROJECT_VERSION));
#ifdef Q_OS_WIN
    using Bridge = WindowsLaunchBridge;
    const auto shellImage = Bridge::singleShellImage();
    if (!shellImage.isEmpty()) {
        const auto result = Bridge::tryForward(argc, argv, shellImage);
        if (result == Bridge::Result::Forwarded) return 0;
        if (result == Bridge::Result::Unconfirmed) return 1;
    }
#endif
    Startup launch;
    // Standalone viewer launches open in windowed mode by default; skip the borderless
    // full-screen GDI startup preview so launches never flash full-screen before settling
    // into the restored window geometry.
    if (testHooks && !testHooks->testSettingsDirectory.isEmpty()) {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                           QDir(testHooks->testSettingsDirectory).filePath(QStringLiteral("settings")));
    } else if (!migrateLegacySettings()) {
        qWarning("Could not finish migrating legacy settings to Lumen");
    }
    const qint64 migrationElapsedMs = diagnostics::startupElapsedMs();
    int result = 0;
    {
        const QSettings diagnosticSettings;
        diagnostics::Options diagnosticOptions;
        diagnosticOptions.root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/diagnostics");
        diagnosticOptions.loggingEnabled = diagnosticSettings.value(QStringLiteral("diagnostics/loggingEnabled"), true).toBool();
        diagnosticOptions.crashEnabled = diagnosticSettings.value(QStringLiteral("diagnostics/crashReportingEnabled"), true).toBool();
        diagnosticOptions.level = diagnostics::parseLevel(diagnosticSettings.value(QStringLiteral("diagnostics/logLevel"), QStringLiteral("Info")).toString());
        diagnostics::Service diagnosticService(diagnosticOptions);
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
            QStringLiteral("settings.migrated"), {{QStringLiteral("elapsedMs"), migrationElapsedMs}}, true);
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(), QStringLiteral("application.start"),
            diagnostics::startupContext(), true);
        result = runApplication(argc, argv, diagnosticService, launch, testHooks);
        diagnosticService.markCleanExit();
    }
    // Active diagnostics and QML cache handles are closed at this point. Removing their parent
    // directories earlier would leave a partial reset on platforms that lock open files.
    const QString deletionError = AppSettings::finishSoftwareCacheDeletion();
    if (!deletionError.isEmpty())
        qWarning().noquote() << deletionError;
    return result;
}

} // namespace mvpview
