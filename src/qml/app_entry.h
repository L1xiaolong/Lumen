#pragma once

#include <QString>

#include <functional>

class QGuiApplication;
class QQuickWindow;

namespace mvpview {

class AppSettings;
class ImageLoader;
class StandaloneViewer;
struct LaunchIntent;

// Optional lifecycle hooks injected exclusively by the dedicated LumenUiTestRunner
// executable. Production LumenQml always passes nullptr so zero test code, test
// dependencies, or test environment-variable probes exist in the shipped binary.
struct UiTestHooks {
    QString testSettingsDirectory;
    bool disableLinuxLaunchBridge = false;
    bool synchronousWorkspaceStartup = false;
    bool forceAllowStandbyOnClose = false;
    bool enableSyntheticFileOpen = false;
    bool waitForSyntheticFinder = false;
    bool resizeWindowedToMinimum = false;

    std::function<bool(AppSettings& settings,
                       LaunchIntent& startup,
                       QString& initialDirectory,
                       QString& displayMode,
                       bool& lastMainWindowStateWasMaximized)>
        configureSession;

    std::function<int(ImageLoader& loader, const QString& initialDirectory)> runShortCircuit;

    std::function<void(QGuiApplication& app, QQuickWindow& mainWindow, AppSettings& settings)>
        onWorkspaceWindowShown;

    std::function<void(StandaloneViewer& viewer)> onViewerCreated;

    std::function<void(QGuiApplication& app,
                       const std::function<StandaloneViewer&()>& ensureViewer,
                       ImageLoader& loader,
                       AppSettings& settings)>
        beforeEventLoop;
};

int runLumenApplication(int argc, char* argv[], const UiTestHooks* testHooks = nullptr);

} // namespace mvpview
