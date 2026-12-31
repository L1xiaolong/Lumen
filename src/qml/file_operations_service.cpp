#include "qml/file_operations_service.h"

#include "core/platform_path.h"
#include "diagnostics/diagnostics.h"
#include "io/image_edit_snapshot.h"
#include "io/image_loader.h"
#include "io/image_transformer.h"
#include "io/raw_preset_store.h"
#include "io/single_file_rename.h"
#include "qml/file_catalog_bus.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <exception>
#include <mutex>
#include <new>
#include <utility>

namespace mvpview {
namespace {

constexpr int kMaximumResizeDimension = 100'000;

struct ManagedHistoryPoolState {
    std::mutex mutex;
    std::shared_ptr<QThreadPool> pool;
    QCoreApplication* owner = nullptr;
    bool shuttingDown = false;
};

ManagedHistoryPoolState& historyPoolState() {
    static ManagedHistoryPoolState state;
    return state;
}

} // namespace

FileOperationsService& FileOperationsService::instance() {
    static FileOperationsService service;
    return service;
}

void FileOperationsService::shutdownPools() {
    std::shared_ptr<QThreadPool> pool;
    {
        auto& state = historyPoolState();
        std::lock_guard lock(state.mutex);
        state.shuttingDown = true;
        pool = std::move(state.pool);
    }
    if (pool) {
        pool->clear();
        pool->waitForDone();
    }
}

std::shared_ptr<QThreadPool> FileOperationsService::sharedHistoryPool() {
    auto* app = QCoreApplication::instance();
    if (!app) return {};
    auto& state = historyPoolState();
    std::lock_guard lock(state.mutex);
    if (state.owner != app) {
        state.owner = app;
        state.shuttingDown = false;
        state.pool.reset();
        QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] {
            FileOperationsService::shutdownPools();
        });
        qAddPostRoutine(FileOperationsService::shutdownPools);
    }
    if (state.shuttingDown) return {};
    if (!state.pool) {
        state.pool = std::make_shared<QThreadPool>();
        state.pool->setMaxThreadCount(1);
        state.pool->setExpiryTimeout(10'000);
    }
    return state.pool;
}

void FileOperationsService::registerPane(QObject* owner, PaneObserver observer) {
    if (!owner) return;
    unregisterPane(owner);
    observer.owner = owner;
    paneObservers_.append(std::move(observer));
}

void FileOperationsService::unregisterPane(QObject* owner) {
    const bool hadPanes = !paneObservers_.isEmpty();
    paneObservers_.erase(
        std::remove_if(paneObservers_.begin(), paneObservers_.end(),
                       [owner](const PaneObserver& entry) {
                           return !entry.owner || entry.owner == owner;
                       }),
        paneObservers_.end());
    historyObservers_.erase(
        std::remove_if(historyObservers_.begin(), historyObservers_.end(),
                       [](const GlobalHistoryObserver& entry) { return !entry.context; }),
        historyObservers_.end());
    if (hadPanes && paneObservers_.isEmpty() && historyObservers_.isEmpty()) {
        undoHistory_.clear();
        redoHistory_.clear();
    }
}

bool FileOperationsService::hasRegisteredPanes() const {
    return std::any_of(paneObservers_.cbegin(), paneObservers_.cend(),
                       [](const PaneObserver& entry) { return entry.owner != nullptr; });
}

void FileOperationsService::addHistoryObserver(QObject* context, std::function<void()> callback) {
    if (!context || !callback) return;
    historyObservers_.append({context, std::move(callback)});
}

void FileOperationsService::notifyAvailabilityChanged() {
    const auto panes = paneObservers_;
    for (const auto& pane : panes) {
        if (pane.owner && pane.notifySelectionChanged) pane.notifySelectionChanged();
    }
    historyObservers_.erase(
        std::remove_if(historyObservers_.begin(), historyObservers_.end(),
                       [](const GlobalHistoryObserver& entry) { return !entry.context; }),
        historyObservers_.end());
    const auto observers = historyObservers_;
    for (const auto& observer : observers) {
        if (observer.context && observer.notify) observer.notify();
    }
}

void FileOperationsService::rescanPanesForDirectories(const QSet<QString>& directories) {
    const auto panes = paneObservers_;
    for (const auto& pane : panes) {
        if (pane.owner && pane.currentDirectory && pane.rescanCurrentDirectory &&
            directories.contains(pane.currentDirectory())) {
            pane.rescanCurrentDirectory();
        }
    }
}

