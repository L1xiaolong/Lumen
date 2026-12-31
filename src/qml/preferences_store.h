#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

namespace mvpview {

// Centralized key registry and typed persistence helper wrapping QSettings so
// preferences keys are never duplicated across main.cpp, AppSettings,
// BrowseController, BrowseWorkspaceController, or DirectorySessionService.
class PreferencesStore final {
  public:
    struct Keys {
        static constexpr auto kDiagnosticsLoggingEnabled = "diagnostics/loggingEnabled";
        static constexpr auto kDiagnosticsCrashReportingEnabled = "diagnostics/crashReportingEnabled";
        static constexpr auto kDiagnosticsLogLevel = "diagnostics/logLevel";

        static constexpr auto kLanguage = "general/language";
        static constexpr auto kTheme = "appearance/theme";
        static constexpr auto kRestoreLastDirectory = "general/restoreLastDirectory";
        static constexpr auto kKeepViewerRunning = "viewer/keepRunning";
        static constexpr auto kViewerWindowGeometry = "viewer/windowGeometry";
        static constexpr auto kConfirmTrash = "general/confirmTrash";
        static constexpr auto kAutomaticUpdateChecks = "updates/automaticChecks";
        static constexpr auto kLastUpdateCheckUtc = "updates/lastCheckUtc";
        static constexpr auto kIgnoredUpdateVersion = "updates/ignoredVersion";
        static constexpr auto kPendingUpdateVersion = "updates/pendingVersion";
        static constexpr auto kPendingReleaseUrl = "updates/pendingReleaseUrl";

        static constexpr auto kApplyEmbeddedColorProfiles = "color/applyEmbeddedProfiles";
        static constexpr auto kPreserveHighBitDepth = "color/preserveHighBitDepth";
        static constexpr auto kDisplayColorSpace = "color/displayColorSpace";
        static constexpr auto kHonorExifOrientation = "display/honorExifOrientation";
        static constexpr auto kCanvasBackground = "display/canvasBackground";
        static constexpr auto kThumbnailPresentation = "display/thumbnailPresentation";
        static constexpr auto kShowThumbnailFormatBadges = "display/showThumbnailFormatBadges";
        static constexpr auto kSmoothDisplay = "display/smoothDisplay";

        static constexpr auto kShortcutPrefix = "shortcuts/";

        static constexpr auto kWindowMaximized = "window/maximized";

        static constexpr auto kCompareFileInfoVisible = "compare/fileInformationVisible";
        static constexpr auto kCompareExifVisible = "compare/exifVisible";
        static constexpr auto kCompareHistogramVisible = "compare/histogramVisible";
        static constexpr auto kComparePixelValueVisible = "compare/pixelValueVisible";
        static constexpr auto kCompareThumbnailVisible = "compare/thumbnailVisible";

        static constexpr auto kBrowserLastDirectory = "browser/lastDirectory";
        static constexpr auto kBrowserRecentFolders = "browser/recentFolders";
        static constexpr auto kBrowserRecentLocations = "browser/recentLocations";
        static constexpr auto kBrowserRecentPolicyVersion = "browser/recentPolicyVersion";
        static constexpr auto kBrowserFavoriteFoldersLegacy = "browser/favoriteFolders";
        static constexpr auto kBrowserGridCellWidth = "browser/qmlGridCellWidth";
        static constexpr auto kBrowserInspectorVisibleLegacy = "browser/qmlInspectorVisible";
        static constexpr auto kBrowserDetailsColumnWidths = "browser/detailsColumnWidths";
        static constexpr auto kBrowserSortMode = "browser/sortMode";
        static constexpr auto kBrowserSortDescending = "browser/sortDescending";
        static constexpr auto kBrowserScrollPositionsLru = "browser/scrollPositionsLru";
        static constexpr auto kBrowserScrollPositionsLegacy = "browser/scrollPositions";
        static constexpr auto kBrowserProjects = "browser/projects";
    };

    [[nodiscard]] static QVariant value(const char* key, const QVariant& fallback = {});
    [[nodiscard]] static QVariant value(const QString& key, const QVariant& fallback = {});
    static void setValue(const char* key, const QVariant& value);
    static void setValue(const QString& key, const QVariant& value);
    static void remove(const char* key);
    static void remove(const QString& key);
    [[nodiscard]] static bool contains(const QString& key);

    [[nodiscard]] static QString lastDirectory(const QString& fallback = {});
    static void setLastDirectory(const QString& path);
    [[nodiscard]] static bool windowMaximized();
    static void setWindowMaximized(bool maximized);
};

} // namespace mvpview
