#pragma once

#include "qml/directory_session_service.h"
#include "qml/file_operations_service.h"
#include "qml/image_clipboard.h"
#include "core/image_types.h"
#include "browser/thumbnail_filter_proxy_model.h"
#include "io/image_loader.h"
#include "io/directory_scanner.h"
#include "io/directory_snapshot_store.h"
#include "render/raster_viewport.h"

#include <QModelIndex>
#include <QMutex>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <deque>
#include <atomic>
#include <functional>

QT_BEGIN_NAMESPACE
class QFileSystemWatcher;
class QTimer;
QT_END_NAMESPACE

namespace mvpview {

enum class ConflictPolicy;
class DirectoryScanner;
class IImageDecoder;
class ThumbnailModel;

// QML-facing application service for the Browse design. Filesystem work remains in C++ so the
// visual layer never reimplements scanning, RAW inference, clipboard operations, or Trash logic.
class BrowseController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(QAbstractItemModel* thumbnails READ thumbnails CONSTANT)
    Q_PROPERTY(QString currentDirectory READ currentDirectory NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QString currentFolderName READ currentFolderName NOTIFY currentDirectoryChanged)
    Q_PROPERTY(QStringList recentFolders READ recentFolders NOTIFY recentFoldersChanged)
    Q_PROPERTY(QStringList recentLocations READ recentLocations NOTIFY recentLocationsChanged)
    Q_PROPERTY(QStringList selectedPaths READ selectedPaths NOTIFY selectionChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap transferState READ transferState NOTIFY transferStateChanged)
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
    Q_PROPERTY(bool galleryHasRasterPreview READ galleryHasRasterPreview NOTIFY galleryImageChanged)
    Q_PROPERTY(QImage galleryRasterPreview READ galleryRasterPreview NOTIFY galleryImageChanged)
    Q_PROPERTY(QVariant galleryRaster READ galleryRaster NOTIFY galleryImageChanged)
    Q_PROPERTY(bool galleryHasRaster READ galleryHasRaster NOTIFY galleryImageChanged)
    Q_PROPERTY(bool galleryFullResolution READ galleryFullResolution NOTIFY galleryImageChanged)
    Q_PROPERTY(QString galleryInfoText READ galleryInfoText NOTIFY galleryImageChanged)
    Q_PROPERTY(bool canEditRaw READ canEditRaw NOTIFY selectionChanged)
    Q_PROPERTY(bool canTransform READ canTransform NOTIFY selectionChanged)
    Q_PROPERTY(QStringList exportableSelection READ exportableSelection NOTIFY selectionChanged)
    Q_PROPERTY(bool transformBusy READ transformBusy NOTIFY transformBusyChanged)
    Q_PROPERTY(bool canRedoOperation READ canRedoOperation NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndoOperation READ canUndoOperation NOTIFY selectionChanged)
    Q_PROPERTY(bool canRestoreSelected READ canRestoreSelected NOTIFY selectionChanged)
    Q_PROPERTY(QSize selectedImageSize READ selectedImageSize NOTIFY selectionChanged)

  public:
    BrowseController(ImageLoader* sharedLoader,
                     const QString& initialDirectory, bool startEmpty, QObject* parent = nullptr);
    ~BrowseController() override;

