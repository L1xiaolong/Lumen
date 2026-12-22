#include "diagnostics/diagnostics.h"
#include "qml/app_settings.h"
#include "qml/browse_controller.h"
#include "qml/file_catalog_bus.h"

#include "core/comparison_pixel_probe.h"
#include "core/format_utils.h"
#include "core/platform_path.h"
#include "core/raw_plane_access.h"
#include "io/directory_scanner.h"
#include "io/drop_copy_operation.h"
#include "io/file_undo_operations.h"
#include "io/image_edit_snapshot.h"
#include "io/image_exporter.h"
#include "io/image_loader.h"
#include "io/image_transformer.h"
#include "io/raw_preset_store.h"
#include "io/raw_image_decoder.h"
#include "io/single_file_rename.h"
#include "io/batch_rename.h"
#include "io/supported_image_formats.h"
#include "platform/platform_services.h"
#include "platform/image_export_picker.h"
#include "browser/file_clipboard.h"
#include "browser/thumbnail_model.h"

#include <QCoreApplication>
#include <QClipboard>
#include <QStorageInfo>
#include <QElapsedTimer>
#include <QDir>
#include <QDrag>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImageReader>
#include <QLocale>
#include <QMimeData>
#include <QMutexLocker>
#include <QPixmap>
#include <QPointer>
#include <QPromise>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <exception>
#include <mutex>
#include <new>
#include <type_traits>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <cerrno>
#include <dirent.h>
#endif

namespace mvpview {
namespace {
// GUI-thread-only history and admission shared by all browser panes and views.
struct GlobalHistoryObserver {
    QPointer<QObject> context;
    std::function<void()> notify;
};
QVector<GlobalHistoryObserver> globalHistoryObservers;
QSet<BrowseController*> transformObservers;
QStringList imageOperationPaths;
QStringList activeFileDragPaths;
enum class UndoKind { ImageEdit, Rename, Move, Copy, NewFolder, Trash };
struct UndoItem {
    QString path;
    QString originalPath;
    std::function<QString()> reverse;
    std::optional<RawImageParameters> loadedRaw;
    QVector<QPair<QString, QString>> renames{};
    bool directory = false;
};
using UndoItems = QVector<UndoItem>;
struct UndoOperation {
    quint64 id;
    UndoKind kind;
    UndoItems items;
};
std::deque<UndoOperation> undoHistory;
std::deque<UndoOperation> redoHistory;
constexpr size_t maximumUndoSteps = 20;
quint64 undoSerial = 0;
quint64 transferSerial = 0;
QHash<quint64, QStringList> transfersInProgress;
QString transformInProgress() {
    return QCoreApplication::translate("FileOperations", "A file operation is in progress. Please wait.");
}

constexpr int maximumResizeDimension = 100'000;

QString resizeDimensionsError() {
    return QCoreApplication::translate("FileOperations", "Enter dimensions between 1 and 100,000 pixels.");
}

QString rawParametersRequired() {
    return QCoreApplication::translate("FileOperations", "Configure the RAW/YUV dimensions and pixel format first.");
}

std::optional<RawImageParameters> transformRawParameters(
    const QString& path, const std::optional<RawImageParameters>& loaded) {
    if (loaded || !RawPresetStore::isHeaderlessImage(path)) return loaded;
    return RawPresetStore::resolveForFile(QFileInfo(path));
}

QHash<QString, std::optional<RawImageParameters>> loadedRawParameters(ImageLoader* loader,
                                                                      const QStringList& paths) {
    QHash<QString, std::optional<RawImageParameters>> parameters;
    for (const QString& path : paths) {
        if (const auto raw = loader->rawParameters(path)) parameters.insert(path, raw);
    }
    return parameters;
}

QString resizeTargetError(const QSize& size, const std::optional<RawImageParameters>& raw) {
    if (size.isEmpty() || size.width() > maximumResizeDimension || size.height() > maximumResizeDimension)
        return resizeDimensionsError();
    if (raw && raw->isYuv() && (size.width() % 2 != 0 || size.height() % 2 != 0))
        return QCoreApplication::translate("FileOperations", "YUV 4:2:0 output dimensions must be even.");
    if (raw && !raw->isYuv()) {
        const int alignment = bayerSampleBlockSize(raw->bayerSampling) * 2;
        if (size.width() < alignment || size.height() < alignment ||
            size.width() % alignment != 0 || size.height() % alignment != 0) {
            return QCoreApplication::translate(
                "FileOperations",
                "Bayer RAW output dimensions must be multiples of %1.").arg(alignment);
        }
    }
    return {};
}

QString resizeImage(const QString& path, const QSize& size, const std::optional<RawImageParameters>& raw) {
    QJsonObject context{{"operation", diagnostics::operationId()}, {"file", diagnostics::fileId(path)},
                        {"width", size.width()}, {"height", size.height()}};
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("resize.begin"), context, true);
    const QString error = ImageTransformer::resize(path, size, raw);
    if (!error.isEmpty()) context.insert(QStringLiteral("reason"), error);
    diagnostics::event(error.isEmpty() ? diagnostics::Level::Info : diagnostics::Level::Error, diagnostics::files(),
        error.isEmpty() ? QStringLiteral("resize.complete") : QStringLiteral("resize.failed"), context, true);
    return error;
}

void notifyTransformAvailability() {
    for (auto* browser : std::as_const(transformObservers)) emit browser->selectionChanged();
    for (auto it = globalHistoryObservers.begin(); it != globalHistoryObservers.end();) {
        if (!it->context) {
            it = globalHistoryObservers.erase(it);
        } else {
            it->notify();
            ++it;
        }
    }
}

constexpr int kMaxSavedScrollPositions = 12;

// Shared ordered LRU across all browse panes (GUI thread only) so multi-pane
// instances merge their scroll history cleanly and evict the least-recently-used
// folder instead of clobbering each other or erasing arbitrary hash buckets.
struct SharedViewportScrollLru {
    QList<QPair<QString, qreal>> entries;
    bool loaded = false;

    void ensureLoaded(const QSettings& settings) {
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

    void touch(const QString& directory, qreal offset, bool appendTail = false) {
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

    qreal lookupAndTouch(const QString& directory) {
        for (qsizetype i = 0; i < entries.size(); ++i) {
            if (entries[i].first == directory) {
                const auto entry = entries.takeAt(i);
                entries.prepend(entry);
                return entry.second;
            }
        }
        return 0;
    }

    void persist() const {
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
        QSettings settings;
        settings.setValue(QStringLiteral("browser/scrollPositionsLru"), ordered);
        settings.setValue(QStringLiteral("browser/scrollPositions"), legacy);
    }
};

SharedViewportScrollLru& sharedViewportScrollLru() {
    static SharedViewportScrollLru lru;
    return lru;
}

void recordUndoOperation(UndoKind kind, UndoItems items) {
    if (items.isEmpty()) return;
    redoHistory.clear();
    undoHistory.push_back({++undoSerial, kind, std::move(items)});
    if (undoHistory.size() > maximumUndoSteps) undoHistory.pop_front();
    notifyTransformAvailability();
}

QString undoOperationName(UndoKind kind) {
    switch (kind) {
    case UndoKind::ImageEdit: return QCoreApplication::translate("BrowseController", "Image edit");
    case UndoKind::Rename: return QCoreApplication::translate("BrowseController", "Rename");
    case UndoKind::Move: return QCoreApplication::translate("BrowseController", "Move");
    case UndoKind::Copy: return QCoreApplication::translate("BrowseController", "Copy");
    case UndoKind::NewFolder: return QCoreApplication::translate("BrowseController", "New folder");
    case UndoKind::Trash: return QCoreApplication::translate("BrowseController", "Move to Trash");
    }
    return {};
}

QString runTrackedEdit(const QString& path, bool restoringOriginal,
                       const std::optional<RawImageParameters>& loadedRaw,
                       const std::function<QString()>& work, UndoItems& batch) {
    QString error;
    std::shared_ptr<ImageEditSnapshot> snapshot;
    try {
        snapshot = ImageEditSnapshot::capture(path, restoringOriginal, error);
        if (snapshot) error = work();
    }
    catch (const std::bad_alloc&) { error = QCoreApplication::translate("FileOperations", "Not enough memory to process the image. Close other images and try again."); }
    catch (const std::exception&) { error = QCoreApplication::translate("FileOperations", "Image processing failed. Reopen the image and try again."); }
    if (snapshot && snapshot->recordEditedState(error.isEmpty())) {
        batch.append({path, path, [snapshot = std::move(snapshot)]() mutable {
            QString failure;
            auto opposite = ImageEditSnapshot::capture(snapshot->path(), true, failure);
            if (!opposite) return failure;
            failure = snapshot->undo();
            if (failure.isEmpty()) {
                opposite->recordEditedState(true);
                snapshot = std::move(opposite);
            }
            return failure;
        }, loadedRaw});
    }
    return error;
}

bool conflictsWithTransform(const QStringList& paths) {
    const auto intersects = [&](const QStringList& operationPaths) {
        for (const auto& path : paths) {
            for (const auto& processingPath : operationPaths) {
                if (PlatformPath::isPathInside(processingPath, path) ||
                    PlatformPath::isPathInside(path, processingPath)) {
                    return true;
                }
            }
        }
        return false;
    };
    if (intersects(imageOperationPaths)) return true;
    return std::any_of(transfersInProgress.cbegin(), transfersInProgress.cend(), intersects);
}
#ifdef Q_OS_WIN
QString windowsDriveRoot(const QString& path) {
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.size() >= 2 && native.at(1) == QLatin1Char(':'))
        return native.left(2) + QStringLiteral("\\");
    if (native.startsWith(QStringLiteral("\\\\"))) {
        const QStringList parts = native.mid(2).split(QLatin1Char('\\'), Qt::SkipEmptyParts);
        if (parts.size() >= 2)
            return QStringLiteral("\\\\%1\\%2\\").arg(parts.at(0), parts.at(1));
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

QString startupFallbackDirectory() {
#ifdef Q_OS_WIN
    return windowsSystemDriveRoot();
#else
    return QDir::homePath();
#endif
}

#ifdef Q_OS_MACOS
enum class DirectoryAccess { Allowed, Denied, Missing, NotDirectory, Unavailable };

DirectoryAccess checkDirectoryAccess(const QString& path) {
    // macOS-protected folders can allow metadata queries but deny listing their contents.
    const QByteArray nativePath = QFile::encodeName(path);
    if (DIR* directory = ::opendir(nativePath.constData())) {
        ::closedir(directory);
        return DirectoryScanner::isBrowsableEntry(QFileInfo(path))
            ? DirectoryAccess::Allowed : DirectoryAccess::Unavailable;
    } else {
        switch (errno) {
        case EACCES:
        case EPERM: return DirectoryAccess::Denied;
        case ENOENT: return DirectoryAccess::Missing;
        case ENOTDIR: return DirectoryAccess::NotDirectory;
        default: return DirectoryAccess::Unavailable;
        }
    }
}
#endif

std::optional<QString> resolveStartupDirectory(const QString& path) {
#ifdef Q_OS_MACOS
    const auto access = checkDirectoryAccess(path);
    if (access == DirectoryAccess::Denied) return std::nullopt;
    if (access == DirectoryAccess::Allowed) return QFileInfo(path).absoluteFilePath();
    return startupFallbackDirectory();
#else
    const QFileInfo info(path);
    return info.isDir() && DirectoryScanner::isBrowsableEntry(info)
        ? info.absoluteFilePath() : startupFallbackDirectory();
#endif
}

struct ManagedBackgroundPools {
    std::mutex mutex;
    std::shared_ptr<QThreadPool> directoryAccess;
    std::shared_ptr<QThreadPool> globalHistory;
    QCoreApplication* owner = nullptr;
    bool shuttingDown = false;
};

ManagedBackgroundPools& managedBackgroundPools() {
    static ManagedBackgroundPools pools;
    return pools;
}

void shutdownManagedBackgroundPools() {
    std::shared_ptr<QThreadPool> accessPool;
    std::shared_ptr<QThreadPool> historyPool;
    {
        auto& pools = managedBackgroundPools();
        std::lock_guard lock(pools.mutex);
        pools.shuttingDown = true;
        accessPool = std::move(pools.directoryAccess);
        historyPool = std::move(pools.globalHistory);
    }
    if (accessPool) {
        accessPool->clear();
        accessPool->waitForDone();
    }
    if (historyPool) {
        historyPool->clear();
        historyPool->waitForDone();
    }
}

void ensureManagedPoolsRegisteredLocked(ManagedBackgroundPools& pools, QCoreApplication* app) {
    if (pools.owner != app) {
        pools.owner = app;
        pools.shuttingDown = false;
        pools.directoryAccess.reset();
        pools.globalHistory.reset();
        QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] {
            shutdownManagedBackgroundPools();
        });
        qAddPostRoutine(shutdownManagedBackgroundPools);
    }
}

std::shared_ptr<QThreadPool> directoryAccessPool() {
    auto* app = QCoreApplication::instance();
    if (!app) return {};
    auto& pools = managedBackgroundPools();
    std::lock_guard lock(pools.mutex);
    ensureManagedPoolsRegisteredLocked(pools, app);
    if (pools.shuttingDown) return {};
    if (!pools.directoryAccess) {
        pools.directoryAccess = std::make_shared<QThreadPool>();
        pools.directoryAccess->setMaxThreadCount(2);
        pools.directoryAccess->setExpiryTimeout(10'000);
    }
    return pools.directoryAccess;
}

std::shared_ptr<QThreadPool> globalHistoryPool() {
    auto* app = QCoreApplication::instance();
    if (!app) return {};
    auto& pools = managedBackgroundPools();
    std::lock_guard lock(pools.mutex);
    ensureManagedPoolsRegisteredLocked(pools, app);
    if (pools.shuttingDown) return {};
    if (!pools.globalHistory) {
        pools.globalHistory = std::make_shared<QThreadPool>();
        pools.globalHistory->setMaxThreadCount(1);
        pools.globalHistory->setExpiryTimeout(10'000);
    }
    return pools.globalHistory;
}

template <typename Work, typename OnFinished>
void runDirectoryAccessTask(QObject* context, Work work, OnFinished onFinished) {
    using Result = std::invoke_result_t<Work>;
    auto* watcher = new QFutureWatcher<Result>(context);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, context,
                     [watcher, onFinished = std::move(onFinished)]() mutable {
        watcher->deleteLater();
        onFinished(watcher->future().takeResult());
    });
    QPromise<Result> promise;
    watcher->setFuture(promise.future());
    auto task = [work = std::move(work), promise = std::move(promise)]() mutable {
        promise.start();
        promise.addResult(work());
        promise.finish();
    };
    if (auto pool = directoryAccessPool()) {
        pool->start(std::move(task));
    } else {
        task();
    }
}

struct InitialDirectoryResult {
    std::optional<QString> directory;
    std::optional<QVector<ImageFileRecord>> snapshot;
    qint64 snapshotLoadMs = 0;
};

std::shared_ptr<const NetworkFolderAccess> defaultNetworkFolderAccess() {
    auto access = std::make_shared<NetworkFolderAccess>();
    access->isRemote = [](const QString& path) {
        return PlatformServices::isRemoteNetworkPath(path);
    };
    access->read = [](const QString& path) -> std::optional<QVector<ImageFileRecord>> {
        const QFileInfo info(path);
        if (!info.exists() || !info.isDir() || !info.isReadable() ||
            !DirectoryScanner::isBrowsableEntry(info)) return std::nullopt;
#ifdef Q_OS_WIN
        // An empty share is valid; a redirector/access error is not an empty folder.
        const QString pattern = QDir::toNativeSeparators(QDir(path).filePath(QStringLiteral("*")));
        WIN32_FIND_DATAW data{};
        const HANDLE handle = FindFirstFileW(reinterpret_cast<LPCWSTR>(pattern.utf16()), &data);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) return std::nullopt;
        } else FindClose(handle);
#endif
        return DirectoryScanner::scan(path);
    };
    return access;
}
}

BrowseController::BrowseController(ImageLoader* sharedLoader,
                                   const QString& initialDirectory, bool startEmpty,
                                   QObject* parent)
    : QObject(parent), loader_(sharedLoader),
      dispatchGuard_(std::make_shared<DispatchGuard>()),
      imageClipboard_(sharedLoader) {
    Q_ASSERT(loader_);
    dispatchGuard_->target = this;
    initialize(initialDirectory, startEmpty);
}

