#include "qml/browse_workspace_controller.h"

#include "core/platform_path.h"
#include "io/directory_scanner.h"
#include "io/image_loader.h"
#include "platform/platform_services.h"
#include "qml/browse_controller.h"
#include "qml/file_catalog_bus.h"
#include "qml/preferences_store.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMutexLocker>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>
#include <utility>

namespace mvpview {
namespace {

const auto favoriteFoldersKey = QStringLiteral("browser/favoriteFolders");
const auto projectsKey = QStringLiteral("browser/projects");

bool isNetworkOrRemovablePath(const QString& path) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (clean.isEmpty()) return false;
#ifdef Q_OS_WIN
    if (clean.startsWith(QStringLiteral("//"))) return true;
    const QString nativeRoot = QDir::toNativeSeparators(clean.left(3));
    if (nativeRoot.size() == 3 && nativeRoot.at(1) == QLatin1Char(':')) {
        const UINT driveType = GetDriveTypeW(reinterpret_cast<LPCWSTR>(nativeRoot.utf16()));
        if (driveType == DRIVE_REMOTE || driveType == DRIVE_REMOVABLE) return true;
    }
    return false;
#elif defined(Q_OS_MACOS)
    if (clean.startsWith(QStringLiteral("/Volumes/"))) {
        const qsizetype secondSlash = clean.indexOf(QLatin1Char('/'), 9);
        const QString mountRoot = secondSlash > 0 ? clean.left(secondSlash) : clean;
        if (QFileInfo(mountRoot).symLinkTarget() == QStringLiteral("/")) return false;
        return true;
    }
    return false;
#else
    return clean.startsWith(QStringLiteral("/mnt/")) ||
           clean.startsWith(QStringLiteral("/media/")) ||
           clean.startsWith(QStringLiteral("/run/media/"));
#endif
}

bool hasReadableChildDirectory(const QString& directoryPath) {
    QDirIterator it(directoryPath,
                    QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable | QDir::NoSymLinks);
    return it.hasNext();
}

bool isProjectDirectoryAccessible(const QString& path, bool isRemoteOrRemovable) {
#ifdef Q_OS_MACOS
    if (isRemoteOrRemovable && path.startsWith(QStringLiteral("/Volumes/"))) {
        const qsizetype secondSlash = path.indexOf(QLatin1Char('/'), 9);
        const QString mountRoot = secondSlash > 0 ? path.left(secondSlash) : path;
        if (!QFileInfo::exists(mountRoot)) return false;
    }
#else
    Q_UNUSED(isRemoteOrRemovable);
#endif
    const QFileInfo info(path);
    return info.exists() && info.isDir() && info.isReadable();
}

QString favoriteFolderPath(const QString& path) {
    if (!QDir::isAbsolutePath(path)) return {};
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

bool pathsEqual(const QString& left, const QString& right) {
#ifdef Q_OS_WIN
    return QDir::cleanPath(left).compare(QDir::cleanPath(right), Qt::CaseInsensitive) == 0;
#else
    return QDir::cleanPath(left) == QDir::cleanPath(right);
#endif
}

bool pathWithinRoot(const QString& candidate, const QString& root) {
    const QString cleanCandidate = QDir::cleanPath(candidate);
    const QString cleanRoot = QDir::cleanPath(root);
    if (cleanCandidate.isEmpty() || cleanRoot.isEmpty()) return false;
    if (pathsEqual(cleanCandidate, cleanRoot)) return true;
    const QString prefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot : cleanRoot + QLatin1Char('/');
#ifdef Q_OS_WIN
    return cleanCandidate.startsWith(prefix, Qt::CaseInsensitive);
#else
    return cleanCandidate.startsWith(prefix);
#endif
}

bool isTooBroadWorkspaceRoot(const QString& path) {
    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QStringLiteral("/")) return true;
#ifdef Q_OS_WIN
    if (clean.size() <= 3 && clean.endsWith(QStringLiteral(":/"))) return true;
#else
    if (clean == QStringLiteral("/Users") || clean == QStringLiteral("/Volumes") ||
        clean == QStringLiteral("/home") || clean == QStringLiteral("/mnt") ||
        clean == QStringLiteral("/tmp") || clean == QStringLiteral("/private/tmp"))
        return true;
#endif
    return false;
}

QString folderDisplayName(const QString& path) {
    const QString clean = QDir::cleanPath(path);
    const QString name = QFileInfo(clean).fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(clean) : name;
}

} // namespace

