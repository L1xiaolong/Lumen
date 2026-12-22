#include "qml/shortcut_manager.h"

#include "platform/platform_shortcuts.h"
#include "qml/preferences_store.h"

#include <QKeySequence>

namespace mvpview {
namespace {

struct ShortcutDefinition {
    const char* id;
    const char* defaultSequence;
};

constexpr ShortcutDefinition kShortcutDefinitions[] = {
    {"openFolder", "Ctrl+O"},      {"find", "Ctrl+F"}, {"settings", "Ctrl+,"},
#ifdef Q_OS_MACOS
    {"toggleNavigator", "Ctrl+Alt+S"}, {"compare", "C"}, {"rename", "Return"},
#else
    {"toggleNavigator", "Ctrl+B"}, {"compare", "C"},   {"rename", "F2"},
#endif
    {"newFolder", "Ctrl+Shift+N"},
};

bool shortcutsOverlap(const QString& first, const QString& second) {
    const auto a = QKeySequence::fromString(first, QKeySequence::PortableText);
    const auto b = QKeySequence::fromString(second, QKeySequence::PortableText);
    return a.matches(b) != QKeySequence::NoMatch || b.matches(a) != QKeySequence::NoMatch;
}

bool isReservedShortcut(const QString& sequence, const QString& action) {
    for (const auto key : {QKeySequence::Copy, QKeySequence::Cut, QKeySequence::Paste,
                           QKeySequence::Undo, QKeySequence::Redo, QKeySequence::SelectAll}) {
        for (const auto& binding : QKeySequence::keyBindings(key)) {
            if (shortcutsOverlap(sequence, binding.toString(QKeySequence::PortableText))) {
                return true;
            }
        }
    }
    for (const auto* binding : {"F", "1", "B", "F5", "F6", "Ctrl+D", "Ctrl+Shift+Z", "Ctrl+Y",
                                "Esc", "Tab", "Backtab", "Space", "Left", "Right", "Up", "Down",
                                "Home", "End", "PgUp", "PgDown"}) {
        if (shortcutsOverlap(sequence, QLatin1String(binding))) {
            return true;
        }
    }
    if (shortcutsOverlap(sequence, QStringLiteral("M")) ||
        (action != QStringLiteral("compare") && shortcutsOverlap(sequence, QStringLiteral("C")))) {
        return true;
    }
    static const auto fileBindings = fileShortcutBindings();
    for (auto it = fileBindings.cbegin(); it != fileBindings.cend(); ++it) {
        if (it.key() == QStringLiteral("rename")) continue;
        for (const QString& binding : it.value().toStringList()) {
            if (action == QStringLiteral("openFolder") && sequence == QStringLiteral("Ctrl+O") &&
                binding == sequence) {
                continue;
            }
            if (shortcutsOverlap(sequence, binding)) return true;
        }
    }
    return false;
}

const ShortcutDefinition* findDefinition(const QString& action) {
    for (const auto& definition : kShortcutDefinitions) {
        if (action == QLatin1String(definition.id)) return &definition;
    }
    return nullptr;
}

} // namespace

void ShortcutManager::loadFromSettings(QSettings& settings) {
    shortcuts_.clear();
    for (const auto& definition : kShortcutDefinitions) {
        const QString action = QLatin1String(definition.id);
        const QString key = QLatin1String(PreferencesStore::Keys::kShortcutPrefix) + action;
        const QString stored =
            settings.value(key, QLatin1String(definition.defaultSequence)).toString();
        const QString norm = normalized(stored);
        shortcuts_.insert(action, (norm.isEmpty() || isReservedShortcut(norm, action))
                                      ? QLatin1String(definition.defaultSequence)
                                      : norm);
    }

    bool repaired = true;
    while (repaired) {
        repaired = false;
        for (const auto& first : kShortcutDefinitions) {
            for (const auto& second : kShortcutDefinitions) {
                if (QString::fromLatin1(first.id) >= QString::fromLatin1(second.id) ||
                    !shortcutsOverlap(shortcuts_.value(QLatin1String(first.id)),
                                      shortcuts_.value(QLatin1String(second.id)))) {
                    continue;
                }
                for (const auto* definition : {&first, &second}) {
                    const QString action = QLatin1String(definition->id);
                    const QString fallback = QLatin1String(definition->defaultSequence);
                    if (shortcuts_.value(action) != fallback) {
                        shortcuts_.insert(action, fallback);
                        repaired = true;
                    }
                }
            }
        }
    }

    for (const auto& definition : kShortcutDefinitions) {
        const QString action = QLatin1String(definition.id);
        const QString key = QLatin1String(PreferencesStore::Keys::kShortcutPrefix) + action;
        if (settings.contains(key) && settings.value(key).toString() != shortcuts_.value(action)) {
            settings.setValue(key, shortcuts_.value(action));
        }
    }
}

QVariantList ShortcutManager::entries() const {
    QVariantList result;
    for (const auto& definition : kShortcutDefinitions) {
        const QString action = QLatin1String(definition.id);
        const QString sequence = shortcutFor(action);
        const QString defaultSequence = QLatin1String(definition.defaultSequence);
        result.push_back(QVariantMap{
            {QStringLiteral("id"), action},
            {QStringLiteral("sequence"), sequence},
            {QStringLiteral("nativeSequence"), nativeText(sequence)},
            {QStringLiteral("isDefault"), sequence == defaultSequence},
        });
    }
    return result;
}

QString ShortcutManager::shortcutFor(const QString& action) const {
    if (const auto it = shortcuts_.constFind(action); it != shortcuts_.cend()) {
        return it.value();
    }
    if (const auto* definition = findDefinition(action)) {
        return QLatin1String(definition->defaultSequence);
    }
    return {};
}

QString ShortcutManager::validate(const QString& action, const QString& sequence) const {
    if (!findDefinition(action)) return QStringLiteral("unknown");
    const QString norm = normalized(sequence);
    if (norm.isEmpty()) return QStringLiteral("invalid");
    if (isReservedShortcut(norm, action)) return QStringLiteral("reserved");
    for (auto it = shortcuts_.cbegin(); it != shortcuts_.cend(); ++it) {
        if (it.key() != action && shortcutsOverlap(it.value(), norm)) {
            return it.key();
        }
    }
    return {};
}

QString ShortcutManager::setShortcut(const QString& action, const QString& sequence,
                                     bool* changed) {
    if (changed) *changed = false;
    const QString validation = validate(action, sequence);
    if (!validation.isEmpty()) return validation;
    const QString norm = normalized(sequence);
    if (shortcutFor(action) == norm) return {};
    shortcuts_.insert(action, norm);
    PreferencesStore::setValue(QLatin1String(PreferencesStore::Keys::kShortcutPrefix) + action,
                               norm);
    ++revision_;
    if (changed) *changed = true;
    return {};
}

bool ShortcutManager::resetShortcut(const QString& action) {
    const auto* definition = findDefinition(action);
    if (!definition) return false;
    const QString defaultSequence = QLatin1String(definition->defaultSequence);
    if (shortcuts_.value(action) == defaultSequence) return false;
    shortcuts_.insert(action, defaultSequence);
    PreferencesStore::remove(QLatin1String(PreferencesStore::Keys::kShortcutPrefix) + action);
    ++revision_;
    return true;
}

bool ShortcutManager::resetAll() {
    bool changed = false;
    for (const auto& definition : kShortcutDefinitions) {
        const QString action = QLatin1String(definition.id);
        const QString defaultSequence = QLatin1String(definition.defaultSequence);
        changed = changed || shortcuts_.value(action) != defaultSequence;
        shortcuts_.insert(action, defaultSequence);
        PreferencesStore::remove(QLatin1String(PreferencesStore::Keys::kShortcutPrefix) + action);
    }
    if (changed) ++revision_;
    return changed;
}

QString ShortcutManager::nativeText(const QString& sequence) {
    return QKeySequence::fromString(sequence, QKeySequence::PortableText)
        .toString(QKeySequence::NativeText);
}

QString ShortcutManager::standardText(int standardKey) {
    QStringList labels;
    for (const auto& binding :
         QKeySequence::keyBindings(static_cast<QKeySequence::StandardKey>(standardKey))) {
        const QString label = binding.toString(QKeySequence::NativeText);
        if (!label.isEmpty() && !labels.contains(label)) labels.push_back(label);
    }
    return labels.join(QStringLiteral(" / "));
}

QVariantMap ShortcutManager::sequenceForKey(int key, int modifiers) {
    if (key <= 0 || key == Qt::Key_unknown || key == Qt::Key_Escape ||
        key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Meta ||
        key == Qt::Key_Alt || key == Qt::Key_AltGr) {
        return {};
    }
    const auto keyboardModifiers = Qt::KeyboardModifiers(modifiers) &
                                   (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier |
                                    Qt::MetaModifier | Qt::KeypadModifier);
    const QKeySequence sequence(QKeyCombination(keyboardModifiers, static_cast<Qt::Key>(key)));
    return {{QStringLiteral("sequence"), sequence.toString(QKeySequence::PortableText)},
            {QStringLiteral("nativeSequence"), sequence.toString(QKeySequence::NativeText)}};
}

QString ShortcutManager::normalized(const QString& sequence) {
    const QKeySequence parsed =
        QKeySequence::fromString(sequence.trimmed(), QKeySequence::PortableText);
    if (parsed.isEmpty()) return {};
    return parsed.toString(QKeySequence::PortableText);
}

} // namespace mvpview