void BrowseController::initialize(const QString& initialDirectory, bool startEmpty) {
    galleryProbe_.changed = [this] { emit galleryPixelProbeChanged(); };
    networkAccess_ = defaultNetworkFolderAccess();
    networkDirectoryTimer_ = new QTimer(this);
    networkDirectoryTimer_->setObjectName(QStringLiteral("networkDirectoryTimer"));
    networkDirectoryTimer_->setSingleShot(true);
    networkDirectoryTimer_->setTimerType(Qt::PreciseTimer);
    networkDirectoryTimer_->setInterval(10000);
    connect(networkDirectoryTimer_, &QTimer::timeout, this, [this] { failNetworkDirectory(true); });
    transformObservers.insert(this);
    transformPool_.setMaxThreadCount(1);
    transformPool_.setExpiryTimeout(10'000);
    networkPool_.setMaxThreadCount(2);
    networkPool_.setExpiryTimeout(10'000);
    transferPool_.setMaxThreadCount(1);
    transferPool_.setExpiryTimeout(10'000);
    scanner_ = new DirectoryScanner(this);
    scanner_->setBatchBackpressure(true);
    thumbnailModel_ = new ThumbnailModel(loader_, this);
    filterModel_ = new ThumbnailFilterProxyModel(this);
    directoryWatcher_ = new QFileSystemWatcher(this);
    galleryUpgradeTimer_ = new QTimer(this);
    galleryUpgradeTimer_->setSingleShot(true);
    galleryUpgradeTimer_->setInterval(250);
    connect(galleryUpgradeTimer_, &QTimer::timeout, this, [this] {
        if (!galleryFrame_ || galleryFullRequested_ || galleryFullResolution_) return;
        if (loader_->fastScrolling() || loader_->hasInteractiveWork()) galleryUpgradeTimer_->start();
        else if (galleryFrame_->needsPngDetail() || loader_->canAutomaticallyLoadFull({galleryFrame_})) requestGalleryFull();
    });
    scanBatchTimer_ = new QTimer(this);
    scanBatchTimer_->setSingleShot(true);
    connect(scanBatchTimer_, &QTimer::timeout, this, [this] {
        QElapsedTimer budget; budget.start();
        const bool firstContent = thumbnailModel_->rowCount() == 0;
        do {
            const qsizetype count = std::min<qsizetype>(32, pendingScanFiles_.size() - pendingScanOffset_);
            if (count <= 0) break;
            thumbnailModel_->appendFiles(pendingScanFiles_.mid(pendingScanOffset_, count));

            pendingScanOffset_ += count;
            while (!pendingScanBatchEnds_.empty() && pendingScanBatchEnds_.front() <= pendingScanOffset_) {
                pendingScanBatchEnds_.pop_front();
                scanner_->acknowledgeBatch(scanGeneration_);
            }
        } while (budget.elapsed() < 4);
        if (firstContent && thumbnailModel_->rowCount() > 0) {
            diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
                QStringLiteral("directory.first_content"),
                diagnostics::startupContext({{"items", thumbnailModel_->rowCount()}}), true);
        }
        if (pendingScanOffset_ < pendingScanFiles_.size()) {
            if (pendingScanOffset_ >= 192) {
                pendingScanFiles_ = pendingScanFiles_.mid(pendingScanOffset_);
                for (auto& end : pendingScanBatchEnds_) end -= pendingScanOffset_;
                pendingScanOffset_ = 0;
            }
            scanBatchTimer_->start(0);
        }
        else {
            pendingScanFiles_.clear(); pendingScanOffset_ = 0; pendingScanBatchEnds_.clear();
            if (snapshotReconcilePending_ || rescanAfterDrain_) {
                snapshotReconcilePending_ = false;
                rescanAfterDrain_ = false;
                // The snapshot is fully applied; replace any of its stale rows with a real scan.
                rescanCurrentDirectory();
            }
            registerPendingDirectoryWatcher();
            emit contentSettled();
        }
    });
    viewportOwner_ = QString::number(reinterpret_cast<quintptr>(this));
    filterTimer_ = new QTimer(this);
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(100);
    connect(filterTimer_, &QTimer::timeout, this, [this] {
        filterModel_->setSearchFilter(filterText_);
        setStatusText(selectionStatusText());
    });
    derivedSignalsTimer_ = new QTimer(this);
    derivedSignalsTimer_->setSingleShot(true);
    derivedSignalsTimer_->setInterval(32);
    connect(derivedSignalsTimer_, &QTimer::timeout, this, [this] {
        if (std::exchange(pendingSubfoldersSignal_, false)) emit currentSubfoldersChanged();
        if (std::exchange(pendingFormatFiltersSignal_, false)) emit availableFormatFiltersChanged();
    });
    refreshTimer_ = new QTimer(this);
    refreshDeadlineTimer_ = new QTimer(this);
    filterModel_->setSourceModel(thumbnailModel_);
    filterModel_->setDirectoriesHidden(displayMode_ != 1);
    connect(thumbnailModel_, &QAbstractItemModel::modelReset, this, [this] {
        derivedSignalsTimer_->stop();
        pendingSubfoldersSignal_ = false;
        pendingFormatFiltersSignal_ = false;
        emit currentSubfoldersChanged();
        emit availableFormatFiltersChanged();
    });
    connect(thumbnailModel_, &QAbstractItemModel::rowsInserted, this, [this] {
        scheduleDerivedSignals(true, true);
    });
    connect(thumbnailModel_, &QAbstractItemModel::rowsRemoved, this, [this] {
        scheduleDerivedSignals(true, true);
    });
    connect(thumbnailModel_, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                if (roles.isEmpty() || roles.contains(ThumbnailModel::PanoramaCandidateRole) ||
                    roles.contains(ThumbnailModel::TypeRole)) {
                    scheduleDerivedSignals(false, true);
                }
            });
    QSettings settings;
    settings.remove(QStringLiteral("browser/favoriteFolders"));
    constexpr int recentPolicyVersion = 2;
    if (settings.value(QStringLiteral("browser/recentPolicyVersion"), 0).toInt() !=
        recentPolicyVersion) {
        settings.remove(QStringLiteral("browser/recentFolders"));
        settings.setValue(QStringLiteral("browser/recentPolicyVersion"), recentPolicyVersion);
    }
    recentFolders_ = settings.value(QStringLiteral("browser/recentFolders")).toStringList();
    // Do not probe every recent path during construction. A disconnected network share or
    // sleeping removable drive can block QFileInfo long enough to make the app look hung before
    // its first frame. Invalid entries are handled normally if the user chooses one.
    recentFolders_.removeIf([](const QString& path) { return path.trimmed().isEmpty(); });
    recentLocations_ = settings.value(QStringLiteral("browser/recentLocations")).toStringList();
    recentLocations_.removeIf([](const QString& path) { return path.trimmed().isEmpty(); });
    while (recentLocations_.size() > 12) recentLocations_.removeLast();
    gridCellWidth_ = std::clamp(settings.value(QStringLiteral("browser/qmlGridCellWidth"), 144).toInt(),
                                144, 320);
    sharedViewportScrollLru().ensureLoaded(settings);
    settings.remove(QStringLiteral("browser/qmlInspectorVisible"));
    detailsColumnWidths_ = settings.value(QStringLiteral("browser/detailsColumnWidths")).toMap();
    const int savedSortMode = settings.value(QStringLiteral("browser/sortMode"), 0).toInt();
    if (savedSortMode >= static_cast<int>(BrowserSortMode::Name) &&
        savedSortMode <= static_cast<int>(BrowserSortMode::Type)) {
        const bool descending = settings.value(QStringLiteral("browser/sortDescending"), false).toBool();
        filterModel_->setSorting(static_cast<BrowserSortMode>(savedSortMode),
                                 descending ? Qt::DescendingOrder : Qt::AscendingOrder);
    }

    connect(scanner_, &DirectoryScanner::scanBatchReady, this,
            [this](const QString& directory, const QVector<ImageFileRecord>& files,
                   quint64 generation) {
                if (generation != scanGeneration_ || directory != currentDirectory_ ||
                    !incrementalScan_) {
                    // Refresh scans consume only the final snapshot, but still return
                    // credits for ignored intermediate batches.
                    scanner_->acknowledgeBatch(generation);
                    return;
                }
                pendingScanFiles_ += files;
                pendingScanBatchEnds_.push_back(pendingScanFiles_.size());
                if (!scanBatchTimer_->isActive()) scanBatchTimer_->start(0);

                setStatusText(QCoreApplication::translate("BrowseController", "Scanning %1… %2 items")
                                  .arg(QDir::toNativeSeparators(currentDirectory_))
                                  .arg(thumbnailModel_->rowCount()));
                rememberRecentImageFolder(files);
            });
    connect(scanner_, &DirectoryScanner::scanFinished, this,
            [this](const QString& directory, const QVector<ImageFileRecord>& files,
                   quint64 generation) {
                if (generation != scanGeneration_ || directory != currentDirectory_) {
                    return;
                }
                if (incrementalScan_ && pendingScanOffset_ < pendingScanFiles_.size()) {
                    QTimer::singleShot(0, this, [this, directory, files, generation] {
                        emit scanner_->scanFinished(directory, files, generation);
                    });
                    return;
                }

                diagnostics::event(diagnostics::Level::Info, diagnostics::browse(), QStringLiteral("directory.scan_complete"),
                    {{"directory", diagnostics::fileId(directory)}, {"generation", static_cast<qint64>(generation)},
                     {"items", files.size()}, {"elapsedMs", diagnostics::startupElapsedMs()}}, true);
                // Persist the confirmed listing so the next launch can present this folder
                // instantly while this same scan reconciles it. Remote folders stay uncached:
                // their listings arrive through the network path with preparedFiles instead.
                if (!networkAccess_->isRemote(directory)) {
                    snapshotStore_->saveAsync(directory, files);
                }
                registerPendingDirectoryWatcher();
                setScanning(false);
                emit contentSettled();
                if (!incrementalScan_) {
                    bool galleryFileChanged = false;
                    if (!galleryPath_.isEmpty()) {
                        const auto& previous = thumbnailModel_->files();
                        const auto old = std::find_if(previous.cbegin(), previous.cend(),
                            [this](const ImageFileRecord& file) { return file.path == galleryPath_; });
                        const auto updated = std::find_if(files.cbegin(), files.cend(),
                            [this](const ImageFileRecord& file) { return file.path == galleryPath_; });
                        galleryFileChanged = old != previous.cend() &&
                            (updated == files.cend() || old->fileSize != updated->fileSize ||
                             old->modifiedAt != updated->modifiedAt);
                    }
                    thumbnailModel_->updateFiles(files);
                    if (galleryFileChanged) {
                        const QString path = galleryPath_;
                        setGalleryPath({});
                        if (QFileInfo::exists(path)) setGalleryPath(path);
                    }
                    if (!galleryPath_.isEmpty() && QFileInfo::exists(galleryPath_) &&
                        !directoryWatcher_->files().contains(galleryPath_)) {
                        directoryWatcher_->addPath(galleryPath_);
                    }
                }
                QStringList existing;
                for (const QString& path : std::as_const(selectedPaths_)) {
                    if (QFileInfo::exists(path)) {
                        existing.append(path);
                    }
                }
                updateSelection(existing);
                setStatusText(selectionStatusText());

                rememberRecentImageFolder(files);
            });
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(250);
    refreshDeadlineTimer_->setSingleShot(true);
    refreshDeadlineTimer_->setInterval(1'000);
    connect(directoryWatcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& dir) {
        loader_->invalidateFileSnapshots(dir);
        refreshTimer_->start();
        if (!refreshDeadlineTimer_->isActive()) refreshDeadlineTimer_->start();
    });
    connect(directoryWatcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
        loader_->invalidateFileSnapshots(path);
        refreshTimer_->start();
        if (!refreshDeadlineTimer_->isActive()) refreshDeadlineTimer_->start();
    });
    connect(refreshTimer_, &QTimer::timeout, this, [this] {
        refreshDeadlineTimer_->stop();
        rescanCurrentDirectory();
    });
    connect(refreshDeadlineTimer_, &QTimer::timeout, this, [this] {
        refreshTimer_->stop();
        rescanCurrentDirectory();
    });
    connect(&imageClipboard_, &ImageClipboard::clipboardMessage, this, &BrowseController::clipboardMessage);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &BrowseController::clipboardStateChanged);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        persistViewportScrollPositions();
    });
    const auto reloadGallery = [this] {
        const QString path = galleryPath_;
        setGalleryPath({});
        setGalleryPath(path);
    };
    connect(loader_, &ImageLoader::rawParametersChanged, this, [this, reloadGallery](const QString& path) {
        if (galleryPath_ == path) reloadGallery();
    });
    connect(loader_, &ImageLoader::rawPresetsChanged, this, [this, reloadGallery] {
        if (RawPresetStore::isHeaderlessImage(galleryPath_) && !loader_->rawParameters(galleryPath_))
            reloadGallery();
    });

    if (startEmpty) {
        statusText_ = QCoreApplication::translate("BrowseController", "Choose a folder for this pane");
        return;
    }

    QString startupDirectory = initialDirectory;
    if (startupDirectory.isEmpty()) {
        startupDirectory =
            settings.value(QStringLiteral("browser/lastDirectory"), QDir::homePath()).toString();
        // A removable drive or project folder may have disappeared since the previous run.
        // Fall back quietly to a safe local directory instead of opening to an error state.
        if (!networkAccess_->isRemote(startupDirectory) && !QFileInfo(startupDirectory).isDir()) {
            startupDirectory = startupFallbackDirectory();
        }
    }
    openDirectoryInternal(startupDirectory, true);
}

BrowseController::~BrowseController() {
    {
        const QMutexLocker lock(&dispatchGuard_->mutex);
        dispatchGuard_->target = nullptr;
    }
    if (transferCancel_) transferCancel_->store(true, std::memory_order_relaxed);
    if (exportCancel_) exportCancel_->store(true, std::memory_order_relaxed);
    transformObservers.remove(this);
    if (waitingTransfer_) {
        transfersInProgress.remove(waitingTransfer_);
        notifyTransformAvailability();
    }
    // Let atomic file operations and background queries finish before destroying this controller.
    transformPool_.waitForDone();
    transferPool_.clear();
    transferPool_.waitForDone();
    networkPool_.clear();
    networkPool_.waitForDone();
    if (transformBusy_) {
        imageOperationPaths.clear();
        notifyTransformAvailability();
    }
    if (transformObservers.isEmpty()) { undoHistory.clear(); redoHistory.clear(); }
}

QAbstractItemModel* BrowseController::thumbnails() const { return filterModel_; }

QString BrowseController::currentFolderName() const {
    const QString name = QFileInfo(currentDirectory_).fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(currentDirectory_) : name;
}

bool BrowseController::canGoForward() const {
    return navigationHistoryIndex_ >= 0 &&
           navigationHistoryIndex_ + 1 < navigationHistory_.size();
}

bool BrowseController::canGoUp() const {
    QDir directory(currentDirectory_);
    return !currentDirectory_.isEmpty() && directory.cdUp();
}

bool BrowseController::canPaste() const { return FileClipboard::hasFiles(); }

int BrowseController::sortMode() const { return static_cast<int>(filterModel_->sortMode()); }
bool BrowseController::sortDescending() const { return filterModel_->sortOrder() == Qt::DescendingOrder; }

bool BrowseController::canCompare() const {
    const qsizetype count = selectedImagePaths().size();
    return count >= 2 && count <= 4;
}

bool BrowseController::canEditRaw() const {
    if (selectedPaths_.size() != 1 || conflictsWithTransform(selectedPaths_)) {
        return false;
    }
    return RawPresetStore::isHeaderlessImage(selectedPaths_.first()) ||
           RawImageDecoder::isRockchipRaw(selectedPaths_.first());
}

bool BrowseController::canTransform() const {
    if (!imageOperationPaths.isEmpty()) return false;
    const auto paths = selectedImagePaths();
    return !conflictsWithTransform(paths) &&
        std::any_of(paths.cbegin(), paths.cend(), ImageTransformer::supportsEditing);
}

QStringList BrowseController::exportableSelection() const {
    if (!imageOperationPaths.isEmpty() || writableExportFormats().isEmpty()) return {};
    return selectedImagePaths();
}

bool BrowseController::canRestoreSelected() const {
    if (!imageOperationPaths.isEmpty()) return false;
    const auto paths = selectedImagePaths();
    if (paths.size() != 1 || !ImageTransformer::supportsEditing(paths.first())) return false;
    if (selectedProbePath_ == paths.first()) return selectedProbeCanRestore_;
    return false;
}

bool BrowseController::canRedoOperation() const {
    return canRedoGlobal();
}

bool BrowseController::canUndoOperation() const {
    return canUndoGlobal();
}

bool BrowseController::canRedoGlobal() {
    return !hasPendingFileOperations() && !redoHistory.empty();
}

bool BrowseController::canUndoGlobal() {
    return !hasPendingFileOperations() && !undoHistory.empty();
}

void BrowseController::addGlobalHistoryObserver(QObject* context, std::function<void()> callback) {
    if (!context || !callback) return;
    globalHistoryObservers.append({QPointer<QObject>(context), std::move(callback)});
}

QSize BrowseController::selectedImageSize() const {
    if (!imageOperationPaths.isEmpty()) return {};
    const auto paths = selectedImagePaths();
    if (paths.size() != 1 || !ImageTransformer::supportsEditing(paths.first())) return {};
    const QString& path = paths.first();
    if (galleryPath_ == path && galleryImageSize_.isValid()) return galleryImageSize_;
    if (const QSize cached = thumbnailModel_->dimensionsForPath(path); cached.isValid()) return cached;
    if (selectedProbePath_ == path && selectedProbeSize_.isValid()) return selectedProbeSize_;
    if (RawImageDecoder::isRockchipRaw(path)) {
        const auto raw = RawImageDecoder::rockchipParameters(path);
        return raw ? raw->size : QSize{};
    }
    if (RawPresetStore::isHeaderlessImage(path)) {
        auto raw = loader_->rawParameters(path);
        if (!raw) raw = RawPresetStore::resolveForFile(QFileInfo(path));
        return raw ? raw->size : QSize{};
    }
    return QImageReader(path).size();
}

