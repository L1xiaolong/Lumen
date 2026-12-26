#include "qml/workspace_services.h"

#include "platform/full_screen_presentation_controller.h"
#include "qml/app_settings.h"
#include "qml/browse_workspace_controller.h"
#include "qml/compare_controller.h"
#include "qml/full_screen_controller.h"
#include "qml/image_properties_controller.h"
#include "qml/raw_parameters_controller.h"

#include <QQmlEngine>

#include <utility>

namespace mvpview {

WorkspaceServices::WorkspaceServices(ImageLoader* loader,
                                     AppSettings* settings,
                                     BrowseWorkspaceController* browseController,
                                     std::function<void(QWindow*)> onPresentationWindowPrepared,
                                     QObject* parent)
    : QObject(parent),
      loader_(loader),
      settings_(settings),
      browseController_(browseController),
      onPresentationWindowPrepared_(std::move(onPresentationWindowPrepared)) {}

QObject* WorkspaceServices::compareController() {
    if (!compareController_) {
        compareController_ = new CompareController(loader_, this);
        if (settings_) {
            connect(settings_, &AppSettings::colorDisplayChanged,
                    compareController_, &CompareController::reload);
            connect(settings_, &AppSettings::languageChanged,
                    compareController_, &CompareController::retranslate);
        }
    }
    return compareController_;
}

QObject* WorkspaceServices::imagePropertiesController() {
    if (!imagePropertiesController_) {
        imagePropertiesController_ = new ImagePropertiesController(loader_, this);
        if (settings_) {
            connect(settings_, &AppSettings::languageChanged,
                    imagePropertiesController_, &ImagePropertiesController::retranslate);
        }
    }
    return imagePropertiesController_;
}

QObject* WorkspaceServices::rawParametersController() {
    if (!rawParametersController_) {
        rawParametersController_ = new RawParametersController(loader_, this);
    }
    return rawParametersController_;
}

QObject* WorkspaceServices::fullScreenController() {
    if (!fullScreenController_) {
        fullScreenController_ = new FullScreenController(loader_, this);
        if (settings_) {
            connect(settings_, &AppSettings::colorDisplayChanged,
                    fullScreenController_, &FullScreenController::reload);
            connect(settings_, &AppSettings::languageChanged,
                    fullScreenController_, &FullScreenController::retranslate);
        }
        if (browseController_) {
            connect(fullScreenController_, &FullScreenController::filesystemChanged,
                    browseController_, &BrowseWorkspaceController::refreshAll);
        }
    }
    return fullScreenController_;
}

QObject* WorkspaceServices::fullScreenPropertiesController() {
    if (!fullScreenPropertiesController_) {
        fullScreenPropertiesController_ = new ImagePropertiesController(loader_, this);
        if (settings_) {
            connect(settings_, &AppSettings::languageChanged,
                    fullScreenPropertiesController_, &ImagePropertiesController::retranslate);
        }
    }
    return fullScreenPropertiesController_;
}

QObject* WorkspaceServices::fullScreenRawParametersController() {
    if (!fullScreenRawParametersController_) {
        fullScreenRawParametersController_ = new RawParametersController(loader_, this);
    }
    return fullScreenRawParametersController_;
}

FullScreenPresentationController* WorkspaceServices::fullScreenPresentation() {
    if (!fullScreenPresentation_) {
        fullScreenPresentation_ = new FullScreenPresentationController();
        fullScreenPresentation_->setParent(this);
        if (onPresentationWindowPrepared_) {
            connect(fullScreenPresentation_, &FullScreenPresentationController::windowPrepared,
                    this, [cb = onPresentationWindowPrepared_](QWindow* window) {
                        cb(window);
                    });
        }
    }
    return fullScreenPresentation_;
}

void WorkspaceServices::closeCompareSession() {
    if (!compareController_) return;
    compareController_->setHoldCandidate(false);
    compareController_->closeSession();
}

void WorkspaceServices::closeFullScreenSession() {
    if (!fullScreenController_) return;
    fullScreenController_->closeSession();
}

void WorkspaceServices::trimQmlEngineCache() {
    if (auto* engine = qmlEngine(this)) {
        engine->trimComponentCache();
    }
}

QString WorkspaceServices::currentFullScreenPath() const {
    return fullScreenController_ ? fullScreenController_->currentPath() : QString{};
}

bool WorkspaceServices::fullScreenRawParametersRequired() const {
    return fullScreenController_ && fullScreenController_->rawParametersRequired();
}

} // namespace mvpview
