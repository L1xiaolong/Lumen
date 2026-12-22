#pragma once

#include <QHash>
#include <QSettings>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace mvpview {

// Owns configurable keyboard shortcut definitions, validation, collision
// repair, formatting, and persistence. Extracted from AppSettings.
class ShortcutManager final {
  public:
    void loadFromSettings(QSettings& settings);

    [[nodiscard]] QVariantList entries() const;
    [[nodiscard]] int revision() const { return revision_; }
    [[nodiscard]] QString shortcutFor(const QString& action) const;
    [[nodiscard]] QString validate(const QString& action, const QString& sequence) const;
    [[nodiscard]] QString setShortcut(const QString& action, const QString& sequence, bool* changed = nullptr);
    bool resetShortcut(const QString& action);
    bool resetAll();

    [[nodiscard]] static QString nativeText(const QString& sequence);
    [[nodiscard]] static QString standardText(int standardKey);
    [[nodiscard]] static QVariantMap sequenceForKey(int key, int modifiers);
    [[nodiscard]] static QString normalized(const QString& sequence);

  private:
    QHash<QString, QString> shortcuts_;
    int revision_ = 0;
};

} // namespace mvpview
