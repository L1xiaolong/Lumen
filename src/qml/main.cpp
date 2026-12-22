#include "diagnostics/diagnostics.h"
#include "diagnostics/diagnostics_controller.h"
#include <QStandardPaths>
#include "io/default_image_decoder.h"
#include "browser/file_clipboard.h"
#include "platform/full_screen_presentation_controller.h"
#include "qml/app_settings.h"
#include "qml/launch_intent.h"
#include "qml/standalone_viewer.h"
#include "core/settings_migration.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"
#include "qml/compare_controller.h"
#include "qml/qml_image_canvas.h"
#include <QPointer>
#include "qml/image_properties_controller.h"
#include "qml/full_screen_controller.h"
#include "qml/raw_parameters_controller.h"
#include "qml/thumbnail_image_provider.h"
#include "qml/window_chrome_controller.h"

#ifdef Q_OS_WIN
#include "qml/windows_launch_bridge.h"
#include "qml/windows_startup_preview.h"
#include <QScopeGuard>
#elif defined(Q_OS_LINUX)
#include "qml/linux_launch_bridge.h"
#endif

#ifdef MVPVIEW_ENABLE_UI_TESTS
#include "qml/fullscreen_menu_test.h"
#include "qml/standalone_viewer_test.h"
#include "qml/workspace_file_test.h"
#endif

#include <QCoreApplication>
#include <algorithm>
#include <QDir>
#include <QDateTime>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QScreen>
#include <QSettings>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>
#include <rhi/qrhi.h>

#include <functional>
#include <utility>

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

} // namespace

struct Startup {
#ifdef Q_OS_WIN
    mvpview::WindowsStartupPreview preview;
#endif
};

