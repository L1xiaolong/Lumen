#pragma once

#include "diagnostics/diagnostics.h"
#include "diagnostics/diagnostics_controller.h"
#include "io/image_loader.h"
#include "qml/app_settings.h"

#include <QQmlApplicationEngine>

#include <memory>

class QGuiApplication;

namespace mvpview {

// Instantiable root context owning core application services (settings,
// diagnostics, image loader, and QML engine) so bootstrap and future
// multi-window workspaces avoid process-global static singletons.
class AppContext final {
  public:
    AppContext(QGuiApplication& app, diagnostics::Service& diagnosticService);
    ~AppContext();

    void initializeEngine();
    void shutdownEngine();
    void startDeferredStartupServices();

    [[nodiscard]] QGuiApplication& application() { return app_; }
    [[nodiscard]] diagnostics::Service& diagnosticService() { return diagnosticService_; }
    [[nodiscard]] AppSettings& settings() { return settings_; }
    [[nodiscard]] DiagnosticsController& diagnosticsController() { return diagnosticsController_; }
    [[nodiscard]] ImageLoader& imageLoader() { return loader_; }
    [[nodiscard]] QQmlApplicationEngine& engine() { return *engine_; }

  private:
    struct RuntimeResetGuard {
        ~RuntimeResetGuard();
    };

    RuntimeResetGuard runtimeResetGuard_;
    QGuiApplication& app_;
    diagnostics::Service& diagnosticService_;
    AppSettings settings_;
    DiagnosticsController diagnosticsController_;
    ImageLoader loader_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    bool startupServicesStarted_ = false;
};

} // namespace mvpview