BrowseWorkspaceController::BrowseWorkspaceController(
    ImageLoader* loader, const QString& initialDirectory,
    bool deferInitialDirectory, QObject* parent)
    : QObject(parent), loader_(loader),
      dispatchGuard_(std::make_shared<DispatchGuard>()),
      cancelled_(std::make_shared<std::atomic_bool>(false)),
      projectWatcher_(new QFileSystemWatcher(this)),
      projectWatchTimer_(new QTimer(this)),
      undoRemoveTimer_(new QTimer(this)) {
    dispatchGuard_->target = this;
    probePool_.setMaxThreadCount(2);
    probePool_.setExpiryTimeout(10'000);
    projectWatchTimer_->setSingleShot(true);
    projectWatchTimer_->setInterval(300);
    connect(projectWatchTimer_, &QTimer::timeout, this,
            &BrowseWorkspaceController::refreshProjectsAvailability);
    connect(projectWatcher_, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString&) { scheduleProjectAvailabilityCheck(); });

    expandedWatcher_ = new QFileSystemWatcher(this);
    auto* refreshTimer = new QTimer(this);
    refreshTimer->setSingleShot(true);
    refreshTimer->setInterval(150);
    connect(expandedWatcher_, &QFileSystemWatcher::directoryChanged, this,
            [this, refreshTimer](const QString& path) {
        dirtyFolders_.insert(path);
        refreshTimer->start();
    });
    connect(refreshTimer, &QTimer::timeout, this, [this] {
        const auto pending = dirtyFolders_;
        for (const auto& folder : pending) {
            if (loadingProjectChildren_.contains(folder)) continue;
            dirtyFolders_.remove(folder);
            loadProjectChildren(folder);
        }
    });

    undoRemoveTimer_->setSingleShot(true);
    undoRemoveTimer_->setInterval(4500);
    connect(undoRemoveTimer_, &QTimer::timeout, this,
            &BrowseWorkspaceController::clearUndoProjectBanner);

    const auto bumpThumbnailRevision = [this] {
        ++thumbnailRevision_;
        emit thumbnailRevisionChanged();
    };
    connect(loader_, &ImageLoader::displayRevisionChanged, this, bumpThumbnailRevision);
    connect(loader_, &ImageLoader::rawParametersChanged, this, [bumpThumbnailRevision](const QString&) {
        bumpThumbnailRevision();
    });
    connect(loader_, &ImageLoader::rawPresetsChanged, this, bumpThumbnailRevision);
    connect(this, &BrowseWorkspaceController::imageTransformed, this, [bumpThumbnailRevision](const QString&) {
        bumpThumbnailRevision();
    });
    connect(&FileCatalogBus::instance(), &FileCatalogBus::fileEdited, this,
            [bumpThumbnailRevision](const QString&) { bumpThumbnailRevision(); });

    loadSavedProjects();

    panes_.append(createPane(deferInitialDirectory ? QString{} : initialDirectory,
                             deferInitialDirectory));
    if (deferInitialDirectory) {
        deferredInitialDirectory_ = initialDirectory;
        deferredInitialDirectoryPending_ = true;
    } else if (!initialDirectory.isEmpty() && !pathsEqual(initialDirectory, QDir::homePath())) {
        addProject(initialDirectory);
    }
    activePaneIndex_ = 0;
    recomputeSelection();
    if (!deferInitialDirectory) {
        QTimer::singleShot(0, this, [this] {
            if (!projectWatcherInitialized_) {
                rebuildProjectWatcher();
                projectWatcherInitialized_ = true;
            }
            refreshProjectsAvailability();
        });
    }
}

BrowseWorkspaceController::~BrowseWorkspaceController() {
    cancelled_->store(true, std::memory_order_relaxed);
    {
        const QMutexLocker lock(&dispatchGuard_->mutex);
        dispatchGuard_->target = nullptr;
    }
    probePool_.clear();
    probePool_.waitForDone();
}

QString BrowseWorkspaceController::thumbnailUrlForPath(const QString& path) const {
    if (path.isEmpty()) return {};
    const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(path));
    return QStringLiteral("image://thumbnail/%1?v=%2&shape=grid-fill")
        .arg(encoded, QString::number(thumbnailRevision_));
}

QVariantList BrowseWorkspaceController::panes() const {
    QVariantList result;
    result.reserve(panes_.size());
    for (BrowseController* pane : panes_) {
        result.append(QVariant::fromValue(static_cast<QObject*>(pane)));
    }
    return result;
}

QObject* BrowseWorkspaceController::activePane() const {
    BrowseController* active = activeBrowsePane();
    return active ? active : (panes_.isEmpty() ? nullptr : panes_.constFirst());
}

BrowseController* BrowseWorkspaceController::activeBrowsePane() const {
    return activePaneIndex_ >= 0 && activePaneIndex_ < panes_.size()
        ? panes_.at(activePaneIndex_) : nullptr;
}

bool BrowseWorkspaceController::canCompare() const {
    return selectedImagePaths_.size() >= 2 && selectedImagePaths_.size() <= 4;
}

QString BrowseWorkspaceController::statusText() const {
    const BrowseController* active = activeBrowsePane();
    if (!active) return QCoreApplication::translate("mvpview::BrowseWorkspaceController", "Choose a folder for this pane");
    // Operational messages take precedence over the steady-state selection summary.
    if (panes_.size() <= 1 || (!active->currentDirectory().isEmpty() &&
                              active->statusText() != active->selectionStatusText()))
        return active->statusText();
    int selectedItems = 0;
    int selectedPanes = 0;
    for (const BrowseController* pane : panes_) {
        selectedItems += pane->selectionCount();
        if (pane->selectionCount() > 0) ++selectedPanes;
    }
    if (selectedItems == 0) return active->statusText();
    if (selectedPanes == 1)
        return QCoreApplication::translate("mvpview::BrowseWorkspaceController", "%1 selected · from 1 pane").arg(selectedItems);
    return QCoreApplication::translate("mvpview::BrowseWorkspaceController", "%1 selected · from %2 panes")
        .arg(selectedItems).arg(selectedPanes);
}

void BrowseWorkspaceController::retranslate() {
    for (BrowseController* pane : panes_) pane->retranslate();
    emit statusTextChanged();
}

BrowseController* BrowseWorkspaceController::createPane(const QString& initialDirectory,
                                                        bool startEmpty) {
    auto* pane = new BrowseController(loader_, initialDirectory, startEmpty, this);
    connectPane(pane);
    return pane;
}

