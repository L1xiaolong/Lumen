#include "qml/browse_workspace_controller.h"

#include "io/image_loader.h"
#include "qml/browse_controller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QPointer>
#include <QSettings>

#include <algorithm>
#include <thread>
#include <utility>

namespace mvpview {
namespace {

const auto favoriteFoldersKey = QStringLiteral("browser/favoriteFolders");

QString favoriteFolderPath(const QString& path) {
    if (!QDir::isAbsolutePath(path)) return {};
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

} // namespace

BrowseWorkspaceController::BrowseWorkspaceController(
    std::shared_ptr<const IImageDecoder> decoder, const QString& initialDirectory,
    bool deferInitialDirectory, QObject* parent)
    : QObject(parent), loader_(new ImageLoader(std::move(decoder), this)),
      folderTreeModel_(new QFileSystemModel(this)) {
    favoriteFolders_.setStringList(QSettings().value(favoriteFoldersKey).toStringList());
    emptyPane_ = new BrowseController(loader_, folderTreeModel_, {}, true, this);
    panes_.append(createPane(deferInitialDirectory ? QString{} : initialDirectory,
                             deferInitialDirectory));
    if (deferInitialDirectory) {
        deferredInitialDirectory_ = initialDirectory;
        deferredInitialDirectoryPending_ = true;
    }
    activePaneIndex_ = 0;
    recomputeSelection();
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
    return active ? active : emptyPane_;
}

BrowseController* BrowseWorkspaceController::activeBrowsePane() const {
    return activePaneIndex_ >= 0 && activePaneIndex_ < panes_.size()
        ? panes_.at(activePaneIndex_) : nullptr;
}

bool BrowseWorkspaceController::canCompare() const {
    return selectedImagePaths_.size() >= 2 && selectedImagePaths_.size() <= 4;
}

int BrowseWorkspaceController::favoriteFolderIndex(const QString& path) const {
#ifdef Q_OS_WIN
    constexpr auto sensitivity = Qt::CaseInsensitive;
#else
    constexpr auto sensitivity = Qt::CaseSensitive;
#endif
    const auto folders = favoriteFolders();
    const auto match = std::find_if(folders.cbegin(), folders.cend(), [&](const QString& folder) {
        return folder.compare(path, sensitivity) == 0;
    });
    return match == folders.cend() ? -1 : static_cast<int>(match - folders.cbegin());
}

bool BrowseWorkspaceController::isFavoriteFolder(const QString& path) const {
    return favoriteFolderIndex(favoriteFolderPath(path)) >= 0;
}

void BrowseWorkspaceController::setFolderFavorite(const QString& path, bool favorite) {
    const auto folder = favoriteFolderPath(path);
    if (folder.isEmpty()) return;
    const int index = favoriteFolderIndex(folder);
    if (favorite == (index >= 0)) return;

    if (favorite) {
        const int row = favoriteFolders_.rowCount();
        favoriteFolders_.insertRow(row);
        favoriteFolders_.setData(favoriteFolders_.index(row), folder);
    } else {
        favoriteFolders_.removeRow(index);
    }
    QSettings().setValue(favoriteFoldersKey, favoriteFolders());
    emit favoriteFoldersChanged();
}

void BrowseWorkspaceController::loadFavoriteChildren(const QString& path) {
    const int index = favoriteFolderIndex(favoriteFolderPath(path));
    if (index < 0) return;
    const QString folder = favoriteFolders_.data(favoriteFolders_.index(index)).toString();
    if (loadingFavoriteFolders_.contains(folder)) return;
    loadingFavoriteFolders_.insert(folder);

    const QPointer<BrowseWorkspaceController> self(this);
    // An offline share can block filesystem calls. Keep those reads away from
    // both the GUI thread and the worker pool that the app waits for on exit.
    std::thread([self, folder] {
        const QFileInfo info(folder);
        const bool available = info.isDir() && info.isReadable();
        QStringList children;
        if (available) {
            const auto directories = QDir(folder).entryInfoList(
                QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable | QDir::NoSymLinks,
                QDir::Name | QDir::IgnoreCase);
            children.reserve(directories.size());
            for (const auto& directory : directories)
                children.append(directory.absoluteFilePath());
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, folder, children = std::move(children), available] {
            if (!self) return;
            self->loadingFavoriteFolders_.remove(folder);
            if (self->isFavoriteFolder(folder))
                emit self->favoriteChildrenLoaded(folder, children, available);
        }, Qt::QueuedConnection);
    }).detach();
}

QString BrowseWorkspaceController::statusText() const {
    const BrowseController* active = activeBrowsePane();
    if (!active) return QCoreApplication::translate("BrowseWorkspaceController", "Choose a folder for this pane");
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
        return QCoreApplication::translate("BrowseWorkspaceController", "%1 selected · from 1 pane").arg(selectedItems);
    return QCoreApplication::translate("BrowseWorkspaceController", "%1 selected · from %2 panes")
        .arg(selectedItems).arg(selectedPanes);
}

void BrowseWorkspaceController::retranslate() {
    for (BrowseController* pane : panes_) pane->retranslate();
    emptyPane_->retranslate();
    emit statusTextChanged();
}

BrowseController* BrowseWorkspaceController::createPane(const QString& initialDirectory,
                                                        bool startEmpty) {
    auto* pane = new BrowseController(loader_, folderTreeModel_, initialDirectory, startEmpty, this);
    connectPane(pane);
    return pane;
}

void BrowseWorkspaceController::connectPane(BrowseController* pane) {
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
        if (pane == activeBrowsePane()) {
            emit activePaneChanged();
            emit statusTextChanged();
        }
    });
    connect(pane, &BrowseController::recentFoldersChanged, this,
            [this, pane] { synchronizeRecentFolders(pane); });
    connect(pane, &BrowseController::recentLocationsChanged, this,
            [this, pane] { synchronizeRecentLocations(pane); });
    connect(pane, &BrowseController::transferConfirmationRequested, this,
            [this, pane](bool move, int itemCount, const QString& targetDirectory) {
                if (pendingTransferPane_ && pendingTransferPane_ != pane) {
                    pendingTransferPane_->cancelPendingTransfer();
                }
                pendingTransferPane_ = pane;
                emit transferConfirmationRequested(move, itemCount, targetDirectory);
            });
}

