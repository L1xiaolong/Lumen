#pragma once

#include <QVariantMap>

namespace mvpview {

// Portable Qt sequences. Qt represents the physical Command key as Ctrl on macOS.
[[nodiscard]] QVariantMap fileShortcutBindings();

} // namespace mvpview