void BrowseWorkspaceController::connectPane(BrowseController* pane) {
    connect(pane, &BrowseController::fileMoved, this, &BrowseWorkspaceController::fileMoved);
    connect(pane, &BrowseController::folderRelocated, this, &BrowseWorkspaceController::followFolderChange);
    connect(pane, &BrowseController::filePathUndone, this, [this](const QString& before, const QString& after) {
        if (!before.isEmpty() && QFileInfo(after).isDir()) followFolderChange(before, after);
    });
    connect(pane, &BrowseController::imageTransformed, this, &BrowseWorkspaceController::imageTransformed);
    connect(pane, &BrowseController::filePathUndone, this, &BrowseWorkspaceController::filePathUndone);
    connect(pane, &BrowseController::undoOperationFinished, this, &BrowseWorkspaceController::undoOperationFinished);
    connect(pane, &BrowseController::directoryOpenFailed, this,
            &BrowseWorkspaceController::directoryOpenFailed);
    connect(pane, &BrowseController::directoryAccessDenied, this, [this, pane](const QString& path) {
        if (pane == activeBrowsePane()) emit directoryAccessDenied(path);
    });
    connect(pane, &BrowseController::recentDirectoryMissing, this,
            &BrowseWorkspaceController::recentDirectoryMissing);
    connect(pane, &BrowseController::selectionChanged, this,
            &BrowseWorkspaceController::recomputeSelection);
    connect(pane, &BrowseController::statusTextChanged, this, [this, pane] {
        if (pane == activeBrowsePane()) emit statusTextChanged();
    });
    connect(pane, &BrowseController::currentDirectoryChanged, this, [this, pane] {
        const QString dir = pane->currentDirectory();
        if (pane->lastNavigationWasExplicit() && !dir.isEmpty() &&
            !pathsEqual(dir, QDir::homePath())) {
            addProject(dir);
        }
        emit paneDirectoriesChanged();
        if (pane == activeBrowsePane()) {
            emit activePaneChanged();
            emit statusTextChanged();
        }
    });
    connect(pane, &BrowseController::recentFoldersChanged, this,
            [this, pane] { synchronizeRecentFolders(pane); });
    connect(pane, &BrowseController::recentLocationsChanged, this,
            [this, pane] { synchronizeRecentLocations(pane); });
    connect(pane, &BrowseController::sortModeChanged, this,
            [this, pane] { synchronizeSortOrder(pane); });
    connect(pane, &BrowseController::gridCellWidthChanged, this,
            [this, pane] { synchronizeGridCellWidth(pane); });
}

void BrowseWorkspaceController::synchronizeRecentLocations(BrowseController* source) {
    if (synchronizingRecentLocations_) return;
    synchronizingRecentLocations_ = true;
    const QStringList recent = source->recentLocations();
    for (BrowseController* pane : panes_)
        if (pane != source) pane->setSharedRecentLocations(recent);
    synchronizingRecentLocations_ = false;
}

void BrowseWorkspaceController::synchronizeRecentFolders(BrowseController* source) {
    if (synchronizingRecentFolders_) return;
    synchronizingRecentFolders_ = true;
    const QStringList recent = source->recentFolders();
    for (BrowseController* pane : panes_)
        if (pane != source) pane->setSharedRecentFolders(recent);
    synchronizingRecentFolders_ = false;
}

void BrowseWorkspaceController::synchronizeSortOrder(BrowseController* source) {
    if (synchronizingSortOrder_ || !source) return;
    synchronizingSortOrder_ = true;
    const int mode = source->sortMode();
    const bool descending = source->sortDescending();
    for (BrowseController* pane : panes_) {
        if (pane != source) pane->setSortOrder(mode, descending);
    }
    synchronizingSortOrder_ = false;
}

void BrowseWorkspaceController::synchronizeGridCellWidth(BrowseController* source) {
    if (synchronizingGridWidth_ || !source) return;
    synchronizingGridWidth_ = true;
    const int width = source->gridCellWidth();
    for (BrowseController* pane : panes_) {
        if (pane != source && pane->gridCellWidth() != width) pane->setGridCellWidth(width);
    }
    synchronizingGridWidth_ = false;
}

QVariantList BrowseWorkspaceController::paneDirectories() const {
    QVariantList result;
    result.reserve(panes_.size());
    for (int i = 0; i < panes_.size(); ++i) {
        const QString dir = panes_.at(i)->currentDirectory();
        result.append(QVariantMap{
            {QStringLiteral("index"), i},
            {QStringLiteral("path"), dir},
            {QStringLiteral("name"), dir.isEmpty() ? QString{} : folderDisplayName(dir)}
        });
    }
    return result;
}

void BrowseWorkspaceController::addFileManagerPane() {
    if (!canAddPane()) return;
    const BrowseController* reference = activeBrowsePane();
    BrowseController* created = createPane({}, true);
    if (reference) {
        created->setDisplayMode(reference->displayMode());
        created->setSortOrder(reference->sortMode(), reference->sortDescending());
        created->setGridCellWidth(reference->gridCellWidth());
    }
    panes_.append(created);
    activePaneIndex_ = static_cast<int>(panes_.size()) - 1;
    normalizeDisplayModes();
    emit panesChanged();
    emit paneDirectoriesChanged();
    emit activePaneChanged();
    emit statusTextChanged();
}

void BrowseWorkspaceController::openDirectoryInNewPane(const QString& path) {
    const QString clean = favoriteFolderPath(path);
    if (clean.isEmpty()) return;
    // Reuse an empty pane if one is waiting; otherwise open a new pane (up to 4).
    for (int i = 0; i < panes_.size(); ++i) {
        if (panes_.at(i)->currentDirectory().isEmpty()) {
            activePaneIndex_ = i;
            panes_.at(i)->openDirectory(clean);
            emit activePaneChanged();
            return;
        }
    }
    if (!canAddPane()) {
        if (auto* active = activeBrowsePane()) active->openDirectory(clean);
        return;
    }
    addFileManagerPane();
    if (auto* active = activeBrowsePane()) active->openDirectory(clean);
}

bool BrowseWorkspaceController::openDroppedUrls(const QList<QUrl>& urls, int targetPaneIndex) {
    QStringList dirs;
    QStringList images;
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        const QString absPath = QDir::cleanPath(info.absoluteFilePath());
        if (info.isDir()) {
            if (!dirs.contains(absPath)) dirs.append(absPath);
        } else if (info.isFile() && DirectoryScanner::isSupportedImageFile(absPath)) {
            if (!images.contains(absPath)) images.append(absPath);
        }
    }
    if (dirs.size() >= 2) {
        const int count = std::min<int>(static_cast<int>(dirs.size()), 4);
        // Never destroy a pane while it has an in-flight image transform or file transfer.
        for (int i = count; i < panes_.size(); ++i) {
            if (panes_.at(i)->transformBusy()) return false;
        }
        while (panes_.size() > count) {
            BrowseController* extra = panes_.takeLast();
            extra->deleteLater();
        }
        while (panes_.size() < count) {
            panes_.append(createPane({}, true));
        }
        activePaneIndex_ = 0;
        normalizeDisplayModes();
        for (int i = 0; i < count; ++i) {
            addProject(dirs.at(i));
            panes_.at(i)->openDirectory(dirs.at(i));
        }
        emit panesChanged();
        emit paneDirectoriesChanged();
        emit activePaneChanged();
        emit statusTextChanged();
        return true;
    }
    if (dirs.size() == 1) {
        addProject(dirs.first());
        const int idx = (targetPaneIndex >= 0 && targetPaneIndex < panes_.size())
            ? targetPaneIndex : activePaneIndex_;
        if (idx >= 0 && idx < panes_.size()) {
            activePaneIndex_ = idx;
            panes_.at(idx)->openDirectory(dirs.first());
            emit activePaneChanged();
            return true;
        }
    }
    if (images.size() >= 2 && images.size() <= 4) {
        if (auto* active = activeBrowsePane(); active && active->currentDirectory().isEmpty()) {
            active->openDirectory(QFileInfo(images.first()).absolutePath());
        }
        emit compareRequested(images);
        return true;
    }
    if (!images.isEmpty()) {
        const int idx = (targetPaneIndex >= 0 && targetPaneIndex < panes_.size())
            ? targetPaneIndex : activePaneIndex_;
        if (idx >= 0 && idx < panes_.size()) {
            panes_.at(idx)->openDroppedUrls(urls);
            return true;
        }
    }
    return false;
}