void BrowseController::openDirectory(const QString& path) {
    suppressProjectAutoRegister_ = false;
    openDirectoryInternal(path, true);
}

void BrowseController::clearDirectory() {
    networkDirectoryTimer_->stop();
    pendingNetworkPath_.clear();
    ++directoryRequestGeneration_;
    ++scanGeneration_;
    scanner_->cancel();
    scanBatchTimer_->stop();
    pendingScanFiles_.clear();
    pendingScanOffset_ = 0;
    pendingScanBatchEnds_.clear();
    snapshotReconcilePending_ = false;
    rescanAfterDrain_ = false;
    setScanning(false);
    for (const auto& owner : viewportOwners_) loader_->updateViewport(owner, {}, false);
    setGalleryPath({});
    if (!directoryWatcher_->directories().isEmpty()) {
        directoryWatcher_->removePaths(directoryWatcher_->directories());
    }
    if (!directoryWatcher_->files().isEmpty()) {
        directoryWatcher_->removePaths(directoryWatcher_->files());
    }
    pendingWatcherDirectory_.clear();
    currentDirectory_.clear();
    navigationHistory_.clear();
    navigationHistoryIndex_ = -1;
    confirmedHistoryIndex_ = -1;
    if (!filterText_.isEmpty()) {
        filterTimer_->stop();
        filterText_.clear();
        filterModel_->setSearchFilter({});
        emit filterTextChanged();
    }
    if (!filterText_.isEmpty()) {
        filterTimer_->stop();
        filterText_.clear();
        filterModel_->setSearchFilter({});
        emit filterTextChanged();
    }
    if (formatFilter_ != QStringLiteral("all")) {
        formatFilter_ = QStringLiteral("all");
        filterModel_->setFormatFilter(formatFilter_);
        emit formatFilterChanged();
    }
    clearSelection();
    thumbnailModel_->setFiles({});
    setStatusText(QCoreApplication::translate("BrowseController", "Choose a folder for this pane"));
    emit currentDirectoryChanged();
    emit navigationStateChanged();
    emit availableFormatFiltersChanged();
    emit currentSubfoldersChanged();
}

void BrowseController::navigateToDirectory(const QString& path) {
    suppressProjectAutoRegister_ = true;
    openDirectoryInternal(path, true);
}

void BrowseController::openRecentDirectory(const QString& path) {
    suppressProjectAutoRegister_ = false;
    openDirectoryInternal(path, true, DirectorySource::Recent);
}

void BrowseController::removeRecentDirectory(const QString& path) {
    QSettings settings;
    if (recentFolders_.removeAll(path) > 0) {
        settings.setValue(QStringLiteral("browser/recentFolders"), recentFolders_);
        emit recentFoldersChanged();
    }
    if (recentLocations_.removeAll(path) > 0) {
        settings.setValue(QStringLiteral("browser/recentLocations"), recentLocations_);
        emit recentLocationsChanged();
    }
}

void BrowseController::openDirectoryUrl(const QUrl& url) {
    if (url.isLocalFile()) {
        suppressProjectAutoRegister_ = false;
        openDirectoryInternal(url.toLocalFile(), true);
    }
}

QString BrowseController::parentFolder(const QString& path) const {
    return path.isEmpty() ? QString{} : QFileInfo(path).absolutePath();
}

QVariantList BrowseController::childFolders(const QString& path) const {
    QVariantList folders;
    if (path.trimmed().isEmpty()) return folders;
    const QDir dir(path);
    if (!dir.exists()) return folders;
    const QFileInfoList entries = dir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    const auto limit = qMin(entries.size(), qsizetype(200));
    folders.reserve(limit);
    for (int i = 0; i < limit; ++i) {
        const QFileInfo& info = entries.at(i);
        folders.append(QVariantMap{
            {QStringLiteral("name"), info.fileName()},
            {QStringLiteral("path"), QDir::cleanPath(info.absoluteFilePath())}
        });
    }
    return folders;
}

QVariantList BrowseController::availableFormatFilters() const {
    const auto& counts = thumbnailModel_->formatCounts();
    const int totalImages = counts.totalImages;
    const int stdCount = counts.stdCount;
    const int rawCount = counts.rawCount;
    const int yuvCount = counts.yuvCount;
    const int hdrCount = counts.hdrCount;
    const int panoCount = counts.panoCount;

    int primaryBuckets = 0;
    if (stdCount > 0) ++primaryBuckets;
    if (rawCount > 0) ++primaryBuckets;
    if (yuvCount > 0) ++primaryBuckets;
    if (hdrCount > 0) ++primaryBuckets;
    const bool hasPanoSubset = panoCount > 0 && panoCount < totalImages;

    // Only expose format filtering when the folder actually mixes 2+ format categories.
    if (totalImages == 0 || (primaryBuckets < 2 && !hasPanoSubset)) return {};

    QVariantList items;
    items.append(QVariantMap{
        {QStringLiteral("id"), QStringLiteral("all")},
        {QStringLiteral("label"), QCoreApplication::translate("PaneHeader", "All formats")},
        {QStringLiteral("count"), totalImages}
    });
    if (stdCount > 0) {
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("std")},
            {QStringLiteral("label"), QCoreApplication::translate("PaneHeader", "Standard")},
            {QStringLiteral("count"), stdCount}
        });
    }
    if (rawCount > 0) {
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("raw")},
            {QStringLiteral("label"), QStringLiteral("RAW")},
            {QStringLiteral("count"), rawCount}
        });
    }
    if (yuvCount > 0) {
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("yuv")},
            {QStringLiteral("label"), QStringLiteral("YUV")},
            {QStringLiteral("count"), yuvCount}
        });
    }
    if (hdrCount > 0) {
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("hdr")},
            {QStringLiteral("label"), QStringLiteral("EXR / JXL")},
            {QStringLiteral("count"), hdrCount}
        });
    }
    if (panoCount > 0) {
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("pano")},
            {QStringLiteral("label"), QCoreApplication::translate("PaneHeader", "360° Panorama")},
            {QStringLiteral("count"), panoCount}
        });
    }
    return items;
}

int BrowseController::imageCount() const {
    return thumbnailModel_->imageCount();
}

QVariantList BrowseController::currentSubfolders() const {
    QVariantList result;
    for (const auto& index : filterModel_->sortedDirectories()) {
        result.append(QVariantMap{
            {QStringLiteral("name"), index.data(Qt::DisplayRole)},
            {QStringLiteral("path"), index.data(ThumbnailModel::PathRole)}
        });
    }
    return result;
}

QString BrowseController::findMatchingFileInDirectory(const QString& sourcePath) const {
    if (sourcePath.isEmpty() || currentDirectory_.isEmpty()) return {};
    const QFileInfo sourceInfo(sourcePath);
    const QString exactName = sourceInfo.fileName();
    const QString baseName = sourceInfo.completeBaseName();
    QString stemMatch;
    for (const auto& file : thumbnailModel_->files()) {
        if (file.isDirectory || file.path == sourcePath) continue;
        if (file.fileName.compare(exactName, Qt::CaseInsensitive) == 0)
            return file.path;
        if (stemMatch.isEmpty() && !baseName.isEmpty()) {
            const QString candidateBase = QFileInfo(file.fileName).completeBaseName();
            if (candidateBase.compare(baseName, Qt::CaseInsensitive) == 0)
                stemMatch = file.path;
        }
    }
    return stemMatch;
}

void BrowseController::restoreInitialDirectoryAsync(const QString& initialDirectory) {
    // A user navigation can arrive while the browser's first frame is being presented.
    if (directoryRequestGeneration_ != 0) return;
    QString startupDirectory = initialDirectory;
    if (startupDirectory.isEmpty()) {
        startupDirectory =
            QSettings().value(QStringLiteral("browser/lastDirectory"), QDir::homePath()).toString();
    }
    diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
        QStringLiteral("directory.restore_start"),
        diagnostics::startupContext({{"directory", diagnostics::fileId(startupDirectory)}}), true);
    startupScrollRestorePending_ = true;
    startupScrollRestoreDirectory_ = startupDirectory;
    if (networkAccess_->isRemote(startupDirectory)) {
        openDirectoryInternal(startupDirectory, true);
        return;
    }
    const quint64 requestGeneration = ++directoryRequestGeneration_;
    setStatusText(QCoreApplication::translate("BrowseController", "Restoring the previous folder…"));
    runDirectoryAccessTask(this,
        [startupDirectory, snapshotStore = snapshotStore_] {
            InitialDirectoryResult result;
            result.directory = resolveStartupDirectory(startupDirectory);
            if (result.directory) {
                QElapsedTimer loadTimer;
                loadTimer.start();
                result.snapshot = snapshotStore->load(*result.directory);
                result.snapshotLoadMs = loadTimer.elapsed();
            }
            return result;
        },
        [this, startupDirectory, requestGeneration](InitialDirectoryResult result) {
            if (directoryRequestGeneration_ != requestGeneration || !currentDirectory_.isEmpty()) return;
            if (!result.directory) {
                startupScrollRestorePending_ = false;
                setStatusText(directoryAccessDeniedMessage(startupDirectory));
                return;
            }
            diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
                QStringLiteral("directory.restored"),
                diagnostics::startupContext({{"directory", diagnostics::fileId(*result.directory)},
                                             {"snapshot", result.snapshot ? result.snapshot->size() : 0},
                                             {"snapshotLoadMs", result.snapshotLoadMs}}), true);
            applyDirectory(*result.directory, true, std::nullopt, std::move(result.snapshot));
        });
}

void BrowseController::chooseDirectory(const QString& initialFolder) {
    QString start = initialFolder.isEmpty() ? currentDirectory_ : initialFolder;
    if (start.isEmpty()) start = QDir::homePath();
    emit directorySelectionRequested(QUrl::fromLocalFile(start));
}

void BrowseController::navigateBack() {
    if (!canGoBack()) {
        return;
    }
    --navigationHistoryIndex_;
    suppressProjectAutoRegister_ = true;
    openDirectoryInternal(navigationHistory_.at(navigationHistoryIndex_), false);
}

void BrowseController::navigateForward() {
    if (!canGoForward()) {
        return;
    }
    ++navigationHistoryIndex_;
    suppressProjectAutoRegister_ = true;
    openDirectoryInternal(navigationHistory_.at(navigationHistoryIndex_), false);
}

void BrowseController::navigateUp() {
    QDir directory(currentDirectory_);
    if (directory.cdUp()) {
        suppressProjectAutoRegister_ = true;
        openDirectoryInternal(directory.absolutePath(), true);
    }
}

QString BrowseController::navigateToTypedPath(const QString& path) {
    suppressProjectAutoRegister_ = false;
    QString candidate = path.trimmed();
    if (candidate.size() >= 2 &&
        ((candidate.startsWith(QLatin1Char('"')) && candidate.endsWith(QLatin1Char('"'))) ||
         (candidate.startsWith(QLatin1Char('\'')) && candidate.endsWith(QLatin1Char('\''))))) {
        candidate = candidate.mid(1, candidate.size() - 2).trimmed();
    }
    if (candidate.isEmpty()) return QCoreApplication::translate("FileOperations", "Enter a folder path.");

    const QUrl asUrl(candidate);
    if (asUrl.isLocalFile()) candidate = asUrl.toLocalFile();
    if (candidate == QStringLiteral("~")) {
        candidate = QDir::homePath();
    } else if (candidate.startsWith(QStringLiteral("~/")) ||
               candidate.startsWith(QStringLiteral("~\\"))) {
        candidate = QDir(QDir::homePath()).filePath(candidate.sliced(2));
    }
    if (QDir::isRelativePath(candidate)) {
        const QString base = currentDirectory_.isEmpty() ? QDir::homePath() : currentDirectory_;
        candidate = QDir(base).absoluteFilePath(candidate);
    }

    candidate = QDir::cleanPath(candidate);
#ifdef Q_OS_MACOS
    openDirectoryInternal(candidate, true, DirectorySource::TypedPath);
#else
    if (networkAccess_->isRemote(candidate)) {
        openDirectoryInternal(candidate, true);
        return {};
    }
    const QFileInfo info(candidate);
    if (!info.exists())
        return QCoreApplication::translate("FileOperations", "Folder does not exist: %1").arg(QDir::toNativeSeparators(candidate));
    if (!info.isDir())
        return QCoreApplication::translate("FileOperations", "Path is not a folder: %1").arg(QDir::toNativeSeparators(candidate));
    if (!DirectoryScanner::isBrowsableEntry(info))
        return QCoreApplication::translate("FileOperations", "Folder is hidden or unreadable: %1")
            .arg(QDir::toNativeSeparators(candidate));

    const QString resolved = info.absoluteFilePath();
    if (resolved != currentDirectory_) applyDirectory(resolved, true);
#endif
    return {};
}

void BrowseController::clearRecentLocations() {
    if (recentLocations_.isEmpty()) return;
    recentLocations_.clear();
    QSettings().remove(QStringLiteral("browser/recentLocations"));
    emit recentLocationsChanged();
}

void BrowseController::activatePath(const QString& path) {
    const int row = thumbnailModel_->rowForPath(path);
    const bool directory = row >= 0 ? thumbnailModel_->recordAt(row).isDirectory
        : networkAccess_->isRemote(path) ? !hasSupportedImageSuffix(path) : QFileInfo(path).isDir();
    if (directory) {
        openDirectoryInternal(path, true);
        return;
    }
    updateSelection({path});
    openSelected();
}

void BrowseController::selectPath(const QString& path, bool extend, bool toggle) {
    if (path.isEmpty()) {
        return;
    }
    QStringList selection = selectedPaths_;
    if (extend && !selectionAnchorPath_.isEmpty()) {
        const int anchorRow = thumbnailIndexForPath(selectionAnchorPath_);
        const int targetRow = thumbnailIndexForPath(path);
        if (anchorRow >= 0 && targetRow >= 0) {
            selection.clear();
            const int first = std::min(anchorRow, targetRow);
            const int last = std::max(anchorRow, targetRow);
            selection.reserve(last - first + 1);
            for (int row = first; row <= last; ++row) {
                const int srcRow = filterModel_->mapToSource(filterModel_->index(row, 0)).row();
                selection.append(thumbnailModel_->pathAt(srcRow));
            }
        } else {
            selection = {path};
            selectionAnchorPath_ = path;
        }
    } else if (toggle) {
        if (thumbnailModel_->isPathSelected(path) || selection.contains(path)) {
            selection.removeAll(path);
        } else {
            selection.append(path);
        }
        selectionAnchorPath_ = path;
    } else if (extend) {
        if (!thumbnailModel_->isPathSelected(path) && !selection.contains(path)) {
            selection.append(path);
        }
        selectionAnchorPath_ = path;
    } else {
        selection = {path};
        selectionAnchorPath_ = path;
    }
    updateSelection(selection);
}

void BrowseController::selectViewedImage(const QString& path) {
    if (QFileInfo(path).absolutePath() != currentDirectory_) return;
    selectPath(path);
    emit viewedImageSelected(path);
}

void BrowseController::removeSelectedPath(const QString& path) {
    if (path.isEmpty() || !selectedPaths_.contains(path)) return;
    QStringList selection = selectedPaths_;
    selection.removeAll(path);
    updateSelection(selection);
}

void BrowseController::clearSelection() {
    selectionAnchorPath_.clear();
    updateSelection({});
}

QString BrowseController::registerThumbnailViewport() {
    const QString owner = viewportOwner_ + QLatin1Char('/') + QString::number(viewportOwners_.size());
    viewportOwners_.append(owner);
    connect(this, &QObject::destroyed, loader_, [loader = loader_, owner] {
        loader->updateViewport(owner, {}, false);
    });
    return owner;
}

int BrowseController::thumbnailIndexForPath(const QString& path) const {
    const int row = thumbnailModel_->rowForPath(path);
    return row < 0 ? -1 : filterModel_->mapFromSource(thumbnailModel_->index(row)).row();
}

void BrowseController::setThumbnailViewport(const QString& owner, const QVariantList& entries, bool fast) {
    QHash<QString, int> priorities;
    priorities.reserve(entries.size());
    for (const auto& entry : entries) {
        const auto value = entry.toMap();
        const auto path = value.value(QStringLiteral("path")).toString();
        if (!path.isEmpty()) priorities.insert(path, value.value(QStringLiteral("priority")).toInt());
    }
    loader_->updateViewport(owner, priorities, fast);
}

void BrowseController::setThumbnailViewportLists(const QString& owner, const QStringList& paths,
                                                 const QList<int>& priorities, bool fast) {
    QHash<QString, int> map;
    const qsizetype count = std::min(paths.size(), priorities.size());
    map.reserve(count);
    for (qsizetype i = 0; i < count; ++i) {
        const QString& path = paths.at(i);
        if (!path.isEmpty()) map.insert(path, priorities.at(i));
    }
    loader_->updateViewport(owner, map, fast);
}

void BrowseController::setFilterText(const QString& text) {
    const QString normalized = text.trimmed();
    if (filterText_ == normalized) {
        return;
    }
    filterText_ = normalized;
    if (filterText_.isEmpty()) {
        filterTimer_->stop();
        filterModel_->setSearchFilter({});
        emit filterTextChanged();
        setStatusText(selectionStatusText());
        return;
    }
    filterTimer_->start();
    emit filterTextChanged();
}

