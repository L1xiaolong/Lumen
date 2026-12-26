#include "qml/file_catalog_bus.h"
#include "qml/standalone_viewer.h"

#include "core/platform_path.h"
#include "diagnostics/diagnostics.h"
#include "io/supported_image_formats.h"
#include "platform/platform_services.h"
#include "qml/app_settings.h"
#include "qml/file_operations_service.h"
#include "qml/launch_intent.h"
#include "qml/preferences_store.h"

#include <QCursor>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImageIOHandler>
#include <QImageReader>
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
constexpr QSize kMinimumViewerSize(540, 420);

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
QRect initialViewerGeometry(QScreen*& screen) {
    // Store Qt logical coordinates so the placement also works at fractional DPI.
    const QRect saved = PreferencesStore::value(PreferencesStore::Keys::kViewerWindowGeometry).toRect();
    auto* savedScreen = saved.isValid() ? QGuiApplication::screenAt(saved.center()) : nullptr;
    if (savedScreen) screen = savedScreen;
    const QRect work = screen ? screen->availableGeometry() : QRect(0, 0, 1440, 900);
    QSize size = saved.size();
    if (!saved.isValid()) {
        // On narrow displays, fit the 4:3 window to the available width first.
        constexpr double aspect = 4.0 / 3.0;
        const int targetHeight = std::max(kMinimumViewerSize.height(), qRound(work.height() * 0.70));
        const int height = std::min(targetHeight, qRound(work.width() / aspect));
        size = QSize(qRound(height * aspect), height);
    }
    size = size.expandedTo(kMinimumViewerSize).boundedTo(work.size());
    if (!savedScreen) {
        return QRect(work.x() + (work.width() - size.width()) / 2,
                     work.y() + (work.height() - size.height()) / 2, size.width(), size.height());
    }
    // The work area may have shrunk since the last session.
    return QRect(std::clamp(saved.x(), work.left(), work.right() - size.width() + 1),
                 std::clamp(saved.y(), work.top(), work.bottom() - size.height() + 1),
                 size.width(), size.height());
}
#else
constexpr double kLandscapeScreenRatio = 0.92;
constexpr double kPortraitHeightRatio = 0.96;

QSize probeInitialImageSize(const QString& path, bool honorExifOrientation) {
    if (path.isEmpty() || PlatformServices::isRemoteNetworkPath(path)) return {};
    QImageReader reader(path);
    QSize size = reader.size();
    if (!size.isValid() || size.isEmpty()) return {};
    if (honorExifOrientation && (reader.transformation() & QImageIOHandler::TransformationRotate90))
        size.transpose();
    return size;
}
#endif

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
#ifdef Q_OS_WIN
    // Qt can deliver pending move/resize signals after Windows has already maximized.
    connect(&windowChrome_, &WindowChromeController::aboutToChangeWindowState,
            this, &StandaloneViewer::recordWindowGeometry);
#endif
    siblingRefreshTimer_.setSingleShot(true);
    connect(&siblingRefreshTimer_, &QTimer::timeout, this, &StandaloneViewer::scanSiblings);
    connect(&siblingWatcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& dir) {
        if (sameLocalPath(dir, scannedDirectory_)) scheduleSiblingScan();
    });
    FileOperationsService::instance().addHistoryObserver(this, [this] { emit undoStateChanged(); });
    connect(&settings, &AppSettings::languageChanged,
            &properties_, &ImagePropertiesController::retranslate);
    connect(&settings, &AppSettings::languageChanged,
            &controller_, &FullScreenController::retranslate);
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
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
        if (pendingAutoFitToImage_ && controller_.imageSize().isValid() && controller_.errorText().isEmpty()) {
            applyAdaptiveGeometry(controller_.imageSize());
        }
