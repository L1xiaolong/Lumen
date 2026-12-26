#pragma once

#include <QObject>
#include <QPointer>
#include <QSize>
#ifdef Q_OS_MACOS
#include <QElapsedTimer>
#include <array>
#endif

class QWindow;

namespace mvpview {

class FullScreenPresentationController : public QObject {
    Q_OBJECT

public:
    ~FullScreenPresentationController() override;
    void setWindow(QWindow* window);
    void detachWindow();
    void configureFullBleedViewerWindow(QWindow* window);
    void syncViewerBackgroundColor(QWindow* window);
    void setNativeTrafficLightsAlpha(QWindow* window, qreal alpha);
    bool enterNativeBorderlessFullScreen(QWindow* window);
    void exitNativeBorderlessFullScreen(QWindow* window, bool hudVisible = true);
    bool exitNativeSystemFullScreen(QWindow* window);
    [[nodiscard]] bool isBorderlessFullScreen() const;
    [[nodiscard]] bool isNativeSystemFullScreen(QWindow* window) const;
    [[nodiscard]] bool isNativeFullScreenTransitioning(QWindow* window) const;
    [[nodiscard]] bool hasImmersiveTitlebar(QWindow* window) const;
    Q_INVOKABLE void prepare(QWindow* window);
    Q_INVOKABLE void setActive(bool active);

signals:
    void windowPrepared(QWindow* window);
    void nativeSystemFullScreenChanged(bool active);
    void nativeSystemFullScreenWillExit();

private:
#ifdef Q_OS_MACOS
    enum class NativeTransition { None, Entering, Exiting };
    void observeNativeWindow(void* nsWindow);
    void clearNativeWindowObservers();
    void reconcileNativeTransition(QWindow* window) const;
#endif
    // The window prepared for presentation; used by the Windows path to adjust geometry
    // once the platform has applied the fullscreen window state.
    QPointer<QWindow> window_;
#ifdef Q_OS_MACOS
    bool active_ = false;
    bool borderlessFullScreen_ = false;
    mutable NativeTransition nativeTransition_ = NativeTransition::None;
    bool inWillEnterNotification_ = false;
    bool pendingExitNativeSystemFullScreen_ = false;
    mutable QElapsedTimer nativeTransitionTimer_;
    void* observedNativeWindow_ = nullptr;
    std::array<void*, 6> nativeObservers_{};
    bool hasSavedFrame_ = false;
    double savedFrameX_ = 0;
    double savedFrameY_ = 0;
    double savedFrameW_ = 0;
    double savedFrameH_ = 0;
#endif
};

} // namespace mvpview