void BrowseWorkspaceController::transferToOtherPane(bool move) {
    auto* source = activeBrowsePane();
    if (!source || panes_.size() != 2 || source->selectionCount() == 0) return;
    const auto target = panes_.at(1 - activePaneIndex_)->currentDirectory();
    if (target.isEmpty() || QDir(target) == QDir(source->currentDirectory())) {
        emit source->clipboardMessage(tr("Open a different folder in the other pane."));
        return;
    }
    const auto error = source->organize(source->selectedPaths(), target, move);
    if (!error.isEmpty()) emit source->clipboardMessage(error);
}

void BrowseWorkspaceController::activatePane(int index) {
    if (index < 0 || index >= panes_.size() || activePaneIndex_ == index) return;
    activePaneIndex_ = index;
    emit activePaneChanged();
    emit statusTextChanged();
}

void BrowseWorkspaceController::closePane(int index) {
    if (index < 0 || index >= panes_.size()) return;
    if (panes_.at(index)->transformBusy()) return;
    if (panes_.size() == 1) {
        BrowseController* removed = panes_.takeFirst();
        panes_.append(createPane({}, true));
        activePaneIndex_ = 0;
        removed->deleteLater();
        recomputeSelection();
        emit panesChanged();
        emit paneDirectoriesChanged();
        emit activePaneChanged();
        emit statusTextChanged();
        return;
    }
    const int previousActiveIndex = activePaneIndex_;
    BrowseController* removed = panes_.takeAt(index);
    const bool closedActive = activePaneIndex_ == index;
    if (panes_.isEmpty()) {
        activePaneIndex_ = -1;
    } else if (closedActive) {
        activePaneIndex_ = std::min(index, static_cast<int>(panes_.size()) - 1);
    } else if (index < activePaneIndex_) {
        --activePaneIndex_;
    }
    removed->deleteLater();
    normalizeDisplayModes();
    recomputeSelection();
    emit panesChanged();
    emit paneDirectoriesChanged();
    if (closedActive || activePaneIndex_ != previousActiveIndex) emit activePaneChanged();
    emit statusTextChanged();
}

void BrowseWorkspaceController::selectPath(int paneIndex, const QString& path, bool extend,
                                           bool toggle) {
    if (paneIndex < 0 || paneIndex >= panes_.size() || path.isEmpty()) return;
    activatePane(paneIndex);
    // Only Ctrl/Command preserves selections in other file managers. Keep the
    // target pane's anchor intact so Shift can still select a local range.
    if (!toggle) {
        for (int index = 0; index < panes_.size(); ++index)
            if (index != paneIndex) panes_.at(index)->clearSelection();
    }
    panes_.at(paneIndex)->selectPath(path, extend, toggle);
}

void BrowseWorkspaceController::removeFromSelection(const QString& path) {
    if (path.isEmpty()) return;
    preferredSelectionOrder_.removeAll(path);
    for (BrowseController* pane : panes_) {
        pane->removeSelectedPath(path);
    }
}

void BrowseWorkspaceController::swapSelectionOrder(int firstIndex, int secondIndex) {
    if (firstIndex < 0 || secondIndex < 0 || firstIndex == secondIndex ||
        firstIndex >= selectedImagePaths_.size() || secondIndex >= selectedImagePaths_.size()) {
        return;
    }
    QStringList order = selectedImagePaths_;
    order.swapItemsAt(firstIndex, secondIndex);
    preferredSelectionOrder_ = order;
    recomputeSelection();
}

QVariantMap BrowseWorkspaceController::findCrossPaneMatch() const {
    if (panes_.size() < 2 || selectedImagePaths_.isEmpty() || selectedImagePaths_.size() >= 4) {
        return {};
    }
    const QString& anchor = selectedImagePaths_.last();
    const QString anchorDir = QDir::cleanPath(QFileInfo(anchor).absolutePath());
    for (int i = 0; i < panes_.size(); ++i) {
        const BrowseController* pane = panes_.at(i);
        if (pane->currentDirectory().isEmpty() || pathsEqual(pane->currentDirectory(), anchorDir))
            continue;
        const QString match = pane->findMatchingFileInDirectory(anchor);
        if (!match.isEmpty() && !selectedImagePaths_.contains(match)) {
            return QVariantMap{
                {QStringLiteral("paneIndex"), i},
                {QStringLiteral("path"), match},
                {QStringLiteral("fileName"), QFileInfo(match).fileName()},
                {QStringLiteral("folderName"), pane->currentFolderName()}
            };
        }
    }
    return {};
}

void BrowseWorkspaceController::clearSelection() {
    preferredSelectionOrder_.clear();
    for (BrowseController* pane : panes_) pane->clearSelection();
}

void BrowseWorkspaceController::setActiveDisplayMode(int mode) {
    if (panes_.isEmpty()) return;
    if (panes_.size() >= 3) {
        for (BrowseController* pane : panes_) pane->setDisplayMode(1);
        return;
    }
    if (panes_.size() == 2 && mode == 2) return;
    for (BrowseController* pane : panes_) pane->setDisplayMode(mode);
}