bool FileOperationsService::hasPendingOperations() const {
    return !imageOperationPaths_.isEmpty() || !transfersInProgress_.isEmpty();
}

bool FileOperationsService::hasActiveImageOperation() const {
    return !imageOperationPaths_.isEmpty();
}

bool FileOperationsService::conflictsWithActiveOperations(const QStringList& paths) const {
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
    if (intersects(imageOperationPaths_)) return true;
    return std::any_of(transfersInProgress_.cbegin(), transfersInProgress_.cend(), intersects);
}

void FileOperationsService::setImageOperationPaths(QStringList paths) {
    imageOperationPaths_ = std::move(paths);
}

void FileOperationsService::clearImageOperationPaths() {
    imageOperationPaths_.clear();
}

quint64 FileOperationsService::beginTransfer(QStringList affectedPaths) {
    const quint64 id = ++transferSerial_;
    transfersInProgress_.insert(id, std::move(affectedPaths));
    return id;
}

void FileOperationsService::endTransfer(quint64 transferId) {
    if (transferId != 0) transfersInProgress_.remove(transferId);
}

bool FileOperationsService::canUndo() const {
    return !hasPendingOperations() && !undoHistory_.empty();
}

bool FileOperationsService::canRedo() const {
    return !hasPendingOperations() && !redoHistory_.empty();
}

void FileOperationsService::recordUndo(FileUndoKind kind, FileUndoItems items) {
    if (items.isEmpty()) return;
    redoHistory_.clear();
    undoHistory_.push_back({++undoSerial_, kind, std::move(items)});
    if (undoHistory_.size() > kMaximumUndoSteps) undoHistory_.pop_front();
    notifyAvailabilityChanged();
}

