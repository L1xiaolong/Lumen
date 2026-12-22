#pragma once

#include "platform/full_screen_presentation_controller.h"

#include <QObject>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QWindow;

namespace mvpview {

class AppSettings;
class BrowseWorkspaceController;
class CompareController;
class FullScreenController;
class FullScreenPresentationController;
class ImageLoader;
class ImagePropertiesController;
class RawParametersController;

// Lazily instantiates secondary workspace controllers (Compare, FullScreen,
// Inspector Properties, RAW Parameters, and FullScreen Presentation) on first
// use so cold workspace startup constructs only BrowseWorkspaceController.
class WorkspaceServices final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(QObject* compareController READ compareController CONSTANT)
    Q_PROPERTY(QObject* imagePropertiesController READ imagePropertiesController CONSTANT)
    Q_PROPERTY(QObject* rawParametersController READ rawParametersController CONSTANT)
    Q_PROPERTY(QObject* fullScreenController READ fullScreenController CONSTANT)
    Q_PROPERTY(QObject* fullScreenPropertiesController READ fullScreenPropertiesController CONSTANT)
    Q_PROPERTY(QObject* fullScreenRawParametersController READ fullScreenRawParametersController CONSTANT)
    Q_PROPERTY(mvpview::FullScreenPresentationController* fullScreenPresentation READ fullScreenPresentation CONSTANT)

public:
    WorkspaceServices(ImageLoader* loader,
                      AppSettings* settings,
                      BrowseWorkspaceController* browseController,
                      std::function<void(QWindow*)> onPresentationWindowPrepared,
                      QObject* parent = nullptr);

    [[nodiscard]] QObject* compareController();
    [[nodiscard]] QObject* imagePropertiesController();
    [[nodiscard]] QObject* rawParametersController();
    [[nodiscard]] QObject* fullScreenController();
    [[nodiscard]] QObject* fullScreenPropertiesController();
    [[nodiscard]] QObject* fullScreenRawParametersController();
    [[nodiscard]] FullScreenPresentationController* fullScreenPresentation();

    Q_INVOKABLE void closeCompareSession();
    Q_INVOKABLE void closeFullScreenSession();
    Q_INVOKABLE void trimQmlEngineCache();
    Q_INVOKABLE QString currentFullScreenPath() const;
    Q_INVOKABLE bool fullScreenRawParametersRequired() const;

private:
    ImageLoader* loader_ = nullptr;
    AppSettings* settings_ = nullptr;
    QPointer<BrowseWorkspaceController> browseController_;
    std::function<void(QWindow*)> onPresentationWindowPrepared_;

    CompareController* compareController_ = nullptr;
    ImagePropertiesController* imagePropertiesController_ = nullptr;
    RawParametersController* rawParametersController_ = nullptr;
    FullScreenController* fullScreenController_ = nullptr;
    ImagePropertiesController* fullScreenPropertiesController_ = nullptr;
    RawParametersController* fullScreenRawParametersController_ = nullptr;
    FullScreenPresentationController* fullScreenPresentation_ = nullptr;
};

} // namespace mvpview