static int runApplication(int argc, char* argv[], mvpview::diagnostics::Service& diagnosticService,
                          [[maybe_unused]] Startup& launch) {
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
    QSettings settings;
    mvpview::AppSettings appSettings(&app);
    traceStartup("startup.settings_ready");
    const auto synchronizeNativeTheme = [&app, &appSettings] {
        const auto scheme = appSettings.theme() == QStringLiteral("system") ? Qt::ColorScheme::Unknown
            : appSettings.darkTheme() ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light;
        app.styleHints()->setColorScheme(scheme);
    };
    QObject::connect(&appSettings, &mvpview::AppSettings::themeChanged, &app, synchronizeNativeTheme);
    synchronizeNativeTheme();
    mvpview::DiagnosticsController diagnosticsController(diagnosticService);
    QObject::connect(&appSettings, &mvpview::AppSettings::diagnosticsChanged, &app, [&] {
        diagnosticService.configure(appSettings.loggingEnabled(), mvpview::diagnostics::parseLevel(appSettings.logLevel()));
    });
    bool lastMainWindowStateWasMaximized =
        settings.value(QStringLiteral("window/maximized"), false).toBool();

    QString initialDirectory;
    QStringList positionalArguments;
    QString launchMode;
    QString screenshotPath;
    QString selectedPath;
    QStringList initialComparePaths;
    QStringList initialFullScreenPaths;
    QString displayMode;
    int initialFileManagerCount = 1;
    bool nativeScreenshot = false;
    bool showSettings = false;
    int settingsStartupSection = 0;
    int screenshotDelay = 1800;
    const QStringList arguments = app.arguments();
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments.at(i) == QStringLiteral("--screenshot") && i + 1 < arguments.size()) {
            screenshotPath = arguments.at(++i);
        } else if (arguments.at(i) == QStringLiteral("--screenshot-native")) {
            nativeScreenshot = true;
        } else if (arguments.at(i) == QStringLiteral("--show-settings")) {
            showSettings = true;
        } else if (arguments.at(i) == QStringLiteral("--show-diagnostics-settings")) {
            showSettings = true;
            settingsStartupSection = 3;
        } else if (arguments.at(i) == QStringLiteral("--show-appearance-settings")) {
            showSettings = true;
            settingsStartupSection = 1;
        } else if (arguments.at(i) == QStringLiteral("--show-shortcuts-settings")) {
            showSettings = true;
            settingsStartupSection = 2;
        } else if (arguments.at(i) == QStringLiteral("--show-color-settings")) {
            showSettings = true;
            settingsStartupSection = 1;
        } else if (arguments.at(i) == QStringLiteral("--show-update-settings")) {
            showSettings = true;
            settingsStartupSection = 0;
        } else if (arguments.at(i) == QStringLiteral("--select") && i + 1 < arguments.size()) {
            selectedPath = QFileInfo(arguments.at(++i)).absoluteFilePath();
        } else if (arguments.at(i) == QStringLiteral("--display-mode") &&
                   i + 1 < arguments.size()) {
            displayMode = arguments.at(++i).toLower();
        } else if (arguments.at(i) == QStringLiteral("--screenshot-delay") &&
                   i + 1 < arguments.size()) {
            screenshotDelay = qMax(250, arguments.at(++i).toInt());
        } else if (arguments.at(i) == QStringLiteral("--file-managers") &&
                   i + 1 < arguments.size()) {
            initialFileManagerCount = qBound(1, arguments.at(++i).toInt(), 4);
        } else if (arguments.at(i) == QStringLiteral("--qml-fullscreen") && i + 1 < arguments.size()) {
            initialFullScreenPaths.append(QFileInfo(arguments.at(++i)).absoluteFilePath());
        } else if (arguments.at(i) == QStringLiteral("--qml-compare")) {
            while (i + 1 < arguments.size() && !arguments.at(i + 1).startsWith(QLatin1Char('-'))) {
                initialComparePaths.append(QFileInfo(arguments.at(++i)).absoluteFilePath());
            }
        } else if (arguments.at(i) == QStringLiteral("--viewer") ||
                   arguments.at(i) == QStringLiteral("--compare") ||
                   arguments.at(i) == QStringLiteral("--workspace")) {
            launchMode = arguments.at(i);
        } else if (arguments.at(i) == QStringLiteral("--")) {
            positionalArguments.append(arguments.mid(i + 1));
            break;
        } else if (!arguments.at(i).startsWith(QLatin1Char('-'))) {
            positionalArguments.append(arguments.at(i));
        }
    }
    const bool uiTests = !qEnvironmentVariableIsEmpty("LUMEN_FULLSCREEN_TEST_DIRECTORY") ||
                         !qEnvironmentVariableIsEmpty("LUMEN_WORKSPACE_TEST_DIRECTORY") ||
                         !qEnvironmentVariableIsEmpty("LUMEN_VIEWER_TEST_DIRECTORY");
    const bool legacyLaunch = !initialComparePaths.isEmpty() || !initialFullScreenPaths.isEmpty() ||
                              showSettings || !displayMode.isEmpty() || !selectedPath.isEmpty() ||
                              initialFileManagerCount != 1 || uiTests;
    mvpview::LaunchIntent startup;
    if (launchMode.isEmpty() && legacyLaunch) {
        initialDirectory = positionalArguments.value(positionalArguments.size() - 1);
    } else {
        if (!launchMode.isEmpty()) positionalArguments.prepend(launchMode);
        startup = mvpview::launchIntent(positionalArguments);
        if (!startup.valid) {
            qWarning("Use Lumen [--workspace] [folder], Lumen [--viewer] image..., or Lumen --compare image1 image2 [image3 image4]");
            return 1;
        }
        if (startup.mode == mvpview::LaunchMode::Workspace)
            initialDirectory = startup.paths.value(0);
        else if (startup.mode == mvpview::LaunchMode::Compare)
            initialComparePaths = startup.paths;
    }
    const auto workspaceDirectory = [&appSettings](QString directory) {
        if (directory.isEmpty() && !appSettings.restoreLastDirectory() &&
            appSettings.installedUpdateVersion().isEmpty()) directory = QDir::homePath();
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
        qEnvironmentVariableIsEmpty("LUMEN_WORKSPACE_TEST_DIRECTORY") &&
        qEnvironmentVariableIsEmpty("LUMEN_FULLSCREEN_TEST_DIRECTORY") &&
        qEnvironmentVariableIsEmpty("LUMEN_VIEWER_TEST_DIRECTORY")) {
        using Bridge = mvpview::LinuxLaunchBridge;
        startup.requestedAtMs = QDateTime::currentMSecsSinceEpoch();
        const auto result = launchBridge.start(startup);
        if (result == Bridge::Result::Forwarded) return 0;
        if (result == Bridge::Result::Unconfirmed) return 1;
    }
