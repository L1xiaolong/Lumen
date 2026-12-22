#include "qml/file_catalog_bus.h"
#include "qml/standalone_viewer.h"

#include "core/platform_path.h"
#include "diagnostics/diagnostics.h"
#include "io/supported_image_formats.h"
#include "platform/platform_services.h"
#include "qml/app_settings.h"
#include "qml/file_operations_service.h"
#include "qml/launch_intent.h"

#include <QCursor>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QScreen>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace mvpview {
namespace {

constexpr QLatin1StringView viewerWindowResource("qrc:/MvpViewQml/ViewerWindow.qml");

void viewerStartupEvent(const QString& event) {
    const auto timing = diagnostics::startupContext();
    diagnostics::event(diagnostics::Level::Info, diagnostics::startup(), event, timing, false);
    if (qEnvironmentVariableIsSet("LUMEN_STARTUP_TRACE"))
        qInfo().noquote() << event << timing.value(QStringLiteral("elapsedMs")).toInt() << "ms";
}

bool sameLocalPath(const QString& left, const QString& right) {
    return PlatformPath::samePath(left, right);
}

} // namespace

#ifdef Q_OS_WIN
// Track external renames of the currently viewed file via overlapped ReadDirectoryChangesW
// on its parent folder rather than keeping an open file handle to the image itself.
struct StandaloneViewer::WatchedDirectory {
    QString directory;
    HANDLE handle = INVALID_HANDLE_VALUE;
    OVERLAPPED overlapped{};
    bool pending = false;
    alignas(DWORD) std::array<std::byte, 16 * 1024> buffer{};
    QHash<QString, QString> renamedFiles;

    explicit WatchedDirectory(const QString& dir) : directory(PlatformPath::normalizePath(dir)) {
        const QString native = PlatformPath::toWin32LongPath(directory);
        handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),
                             FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            arm();
        }
    }

    ~WatchedDirectory() {
        if (handle != INVALID_HANDLE_VALUE) {
            CancelIoEx(handle, &overlapped);
            CloseHandle(handle);
        }
        if (overlapped.hEvent) CloseHandle(overlapped.hEvent);
    }

    void arm() {
        if (handle == INVALID_HANDLE_VALUE || !overlapped.hEvent || pending) return;
        ResetEvent(overlapped.hEvent);
        DWORD unused = 0;
        pending = ReadDirectoryChangesW(handle, buffer.data(), static_cast<DWORD>(buffer.size()),
                                        FALSE, FILE_NOTIFY_CHANGE_FILE_NAME, &unused,
                                        &overlapped, nullptr) != 0;
    }

    void pollChanges() {
        if (handle == INVALID_HANDLE_VALUE || !pending) return;
        DWORD bytes = 0;
        if (!GetOverlappedResult(handle, &overlapped, &bytes, FALSE)) {
            if (GetLastError() != ERROR_IO_INCOMPLETE) {
                pending = false;
                arm();
            }
            return;
        }
        pending = false;
        if (bytes > 0) {
            QString pendingOld;
            const auto* cursor = buffer.data();
            const auto* end = buffer.data() + bytes;
            while (cursor < end) {
                const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(cursor);
                const QString name = QString::fromWCharArray(
                    info->FileName, static_cast<int>(info->FileNameLength / sizeof(WCHAR)));
                if (info->Action == FILE_ACTION_RENAMED_OLD_NAME) {
                    pendingOld = name;
                } else if (info->Action == FILE_ACTION_RENAMED_NEW_NAME && !pendingOld.isEmpty()) {
                    const QString oldPath = QDir(directory).filePath(pendingOld);
                    const QString newPath = QDir(directory).filePath(name);
                    renamedFiles.insert(PlatformPath::canonicalKey(oldPath),
                                        PlatformPath::normalizePath(newPath));
                    pendingOld.clear();
                }
                if (info->NextEntryOffset == 0) break;
                cursor += info->NextEntryOffset;
            }
        }
        arm();
    }

    QString takeRenamedPath(const QString& originalPath) {
        pollChanges();
        QString current = PlatformPath::normalizePath(originalPath);
        QString resolved;
        for (int hops = 0; hops < 8; ++hops) {
            const QString key = PlatformPath::canonicalKey(current);
            const auto it = renamedFiles.find(key);
            if (it == renamedFiles.end()) break;
            resolved = it.value();
            renamedFiles.erase(it);
            current = resolved;
        }
        return resolved;
    }
};
#endif