#endif
        if (!firstPreviewReady_ && !controller_.loading() && controller_.imageSize().isValid() &&
            controller_.errorText().isEmpty()) {
            firstPreviewReady_ = true;
            viewerStartupEvent(QStringLiteral("viewer.preview_ready"));
        }
        if (initialImagePending_) {
            if (controller_.rawParametersRequired() || !controller_.errorText().isEmpty() ||
                (!controller_.loading() && controller_.imageSize().isValid() && firstImageDrawn_)) {
                if (controller_.rawParametersRequired() || !controller_.errorText().isEmpty())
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
#ifdef Q_OS_MACOS
    connect(&presentation_, &FullScreenPresentationController::nativeSystemFullScreenWillExit,
            this, [this] {
        if (window_ && window_->isVisible()) {
            controller_.fitImage();
        }
    });
    connect(&presentation_, &FullScreenPresentationController::nativeSystemFullScreenChanged,
            this, [this](bool active) {
        if (!window_) return;
        if (active) {
            if (!fullScreen_) maximizedBeforeFullScreen_ = windowMaximized_;
            restoringFromFullScreen_ = false;
            setFullScreenState(true);
        } else if (!presentation_.isBorderlessFullScreen()) {
            restoringFromFullScreen_ = false;
            setFullScreenState(false);
            if (window_->visibility() == QWindow::FullScreen &&
                !presentation_.isNativeSystemFullScreen(window_.get())) {
                window_->showNormal();
            }
            windowMaximized_ = window_->visibility() == QWindow::Maximized;
            if (window_->isVisible()) {
                presentation_.configureFullBleedViewerWindow(window_.get());
                presentation_.setNativeTrafficLightsAlpha(window_.get(), hudVisible_ ? 1.0 : 0.0);
                if (!windowMaximized_) recordWindowGeometry();
            }
        }
    });
#endif
}

StandaloneViewer::~StandaloneViewer() {
    presentation_.detachWindow();
    windowChrome_.attach(nullptr);
}

bool StandaloneViewer::isActive() const {
    return window_ && window_->isVisible();
}

bool StandaloneViewer::inNativeFullScreenTransition() const {
    return window_ && presentation_.isNativeFullScreenTransitioning(window_.get());
}

bool StandaloneViewer::hasImmersiveTitlebar() const {
    return window_ && presentation_.hasImmersiveTitlebar(window_.get());
}

bool StandaloneViewer::canUndoOperation() const {
    return FileOperationsService::instance().canUndo();
}

bool StandaloneViewer::canRedoOperation() const {
    return FileOperationsService::instance().canRedo();
}

void StandaloneViewer::setPresentationActive(bool active) {
    active = active && fullScreen_;
#ifdef Q_OS_MACOS
    if (active && !presentation_.isBorderlessFullScreen()) return;
#elif defined(Q_OS_WIN)
    if (active && window_) presentation_.setWindow(window_.get());
#endif
    presentation_.setActive(active);
}

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
QRect StandaloneViewer::defaultWindowGeometry(QScreen* screen) const {
    const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1440, 900);
    const int minW = std::min(kMinimumViewerSize.width(), available.width());
    const int minH = std::min(kMinimumViewerSize.height(), available.height());
    const int width = std::clamp(qRound(available.width() * kLandscapeScreenRatio), minW, available.width());
    const int height = std::clamp(qRound(available.height() * kLandscapeScreenRatio), minH, available.height());
    return QRect(available.x() + (available.width() - width) / 2,
                 available.y() + (available.height() - height) / 2,
                 width, height);
}

QRect StandaloneViewer::fittedWindowGeometry(const QSize& imageSize, QScreen* screen) const {
    if (!imageSize.isValid() || imageSize.isEmpty())
        return defaultWindowGeometry(screen);
    const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1440, 900);
    const int minW = std::min(kMinimumViewerSize.width(), available.width());
    const int minH = std::min(kMinimumViewerSize.height(), available.height());
    // Small images (smaller than the minimum frame) stay in the clean minimum frame at crisp 1:1
    // instead of stretching the window across the monitor.
    if (imageSize.width() <= minW && imageSize.height() <= minH) {
        return QRect(available.x() + (available.width() - minW) / 2,
                     available.y() + (available.height() - minH) / 2,
                     minW, minH);
    }
    const bool portrait = imageSize.height() > imageSize.width();
    const int targetW = std::max(minW, qRound(available.width() * kLandscapeScreenRatio));
    const int targetH = std::max(
        minH, qRound(available.height() * (portrait ? kPortraitHeightRatio : kLandscapeScreenRatio)));
    const QSize fitted = imageSize.scaled(targetW, targetH, Qt::KeepAspectRatio);
    const int width = std::clamp(fitted.width(), minW, available.width());
    const int height = std::clamp(fitted.height(), minH, available.height());
    return QRect(available.x() + (available.width() - width) / 2,
                 available.y() + (available.height() - height) / 2,
                 width, height);
}