#endif
#ifdef MVPVIEW_ENABLE_UI_TESTS
    const QString uiTestDirectory = qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_DIRECTORY");
    const auto viewerTestDirectory = qEnvironmentVariable("LUMEN_VIEWER_TEST_DIRECTORY");
    const auto viewerTestMode = qEnvironmentVariable("LUMEN_VIEWER_TEST_MODE");
    const bool viewerStandbyProfile = !viewerTestDirectory.isEmpty() &&
        viewerTestMode == QStringLiteral("standby-profile");
    QStringList viewerFixtures;
    if (!viewerTestDirectory.isEmpty()) {
        appSettings.setAutomaticUpdateChecks(false);
        if (!viewerStandbyProfile) {
            viewerFixtures = mvpview::createStandaloneViewerFixtures(viewerTestDirectory);
            if (viewerFixtures.isEmpty()) return 1;
            if (viewerTestMode == QStringLiteral("cli") || viewerTestMode == QStringLiteral("standby"))
                startup = mvpview::launchIntent({viewerFixtures.at(1)});
            else if (viewerTestMode == QStringLiteral("hot-open"))
                initialDirectory = QFileInfo(viewerFixtures.first()).absolutePath();
        }
    }
    const auto uiTestVisibility = qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_MODE") ==
        QStringLiteral("maximized") ? QWindow::Maximized : QWindow::Windowed;
    QString uiTestFixture;
    if (!uiTestDirectory.isEmpty()) {
        uiTestFixture = qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_EXR");
        if (uiTestFixture.isEmpty())
            uiTestFixture = mvpview::createFullScreenMenuFixture(uiTestDirectory);
        const QFileInfo fixture(uiTestFixture);
        if (!fixture.isFile() || fixture.suffix().compare(QStringLiteral("exr"), Qt::CaseInsensitive) != 0) {
            qCritical() << "The full-screen menu test requires an EXR image" << uiTestFixture;
            return 1;
        }
        initialDirectory = fixture.absolutePath();
        displayMode = QStringLiteral("grid");
        lastMainWindowStateWasMaximized = uiTestVisibility == QWindow::Maximized;
        appSettings.setAutomaticUpdateChecks(false);
    }
#endif
    // The browse page can use the software scene graph for deterministic CI
    // captures. ComparePage contains a QQuickRhiItem and therefore must keep a
    // hardware RHI backend even when --screenshot-native was not specified.
    if (!screenshotPath.isEmpty() && !nativeScreenshot && initialComparePaths.isEmpty() &&
        initialFullScreenPaths.isEmpty() && startup.mode != mvpview::LaunchMode::Viewer) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }

    mvpview::ImageLoader loader(mvpview::createDefaultImageDecoder());
    loader.preserveViewerPreviews(appSettings.keepViewerRunning());
    QObject::connect(&appSettings, &mvpview::AppSettings::keepViewerRunningChanged, &loader, [&] {
        loader.preserveViewerPreviews(appSettings.keepViewerRunning());
    });
#ifdef MVPVIEW_ENABLE_UI_TESTS
    if (!qEnvironmentVariableIsEmpty("LUMEN_WORKSPACE_TEST_DIRECTORY")) {
        mvpview::BrowseWorkspaceController controller(&loader, initialDirectory, true);
        return mvpview::testWorkspaceFiles(controller);
    }
#endif
    QObject workspaceObjects;
    QQmlApplicationEngine engine;
    traceStartup("startup.qml_engine_ready");
    QPointer<QQuickWindow> workspaceWindow;
    mvpview::BrowseWorkspaceController* workspaceController = nullptr;
    engine.rootContext()->setContextProperty(QStringLiteral("appSettings"), &appSettings);
    engine.rootContext()->setContextProperty(QStringLiteral("diagnosticsController"), &diagnosticsController);
    engine.rootContext()->setContextProperty(QStringLiteral("systemUiFontFamily"), app.font().family());
    engine.rootContext()->setContextProperty(QStringLiteral("systemFixedFontFamily"),
                                             QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
    engine.addImageProvider(QStringLiteral("thumbnail"), new mvpview::ThumbnailImageProvider(&loader));
    QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                     &engine, &QQmlApplicationEngine::retranslate);
    QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                     &diagnosticsController, &mvpview::DiagnosticsController::changed);
    QObject::connect(&appSettings, &mvpview::AppSettings::colorDisplayChanged, &loader, [&] {
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::settings(), QStringLiteral("settings.color_display"),
            {{"colorProfiles", appSettings.applyEmbeddedColorProfiles()}, {"highBitDepth", appSettings.preserveHighBitDepth()},
             {"displayColorSpace", appSettings.displayColorSpace()},
             {"exifOrientation", appSettings.honorExifOrientation()}}, true);
        loader.clearCache();
    });

    bool startupServicesStarted = false;
    const auto startStartupServices = [&] {
        if (startupServicesStarted) return;
        startupServicesStarted = true;
        diagnosticService.startCrashCapture({});
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(),
            QStringLiteral("crash_capture.started"),
            mvpview::diagnostics::startupContext({{"status", diagnosticService.crashStatus()},
                                                  {"error", diagnosticService.error()}}), true);
        appSettings.startAutomaticUpdateCheck();
    };
    bool firstFrameSeen = false;
    const auto trackWindow = [&](QQuickWindow* window) {
        QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, [window] {
            const auto* renderer = window->rendererInterface();
            auto* rhi = static_cast<QRhi*>(renderer->getResource(window, QSGRendererInterface::RhiResource));
            QJsonObject context{{"graphicsApi", static_cast<int>(renderer->graphicsApi())}};
            if (rhi) {
                const auto driver = rhi->driverInfo();
                context.insert(QStringLiteral("backendName"), QString::fromLatin1(rhi->backendName()));
                context.insert(QStringLiteral("device"), QString::fromUtf8(driver.deviceName));
                context.insert(QStringLiteral("deviceType"), static_cast<int>(driver.deviceType));
                context.insert(QStringLiteral("textureSizeMax"), rhi->resourceLimit(QRhi::TextureSizeMax));
                context.insert(QStringLiteral("r16Supported"), rhi->isTextureFormatSupported(QRhiTexture::R16));
            }
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::render(),
                QStringLiteral("scenegraph.initialized"), mvpview::diagnostics::startupContext(std::move(context)), true);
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
        QObject::connect(window, &QWindow::screenChanged, window, [applySurfaceColorSpace] {
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::render(),
                QStringLiteral("window.screen_changed"), {}, true);
            applySurfaceColorSpace();
        });
        QObject::connect(window, &QWindow::visibilityChanged, window, [](QWindow::Visibility visibility) {
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::render(),
                QStringLiteral("window.visibility"), {{"visibility", static_cast<int>(visibility)}}, true);
        });
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [&, window] {
            if (firstFrameSeen) return;
            firstFrameSeen = true;
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(),
                QStringLiteral("startup.first_frame"), mvpview::diagnostics::startupContext(), true);
            if (window->objectName() == QStringLiteral("standaloneViewerWindow")) {
                // Keep helper startup off the first-image path. A failed or slow decode
                // still gets diagnostics and updates after the loading window is usable.
                QTimer::singleShot(1000, &app, startStartupServices);
            } else {
                startStartupServices();
            }
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    };

    mvpview::StandaloneViewer viewer(engine, &loader, appSettings);
    engine.rootContext()->setContextProperty(QStringLiteral("standaloneViewer"), &viewer);
    QObject::connect(&viewer, &mvpview::StandaloneViewer::windowPreparing, &app, trackWindow);
