#include "platform/full_screen_presentation_controller.h"

#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWindow>

#include <algorithm>

#ifdef Q_OS_MACOS
#include <QColor>
#include <QVariant>
#include <AppKit/AppKit.h>
#endif

namespace mvpview {

#ifdef Q_OS_MACOS
namespace {
int activePresentations = 0;
NSApplicationPresentationOptions previousOptions = NSApplicationPresentationDefault;
constexpr qint64 kMaxNativeFullScreenTransitionMs = 3000;

NSWindow* nativeWindowFor(QWindow* window) {
    if (!window || !window->handle() || QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return nil;
    }
    NSView* view = reinterpret_cast<NSView*>(window->winId());
    return view ? [view window] : nil;
}

bool hasNativeFullScreenStyleMask(NSWindow* nsWindow) {
    return nsWindow && (nsWindow.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

void setTrafficLightsAlphaImmediate(NSWindow* nsWindow, CGFloat alpha) {
    if (!nsWindow) return;
    const CGFloat target = std::clamp<CGFloat>(alpha, 0.0, 1.0);
    for (NSWindowButton type : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
        if (NSButton* button = [nsWindow standardWindowButton:type]) {
            button.alphaValue = target;
        }
    }
}

void syncNativeWindowBackground(NSWindow* nsWindow, QWindow* window) {
    if (!nsWindow || !window) return;
    const QColor color = window->property("color").value<QColor>();
    if (!color.isValid()) return;
    nsWindow.backgroundColor = [NSColor colorWithSRGBRed:color.redF()
                                                   green:color.greenF()
                                                    blue:color.blueF()
                                                   alpha:color.alphaF()];
}

void applyStandardTitlebarAppearance(NSWindow* nsWindow, QWindow* window) {
    if (!nsWindow) return;
    if (nsWindow.titlebarAppearsTransparent) nsWindow.titlebarAppearsTransparent = NO;
    if (nsWindow.titleVisibility != NSWindowTitleVisible) nsWindow.titleVisibility = NSWindowTitleVisible;
    if (nsWindow.titlebarSeparatorStyle != NSTitlebarSeparatorStyleAutomatic) {
        nsWindow.titlebarSeparatorStyle = NSTitlebarSeparatorStyleAutomatic;
    }
    nsWindow.movableByWindowBackground = NO;
    setTrafficLightsAlphaImmediate(nsWindow, 1.0);
    syncNativeWindowBackground(nsWindow, window);
}
} // namespace
#endif

FullScreenPresentationController::~FullScreenPresentationController() {
#ifdef Q_OS_MACOS
    clearNativeWindowObservers();
#endif
    setActive(false);
}

void FullScreenPresentationController::setWindow(QWindow* window) { window_ = window; }

void FullScreenPresentationController::detachWindow() {
#ifdef Q_OS_MACOS
    clearNativeWindowObservers();
    borderlessFullScreen_ = false;
    hasSavedFrame_ = false;
    setActive(false);
#endif
    window_.clear();
}

#ifdef Q_OS_MACOS
void FullScreenPresentationController::clearNativeWindowObservers() {
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    for (void*& token : nativeObservers_) {
        if (token) {
            id observer = static_cast<id>(token);
            token = nullptr;
            [center removeObserver:observer];
            [observer release];
        }
    }
    observedNativeWindow_ = nullptr;
    nativeTransition_ = NativeTransition::None;
    inWillEnterNotification_ = false;
    pendingExitNativeSystemFullScreen_ = false;
    nativeTransitionTimer_.invalidate();
}

void FullScreenPresentationController::reconcileNativeTransition(QWindow* window) const {
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow || observedNativeWindow_ != nsWindow) return;
    if (nativeTransition_ == NativeTransition::None) return;
    if (nativeTransition_ == NativeTransition::Entering &&
        !inWillEnterNotification_ &&
        !hasNativeFullScreenStyleMask(nsWindow)) {
        // AppKit sets NSWindowStyleMaskFullScreen synchronously when entering and clears it
        // immediately if the Space transition fails (windowDidFailToEnterFullScreen:).
        nativeTransition_ = NativeTransition::None;
        nativeTransitionTimer_.invalidate();
        return;
    }
    if (nativeTransitionTimer_.isValid() &&
        nativeTransitionTimer_.elapsed() > kMaxNativeFullScreenTransitionMs) {
        nativeTransition_ = NativeTransition::None;
        nativeTransitionTimer_.invalidate();
    }
}

void FullScreenPresentationController::observeNativeWindow(void* rawWindow) {
    NSWindow* nsWindow = static_cast<NSWindow*>(rawWindow);
    if (!nsWindow) {
        clearNativeWindowObservers();
        return;
    }
    if (observedNativeWindow_ == rawWindow) return;
    clearNativeWindowObservers();
    observedNativeWindow_ = rawWindow;

    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    const QPointer<FullScreenPresentationController> self(this);
    auto addObserver = [&](std::size_t slot, NSNotificationName name, void (^block)(NSNotification*)) {
        id observer = [center addObserverForName:name object:nsWindow queue:nil usingBlock:block];
        nativeObservers_[slot] = [observer retain];
    };

    addObserver(0, NSWindowWillEnterFullScreenNotification, ^(NSNotification* note) {
        if (!self) return;
        self->inWillEnterNotification_ = true;
        self->nativeTransition_ = NativeTransition::Entering;
        self->pendingExitNativeSystemFullScreen_ = false;
        self->nativeTransitionTimer_.restart();
        self->borderlessFullScreen_ = false;
        self->hasSavedFrame_ = false;
        self->setActive(false);
        setTrafficLightsAlphaImmediate(static_cast<NSWindow*>(note.object), 1.0);
        emit self->nativeSystemFullScreenChanged(true);
        self->inWillEnterNotification_ = false;
    });
    addObserver(1, NSWindowDidEnterFullScreenNotification, ^(NSNotification* note) {
        if (!self) return;
        self->nativeTransition_ = NativeTransition::None;
        self->nativeTransitionTimer_.invalidate();
        self->borderlessFullScreen_ = false;
        self->setActive(false);
        NSWindow* enteredWindow = static_cast<NSWindow*>(note.object);
        setTrafficLightsAlphaImmediate(enteredWindow, 1.0);
        emit self->nativeSystemFullScreenChanged(true);
        if (self->pendingExitNativeSystemFullScreen_) {
            self->pendingExitNativeSystemFullScreen_ = false;
            QTimer::singleShot(0, self.data(), [self] {
                if (!self || self->window_.isNull()) return;
                self->exitNativeSystemFullScreen(self->window_.data());
            });
        }
    });
    addObserver(2, NSWindowWillExitFullScreenNotification, ^(NSNotification*) {
        if (!self) return;
        self->nativeTransition_ = NativeTransition::Exiting;
        self->pendingExitNativeSystemFullScreen_ = false;
        self->nativeTransitionTimer_.restart();
        emit self->nativeSystemFullScreenWillExit();
    });
    addObserver(3, NSWindowDidExitFullScreenNotification, ^(NSNotification*) {
        if (!self) return;
        self->nativeTransition_ = NativeTransition::None;
        self->pendingExitNativeSystemFullScreen_ = false;
        self->nativeTransitionTimer_.invalidate();
        emit self->nativeSystemFullScreenChanged(false);
    });
    addObserver(4, NSWindowDidResizeNotification, ^(NSNotification* note) {
        if (!self || self->nativeTransition_ != NativeTransition::Entering || self->inWillEnterNotification_) {
            return;
        }
        NSWindow* resizedWindow = static_cast<NSWindow*>(note.object);
        if (!hasNativeFullScreenStyleMask(resizedWindow)) {
            self->nativeTransition_ = NativeTransition::None;
            self->pendingExitNativeSystemFullScreen_ = false;
            self->nativeTransitionTimer_.invalidate();
            emit self->nativeSystemFullScreenChanged(false);
        }
    });
    addObserver(5, NSWindowWillCloseNotification, ^(NSNotification*) {
        if (!self) return;
        self->nativeTransition_ = NativeTransition::None;
        self->pendingExitNativeSystemFullScreen_ = false;
        self->nativeTransitionTimer_.invalidate();
        self->borderlessFullScreen_ = false;
        self->hasSavedFrame_ = false;
        self->setActive(false);
        self->clearNativeWindowObservers();
    });
}
#endif

bool FullScreenPresentationController::isBorderlessFullScreen() const {
#ifdef Q_OS_MACOS
    return borderlessFullScreen_;
#else
    return false;
#endif
}

bool FullScreenPresentationController::isNativeSystemFullScreen(QWindow* window) const {
#ifdef Q_OS_MACOS
    return hasNativeFullScreenStyleMask(nativeWindowFor(window));
#else
    Q_UNUSED(window);
    return false;
#endif
}

bool FullScreenPresentationController::isNativeFullScreenTransitioning(QWindow* window) const {
#ifdef Q_OS_MACOS
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow || observedNativeWindow_ != nsWindow) return false;
    reconcileNativeTransition(window);
    return nativeTransition_ != NativeTransition::None;
#else
    Q_UNUSED(window);
    return false;
#endif
}

void FullScreenPresentationController::configureStandardViewerWindow(QWindow* window) {
#ifdef Q_OS_MACOS
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow) return;
    window_ = window;
    observeNativeWindow(nsWindow);
    // AppKit throws NSGenericException if setStyleMask: adds or clears NSWindowStyleMaskFullScreen
    // outside a native Space full-screen transition.
    if (!hasNativeFullScreenStyleMask(nsWindow) && !isNativeFullScreenTransitioning(window)) {
        const NSWindowStyleMask desiredMask =
            NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
            NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        if (nsWindow.styleMask != desiredMask) {
            nsWindow.styleMask = desiredMask;
        }
    }
    applyStandardTitlebarAppearance(nsWindow, window);
#else
    Q_UNUSED(window);
#endif
}

