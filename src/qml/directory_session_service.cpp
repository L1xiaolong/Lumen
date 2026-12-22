#include "qml/directory_session_service.h"

#include "io/directory_scanner.h"
#include "platform/platform_services.h"
#include "qml/app_settings.h"
#include "qml/preferences_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantList>
#include <QVariantMap>

#include <mutex>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <cerrno>
#include <dirent.h>
#endif

namespace mvpview {
namespace {

struct ManagedAccessPoolState {
    std::mutex mutex;
    std::shared_ptr<QThreadPool> pool;
    QCoreApplication* owner = nullptr;
    bool shuttingDown = false;
};

ManagedAccessPoolState& accessPoolState() {
    static ManagedAccessPoolState state;
    return state;
}

#ifdef Q_OS_WIN
QString windowsDriveRoot(const QString& path) {
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.size() >= 2 && native.at(1) == QLatin1Char(':')) {
        return native.left(2) + QStringLiteral("\\");
    }
    if (native.startsWith(QStringLiteral("\\\\"))) {
        const QStringList parts = native.mid(2).split(QLatin1Char('\\'), Qt::SkipEmptyParts);
        if (parts.size() >= 2) {
            return QStringLiteral("\\\\%1\\%2\\").arg(parts.at(0), parts.at(1));
        }
    }
    return {};
}

QString windowsSystemDriveRoot() {
    wchar_t windowsDirectory[MAX_PATH]{};
    const UINT length = GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        const QString root = windowsDriveRoot(QString::fromWCharArray(windowsDirectory, length));
        if (!root.isEmpty()) return root;
    }
    return QStringLiteral("C:\\");
}
#endif

} // namespace

void DirectorySessionService::ViewportScrollLru::ensureLoaded(const QSettings& settings) {
    if (loaded) return;
    loaded = true;
    const QVariantList ordered =
        settings.value(QStringLiteral("browser/scrollPositionsLru")).toList();
    for (const QVariant& item : ordered) {
        const QVariantMap map = item.toMap();
        const QString path = map.value(QStringLiteral("path")).toString();
        const qreal offset = map.value(QStringLiteral("offset")).toReal();
        if (!path.isEmpty() && offset > 0) touch(path, offset, /*appendTail=*/true);
    }
    if (entries.isEmpty()) {
        const QVariantMap legacy =
            settings.value(QStringLiteral("browser/scrollPositions")).toMap();
        for (auto it = legacy.constBegin(); it != legacy.constEnd(); ++it) {
            const qreal offset = it.value().toReal();
            if (!it.key().isEmpty() && offset > 0) touch(it.key(), offset, /*appendTail=*/true);
        }
    }
}

void DirectorySessionService::ViewportScrollLru::touch(const QString& directory, qreal offset,
                                                       bool appendTail) {
    if (directory.isEmpty() || offset <= 0) return;
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries[i].first == directory) {
            entries.removeAt(i);
            break;
        }
    }
    if (appendTail) {
        if (entries.size() < kMaxSavedScrollPositions) entries.append({directory, offset});
    } else {
        entries.prepend({directory, offset});
        while (entries.size() > kMaxSavedScrollPositions) entries.removeLast();
    }
}

qreal DirectorySessionService::ViewportScrollLru::lookupAndTouch(const QString& directory) {
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries[i].first == directory) {
            const auto entry = entries.takeAt(i);
            entries.prepend(entry);
            return entry.second;
        }
    }
    return 0;
}

void DirectorySessionService::ViewportScrollLru::persist() const {
    if (AppSettings::softwareCacheDeletionRequested()) return;
    QVariantList ordered;
    ordered.reserve(entries.size());
    QVariantMap legacy;
    for (const auto& [path, offset] : entries) {
        if (path.isEmpty() || offset <= 0) continue;
        ordered.append(QVariantMap{
            {QStringLiteral("path"), path},
            {QStringLiteral("offset"), offset},
        });
        legacy.insert(path, offset);
    }
    PreferencesStore::setValue(PreferencesStore::Keys::kBrowserScrollPositionsLru, ordered);
    PreferencesStore::setValue(PreferencesStore::Keys::kBrowserScrollPositionsLegacy, legacy);
}

DirectorySessionService::ViewportScrollLru& DirectorySessionService::sharedViewportScrollLru() {
    static ViewportScrollLru lru;
    return lru;
}