#ifdef Q_OS_WIN
    QTimer previewPoll;
    QString previewPath;
    const auto watchPreview = [&](const QString& path) {
        if (!launch.preview.running()) return;
        previewPath = path;
        if (viewer.window()) launch.preview.attach(viewer.window());
        previewPoll.start(16);
    };
    QObject::connect(&previewPoll, &QTimer::timeout, &viewer, [&] {
        if (viewer.currentPath() != previewPath) launch.preview.finish();
        if (!launch.preview.running()) previewPoll.stop();
        else if (launch.preview.dismissed()) viewer.close();
    });
    {
        QObject::connect(&viewer, &mvpview::StandaloneViewer::windowPreparing, &app, [&](QQuickWindow* window) {
            QObject::connect(window, &QWindow::visibleChanged, window, [&, window](bool visible) {
                if (visible) launch.preview.attach(window);
                else launch.preview.finish();
            });
        });
        QObject::connect(&viewer, &mvpview::StandaloneViewer::sessionImageDrawn, &app, [&] {
            if (launch.preview.running()) viewer.queueInitialNavigation(launch.preview.takeNavigation());
            launch.preview.finish();
        });
        QObject::connect(&viewer, &mvpview::StandaloneViewer::closed, &app, [&] {
            launch.preview.finish();
        });
        QObject::connect(&viewer, &mvpview::StandaloneViewer::startupPreviewCancelled, &app, [&] {
            launch.preview.finish();
        });
    }
#endif
    QObject::connect(&viewer, &mvpview::StandaloneViewer::firstImageDrawn, &app,
                     startStartupServices, Qt::QueuedConnection);
#ifdef MVPVIEW_ENABLE_UI_TESTS
    if (viewerStandbyProfile) {
        QObject::connect(&viewer, &mvpview::StandaloneViewer::sessionImageDrawn, &viewer, [&] {
            // Give the automatic full-resolution upgrade a chance to run before closing.
            QTimer::singleShot(650, &viewer, &mvpview::StandaloneViewer::close);
        });
    }
