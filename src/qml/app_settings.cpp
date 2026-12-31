#include "diagnostics/diagnostics.h"
#include "qml/app_settings.h"
#include "qml/preferences_store.h"
#include "core/display_color_space.h"
#include "core/ed25519_verify.h"
#ifdef MVPVIEW_HAS_SPARKLE
#include "qml/mac_update_driver.h"
#endif

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLibraryInfo>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QThreadPool>
#include <QTimer>
#include <QVersionNumber>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#endif

#ifndef MVPVIEW_GITHUB_REPOSITORY
#define MVPVIEW_GITHUB_REPOSITORY ""
#endif
#ifndef MVPVIEW_UPDATE_MIRROR_HOST
#define MVPVIEW_UPDATE_MIRROR_HOST ""
#endif
#ifndef MVPVIEW_UPDATE_PUBLIC_KEY
#define MVPVIEW_UPDATE_PUBLIC_KEY ""
#endif

namespace mvpview {
namespace {
constexpr auto kDefaultRepositorySlug = "L1xiaolong/Lumen";
constexpr auto kDownloadPage = "https://lumen-image-viewer.pages.dev/#download";
constexpr qint64 kMaximumUpdateInstallerBytes = 200LL * 1024 * 1024;

QByteArray updatePublicKey() {
    const QByteArray encoded = QByteArray(MVPVIEW_UPDATE_PUBLIC_KEY).trimmed();
    if (encoded.isEmpty()) return {};
    const auto decoded = QByteArray::fromBase64Encoding(
        encoded, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() != 32) return {};
    return decoded.decoded;
}

QByteArray canonicalUpdateSignaturePayload(const QString& tag, const QString& assetName,
                                           qint64 size, const QString& sha256Hex) {
    return QStringLiteral("Lumen-Update-v1\n%1\n%2\n%3\n%4\n")
        .arg(tag, assetName, QString::number(size), sha256Hex.toLower())
        .toUtf8();
}

void cleanupUpdateDirectory(const QString& updateDirectory, const QString& keepFilePath = {}) {
    if (updateDirectory.isEmpty()) return;
    QDir dir(updateDirectory);
    if (!dir.exists()) return;
    const QString keepCanonical = keepFilePath.isEmpty() ? QString{} : QFileInfo(keepFilePath).absoluteFilePath();
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::NoSymLinks);
    for (const QFileInfo& entry : entries) {
        if (!keepCanonical.isEmpty() && entry.absoluteFilePath() == keepCanonical) continue;
        QFile::remove(entry.absoluteFilePath());
    }
}

#ifdef Q_OS_WIN
bool hasTrustedAuthenticodeSignature(const QString& filePath) {
    const std::wstring widePath = QDir::toNativeSeparators(filePath).toStdWString();
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = widePath.c_str();
    WINTRUST_DATA trustData{};
    trustData.cbStruct = sizeof(trustData);
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.pFile = &fileInfo;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;
    trustData.dwProvFlags = WTD_SAFER_FLAG;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &policy, &trustData);
    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trustData);
    return status == ERROR_SUCCESS;
}

bool verifyWindowsAuthenticodeIfRequired(const QString& candidatePath) {
    // Defense in depth: if the running executable carries a trusted Authenticode signature,
    // require the downloaded installer to carry one as well.
    if (!hasTrustedAuthenticodeSignature(QCoreApplication::applicationFilePath())) return true;
    return hasTrustedAuthenticodeSignature(candidatePath);
}
#endif

bool verifyCommittedInstallerFile(const QString& filePath, const QString& tag,
                                  const QString& assetName, qint64 expectedSize,
                                  const QString& expectedSha256,
                                  const QByteArray& signature,
                                  bool requireCryptographicSignature) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const qint64 actualSize = file.size();
    if (actualSize <= 0 || actualSize > kMaximumUpdateInstallerBytes) return false;
    if (expectedSize > 0 && actualSize != expectedSize) return false;

    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&file)) return false;
    const QString actualSha256 = QString::fromLatin1(hasher.result().toHex());
    if (actualSha256 != expectedSha256) return false;

    const QByteArray publicKey = updatePublicKey();
    if (requireCryptographicSignature || (!publicKey.isEmpty() && !signature.isEmpty())) {
        if (publicKey.size() != 32 || signature.size() != 64) return false;
        const QByteArray payload = canonicalUpdateSignaturePayload(tag, assetName, actualSize, actualSha256);
        if (!verifyEd25519Signature(publicKey, payload, signature)) return false;
    }
#ifdef Q_OS_WIN
    if (!verifyWindowsAuthenticodeIfRequired(filePath)) return false;
#endif
    return true;
}

QString updateMirrorHost() {
    const QString configured = QString::fromUtf8(MVPVIEW_UPDATE_MIRROR_HOST).trimmed();
    if (configured.isEmpty() || configured.contains(QLatin1Char('/')) ||
        configured.contains(QLatin1Char(':')))
        return {};
    return configured;
}

bool hasUpdateMirror() {
    return !updateMirrorHost().isEmpty();
}
constexpr auto kLanguageKey = "general/language";
constexpr auto kThemeKey = "appearance/theme";
constexpr auto kRestoreLastDirectoryKey = "general/restoreLastDirectory";
constexpr auto kKeepViewerRunningKey = "viewer/keepRunning";
constexpr auto kConfirmTrashKey = "general/confirmTrash";
constexpr auto kAutomaticUpdateChecksKey = "updates/automaticChecks";
constexpr auto kCanvasBackgroundKey = "display/canvasBackground";
constexpr auto kThumbnailPresentationKey = "display/thumbnailPresentation";
constexpr auto kShowThumbnailFormatBadgesKey = "display/showThumbnailFormatBadges";
constexpr auto kSmoothDisplayKey = "display/smoothDisplay";
constexpr auto kLastUpdateCheckKey = "updates/lastCheckUtc";
constexpr auto kIgnoredUpdateVersionKey = "updates/ignoredVersion";
constexpr auto kPendingUpdateVersionKey = "updates/pendingVersion";
constexpr auto kPendingReleaseUrlKey = "updates/pendingReleaseUrl";

bool gSoftwareCacheDeletionRequested = false;
QString settingsFileToDelete;
QStringList appDirectoriesToDelete;

QStringList localAppDirectories() {
    QStringList paths;
    const auto append = [&paths](QStandardPaths::StandardLocation location) {
        const QString path = QDir::cleanPath(QStandardPaths::writableLocation(location));
        if (!path.isEmpty() && QDir::isAbsolutePath(path) && path != QDir::rootPath()
            && path != QDir::homePath() && !paths.contains(path)) {
            paths.append(path);
        }
    };
    append(QStandardPaths::CacheLocation);
    append(QStandardPaths::AppDataLocation);
    append(QStandardPaths::AppLocalDataLocation);
    return paths;
}