void BrowseController::setFormatFilter(const QString& filter) {
    const QString normalized = filter.trimmed().isEmpty()
        ? QStringLiteral("all") : filter.trimmed().toLower();
    if (formatFilter_ == normalized) return;
    formatFilter_ = normalized;
    filterModel_->setFormatFilter(formatFilter_);
    emit formatFilterChanged();
    setStatusText(selectionStatusText());
}

void BrowseController::selectRectangle(int columns, int firstRow, int lastRow, int firstColumn,
                                       int lastColumn, const QStringList& initial) {
    if (columns < 1) return;
    QStringList paths = initial;
    const int count = filterModel_->rowCount();
    const int r0 = std::max(0, firstRow);
    const int r1 = std::min(lastRow, count / columns);
    const int c0 = std::max(0, firstColumn);
    const int c1 = std::min(lastColumn, columns - 1);
    if (r1 >= r0 && c1 >= c0) {
        paths.reserve(paths.size() + (r1 - r0 + 1) * (c1 - c0 + 1));
    }
    for (int row = r0; row <= r1; ++row) {
        for (int col = c0; col <= c1; ++col) {
            const int index = row * columns + col;
            if (index >= count) break;
            const int srcRow = filterModel_->mapToSource(filterModel_->index(index, 0)).row();
            paths.append(thumbnailModel_->pathAt(srcRow));
        }
    }
    updateSelection(paths);
}

void BrowseController::setDisplayMode(int mode) {
    const int bounded = std::clamp(mode, 0, 2);
    if (displayMode_ == bounded) {
        return;
    }
    displayMode_ = bounded;
    filterModel_->setDirectoriesHidden(displayMode_ != 1);
    emit displayModeChanged();
}

void BrowseController::setSortMode(int mode) {
    if (mode != sortMode()) {
        applySorting(mode, false);
    }
}

void BrowseController::setSortOrder(int mode, bool descending) {
    if (mode != sortMode() || descending != sortDescending()) {
        applySorting(mode, descending);
    }
}

void BrowseController::sortByColumn(int mode) {
    applySorting(mode, mode == sortMode() && !sortDescending());
}

void BrowseController::setDetailsColumnWidth(int column, int width) {
    if (column < static_cast<int>(BrowserSortMode::Name) || column > 4) {
        return;
    }
    const QString columnKey = QString::number(column);
    if (width <= 0) {
        if (!detailsColumnWidths_.contains(columnKey)) return;
        detailsColumnWidths_.remove(columnKey);
    } else {
        if (detailsColumnWidths_.value(columnKey).toInt() == width) return;
        detailsColumnWidths_.insert(columnKey, width);
    }
    QSettings settings;
    const QString settingsKey = QStringLiteral("browser/detailsColumnWidths");
    auto savedWidths = settings.value(settingsKey).toMap();
    if (width <= 0) savedWidths.remove(columnKey);
    else savedWidths.insert(columnKey, width);
    settings.setValue(settingsKey, savedWidths);
    emit detailsColumnWidthsChanged();
}

void BrowseController::applySorting(int mode, bool descending) {
    if (mode < static_cast<int>(BrowserSortMode::Name) ||
        mode > static_cast<int>(BrowserSortMode::Type)) {
        return;
    }
    filterModel_->setSorting(static_cast<BrowserSortMode>(mode),
                             descending ? Qt::DescendingOrder : Qt::AscendingOrder);
    QSettings settings;
    settings.setValue(QStringLiteral("browser/sortMode"), mode);
    settings.setValue(QStringLiteral("browser/sortDescending"), descending);
    emit currentSubfoldersChanged();
    emit sortModeChanged();
}

QString BrowseController::createFolder(const QString& requestedName) {
    return createFolderIn(currentDirectory_, requestedName);
}

QString BrowseController::suggestedFolderName(const QString& directory, const QString& base) const {
    if (directory.isEmpty() || base.isEmpty()) return {};
    const QDir parent(directory);
    QString name = base;
    for (int n = 2; parent.exists(name); ++n)
        name = base + QLatin1Char(' ') + QString::number(n);
    return name;
}

QString BrowseController::makeDirectory(const QString& directory, const QString& requestedName) {
    if (!QDir::isAbsolutePath(directory) || !QFileInfo(directory).isDir())
        return tr("Choose a folder first.");
    const QString name = requestedName.trimmed();
    if (name.isEmpty()) {
        return QCoreApplication::translate("FileOperations", "Enter a folder name.");
    }
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        name == QStringLiteral(".") || name == QStringLiteral("..")) {
        return QCoreApplication::translate("FileOperations", "The folder name contains unsupported characters. Use another name and try again.");
    }
    const QString path = QDir(directory).filePath(name);
    if (conflictsWithTransform({path})) return transformInProgress();
    if (QFileInfo::exists(path)) {
        return QCoreApplication::translate("FileOperations", "An item named “%1” already exists. Use another name.").arg(name);
    }
    if (!QDir().mkdir(path)) {
        return QCoreApplication::translate("FileOperations", "Could not create the folder. Choose another location or name and try again.");
    }
    return {};
}

static UndoItem newFolderUndo(const QString& path, const QDateTime& created) {
    return {path, {}, [path, birth = created, removed = false]() mutable {
        if (removed) {
            if (!QDir().mkdir(path)) return QCoreApplication::translate("FileOperations", "Could not recreate %1.").arg(path);
            birth = QFileInfo(path).birthTime();
            removed = false;
            return QString{};
        }
        const QFileInfo folder(path);
        if (folder.isDir() && !folder.isSymLink() && (!birth.isValid() || folder.birthTime() == birth) &&
            QDir().rmdir(path)) {
            removed = true;
            return QString{};
        }
        return QCoreApplication::translate("FileOperations", "The new folder has changed, is not empty, or is unavailable.");
    }, {}, {}, true};
}

QString BrowseController::createFolderIn(const QString& directory, const QString& requestedName) {
    const auto error = makeDirectory(directory, requestedName);
    if (!error.isEmpty()) return error;
    const QString path = QDir(directory).filePath(requestedName.trimmed());
    recordUndoOperation(UndoKind::NewFolder, {newFolderUndo(path, QFileInfo(path).birthTime())});
    if (directory == currentDirectory_) {
        rescanCurrentDirectory();
        updateSelection({path});
    }
    return {};
}

QString BrowseController::renameFolder(const QString& path, const QString& name) {
    const QFileInfo source(path);
    if (!source.isDir() || source.isRoot() || source.isSymLink()) return tr("Folder unavailable.");
    if (conflictsWithTransform({path})) return transformInProgress();
    QString error;
    const QString resolved = SingleFileRename::resolveName(source, name, error);
    if (resolved.isEmpty() || resolved == source.fileName()) return error;
    const QString destination = source.dir().filePath(resolved);
    if (!renameFileWithUndo(path, destination, error)) return error;
    emit folderRelocated(path, destination);
    return {};
}

QString BrowseController::trashFolder(const QString& path) {
    const QFileInfo source(path);
    if (!source.isDir() || source.isRoot() || source.isSymLink()) return tr("Folder unavailable.");
    QStringList errors;
    if (trashFilesWithUndo({path}, errors)) emit folderRelocated(path, {});
    return errors.join(QLatin1Char('\n'));
}

void BrowseController::copyFolderPath(const QString& path) {
    QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
}

void BrowseController::refresh() {
    if (currentDirectory_.isEmpty()) {
        return;
    }
    setStatusText(QCoreApplication::translate("BrowseController", "Refreshing %1…")
                      .arg(QDir::toNativeSeparators(currentDirectory_)));
    rescanCurrentDirectory();
}

void BrowseController::selectAll() {
    QStringList paths;
    const int count = filterModel_->rowCount();
    paths.reserve(count);
    for (int row = 0; row < count; ++row) {
        const int srcRow = filterModel_->mapToSource(filterModel_->index(row, 0)).row();
        paths.append(thumbnailModel_->pathAt(srcRow));
    }
    updateSelection(paths);
}

void BrowseController::openCurrentDirectoryInFileManager() {
    if (currentDirectory_.isEmpty()) {
        return;
    }
    if (!PlatformServices::openDirectoryInFileManager(currentDirectory_)) {
        setStatusText(QCoreApplication::translate("BrowseController", "Could not open the system file manager"));
    }
}

void BrowseController::copySelected(bool cut) {
    if (selectedPaths_.isEmpty()) {
        return;
    }
    FileClipboard::setPaths(selectedPaths_, cut);
    setStatusText(QCoreApplication::translate("BrowseController", "%1 %2 item(s) to the clipboard")
                      .arg(cut ? QCoreApplication::translate("BrowseController", "Cut") : QCoreApplication::translate("BrowseController", "Copied"))
                      .arg(selectedPaths_.size()));
}

void BrowseController::pasteItems(bool move) {
    const FileClipboardContents clipboard = FileClipboard::contents();
    if (clipboard.paths.isEmpty()) {
        setStatusText(QCoreApplication::translate("BrowseController", "The clipboard does not contain files"));
        return;
    }
    transferPaths(clipboard.paths, move || clipboard.cut, currentDirectory_, true);
}

void BrowseController::pasteItemsInto(const QString& directory, bool move) {
    const FileClipboardContents clipboard = FileClipboard::contents();
    if (clipboard.paths.isEmpty()) {
        setStatusText(QCoreApplication::translate("BrowseController", "The clipboard does not contain files"));
        return;
    }
    transferPaths(clipboard.paths, move || clipboard.cut, directory, true);
}

static QStringList localDropPaths(const QList<QUrl>& urls) {
    QStringList paths;
    for (const auto& url : urls) {
        if (!url.isLocalFile() || !QDir::isAbsolutePath(url.toLocalFile())) return {};
        paths.append(url.toLocalFile());
    }
    return paths;
}

static QString dropPathIdentity(const QString& path) {
    const auto canonical = QFileInfo(path).canonicalFilePath();
    QString key = QDir::cleanPath(canonical.isEmpty() ? path : canonical);
#ifdef Q_OS_MACOS
    key = key.normalized(QString::NormalizationForm_C);
#elif defined(Q_OS_WIN)
    key = key.toCaseFolded();
#endif
    return key;
}

static QStringList dragSelectionIdentity(const QStringList& paths) {
    QStringList keys;
    for (const auto& path : paths) keys.append(dropPathIdentity(path));
    keys.sort();
    return keys;
}

void BrowseController::startFileDrag(const QString& path, const QSize& previewSize,
                                     const QPoint& hotSpot) {
    if (!selectedPaths_.contains(path)) return;
    // Let Qt Quick finish delivering the gesture before the native drag runs a nested event loop.
    QMetaObject::invokeMethod(this, [this, path, paths = selectedPaths_, previewSize, hotSpot] {
        if (!activeFileDragPaths.isEmpty() || !QGuiApplication::mouseButtons().testFlag(Qt::LeftButton)) return;
        QList<QUrl> urls;
        urls.reserve(paths.size());
        for (const auto& file : paths) urls.append(QUrl::fromLocalFile(file));

        // Qt takes ownership during exec(). The drag's source must outlive the native event loop,
        // which can recycle the QML delegate or close its pane.
        auto* drag = new QDrag(QCoreApplication::instance());
        auto* data = new QMimeData;
        data->setUrls(urls);
        drag->setMimeData(data);
        if (!previewSize.isEmpty()) {
            const auto frame = loader_->cachedFrame({path, DecodePurpose::Thumbnail, previewSize});
            if (frame && frame->qImage()) {
                const auto pixmap = QPixmap::fromImage(*frame->qImage());
                if (!pixmap.isNull()) {
                    drag->setPixmap(pixmap);
                    drag->setHotSpot({std::clamp(hotSpot.x(), 0, pixmap.width() - 1),
                                      std::clamp(hotSpot.y(), 0, pixmap.height() - 1)});
                }
            }
        }
        const QScopedValueRollback dragging(activeFileDragPaths, dragSelectionIdentity(paths));
        drag->exec(Qt::CopyAction | Qt::MoveAction);
    }, Qt::QueuedConnection);
}

void BrowseController::setDraggingFiles(bool dragging) {
    activeFileDragPaths = dragging ? dragSelectionIdentity(selectedPaths_) : QStringList{};
}

bool BrowseController::isInternalFileDrag(const QList<QUrl>& urls) const {
    const auto keys = dragSelectionIdentity(localDropPaths(urls));
    return !keys.isEmpty() && activeFileDragPaths == keys;
}

bool BrowseController::isAvailableFolder(const QString& path) const {
    return QDir::isAbsolutePath(path) && QFileInfo(path).isDir();
}

bool BrowseController::copyModifierPressed() const {
#ifdef Q_OS_MACOS
    return QGuiApplication::queryKeyboardModifiers().testFlag(Qt::AltModifier);
#else
    return QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ControlModifier);
#endif
}

int BrowseController::fileDropAction(const QList<QUrl>& urls, const QString& directory, bool copy) const {
    const auto paths = localDropPaths(urls);
    if (paths.isEmpty() || !isAvailableFolder(directory)) return Qt::IgnoreAction;
    const auto target = dropPathIdentity(directory);
    bool allAlreadyHere = true;
    for (const auto& path : paths) {
        const QFileInfo source(path);
        if (!source.exists()) return Qt::IgnoreAction;
        if (source.isDir()) {
            const auto key = dropPathIdentity(path);
            const auto prefix = key.endsWith('/') ? key : key + '/';
            if (target == key || target.startsWith(prefix)) return Qt::IgnoreAction;
        }
        if (dropPathIdentity(source.absolutePath()) != target) allAlreadyHere = false;
    }
    if (allAlreadyHere) return Qt::IgnoreAction;
    // Native drags may have a null QML source. Only move a live, in-process selection.
    if (copy || !isInternalFileDrag(urls)) return Qt::CopyAction;
    const QStorageInfo volume(directory);
    if (!volume.isValid() || !volume.isReady()) return Qt::CopyAction;
    for (const auto& path : paths)
        if (QStorageInfo(path) != volume) return Qt::CopyAction;
    return Qt::MoveAction;
}

void BrowseController::dropFiles(const QList<QUrl>& urls, const QString& directory, bool copy) {
    const int action = fileDropAction(urls, directory, copy);
    if (action != Qt::IgnoreAction)
        transferPaths(localDropPaths(urls), action == Qt::MoveAction, directory);
}

void BrowseController::openDroppedUrls(const QList<QUrl>& urls) {
    QStringList localPaths;
    for (const QUrl& url : urls) {
        if (url.isLocalFile()) localPaths.append(QFileInfo(url.toLocalFile()).absoluteFilePath());
    }
    for (const QString& path : std::as_const(localPaths)) {
        if (QFileInfo(path).isDir()) {
            openDirectoryInternal(path, true);
            return;
        }
    }

    QString targetDirectory;
    QStringList images;
    for (const QString& path : std::as_const(localPaths)) {
        const QFileInfo info(path);
        if (!info.isFile() || !DirectoryScanner::isSupportedImageFile(path)) continue;
        if (targetDirectory.isEmpty()) targetDirectory = info.absolutePath();
        if (info.absolutePath() == targetDirectory) images.append(info.absoluteFilePath());
    }
    if (targetDirectory.isEmpty()) return;
    openDirectoryInternal(targetDirectory, true, DirectorySource::Navigation, std::move(images));
}

void BrowseController::duplicateSelected() {
    if (selectedPaths_.isEmpty() || currentDirectory_.isEmpty()) return;
    runTransfer(selectedPaths_, false, currentDirectory_, false, ConflictPolicy::KeepBoth);
}

void BrowseController::copyNames(const QStringList& paths, bool absolute) {
    imageClipboard_.copyNames(paths, absolute);
}

void BrowseController::copyImage(const QString& path, int frame) {
    imageClipboard_.copyImage(path, frame);
}

QVariantMap BrowseController::previewRename(const QStringList& paths, const QVariantMap& options) const {
    const auto plan = RenamePlan::build(paths, options);
    QVariantList rows;
    int changed = 0;
    for (qsizetype i = 0; i < paths.size(); ++i) {
        if (paths[i] != plan.targets[i]) ++changed;
        rows.append(QVariantMap{{"before", QFileInfo(paths[i]).fileName()}, {"after", QFileInfo(plan.targets[i]).fileName()}});
    }
    return {{"rows", rows}, {"changed", changed}, {"error", plan.error}};
}