void FullScreenPresentationController::syncViewerBackgroundColor(QWindow* window) {
#ifdef Q_OS_MACOS
    syncNativeWindowBackground(nativeWindowFor(window), window);
#else
    Q_UNUSED(window);
#endif
}

bool FullScreenPresentationController::enterNativeBorderlessFullScreen(QWindow* window) {
#ifdef Q_OS_MACOS
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow) return false;
    window_ = window;
    observeNativeWindow(nsWindow);
    if (borderlessFullScreen_) return true;
    if (hasNativeFullScreenStyleMask(nsWindow) || isNativeFullScreenTransitioning(window)) {
        return false;
    }
    const NSRect currentFrame = nsWindow.frame;
    savedFrameX_ = currentFrame.origin.x;
    savedFrameY_ = currentFrame.origin.y;
    savedFrameW_ = currentFrame.size.width;
    savedFrameH_ = currentFrame.size.height;
    hasSavedFrame_ = true;
    borderlessFullScreen_ = true;

    setActive(true);
    if (nsWindow.toolbar) nsWindow.toolbar = nil;
    nsWindow.titleVisibility = NSWindowTitleHidden;
    nsWindow.styleMask = NSWindowStyleMaskBorderless;
    NSScreen* screen = nsWindow.screen ? nsWindow.screen : [NSScreen mainScreen];
    if (screen) {
        [nsWindow setFrame:screen.frame display:YES];
    }
    [nsWindow makeKeyAndOrderFront:nil];
    return true;