StandaloneViewer::StandaloneViewer(QQmlApplicationEngine& engine, ImageLoader* loader,
                                   AppSettings& settings)
    : engine_(engine), loader_(loader), settings_(settings), controller_(loader), properties_(loader),
      rawParameters_(loader), clipboard_(loader) {
    siblingRefreshTimer_.setSingleShot(true);
    connect(&siblingRefreshTimer_, &QTimer::timeout, this, &StandaloneViewer::scanSiblings);
    connect(&siblingWatcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& dir) {
        if (sameLocalPath(dir, scannedDirectory_)) scheduleSiblingScan();
    });
    FileOperationsService::instance().addHistoryObserver(this, [this] { emit undoStateChanged(); });
    connect(&settings, &AppSettings::languageChanged,
            &properties_, &ImagePropertiesController::retranslate);
    connect(&settings, &AppSettings::colorDisplayChanged, &controller_, &FullScreenController::reload);
    auto& bus = FileCatalogBus::instance();
    connect(&bus, &FileCatalogBus::fileMoved, this, &StandaloneViewer::applyFileMove);
    connect(&bus, &FileCatalogBus::fileRemoved, this, [this](const QString& path) {
        applyFileMove(path, {});
    });
    connect(&bus, &FileCatalogBus::fileEdited, this, &StandaloneViewer::reloadIfCurrent);
    connect(&bus, &FileCatalogBus::fileUndone, this, &StandaloneViewer::applyFileUndo);
    connect(&controller_, &FullScreenController::closeRequested, this, &StandaloneViewer::close,
            Qt::QueuedConnection);
    connect(&controller_, &FullScreenController::filesystemChanged, this,
            &StandaloneViewer::scheduleSiblingScan);
    connect(&controller_, &FullScreenController::stateChanged, this, [this] {
        if (!firstPreviewReady_ && !controller_.loading() && controller_.imageSize().isValid() &&
            controller_.errorText().isEmpty()) {
            firstPreviewReady_ = true;
            viewerStartupEvent(QStringLiteral("viewer.preview_ready"));
        }
        if (initialImagePending_) {
            if (controller_.rawParametersRequired() || !controller_.errorText().isEmpty()) {
                emit startupPreviewCancelled();
                startSiblingDiscovery();
            }
        } else {
            updateSiblingWatch();
        }
    });
    connect(&scanner_, &DirectoryScanner::scanFinished, this,
            [this](const QString& directory, const QVector<ImageFileRecord>& files, quint64 generation) {
        if (!includeSiblings_ || generation != scanGeneration_ || controller_.currentPath().isEmpty() ||
            !sameLocalPath(directory, scannedDirectory_)) {
            return;
        }
        QStringList paths;
        paths.reserve(files.size());
        for (const auto& file : files) paths.append(file.path);
        const QString current = controller_.currentPath();
        const bool currentPresent = std::any_of(paths.cbegin(), paths.cend(),
            [&current](const QString& entry) { return sameLocalPath(entry, current); });
        if (!currentPresent) {
            int next = controller_.currentIndex();
            bool replaceCurrent = !QFileInfo(current).isFile();
#ifdef Q_OS_WIN
            if (watchedDirectory_ && sameLocalPath(watchedDirectory_->directory, directory)) {
                const auto renamed = watchedDirectory_->takeRenamedPath(current);
                if (!renamed.isEmpty()) {
                    for (int i = 0; i < paths.size(); ++i) {
                        if (sameLocalPath(paths.at(i), renamed) && (replaceCurrent || sameLocalPath(current, renamed))) {
                            next = i;
                            replaceCurrent = true;
                            break;
                        }
                    }
                }
            }
#endif
            // open clamps the old ordinal to the nearest remaining image and
            // closes an empty session. Never append a vanished file to the list.
            if (replaceCurrent) {
                controller_.open(paths, next);
                return;
            }
        }
        controller_.replacePathsKeepingCurrent(std::move(paths));
        queueInitialNavigation(std::exchange(initialNavigation_, 0));
    });
}

StandaloneViewer::~StandaloneViewer() = default;

bool StandaloneViewer::isActive() const {
    return window_ && window_->isVisible();
}

bool StandaloneViewer::canUndoOperation() const {
    return FileOperationsService::instance().canUndo();
}

bool StandaloneViewer::canRedoOperation() const {
    return FileOperationsService::instance().canRedo();
}

void StandaloneViewer::setPresentationActive(bool active) {
    presentation_.setActive(active);
}