QString platformInstallerSuffix() {
#if defined(Q_OS_WIN)
    return QStringLiteral("-windows-x64-setup.exe");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
    return QStringLiteral("-macos-arm64.dmg");
#else
    return {};
#endif
}

QUrl cosUrl(const QString& path) {
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(updateMirrorHost());
    url.setPath(path);
    return url;
}

QString formatReleaseNotes(const QString& markdown, const QString& version) {
    QTextDocument notes;
    notes.setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    const QTextBlock first = notes.begin();
    const QString title = first.text().trimmed();
    if (first.blockFormat().headingLevel() > 0 &&
        (title.compare(QStringLiteral("Lumen v") + version, Qt::CaseInsensitive) == 0 ||
         title.compare(QStringLiteral("Lumen ") + version, Qt::CaseInsensitive) == 0)) {
        QTextCursor cursor(first);
        cursor.select(QTextCursor::BlockUnderCursor);
        cursor.removeSelectedText();
        cursor.deleteChar();
    }
    if (notes.toPlainText().trimmed().isEmpty())
        return {};

    for (QTextBlock block = notes.begin(); block.isValid(); block = block.next()) {
        QTextBlockFormat format = block.blockFormat();
        const bool heading = format.headingLevel() > 0;
        const bool listItem = block.textList();
        format.setTopMargin(block == notes.begin() ? 0 : heading ? 20 : listItem ? 5 : 8);
        format.setBottomMargin(heading ? 6 : listItem ? 5 : 8);
        format.setLineHeight(148, QTextBlockFormat::ProportionalHeight);
        QTextCursor cursor(block);
        cursor.setBlockFormat(format);
        if (heading) {
            QTextCharFormat style;
            style.setProperty(QTextFormat::FontSizeAdjustment, 1);
            style.setFontWeight(QFont::DemiBold);
            cursor.select(QTextCursor::BlockUnderCursor);
            cursor.mergeCharFormat(style);
        }
    }
    // The popup supplies its own font and colors.
    const QString html = notes.toHtml();
    const qsizetype body = html.indexOf(QStringLiteral("<body"));
    return html.mid(html.indexOf(QLatin1Char('>'), body) + 1).section(QStringLiteral("</body>"), 0, 0).trimmed();
}

#ifdef Q_OS_WIN
bool isInstalledWindowsCopy() {
    const QSettings registration(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MVPImageViewer"),
        QSettings::Registry32Format);
    const QString folder = registration.value(QStringLiteral("InstallLocation")).toString();
    return !folder.isEmpty() &&
        QFileInfo(QDir(folder).filePath(QStringLiteral("Lumen.exe"))) ==
            QFileInfo(QCoreApplication::applicationFilePath());
}
#endif
} // namespace

QString AppSettings::repositorySlug() {
    const QString configured = QString::fromUtf8(MVPVIEW_GITHUB_REPOSITORY).trimmed();
    return configured.isEmpty() ? QString::fromLatin1(kDefaultRepositorySlug) : configured;
}

QUrl AppSettings::repositoryUrl(const QString& suffix) {
    return QUrl(QStringLiteral("https://github.com/%1%2").arg(repositorySlug(), suffix));
}

QUrl AppSettings::latestReleaseApiUrl() {
    if (hasUpdateMirror() &&
        repositorySlug().compare(QLatin1String(kDefaultRepositorySlug), Qt::CaseInsensitive) == 0)
        return cosUrl(QStringLiteral("/latest/release.json"));
    return QUrl(
        QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repositorySlug()));
}

AppSettings::AppSettings(QGuiApplication* application, QObject* parent)
    : QObject(parent), application_(application) {
    updateVerifyPool_.setMaxThreadCount(1);
    updateVerifyPool_.setExpiryTimeout(10'000);
    QSettings settings;
    loggingEnabled_ = settings.value(QStringLiteral("diagnostics/loggingEnabled"), true).toBool();
    crashReportingEnabled_ = settings.value(QStringLiteral("diagnostics/crashReportingEnabled"), true).toBool();
    logLevel_ = diagnostics::levelName(diagnostics::parseLevel(settings.value(QStringLiteral("diagnostics/logLevel"), QStringLiteral("Info")).toString()));
    language_ = normalizedLanguage(
        settings.value(QLatin1String(kLanguageKey), QStringLiteral("system")).toString());
    theme_ = normalizedTheme(
        settings.value(QLatin1String(kThemeKey), QStringLiteral("system")).toString());
    if (qEnvironmentVariableIsSet("MVPVIEW_LANGUAGE_OVERRIDE")) {
        language_ = normalizedLanguage(qEnvironmentVariable("MVPVIEW_LANGUAGE_OVERRIDE"));
    }
    if (qEnvironmentVariableIsSet("MVPVIEW_THEME_OVERRIDE")) {
        theme_ = normalizedTheme(qEnvironmentVariable("MVPVIEW_THEME_OVERRIDE"));
    }
    restoreLastDirectory_ = settings.value(QLatin1String(kRestoreLastDirectoryKey), true).toBool();
    keepViewerRunning_ = settings.value(QLatin1String(kKeepViewerRunningKey), false).toBool();
    confirmTrash_ = settings.value(QLatin1String(kConfirmTrashKey), true).toBool();
    automaticUpdateChecks_ =
        settings.value(QLatin1String(kAutomaticUpdateChecksKey), true).toBool();
    ignoredUpdateVersion_ = settings.value(QLatin1String(kIgnoredUpdateVersionKey)).toString();
    colorService_.loadFromSettings(settings);
    canvasBackground_ = normalizedCanvasBackground(
        settings.value(QLatin1String(kCanvasBackgroundKey), QStringLiteral("neutral")).toString());
    thumbnailPresentation_ = settings.value(QLatin1String(kThumbnailPresentationKey)).toString() == QStringLiteral("fill")
                                 ? QStringLiteral("fill") : QStringLiteral("fit");
    showThumbnailFormatBadges_ = settings.value(QLatin1String(kShowThumbnailFormatBadgesKey), true).toBool();
    smoothDisplay_ = settings.value(QLatin1String(kSmoothDisplayKey), true).toBool();
    shortcutManager_.loadFromSettings(settings);

    applyLanguage();
    const QString pendingVersion = settings.value(QLatin1String(kPendingUpdateVersionKey)).toString();
    if (!pendingVersion.isEmpty()) {
        if (QVersionNumber::compare(QVersionNumber::fromString(applicationVersion()),
                                    QVersionNumber::fromString(pendingVersion)) >= 0) {
            installedUpdateVersion_ = applicationVersion();
            const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
            if (!cacheRoot.isEmpty()) {
                cleanupUpdateDirectory(QDir(cacheRoot).filePath(QStringLiteral("updates")));
            }
        } else {
            updateState_ = QStringLiteral("error");
            latestVersion_ = pendingVersion;
            releaseUrl_ = settings.value(QLatin1String(kPendingReleaseUrlKey)).toUrl();
            updateError_ = QCoreApplication::translate("UpdateErrors", "The new version did not start. Try updating again.");
        }
        settings.remove(QLatin1String(kPendingUpdateVersionKey));
        settings.remove(QLatin1String(kPendingReleaseUrlKey));
    }
    if (application_ && application_->styleHints()) {
        connect(application_->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
            if (theme_ == QStringLiteral("system"))
                emit themeChanged();
        });
    }
}