#else
    Q_UNUSED(window);
    return false;
#endif
}

void FullScreenPresentationController::exitNativeBorderlessFullScreen(QWindow* window) {
#ifdef Q_OS_MACOS
    setActive(false);
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow) {
        borderlessFullScreen_ = false;
        hasSavedFrame_ = false;
        return;
    }
    window_ = window;
    observeNativeWindow(nsWindow);
    if (!borderlessFullScreen_) return;
    if (hasNativeFullScreenStyleMask(nsWindow) || isNativeFullScreenTransitioning(window)) {
        borderlessFullScreen_ = false;
        hasSavedFrame_ = false;
        return;
    }
    configureStandardViewerWindow(window);
    if (hasSavedFrame_) {
        NSRect restore = NSMakeRect(savedFrameX_, savedFrameY_, savedFrameW_, savedFrameH_);
        hasSavedFrame_ = false;
        bool visibleOnAnyScreen = false;
        for (NSScreen* screen in [NSScreen screens]) {
            if (!NSIsEmptyRect(NSIntersectionRect(restore, screen.visibleFrame))) {
                visibleOnAnyScreen = true;
                break;
            }
        }
        if (!visibleOnAnyScreen) {
            NSScreen* fallback = nsWindow.screen ? nsWindow.screen : [NSScreen mainScreen];
            if (fallback) {
                const NSRect vf = fallback.visibleFrame;
                const CGFloat w = MIN(restore.size.width, vf.size.width);
                const CGFloat h = MIN(restore.size.height, vf.size.height);
                restore = NSMakeRect(vf.origin.x + (vf.size.width - w) * 0.5,
                                     vf.origin.y + (vf.size.height - h) * 0.5, w, h);
            }
        }
        [nsWindow setFrame:restore display:YES];
    }
    borderlessFullScreen_ = false;
    setTrafficLightsAlphaImmediate(nsWindow, 1.0);
    if (window->isVisible()) {
        [nsWindow makeKeyAndOrderFront:nil];
    }