void BrowseWorkspaceController::setWorkspaceSortMode(int mode) {
    if (panes_.isEmpty()) return;
    const BrowseController* active =
        activePaneIndex_ >= 0 && activePaneIndex_ < panes_.size() ? panes_.at(activePaneIndex_) : panes_.first();
    setWorkspaceSortOrder(mode, active ? active->sortDescending() : false);
}

void BrowseWorkspaceController::setWorkspaceSortOrder(int mode, bool descending) {
    if (panes_.isEmpty()) return;
    synchronizingSortOrder_ = true;
    for (BrowseController* pane : panes_) pane->setSortOrder(mode, descending);
    synchronizingSortOrder_ = false;
}

void BrowseWorkspaceController::normalizeDisplayModes() {
    if (panes_.size() >= 3) {
        for (BrowseController* pane : panes_) pane->setDisplayMode(1);
        return;
    }
    if (panes_.size() == 2) {
        for (BrowseController* pane : panes_)
            if (pane->displayMode() == 2) pane->setDisplayMode(0);
    }
}

void BrowseWorkspaceController::compareSelected() {
    if (!canCompare()) return;
    emit compareRequested(selectedImagePaths_);
}

void BrowseWorkspaceController::refreshAll() {
    for (BrowseController* pane : panes_) pane->refresh();
    refreshProjectsAvailability();
}

int BrowseWorkspaceController::projectIndex(const QString& path) const {
    const QString clean = favoriteFolderPath(path);
    if (clean.isEmpty()) return -1;
    for (int i = 0; i < projects_.size(); ++i) {
        if (pathsEqual(projects_.at(i).path, clean)) return i;
    }
    return -1;
}

QVariantList BrowseWorkspaceController::projects() const {
    QVariantList result;
    result.reserve(projects_.size());
    for (const ProjectEntry& entry : projects_) {
        if (!entry.available) continue;
        result.append(QVariantMap{
            {QStringLiteral("path"), entry.path},
            {QStringLiteral("name"), folderDisplayName(entry.path)},
            {QStringLiteral("pinned"), entry.pinned},
            {QStringLiteral("isRemote"), entry.isRemoteOrRemovable},
            {QStringLiteral("hasSubfolders"), entry.hasSubfolders}
        });
    }
    return result;
}

QString BrowseWorkspaceController::lastRemovedProjectName() const {
    return lastRemovedProject_.has_value()
        ? folderDisplayName(lastRemovedProject_->first.path) : QString{};
}

void BrowseWorkspaceController::loadSavedProjects() {
    projects_.clear();
    if (PreferencesStore::contains(QLatin1String(PreferencesStore::Keys::kBrowserProjects))) {
        const QVariantList saved = PreferencesStore::value(PreferencesStore::Keys::kBrowserProjects).toList();
        for (const QVariant& item : saved) {
            const QVariantMap map = item.toMap();
            const QString clean = favoriteFolderPath(map.value(QStringLiteral("path")).toString());
            if (clean.isEmpty() || isTooBroadWorkspaceRoot(clean) || projectIndex(clean) >= 0)
                continue;
            ProjectEntry entry;
            entry.path = clean;
            entry.pinned = map.value(QStringLiteral("pinned"), false).toBool();
            entry.isRemoteOrRemovable = map.value(QStringLiteral("remote"), false).toBool() ||
                                        isNetworkOrRemovablePath(clean);
            // Render immediately from persisted cache with zero synchronous filesystem
            // probing; refreshProjectsAvailability() verifies availability asynchronously
            // after the first frame.
            entry.available = map.value(QStringLiteral("lastAvailable"), !entry.isRemoteOrRemovable).toBool();
            entry.hasSubfolders = map.value(QStringLiteral("hasSubfolders"), false).toBool();
            projects_.append(entry);
        }
    } else {
        // First upgrade: seed from existing pinned favorites if any.
        const QStringList favs = PreferencesStore::value(PreferencesStore::Keys::kBrowserFavoriteFoldersLegacy).toStringList();
        for (const QString& fav : favs) {
            const QString clean = favoriteFolderPath(fav);
            if (clean.isEmpty() || isTooBroadWorkspaceRoot(clean) || projectIndex(clean) >= 0)
                continue;
            ProjectEntry entry;
            entry.path = clean;
            entry.pinned = true;
            entry.isRemoteOrRemovable = isNetworkOrRemovablePath(clean);
            entry.available = !entry.isRemoteOrRemovable;
            projects_.append(entry);
        }
    }
    sortProjectsByPinned();
}

void BrowseWorkspaceController::saveProjects() const {
    QVariantList serialized;
    serialized.reserve(projects_.size());
    for (const ProjectEntry& entry : projects_) {
        serialized.append(QVariantMap{
            {QStringLiteral("path"), entry.path},
            {QStringLiteral("pinned"), entry.pinned},
            {QStringLiteral("remote"), entry.isRemoteOrRemovable},
            {QStringLiteral("lastAvailable"), entry.available},
            {QStringLiteral("hasSubfolders"), entry.hasSubfolders}
        });
    }
    PreferencesStore::setValue(PreferencesStore::Keys::kBrowserProjects, serialized);
}

void BrowseWorkspaceController::sortProjectsByPinned() {
    std::stable_sort(projects_.begin(), projects_.end(),
                     [](const ProjectEntry& a, const ProjectEntry& b) {
                         return a.pinned && !b.pinned;
                     });
}

void BrowseWorkspaceController::rebuildProjectWatcher() {
    const QStringList existing = projectWatcher_->directories();
    if (!existing.isEmpty()) projectWatcher_->removePaths(existing);

    QSet<QString> watchDirs;
#ifdef Q_OS_MACOS
    if (QFileInfo::exists(QStringLiteral("/Volumes"))) {
        watchDirs.insert(QStringLiteral("/Volumes"));
    }
#endif
    for (const ProjectEntry& entry : std::as_const(projects_)) {
        if (entry.isRemoteOrRemovable) continue;
        if (QFileInfo(entry.path).isDir()) {
            watchDirs.insert(entry.path);
            QDir parent(entry.path);
            if (parent.cdUp()) {
                const QString parentPath = QDir::cleanPath(parent.absolutePath());
                if (!parentPath.isEmpty() && QFileInfo(parentPath).isDir())
                    watchDirs.insert(parentPath);
            }
        }
    }
    if (!watchDirs.isEmpty()) {
        projectWatcher_->addPaths(watchDirs.values());
    }
}