void BrowseController::batchRename(const QStringList& paths, const QVariantMap& options) {
    if (hasPendingFileOperations()) { emit batchRenameFinished(transformInProgress()); return; }
    const auto plan = RenamePlan::build(paths, options);
    if (!plan.error.isEmpty()) { emit batchRenameFinished(plan.error); return; }
    beginImageOperation(paths + plan.targets, tr("Renaming %1 items…").arg(paths.size()));
    const QPointer<BrowseController> self(this);
    transformPool_.start([self, plan] {
        const QString error = plan.execute();
        UndoItems items;
        if (error.isEmpty()) {
            RenamePlan inverse;
            UndoItem item;
            QVector<FileUndoState> snapshots;
            for (qsizetype i = 0; i < plan.targets.size(); ++i) {
                const auto& path = plan.targets[i];
                if (plan.sources[i] == path) continue;
                inverse.sources.append(path);
                inverse.targets.append(plan.sources[i]);
                item.renames.append({path, plan.sources[i]});
                snapshots.append(captureFileUndoState(path));
            }
            item.reverse = [inverse, snapshots]() mutable {
                for (qsizetype i = 0; i < inverse.sources.size(); ++i) {
                    if (!snapshots[i] || captureFileUndoState(inverse.sources[i]) != snapshots[i])
                        return QCoreApplication::translate("FileOperations", "The moved item has changed or is no longer available.");
                }
                const auto failure = inverse.execute();
                if (failure.isEmpty()) inverse.sources.swap(inverse.targets);
                return failure;
            };
            if (!item.renames.isEmpty()) items.append(std::move(item));
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, plan, error, items = std::move(items)]() mutable {
            if (!self) return;
            self->finishImageOperation();
            if (error.isEmpty()) {
                recordUndoOperation(UndoKind::Rename, std::move(items));
                self->loader_->invalidatePaths(plan.sources + plan.targets);
                for (qsizetype i = 0; i < plan.targets.size(); ++i) {
                    if (plan.sources[i] == plan.targets[i]) continue;
                    if (QFileInfo(plan.targets[i]).isDir())
                        emit self->folderRelocated(plan.sources[i], plan.targets[i]);
                    else
                        FileCatalogBus::instance().publishMoved(plan.sources[i], plan.targets[i]);
                }
                if (!plan.targets.isEmpty() && self->currentDirectory_ == QFileInfo(plan.targets.first()).absolutePath())
                    self->updateSelection(plan.targets);
            }
            const auto directory = QFileInfo(plan.sources.first()).absolutePath();
            for (auto* pane : std::as_const(transformObservers))
                if (pane->currentDirectory_ == directory) pane->rescanCurrentDirectory();
            notifyTransformAvailability();
            emit self->batchRenameFinished(error);
        }, Qt::QueuedConnection);
    });
}

void BrowseController::renameSelected() {
    if (selectedPaths_.size() > 1) { emit batchRenameRequested(); return; }
    if (selectedPaths_.size() != 1) return;
    const QFileInfo source(selectedPaths_.first());
    emit renameRequested(source.fileName(), source.isFile());
}

QString BrowseController::renameSelectedTo(const QString& requestedName) {
    if (conflictsWithTransform(selectedPaths_)) return transformInProgress();
    if (selectedPaths_.size() != 1) return QCoreApplication::translate("FileOperations", "Select one item to rename.");
    const QFileInfo source(selectedPaths_.first());
    QString error;
    const QString newName = SingleFileRename::resolveName(source, requestedName, error);
    if (newName.isEmpty()) return error;
    if (newName == source.fileName()) return {};
    const QString destination = source.dir().filePath(newName);
    const QString operation = diagnostics::operationId();
    const QJsonObject context{{"operation", operation}, {"file", diagnostics::fileId(source.absoluteFilePath())}};
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("rename.begin"), context, true);
    if (!renameFileWithUndo(source.absoluteFilePath(), destination, error)) {
        auto failure = context; failure.insert(QStringLiteral("reason"), error);
        diagnostics::event(diagnostics::Level::Error, diagnostics::files(), QStringLiteral("rename.failed"), failure, true);
        return error;
    }
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("rename.complete"), context, true);
    if (QFileInfo(destination).isDir()) emit folderRelocated(source.absoluteFilePath(), destination);
    else FileCatalogBus::instance().publishMoved(source.absoluteFilePath(), destination);
    updateSelection({destination});
    rescanCurrentDirectory();
    setStatusText(QCoreApplication::translate("BrowseController", "Renamed to %1").arg(newName));
    return {};
}

bool BrowseController::renameFileWithUndo(const QString& source, const QString& destination, QString& error) {
    if (conflictsWithTransform({source, destination})) {
        error = transformInProgress();
        return false;
    }
    if (!SingleFileRename::execute(source, destination, &error)) return false;
    recordUndoOperation(UndoKind::Rename, {{destination, source, [from = destination, to = source,
        snapshot = captureFileUndoState(destination)]() mutable {
        if (!snapshot || captureFileUndoState(from) != snapshot)
            return QCoreApplication::translate("FileOperations", "The moved item has changed or is no longer available.");
        QString failure;
        if (SingleFileRename::execute(from, to, &failure)) std::swap(from, to);
        return failure;
    }, {}}});
    return true;
}

void BrowseController::moveSelectedToTrash() {
    if (!selectedPaths_.isEmpty())
        emit trashConfirmationRequested(static_cast<int>(selectedPaths_.size()));
}

QString BrowseController::moveSelectedToTrashConfirmed() {
    if (conflictsWithTransform(selectedPaths_)) { setStatusText(transformInProgress()); return transformInProgress(); }
    if (selectedPaths_.isEmpty()) return {};
    const int requestedCount = static_cast<int>(selectedPaths_.size());
    const QString operation = diagnostics::operationId();
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("trash.begin"), {{"operation", operation}, {"count", requestedCount}}, true);
    QStringList failures;
    QStringList directories;
    QStringList filesToTrash;
    for (const auto& path : std::as_const(selectedPaths_)) {
        if (QFileInfo(path).isDir()) directories.append(path);
        else filesToTrash.append(path);
    }
    const int trashed = trashFilesWithUndo(selectedPaths_, failures);
    for (const auto& path : directories)
        if (!QFileInfo::exists(path)) emit folderRelocated(path, {});
    for (const auto& path : filesToTrash)
        if (!QFileInfo::exists(path)) FileCatalogBus::instance().publishRemoved(path);
    clearSelection();
    rescanCurrentDirectory();
    if (!failures.isEmpty()) {
        const QString message = failures.join(QLatin1Char('\n'));
        setStatusText(message);
        return message;
    }
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("trash.complete"), {{"operation", operation}, {"count", requestedCount}}, true);
    setStatusText(QCoreApplication::translate("BrowseController", "Moved %1 item(s) to Trash").arg(trashed));
    return {};
}

int BrowseController::trashFilesWithUndo(const QStringList& paths, QStringList& errors) {
    if (conflictsWithTransform(paths)) {
        errors.append(transformInProgress());
        return 0;
    }
    UndoItems items;
    for (const QString& path : paths) {
        auto trashed = trashItem(path, errors);
        if (trashed.isEmpty()) continue;
        const bool directory = trashed.first().trashEntry.isDir();
        items.append({{}, path, [path, saved = std::move(trashed), restored = false]() mutable {
            if (!restored) {
                const auto error = restoreTrashedItem(saved);
                if (error.isEmpty()) restored = true;
                return error;
            }
            for (const auto& item : saved) {
                const QFileInfo current(item.originalPath);
                if (current.isSymLink() || !current.exists() || current.birthTime() != item.trashEntry.birthTime() ||
                    current.lastModified() != item.trashEntry.lastModified() || current.size() != item.trashEntry.size())
                    return QCoreApplication::translate("FileOperations", "The restored item has changed.");
            }
            QStringList failures;
            auto next = trashItem(path, failures);
            if (!failures.isEmpty()) {
                if (!next.isEmpty()) failures.append(restoreTrashedItem(next));
                return failures.join('\n');
            }
            saved = std::move(next);
            restored = false;
            return QString{};
        }, {}, {}, directory});
    }
    const int count = static_cast<int>(items.size());
    recordUndoOperation(UndoKind::Trash, std::move(items));
    return count;
}

void BrowseController::revealSelected() {
    if (!selectedPaths_.isEmpty() &&
        !PlatformServices::revealInFileManager(selectedPaths_.first())) {
        setStatusText(QCoreApplication::translate("BrowseController", "Could not open the system file manager"));
    }
}

void BrowseController::showSelectedProperties() {
    if (selectedPaths_.size() == 1) emit propertiesRequested(selectedPaths_.first());
}

void BrowseController::openSelected() {
    const QStringList selectedImages = selectedImagePaths();
    if (selectedImages.isEmpty()) {
        return;
    }
    const QStringList paths = allImagePaths();
    const int index = std::max(0, static_cast<int>(paths.indexOf(selectedImages.first())));
    emit fullScreenRequested(paths, index);
}

void BrowseController::compareSelected() {
    const QStringList paths = selectedImagePaths();
    if (paths.size() < 2 || paths.size() > 4) {
        setStatusText(QCoreApplication::translate("BrowseController", "Select 2–4 images to compare"));
        return;
    }
    emit compareRequested(paths);
}

void BrowseController::editSelectedRawParameters() {
    if (canEditRaw()) emit rawParametersRequested(selectedPaths_.first());
}

void BrowseController::beginImageOperation(QStringList paths, const QString& status) {
    imageOperationPaths = std::move(paths);
    transformBusy_ = true;
    emit transformBusyChanged();
    notifyTransformAvailability();
    setStatusText(status);
}

void BrowseController::finishImageOperation() {
    imageOperationPaths.clear();
    transformBusy_ = false;
    emit transformBusyChanged();
    notifyTransformAvailability();
}

QString BrowseController::startTransform(const QStringList& paths,
                                         std::function<QString(const QString&)> work,
                                         bool restoringOriginal) {
    if (!imageOperationPaths.isEmpty() || conflictsWithTransform(paths)) return transformInProgress();
    if (paths.isEmpty()) return tr("Select an image to edit.");
    const bool batch = paths.size() > 1;
    const QString name = QFileInfo(paths.first()).fileName();
    beginImageOperation(paths, batch ? tr("Processing %1 images…").arg(paths.size())
                                     : tr("Processing %1…").arg(name));
    const QPointer<BrowseController> self(this);
    transformPool_.start([self, paths, batch, name, restoringOriginal, work = std::move(work),
                          parameters = loadedRawParameters(loader_, paths)] {
        QStringList processedPaths;
        QStringList errors;
        UndoItems undoBatch;
        for (const QString& path : paths) {
            const QString error = runTrackedEdit(path, restoringOriginal, parameters.value(path),
                                                 [&] { return work(path); }, undoBatch);
            if (error.isEmpty()) processedPaths.append(path);
            else errors.append(batch ? QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error) : error);
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, batch, name, processedPaths = std::move(processedPaths),
                                         errors = std::move(errors), undoBatch = std::move(undoBatch)]() mutable {
            if (!self) return;
            recordUndoOperation(UndoKind::ImageEdit, std::move(undoBatch));
            self->finishImageOperation();
            for (const QString& path : processedPaths) {
                if (const auto raw = RawPresetStore::loadForFile(path)) self->loader_->setRawParameters(path, *raw);
            }
            if (!processedPaths.isEmpty()) self->refreshTransformedPaths(processedPaths);
            const QString summary = batch ? tr("%1 processed, %2 failed").arg(processedPaths.size()).arg(errors.size())
                                          : tr("Finished processing %1").arg(name);
            const QString status = errors.isEmpty() ? summary
                : batch ? QStringLiteral("%1 · %2").arg(summary, errors.first()) : errors.first();
            self->setStatusText(status);
            notifyTransformAvailability();
            emit self->transformFinished(summary, errors);
        }, Qt::QueuedConnection);
    });
    return {}; // Accepted; asynchronous errors are delivered by transformFinished.
}

QString BrowseController::transformSelected(bool clockwise) {
    if (!imageOperationPaths.isEmpty()) return transformInProgress();
    const auto paths = selectedImagePaths();
    if (paths.isEmpty()) return tr("Select an image to edit.");
    const auto direction = clockwise ? QuarterTurn::Clockwise : QuarterTurn::CounterClockwise;
    if (paths.size() == 1) {
        const QString& path = paths.first();
        if (!ImageTransformer::supportsEditing(path)) return tr("Select an image to edit.");
        const auto raw = transformRawParameters(path, loader_->rawParameters(path));
        if (!raw && RawPresetStore::isHeaderlessImage(path)) {
            const QString error = rawParametersRequired();
            setStatusText(error);
            return error;
        }
        return startTransform(paths, [direction, raw](const QString& path) {
            return ImageTransformer::rotate(path, direction, raw);
        });
    }
    return startTransform(paths, [direction, parameters = loadedRawParameters(loader_, paths)](const QString& path) {
        const auto raw = transformRawParameters(path, parameters.value(path));
        if (!raw && RawPresetStore::isHeaderlessImage(path)) return rawParametersRequired();
        return ImageTransformer::rotate(path, direction, raw);
    });
}

QString BrowseController::rotateSelectedClockwise() { return transformSelected(true); }

QString BrowseController::rotateSelectedCounterClockwise() { return transformSelected(false); }

QString BrowseController::resizeSelected(int width, int height) {
    if (!imageOperationPaths.isEmpty()) return transformInProgress();
    const auto paths = selectedImagePaths();
    if (paths.size() != 1 || !ImageTransformer::supportsEditing(paths.first()))
        return QCoreApplication::translate("FileOperations", "Select one image first.");
    const QSize size(width, height);
    if (const QString error = resizeTargetError(size, {}); !error.isEmpty()) return error;
    const QString& path = paths.first();
    const auto raw = transformRawParameters(path, loader_->rawParameters(path));
    if (!raw && RawPresetStore::isHeaderlessImage(path)) return rawParametersRequired();
    if (const QString error = resizeTargetError(size, raw); !error.isEmpty()) return error;
    return startTransform(paths, [size, raw](const QString& path) { return resizeImage(path, size, raw); });
}

QString BrowseController::resizeImages(const QStringList& paths, double width, double height,
                                      bool percentage, bool keepAspectRatio) {
    if (!imageOperationPaths.isEmpty()) return transformInProgress();
    QStringList uniquePaths = paths;
    uniquePaths.removeDuplicates();
    if (uniquePaths.isEmpty()) return tr("Select an image to edit.");
    const double minimum = percentage ? 0.01 : 1.0;
    if (!std::isfinite(width) || !std::isfinite(height) || width < minimum || height < minimum ||
        width > maximumResizeDimension || height > maximumResizeDimension) return resizeDimensionsError();

    return startTransform(uniquePaths, [width, height, percentage, keepAspectRatio,
                                       parameters = loadedRawParameters(loader_, uniquePaths)](const QString& path) {
        if (!ImageTransformer::supportsEditing(path))
            return QCoreApplication::translate("FileOperations", "This image format is read-only.");
        const auto raw = transformRawParameters(path, parameters.value(path));
        if (!raw && RawPresetStore::isHeaderlessImage(path)) return rawParametersRequired();
        double targetWidth = width;
        double targetHeight = height;
        if (percentage || keepAspectRatio) {
            QSize source;
            if (RawImageDecoder::isRockchipRaw(path)) {
                const auto layout = RawImageDecoder::rockchipParameters(path);
                if (!layout) return tr("Could not read the RKRAW dimensions.");
                source = layout->size;
            } else if (raw) {
                source = raw->size;
            } else {
                QImageReader reader(path);
                reader.setAutoTransform(true);
                source = reader.size();
                if (source.isEmpty()) source = reader.read().size();
                else if (reader.transformation().testFlag(QImageIOHandler::TransformationRotate90)) source.transpose();
                if (source.isEmpty()) return reader.errorString();
            }
            if (percentage) {
                targetWidth = source.width() * width / 100.0;
                targetHeight = source.height() * (keepAspectRatio ? width : height) / 100.0;
            } else {
                const double scale = std::min(width / source.width(), height / source.height());
                targetWidth = source.width() * scale;
                targetHeight = source.height() * scale;
            }
        }
        targetWidth = std::max(1.0, std::round(targetWidth));
        targetHeight = std::max(1.0, std::round(targetHeight));
        if (targetWidth > maximumResizeDimension || targetHeight > maximumResizeDimension)
            return resizeDimensionsError();
        const QSize size(static_cast<int>(targetWidth), static_cast<int>(targetHeight));
        if (const QString error = resizeTargetError(size, raw); !error.isEmpty()) return error;
        return resizeImage(path, size, raw);
    });
}

QString BrowseController::restoreSelected() {
    if (!imageOperationPaths.isEmpty()) return transformInProgress();
    const auto paths = selectedImagePaths();
    if (paths.size() != 1 || !ImageTransformer::supportsEditing(paths.first()) ||
        !ImageTransformer::canRestore(paths.first())) {
        return QCoreApplication::translate("FileOperations", "No original image backup is available.");
    }
    return startTransform(paths, ImageTransformer::restore, true);
}

QString BrowseController::applyImageEdit(const QString& path, const std::optional<RawImageParameters>& loadedRaw,
                                         const std::function<QString()>& work) {
    if (hasPendingFileOperations()) return transformInProgress();
    UndoItems batch;
    const QString error = runTrackedEdit(path, false, loadedRaw, work, batch);
    recordUndoOperation(UndoKind::ImageEdit, std::move(batch));
    return error;
}

void BrowseController::undoOperation() { applyHistory(false); }
void BrowseController::redoOperation() { applyHistory(true); }