void StandaloneViewer::preloadWindow() {
    if (!window_ && !windowComponent_) {
        windowComponent_ = std::make_unique<QQmlComponent>(
            &engine_, QUrl(QString(viewerWindowResource)), QQmlComponent::Asynchronous);
    }
}

bool StandaloneViewer::open(const QStringList& paths, const QFileInfo& firstFile) {
    if (paths.isEmpty()) return false;
    const bool createWindow = !window_;
    if (createWindow && !firstImageDrawn_) viewerStartupEvent(QStringLiteral("viewer.open"));
    else if (!createWindow) QMetaObject::invokeMethod(window_.get(), "prepareForImages");

    initialImagePending_ = true;
    initialNavigation_ = 0;
    sessionImageDrawn_ = false;
    siblingRefreshTimer_.stop();
    scanner_.cancel();
    scanGeneration_ = 0;
    scannedDirectory_.clear();
    const bool includeSiblings = paths.size() == 1;
    if (includeSiblings_ != includeSiblings) {
        includeSiblings_ = includeSiblings;
        emit includeSiblingsChanged();
    }
    bool needsInitialSurfaceColor = false;
#ifdef Q_OS_MACOS
    auto* targetScreen = QGuiApplication::screenAt(QCursor::pos());
    if (!targetScreen) targetScreen = QGuiApplication::primaryScreen();
    needsInitialSurfaceColor = createWindow && settings_.displayColorSpace() == QStringLiteral("auto") &&
        QGuiApplication::allWindows().isEmpty() &&
        (!targetScreen || targetScreen != resolvedSurfaceScreen_.data());
#endif
    const auto startImage = [&] {
        controller_.open(paths, 0, firstFile);
        if (!firstImageDrawn_) viewerStartupEvent(QStringLiteral("viewer.image_requested"));
    };
    if (!needsInitialSurfaceColor) startImage();

    if (!window_) {
        if (windowComponent_ && windowComponent_->isLoading()) {
            // Reuse the in-flight asynchronous compilation started by preloadWindow()
            // instead of discarding it and re-parsing ViewerWindow.qml synchronously.
            QEventLoop waitLoop;
            const auto connection = connect(
                windowComponent_.get(), &QQmlComponent::statusChanged, &waitLoop,
                [&waitLoop](QQmlComponent::Status status) {
                    if (status != QQmlComponent::Loading) waitLoop.quit();
                });
            QTimer::singleShot(5000, &waitLoop, &QEventLoop::quit);
            if (windowComponent_->isLoading()) {
                waitLoop.exec(QEventLoop::ExcludeUserInputEvents);
            }
            disconnect(connection);
        }
    }
    if (!window_) {
        if (!windowComponent_ || !windowComponent_->isReady())
            windowComponent_ = std::make_unique<QQmlComponent>(&engine_, QUrl(QString(viewerWindowResource)));
        auto* object = windowComponent_->createWithInitialProperties({
            {QStringLiteral("host"), QVariant::fromValue(this)},
            {QStringLiteral("viewerController"), QVariant::fromValue(&controller_)},
            {QStringLiteral("viewerProperties"), QVariant::fromValue(&properties_)},
            {QStringLiteral("viewerRawParameters"), QVariant::fromValue(&rawParameters_)},
            {QStringLiteral("viewerClipboard"), QVariant::fromValue(&clipboard_)},
        });
        window_.reset(qobject_cast<QQuickWindow*>(object));
        if (!window_) {
            delete object;
            controller_.closeSession();
            qWarning().noquote() << windowComponent_->errorString();
            windowComponent_.reset();
            return false;
        }
        connect(window_.get(), &QWindow::visibleChanged, this, [this](bool visible) {
            presentation_.setActive(visible);
            emit activeChanged();
            if (visible) return;
            initialImagePending_ = false;
            siblingRefreshTimer_.stop();
            if (!siblingWatcher_.directories().isEmpty())
                siblingWatcher_.removePaths(siblingWatcher_.directories());
#ifdef Q_OS_WIN
            watchedDirectory_.reset();
#endif
            scanner_.cancel();
            scanGeneration_ = 0;
            scannedDirectory_.clear();
            controller_.closeSession();
            emit closed();
        });
        emit windowPreparing(window_.get());
        if (!firstImageDrawn_) viewerStartupEvent(QStringLiteral("viewer.qml_ready"));
    }

    if (!window_->isVisible()) {
#ifdef Q_OS_MACOS
        if (targetScreen) window_->setScreen(targetScreen);
#else
        if (auto* screen = QGuiApplication::screenAt(QCursor::pos())) window_->setScreen(screen);
#endif
        presentation_.prepare(window_.get());
        if (!firstImageDrawn_) viewerStartupEvent(QStringLiteral("viewer.surface_created"));
    }
    if (needsInitialSurfaceColor) {
        // Cocoa reports the display profile through the native window. Resolve it before
        // decoding so a first activation on a P3 screen does not invalidate an sRGB preview.
        settings_.setSurfaceColorSpace(window_->format().colorSpace());
#ifdef Q_OS_MACOS
        resolvedSurfaceScreen_ = window_->screen();
#endif
        startImage();
    }
#ifdef Q_OS_MACOS
    // AppKit calculates the zoomed rectangle from the current system bar policy.
    presentation_.setActive(true);
    window_->showMaximized();
#else
    window_->showFullScreen();
    presentation_.setActive(true);
#endif
    window_->raise();
    window_->requestActivate();
    if (!firstImageDrawn_) viewerStartupEvent(QStringLiteral("viewer.window_shown"));
    return true;
}

