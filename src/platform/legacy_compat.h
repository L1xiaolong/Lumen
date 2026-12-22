#pragma once

#include <QSettings>
#include <QString>

namespace mvpview {

// Centralized compatibility constants and migration helpers for historical
// MvpView identifiers (settings store, backup sidecars, and migration markers).
// All legacy names stay isolated here rather than spreading across the app.
namespace LegacyCompat {

inline constexpr auto kLegacyOrganization = "MvpView";
inline constexpr auto kLegacyApplication = "MVP Image Viewer";
inline constexpr auto kMigrationMarkerKey = "migration/lumenComplete";
inline constexpr auto kOriginalBackupSuffix = ".mvpview-original";
inline constexpr auto kOriginalBackupManifestSuffix = ".mvpview-original.json";

// Keep the completion marker in the legacy store so clearing Lumen's settings
// cannot resurrect old preferences on the next launch.
inline bool migrateLegacySettings(QSettings& legacy, QSettings& current) {
    const QString marker = QString::fromLatin1(kMigrationMarkerKey);
    legacy.setFallbacksEnabled(false);
    current.setFallbacksEnabled(false);
    if (legacy.value(marker, false).toBool() || legacy.allKeys().isEmpty()) {
        return true;
    }
    for (const auto& key : legacy.allKeys()) {
        if (key != marker && !current.contains(key)) {
            current.setValue(key, legacy.value(key));
        }
    }
    current.sync();
    if (current.status() != QSettings::NoError) {
        return false;
    }
    legacy.setValue(marker, true);
    legacy.sync();
    return legacy.status() == QSettings::NoError;
}

inline bool migrateLegacySettings() {
    QSettings legacy(QSettings::UserScope, QString::fromLatin1(kLegacyOrganization),
                     QString::fromLatin1(kLegacyApplication));
    QSettings current;
    return migrateLegacySettings(legacy, current);
}

} // namespace LegacyCompat

inline bool migrateLegacySettings(QSettings& legacy, QSettings& current) {
    return LegacyCompat::migrateLegacySettings(legacy, current);
}

inline bool migrateLegacySettings() {
    return LegacyCompat::migrateLegacySettings();
}

} // namespace mvpview