void BrowseWorkspaceController::scheduleProjectAvailabilityCheck() {
    projectWatchTimer_->start();
}

void BrowseWorkspaceController::probeSingleProjectSubfolders(const QString& path) {
    const auto guard = dispatchGuard_;
    const auto cancelled = cancelled_;
    probePool_.start([guard, cancelled, path] {
        if (cancelled->load(std::memory_order_relaxed)) return;
        const bool hasSubs = QFileInfo(path).isDir() && hasReadableChildDirectory(path);
        if (cancelled->load(std::memory_order_relaxed)) return;
        const QMutexLocker lock(&guard->mutex);
        if (!guard->target) return;
        QMetaObject::invokeMethod(guard->target, [guard, cancelled, path, hasSubs] {
            BrowseWorkspaceController* self = nullptr;
            {
                const QMutexLocker invokeLock(&guard->mutex);
                self = guard->target;
            }
            if (!self || cancelled->load(std::memory_order_relaxed)) return;
            const int idx = self->projectIndex(path);
            if (idx >= 0 && self->projects_[idx].hasSubfolders != hasSubs) {
                self->projects_[idx].hasSubfolders = hasSubs;
                emit self->projectsChanged();
            }
        }, Qt::QueuedConnection);
    });
}

void BrowseWorkspaceController::addProject(const QString& path, bool pin) {
    const QString clean = favoriteFolderPath(path);
    if (clean.isEmpty() || isTooBroadWorkspaceRoot(clean)) return;

    const int existingIdx = projectIndex(clean);
    if (existingIdx >= 0) {
        bool changed = false;
        if (!projects_[existingIdx].available) {
            projects_[existingIdx].available = true;
            changed = true;
        }
        if (pin && !projects_[existingIdx].pinned) {
            projects_[existingIdx].pinned = true;
            sortProjectsByPinned();
            changed = true;
        }
        if (changed) {
            saveProjects();
            rebuildProjectWatcher();
            emit projectsChanged();
        }
        probeSingleProjectSubfolders(clean);
        return;
    }

    // Smart deduplication: if this folder is already a subfolder of an opened Project,
    // keep the parent Project as the single top-level entry and avoid duplicate clutter.
    for (int i = 0; i < projects_.size(); ++i) {
        if (pathWithinRoot(clean, projects_.at(i).path)) {
            bool changed = false;
            if (!projects_[i].available) {
                projects_[i].available = true;
                changed = true;
            }
            if (!projects_[i].hasSubfolders) {
                projects_[i].hasSubfolders = true;
                changed = true;
            }
            if (changed) emit projectsChanged();
            return;
        }
    }

    ProjectEntry entry;
    entry.path = clean;
    entry.pinned = pin;
    entry.isRemoteOrRemovable = isNetworkOrRemovablePath(clean);
    entry.available = true;
    entry.hasSubfolders = false;

    int insertAt = 0;
    if (!pin) {
        while (insertAt < projects_.size() && projects_.at(insertAt).pinned) ++insertAt;
    }
    projects_.insert(insertAt, entry);
    saveProjects();
    rebuildProjectWatcher();
    emit projectsChanged();
    probeSingleProjectSubfolders(clean);
}

void BrowseWorkspaceController::removeProject(const QString& path) {
    const int idx = projectIndex(path);
    if (idx < 0) return;
    const ProjectEntry removed = projects_.takeAt(idx);
    lastRemovedProject_ = qMakePair(removed, idx);
    lastRemovedPaneDirectories_.clear();

    bool panesCleared = false;
    for (BrowseController* pane : std::as_const(panes_)) {
        if (!pane) continue;
        const QString dir = pane->currentDirectory();
        if (!dir.isEmpty() && (pathsEqual(dir, removed.path) || pathWithinRoot(dir, removed.path))) {
            lastRemovedPaneDirectories_.append({pane, dir});
            pane->clearDirectory();
            panesCleared = true;
        }
    }

    const QString lastDir = PreferencesStore::lastDirectory();
    if (!lastDir.isEmpty() && (pathsEqual(lastDir, removed.path) || pathWithinRoot(lastDir, removed.path))) {
        PreferencesStore::remove(PreferencesStore::Keys::kBrowserLastDirectory);
    }

    undoRemoveTimer_->start();
    saveProjects();
    rebuildProjectWatcher();
    if (panesCleared) {
        recomputeSelection();
        emit paneDirectoriesChanged();
        emit statusTextChanged();
    }
    emit projectsChanged();
    emit lastRemovedProjectChanged();
}

void BrowseWorkspaceController::undoRemoveProject() {
    if (!lastRemovedProject_.has_value()) return;
    const auto [entry, idx] = *lastRemovedProject_;
    const auto savedPaneDirs = lastRemovedPaneDirectories_;
    lastRemovedProject_.reset();
    lastRemovedPaneDirectories_.clear();
    undoRemoveTimer_->stop();
    if (projectIndex(entry.path) < 0) {
        const int clamped = qBound(0, idx, static_cast<int>(projects_.size()));
        projects_.insert(clamped, entry);
        sortProjectsByPinned();
        saveProjects();
        rebuildProjectWatcher();
        emit projectsChanged();
        probeSingleProjectSubfolders(entry.path);
    }
    for (const auto& [pane, dir] : savedPaneDirs) {
        if (pane && pane->currentDirectory().isEmpty() && !dir.isEmpty()) {
            pane->navigateToDirectory(dir);
        }
    }
    emit lastRemovedProjectChanged();
}