bool FileOperationsService::applyHistory(HistoryApplyOptions options) {
    if (!options.loader || (options.redo ? !canRedo() : !canUndo())) return false;
    const auto operation = (options.redo ? redoHistory_ : undoHistory_).back();
    QStringList paths;
    for (const auto& item : operation.items) {
        if (!item.path.isEmpty()) paths.append(item.path);
        if (!item.originalPath.isEmpty() && item.originalPath != item.path) {
            paths.append(item.originalPath);
        }
        for (const auto& pair : item.renames) paths << pair.first << pair.second;
    }
    QHash<QString, std::optional<RawImageParameters>> raw;
    if (operation.kind == FileUndoKind::ImageEdit) {
        raw = loadedRawParameters(options.loader, paths);
    }
    const QString name = undoOperationName(operation.kind);
    if (options.onStarted) {
        const QString status = (options.redo
                                    ? QCoreApplication::translate("mvpview::BrowseController", "Redoing %1…")
                                    : QCoreApplication::translate("mvpview::BrowseController", "Undoing %1…"))
                                   .arg(name);
        options.onStarted(paths, status);
    } else {
        imageOperationPaths_ = std::move(paths);
        notifyAvailabilityChanged();
    }

    const QPointer<ImageLoader> safeLoader(options.loader);
    const QPointer<QObject> safeReceiver(options.receiver);
    std::shared_ptr<QThreadPool> fallbackPool;
    QThreadPool* targetPool = options.preferredPool;
    if (!targetPool) {
        fallbackPool = sharedHistoryPool();
        targetPool = fallbackPool.get();
    }
    if (!targetPool) {
        if (options.onOperationFinished) options.onOperationFinished();
        else clearImageOperationPaths();
        notifyAvailabilityChanged();
        return false;
    }

    targetPool->start([this, operation, name, redo = options.redo, raw = std::move(raw),
                       safeLoader, safeReceiver,
                       onOperationFinished = std::move(options.onOperationFinished),
                       onCompleted = std::move(options.onCompleted),
                       onFolderRelocated = std::move(options.onFolderRelocated),
                       onFileMoved = std::move(options.onFileMoved),
                       onFilePathUndone = std::move(options.onFilePathUndone)]() mutable {
        FileUndoItems failed;
        FileUndoItems restored;
        QStringList errors;
        bool parentFailed = false;
        for (auto item : operation.items) {
            if (parentFailed) {
                failed.append(std::move(item));
                continue;
            }
            QString error;
            try {
                error = item.reverse();
            } catch (const std::exception&) {
                error = QCoreApplication::translate("mvpview::BrowseController",
                                                    "The operation could not be undone.");
            }
            if (error.isEmpty()) {
                restored.append(std::move(item));
            } else {
                // A failed folder recreation must not redirect a grouped move
                // into an unrelated directory that now occupies the same name.
                parentFailed =
                    redo && operation.kind == FileUndoKind::Move && item.originalPath.isEmpty();
                const QString path = item.path.isEmpty() ? item.originalPath : item.path;
                errors.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
                failed.append(std::move(item));
            }
        }
        auto* app = QCoreApplication::instance();
        if (!app) return;
        QMetaObject::invokeMethod(
            app,
            [this, id = operation.id, kind = operation.kind, name, redo, raw = std::move(raw),
             safeLoader, safeReceiver, onOperationFinished = std::move(onOperationFinished),
             onCompleted = std::move(onCompleted),
             onFolderRelocated = std::move(onFolderRelocated),
             onFileMoved = std::move(onFileMoved),
             onFilePathUndone = std::move(onFilePathUndone),
             failed = std::move(failed), restored = std::move(restored),
             errors = std::move(errors)]() mutable {
                auto& history = redo ? redoHistory_ : undoHistory_;
                auto& opposite = redo ? undoHistory_ : redoHistory_;
                const auto entry = std::find_if(history.begin(), history.end(),
                                                [id](const auto& item) { return item.id == id; });
                const bool current = entry != history.end() && entry == std::prev(history.end());
                if (entry != history.end()) {
                    if (failed.isEmpty()) history.erase(entry);
                    else entry->items = std::move(failed);
                }
                if (safeReceiver && onOperationFinished) onOperationFinished();
                else clearImageOperationPaths();

                FileHistoryResult result;
                result.failed = !errors.isEmpty();
                result.imageEdit = kind == FileUndoKind::ImageEdit;
                if (result.imageEdit) {
                    for (auto& item : restored) {
                        if (safeLoader) safeLoader->setRawParameters(item.path, item.loadedRaw);
                        item.loadedRaw = raw.value(item.path);
                        result.editedPaths.append(item.path);
                    }
                    if (!result.editedPaths.isEmpty()) {
                        if (safeLoader) safeLoader->invalidatePaths(result.editedPaths);
                        const auto panes = paneObservers_;
                        for (const auto& pane : panes) {
                            if (pane.owner && pane.refreshTransformedPaths) {
                                pane.refreshTransformedPaths(result.editedPaths);
                            }
                        }
                        for (const QString& editedPath : std::as_const(result.editedPaths)) {
                            FileCatalogBus::instance().publishEdited(editedPath);
                        }
                    }
                } else if (!restored.isEmpty()) {
                    QStringList affected;
                    QSet<QString> directories;
                    QVector<QPair<QString, QString>> changes;
                    for (const auto& item : restored) {
                        if (item.directory) {
                            const auto& before = redo ? item.originalPath : item.path;
                            const auto& after = redo ? item.path : item.originalPath;
                            if (!before.isEmpty() && after.isEmpty() && !QFileInfo(before).isDir()) {
                                if (safeReceiver && onFolderRelocated) {
                                    onFolderRelocated(before, {});
                                } else {
                                    const auto panes = paneObservers_;
                                    for (const auto& pane : panes) {
                                        if (pane.owner && pane.notifyFolderRelocated) {
                                            pane.notifyFolderRelocated(before, {});
                                        }
                                    }
                                }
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
                        if (redo && (kind == FileUndoKind::Move || kind == FileUndoKind::Trash) &&
                            !pair.first.isEmpty() && !QFileInfo(pair.second).isDir()) {
                            if (safeReceiver && onFileMoved) onFileMoved(pair.first, pair.second);
                            if (pair.second.isEmpty()) {
                                FileCatalogBus::instance().publishRemoved(pair.first);
                            } else {
                                FileCatalogBus::instance().publishMoved(pair.first, pair.second);
                            }
                        }
                        if (safeReceiver && onFilePathUndone) {
                            onFilePathUndone(pair.first, pair.second);
                        }
                        FileCatalogBus::instance().publishUndone(pair.first, pair.second);
                    }
                    rescanPanesForDirectories(directories);
                }

                int count = 0;
                for (const auto& item : restored) {
                    if (kind == FileUndoKind::Move && item.originalPath.isEmpty() &&
                        restored.size() > 1) {
                        continue;
                    }
                    count += item.renames.isEmpty() ? 1 : static_cast<int>(item.renames.size());
                }
                if (current && count) {
                    // A grouped move removes its new directory last and recreates it first.
                    std::reverse(restored.begin(), restored.end());
                    opposite.push_back({++undoSerial_, kind, std::move(restored)});
                    if (opposite.size() > kMaximumUndoSteps) opposite.pop_front();
                }

                const QString summary =
                    redo ? QCoreApplication::translate("mvpview::BrowseController",
                                                       "Redid %1 for %n item(s)", nullptr, count)
                               .arg(name)
                         : QCoreApplication::translate("mvpview::BrowseController",
                                                       "Undid %1 for %n item(s)", nullptr, count)
                               .arg(name);
                result.message = errors.isEmpty()
                                     ? summary
                                     : QCoreApplication::translate("mvpview::BrowseController",
                                                                   "%1 · %2 failed · %3")
                                           .arg(summary)
                                           .arg(errors.size())
                                           .arg(errors.first());
                notifyAvailabilityChanged();
                if (safeReceiver && onCompleted) onCompleted(result);
            },
            Qt::QueuedConnection);
    });
    return true;
}

QString FileOperationsService::applyImageEdit(
    const QString& path, const std::optional<RawImageParameters>& loadedRaw,
    const std::function<QString()>& work) {
    if (hasPendingOperations()) return transformInProgressMessage();
    FileUndoItems batch;
    const QString error = runTrackedEdit(path, false, loadedRaw, work, batch);
    recordUndo(FileUndoKind::ImageEdit, std::move(batch));
    return error;
}

bool FileOperationsService::renameFileWithUndo(const QString& source, const QString& destination,
                                               QString& error) {
    if (conflictsWithActiveOperations({source, destination})) {
        error = transformInProgressMessage();
        return false;
    }
    if (!SingleFileRename::execute(source, destination, &error)) return false;
    recordUndo(
        FileUndoKind::Rename,
        {{destination, source,
          [from = destination, to = source,
           snapshot = captureFileUndoState(destination)]() mutable {
              if (!snapshot || captureFileUndoState(from) != snapshot) {
                  return QCoreApplication::translate(
                      "FileOperations", "The moved item has changed or is no longer available.");
              }
              QString failure;
              if (SingleFileRename::execute(from, to, &failure)) std::swap(from, to);
              return failure;
          },
          {}}});
    return true;
}

int FileOperationsService::trashFilesOnly(const QStringList& paths, QStringList& errors,
                                          FileUndoItems& outItems) {
    for (const QString& path : paths) {
        auto trashed = trashItem(path, errors);
        if (trashed.isEmpty()) continue;
        const bool directory = trashed.first().trashEntry.isDir();
        outItems.append({{}, path,
                         [path, saved = std::move(trashed), restored = false]() mutable {
                             if (!restored) {
                                 const auto error = restoreTrashedItem(saved);
                                 if (error.isEmpty()) restored = true;
                                 return error;
                             }
                             for (const auto& item : saved) {
                                 const QFileInfo current(item.originalPath);
                                 if (current.isSymLink() || !current.exists() ||
                                     current.birthTime() != item.trashEntry.birthTime() ||
                                     current.lastModified() != item.trashEntry.lastModified() ||
                                     current.size() != item.trashEntry.size()) {
                                     return QCoreApplication::translate(
                                         "FileOperations", "The restored item has changed.");
                                 }
                             }
                             QStringList failures;
                             auto next = trashItem(path, failures);
                             if (!failures.isEmpty()) {
                                 if (!next.isEmpty()) failures.append(restoreTrashedItem(next));
                                 return failures.join(QLatin1Char('\n'));
                             }
                             saved = std::move(next);
                             restored = false;
                             return QString{};
                         },
                         {}, {}, directory});
    }
    return static_cast<int>(outItems.size());
}

int FileOperationsService::trashFilesWithUndo(const QStringList& paths, QStringList& errors) {
    if (conflictsWithActiveOperations(paths)) {
        errors.append(transformInProgressMessage());
        return 0;
    }
    FileUndoItems items;
    const int count = trashFilesOnly(paths, errors, items);
    recordUndo(FileUndoKind::Trash, std::move(items));
    return count;
}

QString FileOperationsService::transformInProgressMessage() {
    return QCoreApplication::translate("FileOperations",
                                       "A file operation is in progress. Please wait.");
}

QString FileOperationsService::resizeDimensionsError() {
    return QCoreApplication::translate("FileOperations",
                                       "Enter dimensions between 1 and 100,000 pixels.");
}

QString FileOperationsService::rawParametersRequiredError() {
    return QCoreApplication::translate("FileOperations",
                                       "Configure the RAW/YUV dimensions and pixel format first.");
}

QString FileOperationsService::undoOperationName(FileUndoKind kind) {
    switch (kind) {
    case FileUndoKind::ImageEdit:
        return QCoreApplication::translate("mvpview::BrowseController", "Image edit");
    case FileUndoKind::Rename:
        return QCoreApplication::translate("mvpview::BrowseController", "Rename");
    case FileUndoKind::Move:
        return QCoreApplication::translate("mvpview::BrowseController", "Move");
    case FileUndoKind::Copy:
        return QCoreApplication::translate("mvpview::BrowseController", "Copy");
    case FileUndoKind::NewFolder:
        return QCoreApplication::translate("mvpview::BrowseController", "New folder");
    case FileUndoKind::Trash:
        return QCoreApplication::translate("mvpview::BrowseController", "Move to Trash");
    }
    return {};
}

std::optional<RawImageParameters> FileOperationsService::transformRawParameters(
    const QString& path, const std::optional<RawImageParameters>& loaded) {
    if (loaded || !RawPresetStore::isHeaderlessImage(path)) return loaded;
    return RawPresetStore::resolveForFile(QFileInfo(path));
}

QHash<QString, std::optional<RawImageParameters>> FileOperationsService::loadedRawParameters(
    ImageLoader* loader, const QStringList& paths) {
    QHash<QString, std::optional<RawImageParameters>> parameters;
    if (!loader) return parameters;
    for (const QString& path : paths) {
        if (const auto raw = loader->rawParameters(path)) parameters.insert(path, raw);
    }
    return parameters;
}

QString FileOperationsService::resizeTargetError(const QSize& size,
                                                 const std::optional<RawImageParameters>& raw) {
    if (size.isEmpty() || size.width() > kMaximumResizeDimension ||
        size.height() > kMaximumResizeDimension) {
        return resizeDimensionsError();
    }
    if (raw && raw->isYuv() && (size.width() % 2 != 0 || size.height() % 2 != 0)) {
        return QCoreApplication::translate("FileOperations",
                                           "YUV 4:2:0 output dimensions must be even.");
    }
    if (raw && !raw->isYuv()) {
        const int alignment = bayerSampleBlockSize(raw->bayerSampling) * 2;
        if (size.width() < alignment || size.height() < alignment ||
            size.width() % alignment != 0 || size.height() % alignment != 0) {
            return QCoreApplication::translate(
                       "FileOperations", "Bayer RAW output dimensions must be multiples of %1.")
                .arg(alignment);
        }
    }
    return {};
}

QString FileOperationsService::resizeImage(const QString& path, const QSize& size,
                                           const std::optional<RawImageParameters>& raw) {
    QJsonObject context{{"operation", diagnostics::operationId()},
                        {"file", diagnostics::fileId(path)},
                        {"width", size.width()},
                        {"height", size.height()}};
    diagnostics::event(diagnostics::Level::Info, diagnostics::files(), QStringLiteral("resize.begin"),
                       context, true);
    const QString error = ImageTransformer::resize(path, size, raw);
    if (!error.isEmpty()) context.insert(QStringLiteral("reason"), error);
    diagnostics::event(error.isEmpty() ? diagnostics::Level::Info : diagnostics::Level::Error,
                       diagnostics::files(),
                       error.isEmpty() ? QStringLiteral("resize.complete")
                                       : QStringLiteral("resize.failed"),
                       context, true);
    return error;
}

QString FileOperationsService::runTrackedEdit(const QString& path, bool restoringOriginal,
                                              const std::optional<RawImageParameters>& loadedRaw,
                                              const std::function<QString()>& work,
                                              FileUndoItems& batch) {
    QString error;
    std::shared_ptr<ImageEditSnapshot> snapshot;
    try {
        snapshot = ImageEditSnapshot::capture(path, restoringOriginal, error);
        if (snapshot) error = work();
    } catch (const std::bad_alloc&) {
        error = QCoreApplication::translate(
            "FileOperations",
            "Not enough memory to process the image. Close other images and try again.");
    } catch (const std::exception&) {
        error = QCoreApplication::translate(
            "FileOperations", "Image processing failed. Reopen the image and try again.");
    }
    if (snapshot && snapshot->recordEditedState(error.isEmpty())) {
        batch.append({path, path,
                      [snapshot = std::move(snapshot)]() mutable {
                          QString failure;
                          auto opposite =
                              ImageEditSnapshot::capture(snapshot->path(), true, failure);
                          if (!opposite) return failure;
                          failure = snapshot->undo();
                          if (failure.isEmpty()) {
                              opposite->recordEditedState(true);
                              snapshot = std::move(opposite);
                          }
                          return failure;
                      },
                      loadedRaw});
    }
    return error;
}

FileUndoItem FileOperationsService::makeNewFolderUndo(const QString& path,
                                                      const QDateTime& created) {
    return {path, {},
            [path, birth = created, removed = false]() mutable {
                if (removed) {
                    if (!QDir().mkdir(path)) {
                        return QCoreApplication::translate("FileOperations",
                                                           "Could not recreate %1.")
                            .arg(path);
                    }
                    birth = QFileInfo(path).birthTime();
                    removed = false;
                    return QString{};
                }
                const QFileInfo folder(path);
                if (folder.isDir() && !folder.isSymLink() &&
                    (!birth.isValid() || folder.birthTime() == birth) && QDir().rmdir(path)) {
                    removed = true;
                    return QString{};
                }
                return QCoreApplication::translate(
                    "FileOperations",
                    "The new folder has changed, is not empty, or is unavailable.");
            },
            {}, {}, true};
}

FileUndoItem FileOperationsService::makeTransferUndo(const FileTransferPaths& entry, bool move,
                                                     const QVector<TrashedFile>& replaced) {
    const auto& [source, destination] = entry;
    const bool directory = QFileInfo(destination).isDir();
    const bool verifyChildren = directory && !move;
    auto reverse = [entry, move, backup = replaced, verifyChildren,
                    snapshot = captureFileUndoState(destination, verifyChildren),
                    copy = QVector<TrashedFile>{}, previous = FileUndoState{},
                    redo = false]() mutable {
        const auto& [from, to] = entry;
        const QString current = redo ? from : to;
        const QString next = redo ? to : from;
        const auto changed = [] {
            return QCoreApplication::translate(
                "FileOperations", "The moved item has changed or is no longer available.");
        };
        if ((move || !redo) &&
            (!snapshot || captureFileUndoState(current, verifyChildren) != snapshot)) {
            return changed();
        }
        auto save = [](const QString& path, QVector<TrashedFile>& saved) {
            QStringList errors;
            auto trashed = trashItem(path, errors);
            if (errors.isEmpty() && !trashed.isEmpty()) saved = std::move(trashed);
            else {
                if (!trashed.isEmpty()) errors.append(restoreTrashedItem(trashed));
                if (errors.isEmpty()) {
                    errors.append(QCoreApplication::translate("FileOperations",
                                                              "Could not move %1 to Trash.")
                                      .arg(path));
                }
            }
            return errors.join(QLatin1Char('\n'));
        };
        if (redo && !backup.isEmpty()) {
            if (!previous || captureFileUndoState(to, true) != previous) return changed();
            const auto error = save(to, backup);
            if (!error.isEmpty()) return error;
        }
        QString error = move ? FileTransferOperation::moveExact(current, next)
                             : redo ? restoreTrashedItem(copy)
                                    : save(to, copy);
        if (!error.isEmpty()) {
            if (redo && !backup.isEmpty()) error += QLatin1Char(' ') + restoreTrashedItem(backup);
            return error;
        }
        if (!redo && !backup.isEmpty()) {
            error = restoreTrashedItem(backup);
            if (!error.isEmpty()) {
                error += QLatin1Char(' ') +
                         (move ? FileTransferOperation::moveExact(from, to)
                               : restoreTrashedItem(copy));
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

} // namespace mvpview
