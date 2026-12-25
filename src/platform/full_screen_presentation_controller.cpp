#include "platform/full_screen_presentation_controller.h"

#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#include <algorithm>

#ifdef Q_OS_MACOS
#include <AppKit/AppKit.h>
#endif

namespace mvpview {

#ifdef Q_OS_MACOS
namespace {
int activePresentations = 0;
NSApplicationPresentationOptions previousOptions = NSApplicationPresentationDefault;
}
#endif

FullScreenPresentationController::~FullScreenPresentationController() { setActive(false); }

void FullScreenPresentationController::setWindow(QWindow* window) { window_ = window; }

void FullScreenPresentationController::configureFullBleedViewerWindow(QWindow* window) {
#ifdef Q_OS_MACOS
    if (!window || QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    NSWindow* nsWindow = view ? [view window] : nil;
    if (!nsWindow) return;
    if (nsWindow.toolbar) nsWindow.toolbar = nil;
    nsWindow.styleMask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                         NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable |
                         NSWindowStyleMaskFullSizeContentView;
    nsWindow.titlebarAppearsTransparent = YES;
    nsWindow.titleVisibility = NSWindowTitleHidden;
    nsWindow.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
    nsWindow.movableByWindowBackground = NO;
#else
    Q_UNUSED(window);
#endif
}

void FullScreenPresentationController::setNativeTrafficLightsAlpha(QWindow* window, qreal alpha) {
#ifdef Q_OS_MACOS
    if (!window || QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    NSWindow* nsWindow = view ? [view window] : nil;
    if (!nsWindow) return;
    const CGFloat target = std::clamp<CGFloat>(alpha, 0.0, 1.0);
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext* context) {
        context.duration = target > 0.5 ? 0.16 : 0.28;
        for (NSWindowButton type : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
            if (NSButton* button = [nsWindow standardWindowButton:type]) {
                button.animator.alphaValue = target;
            }
        }
    }];
#else
    Q_UNUSED(window);
    Q_UNUSED(alpha);
#endif
}

void FullScreenPresentationController::enterNativeBorderlessFullScreen(QWindow* window) {
#ifdef Q_OS_MACOS
    if (!window || QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    NSWindow* nsWindow = view ? [view window] : nil;
    if (!nsWindow) return;
    const NSRect currentFrame = nsWindow.frame;
    savedFrameX_ = currentFrame.origin.x;
    savedFrameY_ = currentFrame.origin.y;
    savedFrameW_ = currentFrame.size.width;
    savedFrameH_ = currentFrame.size.height;
    hasSavedFrame_ = true;

    setActive(true);
    if (nsWindow.toolbar) nsWindow.toolbar = nil;
    nsWindow.titleVisibility = NSWindowTitleHidden;
    nsWindow.styleMask = NSWindowStyleMaskBorderless;
    NSScreen* screen = nsWindow.screen ? nsWindow.screen : [NSScreen mainScreen];
    if (screen) {
        [nsWindow setFrame:screen.frame display:YES];
    }
    [nsWindow makeKeyAndOrderFront:nil];
#else
    Q_UNUSED(window);
#endif
}

void FullScreenPresentationController::exitNativeBorderlessFullScreen(QWindow* window, bool hudVisible) {
#ifdef Q_OS_MACOS
    setActive(false);
    if (!window || QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    NSWindow* nsWindow = view ? [view window] : nil;
    if (!nsWindow) return;
    configureFullBleedViewerWindow(window);
    if (hasSavedFrame_) {
        const NSRect restore = NSMakeRect(savedFrameX_, savedFrameY_, savedFrameW_, savedFrameH_);
        hasSavedFrame_ = false;
        [nsWindow setFrame:restore display:YES];
    }
    for (NSWindowButton type : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
        if (NSButton* button = [nsWindow standardWindowButton:type]) {
            button.alphaValue = hudVisible ? 1.0 : 0.0;
        }
    }
    [nsWindow makeKeyAndOrderFront:nil];
#else
    Q_UNUSED(window);
    Q_UNUSED(hudVisible);
#endif
}

void FullScreenPresentationController::prepare(QWindow* window) {
    window_ = window;
    if (!window) return;
    QScreen* screen = window->screen();
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (screen) {
        const QRect bounds = screen->geometry();
        window->setGeometry(bounds);
        // Cocoa can constrain the initial native window rectangle when Qt creates the surface.
        // Reapply the exact screen bounds through Qt before showing the window.
        window->create();
        window->setGeometry(bounds);
    } else {
        window->create();
    }
    emit windowPrepared(window);
}

void FullScreenPresentationController::setActive(bool active) {
#ifdef Q_OS_MACOS
    if (active_ == active || QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
    active_ = active;
    if (!active_) {
        if (--activePresentations == 0) NSApp.presentationOptions = previousOptions;
        return;
    }
    if (activePresentations++ != 0) return;

    // Qt owns the viewer window and its input. The app-level presentation options only hide
    // the system bars while the borderless viewer is open in the current Space.
    previousOptions = NSApp.presentationOptions;
    NSApp.presentationOptions =
        (previousOptions & ~(NSApplicationPresentationAutoHideDock |
                              NSApplicationPresentationAutoHideMenuBar)) |
        NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar;
#elif defined(Q_OS_WIN)
    // A borderless window that exactly matches the monitor rectangle makes the DWM engage
    // its fullscreen optimization (independent flip). In that mode this window's OpenGL
    // presents stop reaching the composition, and the viewer froze on its first frame
    // until an occlusion or resize broke the optimization. Qt applies the monitor
    // rectangle while entering the fullscreen window state, which still covers the
    // taskbar; overhang the monitor by a pixel on each side right after that so the
    // window stays in ordinary composited presentation. The screen clips the extra
    // pixels away, so the visible result is identical.
    if (active && !window_.isNull()) {
        QScreen* screen = window_->screen();
        if (!screen) screen = QGuiApplication::primaryScreen();
        if (screen) {
            const QRect bounds = screen->geometry();
            window_->setGeometry(bounds.adjusted(-1, -1, 1, 1));
        }
    }
#else
    Q_UNUSED(active);
#endif
}

} // namespace mvpview