void BrowseWorkspaceController::clearUndoProjectBanner() {
    if (!lastRemovedProject_.has_value()) return;
    lastRemovedProject_.reset();
    lastRemovedPaneDirectories_.clear();
    undoRemoveTimer_->stop();
    emit lastRemovedProjectChanged();
}

void BrowseWorkspaceController::setProjectPinned(const QString& path, bool pinned) {
    const int idx = projectIndex(path);
    if (idx < 0 || projects_.at(idx).pinned == pinned) return;
    projects_[idx].pinned = pinned;
    sortProjectsByPinned();
    saveProjects();
    emit projectsChanged();
}

void BrowseWorkspaceController::revealProjectInFileManager(const QString& path) {
    const QString clean = favoriteFolderPath(path);
    if (!clean.isEmpty()) (void)PlatformServices::openDirectoryInFileManager(clean);
}

void BrowseWorkspaceController::followFolderChange(const QString& before, const QString& after) {
    const QString cleanBefore = PlatformPath::normalizePath(before);
    const QString cleanAfter = after.isEmpty() ? QString{} : PlatformPath::normalizePath(after);
    const auto rebasePath = [&cleanBefore, &cleanAfter](const QString& target) -> QString {
        const QString cleanTarget = PlatformPath::normalizePath(target);
        if (pathsEqual(cleanTarget, cleanBefore)) return cleanAfter;
        const QString relative = QDir(cleanBefore).relativeFilePath(cleanTarget);
        if (relative.isEmpty() || relative == QStringLiteral(".")) return cleanAfter;
        return QDir::cleanPath(cleanAfter + QLatin1Char('/') + relative);
    };
    bool changed = false;
    if (!cleanAfter.isEmpty()) {
        for (auto& entry : projects_) {
            if (!pathWithinRoot(entry.path, cleanBefore)) continue;
            entry.path = rebasePath(entry.path);
            entry.isRemoteOrRemovable = isNetworkOrRemovablePath(entry.path);
            changed = true;
        }
    }
    if (changed) {
        saveProjects();
        rebuildProjectWatcher();
        emit projectsChanged();
    }
    for (auto* pane : std::as_const(panes_)) {
        const QString current = pane->currentDirectory();
        if (!pathWithinRoot(current, cleanBefore)) continue;
        if (!cleanAfter.isEmpty()) {
            pane->navigateToDirectory(rebasePath(current));
            continue;
        }
        QDir fallback(QFileInfo(cleanBefore).absolutePath());
        while (!fallback.exists() && fallback.cdUp()) {}
        if (fallback.exists()) pane->navigateToDirectory(fallback.absolutePath());
    }
    scheduleProjectAvailabilityCheck();
}

void BrowseWorkspaceController::watchExpandedFolders(const QStringList& paths) {
    const auto existing = expandedWatcher_->directories();
    const QSet<QString> watched(existing.begin(), existing.end());
    const QSet<QString> requested(paths.begin(), paths.end());
    const auto removed = watched - requested;
    const auto added = requested - watched;
    if (!removed.isEmpty()) expandedWatcher_->removePaths(removed.values());
    if (!added.isEmpty()) expandedWatcher_->addPaths(added.values());
}

void BrowseWorkspaceController::loadProjectChildren(const QString& path) {
    const QString folder = favoriteFolderPath(path);
    if (folder.isEmpty() || loadingProjectChildren_.contains(folder)) return;
    loadingProjectChildren_.insert(folder);
    const bool remote = isNetworkOrRemovablePath(folder);

    const auto guard = dispatchGuard_;
    const auto cancelled = cancelled_;
    probePool_.start([guard, cancelled, folder, remote] {
        if (cancelled->load(std::memory_order_relaxed)) return;
        const bool available = isProjectDirectoryAccessible(folder, remote);
        QVariantList children;
        if (available && !cancelled->load(std::memory_order_relaxed)) {
            auto directories = QDir(folder).entryInfoList(
                QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable | QDir::NoSymLinks);
            QCollator collator;
            collator.setNumericMode(true);
            collator.setCaseSensitivity(Qt::CaseInsensitive);
            std::sort(directories.begin(), directories.end(),
                      [&collator](const QFileInfo& a, const QFileInfo& b) {
                          return collator.compare(a.fileName(), b.fileName()) < 0;
                      });
            children.reserve(directories.size());
            for (const QFileInfo& directory : directories) {
                if (cancelled->load(std::memory_order_relaxed)) return;
                const QString childPath = QDir::cleanPath(directory.absoluteFilePath());
                children.append(QVariantMap{
                    {QStringLiteral("path"), childPath},
                    {QStringLiteral("name"), directory.fileName()},
                    {QStringLiteral("hasChildren"), hasReadableChildDirectory(childPath)}
                });
            }
        }
        if (cancelled->load(std::memory_order_relaxed)) return;
        const QMutexLocker lock(&guard->mutex);
        if (!guard->target) return;
        QMetaObject::invokeMethod(guard->target, [guard, cancelled, folder, children = std::move(children), available] {
            BrowseWorkspaceController* self = nullptr;
            {
                const QMutexLocker invokeLock(&guard->mutex);
                self = guard->target;
            }
            if (!self || cancelled->load(std::memory_order_relaxed)) return;
            self->loadingProjectChildren_.remove(folder);
            const int idx = self->projectIndex(folder);
            if (idx >= 0) {
                const bool hasSubs = available && !children.isEmpty();
                if (self->projects_[idx].hasSubfolders != hasSubs) {
                    self->projects_[idx].hasSubfolders = hasSubs;
                    emit self->projectsChanged();
                }
                if (!available) self->scheduleProjectAvailabilityCheck();
            }
            emit self->projectChildrenLoaded(folder, children, available);
            if (self->dirtyFolders_.remove(folder)) self->loadProjectChildren(folder);
        }, Qt::QueuedConnection);
    });
}