void StandaloneViewer::applyAdaptiveGeometry(const QSize& imageSize) {
    pendingAutoFitToImage_ = false;
    if (!window_ || !window_->isVisible() || fullScreen_ ||
        window_->visibility() != QWindow::Windowed) {
        return;
    }
    const QRect fitted = fittedWindowGeometry(imageSize, window_->screen());
    restoringGeometry_ = true;
    window_->setGeometry(fitted);
    normalGeometry_ = fitted;
    restoringGeometry_ = false;
}
#endif

void StandaloneViewer::recordWindowGeometry() {
    // At close the window is already hidden, but windowState still distinguishes
    // the normal placement from minimized, maximized and full-screen frames.
    if (restoringGeometry_ || !window_ || fullScreen_ || window_->windowState() != Qt::WindowNoState) {
        return;
    }
#ifdef Q_OS_WIN
    // Native resize notifications can precede Qt's visibilityChanged signal.
    if (window_->handle() && windowChrome_.supported()) {
        const auto hwnd = reinterpret_cast<HWND>(window_->winId());
        if (IsZoomed(hwnd) || IsIconic(hwnd)) return;
    }
#elif defined(Q_OS_MACOS)
    // A borderless viewer and intermediate Space frames can look windowed to Qt.
    if (presentation_.isBorderlessFullScreen() || presentation_.isNativeSystemFullScreen(window_.get()) ||
        presentation_.isNativeFullScreenTransitioning(window_.get())) return;
#else
    if (!window_->isVisible()) return;
#endif
    const QRect rect = window_->geometry();
    if (rect.width() >= kMinimumViewerSize.width() && rect.height() >= kMinimumViewerSize.height()) {
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
        if (normalGeometry_.isValid() && rect.size() != normalGeometry_.size())
            pendingAutoFitToImage_ = false;
#endif
        normalGeometry_ = rect;
    }
}

void StandaloneViewer::setFullScreenState(bool fullScreen) {
    if (fullScreen_ != fullScreen) {
        fullScreen_ = fullScreen;
        emit fullScreenChanged();
        if (window_ && window_->isVisible()) {
            controller_.fitImage();
        }
    }
    windowChrome_.setSuspended(fullScreen_);
}

void StandaloneViewer::setFullScreen(bool fullScreen) {
    if (!window_ || !window_->isVisible()) return;
#ifdef Q_OS_MACOS
    if (fullScreen) {
        if (presentation_.isBorderlessFullScreen() ||
            presentation_.isNativeSystemFullScreen(window_.get()) ||
            window_->visibility() == QWindow::FullScreen) {
            setFullScreenState(true);
            return;
        }
        if (presentation_.isNativeFullScreenTransitioning(window_.get())) return;
        maximizedBeforeFullScreen_ = window_->visibility() == QWindow::Maximized;
        if (window_->visibility() == QWindow::Windowed) recordWindowGeometry();
        restoringFromFullScreen_ = false;
        restoringGeometry_ = true;
        if (presentation_.enterNativeBorderlessFullScreen(window_.get())) {
            setFullScreenState(true);
        }
        restoringGeometry_ = false;
        window_->raise();
        window_->requestActivate();
    } else {
        if (presentation_.isBorderlessFullScreen()) {
            restoringGeometry_ = true;
            presentation_.exitNativeBorderlessFullScreen(window_.get(), hudVisible_);
            setFullScreenState(false);
            restoringGeometry_ = false;
            window_->raise();
            window_->requestActivate();
        } else if (presentation_.isNativeSystemFullScreen(window_.get()) ||
                   presentation_.isNativeFullScreenTransitioning(window_.get()) ||
                   window_->visibility() == QWindow::FullScreen) {
            if (!presentation_.exitNativeSystemFullScreen(window_.get())) {
                if (window_->visibility() == QWindow::FullScreen) {
                    window_->showNormal();
                }
                setFullScreenState(false);
            }
        } else if (fullScreen_) {
            setFullScreenState(false);
        }
    }
#else
    if (fullScreen_ == fullScreen &&
        (window_->visibility() == QWindow::FullScreen) == fullScreen) {
        return;
    }
    if (fullScreen) {
        maximizedBeforeFullScreen_ = window_->visibility() == QWindow::Maximized;
        if (window_->visibility() == QWindow::Windowed) recordWindowGeometry();
        restoringFromFullScreen_ = false;
        setFullScreenState(true);
        window_->showFullScreen();
#ifdef Q_OS_WIN
        // Apply the DWM overhang only after Qt has saved the window's restore placement.
        setPresentationActive(true);
#endif
    } else {
        restoringFromFullScreen_ = !maximizedBeforeFullScreen_;
        setFullScreenState(false);
        if (maximizedBeforeFullScreen_) {
            window_->showMaximized();
        } else {
            restoringGeometry_ = true;
            window_->showNormal();
            if (normalGeometry_.isValid()) window_->setGeometry(normalGeometry_);
            restoringGeometry_ = false;
        }
    }
    window_->raise();
    window_->requestActivate();
#endif
}

