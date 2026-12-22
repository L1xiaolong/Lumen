#include "qml/app_runtime.h"

namespace mvpview {

AppRuntime::AppRuntime(QObject* parent) : QObject(parent) {}

AppRuntime* AppRuntime::instance() {
    static AppRuntime* s_instance = new AppRuntime();
    return s_instance;
}

AppRuntime* AppRuntime::create(QQmlEngine* qmlEngine, QJSEngine* jsEngine) {
    Q_UNUSED(qmlEngine)
    Q_UNUSED(jsEngine)
    auto* runtime = instance();
    QJSEngine::setObjectOwnership(runtime, QJSEngine::CppOwnership);
    return runtime;
}

void AppRuntime::setAppSettings(AppSettings* settings) {
    if (appSettings_ == settings) return;
    appSettings_ = settings;
    emit changed();
}

void AppRuntime::setDiagnosticsController(DiagnosticsController* diagnostics) {
    if (diagnosticsController_ == diagnostics) return;
    diagnosticsController_ = diagnostics;
    emit changed();
}

void AppRuntime::setWindowChrome(WindowChromeController* chrome) {
    if (windowChrome_ == chrome) return;
    windowChrome_ = chrome;
    emit changed();
}

void AppRuntime::setBrowseController(BrowseWorkspaceController* browse) {
    if (browseController_ == browse) return;
    browseController_ = browse;
    emit changed();
}

void AppRuntime::setWorkspaceServices(WorkspaceServices* services) {
    if (workspaceServices_ == services) return;
    workspaceServices_ = services;
    emit changed();
}

void AppRuntime::setStandaloneViewer(StandaloneViewer* viewer) {
    if (standaloneViewer_ == viewer) return;
    standaloneViewer_ = viewer;
    emit changed();
}

void AppRuntime::setInitialComparePaths(const QStringList& paths) {
    if (initialComparePaths_ == paths) return;
    initialComparePaths_ = paths;
    emit changed();
}

void AppRuntime::setInitialFullScreenPaths(const QStringList& paths) {
    if (initialFullScreenPaths_ == paths) return;
    initialFullScreenPaths_ = paths;
    emit changed();
}

void AppRuntime::setShowSettingsOnStartup(bool show, int section) {
    if (showSettingsOnStartup_ == show && settingsStartupSection_ == section) return;
    showSettingsOnStartup_ = show;
    settingsStartupSection_ = section;
    emit changed();
}

void AppRuntime::setUiTestSynchronousStartup(bool sync) {
    if (uiTestSynchronousStartup_ == sync) return;
    uiTestSynchronousStartup_ = sync;
    emit changed();
}

void AppRuntime::reset() {
    appSettings_.clear();
    diagnosticsController_.clear();
    windowChrome_.clear();
    browseController_.clear();
    workspaceServices_.clear();
    standaloneViewer_.clear();
    initialComparePaths_.clear();
    initialFullScreenPaths_.clear();
    showSettingsOnStartup_ = false;
    settingsStartupSection_ = 0;
    uiTestSynchronousStartup_ = false;
    emit changed();
}

} // namespace mvpview
