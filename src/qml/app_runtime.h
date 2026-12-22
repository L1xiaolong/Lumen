#pragma once

#include "diagnostics/diagnostics_controller.h"
#include "platform/full_screen_presentation_controller.h"
#include "qml/app_settings.h"
#include "qml/browse_workspace_controller.h"
#include "qml/standalone_viewer.h"
#include "qml/window_chrome_controller.h"
#include "qml/workspace_services.h"

#include <QJSEngine>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace mvpview {

// Expose DiagnosticsController (from mvpview_diagnostics) to QML as a typed
// uncreatable element without linking QtQml into the diagnostics library.
struct DiagnosticsControllerForeign {
    Q_GADGET
    QML_FOREIGN(mvpview::DiagnosticsController)
    QML_NAMED_ELEMENT(DiagnosticsController)
    QML_UNCREATABLE("Managed by C++")
};

struct FullScreenPresentationControllerForeign {
    Q_GADGET
    QML_FOREIGN(mvpview::FullScreenPresentationController)
    QML_NAMED_ELEMENT(FullScreenPresentationController)
    QML_UNCREATABLE("Managed by C++")
};

// Typed QML singleton exposing application-wide services and launch parameters,
// replacing untyped QQmlContext::setContextProperty() bindings.
class AppRuntime final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(mvpview::AppSettings* appSettings READ appSettings NOTIFY changed)
    Q_PROPERTY(mvpview::DiagnosticsController* diagnosticsController READ diagnosticsController NOTIFY changed)
    Q_PROPERTY(mvpview::WindowChromeController* windowChrome READ windowChrome NOTIFY changed)
    Q_PROPERTY(mvpview::BrowseWorkspaceController* browseController READ browseController NOTIFY changed)
    Q_PROPERTY(mvpview::WorkspaceServices* workspaceServices READ workspaceServices NOTIFY changed)
    Q_PROPERTY(mvpview::StandaloneViewer* standaloneViewer READ standaloneViewer NOTIFY changed)
    Q_PROPERTY(QStringList initialComparePaths READ initialComparePaths NOTIFY changed)
    Q_PROPERTY(QStringList initialFullScreenPaths READ initialFullScreenPaths NOTIFY changed)
    Q_PROPERTY(bool showSettingsOnStartup READ showSettingsOnStartup NOTIFY changed)
    Q_PROPERTY(int settingsStartupSection READ settingsStartupSection NOTIFY changed)
    Q_PROPERTY(bool uiTestSynchronousStartup READ uiTestSynchronousStartup NOTIFY changed)

  public:
    static AppRuntime* instance();
    static AppRuntime* create(QQmlEngine* qmlEngine, QJSEngine* jsEngine);

    [[nodiscard]] AppSettings* appSettings() const { return appSettings_.data(); }
    [[nodiscard]] DiagnosticsController* diagnosticsController() const { return diagnosticsController_.data(); }
    [[nodiscard]] WindowChromeController* windowChrome() const { return windowChrome_.data(); }
    [[nodiscard]] BrowseWorkspaceController* browseController() const { return browseController_.data(); }
    [[nodiscard]] WorkspaceServices* workspaceServices() const { return workspaceServices_.data(); }
    [[nodiscard]] StandaloneViewer* standaloneViewer() const { return standaloneViewer_.data(); }
    [[nodiscard]] QStringList initialComparePaths() const { return initialComparePaths_; }
    [[nodiscard]] QStringList initialFullScreenPaths() const { return initialFullScreenPaths_; }
    [[nodiscard]] bool showSettingsOnStartup() const { return showSettingsOnStartup_; }
    [[nodiscard]] int settingsStartupSection() const { return settingsStartupSection_; }
    [[nodiscard]] bool uiTestSynchronousStartup() const { return uiTestSynchronousStartup_; }

    void setAppSettings(AppSettings* settings);
    void setDiagnosticsController(DiagnosticsController* diagnostics);
    void setWindowChrome(WindowChromeController* chrome);
    void setBrowseController(BrowseWorkspaceController* browse);
    void setWorkspaceServices(WorkspaceServices* services);
    void setStandaloneViewer(StandaloneViewer* viewer);
    void setInitialComparePaths(const QStringList& paths);
    void setInitialFullScreenPaths(const QStringList& paths);
    void setShowSettingsOnStartup(bool show, int section);
    void setUiTestSynchronousStartup(bool sync);
    void reset();

  signals:
    void changed();

  private:
    explicit AppRuntime(QObject* parent = nullptr);

    QPointer<AppSettings> appSettings_;
    QPointer<DiagnosticsController> diagnosticsController_;
    QPointer<WindowChromeController> windowChrome_;
    QPointer<BrowseWorkspaceController> browseController_;
    QPointer<WorkspaceServices> workspaceServices_;
    QPointer<StandaloneViewer> standaloneViewer_;
    QStringList initialComparePaths_;
    QStringList initialFullScreenPaths_;
    bool showSettingsOnStartup_ = false;
    int settingsStartupSection_ = 0;
    bool uiTestSynchronousStartup_ = false;
};

} // namespace mvpview