void StandaloneViewer::toggleFullScreen() {
    setFullScreen(!fullScreen_);
}

void StandaloneViewer::exitFullScreen() {
    if (fullScreen_) setFullScreen(false);
}

void StandaloneViewer::setHudVisible(bool visible) {
    hudVisible_ = visible;
    if (window_ && window_->isVisible() && !fullScreen_) {
        presentation_.setNativeTrafficLightsAlpha(window_.get(), visible ? 1.0 : 0.0);
    }
}

void StandaloneViewer::preloadWindow() {
    if (!window_ && !windowComponent_) {
        windowComponent_ = std::make_unique<QQmlComponent>(
            &engine_, QUrl(QString(viewerWindowResource)), QQmlComponent::Asynchronous);
    }
}

bool StandaloneViewer::open(const QStringList& paths, const QFileInfo& firstFile) {
    if (paths.isEmpty()) return false;
#ifdef Q_OS_MACOS
    if (window_ && !window_->isVisible() &&
        (presentation_.isNativeSystemFullScreen(window_.get()) ||
         presentation_.isNativeFullScreenTransitioning(window_.get()))) {
        presentation_.detachWindow();
        windowChrome_.attach(nullptr);
        window_.reset();
    }
#endif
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
    auto* targetScreen = QGuiApplication::screenAt(QCursor::pos());
    if (!targetScreen) targetScreen = QGuiApplication::primaryScreen();
    const bool willShowHiddenWindow = createWindow || !window_->isVisible();
    QRect initialGeometry;
    if (willShowHiddenWindow) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        initialGeometry = initialViewerGeometry(targetScreen);
        openingGeometry_ = initialGeometry;
#else
        const QSize probedSize = probeInitialImageSize(paths.constFirst(), settings_.honorExifOrientation());
        pendingAutoFitToImage_ = !probedSize.isValid();
        initialGeometry = fittedWindowGeometry(probedSize, targetScreen);
#endif
        normalGeometry_ = initialGeometry;
        windowMaximized_ = false;
    }
    bool needsInitialSurfaceColor = false;