void BrowseWorkspaceController::synchronizeRecentLocations(BrowseController* source) {
    if (synchronizingRecentLocations_) return;
    synchronizingRecentLocations_ = true;
    const QStringList recent = source->recentLocations();
    emptyPane_->setSharedRecentLocations(recent);
    for (BrowseController* pane : panes_)
        if (pane != source) pane->setSharedRecentLocations(recent);
    synchronizingRecentLocations_ = false;
}

void BrowseWorkspaceController::confirmPendingTransfer() {
    BrowseController* pane = std::exchange(pendingTransferPane_, nullptr);
    if (pane) pane->confirmPendingTransfer();
}

void BrowseWorkspaceController::cancelPendingTransfer() {
    BrowseController* pane = std::exchange(pendingTransferPane_, nullptr);
    if (pane) pane->cancelPendingTransfer();
}

void BrowseWorkspaceController::synchronizeRecentFolders(BrowseController* source) {
    if (synchronizingRecentFolders_) return;
    synchronizingRecentFolders_ = true;
    const QStringList recent = source->recentFolders();
    emptyPane_->setSharedRecentFolders(recent);
    for (BrowseController* pane : panes_)
        if (pane != source) pane->setSharedRecentFolders(recent);
    synchronizingRecentFolders_ = false;
}

void BrowseWorkspaceController::addFileManagerPane() {
    if (!canAddPane()) return;
    panes_.append(createPane({}, true));
    activePaneIndex_ = static_cast<int>(panes_.size()) - 1;
    normalizeDisplayModes();
    emit panesChanged();
    emit activePaneChanged();
    emit statusTextChanged();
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
        if (pendingTransferPane_ == removed) pendingTransferPane_ = nullptr;
        panes_.append(createPane({}, true));
        activePaneIndex_ = 0;
        removed->deleteLater();
        recomputeSelection();
        emit panesChanged();
        emit activePaneChanged();
        emit statusTextChanged();
        return;
    }
    const int previousActiveIndex = activePaneIndex_;
    BrowseController* removed = panes_.takeAt(index);
    if (pendingTransferPane_ == removed) pendingTransferPane_ = nullptr;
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

void BrowseWorkspaceController::clearSelection() {
    for (BrowseController* pane : panes_) pane->clearSelection();
}

void BrowseWorkspaceController::setActiveDisplayMode(int mode) {
    BrowseController* active = activeBrowsePane();
    if (!active) return;
    if (panes_.size() >= 3) {
        active->setDisplayMode(1);
        return;
    }
    if (panes_.size() == 2 && mode == 2) return;
    active->setDisplayMode(mode);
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
}

void BrowseWorkspaceController::startDeferredInitialDirectory() {
    if (!deferredInitialDirectoryPending_) return;
    deferredInitialDirectoryPending_ = false;
    const QString initialDirectory = std::exchange(deferredInitialDirectory_, QString{});
    if (!panes_.isEmpty()) {
        panes_.constFirst()->restoreInitialDirectoryAsync(initialDirectory);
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