void StandaloneViewer::queueInitialNavigation(int steps) {
    if (!steps || controller_.panoramaEnabled()) return;
    if (includeSiblings_ && initialImagePending_) {
        initialNavigation_ = std::clamp(steps, -32, 32);
        return;
    }
    for (int i = 0; i < 32 && steps; ++i) {
        if (steps > 0 && controller_.canGoNext()) { controller_.showNext(); --steps; }
        else if (steps < 0 && controller_.canGoPrevious()) { controller_.showPrevious(); ++steps; }
        else break;
    }
}

void StandaloneViewer::reportImageDrawn() {
    if (!firstImageDrawn_) {
        firstImageDrawn_ = true;
        viewerStartupEvent(QStringLiteral("viewer.first_image_drawn"));
        emit firstImageDrawn();
    }
    if (!sessionImageDrawn_) {
        sessionImageDrawn_ = true;
        emit sessionImageDrawn();
    }
    startSiblingDiscovery();
}

void StandaloneViewer::startSiblingDiscovery() {
    if (!initialImagePending_) return;
    initialImagePending_ = false;
    // Start directory work on the next turn, after the canvas has submitted its first draw.
    siblingRefreshTimer_.start(0);
}

void StandaloneViewer::extendSystemSelection(QStringList& selection, const QStringList& additionalPaths) {
    const auto originalCount = selection.size();
    for (const auto& path : additionalPaths) {
        const auto duplicate = std::any_of(selection.cbegin(), selection.cend(),
            [&path](const QString& current) { return sameLocalPath(path, current); });
        if (!duplicate) selection.append(path);
    }
    if (selection.size() == originalCount) return;
    if (includeSiblings_) {
        includeSiblings_ = false;
        siblingRefreshTimer_.stop();
        scanner_.cancel();
        scanGeneration_ = 0;
        emit includeSiblingsChanged();
        updateSiblingWatch();
    }
    controller_.replacePathsKeepingCurrent(selection);
    queueInitialNavigation(std::exchange(initialNavigation_, 0));
}

void StandaloneViewer::updateSiblingWatch() {
    const QString current = controller_.currentPath();
    const QString target = includeSiblings_ && window_ && window_->isVisible() && !current.isEmpty()
        ? QFileInfo(current).absolutePath()
        : QString{};
    const QStringList watched = siblingWatcher_.directories();
#ifdef Q_OS_WIN
    if (target.isEmpty() || PlatformServices::isRemoteNetworkPath(target)) {
        watchedDirectory_.reset();
    } else if (!watchedDirectory_ || !sameLocalPath(watchedDirectory_->directory, target)) {
        watchedDirectory_ = std::make_unique<WatchedDirectory>(target);
    }
#endif
    if (target.isEmpty()) {
        if (!watched.isEmpty()) siblingWatcher_.removePaths(watched);
        return;
    }
    if (watched.size() == 1 && sameLocalPath(watched.constFirst(), target)) return;
    if (!watched.isEmpty()) siblingWatcher_.removePaths(watched);
    if (!PlatformServices::isRemoteNetworkPath(target) && QFileInfo(target).isDir())
        siblingWatcher_.addPath(target);
}

void StandaloneViewer::scheduleSiblingScan() {
    if (!includeSiblings_ || !window_ || !window_->isVisible() || controller_.currentPath().isEmpty())
        return;
    const QString dir = QFileInfo(controller_.currentPath()).absolutePath();
    if (PlatformServices::isRemoteNetworkPath(dir)) return;
    siblingRefreshTimer_.start(150);
}