AppSettings::~AppSettings() {
    updateVerifyPool_.clear();
    updateVerifyPool_.waitForDone();
    updateCheckThread_.quit();
    updateCheckThread_.wait();
}

QString AppSettings::language() const { return language_; }

QString AppSettings::effectiveLanguage() const {
    if (language_ != QStringLiteral("system"))
        return language_;
    return QLocale::system().language() == QLocale::Chinese ? QStringLiteral("zh_CN")
                                                            : QStringLiteral("en");
}

QString AppSettings::theme() const { return theme_; }

bool AppSettings::darkTheme() const {
    if (theme_ == QStringLiteral("dark"))
        return true;
    if (theme_ == QStringLiteral("light") || !application_ || !application_->styleHints())
        return false;
    return application_->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

bool AppSettings::restoreLastDirectory() const { return restoreLastDirectory_; }

bool AppSettings::keepViewerRunning() const { return keepViewerRunning_; }

bool AppSettings::confirmTrash() const { return confirmTrash_; }

bool AppSettings::automaticUpdateChecks() const { return automaticUpdateChecks_; }
bool AppSettings::applyEmbeddedColorProfiles() const { return colorService_.applyEmbeddedColorProfiles(); }
bool AppSettings::preserveHighBitDepth() const { return colorService_.preserveHighBitDepth(); }
QString AppSettings::displayColorSpace() const { return colorService_.displayColorSpace(); }
QString AppSettings::resolvedDisplayColorSpace() const { return colorService_.resolvedDisplayColorSpace(); }

void AppSettings::setSurfaceColorSpace(const QColorSpace& surface) {
    if (colorService_.setSurfaceColorSpace(surface)) emit colorDisplayChanged();
}
bool AppSettings::honorExifOrientation() const { return colorService_.honorExifOrientation(); }
QString AppSettings::canvasBackground() const { return canvasBackground_; }
QString AppSettings::thumbnailPresentation() const { return thumbnailPresentation_; }
bool AppSettings::showThumbnailFormatBadges() const { return showThumbnailFormatBadges_; }
bool AppSettings::smoothDisplay() const { return smoothDisplay_; }
bool AppSettings::colorManagementAvailable() const { return colorService_.colorManagementAvailable(); }

QString AppSettings::updateState() const { return updateState_; }

QString AppSettings::latestVersion() const { return latestVersion_; }

QUrl AppSettings::releaseUrl() const { return releaseUrl_; }

int AppSettings::updateDownloadProgress() const { return updateDownloadProgress_; }

QString AppSettings::updateError() const { return updateError_; }

QVariantList AppSettings::shortcutEntries() const { return shortcutManager_.entries(); }

int AppSettings::shortcutsRevision() const { return shortcutManager_.revision(); }

QString AppSettings::applicationVersion() const { return QCoreApplication::applicationVersion(); }

void AppSettings::setLanguage(const QString& language) {
    const QString normalized = normalizedLanguage(language);
    if (language_ == normalized)
        return;
    language_ = normalized;
    PreferencesStore::setValue(PreferencesStore::Keys::kLanguage, language_);
    applyLanguage();
    emit languageChanged();
}

void AppSettings::setTheme(const QString& theme) {
    const QString normalized = normalizedTheme(theme);
    if (theme_ == normalized)
        return;
    theme_ = normalized;
    diagnostics::event(diagnostics::Level::Info, diagnostics::settings(), QStringLiteral("settings.theme"), {{"theme", normalized}}, true);
    PreferencesStore::setValue(PreferencesStore::Keys::kTheme, theme_);
    emit themeChanged();
}

void AppSettings::setRestoreLastDirectory(bool restore) {
    if (restoreLastDirectory_ == restore)
        return;
    restoreLastDirectory_ = restore;
    PreferencesStore::setValue(PreferencesStore::Keys::kRestoreLastDirectory, restore);
    emit restoreLastDirectoryChanged();
}

void AppSettings::setKeepViewerRunning(bool enabled) {
    if (keepViewerRunning_ == enabled)
        return;
    keepViewerRunning_ = enabled;
    PreferencesStore::setValue(PreferencesStore::Keys::kKeepViewerRunning, enabled);
    emit keepViewerRunningChanged();
}

void AppSettings::setConfirmTrash(bool confirm) {
    if (confirmTrash_ == confirm)
        return;
    confirmTrash_ = confirm;
    PreferencesStore::setValue(PreferencesStore::Keys::kConfirmTrash, confirm);
    emit confirmTrashChanged();
}

void AppSettings::setAutomaticUpdateChecks(bool enabled) {
    if (automaticUpdateChecks_ == enabled)
        return;
    automaticUpdateChecks_ = enabled;
    PreferencesStore::setValue(PreferencesStore::Keys::kAutomaticUpdateChecks, enabled);
    emit automaticUpdateChecksChanged();
}

void AppSettings::setApplyEmbeddedColorProfiles(bool enabled) {
    if (colorService_.setApplyEmbeddedColorProfiles(enabled)) emit colorDisplayChanged();
}

void AppSettings::setPreserveHighBitDepth(bool enabled) {
    if (colorService_.setPreserveHighBitDepth(enabled)) emit colorDisplayChanged();
}

void AppSettings::setDisplayColorSpace(const QString& space) {
    if (colorService_.setDisplayColorSpace(space)) emit colorDisplayChanged();
}

void AppSettings::setHonorExifOrientation(bool enabled) {
    if (colorService_.setHonorExifOrientation(enabled)) emit colorDisplayChanged();
}

void AppSettings::setCanvasBackground(const QString& background) {
    const QString normalized = normalizedCanvasBackground(background);
    if (canvasBackground_ == normalized)
        return;
    canvasBackground_ = normalized;
    PreferencesStore::setValue(PreferencesStore::Keys::kCanvasBackground, normalized);
    emit canvasBackgroundChanged();
}

void AppSettings::setThumbnailPresentation(const QString& mode) {
    const QString normalized = mode == QStringLiteral("fill") ? mode : QStringLiteral("fit");
    if (thumbnailPresentation_ == normalized) return;
    thumbnailPresentation_ = normalized;
    PreferencesStore::setValue(PreferencesStore::Keys::kThumbnailPresentation, normalized);
    emit thumbnailPresentationChanged();
}

void AppSettings::setShowThumbnailFormatBadges(bool show) {
    if (showThumbnailFormatBadges_ == show) return;
    showThumbnailFormatBadges_ = show;
    PreferencesStore::setValue(PreferencesStore::Keys::kShowThumbnailFormatBadges, show);
    emit showThumbnailFormatBadgesChanged();
}

void AppSettings::setSmoothDisplay(bool enabled) {
    if (smoothDisplay_ == enabled)
        return;
    smoothDisplay_ = enabled;
    diagnostics::event(diagnostics::Level::Info, diagnostics::settings(), QStringLiteral("settings.smoothing"), {{"enabled", enabled}}, true);
    PreferencesStore::setValue(PreferencesStore::Keys::kSmoothDisplay, enabled);
    emit smoothDisplayChanged();
}

QString AppSettings::shortcutFor(const QString& action) const {
    return shortcutManager_.shortcutFor(action);
}

QString AppSettings::nativeShortcutText(const QString& sequence) const {
    return ShortcutManager::nativeText(sequence);
}

QString AppSettings::standardShortcutText(int standardKey) const {
    return ShortcutManager::standardText(standardKey);
}

QVariantMap AppSettings::shortcutSequenceForKey(int key, int modifiers) const {
    return ShortcutManager::sequenceForKey(key, modifiers);
}

QString AppSettings::validateShortcut(const QString& action, const QString& sequence) const {
    return shortcutManager_.validate(action, sequence);
}

QString AppSettings::setShortcut(const QString& action, const QString& sequence) {
    bool changed = false;
    const QString error = shortcutManager_.setShortcut(action, sequence, &changed);
    if (changed) emit shortcutsChanged();
    return error;
}

void AppSettings::resetShortcut(const QString& action) {
    if (shortcutManager_.resetShortcut(action)) emit shortcutsChanged();
}

void AppSettings::resetShortcuts() {
    if (shortcutManager_.resetAll()) emit shortcutsChanged();
}

void AppSettings::startAutomaticUpdateCheck() {
    if (!automaticUpdateChecks_ || startupUpdateCheckScheduled_)
        return;
    int delay = 1500;
#ifndef NDEBUG
    const bool customEndpoint = qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL");
    if (customEndpoint) delay = 100;
#else
    constexpr bool customEndpoint = false;
#endif
    if (!customEndpoint && repositorySlug().isEmpty())
        return;
    startupUpdateCheckScheduled_ = true;
    QTimer::singleShot(delay, this, [this] {
        // Recheck the preference after the startup delay. A manual check or
        // download started meanwhile already owns the update state.
        if (automaticUpdateChecks_ && updateState_ == QStringLiteral("idle"))
            checkForUpdates();
    });
}

bool AppSettings::automaticUpdateAvailable() const {
    return updateState_ == QStringLiteral("available") && latestVersion_ != ignoredUpdateVersion_;
}

bool AppSettings::canUseSparkle() const {
#ifdef MVPVIEW_HAS_SPARKLE
    return isAllowedUpdateUrl(macAppcastUrl_) && MacUpdateDriver::isConfigured();
#else
    return false;
#endif
}

bool AppSettings::canDownloadInstaller() const {
    return isAllowedUpdateUrl(installerUrl_) && !expectedInstallerSha256_.isEmpty();
}

bool AppSettings::canStartUpdate() const {
    return canUseSparkle() || canDownloadInstaller();
}

bool AppSettings::hasVerifiedUpdateSignature() const {
    if (installerSignatureVerified_) return true;
#ifndef NDEBUG
    if (qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL") && updatePublicKey().isEmpty()) {
        return true;
    }
#endif
    return false;
}

bool AppSettings::canInstallUpdate() const {
#ifdef Q_OS_WIN
    return canDownloadInstaller() && isInstalledWindowsCopy() && hasVerifiedUpdateSignature();
#else
    return canUseSparkle();
#endif
}

void AppSettings::checkForUpdates(bool showDetails) {
    if (updateState_ == QStringLiteral("checking")) {
        showUpdateDetails_ = showUpdateDetails_ || showDetails;
        return;
    }
    if (updateState_ == QStringLiteral("downloading") ||
        updateState_ == QStringLiteral("verifying") ||
        updateState_ == QStringLiteral("ready") ||
        updateState_ == QStringLiteral("installing"))
        return;
    showUpdateDetails_ = showDetails;
    cancelUpdateRequested_ = false;
    installerUrl_.clear();
    macAppcastUrl_.clear();
    installerTag_.clear();
    installerAssetName_.clear();
    expectedInstallerSha256_.clear();
    expectedInstallerSignature_.clear();
    installerSignatureVerified_ = false;
    installerAssetSize_ = 0;
    updateError_.clear();
    releaseNotes_.clear();
    updateDownloadProgress_ = -1;
    clearDownloadedUpdate();
    setUpdateState(QStringLiteral("checking"));
    QUrl endpoint = latestReleaseApiUrl();
#ifndef NDEBUG
    if (qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL"))
        endpoint = QUrl(qEnvironmentVariable("MVPVIEW_UPDATE_API_URL"));
#endif
    if (!endpoint.isValid()) {
        setUpdateState(QStringLiteral("error"));
        return;
    }
    QNetworkRequest request{endpoint};
    const bool fromCos = hasUpdateMirror() &&
                         endpoint.host().compare(updateMirrorHost(), Qt::CaseInsensitive) == 0;
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Lumen/%1").arg(applicationVersion()));
    request.setRawHeader("Accept", fromCos ? "application/json" : "application/vnd.github+json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         fromCos ? QNetworkRequest::SameOriginRedirectPolicy
                                 : QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30'000);
    if (!updateCheckWorker_) {
        updateCheckWorker_ = new QObject;
        updateCheckWorker_->moveToThread(&updateCheckThread_);
        connect(&updateCheckThread_, &QThread::finished, updateCheckWorker_, &QObject::deleteLater);
        updateCheckThread_.setObjectName(QStringLiteral("Release update check"));
        updateCheckThread_.start();
    }

    // Qt can resolve the system proxy synchronously when initiating an HTTP request.
    auto* worker = updateCheckWorker_;
    QMetaObject::invokeMethod(worker, [this, worker, request, fromCos] {
        auto* manager = new QNetworkAccessManager(worker);
        auto* reply = manager->get(request);
        connect(reply, &QNetworkReply::finished, manager, [this, manager, reply, fromCos] {
            const QByteArray releaseData = reply->error() == QNetworkReply::NoError
                ? reply->readAll() : QByteArray{};
            QMetaObject::invokeMethod(this, [this, releaseData, fromCos] {
                finishUpdateCheck(releaseData, fromCos);
            }, Qt::QueuedConnection);
            manager->deleteLater();
        });
    }, Qt::QueuedConnection);
}

void AppSettings::finishUpdateCheck(const QByteArray& releaseData, bool fromCos) {
    PreferencesStore::setValue(PreferencesStore::Keys::kLastUpdateCheckUtc, QDateTime::currentDateTimeUtc());
    const QJsonObject release = QJsonDocument::fromJson(releaseData).object();
    const bool showDetails = std::exchange(showUpdateDetails_, false);
    const QString tag = release.value(QStringLiteral("tag_name")).toString();
    QString version = tag;
    while (version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        version.remove(0, 1);
    const QUrl url(fromCos ? QLatin1String(kDownloadPage)
                          : release.value(QStringLiteral("html_url")).toString());
    qsizetype versionLength = 0;
    const auto releaseVersion = QVersionNumber::fromString(version, &versionLength);
    if (releaseVersion.isNull() || versionLength != version.size() || !isAllowedUpdateUrl(url) ||
        (fromCos && (tag != QStringLiteral("v") + version || releaseVersion.segmentCount() != 3 ||
                     release.value(QStringLiteral("draft")).toBool() ||
                     release.value(QStringLiteral("prerelease")).toBool()))) {
        setUpdateState(QStringLiteral("error"));
        return;
    }
    const bool available =
        QVersionNumber::compare(releaseVersion,
                                QVersionNumber::fromString(applicationVersion())) > 0;
    if (!available) {
        setUpdateState(QStringLiteral("latest"), version, url);
        return;
    }

    releaseNotes_ = formatReleaseNotes(release.value(QStringLiteral("body")).toString(), version);
    const QString suffix = platformInstallerSuffix();
    const QRegularExpression sha256DigestPattern(
        QStringLiteral("^sha256:([0-9a-fA-F]{64})$"));
    const auto assetUrl = [fromCos, &tag](const QString& name) {
        return fromCos ? cosUrl(QStringLiteral("/releases/%1/%2").arg(tag, name))
                       : repositoryUrl(QStringLiteral("/releases/download/%1/%2").arg(tag, name));
    };
    const QJsonArray assets = release.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue& value : assets) {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
        const QUrl downloadUrl(
            asset.value(QStringLiteral("browser_download_url")).toString());
#ifdef MVPVIEW_HAS_SPARKLE
        if (name == QStringLiteral("lumen-appcast.xml") &&
            downloadUrl == assetUrl(name)) {
            macAppcastUrl_ = downloadUrl;
        }
#endif
        bool matchesDownloadUrl = downloadUrl == assetUrl(name);
#ifndef NDEBUG
        matchesDownloadUrl = matchesDownloadUrl ||
            (!fromCos && qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL"));
#endif
        const bool matchesInstaller = fromCos ? name == QStringLiteral("Lumen-") + tag + suffix
                                              : name.endsWith(suffix, Qt::CaseInsensitive);
        if (!suffix.isEmpty() && matchesInstaller &&
            QFileInfo(name).fileName() == name && matchesDownloadUrl) {
            const QRegularExpressionMatch digestMatch = sha256DigestPattern.match(
                asset.value(QStringLiteral("digest")).toString());
            const qint64 size = asset.value(QStringLiteral("size")).toInteger();
            if (!digestMatch.hasMatch() || !isAllowedUpdateUrl(downloadUrl) ||
                size < 0 || size > kMaximumUpdateInstallerBytes || (fromCos && size <= 0))
                continue;
            const QString sha256Hex = digestMatch.captured(1).toLower();
            QByteArray decodedSignature;
            bool signatureVerified = false;
            const QByteArray rawSig =
                asset.value(QStringLiteral("ed25519_signature")).toString().trimmed().toLatin1();
            if (!rawSig.isEmpty()) {
                const auto parsedSig = QByteArray::fromBase64Encoding(
                    rawSig, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
                if (parsedSig && parsedSig.decoded.size() == 64) {
                    decodedSignature = parsedSig.decoded;
                    const QByteArray publicKey = updatePublicKey();
                    if (publicKey.size() == 32 && size > 0) {
                        const QByteArray payload =
                            canonicalUpdateSignaturePayload(tag, name, size, sha256Hex);
                        signatureVerified = verifyEd25519Signature(publicKey, payload, decodedSignature);
                    }
                }
            }
            installerTag_ = tag;
            installerAssetName_ = name;
            installerUrl_ = downloadUrl;
            installerAssetSize_ = size;
            expectedInstallerSha256_ = sha256Hex;
            expectedInstallerSignature_ = std::move(decodedSignature);
            installerSignatureVerified_ = signatureVerified;
        }
    }
    setUpdateState(QStringLiteral("available"), version, url);
    if (showDetails) emit updateDetailsRequested();
}

void AppSettings::ignoreUpdate() {
    if (updateState_ != QStringLiteral("available")) return;
    ignoredUpdateVersion_ = latestVersion_;
    PreferencesStore::setValue(PreferencesStore::Keys::kIgnoredUpdateVersion, ignoredUpdateVersion_);
    emit updateStateChanged();
}

void AppSettings::startUpdate() {
    if ((updateState_ != QStringLiteral("available") && updateState_ != QStringLiteral("error")) ||
        !canStartUpdate())
        return;
    cancelUpdateRequested_ = false;
    updateError_.clear();
    updateDownloadProgress_ = -1;
    clearDownloadedUpdate();
    setUpdateState(QStringLiteral("downloading"), latestVersion_, releaseUrl_);
#ifdef MVPVIEW_HAS_SPARKLE
    if (canUseSparkle()) {
        if (!macUpdate_) macUpdate_ = std::make_unique<MacUpdateDriver>(
            [this](int progress) {
                updateDownloadProgress_ = progress;
                emit updateStateChanged();
            },
            [this](const QString& state) { setUpdateState(state, latestVersion_, releaseUrl_); },
            [this](const QString& error) {
                if (std::exchange(cancelUpdateRequested_, false)) {
                    updateDownloadProgress_ = -1;
                    setUpdateState(QStringLiteral("available"), latestVersion_, releaseUrl_);
                } else {
                    PreferencesStore::remove(PreferencesStore::Keys::kPendingUpdateVersion);
                    PreferencesStore::remove(PreferencesStore::Keys::kPendingReleaseUrl);
                    failUpdate(error);
                }
            });
        macUpdate_->start(macAppcastUrl_, latestVersion_);
        return;
    }
#endif
    // Start the network request after the update state change has reached QML.
    QTimer::singleShot(0, this, [this] {
        if (cancelUpdateRequested_) {
            cancelUpdateRequested_ = false;
            setUpdateState(QStringLiteral("available"), latestVersion_, releaseUrl_);
            return;
        }
        if (!networkManager_) networkManager_ = new QNetworkAccessManager(this);
        beginInstallerDownload();
    });
}

void AppSettings::beginInstallerDownload() {
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString updateDirectory = QDir(cacheRoot).filePath(QStringLiteral("updates"));
    if (cacheRoot.isEmpty() || !QDir().mkpath(updateDirectory)) {
        failUpdate(QCoreApplication::translate("UpdateErrors", "Could not create the update folder."));
        return;
    }
    cleanupUpdateDirectory(updateDirectory);
    if (!isAllowedUpdateUrl(installerUrl_) || installerAssetSize_ > kMaximumUpdateInstallerBytes) {
        failUpdate(QCoreApplication::translate("UpdateErrors", "The update download URL or size is not allowed."));
        return;
    }
    const QString targetPath = QDir(updateDirectory).filePath(installerAssetName_);
    updateFile_ = std::make_unique<QSaveFile>(targetPath);
    if (!updateFile_->open(QIODevice::WriteOnly)) {
        failUpdate(QCoreApplication::translate("UpdateErrors", "Could not save the installer. Details: %1").arg(updateFile_->errorString()));
        return;
    }
    updateHash_ = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    downloadedBytes_ = 0;

    QNetworkRequest request{installerUrl_};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Lumen/%1").arg(applicationVersion()));
    const bool fromMirror = hasUpdateMirror() &&
                            installerUrl_.host().compare(updateMirrorHost(), Qt::CaseInsensitive) == 0;
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         fromMirror
                             ? QNetworkRequest::SameOriginRedirectPolicy
                             : QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60'000);
    QNetworkReply* reply = networkManager_->get(request);
    activeUpdateReply_ = reply;
    connect(reply, &QNetworkReply::redirected, this, [this, reply](const QUrl& redirectUrl) {
        if (!isAllowedUpdateUrl(redirectUrl)) {
            updateError_ = QCoreApplication::translate(
                "UpdateErrors", "The update redirect target is not on an allowed host.");
            reply->abort();
        }
    });
    const qint64 maximumAllowedBytes = installerAssetSize_ > 0
        ? std::min(installerAssetSize_, kMaximumUpdateInstallerBytes)
        : kMaximumUpdateInstallerBytes;
    connect(reply, &QIODevice::readyRead, this, [this, reply, maximumAllowedBytes] {
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty() || !updateFile_ || !updateHash_)
            return;
        if (chunk.size() > maximumAllowedBytes - downloadedBytes_) {
            updateError_ = QCoreApplication::translate(
                "UpdateErrors", "The installer exceeded the expected download size limit.");
            reply->abort();
            return;
        }
        if (updateFile_->write(chunk) != chunk.size()) {
            updateError_ = QCoreApplication::translate("UpdateErrors", "Could not save the installer. Details: %1").arg(updateFile_->errorString());
            reply->abort();
            return;
        }
        updateHash_->addData(chunk);
        downloadedBytes_ += chunk.size();
    });
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64 total) {
                const qint64 expected = total > 0 ? total : installerAssetSize_;
                if (expected > 0) {
                    updateDownloadProgress_ =
                        qBound(0, static_cast<int>(received * 100 / expected), 100);
                }
                emit updateStateChanged();
            });
    connect(reply, &QNetworkReply::finished, this, [this, reply, targetPath, updateDirectory] {
        if (activeUpdateReply_ == reply)
            activeUpdateReply_.clear();
        const auto deleteReply = qScopeGuard([reply] { reply->deleteLater(); });
        if (cancelUpdateRequested_) {
            cancelUpdateRequested_ = false;
            if (updateFile_)
                updateFile_->cancelWriting();
            updateFile_.reset();
            updateHash_.reset();
            updateDownloadProgress_ = -1;
            setUpdateState(QStringLiteral("available"), latestVersion_, releaseUrl_);
            return;
        }
        if (!updateError_.isEmpty() || reply->error() != QNetworkReply::NoError) {
            const QString error = !updateError_.isEmpty() ? updateError_ : QCoreApplication::translate("UpdateErrors", "Download failed. Check your connection and try again. Details: %1").arg(reply->errorString());
            failUpdate(error);
            return;
        }
        setUpdateState(QStringLiteral("verifying"), latestVersion_, releaseUrl_);
        const QString actualSha256 = updateHash_ ? QString::fromLatin1(updateHash_->result().toHex()) : QString{};
        if (!updateFile_ || !updateHash_ || downloadedBytes_ <= 0 ||
            downloadedBytes_ > kMaximumUpdateInstallerBytes ||
            (installerAssetSize_ > 0 && downloadedBytes_ != installerAssetSize_) ||
            actualSha256 != expectedInstallerSha256_) {
            failUpdate(QCoreApplication::translate("UpdateErrors", "The installer failed SHA-256 verification. Download it again."));
            return;
        }
        const QByteArray publicKey = updatePublicKey();
        if (!publicKey.isEmpty() && canInstallUpdate()) {
            const QByteArray payload = canonicalUpdateSignaturePayload(
                installerTag_, installerAssetName_, downloadedBytes_, actualSha256);
            if (!verifyEd25519Signature(publicKey, payload, expectedInstallerSignature_)) {
                failUpdate(QCoreApplication::translate(
                    "UpdateErrors", "The installer failed cryptographic signature verification."));
                return;
            }
        }
        if (!updateFile_->commit()) {
            failUpdate(QCoreApplication::translate("UpdateErrors", "Could not save the installer. Details: %1").arg(updateFile_->errorString()));
            return;
        }
        updateFile_.reset();
        updateHash_.reset();
#ifdef Q_OS_WIN
        if (!verifyWindowsAuthenticodeIfRequired(targetPath)) {
            QFile::remove(targetPath);
            failUpdate(QCoreApplication::translate(
                "UpdateErrors", "The installer failed Windows code-signature verification."));
            return;
        }
#endif
        cleanupUpdateDirectory(updateDirectory, targetPath);
        downloadedUpdatePath_ = targetPath;
        updateDownloadProgress_ = 100;
        setUpdateState(canInstallUpdate() ? QStringLiteral("ready") : QStringLiteral("downloaded"),
                       latestVersion_, releaseUrl_);
    });
}

void AppSettings::cancelUpdateDownload() {
    if (updateState_ != QStringLiteral("downloading")) return;
    cancelUpdateRequested_ = true;
#ifdef MVPVIEW_HAS_SPARKLE
    if (canUseSparkle() && macUpdate_) {
        macUpdate_->cancel();
        return;
    }
#endif
    if (activeUpdateReply_)
        activeUpdateReply_->abort();
}

void AppSettings::openDownloadedUpdate() {
    if (updateState_ != QStringLiteral("downloaded") || verifyingUpdate_) return;
    verifyingUpdate_ = true;
    const QPointer<AppSettings> self(this);
    const QString path = downloadedUpdatePath_;
    const QString tag = installerTag_;
    const QString assetName = installerAssetName_;
    const qint64 assetSize = installerAssetSize_;
    const QString expectedSha = expectedInstallerSha256_;
    const QByteArray expectedSig = expectedInstallerSignature_;
    updateVerifyPool_.start([self, path, tag, assetName, assetSize, expectedSha, expectedSig] {
        const bool verified = verifyCommittedInstallerFile(
            path, tag, assetName, assetSize, expectedSha, expectedSig, false);
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, path, verified] {
            if (!self) return;
            self->verifyingUpdate_ = false;
            if (self->updateState_ != QStringLiteral("downloaded") ||
                self->downloadedUpdatePath_ != path) return;
            if (!verified) {
                self->failUpdate(QCoreApplication::translate(
                    "UpdateErrors", "The downloaded installer failed verification. Download it again."));
                return;
            }
#ifdef Q_OS_WIN
            const bool opened = QProcess::startDetached(path, {});
#else
            const bool opened = QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#endif
            if (!opened)
                self->failUpdate(QCoreApplication::translate("UpdateErrors", "Could not open the downloaded installer. Try downloading it again."));
        }, Qt::QueuedConnection);
    });
}