#endif
    const auto createWorkspace = [&](const QString& directory) -> bool {
        if (workspaceWindow) return true;
        // Restoration waits until the browser has rendered, even when a viewer opened first.
        auto& browseController = *new mvpview::BrowseWorkspaceController(
            &loader, workspaceDirectory(directory), true, &workspaceObjects);
        workspaceController = &browseController;
        while (browseController.paneCount() < initialFileManagerCount)
            browseController.addFileManagerPane();
        auto& compareController = *new mvpview::CompareController(&loader, &workspaceObjects);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::imageTransformed,
                         &compareController, &mvpview::CompareController::reloadImage);
        auto& imagePropertiesController = *new mvpview::ImagePropertiesController(&loader, &workspaceObjects);
        auto& fullScreenPropertiesController = *new mvpview::ImagePropertiesController(&loader, &workspaceObjects);
        auto& fullScreenController = *new mvpview::FullScreenController(&loader, &workspaceObjects);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::fileMoved,
                         &fullScreenController, &mvpview::FullScreenController::applyFileMove);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::filePathUndone,
                         &fullScreenController, &mvpview::FullScreenController::applyFileUndo);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::filePathUndone,
                         &compareController, &mvpview::CompareController::applyFileUndo);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::imageTransformed,
                         &fullScreenController, [&fullScreenController](const QString& path) {
            if (fullScreenController.currentPath() == path) fullScreenController.reload();
        });
        auto& fullScreenPresentation = *new mvpview::FullScreenPresentationController;
        fullScreenPresentation.setParent(&workspaceObjects);
        auto& rawParametersController = *new mvpview::RawParametersController(&loader, &workspaceObjects);
        auto& fullScreenRawParametersController = *new mvpview::RawParametersController(&loader, &workspaceObjects);
        QObject::connect(&appSettings, &mvpview::AppSettings::colorDisplayChanged, &fullScreenController,
                         &mvpview::FullScreenController::reload);
        QObject::connect(&appSettings, &mvpview::AppSettings::colorDisplayChanged, &compareController,
                         &mvpview::CompareController::reload);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::fileMoved,
                         &viewer, &mvpview::StandaloneViewer::applyFileMove);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::filePathUndone,
                         &viewer, &mvpview::StandaloneViewer::applyFileUndo);
        QObject::connect(&browseController, &mvpview::BrowseWorkspaceController::imageTransformed,
                         &viewer, &mvpview::StandaloneViewer::reloadIfCurrent);
        auto& windowChrome = *new mvpview::WindowChromeController(&workspaceObjects);
        engine.rootContext()->setContextProperty(QStringLiteral("windowChrome"), &windowChrome);
        QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                         &imagePropertiesController, &mvpview::ImagePropertiesController::retranslate);
        QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                         &fullScreenPropertiesController, &mvpview::ImagePropertiesController::retranslate);
        QObject::connect(&appSettings, &mvpview::AppSettings::languageChanged,
                         &browseController, &mvpview::BrowseWorkspaceController::retranslate);
        engine.rootContext()->setContextProperty(QStringLiteral("fullScreenPropertiesController"), &fullScreenPropertiesController);
        engine.rootContext()->setContextProperty(QStringLiteral("browseController"), &browseController);
        engine.rootContext()->setContextProperty(QStringLiteral("compareController"), &compareController);
        engine.rootContext()->setContextProperty(QStringLiteral("imagePropertiesController"),
                                                 &imagePropertiesController);
        engine.rootContext()->setContextProperty(QStringLiteral("fullScreenController"),
                                                 &fullScreenController);
        engine.rootContext()->setContextProperty(QStringLiteral("fullScreenPresentation"),
                                                 &fullScreenPresentation);
        engine.rootContext()->setContextProperty(QStringLiteral("rawParametersController"),
                                                 &rawParametersController);
        engine.rootContext()->setContextProperty(QStringLiteral("fullScreenRawParametersController"),
                                                 &fullScreenRawParametersController);
        engine.rootContext()->setContextProperty(QStringLiteral("initialComparePaths"), initialComparePaths);
        engine.rootContext()->setContextProperty(QStringLiteral("initialFullScreenPaths"), initialFullScreenPaths);
        engine.rootContext()->setContextProperty(QStringLiteral("showSettingsOnStartup"), showSettings);
        engine.rootContext()->setContextProperty(QStringLiteral("settingsStartupSection"),
                                                 settingsStartupSection);
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(), QStringLiteral("qml.loading"),
            mvpview::diagnostics::startupContext(), true);
#ifdef MVPVIEW_ENABLE_UI_TESTS
        // The browse page composes asynchronously after the window appears. UI tests assert on
        // the fully built workspace right after the event loop starts, so they need the loader
        // synchronous instead.
        if (!uiTestDirectory.isEmpty())
            engine.rootContext()->setContextProperty(QStringLiteral("uiTestSynchronousStartup"), true);
