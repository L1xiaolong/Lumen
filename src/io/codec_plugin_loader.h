#pragma once

#include <QLibrary>
#include <QString>

namespace mvpview {

// Resolves and lazily loads a Lumen codec/metadata runtime module from the
// packaged plugin directory (or build-tree fallback for unit tests).
// Loaded libraries intentionally remain mapped for process lifetime.
QFunctionPointer resolveCodecPluginSymbol(const char* pluginBaseName, const char* symbolName);

} // namespace mvpview
