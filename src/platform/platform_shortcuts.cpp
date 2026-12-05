#include "platform/platform_shortcuts.h"

#include <QKeyEvent>
#include <QKeySequence>
#include <QStringList>

namespace mvpview {

QVariantMap fileShortcutBindings() {
#if defined(Q_OS_MACOS)
    return {
        {"trash", QStringList{"Ctrl+Backspace", "Ctrl+Delete"}},
        {"rename", QStringList{"Return"}},
        {"open", QStringList{"Ctrl+O", "Ctrl+Down"}},
        {"properties", QStringList{"Ctrl+I"}},
        {"parentFolder", QStringList{"Ctrl+Up"}},
        {"back", QStringList{"Ctrl+["}},
        {"forward", QStringList{"Ctrl+]"}},
        {"location", QStringList{"Ctrl+Shift+G"}},
        {"moveHere", QStringList{"Ctrl+Alt+V"}},
        {"findAlternatives", QStringList{}},
        {"refresh", QStringList{"Ctrl+R"}},
    };
#else
    return {
        {"trash", QStringList{"Delete", "Ctrl+D"}},
        {"rename", QStringList{"F2"}},
        {"open", QStringList{"Return", "Enter"}},
        {"properties", QStringList{"Alt+Return", "Alt+Enter"}},
        {"parentFolder", QStringList{"Alt+Up"}},
        {"back", QStringList{"Alt+Left", "Backspace", "Back"}},
        {"forward", QStringList{"Alt+Right", "Forward"}},
        {"location", QStringList{"Alt+D", "Ctrl+L"}},
        {"moveHere", QStringList{}},
        {"findAlternatives", QStringList{"Ctrl+E", "F3"}},
        {"refresh", QStringList{"F5", "Ctrl+R"}},
    };
#endif
}

bool isPlatformTrashShortcut(const QKeyEvent* event) {
    if (!event) {
        return false;
    }
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const auto key = QKeySequence(QKeyCombination(modifiers, static_cast<Qt::Key>(event->key())));
    const auto bindings = fileShortcutBindings().value(QStringLiteral("trash")).toStringList();
    for (const QString& binding : bindings) {
        if (key == QKeySequence::fromString(binding, QKeySequence::PortableText)) return true;
    }
    return false;
}

bool isItemViewTrashShortcut(const QKeyEvent* event) {
    return isPlatformTrashShortcut(event);
}

} // namespace mvpview