#endif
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
        QObject::connect(&fullScreenPresentation, &mvpview::FullScreenPresentationController::windowPrepared,
                         mainWindow, [&trackWindow](QWindow* window) {
            if (auto* quickWindow = qobject_cast<QQuickWindow*>(window)) trackWindow(quickWindow);
        });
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
        *browseFrameConnection = QObject::connect(mainWindow, &QQuickWindow::afterAnimating, mainWindow,
            [mainWindow, &browseController, browseFrameConnection] {
                if (!mainWindow->property("browseReadyForRestore").toBool()) return;
                QObject::disconnect(*browseFrameConnection);
                // The first window frame may contain only the shell. Wait for a frame containing
                // the browser before a protected folder can trigger the macOS permission dialog.
                QObject::connect(mainWindow, &QQuickWindow::frameSwapped, &browseController,
                    &mvpview::BrowseWorkspaceController::startDeferredInitialDirectory,
                    Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
            });
#ifdef MVPVIEW_ENABLE_UI_TESTS
        // A window sized to the display can be reported as maximized by AppKit.
        if (!uiTestDirectory.isEmpty() && uiTestVisibility == QWindow::Windowed)
            mainWindow->resize(mainWindow->minimumSize());
#endif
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
            mainWindow, &QWindow::visibilityChanged, mainWindow,
            [mainWindow, &browseController, &lastMainWindowStateWasMaximized, &app, &viewer](QWindow::Visibility visibility) {
                if (visibility == QWindow::Hidden
                    && mainWindow->property("applicationExitPending").toBool()) {
                    if (!mvpview::AppSettings::softwareCacheDeletionRequested()) {
                        QSettings().setValue(QStringLiteral("window/maximized"), lastMainWindowStateWasMaximized);
                        if (const auto* pane = browseController.activeBrowsePane();
                            pane && !pane->currentDirectory().isEmpty()) {
                            QSettings().setValue(QStringLiteral("browser/lastDirectory"), pane->currentDirectory());
                        }
                    }
#ifdef Q_OS_WIN
                    if (app.explicitQuitRequested || !viewer.isActive()) {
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
            QTimer::singleShot(700, &browseController,
                               [&browseController, selectedPath] {
                                   if (auto* pane = browseController.activeBrowsePane())
                                       pane->selectPath(selectedPath);
                               });
        }

#ifdef MVPVIEW_ENABLE_UI_TESTS
        if (!uiTestDirectory.isEmpty()) {
            QTimer::singleShot(0, &app, [&app, &appSettings, mainWindow, uiTestVisibility, uiTestFixture] {
                app.exit(mvpview::testFullScreenMenu(*mainWindow, uiTestVisibility, uiTestFixture, appSettings));
            });
        }
#endif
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
    QObject::connect(&viewer, &mvpview::StandaloneViewer::workspaceRequested, &app, [&](const QString& path) {
        // Release app-level macOS Dock/menu bar hiding before showing the normal workspace window.
        viewer.setPresentationActive(false);
        // Pass the folder at construction so deferred restore cannot race the explicit selection.
        if (showWorkspace(QFileInfo(path).absolutePath(), path, {})) viewer.close();
        else if (viewer.window() && viewer.window()->isVisible()) viewer.setPresentationActive(true);
    });
    QObject::connect(&viewer, &mvpview::StandaloneViewer::compareRequested, &app, [&](const QStringList& paths) {
        viewer.setPresentationActive(false);
        if (showWorkspace(QFileInfo(paths.first()).absolutePath(), {}, paths)) viewer.close();
        else if (viewer.window() && viewer.window()->isVisible()) viewer.setPresentationActive(true);
    });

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
        if (quitting || workspaceIsActive() || viewer.isActive() || waitForSystemOpen.isActive()) return;
        bool canReceiveOpen = false;
#ifdef Q_OS_MACOS
        canReceiveOpen = bool(app.fileOpened);
#elif defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        canReceiveOpen = launchBridge.isListening();
#endif
#ifdef MVPVIEW_ENABLE_UI_TESTS
        if (viewerTestMode == QStringLiteral("standby")) canReceiveOpen = true;
#endif
        if (app.explicitQuitRequested || !canReceiveOpen || !appSettings.keepViewerRunning()) {
            app.quit();
        } else if (!loader.viewerStandby()) {
            viewer.releaseForStandby();
            loader.setViewerStandby(true);
            traceStartup("viewer.standby");
        }
    };
    const auto dispatch = [&](const mvpview::LaunchIntent& intent) {
        if (quitting) return false;
#ifdef Q_OS_WIN
        const bool forwarded = intent.requestedAtMs > 0 &&
            intent.requestedAtMs != startup.requestedAtMs;
        if (viewer.isActive() || forwarded) launch.preview.finish();
        if (forwarded && intent.mode == mvpview::LaunchMode::Viewer && intent.paths.size() == 1)
            launch.preview.start(intent.paths.constFirst());
#endif
        const bool waking = loader.viewerStandby();
        if (waking) loader.setViewerStandby(false);
        bool opened;
        if (intent.mode == mvpview::LaunchMode::Viewer)
            opened = viewer.open(intent.paths, intent.firstFile);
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
    QObject::connect(&viewer, &mvpview::StandaloneViewer::closed, &app, [&] {
        systemSelectionTimer.stop();
        systemSelection.clear();
        if (!quitting) QTimer::singleShot(0, &app, checkLastViewerClosed);
    });
    QObject::connect(&appSettings, &mvpview::AppSettings::keepViewerRunningChanged, &app, [&] {
        if (loader.viewerStandby()) checkLastViewerClosed();
    });
#ifdef Q_OS_MACOS
    QTimer openWorkspaceOnActivation;
    openWorkspaceOnActivation.setSingleShot(true);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &openWorkspaceOnActivation,
                     [&](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && loader.viewerStandby())
            openWorkspaceOnActivation.start(150);
    });
    QObject::connect(&openWorkspaceOnActivation, &QTimer::timeout, &app, [&] {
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
            viewer.isActive() && systemSelection.contains(viewer.currentPath())) {
            viewer.extendSystemSelection(systemSelection, intent.paths);
            return true;
        }
        if (!dispatch(intent)) return false;
        waitForSystemOpen.stop();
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
#ifdef MVPVIEW_ENABLE_UI_TESTS
    if (!viewerFixtures.isEmpty() || viewerStandbyProfile) app.fileOpened = openSystemFile;
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
    QObject::connect(&launchBridge,
#ifdef Q_OS_WIN
                     &mvpview::WindowsLaunchBridge::launchRequested,
#else
                     &mvpview::LinuxLaunchBridge::launchRequested,
#endif
                     &app, [&](const mvpview::LaunchIntent& request) {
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

    QTimer updateInstallTimer;
    updateInstallTimer.setInterval(150);
    QObject::connect(&appSettings, &mvpview::AppSettings::updateStateChanged, &updateInstallTimer, [&] {
        if (appSettings.updateState() == QStringLiteral("ready")) {
            if (!updateInstallTimer.isActive()) updateInstallTimer.start();
        } else {
            updateInstallTimer.stop();
        }
        if (workspaceWindow && appSettings.updateState() == QStringLiteral("error"))
            workspaceWindow->setProperty("forceApplicationClose", false);
    });
    QObject::connect(&updateInstallTimer, &QTimer::timeout, &app, [&] {
        if (mvpview::BrowseController::hasPendingFileOperations()) return;
        if (workspaceWindow) {
            const auto* pane = workspaceController->activeBrowsePane();
            if (pane && !pane->currentDirectory().isEmpty())
                QSettings().setValue(QStringLiteral("browser/lastDirectory"), pane->currentDirectory());
            workspaceWindow->setProperty("forceApplicationClose", true);
        }
        appSettings.installPreparedUpdate();
    });
    QObject::connect(&appSettings, &mvpview::AppSettings::quitForUpdateRequested, &app, [&] {
        if (workspaceWindow) QMetaObject::invokeMethod(workspaceWindow, "beginApplicationExit");
        else app.quit();
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&] {
        quitting = true;
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        launchBridge.setAccepting(false);
        launchBridge.close();
#endif
        if (workspaceWindow) {
            workspaceWindow->setProperty("forceApplicationClose", true);
            workspaceWindow->setProperty("applicationExitPending", true);
            if (!mvpview::AppSettings::softwareCacheDeletionRequested())
                QSettings().setValue(QStringLiteral("window/maximized"), lastMainWindowStateWasMaximized);
        }
        for (auto* window : QGuiApplication::allWindows())
            if (window != workspaceWindow) window->close();
    });

    bool waitForFinder = false;
#ifdef Q_OS_MACOS
    waitForFinder = !legacyLaunch && screenshotPath.isEmpty() && positionalArguments.isEmpty();
#endif
#ifdef MVPVIEW_ENABLE_UI_TESTS
    if (viewerTestMode == QStringLiteral("file-open") || viewerTestMode == QStringLiteral("native-open") ||
        viewerStandbyProfile)
        waitForFinder = true;
#endif
#ifdef Q_OS_WIN
    if (mergeStartupFiles) {
        if (launch.preview.dismissed()) return 0;
        if (!openSystemIntent(startup)) return 1;
        if (launch.preview.dismissed()) viewer.close();
    } else
#endif
    if (waitForFinder) {
#ifdef Q_OS_MACOS
        // Load the component on Qt's QML loader thread while AppKit delivers its launch event.
        viewer.preloadWindow();
#endif
        QObject::connect(&waitForSystemOpen, &QTimer::timeout, &app, [&] {
            if (!createWorkspace(initialDirectory)) app.exit(1);
        });
        waitForSystemOpen.start(120);
    } else if (startup.mode == mvpview::LaunchMode::Viewer) {
        if (!viewer.open(startup.paths, startup.firstFile)) return 1;
    } else if (!createWorkspace(initialDirectory)) {
        return 1;
    }

    if (app.fileOpened && !app.pendingFiles.isEmpty())
        openSystemIntent(mvpview::launchIntent(std::exchange(app.pendingFiles, {}), true));
    app.pendingFiles.clear();

    if (!screenshotPath.isEmpty()) {
        QTimer::singleShot(screenshotDelay, &app, [&] {
            auto* window = viewer.window();
            if (workspaceWindow) {
                auto* presentation = workspaceWindow->property("presentationWindow").value<QQuickWindow*>();
                window = presentation && presentation->isVisible() ? presentation : workspaceWindow.data();
                workspaceWindow->setProperty("forceApplicationClose", true);
            }
            app.exit(window && window->grabWindow().save(screenshotPath) ? 0 : 2);
        });
    }
#ifdef MVPVIEW_ENABLE_UI_TESTS
    if (!viewerFixtures.isEmpty()) {
        QTimer::singleShot(0, &app, [&] {
            const int result = viewerTestMode == QStringLiteral("standby")
                ? mvpview::testStandaloneViewerStandby(viewer, loader, appSettings, viewerFixtures)
                : mvpview::testStandaloneViewer(viewer, viewerFixtures, viewerTestMode);
            app.exit(result);
        });
    }
#endif
    traceStartup("startup.event_loop");
    return app.exec();
}

int main(int argc, char* argv[]) {
    // Anchor the shared startup clock before any other work so every milestone below shares
    // one timeline from process start.
    (void) mvpview::diagnostics::startupElapsedMs();
    if (qEnvironmentVariableIsSet("LUMEN_STARTUP_TRACE"))
        qInfo() << "startup.process_entry_epoch_ms" << QDateTime::currentMSecsSinceEpoch();
    QCoreApplication::setApplicationName(QStringLiteral("Lumen"));
    QCoreApplication::setOrganizationName(QStringLiteral("MvpView"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MVPVIEW_PROJECT_VERSION));
#ifdef Q_OS_WIN
    using Bridge = mvpview::WindowsLaunchBridge;
    const auto shellImage = Bridge::singleShellImage();
    if (!shellImage.isEmpty()) {
        const auto result = Bridge::tryForward(argc, argv, shellImage);
        if (result == Bridge::Result::Forwarded) return 0;
        if (result == Bridge::Result::Unconfirmed) return 1;
    }
#endif
    Startup launch;
#ifdef Q_OS_WIN
    if (!shellImage.isEmpty()) launch.preview.start(shellImage);
#endif
#ifdef MVPVIEW_ENABLE_UI_TESTS
    const QString uiTestDirectory = qEnvironmentVariable("LUMEN_WORKSPACE_TEST_DIRECTORY",
        qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_DIRECTORY", qEnvironmentVariable("LUMEN_VIEWER_TEST_DIRECTORY")));
    if (!uiTestDirectory.isEmpty()) {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                           QDir(uiTestDirectory).filePath(QStringLiteral("settings")));
    } else
#endif
    if (!mvpview::migrateLegacySettings())
        qWarning("Could not finish migrating legacy settings to Lumen");
    mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(),
        QStringLiteral("settings.migrated"), mvpview::diagnostics::startupContext(), true);
    int result = 0;
    {
        const QSettings diagnosticSettings;
        mvpview::diagnostics::Options diagnosticOptions;
        diagnosticOptions.root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/diagnostics");
        diagnosticOptions.loggingEnabled = diagnosticSettings.value(QStringLiteral("diagnostics/loggingEnabled"), true).toBool();
        diagnosticOptions.crashEnabled = diagnosticSettings.value(QStringLiteral("diagnostics/crashReportingEnabled"), true).toBool();
        diagnosticOptions.level = mvpview::diagnostics::parseLevel(diagnosticSettings.value(QStringLiteral("diagnostics/logLevel"), QStringLiteral("Info")).toString());
        mvpview::diagnostics::Service diagnosticService(diagnosticOptions);
        mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::startup(), QStringLiteral("application.start"),
            mvpview::diagnostics::startupContext(), true);
        result = runApplication(argc, argv, diagnosticService, launch);
        diagnosticService.markCleanExit();
    }
    // Active diagnostics and QML cache handles are closed at this point. Removing their parent
    // directories earlier would leave a partial reset on platforms that lock open files.
    const QString deletionError = mvpview::AppSettings::finishSoftwareCacheDeletion();
    if (!deletionError.isEmpty())
        qWarning().noquote() << deletionError;
    return result;
}