void BrowseWorkspaceController::refreshProjectsAvailability() {
    if (projectProbeRunning_ || projects_.isEmpty()) return;
    projectProbeRunning_ = true;

    struct ProbeInput {
        QString path;
        bool isRemoteOrRemovable;
    };
    struct ProbeOutcome {
        QString path;
        bool exists = false;
        bool hasSubfolders = false;
        bool isRemoteOrRemovable = false;
    };

    QVector<ProbeInput> inputs;
    inputs.reserve(projects_.size());
    for (const ProjectEntry& entry : std::as_const(projects_)) {
        inputs.append({entry.path, entry.isRemoteOrRemovable});
    }

    const auto guard = dispatchGuard_;
    const auto cancelled = cancelled_;
    probePool_.start([guard, cancelled, inputs = std::move(inputs)] {
        QVector<ProbeOutcome> outcomes;
        outcomes.reserve(inputs.size());
        for (const ProbeInput& item : inputs) {
            if (cancelled->load(std::memory_order_relaxed)) return;
            const bool accessible = isProjectDirectoryAccessible(item.path, item.isRemoteOrRemovable);
            const bool hasSubs = accessible && hasReadableChildDirectory(item.path);
            outcomes.append({item.path, accessible, hasSubs, item.isRemoteOrRemovable});
        }
        if (cancelled->load(std::memory_order_relaxed)) return;
        const QMutexLocker lock(&guard->mutex);
        if (!guard->target) return;
        QMetaObject::invokeMethod(guard->target, [guard, cancelled, outcomes = std::move(outcomes)] {
            BrowseWorkspaceController* self = nullptr;
            {
                const QMutexLocker invokeLock(&guard->mutex);
                self = guard->target;
            }
            if (!self || cancelled->load(std::memory_order_relaxed)) return;
            self->projectProbeRunning_ = false;
            bool changed = false;
            bool persistenceChanged = false;
            QStringList prunedLocalPaths;

            for (const ProbeOutcome& outcome : outcomes) {
                const int idx = self->projectIndex(outcome.path);
                if (idx < 0) continue;
                ProjectEntry& entry = self->projects_[idx];
                if (!outcome.exists) {
                    if (entry.isRemoteOrRemovable) {
                        // NAS / removable volume: temporarily hide until remounted.
                        if (entry.available) {
                            entry.available = false;
                            changed = true;
                        }
                    } else {
                        // Local folder deleted on disk: permanently auto-prune.
                        prunedLocalPaths.append(entry.path);
                        self->projects_.removeAt(idx);
                        changed = true;
                        persistenceChanged = true;
                    }
                } else {
                    if (!entry.available) {
                        entry.available = true;
                        changed = true;
                        persistenceChanged = true;
                    }
                    if (entry.hasSubfolders != outcome.hasSubfolders) {
                        entry.hasSubfolders = outcome.hasSubfolders;
                        changed = true;
                        persistenceChanged = true;
                    }
                }
            }

            if (persistenceChanged) self->saveProjects();
            if (changed || !self->projectWatcherInitialized_) {
                self->rebuildProjectWatcher();
                self->projectWatcherInitialized_ = true;
            }
            if (changed) {
                emit self->projectsChanged();
            }

            // If any open panes were showing a locally deleted project, close all of them gracefully.
            for (const QString& deletedPath : prunedLocalPaths) {
                for (int i = static_cast<int>(self->panes_.size()) - 1; i >= 0; --i) {
                    const QString cur = self->panes_.at(i)->currentDirectory();
                    if (!cur.isEmpty() && pathWithinRoot(cur, deletedPath)) {
                        self->closePane(i);
                    }
                }
            }
        }, Qt::QueuedConnection);
    });
}

void BrowseWorkspaceController::startDeferredInitialDirectory() {
    if (!deferredInitialDirectoryPending_) return;
    deferredInitialDirectoryPending_ = false;
    const QString initialDirectory = std::exchange(deferredInitialDirectory_, QString{});
    if (!panes_.isEmpty()) {
        panes_.constFirst()->restoreInitialDirectoryAsync(initialDirectory);
    }
    if (projects_.isEmpty()) {
        if (!projectWatcherInitialized_) {
            rebuildProjectWatcher();
            projectWatcherInitialized_ = true;
        }
    } else {
        refreshProjectsAvailability();
    }
}

void BrowseWorkspaceController::recomputeSelection() {
    QStringList allOrdered;
    QStringList imagesOrdered;
    QSet<QString> seenAll;
    QSet<QString> seenImages;
    for (BrowseController* pane : panes_) {
        for (const QString& path : pane->selectedPaths()) {
            if (!seenAll.contains(path)) {
                seenAll.insert(path);
                allOrdered.append(path);
            }
        }
        for (const QString& path : pane->selectedImagePaths()) {
            if (!seenImages.contains(path)) {
                seenImages.insert(path);
                imagesOrdered.append(path);
            }
        }
    }
    // Preserve any user-specified A/B ordering from the Floating Compare Dock.
    if (!preferredSelectionOrder_.isEmpty()) {
        QStringList ordered;
        ordered.reserve(imagesOrdered.size());
        QSet<QString> seenOrdered;
        seenOrdered.reserve(imagesOrdered.size());
        for (const QString& preferred : std::as_const(preferredSelectionOrder_)) {
            if (seenImages.contains(preferred) && !seenOrdered.contains(preferred)) {
                seenOrdered.insert(preferred);
                ordered.append(preferred);
            }
        }
        for (const QString& path : std::as_const(imagesOrdered)) {
            if (!seenOrdered.contains(path)) {
                seenOrdered.insert(path);
                ordered.append(path);
            }
        }
        imagesOrdered = ordered;
        preferredSelectionOrder_ = ordered;

        QStringList orderedAll = imagesOrdered;
        QSet<QString> seenOrderedAll = seenOrdered;
        for (const QString& path : std::as_const(allOrdered)) {
            if (!seenOrderedAll.contains(path)) {
                seenOrderedAll.insert(path);
                orderedAll.append(path);
            }
        }
        allOrdered = orderedAll;
    }
    for (BrowseController* pane : panes_) pane->setWorkspaceSelectionOrder(allOrdered);
    if (selectedImagePaths_ == imagesOrdered) {
        emit statusTextChanged();
        return;
    }
    selectedImagePaths_ = imagesOrdered;
    emit workspaceSelectionChanged();
    emit statusTextChanged();
}

} // namespace mvpview
