#include "qml/app_entry.h"
#include "qml/app_settings.h"
#include "qml/browse_workspace_controller.h"
#include "qml/fullscreen_menu_test.h"
#include "qml/launch_intent.h"
#include "qml/standalone_viewer.h"
#include "qml/standalone_viewer_test.h"
#include "qml/workspace_file_test.h"

#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QTimer>
#include <QWindow>

int main(int argc, char* argv[]) {
    const QString workspaceTestDir = qEnvironmentVariable("LUMEN_WORKSPACE_TEST_DIRECTORY");
    const QString fullscreenTestDir = qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_DIRECTORY");
    const QString viewerTestDir = qEnvironmentVariable("LUMEN_VIEWER_TEST_DIRECTORY");
    const QString viewerTestMode = qEnvironmentVariable("LUMEN_VIEWER_TEST_MODE");
    const bool viewerStandbyProfile =
        !viewerTestDir.isEmpty() && viewerTestMode == QStringLiteral("standby-profile");
    const auto fullscreenVisibility =
        qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_MODE") == QStringLiteral("maximized")
            ? QWindow::Maximized
            : QWindow::Windowed;

    QStringList viewerFixtures;
    QString fullscreenFixture;

    mvpview::UiTestHooks hooks;
    hooks.testSettingsDirectory = !workspaceTestDir.isEmpty()
                                      ? workspaceTestDir
                                      : (!fullscreenTestDir.isEmpty() ? fullscreenTestDir : viewerTestDir);
    hooks.disableLinuxLaunchBridge = true;
    hooks.synchronousWorkspaceStartup = !fullscreenTestDir.isEmpty();
    hooks.forceAllowStandbyOnClose = (viewerTestMode == QStringLiteral("standby"));
    hooks.resizeWindowedToMinimum =
        !fullscreenTestDir.isEmpty() && fullscreenVisibility == QWindow::Windowed;
    hooks.waitForSyntheticFinder = viewerTestMode == QStringLiteral("file-open") ||
                                   viewerTestMode == QStringLiteral("native-open") ||
                                   viewerStandbyProfile;
    hooks.enableSyntheticFileOpen = !viewerTestDir.isEmpty();

    hooks.configureSession = [&](mvpview::AppSettings& appSettings,
                                 mvpview::LaunchIntent& startup,
                                 QString& initialDirectory,
                                 QString& displayMode,
                                 bool& lastMainWindowStateWasMaximized) -> bool {
        if (!viewerTestDir.isEmpty()) {
            appSettings.setAutomaticUpdateChecks(false);
            if (!viewerStandbyProfile) {
                viewerFixtures = mvpview::createStandaloneViewerFixtures(viewerTestDir);
                if (viewerFixtures.isEmpty()) return false;
                if (viewerTestMode == QStringLiteral("cli") ||
                    viewerTestMode == QStringLiteral("standby")) {
                    startup = mvpview::launchIntent({viewerFixtures.at(1)});
                } else if (viewerTestMode == QStringLiteral("hot-open")) {
                    initialDirectory = QFileInfo(viewerFixtures.first()).absolutePath();
                }
            }
        }
        if (!fullscreenTestDir.isEmpty()) {
            fullscreenFixture = qEnvironmentVariable("LUMEN_FULLSCREEN_TEST_EXR");
            if (fullscreenFixture.isEmpty())
                fullscreenFixture = mvpview::createFullScreenMenuFixture(fullscreenTestDir);
            const QFileInfo fixture(fullscreenFixture);
            if (!fixture.isFile() ||
                fixture.suffix().compare(QStringLiteral("exr"), Qt::CaseInsensitive) != 0) {
                qCritical() << "The full-screen menu test requires an EXR image" << fullscreenFixture;
                return false;
            }
            initialDirectory = fixture.absolutePath();
            displayMode = QStringLiteral("grid");
            lastMainWindowStateWasMaximized = (fullscreenVisibility == QWindow::Maximized);
            appSettings.setAutomaticUpdateChecks(false);
        }
        return true;
    };

    if (!workspaceTestDir.isEmpty()) {
        hooks.runShortCircuit = [](mvpview::ImageLoader& loader, const QString& initialDirectory) -> int {
            mvpview::BrowseWorkspaceController controller(&loader, initialDirectory, true);
            return mvpview::testWorkspaceFiles(controller);
        };
    }

    if (!fullscreenTestDir.isEmpty()) {
        hooks.onWorkspaceWindowShown = [&](QGuiApplication& app,
                                           QQuickWindow& mainWindow,
                                           mvpview::AppSettings& appSettings) {
            QTimer::singleShot(0, &app, [&app, &appSettings, &mainWindow, fullscreenVisibility, fullscreenFixture] {
                app.exit(mvpview::testFullScreenMenu(mainWindow, fullscreenVisibility, fullscreenFixture, appSettings));
            });
        };
    }

    if (viewerStandbyProfile) {
        hooks.onViewerCreated = [](mvpview::StandaloneViewer& viewer) {
            QObject::connect(&viewer, &mvpview::StandaloneViewer::sessionImageDrawn, &viewer, [&viewer] {
                // Give the automatic full-resolution upgrade a chance to run before closing.
                QTimer::singleShot(650, &viewer, &mvpview::StandaloneViewer::close);
            });
        };
    }

    if (!viewerTestDir.isEmpty()) {
        hooks.beforeEventLoop = [&](QGuiApplication& app,
                                    const std::function<mvpview::StandaloneViewer&()>& ensureViewer,
                                    mvpview::ImageLoader& loader,
                                    mvpview::AppSettings& appSettings) {
            if (viewerFixtures.isEmpty()) return;
            QTimer::singleShot(0, &app, [ensureViewer, &app, &loader, &appSettings, &viewerFixtures, &viewerTestMode] {
                auto& activeViewer = ensureViewer();
                const int result = viewerTestMode == QStringLiteral("standby")
                                       ? mvpview::testStandaloneViewerStandby(activeViewer, loader, appSettings, viewerFixtures)
                                       : mvpview::testStandaloneViewer(activeViewer, viewerFixtures, viewerTestMode);
                app.exit(result);
            });
        };
    }

    return mvpview::runLumenApplication(argc, argv, &hooks);
}
