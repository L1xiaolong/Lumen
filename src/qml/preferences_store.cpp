#include "qml/preferences_store.h"

#include "qml/app_settings.h"

namespace mvpview {

QVariant PreferencesStore::value(const char* key, const QVariant& fallback) {
    return QSettings().value(QLatin1String(key), fallback);
}

QVariant PreferencesStore::value(const QString& key, const QVariant& fallback) {
    return QSettings().value(key, fallback);
}

void PreferencesStore::setValue(const char* key, const QVariant& value) {
    if (AppSettings::softwareCacheDeletionRequested()) return;
    QSettings().setValue(QLatin1String(key), value);
}

void PreferencesStore::setValue(const QString& key, const QVariant& value) {
    if (AppSettings::softwareCacheDeletionRequested()) return;
    QSettings().setValue(key, value);
}

void PreferencesStore::remove(const char* key) {
    if (AppSettings::softwareCacheDeletionRequested()) return;
    QSettings().remove(QLatin1String(key));
}

void PreferencesStore::remove(const QString& key) {
    if (AppSettings::softwareCacheDeletionRequested()) return;
    QSettings().remove(key);
}

bool PreferencesStore::contains(const QString& key) {
    return QSettings().contains(key);
}

QString PreferencesStore::lastDirectory(const QString& fallback) {
    return value(Keys::kBrowserLastDirectory, fallback).toString();
}

void PreferencesStore::setLastDirectory(const QString& path) {
    setValue(Keys::kBrowserLastDirectory, path);
}

bool PreferencesStore::windowMaximized() {
    return value(Keys::kWindowMaximized, false).toBool();
}

void PreferencesStore::setWindowMaximized(bool maximized) {
    setValue(Keys::kWindowMaximized, maximized);
}

} // namespace mvpview