void AppSettings::installPreparedUpdate() {
    if (updateState_ != QStringLiteral("ready") || verifyingUpdate_) return;
#ifdef MVPVIEW_HAS_SPARKLE
    rememberPendingUpdate();
    setUpdateState(QStringLiteral("installing"), latestVersion_, releaseUrl_);
    macUpdate_->install();
#elif defined(Q_OS_WIN)
    const bool requireSignature =
#ifndef NDEBUG
        !qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL") || !updatePublicKey().isEmpty();
#else
        true;
#endif
    if (!isInstalledWindowsCopy() || !hasVerifiedUpdateSignature()) {
        failUpdate(QCoreApplication::translate(
            "UpdateErrors", "The update installer could not be verified. Download it again."));
        return;
    }
    verifyingUpdate_ = true;
    const QPointer<AppSettings> self(this);
    const QString path = downloadedUpdatePath_;
    const QString tag = installerTag_;
    const QString assetName = installerAssetName_;
    const qint64 assetSize = installerAssetSize_;
    const QString expectedSha = expectedInstallerSha256_;
    const QByteArray expectedSig = expectedInstallerSignature_;
    updateVerifyPool_.start([self, path, tag, assetName, assetSize, expectedSha, expectedSig, requireSignature] {
        const bool verified = verifyCommittedInstallerFile(
            path, tag, assetName, assetSize, expectedSha, expectedSig, requireSignature);
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, path, verified] {
            if (!self) return;
            self->verifyingUpdate_ = false;
            if (self->updateState_ != QStringLiteral("ready") ||
                self->downloadedUpdatePath_ != path) return;
            if (!verified) {
                self->failUpdate(QCoreApplication::translate(
                    "UpdateErrors", "The update installer could not be verified. Download it again."));
                return;
            }
            if (!QProcess::startDetached(path,
                                         {QStringLiteral("/S"),
                                          QStringLiteral("/UPDATEPID=%1").arg(QCoreApplication::applicationPid())})) {
                self->failUpdate(QCoreApplication::translate("UpdateErrors", "Could not start the update installer. Try again."));
                return;
            }
            self->rememberPendingUpdate();
            self->setUpdateState(QStringLiteral("installing"), self->latestVersion_, self->releaseUrl_);
            emit self->quitForUpdateRequested();
        }, Qt::QueuedConnection);
    });