void BrowseController::applyHistory(bool redo) {
    if (redo ? !canRedoOperation() : !canUndoOperation()) return;
    const auto operation = (redo ? redoHistory : undoHistory).back();
    QStringList paths;
    for (const auto& item : operation.items) {
        if (!item.path.isEmpty()) paths.append(item.path);
        if (!item.originalPath.isEmpty() && item.originalPath != item.path) paths.append(item.originalPath);
        for (const auto& pair : item.renames) paths << pair.first << pair.second;
    }
    QHash<QString, std::optional<RawImageParameters>> raw;
    if (operation.kind == UndoKind::ImageEdit) raw = loadedRawParameters(loader_, paths);
    const QString name = undoOperationName(operation.kind);
    beginImageOperation(std::move(paths), (redo ? tr("Redoing %1…") : tr("Undoing %1…")).arg(name));
    const QPointer<BrowseController> self(this);
    transformPool_.start([self, operation, name, redo, raw] {
        UndoItems failed;
        UndoItems restored;
        QStringList errors;
        bool parentFailed = false;
        for (auto item : operation.items) {
            if (parentFailed) {
                failed.append(std::move(item));
                continue;
            }
            QString error;
            try { error = item.reverse(); }
            catch (const std::exception&) { error = tr("The operation could not be undone."); }
            if (error.isEmpty()) restored.append(std::move(item));
            else {
                // A failed folder recreation must not redirect a grouped move
                // into an unrelated directory that now occupies the same name.
                parentFailed = redo && operation.kind == UndoKind::Move && item.originalPath.isEmpty();
                const QString path = item.path.isEmpty() ? item.originalPath : item.path;
                errors.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
                failed.append(std::move(item));
            }
        }
        auto* app = QCoreApplication::instance();
        QMetaObject::invokeMethod(app, [self, id = operation.id, kind = operation.kind, name, redo, raw,
                                        failed = std::move(failed), restored = std::move(restored),
                                        errors = std::move(errors)]() mutable {
            auto& history = redo ? redoHistory : undoHistory;
            auto& opposite = redo ? undoHistory : redoHistory;
            const auto entry = std::find_if(history.begin(), history.end(), [id](const auto& item) { return item.id == id; });
            const bool current = entry != history.end() && entry == std::prev(history.end());
            if (entry != history.end()) {
                if (failed.isEmpty()) history.erase(entry);
                else entry->items = std::move(failed);
            }
            if (self) self->finishImageOperation();
            else imageOperationPaths.clear();
            if (kind == UndoKind::ImageEdit) {
                QStringList restoredPaths;
                for (auto& item : restored) {
                    if (self) self->loader_->setRawParameters(item.path, item.loadedRaw);
                    item.loadedRaw = raw.value(item.path);
                    restoredPaths.append(item.path);
                }
                if (self && !restoredPaths.isEmpty()) self->refreshTransformedPaths(restoredPaths);
            } else if (!restored.isEmpty() && self) {
                QStringList affected;
                QSet<QString> directories;
                QVector<QPair<QString, QString>> changes;
                for (const auto& item : restored) {
                    if (item.directory) {
                        const auto& before = redo ? item.originalPath : item.path;
                        const auto& after = redo ? item.path : item.originalPath;
                        if (!before.isEmpty() && after.isEmpty() && !QFileInfo(before).isDir())
                            emit self->folderRelocated(before, {});
                    }
                    if (item.renames.isEmpty()) changes.append({item.path, item.originalPath});
                    else changes += item.renames;
                }
                for (const auto& pair : changes) {
                    for (const auto& path : {pair.first, pair.second}) {
                        if (path.isEmpty()) continue;
                        affected.append(path);
                        directories.insert(QFileInfo(path).absolutePath());
                    }
                }
                self->loader_->invalidatePaths(affected);
                for (const auto& pair : changes) {
                    const auto& before = redo ? pair.second : pair.first;
                    const auto& after = redo ? pair.first : pair.second;
                    if (redo && (kind == UndoKind::Move || kind == UndoKind::Trash) && !before.isEmpty() && !QFileInfo(after).isDir()) {
                        emit self->fileMoved(before, after);
                        if (after.isEmpty()) FileCatalogBus::instance().publishRemoved(before);
                        else FileCatalogBus::instance().publishMoved(before, after);
                    }
                    emit self->filePathUndone(before, after);
                    FileCatalogBus::instance().publishUndone(before, after);
                }
                for (auto* pane : std::as_const(transformObservers))
                    if (directories.contains(pane->currentDirectory_)) pane->rescanCurrentDirectory();
            }
            int count = 0;
            for (const auto& item : restored) {
                if (kind == UndoKind::Move && item.originalPath.isEmpty() && restored.size() > 1) continue;
                count += item.renames.isEmpty() ? 1 : static_cast<int>(item.renames.size());
            }
            if (current && count) {
                // A grouped move removes its new directory last and recreates it first.
                std::reverse(restored.begin(), restored.end());
                opposite.push_back({++undoSerial, kind, std::move(restored)});
                if (opposite.size() > maximumUndoSteps) opposite.pop_front();
            }
            const QString summary = redo ? tr("Redid %1 for %n item(s)", nullptr, count).arg(name)
                                         : tr("Undid %1 for %n item(s)", nullptr, count).arg(name);
            const QString message = errors.isEmpty() ? summary
                : tr("%1 · %2 failed · %3").arg(summary).arg(errors.size()).arg(errors.first());
            if (self) self->setStatusText(message);
            notifyTransformAvailability();
            if (self) emit self->undoOperationFinished(message, !errors.isEmpty());
        }, Qt::QueuedConnection);
    });
}

bool BrowseController::applyGlobalHistory(bool redo, ImageLoader* loader, QObject* receiver,
                                          std::function<void(const GlobalHistoryResult&)> callback) {
    if (!loader || (redo ? !canRedoGlobal() : !canUndoGlobal())) return false;
    const auto operation = (redo ? redoHistory : undoHistory).back();
    QStringList paths;
    for (const auto& item : operation.items) {
        if (!item.path.isEmpty()) paths.append(item.path);
        if (!item.originalPath.isEmpty() && item.originalPath != item.path) paths.append(item.originalPath);
        for (const auto& pair : item.renames) paths << pair.first << pair.second;
    }
    QHash<QString, std::optional<RawImageParameters>> raw;
    if (operation.kind == UndoKind::ImageEdit) raw = loadedRawParameters(loader, paths);
    const QString name = undoOperationName(operation.kind);
    imageOperationPaths = std::move(paths);
    notifyTransformAvailability();
    const QPointer<ImageLoader> safeLoader(loader);
    const QPointer<QObject> safeReceiver(receiver);
    auto pool = globalHistoryPool();
    if (!pool) {
        imageOperationPaths.clear();
        notifyTransformAvailability();
        return false;
    }
    pool->start([operation, name, redo, raw, safeLoader, safeReceiver,
                 callback = std::move(callback)]() mutable {
        UndoItems failed;
        UndoItems restored;
        QStringList errors;
        bool parentFailed = false;
        for (auto item : operation.items) {
            if (parentFailed) {
                failed.append(std::move(item));
                continue;
            }
            QString error;
            try { error = item.reverse(); }
            catch (const std::exception&) {
                error = QCoreApplication::translate("BrowseController", "The operation could not be undone.");
            }
            if (error.isEmpty()) restored.append(std::move(item));
            else {
                parentFailed = redo && operation.kind == UndoKind::Move && item.originalPath.isEmpty();
                const QString path = item.path.isEmpty() ? item.originalPath : item.path;
                errors.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
                failed.append(std::move(item));
            }
        }
        auto* app = QCoreApplication::instance();
        if (!app) return;
        QMetaObject::invokeMethod(app, [id = operation.id, kind = operation.kind, name, redo, raw,
                                        safeLoader, safeReceiver, callback = std::move(callback),
                                        failed = std::move(failed), restored = std::move(restored),
                                        errors = std::move(errors)]() mutable {
            auto& history = redo ? redoHistory : undoHistory;
            auto& opposite = redo ? undoHistory : redoHistory;
            const auto entry = std::find_if(history.begin(), history.end(),
                                            [id](const auto& item) { return item.id == id; });
            const bool current = entry != history.end() && entry == std::prev(history.end());
            if (entry != history.end()) {
                if (failed.isEmpty()) history.erase(entry);
                else entry->items = std::move(failed);
            }
            imageOperationPaths.clear();
            GlobalHistoryResult result;
            result.failed = !errors.isEmpty();
            result.imageEdit = kind == UndoKind::ImageEdit;
            if (result.imageEdit) {
                for (auto& item : restored) {
                    if (safeLoader) safeLoader->setRawParameters(item.path, item.loadedRaw);
                    item.loadedRaw = raw.value(item.path);
                    result.editedPaths.append(item.path);
                }
                if (safeLoader && !result.editedPaths.isEmpty())
                    safeLoader->invalidatePaths(result.editedPaths);
                for (auto* pane : std::as_const(transformObservers)) {
                    if (!result.editedPaths.isEmpty())
                        pane->refreshTransformedPaths(result.editedPaths);
                }
                for (const QString& editedPath : std::as_const(result.editedPaths))
                    FileCatalogBus::instance().publishEdited(editedPath);
            } else if (!restored.isEmpty()) {
                QStringList affected;
                QSet<QString> directories;
                QVector<QPair<QString, QString>> changes;
                for (const auto& item : restored) {
                    if (item.directory) {
                        const auto& before = redo ? item.originalPath : item.path;
                        const auto& after = redo ? item.path : item.originalPath;
                        if (!before.isEmpty() && after.isEmpty() && !QFileInfo(before).isDir()) {
                            for (auto* pane : std::as_const(transformObservers))
                                emit pane->folderRelocated(before, {});
                        }
                    }
                    if (item.renames.isEmpty()) changes.append({item.path, item.originalPath});
                    else changes += item.renames;
                }
                for (const auto& pair : changes) {
                    for (const auto& path : {pair.first, pair.second}) {
                        if (path.isEmpty()) continue;
                        affected.append(path);
                        directories.insert(QFileInfo(path).absolutePath());
                    }
                    const auto& before = redo ? pair.second : pair.first;
                    const auto& after = redo ? pair.first : pair.second;
                    result.pathChanges.append({before, after});
                }
                if (safeLoader) safeLoader->invalidatePaths(affected);
                for (const auto& pair : std::as_const(result.pathChanges)) {
                    if (redo && (kind == UndoKind::Move || kind == UndoKind::Trash) &&
                        !pair.first.isEmpty() && !QFileInfo(pair.second).isDir()) {
                        if (pair.second.isEmpty()) FileCatalogBus::instance().publishRemoved(pair.first);
                        else FileCatalogBus::instance().publishMoved(pair.first, pair.second);
                    }
                    FileCatalogBus::instance().publishUndone(pair.first, pair.second);
                }
                for (auto* pane : std::as_const(transformObservers)) {
                    if (directories.contains(pane->currentDirectory_))
                        pane->rescanCurrentDirectory();
                }
            }
            int count = 0;
            for (const auto& item : restored) {
                if (kind == UndoKind::Move && item.originalPath.isEmpty() && restored.size() > 1) continue;
                count += item.renames.isEmpty() ? 1 : static_cast<int>(item.renames.size());
            }
            if (current && count) {
                std::reverse(restored.begin(), restored.end());
                opposite.push_back({++undoSerial, kind, std::move(restored)});
                if (opposite.size() > maximumUndoSteps) opposite.pop_front();
            }
            const QString summary = redo
                ? QCoreApplication::translate("BrowseController", "Redid %1 for %n item(s)", nullptr, count).arg(name)
                : QCoreApplication::translate("BrowseController", "Undid %1 for %n item(s)", nullptr, count).arg(name);
            result.message = errors.isEmpty() ? summary
                : QCoreApplication::translate("BrowseController", "%1 · %2 failed · %3")
                      .arg(summary).arg(errors.size()).arg(errors.first());
            notifyTransformAvailability();
            if (safeReceiver && callback) callback(result);
        }, Qt::QueuedConnection);
    });
    return true;
}

void BrowseController::openImageExportPicker(const QStringList& sources, QWindow* parentWindow) {
    const auto formats = imageExportFormats(sources);
    if (sources.isEmpty() || formats.isEmpty()) {
        emit imageExportPickerFinished({}, {}, false, tr("Select an image to export."));
        return;
    }
    const QFileInfo source(sources.first());
    ImageExportPickerOptions options;
    options.directory = QDir::toNativeSeparators(source.absolutePath());
    options.fileName = source.completeBaseName() + QStringLiteral("-export");
    options.batch = sources.size() > 1;
    options.title = options.batch ? tr("Export %1 images").arg(sources.size()) : tr("Save Image As");
    options.exportLabel = tr("Export");
    options.formats = formats;

    const QPointer<BrowseController> self(this);
    showImageExportPicker(parentWindow, options, [self, batch = options.batch](ImageExportPickerResult result) {
        if (!self) return;
        const QString error = result.failed ? tr("Could not open the system export dialog.") : QString{};
        // The save panel confirms replacement for the exact path it returns.
        const bool overwrite = !batch && QFileInfo::exists(result.destination.toLocalFile());
        emit self->imageExportPickerFinished(result.destination, result.format, overwrite, error);
    });
}

QString BrowseController::startImageExport(const QStringList& paths, const QUrl& destination,
                                            const QString& format, bool overwrite) {
    if (!imageOperationPaths.isEmpty()) return transformInProgress();
    if (paths.isEmpty()) return tr("Select an image to export.");
    if (!imageExportFormats(paths).contains(format)) return tr("This export format is unavailable.");

    const bool batch = paths.size() > 1;
    const QString target = destination.toLocalFile();
    if (batch) {
        if (target.isEmpty() || !QFileInfo(target).isDir()) return tr("Choose a local export folder.");
    } else {
        const QString error = imageExportDestinationError(paths.first(), target, format);
        if (!error.isEmpty()) return error;
    }

    QVector<ImageExportSource> sources;
    sources.reserve(paths.size());
    for (const QString& path : paths) {
        const auto raw = RawPresetStore::isHeaderlessImage(path) ? loader_->rawParameters(path)
                                                               : loader_->rawParametersOverride(path);
        sources.append({path, raw});
    }
    QStringList processingPaths = paths;
    processingPaths.append(target);
    if (conflictsWithTransform(processingPaths)) return transformInProgress();
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    exportCancel_ = cancelFlag;
    beginImageOperation(std::move(processingPaths), batch ? tr("Exporting %1 images…").arg(paths.size())
                                          : tr("Saving %1…").arg(QFileInfo(target).fileName()));

    const QPointer<BrowseController> self(this);
    transformPool_.start([self, sources = std::move(sources), target, format, batch, overwrite, cancelFlag] {
        const auto reportProgress = [self](qsizetype completed) {
            if (!self) return;
            QMetaObject::invokeMethod(self, [self, completed] {
                if (self) emit self->imageExportProgress(static_cast<int>(completed));
            }, Qt::QueuedConnection);
        };
        ImageExportResult result = mvpview::exportImages(sources, target, format, batch, overwrite,
                                                         reportProgress, cancelFlag.get());
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, batch, cancelFlag, result = std::move(result)] {
            if (!self) return;
            if (self->exportCancel_ == cancelFlag) self->exportCancel_.reset();
            self->finishImageOperation();
            if (!result.savedPaths.isEmpty() &&
                QFileInfo(result.savedPaths.first()).absolutePath() == self->currentDirectory_) {
                self->rescanCurrentDirectory();
            }
            QString summary;
            if (result.cancelled) {
                summary = tr("Export cancelled · %1 saved, %2 failed")
                              .arg(result.savedPaths.size()).arg(result.errors.size());
            } else if (batch) {
                summary = tr("%1 saved, %2 failed").arg(result.savedPaths.size()).arg(result.errors.size());
            } else if (result.errors.isEmpty()) {
                summary = tr("Saved %1").arg(QFileInfo(result.savedPaths.first()).fileName());
            } else {
                summary = tr("Could not save image");
            }
            self->setStatusText(batch || result.cancelled || result.errors.isEmpty() ? summary : result.errors.first());
            notifyTransformAvailability();
            emit self->imageExportFinished(summary, result.errors);
        }, Qt::QueuedConnection);
    });
    return {};
}

void BrowseController::cancelImageExport() {
    if (exportCancel_) exportCancel_->store(true, std::memory_order_relaxed);
}

void BrowseController::refreshTransformedPaths(const QStringList& paths) {
    loader_->invalidatePaths(paths);
    if (!selectedProbePath_.isEmpty() && paths.contains(selectedProbePath_)) {
        const QString probe = selectedProbePath_;
        selectedProbePath_.clear();
        selectedProbeCanRestore_ = false;
        selectedProbeSize_ = {};
        probeSingleSelectionAsync(probe);
    }
    for (const QString& path : paths) {
        thumbnailModel_->invalidateThumbnail(path);
        if (galleryPath_ == path) {
            setGalleryPath({});
            setGalleryPath(path);
        }
        emit imageTransformed(path);
        FileCatalogBus::instance().publishEdited(path);
    }
    rescanCurrentDirectory();
}

void BrowseController::setGalleryPath(const QString& path) {
    const QString normalized = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
    if (galleryPath_ == normalized && (galleryFrame_ || normalized.isEmpty())) {
        return;
    }
    if (!galleryPath_.isEmpty() && directoryWatcher_->files().contains(galleryPath_)) {
        directoryWatcher_->removePath(galleryPath_);
    }
    galleryPath_ = normalized;
    galleryUpgradeTimer_->stop();
    galleryPreviewHandle_.cancel();
    galleryFullHandle_.cancel();
    galleryFullRequested_ = false;
    galleryFullResolution_ = false;
    galleryFrame_.reset();
    galleryProbe_.clear();
    galleryImageSize_ = {};
    galleryInfoText_.clear();
    emit galleryImageChanged();

    const int row = thumbnailModel_->rowForPath(normalized);
    if (normalized.isEmpty() || (row >= 0 && thumbnailModel_->files().at(row).isDirectory)) {
        return;
    }
    const quint64 requestId = ++galleryRequestId_;
    const QPointer<BrowseController> self(this);
    // Match the QML image provider's representation and RAW parameters so the
    // information panel and displayed preview share one in-flight decode.
    auto parameters = loader_->rawParameters(normalized);
    DecodeRequest request{normalized, DecodePurpose::Preview, QSize(2048, 2048), parameters};
    request.requireDisplayImage = true;
    galleryPreviewHandle_ = loader_->request(
        requestId, std::move(request),
        [self, normalized](quint64 completedId, const DecodeResult& result) {
            if (!self || completedId != self->galleryRequestId_ ||
                normalized != self->galleryPath_) {
                return;
            }
            if (result.frame && !self->networkAccess_->isRemote(normalized) &&
                !self->directoryWatcher_->files().contains(normalized))
                self->directoryWatcher_->addPath(normalized);
            if (result.rawParametersRequired) self->galleryInfoText_ = result.error;
            self->applyGalleryFrame(result.frame, false);
        }, RequestOptions{LoadCategory::Interactive, 0, QStringLiteral("gallery")});
}

