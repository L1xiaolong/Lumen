#pragma once

#include <QVariantMap>

class QKeyEvent;

namespace mvpview {

// Portable Qt sequences. Qt represents the physical Command key as Ctrl on macOS.
[[nodiscard]] QVariantMap fileShortcutBindings();

// Normalizes the native Finder/Explorer trash gesture without exposing platform macros to UI
// windows and views. Text-editing focus remains a caller policy, not a platform concern.
[[nodiscard]] bool isPlatformTrashShortcut(const QKeyEvent* event);

// Keep standalone item views on the same file-deletion bindings as the main window.
[[nodiscard]] bool isItemViewTrashShortcut(const QKeyEvent* event);

} // namespace mvpview