#endif
}

void AppSettings::rememberPendingUpdate() {
    QSettings settings;
    settings.setValue(QLatin1String(kPendingUpdateVersionKey), latestVersion_);
    settings.setValue(QLatin1String(kPendingReleaseUrlKey), releaseUrl_);
    settings.sync();
}

void AppSettings::failUpdate(const QString& error) {
    diagnostics::event(diagnostics::Level::Error, diagnostics::updates(), QStringLiteral("update.failed"), {{"reason", error}}, true);
    if (updateFile_)
        updateFile_->cancelWriting();
    updateFile_.reset();
    updateHash_.reset();
    updateDownloadProgress_ = -1;
    updateError_ = error;
    setUpdateState(QStringLiteral("error"), latestVersion_, releaseUrl_);
}

void AppSettings::clearDownloadedUpdate() {
    downloadedUpdatePath_.clear();
    updateFile_.reset();
    updateHash_.reset();
}

bool AppSettings::isAllowedUpdateUrl(const QUrl& url) const {
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty())
        return false;
#ifndef NDEBUG
    if (qEnvironmentVariableIsSet("MVPVIEW_UPDATE_API_URL")) {
        const QUrl custom(qEnvironmentVariable("MVPVIEW_UPDATE_API_URL"));
        if (custom.isValid() &&
            url.scheme().compare(custom.scheme(), Qt::CaseInsensitive) == 0 &&
            url.host().compare(custom.host(), Qt::CaseInsensitive) == 0 &&
            url.port() == custom.port()) {
            return true;
        }
    }