void BrowseController::requestGalleryFull() {
    if (galleryFullRequested_ || galleryFullResolution_ || galleryHasRaster() || galleryPath_.isEmpty()) {
        return;
    }
    galleryFullRequested_ = true;
    const QString requestedPath = galleryPath_;
    const quint64 requestId = galleryRequestId_;
    const QPointer<BrowseController> self(this);
    galleryFullHandle_ = loader_->request(
        requestId, {requestedPath, DecodePurpose::Full, {}},
        [self, requestedPath](quint64 completedId, const DecodeResult& result) {
            if (!self || completedId != self->galleryRequestId_ ||
                requestedPath != self->galleryPath_) {
                return;
            }
            self->galleryFullRequested_ = false;
            if (result.frame) {
                self->applyGalleryFrame(withPngDetail(self->galleryFrame_, result.frame), true);
            }
        },
        RequestOptions{LoadCategory::Interactive, 10, QStringLiteral("gallery-pixel-probe")});
}

void BrowseController::applyGalleryFrame(const ImageFramePtr& frame, bool fullResolution) {
    galleryProbe_.clear();
    galleryFrame_ = frame;
    galleryFullResolution_ = fullResolution && frame;
    if (frame && !fullResolution && !galleryHasRaster()) galleryUpgradeTimer_->start();
    else galleryUpgradeTimer_->stop();
    if (frame) {
        const RawPlaneAccessor raw(*frame);
        if (frame->descriptor.presentationSize.isValid()) {
            galleryImageSize_ = frame->descriptor.presentationSize;
        } else if (raw.isValid()) {
            galleryImageSize_ = raw.displaySize();
        } else if (!frame->mappedPixels.isNull()) {
            galleryImageSize_ = frame->mappedPixels.size();
        } else if (fullResolution) {
            if (const QImage* image = frame->qImage()) {
                // Full decoded pixels already include EXIF orientation.
                galleryImageSize_ = image->size();
            }
        } else {
            galleryImageSize_ = frame->metadata.sourceSize.isValid()
                                    ? frame->metadata.sourceSize
                                    : frame->descriptor.size;
            if (const QImage* image = frame->qImage();
                image && galleryImageSize_.isValid() &&
                (image->width() > image->height()) !=
                    (galleryImageSize_.width() > galleryImageSize_.height())) {
                galleryImageSize_.transpose();
            }
        }
        if (!galleryImageSize_.isValid()) {
            galleryImageSize_ = frame->descriptor.size;
        }
        const QSize nativeSize = galleryHasPresentationSize() ? frame->metadata.sourceSize : galleryImageSize_;
        const int bits = std::max(1, frame->descriptor.validBits);
        galleryInfoText_ =
            QStringLiteral("%1 × %2  %3-bit  %4  %5")
                .arg(nativeSize.width())
                .arg(nativeSize.height())
                .arg(bits)
                .arg(frame->metadata.format.toUpper())
                .arg(formatFileSizeDecimal(frame->metadata.fileSize));
    }
    emit galleryImageChanged();
}

QString BrowseController::probeGalleryPixel(int x, int y) {
    if (!galleryFrame_ || !galleryImageSize_.isValid() || x < 0 || y < 0 ||
        x >= galleryImageSize_.width() || y >= galleryImageSize_.height()) {
        galleryProbe_.clear();
        return {};
    }
    if (!galleryFullResolution_ && !galleryHasRaster()) {
        requestGalleryFull();
        return QCoreApplication::translate("FileOperations", "Loading pixel data…");
    }

    const bool hasPresentationSize = galleryHasPresentationSize();
    ComparisonPixelSample sample;
    if (galleryFrame_->mappedPixels.tiles) {
        galleryProbe_.request(galleryFrame_, {x, y}, galleryImageSize_);
        if (const auto* ready = galleryProbe_.sample()) sample = *ready;
        else return QCoreApplication::translate("FileOperations", "Loading pixel data…");
    } else {
        sample = hasPresentationSize
            ? ComparisonPixelProbe::sampleAtLogicalPixel(*galleryFrame_, {x, y}, galleryImageSize_)
            : ComparisonPixelProbe::sampleAtDisplayPixel(*galleryFrame_, {x, y});
    }
    if (!sample.valid) {
        return {};
    }
    const QPoint pixel = hasPresentationSize ? sample.sourcePixel : QPoint(x, y);
    return QStringLiteral("x %1 · y %2 · %3").arg(pixel.x()).arg(pixel.y()).arg(sample.sourceValueText());
}

void BrowseController::setGridCellWidth(int width) {
    width = std::clamp(width, 144, 320);
    if (gridCellWidth_ == width) {
        return;
    }
    gridCellWidth_ = width;
    QSettings().setValue(QStringLiteral("browser/qmlGridCellWidth"), gridCellWidth_);
    emit gridCellWidthChanged();
}

void BrowseController::failNetworkDirectory(bool timedOut) {
    if (pendingNetworkPath_.isEmpty()) return;
    const QString path = std::exchange(pendingNetworkPath_, {});
    networkDirectoryTimer_->stop();
    ++directoryRequestGeneration_; // Discard any late redirector result.
    navigationHistoryIndex_ = confirmedHistoryIndex_;
    if (currentDirectory_.isEmpty()) applyDirectory(startupFallbackDirectory(), true);
    emit navigationStateChanged();
    const QString message = timedOut
        ? tr("Opening the network folder timed out after 10 seconds: %1\nReturned to the previous folder.").arg(path)
        : tr("Network folder is unavailable: %1").arg(path);
    setStatusText(message);
    emit directoryOpenFailed(path, message);
}

QString BrowseController::directoryAccessDeniedMessage(const QString& path) {
    return QCoreApplication::translate("BrowseController", "macOS denied access to %1.")
        .arg(QDir::toNativeSeparators(path));
}

void BrowseController::openDirectoryInternal(const QString& path, bool addToHistory,
                                             DirectorySource source, QStringList initialSelection) {
    networkDirectoryTimer_->stop();
    pendingNetworkPath_.clear();
    const quint64 requestGeneration = ++directoryRequestGeneration_;
    if (networkAccess_->isRemote(path)) {
        pendingNetworkPath_ = path;
        networkRequestElapsed_.start();
        networkDirectoryTimer_->start();
        setStatusText(tr("Connecting to network folder…"));
        const auto guard = dispatchGuard_;
        const auto readNetwork = networkAccess_->read;
        networkPool_.start([guard, readNetwork, path, addToHistory, requestGeneration,
                            initialSelection = std::move(initialSelection)]() mutable {
            std::optional<QVector<ImageFileRecord>> files;
            try { files = readNetwork(path); }
            catch (const std::exception&) { /* Report through the same failure path. */ }
            const QMutexLocker lock(&guard->mutex);
            if (!guard->target) return;
            QMetaObject::invokeMethod(
                guard->target,
                [guard, path, addToHistory, requestGeneration, files = std::move(files),
                 initialSelection = std::move(initialSelection)]() mutable {
                    BrowseController* self = nullptr;
                    {
                        const QMutexLocker invokeLock(&guard->mutex);
                        self = guard->target;
                    }
                    if (!self || self->directoryRequestGeneration_ != requestGeneration) return;
                    if (self->networkRequestElapsed_.elapsed() >= 10000) {
                        self->failNetworkDirectory(true);
                        return;
                    }
                    if (!files) {
                        self->failNetworkDirectory(false);
                        return;
                    }
                    self->applyDirectory(path, addToHistory, std::move(files), std::nullopt,
                                         initialSelection);
                },
                Qt::QueuedConnection);
        });
        return;
    }
#ifdef Q_OS_MACOS
    setStatusText(QCoreApplication::translate("BrowseController", "Opening %1…")
                      .arg(QDir::toNativeSeparators(path)));
    runDirectoryAccessTask(this,
        [path] { return checkDirectoryAccess(path); },
        [this, path, addToHistory, source, requestGeneration,
         initialSelection = std::move(initialSelection)](DirectoryAccess access) {
            if (directoryRequestGeneration_ != requestGeneration) return;
            if (access == DirectoryAccess::Allowed) {
                if (addToHistory) navigationHistoryIndex_ = confirmedHistoryIndex_;
                applyDirectory(path, addToHistory, std::nullopt, std::nullopt, initialSelection);
                return;
            }

            navigationHistoryIndex_ = confirmedHistoryIndex_;
            emit navigationStateChanged();
            if (access == DirectoryAccess::Denied) {
                setStatusText(directoryAccessDeniedMessage(path));
                emit directoryAccessDenied(path);
                return;
            }
            if (source == DirectorySource::Recent &&
                (access == DirectoryAccess::Missing || access == DirectoryAccess::NotDirectory)) {
                setStatusText(selectionStatusText());
                emit recentDirectoryMissing(path);
                return;
            }
            const QString displayPath = QDir::toNativeSeparators(path);
            QString message = QCoreApplication::translate(
                "BrowseController", "Folder is hidden, unreadable, or unavailable: %1").arg(displayPath);
            if (access == DirectoryAccess::Missing)
                message = QCoreApplication::translate("FileOperations", "Folder does not exist: %1").arg(displayPath);
            else if (access == DirectoryAccess::NotDirectory)
                message = QCoreApplication::translate("FileOperations", "Path is not a folder: %1").arg(displayPath);
            setStatusText(message);
            if (source == DirectorySource::TypedPath) emit typedDirectoryOpenFailed(displayPath, message);
        });
#else
    const QFileInfo info(path);
    if (source == DirectorySource::Recent && !info.isDir()) {
        emit recentDirectoryMissing(path);
        return;
    }
    if (!info.exists() || !info.isDir() || !DirectoryScanner::isBrowsableEntry(info)) {
        setStatusText(QCoreApplication::translate("BrowseController", "Folder is hidden, unreadable, or unavailable: %1").arg(path));
        return;
    }
    applyDirectory(path, addToHistory, std::nullopt, std::nullopt, initialSelection);
#endif
}

void BrowseController::applyDirectory(const QString& path, bool addToHistory,
                                      std::optional<QVector<ImageFileRecord>> preparedFiles,
                                      std::optional<QVector<ImageFileRecord>> snapshotFiles,
                                      const QStringList& initialSelection) {
    networkDirectoryTimer_->stop();
    pendingNetworkPath_.clear();
    ++directoryRequestGeneration_;
    // The gallery owns an asynchronous decode independently of the thumbnail model. Clear it
    // before publishing the directory change so neither the old frame nor a late completion from
    // the previous folder can remain visible while the new folder is scanned.
    for (const auto& owner : viewportOwners_) loader_->updateViewport(owner, {}, false);
    setGalleryPath({});
    currentDirectory_ = QFileInfo(path).absoluteFilePath();
    recentImageFolderPending_ = true;
    // Persist at navigation time so an ordinary force-quit or crash still restores the last
    // meaningful workspace on the next start.
    diagnostics::event(diagnostics::Level::Info, diagnostics::browse(), QStringLiteral("directory.open"),
        {{"directory", diagnostics::fileId(currentDirectory_)}}, true);
    recentLocations_.removeAll(currentDirectory_);
    recentLocations_.prepend(currentDirectory_);
    while (recentLocations_.size() > 12) recentLocations_.removeLast();
    {
        QSettings settings;
        settings.setValue(QStringLiteral("browser/lastDirectory"), currentDirectory_);
        settings.setValue(QStringLiteral("browser/recentLocations"), recentLocations_);
        // The previous folder's offset was the last one reported before this navigation.
        persistViewportScrollPositions();
    }
    emit recentLocationsChanged();
    if (addToHistory &&
        (navigationHistoryIndex_ < 0 ||
         navigationHistory_.value(navigationHistoryIndex_) != currentDirectory_)) {
        while (navigationHistory_.size() > navigationHistoryIndex_ + 1) {
            navigationHistory_.removeLast();
        }
        navigationHistory_.append(currentDirectory_);
        navigationHistoryIndex_ = static_cast<int>(navigationHistory_.size()) - 1;
    }
    emit currentDirectoryChanged();
    emit navigationStateChanged();
    if (!filterText_.isEmpty()) {
        filterTimer_->stop();
        filterText_.clear();
        filterModel_->setSearchFilter({});
        emit filterTextChanged();
    }
    if (formatFilter_ != QStringLiteral("all")) {
        formatFilter_ = QStringLiteral("all");
        filterModel_->setFormatFilter(formatFilter_);
        emit formatFilterChanged();
    }
    clearSelection();
    if (!directoryWatcher_->directories().isEmpty()) {
        directoryWatcher_->removePaths(directoryWatcher_->directories());
    }
    // Registering the directory watcher waits until the listing has settled on screen: starting
    // an FSEvents stream costs time proportional to the directory's entry count (hundreds of
    // milliseconds for large photo libraries). The reconcile scan and drain batches already
    // cover any change inside this window.
    pendingWatcherDirectory_ = currentDirectory_;
    scanBatchTimer_->stop();
    pendingScanFiles_.clear(); pendingScanOffset_ = 0; pendingScanBatchEnds_.clear();
    thumbnailModel_->setFiles({});
    incrementalScan_ = true;
    snapshotReconcilePending_ = false;
    rescanAfterDrain_ = false;
    setStatusText(QCoreApplication::translate("BrowseController", "Scanning %1…").arg(QDir::toNativeSeparators(currentDirectory_)));
    confirmedHistoryIndex_ = navigationHistoryIndex_;
    if (preparedFiles) {
        scanner_->cancel();
        ++scanGeneration_; // Invalidate batches from the previous folder.
        thumbnailModel_->setFiles(*preparedFiles);
        emit scanner_->scanFinished(currentDirectory_, *preparedFiles, scanGeneration_);
    } else if (snapshotFiles && !snapshotFiles->isEmpty()) {
        // Snapshots are persisted in canonical default Name-ascending order (folders first),
        // so pass them directly to the model without eager QCollator::sortKey() overhead and
        // reconcile against the live filesystem on the next turn after the first frame paints.
        scanner_->cancel();
        ++scanGeneration_; // Invalidate batches from the previous folder.
        setScanning(false);
        if (filterModel_->sortMode() == BrowserSortMode::Type) {
            DirectorySnapshotStore::ensureSortKeys(*snapshotFiles);
        }
        thumbnailModel_->setFiles(std::move(*snapshotFiles), /*preSortedByDefaultName=*/true);
        showingSelectionStatus_ = true;
        setStatusText(selectionStatusText());
        snapshotReconcilePending_ = true;
        scanBatchTimer_->start(0);
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
            QStringLiteral("directory.first_content"),
            diagnostics::startupContext({{"items", thumbnailModel_->rowCount()}}), true);
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
            QStringLiteral("directory.snapshot_applied"),
            diagnostics::startupContext({{"items", thumbnailModel_->rowCount()}}), true);
    } else {
        scanGeneration_ = scanner_->scanAsync(currentDirectory_);
        setScanning(true);
    }
    if (!initialSelection.isEmpty()) updateSelection(initialSelection);
}

void BrowseController::rememberRecentImageFolder(const QVector<ImageFileRecord>& files) {
    if (!recentImageFolderPending_ ||
        std::none_of(files.cbegin(), files.cend(),
                     [](const ImageFileRecord& file) { return !file.isDirectory; })) {
        return;
    }
    recentImageFolderPending_ = false;
    if (!recentFolders_.isEmpty() && recentFolders_.first() == currentDirectory_) return;

    recentFolders_.removeAll(currentDirectory_);
    recentFolders_.prepend(currentDirectory_);
    while (recentFolders_.size() > 8) recentFolders_.removeLast();
    QSettings().setValue(QStringLiteral("browser/recentFolders"), recentFolders_);
    emit recentFoldersChanged();
}

void BrowseController::rescanCurrentDirectory() {
    if (currentDirectory_.isEmpty()) {
        return;
    }
    if (pendingScanOffset_ < pendingScanFiles_.size()) {
        // A reconcile against a partially drained listing would append the undrained snapshot
        // rows again through updateFiles. Wait for the drain to finish instead.
        rescanAfterDrain_ = true;
        return;
    }
    incrementalScan_ = false;
    scanGeneration_ = scanner_->scanAsync(currentDirectory_);
}

void BrowseController::registerPendingDirectoryWatcher() {
    const QString directory = std::exchange(pendingWatcherDirectory_, QString{});
    if (directory.isEmpty() || directory != currentDirectory_ ||
        directoryWatcher_->directories().contains(directory)) {
        return;
    }
    if (!PlatformServices::isRemoteNetworkPath(directory)) {
        directoryWatcher_->addPath(directory);
    }
}