    [[nodiscard]] QAbstractItemModel* thumbnails() const;
    [[nodiscard]] QString currentDirectory() const { return currentDirectory_; }
    [[nodiscard]] QString currentFolderName() const;
    [[nodiscard]] QStringList recentFolders() const { return recentFolders_; }
    [[nodiscard]] QStringList recentLocations() const { return recentLocations_; }
    [[nodiscard]] QStringList selectedPaths() const { return selectedPaths_; }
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
    [[nodiscard]] bool galleryHasRaster() const { return galleryFrame_ && !galleryFrame_->mappedPixels.isNull(); }
    [[nodiscard]] bool galleryHasRasterPreview() const {
        return galleryFrame_ && (galleryHasRaster() || galleryFrame_->transientPng) && galleryFrame_->qImage();
    }
    [[nodiscard]] QImage galleryRasterPreview() const {
        return galleryHasRasterPreview() ? *galleryFrame_->qImage() : QImage{};
    }
    [[nodiscard]] QVariant galleryRaster() const {
        if (!galleryFrame_) return QVariant::fromValue(PngRaster{});
        PngRaster raster = galleryFrame_->mappedPixels;
        if (const auto ledger = galleryFrame_->pixelOwnership.ledger())
            raster.pixelLedger = ledger;
        return QVariant::fromValue(raster);
    }
    [[nodiscard]] bool galleryFullResolution() const { return galleryFullResolution_; }
    [[nodiscard]] QString galleryInfoText() const { return galleryInfoText_; }
    [[nodiscard]] bool canEditRaw() const;
    [[nodiscard]] bool canTransform() const;
    [[nodiscard]] QStringList exportableSelection() const;
    [[nodiscard]] bool transformBusy() const { return transformBusy_; }
    [[nodiscard]] bool canRestoreSelected() const;
    [[nodiscard]] bool canRedoOperation() const;
    [[nodiscard]] bool canUndoOperation() const;
    [[nodiscard]] QSize selectedImageSize() const;
    [[nodiscard]] ImageLoader* loader() const { return loader_; }
    [[nodiscard]] static bool hasPendingFileOperations();
    [[nodiscard]] static bool canUndoGlobal();
    [[nodiscard]] static bool canRedoGlobal();
    static void addGlobalHistoryObserver(QObject* context, std::function<void()> callback);
    using GlobalHistoryResult = FileHistoryResult;
    static bool applyGlobalHistory(bool redo, ImageLoader* loader, QObject* receiver,
                                   std::function<void(const GlobalHistoryResult&)> callback);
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
    Q_INVOKABLE QVariantList childFolders(const QString& path) const;
    Q_INVOKABLE QString findMatchingFileInDirectory(const QString& sourcePath) const;
    void restoreInitialDirectoryAsync(const QString& initialDirectory = {});
    Q_INVOKABLE void chooseDirectory(const QString& initialFolder = {});
    Q_INVOKABLE void navigateBack();
    Q_INVOKABLE void navigateForward();
    Q_INVOKABLE void navigateUp();
    Q_INVOKABLE QString navigateToTypedPath(const QString& path);
    Q_INVOKABLE void clearRecentLocations();
    Q_INVOKABLE void activatePath(const QString& path);
    Q_INVOKABLE void selectPath(const QString& path, bool extend = false, bool toggle = false);
    Q_INVOKABLE void selectViewedImage(const QString& path);
    Q_INVOKABLE void removeSelectedPath(const QString& path);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE QString registerThumbnailViewport();
    Q_INVOKABLE void setThumbnailViewport(const QString& owner, const QVariantList& entries, bool fast);
    Q_INVOKABLE void setThumbnailViewportLists(const QString& owner, const QStringList& paths,
                                               const QList<int>& priorities, bool fast);
    Q_INVOKABLE int thumbnailIndexForPath(const QString& path) const;
    Q_INVOKABLE void setFilterText(const QString& text);
    Q_INVOKABLE void setFormatFilter(const QString& filter);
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
    [[nodiscard]] QVariantMap transferState() const { return transferState_; }
    Q_INVOKABLE void selectRectangle(int columns, int firstRow, int lastRow, int firstColumn,
                                     int lastColumn, const QStringList& initial);
    Q_INVOKABLE QString organize(const QStringList& paths, const QString& directory, bool move,
                                 const QString& newFolder = {});
    Q_INVOKABLE void resolveTransfer(const QString& choice);
    Q_INVOKABLE QString parentFolder(const QString& path) const;
    Q_INVOKABLE QString folderPath(const QUrl& url) const { return url.toLocalFile(); }
    Q_INVOKABLE QUrl folderUrl(const QString& path) const { return QUrl::fromLocalFile(path); }
    Q_INVOKABLE QString createFolder(const QString& name);
    Q_INVOKABLE QString suggestedFolderName(const QString& directory, const QString& base) const;
    Q_INVOKABLE QString createFolderIn(const QString& directory, const QString& name);
    Q_INVOKABLE QString renameFolder(const QString& path, const QString& name);
    Q_INVOKABLE QString trashFolder(const QString& path);
    Q_INVOKABLE void copyFolderPath(const QString& path);
    Q_INVOKABLE void startFileDrag(const QString& path, const QSize& previewSize, const QPoint& hotSpot);
    void setDraggingFiles(bool dragging);
    Q_INVOKABLE bool isInternalFileDrag(const QList<QUrl>& urls) const;
    Q_INVOKABLE bool isAvailableFolder(const QString& path) const;
    Q_INVOKABLE bool copyModifierPressed() const;
    Q_INVOKABLE int fileDropAction(const QList<QUrl>& urls, const QString& directory, bool copy) const;
    Q_INVOKABLE void dropFiles(const QList<QUrl>& urls, const QString& directory, bool copy);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void openCurrentDirectoryInFileManager();
    Q_INVOKABLE void copySelected(bool cut = false);
    Q_INVOKABLE void pasteItems(bool move = false);
    Q_INVOKABLE void pasteItemsInto(const QString& directory, bool move = false);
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
    Q_INVOKABLE void redoOperation();
    Q_INVOKABLE void duplicateSelected();
    Q_INVOKABLE void copyNames(const QStringList& paths, bool absolute);
    Q_INVOKABLE void copyImage(const QString& path, int frame = 0);
    Q_INVOKABLE QVariantMap previewRename(const QStringList& paths, const QVariantMap& options) const;
    Q_INVOKABLE void batchRename(const QStringList& paths, const QVariantMap& options);
    Q_INVOKABLE void setGalleryPath(const QString& path);
    Q_INVOKABLE QString probeGalleryPixel(int x, int y);

  public slots:
    void setGridCellWidth(int width);

