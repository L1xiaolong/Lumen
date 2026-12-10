#include "diagnostics/diagnostics.h"
#include "qml/browse_controller.h"
#include "qml/folder_tree_branch_model.h"

#include "core/comparison_pixel_probe.h"
#include "core/format_utils.h"
#include "core/raw_plane_access.h"
#include "io/directory_scanner.h"
#include "io/drop_copy_operation.h"
#include "io/file_undo_operations.h"
#include "io/image_edit_snapshot.h"
#include "io/image_exporter.h"
#include "io/image_loader.h"
#include "io/image_transformer.h"
#include "io/raw_preset_store.h"
#include "io/single_file_rename.h"
#include "io/supported_image_formats.h"
#include "platform/platform_services.h"
#include "platform/image_export_picker.h"
#include "browser/file_clipboard.h"
#include "browser/thumbnail_model.h"

#include <QCoreApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImageReader>
#include <QLocale>
#include <QPointer>
#include <QPromise>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <exception>
#include <new>
#include <thread>
#include <type_traits>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <winnetwk.h>
#elif defined(Q_OS_MACOS)
#include <cerrno>
#include <dirent.h>
#endif

namespace mvpview {
namespace {
// GUI-thread-only history and admission shared by all browser panes and views.
QSet<BrowseController*> transformObservers;
QStringList imageOperationPaths;
enum class UndoKind { ImageEdit, Rename, Move, Copy, NewFolder, Trash };
struct UndoItem {
    QString path;
    QString originalPath;
    std::function<QString()> reverse;
    std::optional<RawImageParameters> loadedRaw;
};
using UndoItems = QVector<UndoItem>;
struct UndoOperation {
    quint64 id;
    UndoKind kind;
    UndoItems items;
};
std::deque<UndoOperation> undoHistory;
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
}

void recordUndoOperation(UndoKind kind, UndoItems items) {
    if (items.isEmpty()) return;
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
        batch.append({path, path, [snapshot = std::move(snapshot)] { return snapshot->undo(); }, loadedRaw});
    }
    return error;
}