#else
    Q_UNUSED(window);
#endif
}

bool FullScreenPresentationController::exitNativeSystemFullScreen(QWindow* window) {
#ifdef Q_OS_MACOS
    NSWindow* nsWindow = nativeWindowFor(window);
    if (!nsWindow) return false;
    window_ = window;
    observeNativeWindow(nsWindow);
    reconcileNativeTransition(window);
    if (nativeTransition_ == NativeTransition::Entering) {
        pendingExitNativeSystemFullScreen_ = true;
        return true;
    }
    if (nativeTransition_ == NativeTransition::Exiting) {
        return true;
    }
    if (!hasNativeFullScreenStyleMask(nsWindow)) {
        return false;
    }
    setActive(false);
    [nsWindow toggleFullScreen:nil];
    return true;
#else
    Q_UNUSED(window);
    return false;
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
            // Overhang only on an outer edge that does not touch another monitor so we
            // still avoid DWM independent-flip freezes without bleeding 1 px onto neighbors.
            int dl = -1, dt = -1, dr = 1, db = 1;
            const auto screens = QGuiApplication::screens();
            for (const QScreen* other : screens) {
                if (other == screen) continue;
                const QRect og = other->geometry();
                if (og.right() + 1 == bounds.left() && og.intersects(QRect(bounds.left() - 1, bounds.top(), 1, bounds.height()))) dl = 0;
                if (og.bottom() + 1 == bounds.top() && og.intersects(QRect(bounds.left(), bounds.top() - 1, bounds.width(), 1))) dt = 0;
                if (og.left() == bounds.right() + 1 && og.intersects(QRect(bounds.right() + 1, bounds.top(), 1, bounds.height()))) dr = 0;
                if (og.top() == bounds.bottom() + 1 && og.intersects(QRect(bounds.left(), bounds.bottom() + 1, bounds.width(), 1))) db = 0;
            }
            if (dl == 0 && dt == 0 && dr == 0 && db == 0) db = 1;
            window_->setGeometry(bounds.adjusted(dl, dt, dr, db));
        }
    }
#else
    Q_UNUSED(active);
#endif
}

} // namespace mvpview