  signals:
    void currentDirectoryChanged();
    void recentFoldersChanged();
    void recentLocationsChanged();
    void selectionChanged();
    void viewedImageSelected(const QString& path);
    void organizeRequested(bool move, bool group);
    void transferStateChanged();
    void transferFinished(const QString& summary, bool failed);
    void fileMoved(const QString& source, const QString& destination);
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
    void galleryPixelProbeChanged();
    void compareRequested(const QStringList& paths);
    void fullScreenRequested(const QStringList& paths, int initialIndex);
    void propertiesRequested(const QString& path);
    void rawParametersRequested(const QString& path);
    void directorySelectionRequested(const QUrl& initialFolder);
    void folderRelocated(const QString& before, const QString& after);
    void batchRenameRequested();
    void batchRenameFinished(const QString& error);
    void clipboardMessage(const QString& message);
    void renameRequested(const QString& currentName, bool isFile);
    void trashConfirmationRequested(int itemCount);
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
    void scheduleDerivedSignals(bool subfolders, bool formatFilters);
    void probeSingleSelectionAsync(const QString& path);
    void transferPaths(const QStringList& paths, bool move, const QString& targetDirectory, bool fromClipboard = false);
    void runTransfer(const QStringList& paths, bool move, const QString& target, bool fromClipboard,
                     ConflictPolicy policy, const QDateTime& created = {});
    QString makeDirectory(const QString& directory, const QString& requestedName);
    [[nodiscard]] QStringList allImagePaths() const;
    void initialize(const QString& initialDirectory, bool startEmpty);
    [[nodiscard]] QString transformSelected(bool clockwise);
    QString startTransform(const QStringList& paths, std::function<QString(const QString&)> work,
                           bool restoringOriginal = false);
    void refreshTransformedPaths(const QStringList& paths);

    struct DispatchGuard {
        QMutex mutex;
        BrowseController* target = nullptr;
    };

    ImageLoader* loader_ = nullptr;
    std::shared_ptr<DispatchGuard> dispatchGuard_;
    QThreadPool transformPool_;
    QThreadPool networkPool_;
    QThreadPool transferPool_;
    bool transformBusy_ = false;
    DirectoryScanner* scanner_ = nullptr;
    ThumbnailModel* thumbnailModel_ = nullptr;
    ThumbnailFilterProxyModel* filterModel_ = nullptr;
    QFileSystemWatcher* directoryWatcher_ = nullptr;
    QTimer* scanBatchTimer_ = nullptr;
    void finishScan(const QString& directory, const QVector<ImageFileRecord>& files,
                    quint64 generation);
    struct PendingScanFinish {
        QString directory;
        QVector<ImageFileRecord> files;
        quint64 generation = 0;
    };
    struct DropActionCache {
        QString directory;
        QStringList dragKeys;
        bool copy = false;
        int action = Qt::IgnoreAction;
        qint64 timestampMs = 0;
    };
    QVector<ImageFileRecord> pendingScanFiles_;
    std::deque<qsizetype> pendingScanBatchEnds_;
    qsizetype pendingScanOffset_ = 0;
    std::optional<PendingScanFinish> pendingScanFinish_;
    QSet<QString> publishingEditedPaths_;
    mutable DropActionCache dropActionCache_;
    mutable QElapsedTimer dropActionClock_;
    QTimer* filterTimer_ = nullptr;
    QTimer* derivedSignalsTimer_ = nullptr;
    bool pendingSubfoldersSignal_ = false;
    bool pendingFormatFiltersSignal_ = false;
    QString selectedProbePath_;
    bool selectedProbeCanRestore_ = false;
    QSize selectedProbeSize_;
    quint64 selectedProbeGeneration_ = 0;
    QString viewportOwner_;
    QStringList viewportOwners_;
    QTimer* refreshTimer_ = nullptr;
    QTimer* refreshDeadlineTimer_ = nullptr;
    QString currentDirectory_;
    bool recentImageFolderPending_ = false;
    QStringList recentFolders_;
    QStringList recentLocations_;
    std::shared_ptr<const NetworkFolderAccess> networkAccess_;
    QTimer* networkDirectoryTimer_ = nullptr;
    QElapsedTimer networkRequestElapsed_;
    QString pendingNetworkPath_;
    int confirmedHistoryIndex_ = -1;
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
    int displayMode_ = 0;
    QString galleryPath_;
    QString selectionAnchorPath_;
    QString galleryInfoText_;
    QVariantMap transferState_;
    std::shared_ptr<std::atomic_bool> transferCancel_;
    quint64 waitingTransfer_ = 0;
    std::function<void(ConflictPolicy)> resumeTransfer_;
    QSize galleryImageSize_;
    ImageFramePtr galleryFrame_;
    RasterPixelProbe galleryProbe_;
    QTimer* galleryUpgradeTimer_ = nullptr;
    void applyHistory(bool redo);
    ImageClipboard imageClipboard_;
    LoadHandle galleryPreviewHandle_;
    LoadHandle galleryFullHandle_;
    bool galleryFullRequested_ = false;
    bool galleryFullResolution_ = false;
    bool suppressProjectAutoRegister_ = false;
    std::shared_ptr<std::atomic<bool>> exportCancel_;
};

} // namespace mvpview
