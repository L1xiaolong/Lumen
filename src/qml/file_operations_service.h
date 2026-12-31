#pragma once

#include "core/image_types.h"
#include "io/drop_copy_operation.h"
#include "io/file_undo_operations.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVector>

#include <deque>
#include <functional>
#include <memory>
#include <optional>

namespace mvpview {

class ImageLoader;

enum class FileUndoKind { ImageEdit, Rename, Move, Copy, NewFolder, Trash };

struct FileUndoItem {
    QString path;
    QString originalPath;
    std::function<QString()> reverse;
    std::optional<RawImageParameters> loadedRaw;
    QVector<QPair<QString, QString>> renames{};
    bool directory = false;
};

using FileUndoItems = QVector<FileUndoItem>;

struct FileHistoryResult {
    QString message;
    bool failed = false;
    bool imageEdit = false;
    QStringList editedPaths;
    QVector<QPair<QString, QString>> pathChanges;
};

// Centralized file-operation admission, global Undo/Redo stack, and pane
// synchronization service. Decouples CompareController, FullScreenController,
// StandaloneViewer, and main.cpp from BrowseController.
class FileOperationsService final {
  public:
    struct PaneObserver {
        QPointer<QObject> owner;
        std::function<QString()> currentDirectory;
        std::function<void()> rescanCurrentDirectory;
        std::function<void(const QStringList&)> refreshTransformedPaths;
        std::function<void()> notifySelectionChanged;
        std::function<void(const QString&, const QString&)> notifyFolderRelocated;
    };

    static FileOperationsService& instance();

    // Pane & global observer lifecycle (GUI thread only).
    void registerPane(QObject* owner, PaneObserver observer);
    void unregisterPane(QObject* owner);
    [[nodiscard]] bool hasRegisteredPanes() const;
    void addHistoryObserver(QObject* context, std::function<void()> callback);
    void notifyAvailabilityChanged();
    void rescanPanesForDirectories(const QSet<QString>& directories);

    // Operation admission & active drag/transfer tracking (GUI thread only).
    [[nodiscard]] bool hasPendingOperations() const;
    [[nodiscard]] bool hasActiveImageOperation() const;
    [[nodiscard]] bool conflictsWithActiveOperations(const QStringList& paths) const;
    void setImageOperationPaths(QStringList paths);
    void clearImageOperationPaths();
    quint64 beginTransfer(QStringList affectedPaths);
    void endTransfer(quint64 transferId);

    [[nodiscard]] const QStringList& activeFileDragPaths() const { return activeFileDragPaths_; }
    void setActiveFileDragPaths(QStringList paths) { activeFileDragPaths_ = std::move(paths); }
    QStringList& activeFileDragPathsRef() { return activeFileDragPaths_; }

    // Global Undo/Redo queries & recording.
    [[nodiscard]] bool canUndo() const;
    [[nodiscard]] bool canRedo() const;
    void recordUndo(FileUndoKind kind, FileUndoItems items);

    // Unified Undo/Redo executor shared by BrowseController panes and StandaloneViewer.
    struct HistoryApplyOptions {
        bool redo = false;
        ImageLoader* loader = nullptr;
        QObject* receiver = nullptr;
        QThreadPool* preferredPool = nullptr;
        std::function<void(const QStringList&, const QString&)> onStarted;
        std::function<void()> onOperationFinished;
        std::function<void(const FileHistoryResult&)> onCompleted;
        std::function<void(const QString&, const QString&)> onFolderRelocated;
        std::function<void(const QString&, const QString&)> onFileMoved;
        std::function<void(const QString&, const QString&)> onFilePathUndone;
    };
    bool applyHistory(HistoryApplyOptions options);

    // Tracked file mutation helpers used across Browse / Compare / FullScreen / Viewer.
    QString applyImageEdit(const QString& path, const std::optional<RawImageParameters>& loadedRaw,
                           const std::function<QString()>& work);
    bool renameFileWithUndo(const QString& source, const QString& destination, QString& error);
    int trashFilesWithUndo(const QStringList& paths, QStringList& errors);
    static int trashFilesOnly(const QStringList& paths, QStringList& errors, FileUndoItems& outItems);

    // Pure reusable file-edit helpers.
    [[nodiscard]] static QString transformInProgressMessage();
    [[nodiscard]] static QString resizeDimensionsError();
    [[nodiscard]] static QString rawParametersRequiredError();
    [[nodiscard]] static QString undoOperationName(FileUndoKind kind);
    [[nodiscard]] static std::optional<RawImageParameters> transformRawParameters(
        const QString& path, const std::optional<RawImageParameters>& loaded);
    [[nodiscard]] static QHash<QString, std::optional<RawImageParameters>> loadedRawParameters(
        ImageLoader* loader, const QStringList& paths);
    [[nodiscard]] static QString resizeTargetError(const QSize& size,
                                                   const std::optional<RawImageParameters>& raw);
    [[nodiscard]] static QString resizeImage(const QString& path, const QSize& size,
                                             const std::optional<RawImageParameters>& raw);
    [[nodiscard]] static QString runTrackedEdit(const QString& path, bool restoringOriginal,
                                                const std::optional<RawImageParameters>& loadedRaw,
                                                const std::function<QString()>& work,
                                                FileUndoItems& batch);
    [[nodiscard]] static FileUndoItem makeNewFolderUndo(const QString& path,
                                                        const QDateTime& created);
    [[nodiscard]] static FileUndoItem makeTransferUndo(const FileTransferPaths& entry, bool move,
                                                       const QVector<TrashedFile>& replaced);

    [[nodiscard]] static std::shared_ptr<QThreadPool> sharedHistoryPool();
    static void shutdownPools();

  private:
    FileOperationsService() = default;

    struct GlobalHistoryObserver {
        QPointer<QObject> context;
        std::function<void()> notify;
    };

    struct UndoOperation {
        quint64 id = 0;
        FileUndoKind kind = FileUndoKind::ImageEdit;
        FileUndoItems items;
    };

    static constexpr std::size_t kMaximumUndoSteps = 20;

    QVector<GlobalHistoryObserver> historyObservers_;
    QVector<PaneObserver> paneObservers_;
    QStringList imageOperationPaths_;
    QStringList activeFileDragPaths_;
    QHash<quint64, QStringList> transfersInProgress_;
    std::deque<UndoOperation> undoHistory_;
    std::deque<UndoOperation> redoHistory_;
    quint64 undoSerial_ = 0;
    quint64 transferSerial_ = 0;
};

} // namespace mvpview