#endif
    if (url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0)
        return false;
    if (url.port() != -1 && url.port() != 443)
        return false;

    const QString host = url.host().toLower();
    if (host == QStringLiteral("github.com") ||
        host == QStringLiteral("api.github.com") ||
        host == QStringLiteral("objects.githubusercontent.com") ||
        host == QStringLiteral("release-assets.githubusercontent.com")) {
        return true;
    }
    const QString downloadHost = QUrl(QLatin1String(kDownloadPage)).host().toLower();
    if (!downloadHost.isEmpty() && host == downloadHost)
        return true;
    const QString mirrorHost = updateMirrorHost().toLower();
    if (!mirrorHost.isEmpty() && host == mirrorHost)
        return true;
    return false;
}

void AppSettings::openRepository() const {
    QUrl url = repositoryUrl();
    if (url.isValid())
        QDesktopServices::openUrl(url);
}

void AppSettings::setLoggingEnabled(bool enabled) {
    if (loggingEnabled_ == enabled) return;
    loggingEnabled_ = enabled;
    PreferencesStore::setValue(PreferencesStore::Keys::kDiagnosticsLoggingEnabled, enabled);
    emit diagnosticsChanged();
    diagnostics::event(diagnostics::Level::Info, diagnostics::settings(), QStringLiteral("settings.logging"), {{"enabled", enabled}}, true);
}
void AppSettings::setLogLevel(const QString& level) {
    const QString normalized = diagnostics::levelName(diagnostics::parseLevel(level));
    if (logLevel_ == normalized) return;
    logLevel_ = normalized;
    PreferencesStore::setValue(PreferencesStore::Keys::kDiagnosticsLogLevel, normalized);
    emit diagnosticsChanged();
    diagnostics::event(diagnostics::Level::Info, diagnostics::settings(), QStringLiteral("settings.log_level"), {{"level", normalized}}, true);
}
void AppSettings::setCrashReportingEnabled(bool enabled) {
    if (crashReportingEnabled_ == enabled) return;
    crashReportingEnabled_ = enabled;
    PreferencesStore::setValue(PreferencesStore::Keys::kDiagnosticsCrashReportingEnabled, enabled);
    emit diagnosticsChanged();
    diagnostics::event(diagnostics::Level::Info, diagnostics::settings(), QStringLiteral("settings.crash_capture"), {{"enabledNextStart", enabled}}, true);
}