QString BrowseController::selectionStatusText() const {
    return QCoreApplication::translate("BrowseController", "%1 items · %2 selected")
        .arg(filterModel_->rowCount()).arg(selectedPaths_.size());
}

void BrowseController::retranslate() {
    if (showingSelectionStatus_) setStatusText(selectionStatusText());
    else if (currentDirectory_.isEmpty())
        setStatusText(QCoreApplication::translate("BrowseController", "Choose a folder for this pane"));
}

void BrowseController::rememberViewportScroll(qreal offset) {
    if (currentDirectory_.isEmpty() || offset <= 0) return;
    viewportScrollPositions_.insert(currentDirectory_, offset);
    sharedViewportScrollLru().touch(currentDirectory_, offset);
}

qreal BrowseController::consumeSavedViewportScroll() {
    // The pane composes asynchronously, so the settle signal can fire before its connections
    // exist, and the pane can also complete before the folder is restored. The offset is only
    // consumed once both sides are ready, which keeps the restore independent of that race.
    if (!startupScrollRestorePending_ || currentDirectory_ != startupScrollRestoreDirectory_) {
        return -1;
    }
    const qreal offset = sharedViewportScrollLru().lookupAndTouch(currentDirectory_);
    if (offset <= 0) return -1;
    viewportScrollPositions_.insert(currentDirectory_, offset);
    startupScrollRestorePending_ = false;
    diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
        QStringLiteral("directory.scroll_restored"),
        {{"offset", offset}, {"elapsedMs", diagnostics::startupElapsedMs()}}, true);
    return offset;
}

void BrowseController::persistViewportScrollPositions() {
    sharedViewportScrollLru().persist();
}

void BrowseController::setScanning(bool scanning) {
    if (scanning_ == scanning)
        return;
    scanning_ = scanning;
    emit scanningChanged();
}

void BrowseController::setStatusText(const QString& text) {
    showingSelectionStatus_ = text == selectionStatusText();
    if (statusText_ == text) {
        return;
    }
    statusText_ = text;
    emit statusTextChanged();
}

void BrowseController::scheduleDerivedSignals(bool subfolders, bool formatFilters) {
    pendingSubfoldersSignal_ = pendingSubfoldersSignal_ || subfolders;
    pendingFormatFiltersSignal_ = pendingFormatFiltersSignal_ || formatFilters;
    if (!derivedSignalsTimer_->isActive()) {
        derivedSignalsTimer_->start();
    }
}

void BrowseController::probeSingleSelectionAsync(const QString& path) {
    const quint64 generation = ++selectedProbeGeneration_;
    if (path.isEmpty() || !ImageTransformer::supportsEditing(path)) {
        selectedProbePath_.clear();
        selectedProbeCanRestore_ = false;
        selectedProbeSize_ = {};
        return;
    }
    const bool needSize = !(galleryPath_ == path && galleryImageSize_.isValid()) &&
                          !thumbnailModel_->dimensionsForPath(path).isValid();
    const auto rawParam = loader_->rawParameters(path);
    const QPointer<BrowseController> self(this);
    struct SelectionProbeResult {
        bool canRestore = false;
        QSize imageSize;
    };
    runDirectoryAccessTask(
        this,
        [path, needSize, rawParam]() -> SelectionProbeResult {
            SelectionProbeResult out;
            out.canRestore = ImageTransformer::canRestore(path);
            if (needSize) {
                if (RawImageDecoder::isRockchipRaw(path)) {
                    const auto raw = RawImageDecoder::rockchipParameters(path);
                    if (raw) out.imageSize = raw->size;
                } else if (RawPresetStore::isHeaderlessImage(path)) {
                    auto raw = rawParam;
                    if (!raw) raw = RawPresetStore::resolveForFile(QFileInfo(path));
                    if (raw) out.imageSize = raw->size;
                } else {
                    out.imageSize = QImageReader(path).size();
                }
            }
            return out;
        },
        [self, path, generation](const SelectionProbeResult& result) {
            if (!self || self->selectedProbeGeneration_ != generation) return;
            if (self->selectedPaths_.size() != 1 || self->selectedPaths_.constFirst() != path) return;
            const bool changed = (self->selectedProbePath_ != path) ||
                                 (self->selectedProbeCanRestore_ != result.canRestore) ||
                                 (result.imageSize.isValid() && self->selectedProbeSize_ != result.imageSize);
            self->selectedProbePath_ = path;
            self->selectedProbeCanRestore_ = result.canRestore;
            if (result.imageSize.isValid()) self->selectedProbeSize_ = result.imageSize;
            if (changed) emit self->selectionChanged();
        });
}

void BrowseController::updateSelection(const QStringList& paths) {
    QStringList normalized;
    normalized.reserve(paths.size());
    QSet<QString> seen;
    seen.reserve(paths.size());
    for (const QString& path : paths) {
        if (!path.isEmpty() && !seen.contains(path)) {
            seen.insert(path);
            normalized.append(path);
        }
    }
    if (selectedPaths_ == normalized) {
        return;
    }
    selectedPaths_ = normalized;
    thumbnailModel_->setSelectedPaths(selectedPaths_);
    if (selectedPaths_.size() == 1) {
        const QString& single = selectedPaths_.constFirst();
        if (selectedProbePath_ != single) {
            selectedProbePath_.clear();
            selectedProbeCanRestore_ = false;
            selectedProbeSize_ = {};
            const int row = thumbnailModel_->rowForPath(single);
            if (row < 0 || !thumbnailModel_->recordAt(row).isDirectory) {
                probeSingleSelectionAsync(single);
            }
        }
    } else {
        ++selectedProbeGeneration_;
        selectedProbePath_.clear();
        selectedProbeCanRestore_ = false;
        selectedProbeSize_ = {};
    }
    emit selectionChanged();
    setStatusText(selectionStatusText());
}

void BrowseController::setWorkspaceSelectionOrder(const QStringList& paths) {
    thumbnailModel_->setSelectedPaths(paths);
}

void BrowseController::setSharedRecentFolders(const QStringList& paths) {
    if (recentFolders_ == paths) return;
    recentFolders_ = paths;
    emit recentFoldersChanged();
}

void BrowseController::setSharedRecentLocations(const QStringList& paths) {
    if (recentLocations_ == paths) return;
    recentLocations_ = paths;
    // The originating navigation/clear already persisted this shared state.
    // Receiving panes must not synchronously rewrite the same settings file.
    emit recentLocationsChanged();
}

QString BrowseController::organize(const QStringList& paths, const QString& directory, bool move,
                                   const QString& newFolder) {
    if (paths.isEmpty() || !QDir::isAbsolutePath(directory) || !QFileInfo(directory).isDir())
        return tr("Choose a folder first.");
    if (transferCancel_ || resumeTransfer_ || conflictsWithTransform(paths + QStringList{directory}))
        return transformInProgress();
    QString target = QDir::cleanPath(directory);
    QDateTime created;
    if (!newFolder.isEmpty()) {
        const auto error = makeDirectory(target, newFolder);
        if (!error.isEmpty()) return error;
        target = QDir(target).filePath(newFolder.trimmed());
        created = QFileInfo(target).birthTime();
        if (!created.isValid()) created = QDateTime::currentDateTime();
    }
    runTransfer(paths, move, target, false, newFolder.isEmpty() ? ConflictPolicy::Ask : ConflictPolicy::KeepBoth, created);
    return {};
}

void BrowseController::resolveTransfer(const QString& choice) {
    if (resumeTransfer_) {
        auto resume = std::exchange(resumeTransfer_, {});
        transfersInProgress.remove(std::exchange(waitingTransfer_, 0));
        if (choice == "keep") resume(ConflictPolicy::KeepBoth);
        else if (choice == "skip") resume(ConflictPolicy::Skip);
        else if (choice == "replace") resume(ConflictPolicy::Replace);
        else {
            transferState_.clear();
            emit transferStateChanged();
            notifyTransformAvailability();
            setStatusText(tr("Transfer cancelled."));
        }
    } else if (transferCancel_ && choice == "cancel") {
        transferCancel_->store(true);
        transferState_["cancelling"] = true;
        emit transferStateChanged();
    }
}

void BrowseController::transferPaths(const QStringList& paths, bool move,
                                     const QString& targetDirectory, bool fromClipboard) {
    const QString target = targetDirectory.isEmpty() ? currentDirectory_
                                                      : QFileInfo(targetDirectory).absoluteFilePath();
    if (paths.isEmpty() || target.isEmpty() || !QFileInfo(target).isDir()) return;
    runTransfer(paths, move, target, fromClipboard, ConflictPolicy::Ask);
}

static UndoItem transferUndo(const FileTransferPaths& entry, bool move, const QVector<TrashedFile>& replaced) {
    const auto& [source, destination] = entry;
    const bool directory = QFileInfo(destination).isDir();
    const bool verifyChildren = directory && !move;
    auto reverse = [entry, move, backup = replaced, verifyChildren,
                    snapshot = captureFileUndoState(destination, verifyChildren),
                    copy = QVector<TrashedFile>{}, previous = FileUndoState{}, redo = false]() mutable {
        const auto& [from, to] = entry;
        const QString current = redo ? from : to;
        const QString next = redo ? to : from;
        const auto changed = [] {
            return QCoreApplication::translate("FileOperations", "The moved item has changed or is no longer available.");
        };
        if ((move || !redo) && (!snapshot || captureFileUndoState(current, verifyChildren) != snapshot))
            return changed();
        auto save = [](const QString& path, QVector<TrashedFile>& saved) {
            QStringList errors;
            auto trashed = trashItem(path, errors);
            if (errors.isEmpty() && !trashed.isEmpty()) saved = std::move(trashed);
            else {
                if (!trashed.isEmpty()) errors.append(restoreTrashedItem(trashed));
                if (errors.isEmpty()) errors.append(QCoreApplication::translate("FileOperations", "Could not move %1 to Trash.").arg(path));
            }
            return errors.join('\n');
        };
        if (redo && !backup.isEmpty()) {
            if (!previous || captureFileUndoState(to, true) != previous) return changed();
            const auto error = save(to, backup);
            if (!error.isEmpty()) return error;
        }
        QString error = move ? FileTransferOperation::moveExact(current, next)
                             : redo ? restoreTrashedItem(copy) : save(to, copy);
        if (!error.isEmpty()) {
            if (redo && !backup.isEmpty()) error += " " + restoreTrashedItem(backup);
            return error;
        }
        if (!redo && !backup.isEmpty()) {
            error = restoreTrashedItem(backup);
            if (!error.isEmpty()) {
                error += " " + (move ? FileTransferOperation::moveExact(from, to) : restoreTrashedItem(copy));
                return error;
            }
            previous = captureFileUndoState(to, true);
        }
        if (move || redo) snapshot = captureFileUndoState(move ? next : to, verifyChildren);
        redo = !redo;
        return QString{};
    };
    return {destination, move ? source : QString{}, std::move(reverse), {}, {}, directory};
}

void BrowseController::runTransfer(const QStringList& paths, bool move, const QString& target,
                                   bool fromClipboard, ConflictPolicy policy, const QDateTime& created) {
    QStringList affectedPaths = paths;
    affectedPaths.append(target);
    if (transferCancel_ || resumeTransfer_ || conflictsWithTransform(affectedPaths)) {
        if (!transferCancel_ && !resumeTransfer_ && !transferState_.isEmpty()) {
            transferState_.clear();
            emit transferStateChanged();
            notifyTransformAvailability();
        }
        setStatusText(transformInProgress());
        return;
    }
    const auto guard = dispatchGuard_;
    const quint64 transfer = ++transferSerial;
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    transferCancel_ = cancel;
    transfersInProgress.insert(transfer, std::move(affectedPaths));
    transferState_ = {{"total", paths.size()}, {"done", 0}, {"move", move}, {"target", target}};
    emit transferStateChanged();
    notifyTransformAvailability();
    transferPool_.start([guard, paths, target, move, fromClipboard, transfer, cancel, policy, created] {
        QElapsedTimer throttle;
        throttle.start();
        UndoItems items;
        TransferOptions options{policy, cancel.get(), [&](int index, const QString& name) {
            if (index && throttle.elapsed() < 60) return;
            throttle.restart();
            const QMutexLocker lock(&guard->mutex);
            if (!guard->target) return;
            QMetaObject::invokeMethod(guard->target, [guard, cancel, index, name] {
                BrowseController* self = nullptr;
                {
                    const QMutexLocker invokeLock(&guard->mutex);
                    self = guard->target;
                }
                if (!self || self->transferCancel_ != cancel) return;
                self->transferState_["done"] = index;
                self->transferState_["name"] = name;
                emit self->transferStateChanged();
            }, Qt::QueuedConnection);
        }};
        options.completed = [&](const FileTransferPaths& entry, const QVector<TrashedFile>& replaced) {
            items.append(transferUndo(entry, move, replaced));
        };
        FileTransferResult result = FileTransferOperation::execute(
            paths, target, move ? FileTransferMode::Move : FileTransferMode::Copy, options);
        if (created.isValid()) {
            auto folder = newFolderUndo(target, created);
            if (!items.isEmpty() || !folder.reverse().isEmpty()) items.append(std::move(folder));
        }
        auto* app = QCoreApplication::instance();
        if (!app) return;
        QMetaObject::invokeMethod(app,
            [guard, paths, target, move, fromClipboard, transfer, cancel, result = std::move(result), items = std::move(items)]() mutable {
                BrowseController* self = nullptr;
                {
                    const QMutexLocker invokeLock(&guard->mutex);
                    self = guard->target;
                }
                if (self) {
                    self->transferCancel_.reset();
                    if (!result.conflict.isEmpty() && !cancel->load()) {
                        self->waitingTransfer_ = transfer;
                        const QPointer<BrowseController> safeSelf(self);
                        self->resumeTransfer_ = [safeSelf, paths, target, move, fromClipboard](ConflictPolicy choice) {
                            if (safeSelf) safeSelf->runTransfer(paths, move, target, fromClipboard, choice);
                        };
                        self->transferState_["conflict"] = result.conflict;
                        emit self->transferStateChanged();
                        return;
                    }
                }
                transfersInProgress.remove(transfer);
                if (!transformObservers.isEmpty()) recordUndoOperation(move ? UndoKind::Move : UndoKind::Copy, std::move(items));
                notifyTransformAvailability();
                if (!self) return;
                self->transferState_.clear();
                emit self->transferStateChanged();
                if (fromClipboard && move && !result.cancelled && !result.skipped && result.conflict.isEmpty() &&
                    result.errors.isEmpty() && FileClipboard::contents().paths == paths) FileClipboard::clear();
                QSet<QString> affected{target};
                if (!result.replaced.isEmpty()) {
                    const QStringList replacedKeys = result.replaced.keys();
                    self->loader_->invalidatePaths(replacedKeys);
                    for (const QString& replacedPath : replacedKeys)
                        FileCatalogBus::instance().publishEdited(replacedPath);
                }
                if (move) {
                    for (const auto& [source, destination] : result.completed) {
                        affected.insert(QFileInfo(source).absolutePath());
                        if (QFileInfo(destination).isDir()) emit self->folderRelocated(source, destination);
                        else {
                            emit self->fileMoved(source, destination);
                            FileCatalogBus::instance().publishMoved(source, destination);
                        }
                    }
                }
                if (self->currentDirectory_ == target && !result.destinationPaths.isEmpty())
                    self->updateSelection(result.destinationPaths);
                for (auto* pane : std::as_const(transformObservers))
                    if (affected.contains(pane->currentDirectory_)) pane->rescanCurrentDirectory();
                QString summary = (move ? tr("Moved %1 item(s)") : tr("Copied %1 item(s)")).arg(result.completed.size());
                if (result.skipped) summary += tr(" · Skipped %1").arg(result.skipped);
                if (result.cancelled || !result.conflict.isEmpty()) summary += tr(" · Cancelled");
                if (!result.errors.isEmpty()) summary += tr(" · %1 error(s) · %2").arg(result.errors.size()).arg(result.errors.first());
                self->setStatusText(summary);
                emit self->transferFinished(summary, !result.errors.isEmpty());
            }, Qt::QueuedConnection);
    });
}

bool BrowseController::hasPendingFileOperations() {
    return !imageOperationPaths.isEmpty() || !transfersInProgress.isEmpty();
}

QStringList BrowseController::selectedImagePaths() const {
    QStringList result;
    result.reserve(selectedPaths_.size());
    for (const QString& path : selectedPaths_) {
        const int row = thumbnailModel_->rowForPath(path);
        if (row >= 0) {
            if (!thumbnailModel_->recordAt(row).isDirectory) result.append(path);
        } else if (DirectoryScanner::isSupportedImageFile(path)) {
            result.append(path);
        }
    }
    return result;
}

QStringList BrowseController::allImagePaths() const {
    QStringList result;
    const int count = filterModel_->rowCount();
    result.reserve(count);
    for (int row = 0; row < count; ++row) {
        const int srcRow = filterModel_->mapToSource(filterModel_->index(row, 0)).row();
        if (srcRow >= 0 && !thumbnailModel_->recordAt(srcRow).isDirectory) {
            result.append(thumbnailModel_->pathAt(srcRow));
        }
    }
    return result;
}
} // namespace mvpview
