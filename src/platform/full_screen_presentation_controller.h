#pragma once

#include <QObject>
#include <QPointer>
#include <QSize>

class QWindow;

namespace mvpview {

class FullScreenPresentationController : public QObject {
    Q_OBJECT

public:
    ~FullScreenPresentationController() override;
    void setWindow(QWindow* window);
    void configureFullBleedViewerWindow(QWindow* window);
    void setNativeTrafficLightsAlpha(QWindow* window, qreal alpha);
    void enterNativeBorderlessFullScreen(QWindow* window);
    void exitNativeBorderlessFullScreen(QWindow* window, bool hudVisible = true);
    Q_INVOKABLE void prepare(QWindow* window);
    Q_INVOKABLE void setActive(bool active);

signals:
    void windowPrepared(QWindow* window);

private:
    // The window prepared for presentation; used by the Windows path to adjust geometry
    // once the platform has applied the fullscreen window state.
    QPointer<QWindow> window_;
#ifdef Q_OS_MACOS
    bool active_ = false;
    bool hasSavedFrame_ = false;
    double savedFrameX_ = 0;
    double savedFrameY_ = 0;
    double savedFrameW_ = 0;
    double savedFrameH_ = 0;
#endif
};

} // namespace mvpview
