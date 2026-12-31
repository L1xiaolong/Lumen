#include "qml/app_context.h"

#include "io/default_image_decoder.h"
#include "qml/app_runtime.h"
#include "qml/icon_image_provider.h"
#include "qml/thumbnail_image_provider.h"

#include <QGuiApplication>
#include <QStyleHints>

namespace mvpview {

AppContext::AppContext(QGuiApplication& app, diagnostics::Service& diagnosticService)
    : app_(app),
      diagnosticService_(diagnosticService),
      settings_(&app),
      diagnosticsController_(diagnosticService),
      loader_(createDefaultImageDecoder()),
      engine_(std::make_unique<QQmlApplicationEngine>()) {
    const auto synchronizeNativeTheme = [this] {
        const auto scheme = settings_.theme() == QStringLiteral("system")
                                ? Qt::ColorScheme::Unknown
                                : settings_.darkTheme() ? Qt::ColorScheme::Dark
                                                        : Qt::ColorScheme::Light;
        app_.styleHints()->setColorScheme(scheme);
    };
    QObject::connect(&settings_, &AppSettings::themeChanged, &app_, synchronizeNativeTheme);
    synchronizeNativeTheme();

    QObject::connect(&settings_, &AppSettings::diagnosticsChanged, &app_, [this] {
        diagnosticService_.configure(settings_.loggingEnabled(),
                                     diagnostics::parseLevel(settings_.logLevel()));
    });

    loader_.preserveViewerPreviews(settings_.keepViewerRunning());
    QObject::connect(&settings_, &AppSettings::keepViewerRunningChanged, &loader_, [this] {
        loader_.preserveViewerPreviews(settings_.keepViewerRunning());
    });
}

AppContext::RuntimeResetGuard::~RuntimeResetGuard() {
    AppRuntime::instance()->reset();
}

AppContext::~AppContext() = default;

void AppContext::initializeEngine() {
    auto* runtime = AppRuntime::instance();
    runtime->setAppSettings(&settings_);
    runtime->setDiagnosticsController(&diagnosticsController_);
    engine_->addImageProvider(QStringLiteral("thumbnail"), new ThumbnailImageProvider(&loader_));
    engine_->addImageProvider(QStringLiteral("icons"), new IconImageProvider());
    QObject::connect(&settings_, &AppSettings::languageChanged, engine_.get(),
                     &QQmlApplicationEngine::retranslate);
    QObject::connect(&settings_, &AppSettings::languageChanged, &diagnosticsController_,
                     &DiagnosticsController::changed);
    QObject::connect(&settings_, &AppSettings::colorDisplayChanged, &loader_, [this] {
        diagnostics::event(diagnostics::Level::Info, diagnostics::settings(),
                           QStringLiteral("settings.color_display"),
                           {{"colorProfiles", settings_.applyEmbeddedColorProfiles()},
                            {"highBitDepth", settings_.preserveHighBitDepth()},
                            {"displayColorSpace", settings_.displayColorSpace()},
                            {"exifOrientation", settings_.honorExifOrientation()}},
                           true);
        loader_.clearCache();
    });
}

void AppContext::shutdownEngine() {
    engine_.reset();
}

void AppContext::startDeferredStartupServices() {
    if (startupServicesStarted_) return;
    startupServicesStarted_ = true;
    // Capture diagnosticService_ directly by pointer rather than [this]: the
    // crash-start worker thread is joined by ~Service() after AppContext unwinds.
    auto* service = &diagnosticService_;
    service->startCrashCaptureAsync({}, [service] {
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
                           QStringLiteral("crash_capture.started"),
                           diagnostics::startupContext({{"status", service->crashStatus()},
                                                        {"error", service->error()}}),
                           true);
    });
    settings_.startAutomaticUpdateCheck();
}

} // namespace mvpview