bool conflictsWithTransform(const QStringList& paths) {
    const auto contains = [](const QString& parent, const QString& child) {
        const QString relative = QDir(parent).relativeFilePath(child);
        return relative == QStringLiteral(".") || (!QDir::isAbsolutePath(relative) &&
            relative != QStringLiteral("..") && !relative.startsWith(QStringLiteral("../")));
    };
    const auto intersects = [&](const QStringList& operationPaths) {
        for (const auto& path : paths) {
            for (const auto& processingPath : operationPaths) {
                if (contains(path, processingPath) || contains(processingPath, path)) return true;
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

bool isWindowsRemotePath(const QString& path) {
    const QString root = windowsDriveRoot(path);
    if (root.startsWith(QStringLiteral("\\\\"))) return true;
    return !root.isEmpty()
        && GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16())) == DRIVE_REMOTE;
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
    // A pending permission dialog or offline volume can block indefinitely. The work owns
    // its data so the app can close without waiting for the filesystem.
    std::thread([work = std::move(work), promise = std::move(promise)]() mutable {
        promise.start();
        promise.addResult(work());
        promise.finish();
    }).detach();
}

struct InitialDirectoryResult {
    std::optional<QString> directory;
    std::optional<QVector<ImageFileRecord>> snapshot;
    qint64 snapshotLoadMs = 0;
};

std::shared_ptr<const NetworkFolderAccess> defaultNetworkFolderAccess() {
    auto access = std::make_shared<NetworkFolderAccess>();
    access->isRemote = [](const QString& path) {
#ifdef Q_OS_WIN
        return isWindowsRemotePath(path);
#else
        Q_UNUSED(path);
        return false;
#endif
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

BrowseController::BrowseController(std::shared_ptr<const IImageDecoder> decoder,
                                   const QString& initialDirectory, QObject* parent,
                                   std::shared_ptr<const NetworkFolderAccess> networkAccess)
    : QObject(parent), loader_(new ImageLoader(std::move(decoder), this)),
      fileSystemModel_(new QFileSystemModel(this)), networkAccess_(std::move(networkAccess)) {
    initialize(initialDirectory, false);
}

BrowseController::BrowseController(ImageLoader* sharedLoader,
                                   QFileSystemModel* sharedFileSystemModel,
                                   const QString& initialDirectory, bool startEmpty,
                                   QObject* parent)
    : QObject(parent), loader_(sharedLoader), fileSystemModel_(sharedFileSystemModel) {
    Q_ASSERT(loader_);
    Q_ASSERT(fileSystemModel_);
    initialize(initialDirectory, startEmpty);
}

void BrowseController::initialize(const QString& initialDirectory, bool startEmpty) {
    if (!networkAccess_) networkAccess_ = defaultNetworkFolderAccess();
    networkDirectoryTimer_ = new QTimer(this);
    networkDirectoryTimer_->setObjectName(QStringLiteral("networkDirectoryTimer"));
    networkDirectoryTimer_->setSingleShot(true);
    networkDirectoryTimer_->setTimerType(Qt::PreciseTimer);
    networkDirectoryTimer_->setInterval(10000);
    connect(networkDirectoryTimer_, &QTimer::timeout, this, [this] { failNetworkDirectory(true); });
    transformObservers.insert(this);
    transformPool_.setMaxThreadCount(1);
    transformPool_.setExpiryTimeout(10'000);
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
        else if (loader_->canAutomaticallyLoadFull({galleryFrame_})) requestGalleryFull();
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
        filterModel_->setFilterFixedString(filterText_);
    });
    refreshTimer_ = new QTimer(this);
    refreshDeadlineTimer_ = new QTimer(this);
    filterModel_->setSourceModel(thumbnailModel_);
    filterModel_->setDirectoriesHidden(displayMode_ != 1);
    connect(thumbnailModel_, &QAbstractItemModel::modelReset, this, [this] {
        emit currentSubfoldersChanged();
        emit availableFormatFiltersChanged();
    });
    connect(thumbnailModel_, &QAbstractItemModel::rowsInserted, this, [this] {
        emit currentSubfoldersChanged();
        emit availableFormatFiltersChanged();
    });
    connect(thumbnailModel_, &QAbstractItemModel::rowsRemoved, this, [this] {
        emit currentSubfoldersChanged();
        emit availableFormatFiltersChanged();
    });
    connect(thumbnailModel_, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                if (roles.isEmpty() || roles.contains(ThumbnailModel::PanoramaCandidateRole) ||
                    roles.contains(ThumbnailModel::TypeRole)) {
                    emit availableFormatFiltersChanged();
                }
            });
    if (!fileSystemModel_->property("_mvpviewNavigationConfigured").toBool()) {
        fileSystemModel_->setProperty("_mvpviewNavigationConfigured", true);
        // The system navigation pane represents folders only, matching Explorer and Finder.
        // Image filtering belongs to ThumbnailModel; putting files into the navigation model both
        // diverges from native sidebars and needlessly expands large directory trees.
        // FolderNavigator draws its own directory/drive artwork. Asking the native icon provider
        // for custom folder icons is wasted work and can stall drive discovery on Windows when
        // removable or network-backed locations are present.
        fileSystemModel_->setOption(QFileSystemModel::DontUseCustomDirectoryIcons, true);
        // The scanner updates the gallery, not this model. Keep navigation watchers enabled so
        // loaded branches reflect folder creation, deletion and renaming as well.
        fileSystemModel_->setFilter(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Drives);
#ifdef Q_OS_WIN
        // Never ask QFileSystemModel to enumerate the Windows "Computer" root: doing so probes
        // every mapped drive, and an offline server can keep the gatherer busy for minutes. Drive
        // entries are supplied separately from GetLogicalDrives(); this model starts locally.
        fileSystemModel_->setRootPath(windowsSystemDriveRoot());
#else
        // On macOS/Linux, hide the synthetic "/" row and expose its native children directly.
        fileSystemModel_->setRootPath(QDir::rootPath());
#endif
    }

#ifdef Q_OS_WIN
    refreshNativeDrivePlaces();
    auto* driveTimer = new QTimer(this);
    driveTimer->setInterval(2000);
    connect(driveTimer, &QTimer::timeout, this, &BrowseController::refreshNativeDrivePlaces);
    driveTimer->start();
#endif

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
    const QVariantMap savedScrollPositions =
        settings.value(QStringLiteral("browser/scrollPositions")).toMap();
    for (auto it = savedScrollPositions.constBegin(); it != savedScrollPositions.constEnd(); ++it) {
        const qreal offset = it.value().toReal();
        if (offset > 0) viewportScrollPositions_.insert(it.key(), offset);
    }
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

                if (!pendingActivationPath_.isEmpty()) {
                    const QString pending = pendingActivationPath_;
                    pendingActivationPath_.clear();
                    if (QFileInfo(pending).absolutePath() == currentDirectory_) {
                        updateSelection({pending});
                        openSelected();
                    }
                }

                rememberRecentImageFolder(files);
            });
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(250);
    refreshDeadlineTimer_->setSingleShot(true);
    refreshDeadlineTimer_->setInterval(1'000);
    connect(directoryWatcher_, &QFileSystemWatcher::directoryChanged, this, [this] {
        refreshTimer_->start();
        if (!refreshDeadlineTimer_->isActive()) refreshDeadlineTimer_->start();
    });
    connect(directoryWatcher_, &QFileSystemWatcher::fileChanged, this, [this] {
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
    transformObservers.remove(this);
    // Let an atomic file operation finish before destroying its completion target.
    transformPool_.waitForDone();
    if (transformBusy_) {
        imageOperationPaths.clear();
        notifyTransformAvailability();
    }
    if (transformObservers.isEmpty()) undoHistory.clear();
}

QAbstractItemModel* BrowseController::thumbnails() const { return filterModel_; }

QAbstractItemModel* BrowseController::folderTree() { return fileSystemModel_; }

QModelIndex BrowseController::folderRootIndex() const {
#ifdef Q_OS_WIN
    const QString path = currentDirectory_.isEmpty() ? fileSystemModel_->rootPath()
                                                     : windowsDriveRoot(currentDirectory_);
    return path.isEmpty() ? QModelIndex{} : fileSystemModel_->index(path);
#else
    return fileSystemModel_->index(QDir::rootPath());
#endif
}

QModelIndex BrowseController::currentFolderTreeIndex() const {
    return currentDirectory_.isEmpty() ? QModelIndex{} : fileSystemModel_->index(currentDirectory_);
}

QModelIndex BrowseController::folderTreeIndex(const QString& path, const QString& branchPath) const {
    const QModelIndex index = path.isEmpty() ? QModelIndex{}
                                           : fileSystemModel_->index(QDir::cleanPath(path));
    if (branchPath.isEmpty()) return index;
    const auto* branch = folderTreeBranches_.value(branchPath);
    return branch ? branch->indexForSource(index) : QModelIndex{};
}

QAbstractItemModel* BrowseController::folderTreeBranch(const QString& path) {
    const QString clean = QDir::cleanPath(path);
    auto*& branch = folderTreeBranches_[clean];
    const QModelIndex rootIdx = folderTreeIndex(clean);
    if (!branch) branch = new FolderTreeBranchModel(fileSystemModel_, rootIdx, this);
    else if (!branch->hasValidRoot()) branch->setRootIndex(rootIdx);
    if (rootIdx.isValid()) loadFolderTreeChildren(clean);
    return branch;
}

void BrowseController::loadFolderTreeChildren(const QString& path) {
    if (path.trimmed().isEmpty()) return;
    // setRootPath() controls which directory the QFileSystemModel watches and initially
    // populates. Changing it here used to move that anchor away from the Windows drive root, so
    // restoring E:\\some-folder could leave only that cached branch available to the view.
    // The delegate already represents a model node; fetch that node's children without changing
    // the model root.
    const QModelIndex directoryIndex = fileSystemModel_->index(QDir::cleanPath(path));
    if (!directoryIndex.isValid()) return;
    if (fileSystemModel_->canFetchMore(directoryIndex)) {
        fileSystemModel_->fetchMore(directoryIndex);
    }
}

bool BrowseController::isNetworkPath(const QString& path) const {
    return networkAccess_->isRemote(path);
}

QString BrowseController::currentFolderName() const {
    const QString name = QFileInfo(currentDirectory_).fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(currentDirectory_) : name;
}

QList<QUrl> BrowseController::selectedFileUrls() const {
    QList<QUrl> urls;
    urls.reserve(selectedPaths_.size());
    for (const QString& path : selectedPaths_) {
        urls.append(QUrl::fromLocalFile(path));
    }
    return urls;
}

QString BrowseController::selectedUriList() const {
    QStringList encoded;
    encoded.reserve(selectedPaths_.size());
    for (const QString& path : selectedPaths_) {
        encoded.append(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    }
    return encoded.join(QStringLiteral("\r\n"));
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
    const QString suffix = QFileInfo(selectedPaths_.first()).suffix().toLower();
    return suffix == QStringLiteral("raw") || suffix == QStringLiteral("yuv");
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
    return paths.size() == 1 && ImageTransformer::supportsEditing(paths.first()) &&
           ImageTransformer::canRestore(paths.first());
}

bool BrowseController::canUndoOperation() const {
    return !hasPendingFileOperations() && !undoHistory.empty();
}

QSize BrowseController::selectedImageSize() const {
    if (!imageOperationPaths.isEmpty()) return {};
    const auto paths = selectedImagePaths();
    if (paths.size() != 1 || !ImageTransformer::supportsEditing(paths.first())) return {};
    const QString& path = paths.first();
    if (galleryPath_ == path && galleryImageSize_.isValid()) return galleryImageSize_;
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
    pendingActivationPath_.clear();
    currentDirectory_.clear();
    navigationHistory_.clear();
    navigationHistoryIndex_ = -1;
    confirmedHistoryIndex_ = -1;
    if (!filterText_.isEmpty()) {
        filterTimer_->stop();
        filterText_.clear();
        filterModel_->setFilterFixedString({});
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

QVariantList BrowseController::childFolders(const QString& path) const {
    QVariantList folders;
    if (path.trimmed().isEmpty()) return folders;
    const QDir dir(path);
    if (!dir.exists()) return folders;
    const QFileInfoList entries = dir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    const int limit = qMin(entries.size(), qsizetype(200));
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
    static const QSet<QString> rawTypes = {
        QStringLiteral("RAW"), QStringLiteral("DNG"), QStringLiteral("CR2"), QStringLiteral("CR3"),
        QStringLiteral("NEF"), QStringLiteral("NRW"), QStringLiteral("ARW"), QStringLiteral("SR2"),
        QStringLiteral("SRF"), QStringLiteral("RAF"), QStringLiteral("ORF"), QStringLiteral("ORW"),
        QStringLiteral("RW2"), QStringLiteral("PEF"), QStringLiteral("IIQ"), QStringLiteral("3FR"),
        QStringLiteral("ERF"), QStringLiteral("MEF"), QStringLiteral("MOS"), QStringLiteral("MRW"),
        QStringLiteral("X3F")
    };
    int totalImages = 0;
    int stdCount = 0;
    int rawCount = 0;
    int yuvCount = 0;
    int hdrCount = 0;
    int panoCount = 0;
    const int rowCount = thumbnailModel_->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        const QModelIndex idx = thumbnailModel_->index(row, 0);
        if (idx.data(ThumbnailModel::DirectoryRole).toBool()) continue;
        ++totalImages;
        const QString type = idx.data(ThumbnailModel::TypeRole).toString().toUpper();
        if (rawTypes.contains(type)) {
            ++rawCount;
        } else if (type == QStringLiteral("YUV")) {
            ++yuvCount;
        } else if (type == QStringLiteral("EXR") || type == QStringLiteral("JXL") ||
                   type == QStringLiteral("HDR")) {
            ++hdrCount;
        } else {
            ++stdCount;
        }
        if (idx.data(ThumbnailModel::PanoramaCandidateRole).toBool()) ++panoCount;
    }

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
    int count = 0;
    for (const auto& file : thumbnailModel_->files()) {
        if (!file.isDirectory) ++count;
    }
    return count;
}

QVariantList BrowseController::currentSubfolders() const {
    QVariantList result;
    for (const auto& file : thumbnailModel_->files()) {
        if (!file.isDirectory) continue;
        result.append(QVariantMap{
            {QStringLiteral("name"), file.fileName},
            {QStringLiteral("path"), file.path}
        });
    }
    return result;
}

QString BrowseController::parentDirectory() const {
    if (currentDirectory_.isEmpty()) return {};
    QDir dir(currentDirectory_);
    if (!dir.cdUp()) return {};
    return QDir::cleanPath(dir.absolutePath());
}

QVariantList BrowseController::siblingFolders() const {
    const QString parent = parentDirectory();
    if (parent.isEmpty()) return {};
    return childFolders(parent);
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

QVariantList BrowseController::nativeSidebarPlaces() const {
    QVariantList places;
    QSet<QString> seenPaths;
    const auto appendPlace = [this, &places, &seenPaths](const QString& label, const QString& path,
                                                   const QString& kind) {
        if (path.isEmpty()) return;
        const QString cleanPath = QDir::cleanPath(path);
#ifdef Q_OS_WIN
        const QString key = cleanPath.toLower();
#else
        const QString key = cleanPath;
#endif
        if (seenPaths.contains(key)) return;
        seenPaths.insert(key);
        QVariantMap place{{QStringLiteral("label"), label},
                          {QStringLiteral("path"), cleanPath},
                          {QStringLiteral("kind"), kind}};
        place.insert(QStringLiteral("remote"), isNetworkPath(cleanPath));
#ifdef Q_OS_WIN
        place.insert(QStringLiteral("icon"),
                     QStringLiteral("image://system-folder/%1")
                         .arg(QString::fromLatin1(QUrl::toPercentEncoding(cleanPath))));
#endif
        places.append(std::move(place));
    };

#ifdef Q_OS_MACOS
    const QString homeLabel = QFileInfo(QDir::homePath()).fileName();
    appendPlace(homeLabel.isEmpty() ? QStringLiteral("Home") : homeLabel, QDir::homePath(),
                QStringLiteral("home"));
#else
    appendPlace(QStringLiteral("Home"), QDir::homePath(), QStringLiteral("home"));
#endif
    appendPlace(QStringLiteral("Desktop"),
                QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
                QStringLiteral("desktop"));
    appendPlace(QStringLiteral("Documents"),
                QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                QStringLiteral("documents"));
    appendPlace(QStringLiteral("Downloads"),
                QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
                QStringLiteral("downloads"));
    appendPlace(QStringLiteral("Pictures"),
                QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                QStringLiteral("pictures"));
    return places;
}

QVariantList BrowseController::nativeDrivePlaces() const {
    QVariantList drives = nativeDrivePlaces_;
#ifdef Q_OS_WIN
    // UNC shares have no drive letter, but still need a parent row for their folder tree.
    const QString root = QDir::fromNativeSeparators(windowsDriveRoot(currentDirectory_));
    if (root.startsWith(QStringLiteral("//"))) {
        drives.append(QVariantMap{{QStringLiteral("label"), root.chopped(1)},
                                  {QStringLiteral("path"), root},
                                  {QStringLiteral("kind"), QStringLiteral("drive")},
                                  {QStringLiteral("remote"), true}});
    }
#endif
    return drives;
}

void BrowseController::refreshNativeDrivePlaces() {
    QVariantList drives;
#ifdef Q_OS_WIN
    const DWORD mask = GetLogicalDrives();
    if (mask == 0) return;
    for (int index = 0; index < 26; ++index) {
        if ((mask & (DWORD{1} << index)) == 0) continue;
        const QChar letter = QChar::fromLatin1(static_cast<char>('A' + index));
        const QString path = QStringLiteral("%1:/").arg(letter);
        const QString nativeRoot = QDir::toNativeSeparators(path);
        const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(nativeRoot.utf16()));
        QString label = type == DRIVE_REMOTE ? tr("Network drive (%1:)").arg(letter)
                                             : tr("Local disk (%1:)").arg(letter);
        for (const QVariant& previous : std::as_const(nativeDrivePlaces_)) {
            const auto place = previous.toMap();
            if (place.value(QStringLiteral("path")) == path &&
                place.value(QStringLiteral("remote")).toBool() == (type == DRIVE_REMOTE))
                label = place.value(QStringLiteral("label")).toString();
        }
        drives.append(QVariantMap{{QStringLiteral("label"), label},
                                  {QStringLiteral("path"), path},
                                  {QStringLiteral("kind"), QStringLiteral("drive")},
                                  {QStringLiteral("remote"), type == DRIVE_REMOTE}});
    }
#endif
    if (drives != nativeDrivePlaces_) {
        nativeDrivePlaces_ = drives;
        emit nativeDrivePlacesChanged();
    }
#ifdef Q_OS_WIN
    if (nativeDriveRefreshPending_) return;
    nativeDriveRefreshPending_ = true;
    const QPointer<BrowseController> self(this);
    std::thread([self, drives = std::move(drives)]() mutable {
        SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, nullptr);
        for (QVariant& value : drives) {
            auto place = value.toMap();
            const QString path = place.value(QStringLiteral("path")).toString();
            const QString native = QDir::toNativeSeparators(path);
            QString name;
            if (place.value(QStringLiteral("remote")).toBool()) {
                wchar_t target[32768]{};
                DWORD size = 32768;
                const QString letter = path.left(2);
                if (WNetGetConnectionW(reinterpret_cast<LPCWSTR>(letter.utf16()), target, &size) == NO_ERROR)
                    name = QString::fromWCharArray(target);
            } else {
                const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(native.utf16()));
                wchar_t volume[MAX_PATH + 1]{};
                if ((type == DRIVE_FIXED || type == DRIVE_REMOVABLE) &&
                    GetVolumeInformationW(reinterpret_cast<LPCWSTR>(native.utf16()), volume,
                                          MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0))
                    name = QString::fromWCharArray(volume);
            }
            if (!name.isEmpty()) place[QStringLiteral("label")] =
                QStringLiteral("%1 (%2)").arg(name, path.left(2));
            value = place;
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, drives] {
            if (!self) return;
            self->nativeDriveRefreshPending_ = false;
            bool changed = false;
            for (QVariant& value : self->nativeDrivePlaces_) {
                auto place = value.toMap();
                for (const QVariant& result : drives) {
                    const auto named = result.toMap();
                    if (place.value(QStringLiteral("path")) == named.value(QStringLiteral("path")) &&
                        place.value(QStringLiteral("remote")) == named.value(QStringLiteral("remote")) &&
                        place.value(QStringLiteral("label")) != named.value(QStringLiteral("label"))) {
                        place[QStringLiteral("label")] = named.value(QStringLiteral("label"));
                        value = place;
                        changed = true;
                    }
                }
            }
            if (changed) emit self->nativeDrivePlacesChanged();
        }, Qt::QueuedConnection);
    }).detach();
#endif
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
    const auto& files = thumbnailModel_->files();
    const auto entry = std::find_if(files.cbegin(), files.cend(),
                                   [&path](const auto& file) { return file.path == path; });
    const bool directory = entry != files.cend() ? entry->isDirectory
        : networkAccess_->isRemote(path) ? !hasSupportedImageSuffix(path) : QFileInfo(path).isDir();
    if (directory) {
        openDirectoryInternal(path, true);
        return;
    }
    updateSelection({path});
    openSelected();
}

void BrowseController::activateTreeItem(const QString& path) {
    if (path.isEmpty()) return;
    if (networkAccess_->isRemote(path) ? !hasSupportedImageSuffix(path) : QFileInfo(path).isDir()) {
        openDirectoryInternal(path, true);
        return;
    }
    // If the file's parent directory differs from the current directory,
    // navigate there first, then the scan-finished handler will activate the file.
    const QString parentDir = QFileInfo(path).absolutePath();
    if (parentDir != currentDirectory_) {
        pendingActivationPath_ = path;
        openDirectoryInternal(parentDir, true);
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
        int anchorRow = -1;
        int targetRow = -1;
        for (int row = 0; row < filterModel_->rowCount(); ++row) {
            const QString candidate =
                filterModel_->index(row, 0).data(ThumbnailModel::PathRole).toString();
            if (candidate == selectionAnchorPath_) {
                anchorRow = row;
            }
            if (candidate == path) {
                targetRow = row;
            }
        }
        if (anchorRow >= 0 && targetRow >= 0) {
            selection.clear();
            const int first = std::min(anchorRow, targetRow);
            const int last = std::max(anchorRow, targetRow);
            for (int row = first; row <= last; ++row) {
                selection.append(
                    filterModel_->index(row, 0).data(ThumbnailModel::PathRole).toString());
            }
        } else {
            selection = {path};
            selectionAnchorPath_ = path;
        }
    } else if (toggle) {
        if (selection.contains(path)) {
            selection.removeAll(path);
        } else {
            selection.append(path);
        }
        selectionAnchorPath_ = path;
    } else if (extend) {
        if (!selection.contains(path)) {
            selection.append(path);
        }
        selectionAnchorPath_ = path;
    } else {
        selection = {path};
        selectionAnchorPath_ = path;
    }
    updateSelection(selection);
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
    for (const auto& entry : entries) {
        const auto value = entry.toMap();
        const auto path = value.value(QStringLiteral("path")).toString();
        if (!path.isEmpty()) priorities.insert(path, value.value(QStringLiteral("priority")).toInt());
    }
    loader_->updateViewport(owner, priorities, fast);
}

void BrowseController::setFilterText(const QString& text) {
    const QString normalized = text.trimmed();
    if (filterText_ == normalized) {
        return;
    }
    filterText_ = normalized;
    filterTimer_->start();
    emit filterTextChanged();
    setStatusText(selectionStatusText());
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

void BrowseController::setDirectoriesHidden(bool hidden) {
    filterModel_->setDirectoriesHidden(hidden);
}

void BrowseController::setDisplayMode(int mode) {
    const int bounded = std::clamp(mode, 0, 2);
    if (displayMode_ == bounded) {
        return;
    }
    displayMode_ = bounded;
    filterModel_->setDirectoriesHidden(bounded != 1);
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
    emit sortModeChanged();
}

QString BrowseController::createFolder(const QString& requestedName) {
    const QString name = requestedName.trimmed();
    if (name.isEmpty()) {
        return QCoreApplication::translate("FileOperations", "Enter a folder name.");
    }
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        name == QStringLiteral(".") || name == QStringLiteral("..")) {
        return QCoreApplication::translate("FileOperations", "The folder name contains unsupported characters. Use another name and try again.");
    }
    const QString path = QDir(currentDirectory_).filePath(name);
    if (conflictsWithTransform({path})) return transformInProgress();
    if (QFileInfo::exists(path)) {
        return QCoreApplication::translate("FileOperations", "An item named “%1” already exists. Use another name.").arg(name);
    }
    if (!QDir().mkdir(path)) {
        return QCoreApplication::translate("FileOperations", "Could not create the folder. Choose another location or name and try again.");
    }
    recordUndoOperation(UndoKind::NewFolder, {{path, {}, [path, created = QFileInfo(path).birthTime()] {
        const QFileInfo folder(path);
        if (folder.isDir() && !folder.isSymLink() && (!created.isValid() || folder.birthTime() == created) &&
            QDir().rmdir(path)) return QString{};
        return QCoreApplication::translate("FileOperations", "The new folder has changed, is not empty, or is unavailable.");
    }, {}}});
    rescanCurrentDirectory();
    updateSelection({path});
    return {};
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
    paths.reserve(filterModel_->rowCount());
    for (int row = 0; row < filterModel_->rowCount(); ++row) {
        paths.append(filterModel_->index(row, 0).data(ThumbnailModel::PathRole).toString());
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
    requestTransferPaths(clipboard.paths, move || clipboard.cut);
}

void BrowseController::pasteItemsInto(const QString& directory) {
    const FileClipboardContents clipboard = FileClipboard::contents();
    if (clipboard.paths.isEmpty()) {
        setStatusText(QCoreApplication::translate("BrowseController", "The clipboard does not contain files"));
        return;
    }
    requestTransferPaths(clipboard.paths, clipboard.cut, directory);
}

void BrowseController::copyDroppedUrls(const QList<QUrl>& urls) {
    copyDroppedUrlsInto(urls, currentDirectory_);
}

void BrowseController::copyDroppedUrlsInto(const QList<QUrl>& urls, const QString& directory) {
    QStringList paths;
    for (const QUrl& url : urls) {
        if (url.isLocalFile()) {
            paths.append(url.toLocalFile());
        }
    }
    requestTransferPaths(paths, false, directory);
}

void BrowseController::confirmPendingTransfer() {
    if (pendingTransferPaths_.isEmpty()) return;
    const QStringList paths = std::exchange(pendingTransferPaths_, {});
    const QString target = std::exchange(pendingTransferTarget_, {});
    const bool move = std::exchange(pendingTransferMove_, false);
    transferPaths(paths, move, target);
}

void BrowseController::cancelPendingTransfer() {
    pendingTransferPaths_.clear();
    pendingTransferTarget_.clear();
    pendingTransferMove_ = false;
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

void BrowseController::renameSelected() {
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
    const QFileInfo renamed(destination);
    recordUndoOperation(UndoKind::Rename, {{destination, source, [destination, source, folder = renamed.isDir(),
        created = renamed.birthTime(), digest = renamed.isFile() ? copiedItemDigest(destination) : std::nullopt] {
        if (!folder) return undoMove(destination, source, digest);
        const QFileInfo current(destination);
        if (!current.isDir() || (created.isValid() && current.birthTime() != created))
            return QCoreApplication::translate("FileOperations", "The moved item has changed or is no longer available.");
        return FileTransferOperation::moveExact(destination, source);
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
    const int trashed = trashFilesWithUndo(selectedPaths_, failures);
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
        items.append({trashed.first().trashEntry.filePath(), path, [trashed = std::move(trashed)] {
            return restoreTrashedItem(trashed);
        }, {}});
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
    exportBusy_ = false;
    emit transformBusyChanged();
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
            if (raw) {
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
    if (!canRestoreSelected()) return QCoreApplication::translate("FileOperations", "No original image backup is available.");
    return startTransform(selectedImagePaths(), ImageTransformer::restore, true);
}

QString BrowseController::applyImageEdit(const QString& path, const std::optional<RawImageParameters>& loadedRaw,
                                         const std::function<QString()>& work) {
    if (hasPendingFileOperations()) return transformInProgress();
    UndoItems batch;
    const QString error = runTrackedEdit(path, false, loadedRaw, work, batch);
    recordUndoOperation(UndoKind::ImageEdit, std::move(batch));
    return error;
}

void BrowseController::undoOperation() {
    if (!canUndoOperation()) return;
    const auto operation = undoHistory.back();
    QStringList paths;
    for (const auto& item : operation.items) {
        if (!item.path.isEmpty()) paths.append(item.path);
        if (!item.originalPath.isEmpty() && item.originalPath != item.path) paths.append(item.originalPath);
    }
    const QString name = undoOperationName(operation.kind);
    beginImageOperation(std::move(paths), tr("Undoing %1…").arg(name));
    const QPointer<BrowseController> self(this);
    transformPool_.start([self, operation, name] {
        UndoItems failed;
        UndoItems restored;
        QStringList errors;
        for (const auto& item : operation.items) {
            QString error;
            try { error = item.reverse(); }
            catch (const std::exception&) { error = tr("The operation could not be undone."); }
            if (error.isEmpty()) {
                restored.append(item);
            } else {
                failed.append(item);
                const QString& path = operation.kind == UndoKind::Trash ? item.originalPath : item.path;
                errors.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
            }
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, id = operation.id, kind = operation.kind, name, failed = std::move(failed), restored = std::move(restored),
                                         errors = std::move(errors)]() mutable {
            if (!self) return;
            const auto entry = std::find_if(undoHistory.begin(), undoHistory.end(), [id](const auto& item) {
                return item.id == id;
            });
            if (entry != undoHistory.end()) {
                if (failed.isEmpty()) undoHistory.erase(entry);
                else entry->items = std::move(failed);
            }
            self->finishImageOperation();
            if (kind == UndoKind::ImageEdit) {
                QStringList restoredPaths;
                for (const auto& item : restored) {
                    self->loader_->setRawParameters(item.path, item.loadedRaw);
                    restoredPaths.append(item.path);
                }
                if (!restoredPaths.isEmpty()) self->refreshTransformedPaths(restoredPaths);
            } else if (!restored.isEmpty()) {
                self->loader_->clearCache();
                QSet<QString> affectedDirectories;
                for (const auto& item : restored) {
                    const QString previousPath = kind == UndoKind::Trash ? QString{} : item.path;
                    if (!previousPath.isEmpty()) affectedDirectories.insert(QFileInfo(previousPath).absolutePath());
                    if (!item.originalPath.isEmpty()) affectedDirectories.insert(QFileInfo(item.originalPath).absolutePath());
                    emit self->filePathUndone(previousPath, item.originalPath);
                }
                for (BrowseController* pane : std::as_const(transformObservers)) {
                    if (affectedDirectories.contains(pane->currentDirectory_)) pane->rescanCurrentDirectory();
                }
            }
            const QString summary = restored.isEmpty() ? tr("Could not undo %1").arg(name)
                : tr("Undid %1 for %n item(s)", nullptr, static_cast<int>(restored.size())).arg(name);
            const QString message = errors.isEmpty() ? summary
                : tr("%1 · %2 could not be undone · %3").arg(summary).arg(errors.size()).arg(errors.first());
            self->setStatusText(message);
            notifyTransformAvailability();
            emit self->undoOperationFinished(message, !errors.isEmpty());
        }, Qt::QueuedConnection);
    });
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
    exportBusy_ = true;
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
    loader_->clearCache();
    for (const QString& path : paths) {
        thumbnailModel_->invalidateThumbnail(path);
        if (galleryPath_ == path) {
            setGalleryPath({});
            setGalleryPath(path);
        }
        emit imageTransformed(path);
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
    if (galleryFullRequested_ || galleryFullResolution_ || galleryPath_.isEmpty()) {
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
                self->applyGalleryFrame(result.frame, true);
            }
        },
        RequestOptions{LoadCategory::Interactive, 10, QStringLiteral("gallery-pixel-probe")});
}

void BrowseController::applyGalleryFrame(const ImageFramePtr& frame, bool fullResolution) {
    galleryFrame_ = frame;
    galleryFullResolution_ = fullResolution && frame;
    if (frame && !fullResolution) galleryUpgradeTimer_->start();
    else galleryUpgradeTimer_->stop();
    if (frame) {
        const RawPlaneAccessor raw(*frame);
        if (frame->descriptor.presentationSize.isValid()) {
            galleryImageSize_ = frame->descriptor.presentationSize;
        } else if (raw.isValid()) {
            galleryImageSize_ = raw.displaySize();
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
        return {};
    }
    if (!galleryFullResolution_) {
        requestGalleryFull();
        return QCoreApplication::translate("FileOperations", "Loading pixel data…");
    }

    const bool hasPresentationSize = galleryHasPresentationSize();
    const ComparisonPixelSample sample = hasPresentationSize
        ? ComparisonPixelProbe::sampleAtLogicalPixel(*galleryFrame_, {x, y}, galleryImageSize_)
        : ComparisonPixelProbe::sampleAtDisplayPixel(*galleryFrame_, {x, y});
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
    pendingActivationPath_.clear();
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
        const QPointer<BrowseController> self(this);
        const auto readNetwork = networkAccess_->read;
        std::thread([self, readNetwork, path, addToHistory, requestGeneration,
                     initialSelection = std::move(initialSelection)]() mutable {
            std::optional<QVector<ImageFileRecord>> files;
            try { files = readNetwork(path); }
            catch (const std::exception&) { /* Report through the same failure path. */ }
            if (!self) return;
            QMetaObject::invokeMethod(
                self,
                [self, path, addToHistory, requestGeneration, files = std::move(files),
                 initialSelection = std::move(initialSelection)]() mutable {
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
        }).detach();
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
            pendingActivationPath_.clear();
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
    const QString previousDirectory = currentDirectory_;
    currentDirectory_ = QFileInfo(path).absoluteFilePath();
    recentImageFolderPending_ = true;
#ifdef Q_OS_WIN
    if (windowsDriveRoot(previousDirectory) != windowsDriveRoot(currentDirectory_)
        && (previousDirectory.startsWith(QStringLiteral("//"))
            || currentDirectory_.startsWith(QStringLiteral("//")))) {
        emit nativeDrivePlacesChanged();
    }
#else
    Q_UNUSED(previousDirectory);
#endif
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
        // Present the persisted listing immediately through the same batched append the live
        // scan uses, then reconcile it with one real scan once the batches have drained.
        scanner_->cancel();
        ++scanGeneration_; // Invalidate batches from the previous folder.
        setScanning(false);
        snapshotReconcilePending_ = true;
        pendingScanFiles_ = *snapshotFiles;
        scanBatchTimer_->start(0);
        diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
            QStringLiteral("directory.snapshot_applied"),
            diagnostics::startupContext({{"items", pendingScanFiles_.size()}}), true);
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
#ifdef Q_OS_WIN
    if (!isWindowsRemotePath(directory)) directoryWatcher_->addPath(directory);
#else
    directoryWatcher_->addPath(directory);
#endif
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
}

qreal BrowseController::consumeSavedViewportScroll() {
    // The pane composes asynchronously, so the settle signal can fire before its connections
    // exist, and the pane can also complete before the folder is restored. The offset is only
    // consumed once both sides are ready, which keeps the restore independent of that race.
    if (!startupScrollRestorePending_ || currentDirectory_ != startupScrollRestoreDirectory_) {
        return -1;
    }
    const qreal offset = viewportScrollPositions_.value(currentDirectory_, 0);
    if (offset <= 0) return -1;
    startupScrollRestorePending_ = false;
    diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
        QStringLiteral("directory.scroll_restored"),
        {{"offset", offset}, {"elapsedMs", diagnostics::startupElapsedMs()}}, true);
    return offset;
}

void BrowseController::persistViewportScrollPositions() {
    // Keep the map bounded like the recent-folders list so settings cannot grow without end.
    while (viewportScrollPositions_.size() > 12) {
        viewportScrollPositions_.erase(viewportScrollPositions_.begin());
    }
    QVariantMap stored;
    for (auto it = viewportScrollPositions_.constBegin();
         it != viewportScrollPositions_.constEnd(); ++it) {
        stored.insert(it.key(), it.value());
    }
    QSettings().setValue(QStringLiteral("browser/scrollPositions"), stored);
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

void BrowseController::requestTransferPaths(const QStringList& paths, bool move,
                                            const QString& targetDirectory) {
    const QString target = targetDirectory.isEmpty() ? currentDirectory_
                                                      : QFileInfo(targetDirectory).absoluteFilePath();
    if (paths.isEmpty() || target.isEmpty() || !QFileInfo(target).isDir()) {
        return;
    }
    pendingTransferPaths_ = paths;
    pendingTransferMove_ = move;
    pendingTransferTarget_ = target;
    emit transferConfirmationRequested(move, static_cast<int>(paths.size()), target);
}

void BrowseController::transferPaths(const QStringList& paths, bool move,
                                     const QString& targetDirectory) {
    const QString target = targetDirectory.isEmpty() ? currentDirectory_
                                                      : QFileInfo(targetDirectory).absoluteFilePath();
    if (paths.isEmpty() || target.isEmpty() || !QFileInfo(target).isDir()) return;
    QStringList affectedPaths = paths;
    affectedPaths.append(target);
    if (conflictsWithTransform(affectedPaths)) { setStatusText(transformInProgress()); return; }
    setStatusText(QCoreApplication::translate("BrowseController", "%1 %2 item(s)…")
                      .arg(move ? QStringLiteral("Moving") : QStringLiteral("Copying"))
                      .arg(paths.size()));
    const QPointer<BrowseController> self(this);
    const quint64 transfer = ++transferSerial;
    transfersInProgress.insert(transfer, std::move(affectedPaths));
    notifyTransformAvailability();
    QThreadPool::globalInstance()->start([self, paths, target, move, transfer] {
        FileTransferResult result = FileTransferOperation::execute(
            paths, target, move ? FileTransferMode::Move : FileTransferMode::Copy);
        UndoItems items;
        for (const auto& [source, destination] : result.completed) {
            if (move) {
                items.append({destination, source, [destination, source, digest = copiedItemDigest(destination)] {
                    return undoMove(destination, source, digest);
                }, {}});
            } else {
                items.append({destination, {}, [destination, digest = copiedItemDigest(destination)] {
                    return undoCopy(destination, digest);
                }, {}});
            }
        }
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, paths, target, move, transfer, result = std::move(result), items = std::move(items)]() mutable {
                transfersInProgress.remove(transfer);
                if (!transformObservers.isEmpty()) recordUndoOperation(move ? UndoKind::Move : UndoKind::Copy, std::move(items));
                notifyTransformAvailability();
                if (!self) {
                    return;
                }
                if (move && result.errors.isEmpty()) {
                    FileClipboard::clear();
                }
                const bool destinationIsCurrent = self->currentDirectory_ == target;
                const bool sourceWasCurrent =
                    std::any_of(paths.cbegin(), paths.cend(), [self](const QString& path) {
                        return QFileInfo(path).absolutePath() == self->currentDirectory_;
                    });
                if (destinationIsCurrent) {
                    self->updateSelection(result.destinationPaths);
                }
                if (destinationIsCurrent || sourceWasCurrent) {
                    self->rescanCurrentDirectory();
                }
                self->setStatusText(
                    result.errors.isEmpty()
                        ? QStringLiteral("%1 %2 item(s)")
                              .arg(move ? QStringLiteral("Moved") : QStringLiteral("Copied"))
                              .arg(result.destinationPaths.size())
                        : QStringLiteral("%1 error(s): %2")
                              .arg(result.errors.size())
                              .arg(result.errors.first()));
            },
            Qt::QueuedConnection);
    });
}

bool BrowseController::hasPendingFileOperations() {
    return !imageOperationPaths.isEmpty() || !transfersInProgress.isEmpty();
}

QStringList BrowseController::selectedImagePaths() const {
    QStringList result;
    for (const QString& path : selectedPaths_) {
        if (DirectoryScanner::isSupportedImageFile(path)) {
            result.append(path);
        }
    }
    return result;
}

QStringList BrowseController::allImagePaths() const {
    QStringList result;
    for (int row = 0; row < filterModel_->rowCount(); ++row) {
        const QModelIndex index = filterModel_->index(row, 0);
        if (!index.data(ThumbnailModel::DirectoryRole).toBool()) {
            result.append(index.data(ThumbnailModel::PathRole).toString());
        }
    }
    return result;
}
} // namespace mvpview
