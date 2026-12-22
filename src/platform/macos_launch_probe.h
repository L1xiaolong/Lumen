#pragma once

#include <functional>

namespace mvpview {

// Returns true when macOS is currently dispatching a launch-time Open Documents
// (kAEOpenDocuments / Finder double-click / "Open With") AppleEvent.
bool macosCurrentAppleEventOpensDocuments();

// Invokes callback on the Qt event loop right after AppKit completes initial
// launch AppleEvent delivery (NSApplicationDidFinishLaunchingNotification),
// allowing ordinary Dock/Spotlight launches to open the workspace immediately
// without waiting on a fixed timer.
void notifyWhenMacosLaunchEventsDelivered(std::function<void()> callback);

} // namespace mvpview