#ifdef Q_OS_MACOS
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
        connect(window_.get(), &QWindow::visibilityChanged, this, [this](QWindow::Visibility visibility) {
#ifdef Q_OS_MACOS
            if (presentation_.isBorderlessFullScreen() && visibility != QWindow::Hidden) return;
            if (visibility != QWindow::FullScreen && visibility != QWindow::Hidden &&
                (presentation_.isNativeSystemFullScreen(window_.get()) ||
                 presentation_.isNativeFullScreenTransitioning(window_.get()))) {
                return;
            }
#endif
            if (visibility == QWindow::FullScreen) {
                if (!fullScreen_) maximizedBeforeFullScreen_ = windowMaximized_;
                restoringFromFullScreen_ = false;
                setFullScreenState(true);
#ifdef Q_OS_MACOS
                presentation_.setNativeTrafficLightsAlpha(window_.get(), 1.0);
#endif
            } else if (visibility == QWindow::Windowed) {
                const bool wasFullScreen = fullScreen_;
                setFullScreenState(false);
                windowMaximized_ = false;
                if (restoringFromFullScreen_ && normalGeometry_.isValid()) {
                    restoringFromFullScreen_ = false;
                    restoringGeometry_ = true;
                    window_->setGeometry(normalGeometry_);
                    restoringGeometry_ = false;
                } else {
                    recordWindowGeometry();
                }
#ifdef Q_OS_MACOS
                if (wasFullScreen) {
                    presentation_.configureFullBleedViewerWindow(window_.get());
                    presentation_.setNativeTrafficLightsAlpha(window_.get(), hudVisible_ ? 1.0 : 0.0);
                }
#else
                Q_UNUSED(wasFullScreen);
#endif
            } else if (visibility == QWindow::Maximized) {
                const bool wasFullScreen = fullScreen_;
                restoringFromFullScreen_ = false;
                setFullScreenState(false);
                windowMaximized_ = true;
#ifdef Q_OS_MACOS
                if (wasFullScreen) {
                    presentation_.configureFullBleedViewerWindow(window_.get());
                    presentation_.setNativeTrafficLightsAlpha(window_.get(), hudVisible_ ? 1.0 : 0.0);
                }
#else
                Q_UNUSED(wasFullScreen);
#endif
            }
        });
        connect(window_.get(), &QWindow::xChanged, this, [this] { recordWindowGeometry(); });
        connect(window_.get(), &QWindow::yChanged, this, [this] { recordWindowGeometry(); });
        connect(window_.get(), &QWindow::widthChanged, this, [this] { recordWindowGeometry(); });
        connect(window_.get(), &QWindow::heightChanged, this, [this] { recordWindowGeometry(); });
#ifdef Q_OS_MACOS
        connect(window_.get(), &QQuickWindow::colorChanged, this, [this] {
            if (window_) presentation_.syncViewerBackgroundColor(window_.get());
        });
#endif
        connect(window_.get(), &QWindow::visibleChanged, this, [this](bool visible) {
            emit activeChanged();
            if (visible) return;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
            // Leave the default responsive to work-area changes until the user moves or resizes.
            recordWindowGeometry();
            if (normalGeometry_.isValid() && normalGeometry_ != openingGeometry_)
                PreferencesStore::setValue(PreferencesStore::Keys::kViewerWindowGeometry, normalGeometry_);
#else
            pendingAutoFitToImage_ = false;
#endif
#ifdef Q_OS_MACOS
            const bool closingFromNativeSystemFullScreen =
                presentation_.isNativeSystemFullScreen(window_.get()) ||
                presentation_.isNativeFullScreenTransitioning(window_.get());
            if (presentation_.isBorderlessFullScreen()) {
                presentation_.exitNativeBorderlessFullScreen(window_.get(), false);
            } else {
                presentation_.setActive(false);
            }
            if (closingFromNativeSystemFullScreen) {
                QTimer::singleShot(0, this, [this] {
                    if (window_ && !window_->isVisible() &&
                        (presentation_.isNativeSystemFullScreen(window_.get()) ||
                         presentation_.isNativeFullScreenTransitioning(window_.get()))) {
                        releaseForStandby();
                    }
                });
            }
#endif
            setFullScreenState(false);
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

    if (willShowHiddenWindow) {
        setFullScreenState(false);
        if (targetScreen) window_->setScreen(targetScreen);
        restoringGeometry_ = true;
        window_->setGeometry(initialGeometry);
        if (createWindow) {
            window_->create();
            presentation_.configureFullBleedViewerWindow(window_.get());
            window_->setGeometry(initialGeometry);
            windowChrome_.attach(window_.get());
            windowChrome_.setSuspended(false);
        }
        restoringGeometry_ = false;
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
    if (willShowHiddenWindow) {
        window_->showNormal();
    } else {
        window_->requestUpdate();
    }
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
    presentation_.detachWindow();
    windowChrome_.attach(nullptr);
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
