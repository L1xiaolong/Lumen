#include "platform/macos_launch_probe.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QMetaObject>

#include <AppKit/AppKit.h>
#include <Carbon/Carbon.h>

#include <atomic>
#include <memory>
#include <utility>

namespace mvpview {

bool macosCurrentAppleEventOpensDocuments() {
    @autoreleasepool {
        NSAppleEventDescriptor* current =
            [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
        if (!current) return false;
        return current.eventClass == kCoreEventClass && current.eventID == kAEOpenDocuments;
    }
}

void notifyWhenMacosLaunchEventsDelivered(std::function<void()> callback) {
    if (!callback) return;
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return;
    }
    auto* app = QCoreApplication::instance();
    if (!app) return;

    auto deliver = [shared = std::make_shared<std::function<void()>>(std::move(callback))]() {
        if (auto* instance = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(
                instance,
                [shared]() {
                    if (auto fn = std::exchange(*shared, nullptr)) fn();
                },
                Qt::QueuedConnection);
        }
    };

    @autoreleasepool {
        if (NSApp && [NSApp isRunning]) {
            deliver();
            return;
        }
        auto fired = std::make_shared<std::atomic<bool>>(false);
        __block id observer = nil;
        observer = [[NSNotificationCenter defaultCenter]
            addObserverForName:NSApplicationDidFinishLaunchingNotification
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification* notification) {
            Q_UNUSED(notification);
            if (observer) {
                [[NSNotificationCenter defaultCenter] removeObserver:observer];
                observer = nil;
            }
            if (!fired->exchange(true)) {
                deliver();
            }
        }];
    }
}

} // namespace mvpview