void StandaloneViewer::scanSiblings() {
    if (!isActive() || initialImagePending_) return;
    updateSiblingWatch();
    if (!includeSiblings_ || controller_.currentPath().isEmpty()) return;
    const QString directory = QFileInfo(controller_.currentPath()).absolutePath();
    if (directory.isEmpty() || PlatformServices::isRemoteNetworkPath(directory)) return;
    scannedDirectory_ = directory;
    scanGeneration_ = scanner_.scanAsync(directory, DirectoryScanner::Contents::ImagesOnly);
}

bool StandaloneViewer::isRelevantPath(const QString& path) const {
    if (path.isEmpty() || controller_.currentPath().isEmpty()) return false;
    const QString currentDir = QFileInfo(controller_.currentPath()).absolutePath();
    if (sameLocalPath(QFileInfo(path).absolutePath(), currentDir)) return true;
    for (const auto& entry : controller_.paths()) {
        if (sameLocalPath(entry, path)) return true;
    }
    return false;
}

void StandaloneViewer::reloadIfCurrent(const QString& path) {
    if (sameLocalPath(controller_.currentPath(), path)) controller_.reload();
}

void StandaloneViewer::close() {
    if (!window_) return;
    if (settings_.keepViewerRunning()) window_->hide();
    else window_->close();
}

void StandaloneViewer::releaseForStandby() {
    if (!window_ || window_->isVisible()) return;
    properties_.clear();
    rawParameters_.clear();
    // Releasing the hidden window drops its Metal swapchain, scene graph, and
    // IOSurface drawables in standby. Keeping the compiled QQmlComponent avoids
    // reparsing QML and avoids macOS CAMetalLayer nextDrawable stalls on re-show.
    window_.reset();
}

void StandaloneViewer::applyFileMove(const QString& source, const QString& destination) {
    const bool relevant = isRelevantPath(source) || isRelevantPath(destination);
    if (!relevant) return;
    controller_.applyFileMove(source, destination);
    scheduleSiblingScan();
}

void StandaloneViewer::applyFileUndo(const QString& previousPath, const QString& restoredPath) {
    const bool relevant = isRelevantPath(previousPath) || isRelevantPath(restoredPath);
    if (!relevant) return;
    controller_.applyFileUndo(previousPath, restoredPath);
    scheduleSiblingScan();
}

void StandaloneViewer::undoOperation() { applyHistory(false); }
void StandaloneViewer::redoOperation() { applyHistory(true); }

void StandaloneViewer::applyHistory(bool redo) {
    const QPointer<StandaloneViewer> self(this);
    FileOperationsService::HistoryApplyOptions options;
    options.redo = redo;
    options.loader = loader_;
    options.receiver = this;
    options.onCompleted = [self](const FileHistoryResult& result) {
        if (!self) return;
        if (result.imageEdit) {
            for (const auto& path : result.editedPaths) self->reloadIfCurrent(path);
        } else {
            bool relevant = false;
            for (const auto& pair : result.pathChanges) {
                if (!self->isRelevantPath(pair.first) && !self->isRelevantPath(pair.second)) continue;
                relevant = true;
                self->controller_.applyFileUndo(pair.first, pair.second);
            }
            if (relevant) self->scheduleSiblingScan();
        }
        emit self->undoOperationFinished(result.message, result.failed);
    };
    FileOperationsService::instance().applyHistory(std::move(options));
}

void StandaloneViewer::openFiles(const QList<QUrl>& urls) {
    QStringList inputs{QStringLiteral("--viewer")};
    for (const auto& url : urls)
        if (url.isLocalFile()) inputs.append(url.toLocalFile());
    const auto intent = launchIntent(inputs);
    if (intent.valid) open(intent.paths, intent.firstFile);
}

QStringList StandaloneViewer::imageFilters() const {
    QStringList patterns;
    for (const auto& suffix : supportedImageSuffixes()) patterns.append(QStringLiteral("*.") + suffix);
    return {tr("Images (%1)").arg(patterns.join(QLatin1Char(' '))), tr("All files (*)")};
}

void StandaloneViewer::openInWorkspace() {
    const QString path = controller_.currentPath();
    if (!path.isEmpty()) emit workspaceRequested(path);
}

void StandaloneViewer::openCompare() {
    const auto paths = controller_.paths();
    if (!includeSiblings_ && paths.size() >= 2 && paths.size() <= 4) emit compareRequested(paths);
}

} // namespace mvpview