void AppSettings::restoreDefaults() {
    setLoggingEnabled(true);
    setLogLevel(QStringLiteral("Info"));
    setCrashReportingEnabled(true);
    setLanguage(QStringLiteral("system"));
    setTheme(QStringLiteral("system"));
    setRestoreLastDirectory(true);
    setKeepViewerRunning(false);
    setConfirmTrash(true);
    setAutomaticUpdateChecks(true);
    if (!ignoredUpdateVersion_.isEmpty()) {
        ignoredUpdateVersion_.clear();
        PreferencesStore::remove(PreferencesStore::Keys::kIgnoredUpdateVersion);
        emit updateStateChanged();
    }
    setApplyEmbeddedColorProfiles(true);
    setPreserveHighBitDepth(true);
    setDisplayColorSpace(QStringLiteral("auto"));
    setHonorExifOrientation(true);
    setCanvasBackground(QStringLiteral("neutral"));
    setThumbnailPresentation(QStringLiteral("fit"));
    setShowThumbnailFormatBadges(true);
    setSmoothDisplay(true);
    resetShortcuts();
}

QString AppSettings::deleteSoftwareCache() {
    if (!application_)
        return tr("The application cannot be closed automatically.");

    QSettings settings;
    settingsFileToDelete = settings.fileName();
    settings.clear();
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return tr("The application settings could not be cleared.");

    appDirectoriesToDelete = localAppDirectories();
    gSoftwareCacheDeletionRequested = true;
    // Let the confirmation dialog finish the current event before shutdown begins.
    QTimer::singleShot(0, application_, &QCoreApplication::quit);
    return {};
}

