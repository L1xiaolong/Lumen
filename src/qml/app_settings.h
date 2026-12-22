#pragma once

#include "core/display_color_space.h"

#include <QColorSpace>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QTranslator>
#include <QUrl>
#include <QVariantList>

#include <memory>

class QGuiApplication;
class QCryptographicHash;
class QNetworkAccessManager;
class QNetworkReply;
class QSaveFile;

namespace mvpview {

#ifdef MVPVIEW_HAS_SPARKLE
class MacUpdateDriver;
#endif

class AppSettings final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loggingEnabled READ loggingEnabled WRITE setLoggingEnabled NOTIFY diagnosticsChanged)
    Q_PROPERTY(QString logLevel READ logLevel WRITE setLogLevel NOTIFY diagnosticsChanged)
    Q_PROPERTY(bool crashReportingEnabled READ crashReportingEnabled WRITE setCrashReportingEnabled NOTIFY diagnosticsChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QString effectiveLanguage READ effectiveLanguage NOTIFY languageChanged)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY themeChanged)
    Q_PROPERTY(bool darkTheme READ darkTheme NOTIFY themeChanged)
    Q_PROPERTY(bool restoreLastDirectory READ restoreLastDirectory WRITE setRestoreLastDirectory
                   NOTIFY restoreLastDirectoryChanged)
    Q_PROPERTY(bool keepViewerRunning READ keepViewerRunning WRITE setKeepViewerRunning
                   NOTIFY keepViewerRunningChanged)
    Q_PROPERTY(bool confirmTrash READ confirmTrash WRITE setConfirmTrash NOTIFY confirmTrashChanged)
    Q_PROPERTY(bool automaticUpdateChecks READ automaticUpdateChecks WRITE setAutomaticUpdateChecks
                   NOTIFY automaticUpdateChecksChanged)
    Q_PROPERTY(bool applyEmbeddedColorProfiles READ applyEmbeddedColorProfiles WRITE
                   setApplyEmbeddedColorProfiles NOTIFY colorDisplayChanged)
    Q_PROPERTY(bool preserveHighBitDepth READ preserveHighBitDepth WRITE setPreserveHighBitDepth
                   NOTIFY colorDisplayChanged)
    Q_PROPERTY(QString displayColorSpace READ displayColorSpace WRITE setDisplayColorSpace NOTIFY
                   colorDisplayChanged)
    Q_PROPERTY(QString resolvedDisplayColorSpace READ resolvedDisplayColorSpace NOTIFY
                   colorDisplayChanged)
    Q_PROPERTY(bool honorExifOrientation READ honorExifOrientation WRITE setHonorExifOrientation
                   NOTIFY colorDisplayChanged)
    Q_PROPERTY(QString canvasBackground READ canvasBackground WRITE setCanvasBackground NOTIFY
                   canvasBackgroundChanged)
    Q_PROPERTY(QString thumbnailPresentation READ thumbnailPresentation WRITE setThumbnailPresentation
                   NOTIFY thumbnailPresentationChanged)
    Q_PROPERTY(bool showThumbnailFormatBadges READ showThumbnailFormatBadges WRITE
                   setShowThumbnailFormatBadges NOTIFY showThumbnailFormatBadgesChanged)
    Q_PROPERTY(
        bool smoothDisplay READ smoothDisplay WRITE setSmoothDisplay NOTIFY smoothDisplayChanged)
    Q_PROPERTY(bool colorManagementAvailable READ colorManagementAvailable CONSTANT)
    Q_PROPERTY(QString updateState READ updateState NOTIFY updateStateChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateStateChanged)
    Q_PROPERTY(QUrl releaseUrl READ releaseUrl NOTIFY updateStateChanged)
    Q_PROPERTY(QString releaseNotes READ releaseNotes NOTIFY updateStateChanged)
    Q_PROPERTY(bool automaticUpdateAvailable READ automaticUpdateAvailable NOTIFY updateStateChanged)
    Q_PROPERTY(bool canStartUpdate READ canStartUpdate NOTIFY updateStateChanged)
    Q_PROPERTY(bool canInstallUpdate READ canInstallUpdate NOTIFY updateStateChanged)
    Q_PROPERTY(QString installedUpdateVersion READ installedUpdateVersion CONSTANT)
    Q_PROPERTY(int updateDownloadProgress READ updateDownloadProgress NOTIFY updateStateChanged)
    Q_PROPERTY(QString updateError READ updateError NOTIFY updateStateChanged)
    Q_PROPERTY(QVariantList shortcutEntries READ shortcutEntries NOTIFY shortcutsChanged)
    Q_PROPERTY(int shortcutsRevision READ shortcutsRevision NOTIFY shortcutsChanged)
    Q_PROPERTY(QString applicationVersion READ applicationVersion CONSTANT)

  public:
    explicit AppSettings(QGuiApplication* application, QObject* parent = nullptr);
    ~AppSettings() override;

    [[nodiscard]] QString language() const;
    [[nodiscard]] QString effectiveLanguage() const;
    [[nodiscard]] QString theme() const;
    [[nodiscard]] bool darkTheme() const;
    [[nodiscard]] bool restoreLastDirectory() const;
    [[nodiscard]] bool keepViewerRunning() const;
    [[nodiscard]] bool confirmTrash() const;
    [[nodiscard]] bool automaticUpdateChecks() const;
    [[nodiscard]] bool applyEmbeddedColorProfiles() const;
    [[nodiscard]] bool preserveHighBitDepth() const;
    [[nodiscard]] QString displayColorSpace() const;
    // Human readable name of the space the pipeline actually encodes into, which is what "auto"
    // resolves to on this display.
    [[nodiscard]] QString resolvedDisplayColorSpace() const;
    [[nodiscard]] bool honorExifOrientation() const;
    [[nodiscard]] QString canvasBackground() const;
    [[nodiscard]] QString thumbnailPresentation() const;
    [[nodiscard]] bool showThumbnailFormatBadges() const;
    [[nodiscard]] bool smoothDisplay() const;
    [[nodiscard]] bool colorManagementAvailable() const;
    [[nodiscard]] QString updateState() const;
    [[nodiscard]] QString latestVersion() const;
    [[nodiscard]] QUrl releaseUrl() const;
    [[nodiscard]] QString releaseNotes() const { return releaseNotes_; }
    [[nodiscard]] bool automaticUpdateAvailable() const;
    [[nodiscard]] bool canStartUpdate() const;
    [[nodiscard]] bool canInstallUpdate() const;
    [[nodiscard]] QString installedUpdateVersion() const { return installedUpdateVersion_; }
    [[nodiscard]] int updateDownloadProgress() const;
    [[nodiscard]] QString updateError() const;
    [[nodiscard]] QVariantList shortcutEntries() const;
    [[nodiscard]] int shortcutsRevision() const;
    [[nodiscard]] QString applicationVersion() const;
    [[nodiscard]] static QString repositorySlug();
    [[nodiscard]] static QUrl repositoryUrl(const QString& suffix = {});
    [[nodiscard]] static QUrl latestReleaseApiUrl();

    bool loggingEnabled() const { return loggingEnabled_; }
    QString logLevel() const { return logLevel_; }
    bool crashReportingEnabled() const { return crashReportingEnabled_; }
    void setLoggingEnabled(bool enabled);
    void setLogLevel(const QString& level);
    void setCrashReportingEnabled(bool enabled);
    void setLanguage(const QString& language);
    void setTheme(const QString& theme);
    void setRestoreLastDirectory(bool restore);
    void setKeepViewerRunning(bool enabled);
    void setConfirmTrash(bool confirm);
    void setAutomaticUpdateChecks(bool enabled);
    void setApplyEmbeddedColorProfiles(bool enabled);
    void setPreserveHighBitDepth(bool enabled);
    void setDisplayColorSpace(const QString& space);
    // The colour space the platform reports for the window surface. "auto" follows it.
    void setSurfaceColorSpace(const QColorSpace& surface);
    void setHonorExifOrientation(bool enabled);
    void setCanvasBackground(const QString& background);
    void setThumbnailPresentation(const QString& mode);
    void setShowThumbnailFormatBadges(bool show);
    void setSmoothDisplay(bool enabled);

    Q_INVOKABLE QString nativeShortcutText(const QString& sequence) const;
    Q_INVOKABLE QString standardShortcutText(int standardKey) const;
    Q_INVOKABLE QVariantMap shortcutSequenceForKey(int key, int modifiers) const;
    Q_INVOKABLE QString shortcutFor(const QString& action) const;
    Q_INVOKABLE QString validateShortcut(const QString& action, const QString& sequence) const;
    Q_INVOKABLE QString setShortcut(const QString& action, const QString& sequence);
    Q_INVOKABLE void resetShortcut(const QString& action);
    Q_INVOKABLE void resetShortcuts();
    Q_INVOKABLE void startAutomaticUpdateCheck();
    Q_INVOKABLE void checkForUpdates(bool showDetails = false);
    Q_INVOKABLE void startUpdate();
    Q_INVOKABLE void ignoreUpdate();
    Q_INVOKABLE void cancelUpdateDownload();
    Q_INVOKABLE void openDownloadedUpdate();
    void installPreparedUpdate();
    Q_INVOKABLE void openRepository() const;
    Q_INVOKABLE void restoreDefaults();
    // A full local reset is finalized only after the application and diagnostics service have
    // stopped, so active log files and cache handles cannot survive the deletion.
    Q_INVOKABLE QString deleteSoftwareCache();
    [[nodiscard]] static bool softwareCacheDeletionRequested();
    [[nodiscard]] static QString finishSoftwareCacheDeletion();

  signals:
    void diagnosticsChanged();
    void languageChanged();
    void themeChanged();
    void restoreLastDirectoryChanged();
    void keepViewerRunningChanged();
    void confirmTrashChanged();
    void automaticUpdateChecksChanged();
    void updateStateChanged();
    void updateDetailsRequested();
    void quitForUpdateRequested();
    void shortcutsChanged();
    void colorDisplayChanged();
    void canvasBackgroundChanged();
    void thumbnailPresentationChanged();
    void showThumbnailFormatBadgesChanged();
    void smoothDisplayChanged();

  private:
    void applyLanguage();
    void setUpdateState(const QString& state, const QString& latestVersion = {},
                        const QUrl& releaseUrl = {});
    void finishUpdateCheck(const QByteArray& releaseData, bool fromCos);
    void beginInstallerDownload();
    void failUpdate(const QString& error);
    void clearDownloadedUpdate();
    void rememberPendingUpdate();
    [[nodiscard]] bool canDownloadInstaller() const;
    [[nodiscard]] bool canUseSparkle() const;
    [[nodiscard]] bool hasVerifiedUpdateSignature() const;
    [[nodiscard]] bool isAllowedUpdateUrl(const QUrl& url) const;
    [[nodiscard]] static QString normalizedShortcut(const QString& sequence);
    [[nodiscard]] static QString normalizedLanguage(const QString& language);
    [[nodiscard]] static QString normalizedTheme(const QString& theme);
    [[nodiscard]] static QString normalizedCanvasBackground(const QString& background);
    [[nodiscard]] static QString normalizedDisplayColorSpace(const QString& space);
    void applyDisplayColorSpace();

    bool loggingEnabled_ = true;
    bool crashReportingEnabled_ = true;
    QString logLevel_ = QStringLiteral("Info");
    QGuiApplication* application_ = nullptr;
    QTranslator translator_;
    QString language_;
    QString theme_;
    bool restoreLastDirectory_ = true;
    bool keepViewerRunning_ = false;
    bool confirmTrash_ = true;
    bool automaticUpdateChecks_ = true;
    bool startupUpdateCheckScheduled_ = false;
    bool applyEmbeddedColorProfiles_ = true;
    bool preserveHighBitDepth_ = true;
    QString displayColorSpace_ = QStringLiteral("auto");
    // Resolved space the pipeline last applied, so "auto" only refreshes when the surface changes
    // what it maps to.
    DisplayColorSpace appliedDisplayColorSpace_ = DisplayColorSpace::Srgb;
    bool appliedOnce_ = false;
    QColorSpace surfaceColorSpace_;
    bool honorExifOrientation_ = true;
    QString canvasBackground_ = QStringLiteral("dark");
    QString thumbnailPresentation_ = QStringLiteral("fit");
    bool showThumbnailFormatBadges_ = true;
    bool smoothDisplay_ = true;
    QString updateState_ = QStringLiteral("idle");
    QString latestVersion_;
    QUrl releaseUrl_;
    QString releaseNotes_;
    QString ignoredUpdateVersion_;
    QString installedUpdateVersion_;
    bool showUpdateDetails_ = false;
    QUrl installerUrl_;
    QUrl macAppcastUrl_;
    QString installerTag_;
    QString installerAssetName_;
    QString expectedInstallerSha256_;
    QByteArray expectedInstallerSignature_;
    bool installerSignatureVerified_ = false;
    QString downloadedUpdatePath_;
    QString updateError_;
    qint64 installerAssetSize_ = 0;
    qint64 downloadedBytes_ = 0;
    int updateDownloadProgress_ = -1;
    bool cancelUpdateRequested_ = false;
    QHash<QString, QString> shortcuts_;
    int shortcutsRevision_ = 0;
    QThread updateCheckThread_;
    QObject* updateCheckWorker_ = nullptr;
    QNetworkAccessManager* networkManager_ = nullptr;
    QPointer<QNetworkReply> activeUpdateReply_;
    std::unique_ptr<QSaveFile> updateFile_;
    std::unique_ptr<QCryptographicHash> updateHash_;
#ifdef MVPVIEW_HAS_SPARKLE
    std::unique_ptr<MacUpdateDriver> macUpdate_;
#endif
};

} // namespace mvpview
