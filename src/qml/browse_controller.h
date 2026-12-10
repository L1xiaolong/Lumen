#pragma once

#include "core/image_types.h"
#include "browser/thumbnail_filter_proxy_model.h"
#include "io/image_loader.h"
#include "io/directory_scanner.h"
#include "io/directory_snapshot_store.h"

#include <QFileSystemModel>
#include <QModelIndex>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QWindow>

#include <memory>
#include <deque>
#include <atomic>
#include <functional>

QT_BEGIN_NAMESPACE
class QFileSystemWatcher;
class QTimer;
QT_END_NAMESPACE

namespace mvpview {

// Network I/O stays off the UI thread. Injectable access also lets regressions
// simulate an unresponsive redirector without depending on a real network share.
struct NetworkFolderAccess {
    std::function<bool(const QString&)> isRemote;
    std::function<std::optional<QVector<ImageFileRecord>>(const QString&)> read;
};

class DirectoryScanner;
class FullScreenWindow;
class IImageDecoder;
class ThumbnailModel;
class FolderTreeBranchModel;

// QML-facing application service for the Browse design. Filesystem work remains in C++ so the
// visual layer never reimplements scanning, RAW inference, clipboard operations, or Trash logic.
class BrowseController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel* thumbnails READ thumbnails CONSTANT)
    Q_PROPERTY(QAbstractItemModel* folderTree READ folderTree CONSTANT)
    Q_PROPERTY(QModelIndex folderRootIndex READ folderRootIndex NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QModelIndex currentFolderTreeIndex READ currentFolderTreeIndex NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QString currentDirectory READ currentDirectory NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QString currentFolderName READ currentFolderName NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QStringList recentFolders READ recentFolders NOTIFY recentFoldersChanged)
    Q_PROPERTY(QStringList recentLocations READ recentLocations NOTIFY recentLocationsChanged)
    Q_PROPERTY(QVariantList nativeSidebarPlaces READ nativeSidebarPlaces CONSTANT)
    Q_PROPERTY(QVariantList nativeDrivePlaces READ nativeDrivePlaces NOTIFY nativeDrivePlacesChanged)
    Q_PROPERTY(QStringList selectedPaths READ selectedPaths NOTIFY selectionChanged)
    Q_PROPERTY(QList<QUrl> selectedFileUrls READ selectedFileUrls NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedUriList READ selectedUriList NOTIFY selectionChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY navigationStateChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY navigationStateChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY navigationStateChanged)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardStateChanged)
    Q_PROPERTY(bool canCompare READ canCompare NOTIFY selectionChanged)
    Q_PROPERTY(QString filterText READ filterText NOTIFY filterTextChanged)
    Q_PROPERTY(QString formatFilter READ formatFilter WRITE setFormatFilter NOTIFY formatFilterChanged)
    Q_PROPERTY(QVariantList availableFormatFilters READ availableFormatFilters NOTIFY availableFormatFiltersChanged)
    Q_PROPERTY(int imageCount READ imageCount NOTIFY availableFormatFiltersChanged)
    Q_PROPERTY(QVariantList currentSubfolders READ currentSubfolders NOTIFY currentSubfoldersChanged)
    Q_PROPERTY(int sortMode READ sortMode NOTIFY sortModeChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortModeChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QVariantMap detailsColumnWidths READ detailsColumnWidths NOTIFY detailsColumnWidthsChanged)
    Q_PROPERTY(int displayMode READ displayMode WRITE setDisplayMode NOTIFY displayModeChanged)
    Q_PROPERTY(int gridCellWidth READ gridCellWidth WRITE setGridCellWidth NOTIFY gridCellWidthChanged)
    Q_PROPERTY(QSize galleryImageSize READ galleryImageSize NOTIFY galleryImageChanged)
    Q_PROPERTY(bool galleryHasPresentationSize READ galleryHasPresentationSize NOTIFY galleryImageChanged)
    Q_PROPERTY(bool galleryImageReady READ galleryImageReady NOTIFY galleryImageChanged)
    Q_PROPERTY(bool galleryFullResolution READ galleryFullResolution NOTIFY galleryImageChanged)
    Q_PROPERTY(QString galleryInfoText READ galleryInfoText NOTIFY galleryImageChanged)
    Q_PROPERTY(bool canEditRaw READ canEditRaw NOTIFY selectionChanged)
    Q_PROPERTY(bool canTransform READ canTransform NOTIFY selectionChanged)
    Q_PROPERTY(QStringList exportableSelection READ exportableSelection NOTIFY selectionChanged)
    Q_PROPERTY(bool transformBusy READ transformBusy NOTIFY transformBusyChanged)
    Q_PROPERTY(bool canUndoOperation READ canUndoOperation NOTIFY selectionChanged)
    Q_PROPERTY(bool exportBusy READ exportBusy NOTIFY transformBusyChanged)
    Q_PROPERTY(bool canRestoreSelected READ canRestoreSelected NOTIFY selectionChanged)
    Q_PROPERTY(QSize selectedImageSize READ selectedImageSize NOTIFY selectionChanged)

  public:
    BrowseController(std::shared_ptr<const IImageDecoder> decoder,
                     const QString& initialDirectory = {}, QObject* parent = nullptr,
                     std::shared_ptr<const NetworkFolderAccess> networkAccess = {});
    BrowseController(ImageLoader* sharedLoader, QFileSystemModel* sharedFileSystemModel,
                     const QString& initialDirectory, bool startEmpty, QObject* parent = nullptr);
    ~BrowseController() override;

    [[nodiscard]] QAbstractItemModel* thumbnails() const;
    [[nodiscard]] QAbstractItemModel* folderTree();
    [[nodiscard]] QModelIndex folderRootIndex() const;
    [[nodiscard]] QModelIndex currentFolderTreeIndex() const;
    [[nodiscard]] QString currentDirectory() const { return currentDirectory_; }
    [[nodiscard]] QString currentFolderName() const;
    [[nodiscard]] QStringList recentFolders() const { return recentFolders_; }
    [[nodiscard]] QStringList recentLocations() const { return recentLocations_; }
    [[nodiscard]] QVariantList nativeSidebarPlaces() const;
    [[nodiscard]] QVariantList nativeDrivePlaces() const;
    [[nodiscard]] QStringList selectedPaths() const { return selectedPaths_; }
    [[nodiscard]] QList<QUrl> selectedFileUrls() const;
    [[nodiscard]] QString selectedUriList() const;
    [[nodiscard]] int selectionCount() const { return static_cast<int>(selectedPaths_.size()); }
    [[nodiscard]] QString statusText() const { return statusText_; }
    [[nodiscard]] QString selectionStatusText() const;
    void retranslate();
    [[nodiscard]] bool canGoBack() const { return navigationHistoryIndex_ > 0; }
    [[nodiscard]] bool canGoForward() const;
    [[nodiscard]] bool canGoUp() const;
    [[nodiscard]] bool canPaste() const;
    [[nodiscard]] bool canCompare() const;
    [[nodiscard]] QString filterText() const { return filterText_; }
    [[nodiscard]] QString formatFilter() const { return formatFilter_; }
    [[nodiscard]] QVariantList availableFormatFilters() const;
    [[nodiscard]] int imageCount() const;
    [[nodiscard]] QVariantList currentSubfolders() const;
    [[nodiscard]] int sortMode() const;
    [[nodiscard]] bool sortDescending() const;
    [[nodiscard]] bool scanning() const { return scanning_; }
    [[nodiscard]] QVariantMap detailsColumnWidths() const { return detailsColumnWidths_; }
    [[nodiscard]] int displayMode() const { return displayMode_; }
    [[nodiscard]] int gridCellWidth() const { return gridCellWidth_; }
    [[nodiscard]] QSize galleryImageSize() const { return galleryImageSize_; }
    [[nodiscard]] bool galleryHasPresentationSize() const {
        return galleryFrame_ && galleryFrame_->descriptor.presentationSize.isValid();
    }
    [[nodiscard]] bool galleryImageReady() const { return galleryFrame_ != nullptr; }
    [[nodiscard]] bool galleryFullResolution() const { return galleryFullResolution_; }
    [[nodiscard]] QString galleryInfoText() const { return galleryInfoText_; }
    [[nodiscard]] bool canEditRaw() const;
    [[nodiscard]] bool canTransform() const;
    [[nodiscard]] QStringList exportableSelection() const;
    [[nodiscard]] bool transformBusy() const { return transformBusy_; }
    [[nodiscard]] bool exportBusy() const { return exportBusy_; }
    [[nodiscard]] bool canRestoreSelected() const;
    [[nodiscard]] bool canUndoOperation() const;
    [[nodiscard]] QSize selectedImageSize() const;
    [[nodiscard]] ImageLoader* loader() const { return loader_; }
    [[nodiscard]] static bool hasPendingFileOperations();
    static QString applyImageEdit(const QString& path, const std::optional<RawImageParameters>& loadedRaw,
                                  const std::function<QString()>& work);
    static bool renameFileWithUndo(const QString& source, const QString& destination, QString& error);
    static int trashFilesWithUndo(const QStringList& paths, QStringList& errors);
    Q_INVOKABLE [[nodiscard]] QStringList selectedImagePaths() const;
    void setWorkspaceSelectionOrder(const QStringList& paths);
    void setSharedRecentFolders(const QStringList& paths);
    void setSharedRecentLocations(const QStringList& paths);

    Q_INVOKABLE void openDirectory(const QString& path);
    Q_INVOKABLE void clearDirectory();
    Q_INVOKABLE void navigateToDirectory(const QString& path);
    Q_INVOKABLE void openRecentDirectory(const QString& path);
    [[nodiscard]] bool lastNavigationWasExplicit() const { return !suppressProjectAutoRegister_; }
    Q_INVOKABLE void removeRecentDirectory(const QString& path);
    Q_INVOKABLE void openDirectoryUrl(const QUrl& url);
    Q_INVOKABLE void loadFolderTreeChildren(const QString& path);
    Q_INVOKABLE QVariantList childFolders(const QString& path) const;
    Q_INVOKABLE QVariantList siblingFolders() const;
    Q_INVOKABLE QString parentDirectory() const;
    Q_INVOKABLE QString findMatchingFileInDirectory(const QString& sourcePath) const;
    Q_INVOKABLE bool isNetworkPath(const QString& path) const;
    Q_INVOKABLE QModelIndex folderTreeIndex(const QString& path, const QString& branchPath = {}) const;
    Q_INVOKABLE QAbstractItemModel* folderTreeBranch(const QString& path);
    void restoreInitialDirectoryAsync(const QString& initialDirectory = {});
    Q_INVOKABLE void chooseDirectory(const QString& initialFolder = {});
    Q_INVOKABLE void navigateBack();
    Q_INVOKABLE void navigateForward();
    Q_INVOKABLE void navigateUp();
    Q_INVOKABLE QString navigateToTypedPath(const QString& path);
    Q_INVOKABLE void clearRecentLocations();
    Q_INVOKABLE void activatePath(const QString& path);
    Q_INVOKABLE void activateTreeItem(const QString& path);
    Q_INVOKABLE void selectPath(const QString& path, bool extend = false, bool toggle = false);
    Q_INVOKABLE void removeSelectedPath(const QString& path);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE QString registerThumbnailViewport();
    Q_INVOKABLE void setThumbnailViewport(const QString& owner, const QVariantList& entries, bool fast);
    Q_INVOKABLE int thumbnailIndexForPath(const QString& path) const;
    Q_INVOKABLE void setFilterText(const QString& text);
    Q_INVOKABLE void setFormatFilter(const QString& filter);
    Q_INVOKABLE void setDirectoriesHidden(bool hidden);
    // Remembers where the user is in the current folder so the next launch reopens that spot.
    // Called from the QML grid as the offset changes; only the in-memory entry updates, the
    // persisted map is rewritten on navigation and shutdown.
    Q_INVOKABLE void rememberViewportScroll(qreal offset);
    // Returns the saved offset for the current folder exactly once per launch (startup folder
    // only), or -1 when nothing should be restored.
    Q_INVOKABLE qreal consumeSavedViewportScroll();
    Q_INVOKABLE void setSortMode(int mode);
    Q_INVOKABLE void setSortOrder(int mode, bool descending);
    Q_INVOKABLE void sortByColumn(int mode);
    Q_INVOKABLE void setDetailsColumnWidth(int column, int width);
    Q_INVOKABLE void setDisplayMode(int mode);
    Q_INVOKABLE QString createFolder(const QString& name);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void openCurrentDirectoryInFileManager();
    Q_INVOKABLE void copySelected(bool cut = false);
    Q_INVOKABLE void pasteItems(bool move = false);
    Q_INVOKABLE void pasteItemsInto(const QString& directory);
    Q_INVOKABLE void copyDroppedUrls(const QList<QUrl>& urls);
    Q_INVOKABLE void copyDroppedUrlsInto(const QList<QUrl>& urls, const QString& directory);
    Q_INVOKABLE void confirmPendingTransfer();
    Q_INVOKABLE void cancelPendingTransfer();
    Q_INVOKABLE void openDroppedUrls(const QList<QUrl>& urls);
    Q_INVOKABLE void renameSelected();
    Q_INVOKABLE QString renameSelectedTo(const QString& newName);
    Q_INVOKABLE void moveSelectedToTrash();
    Q_INVOKABLE QString moveSelectedToTrashConfirmed();
    Q_INVOKABLE void revealSelected();
    Q_INVOKABLE void showSelectedProperties();
    Q_INVOKABLE void openSelected();
    Q_INVOKABLE void compareSelected();
    Q_INVOKABLE void editSelectedRawParameters();
    Q_INVOKABLE QString rotateSelectedClockwise();
    Q_INVOKABLE QString rotateSelectedCounterClockwise();
    Q_INVOKABLE QString resizeSelected(int width, int height);
    Q_INVOKABLE QString resizeImages(const QStringList& paths, double width, double height,
                                    bool percentage, bool keepAspectRatio);
    Q_INVOKABLE void openImageExportPicker(const QStringList& sources, QWindow* parentWindow);
    Q_INVOKABLE QString startImageExport(const QStringList& sources, const QUrl& destination,
                                          const QString& format, bool overwrite);
    Q_INVOKABLE void cancelImageExport();
    Q_INVOKABLE QString restoreSelected();
    Q_INVOKABLE void undoOperation();
    Q_INVOKABLE void setGalleryPath(const QString& path);
    Q_INVOKABLE QString probeGalleryPixel(int x, int y);

  public slots:
    void setGridCellWidth(int width);

  signals:
    void currentDirectoryChanged();
    void recentFoldersChanged();
    void recentLocationsChanged();
    void nativeDrivePlacesChanged();
    void selectionChanged();
    void statusTextChanged();
    void navigationStateChanged();
    void clipboardStateChanged();
    void sortModeChanged();
    void scanningChanged();
    void detailsColumnWidthsChanged();
    void filterTextChanged();
    void formatFilterChanged();
    void availableFormatFiltersChanged();
    void currentSubfoldersChanged();
    void displayModeChanged();
    void gridCellWidthChanged();
    void galleryImageChanged();
    void compareRequested(const QStringList& paths);
    void fullScreenRequested(const QStringList& paths, int initialIndex);
    void propertiesRequested(const QString& path);
    void rawParametersRequested(const QString& path);
    void directorySelectionRequested(const QUrl& initialFolder);
    void renameRequested(const QString& currentName, bool isFile);
    void trashConfirmationRequested(int itemCount);
    void transferConfirmationRequested(bool move, int itemCount,
                                       const QString& targetDirectory);
    void imageTransformed(const QString& path);
    void transformBusyChanged();
    void transformFinished(const QString& summary, const QStringList& errors);
    void undoOperationFinished(const QString& message, bool failed);
    void filePathUndone(const QString& previousPath, const QString& restoredPath);
    void imageExportPickerFinished(const QUrl& destination, const QString& format, bool overwrite,
                                   const QString& error);
    void imageExportFinished(const QString& summary, const QStringList& errors);
    void imageExportProgress(int completed);
    void directoryOpenFailed(const QString& path, const QString& message);
    void directoryAccessDenied(const QString& path);
    void typedDirectoryOpenFailed(const QString& path, const QString& message);
    void recentDirectoryMissing(const QString& path);
    // The listing currently shown has been fully applied: every scanned or snapshotted batch is
    // in the model and a reconcile scan, when one is running, will merge its results from here.
    void contentSettled();

  private:
    enum class DirectorySource { Navigation, Recent, TypedPath };
    void applySorting(int mode, bool descending);
    void openDirectoryInternal(const QString& path, bool addToHistory,
                               DirectorySource source = DirectorySource::Navigation,
                               QStringList initialSelection = {});
    void applyDirectory(const QString& path, bool addToHistory,
                        std::optional<QVector<ImageFileRecord>> preparedFiles = std::nullopt,
                        std::optional<QVector<ImageFileRecord>> snapshotFiles = std::nullopt,
                        const QStringList& initialSelection = {});
    [[nodiscard]] static QString directoryAccessDeniedMessage(const QString& path);
    void failNetworkDirectory(bool timedOut);
    void rescanCurrentDirectory();
    void registerPendingDirectoryWatcher();
    void rememberRecentImageFolder(const QVector<ImageFileRecord>& files);
    void persistViewportScrollPositions();
    void setScanning(bool scanning);
    void setStatusText(const QString& text);
    void beginImageOperation(QStringList paths, const QString& status);
    void finishImageOperation();
    void requestGalleryFull();
    void applyGalleryFrame(const ImageFramePtr& frame, bool fullResolution);
    void updateSelection(const QStringList& paths);
    void requestTransferPaths(const QStringList& paths, bool move,
                              const QString& targetDirectory = {});
    void transferPaths(const QStringList& paths, bool move, const QString& targetDirectory = {});
    [[nodiscard]] QStringList allImagePaths() const;
    void initialize(const QString& initialDirectory, bool startEmpty);
    [[nodiscard]] QString transformSelected(bool clockwise);
    QString startTransform(const QStringList& paths, std::function<QString(const QString&)> work,
                           bool restoringOriginal = false);
    void refreshTransformedPaths(const QStringList& paths);
    void refreshNativeDrivePlaces();

    ImageLoader* loader_ = nullptr;
    QThreadPool transformPool_;
    bool transformBusy_ = false;
    bool exportBusy_ = false;
    DirectoryScanner* scanner_ = nullptr;
    ThumbnailModel* thumbnailModel_ = nullptr;
    ThumbnailFilterProxyModel* filterModel_ = nullptr;
    QFileSystemModel* fileSystemModel_ = nullptr;
    QFileSystemWatcher* directoryWatcher_ = nullptr;
    QTimer* scanBatchTimer_ = nullptr;
    QVector<ImageFileRecord> pendingScanFiles_;
    std::deque<qsizetype> pendingScanBatchEnds_;
    qsizetype pendingScanOffset_ = 0;
    QTimer* filterTimer_ = nullptr;
    QString viewportOwner_;
    QStringList viewportOwners_;
    QTimer* refreshTimer_ = nullptr;
    QTimer* refreshDeadlineTimer_ = nullptr;
    QString currentDirectory_;
    bool recentImageFolderPending_ = false;
    QStringList recentFolders_;
    QStringList recentLocations_;
    QVariantList nativeDrivePlaces_;
    bool nativeDriveRefreshPending_ = false;
    std::shared_ptr<const NetworkFolderAccess> networkAccess_;
    QTimer* networkDirectoryTimer_ = nullptr;
    QElapsedTimer networkRequestElapsed_;
    QString pendingNetworkPath_;
    int confirmedHistoryIndex_ = -1;
    QHash<QString, FolderTreeBranchModel*> folderTreeBranches_;
    QStringList selectedPaths_;
    QStringList navigationHistory_;
    QString statusText_;
    bool showingSelectionStatus_ = false;
    QString filterText_;
    QString formatFilter_ = QStringLiteral("all");
    int navigationHistoryIndex_ = -1;
    quint64 scanGeneration_ = 0;
    quint64 directoryRequestGeneration_ = 0;
    bool scanning_ = false;
    bool incrementalScan_ = false;
    // Snapshot restore state: rows stream in from the snapshot first, then one reconcile scan
    // replaces stale entries. A rescan requested mid-drain waits instead of merging against a
    // partially applied listing, which would duplicate the undrained rows.
    std::shared_ptr<DirectorySnapshotStore> snapshotStore_ = std::make_shared<DirectorySnapshotStore>();
    bool snapshotReconcilePending_ = false;
    bool rescanAfterDrain_ = false;
    QString pendingWatcherDirectory_;
    QHash<QString, qreal> viewportScrollPositions_;
    bool startupScrollRestorePending_ = false;
    QString startupScrollRestoreDirectory_;
    quint64 galleryRequestId_ = 0;
    int gridCellWidth_ = 144;
    QVariantMap detailsColumnWidths_;
    QString pendingActivationPath_;
    int displayMode_ = 0;
    QString galleryPath_;
    QString selectionAnchorPath_;
    QString galleryInfoText_;
    QStringList pendingTransferPaths_;
    QString pendingTransferTarget_;
    bool pendingTransferMove_ = false;
    QSize galleryImageSize_;
    ImageFramePtr galleryFrame_;
    QTimer* galleryUpgradeTimer_ = nullptr;
    LoadHandle galleryPreviewHandle_;
    LoadHandle galleryFullHandle_;
    bool galleryFullRequested_ = false;
    bool galleryFullResolution_ = false;
    bool suppressProjectAutoRegister_ = false;
    std::shared_ptr<std::atomic<bool>> exportCancel_;
};

} // namespace mvpview