bool AppSettings::softwareCacheDeletionRequested() {
    return gSoftwareCacheDeletionRequested;
}

QString AppSettings::finishSoftwareCacheDeletion() {
    if (!softwareCacheDeletionRequested())
        return {};

    QStringList failures;
    for (const QString& path : std::as_const(appDirectoriesToDelete)) {
        QDir directory(path);
        if (directory.exists() && !directory.removeRecursively())
            failures.append(path);
    }

    // Native settings may live outside the app data directories (for example, a macOS plist).
    // Registry settings are cleared above and do not present an absolute filesystem path here.
    if (!settingsFileToDelete.isEmpty() && QFileInfo(settingsFileToDelete).isAbsolute()) {
        if (QFileInfo::exists(settingsFileToDelete) && !QFile::remove(settingsFileToDelete))
            failures.append(settingsFileToDelete);
        const QString lockFile = settingsFileToDelete + QStringLiteral(".lock");
        if (QFileInfo::exists(lockFile) && !QFile::remove(lockFile))
            failures.append(lockFile);
    }

    if (failures.isEmpty())
        return {};
    return tr("Some local application data could not be removed: %1")
        .arg(failures.join(QStringLiteral(", ")));
}

void AppSettings::applyLanguage() {
    if (!application_)
        return;
    application_->removeTranslator(&translator_);
    application_->removeTranslator(&qtTranslator_);
    if (language_ == QStringLiteral("zh_CN")) {
        QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    } else if (language_ == QStringLiteral("en")) {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    } else {
        QLocale::setDefault(QLocale::system());
    }
    if (effectiveLanguage() == QStringLiteral("zh_CN")) {
        const QStringList qtTranslationDirs = {
            QLibraryInfo::path(QLibraryInfo::TranslationsPath),
            QCoreApplication::applicationDirPath() + QStringLiteral("/translations"),
            QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/translations"),
        };
        for (const QString& dir : qtTranslationDirs) {
            if (!dir.isEmpty() && qtTranslator_.load(QStringLiteral("qtbase_zh_CN"), dir)) {
                application_->installTranslator(&qtTranslator_);
                break;
            }
        }
        if (translator_.load(QStringLiteral(":/i18n/lumen_zh_CN.qm"))) {
            application_->installTranslator(&translator_);
        }
    }
}

void AppSettings::setUpdateState(const QString& state, const QString& latestVersion,
                                 const QUrl& releaseUrl) {
    if (updateState_ == state && latestVersion_ == latestVersion && releaseUrl_ == releaseUrl)
        return;
    diagnostics::event(state == QStringLiteral("error") ? diagnostics::Level::Error : diagnostics::Level::Info,
                       diagnostics::updates(), QStringLiteral("update.state"), {{"state", state}}, true);
    updateState_ = state;
    latestVersion_ = latestVersion;
    releaseUrl_ = releaseUrl;
    emit updateStateChanged();
}

QString AppSettings::normalizedLanguage(const QString& language) {
    return language == QStringLiteral("zh_CN") || language == QStringLiteral("en")
               ? language
               : QStringLiteral("system");
}

QString AppSettings::normalizedTheme(const QString& theme) {
    return theme == QStringLiteral("light") || theme == QStringLiteral("dark")
               ? theme
               : QStringLiteral("system");
}

QString AppSettings::normalizedCanvasBackground(const QString& background) {
    return background == QStringLiteral("dark") || background == QStringLiteral("black") ||
                   background == QStringLiteral("white")
               ? background
               : QStringLiteral("neutral");
}

} // namespace mvpview