#ifdef Q_OS_MACOS
DirectoryAccess DirectorySessionService::checkDirectoryAccess(const QString& path) {
    // macOS-protected folders can allow metadata queries but deny listing their contents.
    const QByteArray nativePath = QFile::encodeName(path);
    if (DIR* directory = ::opendir(nativePath.constData())) {
        ::closedir(directory);
        return DirectoryScanner::isBrowsableEntry(QFileInfo(path))
                   ? DirectoryAccess::Allowed
                   : DirectoryAccess::Unavailable;
    }
    switch (errno) {
    case EACCES:
    case EPERM: return DirectoryAccess::Denied;
    case ENOENT: return DirectoryAccess::Missing;
    case ENOTDIR: return DirectoryAccess::NotDirectory;
    default: return DirectoryAccess::Unavailable;
    }
}
#endif

QString DirectorySessionService::startupFallbackDirectory() {
#ifdef Q_OS_WIN
    return windowsSystemDriveRoot();
#else
    return QDir::homePath();
#endif
}

std::optional<QString> DirectorySessionService::resolveStartupDirectory(const QString& path) {
#ifdef Q_OS_MACOS
    const auto access = checkDirectoryAccess(path);
    if (access == DirectoryAccess::Denied) return std::nullopt;
    if (access == DirectoryAccess::Allowed) return QFileInfo(path).absoluteFilePath();
    return startupFallbackDirectory();
#else
    const QFileInfo info(path);
    return info.isDir() && DirectoryScanner::isBrowsableEntry(info) ? info.absoluteFilePath()
                                                                    : startupFallbackDirectory();
#endif
}

std::shared_ptr<const NetworkFolderAccess> DirectorySessionService::defaultNetworkFolderAccess() {
    auto access = std::make_shared<NetworkFolderAccess>();
    access->isRemote = [](const QString& path) {
        return PlatformServices::isRemoteNetworkPath(path);
    };
    access->read = [](const QString& path) -> std::optional<QVector<ImageFileRecord>> {
        const QFileInfo info(path);
        if (!info.exists() || !info.isDir() || !info.isReadable() ||
            !DirectoryScanner::isBrowsableEntry(info)) {
            return std::nullopt;
        }
#ifdef Q_OS_WIN
        // An empty share is valid; a redirector/access error is not an empty folder.
        const QString pattern = QDir::toNativeSeparators(QDir(path).filePath(QStringLiteral("*")));
        WIN32_FIND_DATAW data{};
        const HANDLE handle = FindFirstFileW(reinterpret_cast<LPCWSTR>(pattern.utf16()), &data);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) return std::nullopt;
        } else {
            FindClose(handle);
        }
#endif
        return DirectoryScanner::scan(path);
    };
    return access;
}

void DirectorySessionService::shutdownPools() {
    std::shared_ptr<QThreadPool> pool;
    {
        auto& state = accessPoolState();
        std::lock_guard lock(state.mutex);
        state.shuttingDown = true;
        pool = std::move(state.pool);
    }
    if (pool) {
        pool->clear();
        pool->waitForDone();
    }
}

std::shared_ptr<QThreadPool> DirectorySessionService::directoryAccessPool() {
    auto* app = QCoreApplication::instance();
    if (!app) return {};
    auto& state = accessPoolState();
    std::lock_guard lock(state.mutex);
    if (state.owner != app) {
        state.owner = app;
        state.shuttingDown = false;
        state.pool.reset();
        QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] {
            DirectorySessionService::shutdownPools();
        });
        qAddPostRoutine(DirectorySessionService::shutdownPools);
    }
    if (state.shuttingDown) return {};
    if (!state.pool) {
        state.pool = std::make_shared<QThreadPool>();
        state.pool->setMaxThreadCount(2);
        state.pool->setExpiryTimeout(10'000);
    }
    return state.pool;
}

QStringList DirectorySessionService::localDropPaths(const QList<QUrl>& urls) {
    QStringList paths;
    for (const auto& url : urls) {
        if (!url.isLocalFile() || !QDir::isAbsolutePath(url.toLocalFile())) return {};
        paths.append(url.toLocalFile());
    }
    return paths;
}

QString DirectorySessionService::dropPathIdentity(const QString& path) {
    const auto canonical = QFileInfo(path).canonicalFilePath();
    QString key = QDir::cleanPath(canonical.isEmpty() ? path : canonical);
#ifdef Q_OS_MACOS
    key = key.normalized(QString::NormalizationForm_C);
#elif defined(Q_OS_WIN)
    key = key.toCaseFolded();
#endif
    return key;
}

QStringList DirectorySessionService::dragSelectionIdentity(const QStringList& paths) {
    QStringList keys;
    for (const auto& path : paths) keys.append(dropPathIdentity(path));
    keys.sort();
    return keys;
}

} // namespace mvpview
