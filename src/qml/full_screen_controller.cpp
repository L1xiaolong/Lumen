#include "diagnostics/diagnostics.h"
#include "qml/file_operations_service.h"
#include "qml/file_catalog_bus.h"
#include "qml/full_screen_controller.h"

#include "core/comparison_pixel_probe.h"
#include "core/format_utils.h"
#include "io/image_exporter.h"
#include "io/image_loader.h"
#include "io/raw_preset_store.h"
#include "io/raw_image_decoder.h"
#include "io/single_file_rename.h"
#include "platform/platform_services.h"
#include "platform/image_export_picker.h"
#include "render/qml_image_canvas.h"
#include "render/panorama_canvas.h"
#include "browser/file_clipboard.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QLocale>
#include <QMutexLocker>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <QThreadPool>

#include <algorithm>

namespace mvpview {

FullScreenController::FullScreenController(ImageLoader* loader, QObject* parent)
    : QObject(parent), loader_(loader), dispatchGuard_(std::make_shared<DispatchGuard>()) {
    Q_ASSERT(loader_);
    dispatchGuard_->target = this;
    backgroundPool_.setMaxThreadCount(2);
    backgroundPool_.setExpiryTimeout(10'000);
    fullLoadTimer_.setSingleShot(true);
    fullLoadTimer_.setInterval(30);
    connect(loader_, &ImageLoader::rawParametersChanged, this, [this](const QString& path) {
        if (!rawFile() || QFileInfo(currentPath()).absoluteFilePath() != path) return;
        if (RawImageDecoder::isRockchipRaw(path)) loadFlatFrame(frameIndex_);
        else reload();
    });
    auto& bus = FileCatalogBus::instance();
    connect(&bus, &FileCatalogBus::fileMoved, this, &FullScreenController::applyFileMove);
    connect(&bus, &FileCatalogBus::fileRemoved, this, [this](const QString& path) {
        applyFileMove(path, {});
    });
    connect(&bus, &FileCatalogBus::fileEdited, this, [this](const QString& path) {
        if (!currentPath().isEmpty() && currentPath() == path) reload();
    });
    connect(&bus, &FileCatalogBus::fileUndone, this, &FullScreenController::applyFileUndo);
    connect(&fullLoadTimer_, &QTimer::timeout, this, [this] {
        if (!frame_ || fullRequested_ || currentPath().isEmpty()) {
            return;
        }
        if (loader_->fastScrolling() || loader_->hasInteractiveWork()) {
            fullLoadTimer_.start();
            return;
        }
        if (frame_->needsPngDetail() || loader_->canAutomaticallyLoadFull({frame_})) {
            requestFullFrame(currentPath(), generation_);
        } else {
            loader_->prefetchAdjacentImages(paths_, currentIndex_, frame_->descriptor.size);
        }
    });
}

FullScreenController::~FullScreenController() {
    cancelImageExport();
    {
        const QMutexLocker lock(&dispatchGuard_->mutex);
        dispatchGuard_->target = nullptr;
    }
    backgroundPool_.clear();
    backgroundPool_.waitForDone();
}

QString FullScreenController::currentPath() const {
    return currentIndex_ >= 0 && currentIndex_ < paths_.size() ? paths_.at(currentIndex_)
                                                               : QString{};
}

QString FullScreenController::fileName() const { return QFileInfo(currentPath()).fileName(); }

bool FullScreenController::rawFile() const {
    return RawPresetStore::isHeaderlessImage(currentPath()) || RawImageDecoder::isRockchipRaw(currentPath());
}

QString FullScreenController::fileType() const {
    const QString suffix = QFileInfo(currentPath()).suffix().toUpper();
    return suffix.isEmpty() ? QStringLiteral("IMAGE") : suffix;
}

QString FullScreenController::fileSizeText() const {
    if (!frame_ && !panoramaEnabled_) return {};

    const auto bytes = frame_ ? frame_->metadata.fileSize : QFileInfo(currentPath()).size();
    return formatFileSizeDecimal(bytes);
}

QSize FullScreenController::imageSize() const {
    if (panoramaEnabled_) return panoramaInfo_.size;
    return frame_ ? ComparisonPixelProbe::logicalFrameSize(*frame_) : QSize{};
}

QString FullScreenController::positionText() const {
    return currentIndex_ >= 0 ? QStringLiteral("%1 / %2").arg(currentIndex_ + 1).arg(paths_.size())
                              : QString{};
}

void FullScreenController::open(const QStringList& requestedPaths, int initialIndex) {
    open(requestedPaths, initialIndex, {});
}

void FullScreenController::open(const QStringList& requestedPaths, int initialIndex, const QFileInfo& firstFile) {
    trashedIndices_.clear();
    paths_ = requestedPaths;
    if (!paths_.isEmpty()) {
        diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
                           QStringLiteral("fullscreen.session_open"),
                           {{QStringLiteral("slots"), static_cast<int>(paths_.size())},
                            {QStringLiteral("index"), initialIndex}},
                           true);
    }
    if (paths_.isEmpty()) {
        closeSession();
        emit closeRequested();
        return;
    }
    showIndex(std::clamp(initialIndex, 0, static_cast<int>(paths_.size()) - 1), firstFile);
}

void FullScreenController::replacePathsKeepingCurrent(QStringList paths) {
    const QString current = currentPath();
    if (current.isEmpty()) return;
    qsizetype index = paths.indexOf(current);
#ifdef Q_OS_MACOS
    if (index < 0) {
        const auto normalized = current.normalized(QString::NormalizationForm_C);
        for (qsizetype i = 0; i < paths.size(); ++i) {
            if (paths.at(i).normalized(QString::NormalizationForm_C) != normalized) continue;
            index = i;
            paths[i] = current;
            break;
        }
    }
#elif defined(Q_OS_WIN)
    if (index < 0) {
        const QString cleanCurrent = QDir::cleanPath(current);
        for (qsizetype i = 0; i < paths.size(); ++i) {
            if (QDir::cleanPath(paths.at(i)).compare(cleanCurrent, Qt::CaseInsensitive) != 0)
                continue;
            index = i;
            paths[i] = current;
            break;
        }
    }
#endif
    if (index < 0) {
        index = paths.size();
        paths.append(current);
    }
    if (paths_ == paths && currentIndex_ == static_cast<int>(index)) return;
    paths_ = std::move(paths);
    currentIndex_ = static_cast<int>(index);
    if (frame_ && !panoramaEnabled_ && (fullRequested_ || !fullLoadTimer_.isActive()))
        loader_->prefetchAdjacentImages(paths_, currentIndex_, frame_->descriptor.size);
    emit stateChanged();
}

void FullScreenController::closeSession() {
    if (!paths_.isEmpty())
        diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
                           QStringLiteral("fullscreen.session_close"),
                           {{QStringLiteral("slots"), static_cast<int>(paths_.size())}}, true);
    cancelImageRequests();
    ++generation_;
    panoramaEnabled_ = false;
    panoramaInfo_ = {};
    panoramaKey_.clear();
    if (panorama_) panorama_->open({}, {});
    paths_.clear();
    trashedIndices_.clear();
    currentIndex_ = -1;
    clearSequence();
    loading_ = false;
    fullRequested_ = false;
    exactResolutionRequested_ = false;
    errorText_.clear();
    frame_.reset();
    detailFrame_.reset();
    requestedDetailRegion_ = {};
    refreshCanvas(true);
    // Shared caches survive session transitions; the loader enforces their budget.
    emit stateChanged();
}

void FullScreenController::attachCanvas(QObject* object) {
    auto* canvas = qobject_cast<QmlImageCanvas*>(object);
    if (!canvas || canvas == canvas_) return;
    if (canvas_) disconnect(canvas_, nullptr, this, nullptr);
    canvas_ = canvas;
    canvas_->setPresentationMode(0);
    canvas_->setSynchronized(false);
    canvas_->setViewportTextureEnabled(true);
    connect(canvas_, &QmlImageCanvas::viewStateChanged, this, [this](int slot, const ViewState& state) {
        if (slot == 0) updateZoomDetail(state);
    });
    const auto updateRegionCoverage = [this] {
        if (canvas_ && (detailFrame_ || !requestedDetailRegion_.isEmpty()))
            updateZoomDetail(canvas_->effectiveViewState(0));
    };
    connect(canvas_, &QQuickItem::widthChanged, this, updateRegionCoverage, Qt::QueuedConnection);
    connect(canvas_, &QQuickItem::heightChanged, this, updateRegionCoverage, Qt::QueuedConnection);
    // Hovering a RAW/YUV preview promotes it to the full decode so the readout can show exact
    // source samples, exactly like the gallery probe does.
    connect(canvas_, &QmlImageCanvas::pixelProbeFullResolutionRequested, this, [this](int) {
        if (frame_ && !fullRequested_) {
            requestFullFrame(currentPath(), generation_);
        }
    });
    refreshCanvas(true);
}

void FullScreenController::attachPanorama(QObject* object) {
    auto* panorama = qobject_cast<PanoramaCanvas*>(object);
    if (!panorama || panorama == panorama_) return;
    if (panorama_) disconnect(panorama_, nullptr, this, nullptr);
    panorama_ = panorama;
    panorama_->setPixelLedger(loader_->residentPixelLedger());
    connect(panorama_, &PanoramaCanvas::statusChanged, this, [this] {
        if (!panoramaEnabled_ || !panorama_ || !panoramaInfo_.canPreview) return;
        loading_ = panorama_->loading();
        errorText_ = panorama_->errorText();
        emit stateChanged();
    });
    if (panoramaEnabled_ && panoramaInfo_.canPreview) panorama_->open(currentPath(), panoramaInfo_);
}

void FullScreenController::cancelImageRequests() {
    fullLoadTimer_.stop();
    previewHandle_.cancel();
    detailHandle_.cancel();
    fullHandle_.cancel();
}

void FullScreenController::setPanoramaEnabled(bool enabled) {
    if (!panoramaInfo_.canPreview || panoramaEnabled_ == enabled) return;
    cancelImageRequests();
    ++generation_;
    if (!panoramaKey_.isEmpty()) panoramaOverrides_.insert(panoramaKey_, new bool(enabled));
    applyPanoramaProbe(currentPath(), panoramaInfo_);
}

void FullScreenController::applyPanoramaProbe(const QString& path, const PanoramaInfo& info,
                                              const QFileInfo& firstFile) {
    panoramaInfo_ = info;
    const auto* preference = panoramaOverrides_.object(panoramaKey_);
    panoramaEnabled_ = info.canPreview && (preference ? *preference : info.autoPreview);
    loading_ = true;
    errorText_.clear();
    fullRequested_ = false;
    exactResolutionRequested_ = false;
    frame_.reset();
    detailFrame_.reset();
    requestedDetailRegion_ = {};
    refreshCanvas(true);
    if (panorama_) panorama_->open(panoramaEnabled_ ? path : QString{}, panoramaInfo_);
    emit stateChanged();
    if (!panoramaEnabled_) startFlatPreview(path, generation_, firstFile);
}

void FullScreenController::showPrevious() {
    if (canGoPrevious()) showIndex(currentIndex_ - 1);
}

void FullScreenController::showNext() {
    if (canGoNext()) showIndex(currentIndex_ + 1);
}

void FullScreenController::clearSequence() {
    rawFrameParameters_.reset();
    frameIndex_.reset();
    frameFileFormat_.clear();
    frameCount_ = 0;
    rawParametersRequired_ = false;
}

void FullScreenController::discoverSequence(const ImageFrame& frame) {
    if (frameCount_ > 1 || frame.frameCount <= 1) return;
    frameFileFormat_ = frame.frameFileFormat;
    frameCount_ = frame.frameCount;
    frameIndex_ = frame.frameIndex;
    if (RawPresetStore::isHeaderlessImage(currentPath())) rawFrameParameters_ = frame.rawParameters;
}

void FullScreenController::showFrame(int index) {
    if (index < 0 || index >= frameCount_ || index == frameIndex()) return;
    loadFlatFrame(index);
}

void FullScreenController::loadFlatFrame(std::optional<int> index) {
    cancelImageRequests();
    const quint64 generation = ++generation_;
    frameIndex_ = index;
    frame_.reset();
    detailFrame_.reset();
    requestedDetailRegion_ = {};
    fullRequested_ = false;
    errorText_.clear();
    loading_ = true;
    refreshCanvas(false);
    emit stateChanged();
    startFlatPreview(currentPath(), generation);
}

void FullScreenController::openFrameExportPicker(QWindow* parentWindow) {
    if (frameCount_ <= 1 || exportBusy_) {
        emit imageExportPickerFinished({}, {}, false, tr("No frame sequence is available to save."));
        return;
    }
    const auto formats = frameExportFormats(frameFileFormat_);
    const QPointer<FullScreenController> self(this);
    showImageExportPicker(parentWindow, {
        QFileInfo(currentPath()).absolutePath(), {}, tr("Save %1 frames").arg(frameCount_),
        tr("Save"), formats, true
    }, [self](const ImageExportPickerResult& result) {
        if (!self) return;
        emit self->imageExportPickerFinished(result.destination, result.format, false,
            result.failed ? tr("Could not open the system export dialog.") : QString{});
    });
}

QString FullScreenController::startFrameExport(const QString& path, const QUrl& destination,
                                               const QString& format) {
    if (exportBusy_ || path != currentPath() || frameCount_ <= 1)
        return tr("No frame sequence is available to save.");
    if (!frameExportFormats(frameFileFormat_).contains(format)) return tr("This export format is unavailable.");
    if (!destination.isLocalFile() || !QFileInfo(destination.toLocalFile()).isDir())
        return tr("Choose a local export folder.");

    exportBusy_ = true;
    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    exportCancel_ = cancelFlag;
    const auto guard = dispatchGuard_;
    const auto processing = RawImageDecoder::isRockchipRaw(path) ? loader_->rawParametersOverride(path)
                                                                : rawFrameParameters_;
    backgroundPool_.start([guard, source = ImageExportSource{path, processing},
                           count = frameCount_, folder = destination.toLocalFile(), format, cancelFlag] {
        auto result = splitImageFrames(source, count, folder, format, [guard](qsizetype completed) {
            const QMutexLocker lock(&guard->mutex);
            if (!guard->target) return;
            QMetaObject::invokeMethod(guard->target, [guard, completed] {
                FullScreenController* self = nullptr;
                {
                    const QMutexLocker invokeLock(&guard->mutex);
                    self = guard->target;
                }
                if (self) emit self->imageExportProgress(int(completed));
            }, Qt::QueuedConnection);
        }, cancelFlag.get());
        const QMutexLocker lock(&guard->mutex);
        if (!guard->target) return;
        QMetaObject::invokeMethod(guard->target, [guard, cancelFlag, result = std::move(result)] {
            FullScreenController* self = nullptr;
            {
                const QMutexLocker invokeLock(&guard->mutex);
                self = guard->target;
            }
            if (!self) return;
            if (self->exportCancel_ == cancelFlag) self->exportCancel_.reset();
            self->exportBusy_ = false;
            if (!result.savedPaths.isEmpty()) emit self->filesystemChanged();
            const QString summary = result.cancelled
                ? tr("Export cancelled · %1 saved, %2 failed")
                      .arg(result.savedPaths.size()).arg(result.errors.size())
                : tr("%1 saved, %2 failed")
                      .arg(result.savedPaths.size()).arg(result.errors.size());
            emit self->imageExportFinished(summary, result.errors);
        }, Qt::QueuedConnection);
    });
    return {};
}

void FullScreenController::cancelImageExport() {
    if (exportCancel_) exportCancel_->store(true, std::memory_order_relaxed);
}

void FullScreenController::fitImage() {
    if (panoramaEnabled_) {
        if (panorama_) panorama_->resetView();
        return;
    }
    exactResolutionRequested_ = false;
    detailHandle_.cancel();
    requestedDetailRegion_ = {};
    if (canvas_) canvas_->fitAll();
}

void FullScreenController::actualPixels() {
    if (panoramaEnabled_) return;
    exactResolutionRequested_ = true;
    fullLoadTimer_.stop();
    if (canvas_) {
        canvas_->actualPixelsAll();
        updateZoomDetail(canvas_->effectiveViewState(0), true);
    } else if (frame_ && !fullRequested_) {
        requestFullFrame(currentPath(), generation_);
    }
}

void FullScreenController::reload() {
    if (currentIndex_ >= 0)
        showIndex(currentIndex_);
}

void FullScreenController::retranslate() {
    if (panorama_) {
        panorama_->retranslate();
        if (panoramaEnabled_ && !panorama_->errorText().isEmpty()) {
            errorText_ = panorama_->errorText();
        }
    }
    emit stateChanged();
}

void FullScreenController::copyCurrent(bool cut) {
    if (!currentPath().isEmpty()) FileClipboard::setPaths({currentPath()}, cut);
}

QString FullScreenController::renameCurrentTo(const QString& requestedName) {
    const QFileInfo source(currentPath());
    if (!source.exists()) return QCoreApplication::translate("FileOperations", "The current file no longer exists.");
    QString error;
    const QString newName = SingleFileRename::resolveName(source, requestedName, error);
    if (newName.isEmpty()) return error;
    if (newName == source.fileName()) return {};
    const QString destination = source.dir().filePath(newName);
    if (!FileOperationsService::instance().renameFileWithUndo(source.absoluteFilePath(), destination, error)) return error;
    paths_[currentIndex_] = destination;
    emit filesystemChanged();
    FileCatalogBus::instance().publishMoved(source.absoluteFilePath(), destination);
    showIndex(currentIndex_);
    return {};
}

QString FullScreenController::moveCurrentToTrash() {
    const QString path = currentPath();
    if (path.isEmpty()) return QCoreApplication::translate("FileOperations", "No image is open.");
    QStringList errors;
    if (FileOperationsService::instance().trashFilesWithUndo({path}, errors) == 0) return errors.join(QLatin1Char('\n'));
    trashedIndices_.insert(path, currentIndex_);
    removeIndex(currentIndex_);
    emit filesystemChanged();
    FileCatalogBus::instance().publishRemoved(path);
    return errors.join(QLatin1Char('\n'));
}

void FullScreenController::removeIndex(int index) {
    paths_.removeAt(index);
    if (paths_.isEmpty()) {
        closeSession();
        emit closeRequested();
    } else if (index == currentIndex_) {
        showIndex(std::min(currentIndex_, static_cast<int>(paths_.size()) - 1));
    } else {
        if (index < currentIndex_) --currentIndex_;
        emit stateChanged();
    }
}

void FullScreenController::applyFileMove(const QString& source, const QString& destination) {
    const auto index = paths_.indexOf(source);
    if (index < 0) return;
    if (!destination.isEmpty() &&
        QFileInfo(source).absolutePath() == QFileInfo(destination).absolutePath()) {
        paths_[index] = destination;
        if (index == currentIndex_) showIndex(currentIndex_);
        else emit stateChanged();
        return;
    }
    trashedIndices_.insert(source, static_cast<int>(index));
    removeIndex(static_cast<int>(index));
}

void FullScreenController::applyFileUndo(const QString& previousPath, const QString& restoredPath) {
    if (previousPath.isEmpty() || trashedIndices_.contains(restoredPath)) {
        const auto trashed = trashedIndices_.find(restoredPath);
        if (trashed == trashedIndices_.end() || paths_.isEmpty()) return;
        const int index = std::min(trashed.value(), static_cast<int>(paths_.size()));
        trashedIndices_.erase(trashed);
        paths_.insert(index, restoredPath);
        showIndex(index);
        return;
    }
    const qsizetype index = paths_.indexOf(previousPath);
    if (index < 0) return;
    if (restoredPath.isEmpty()) {
        removeIndex(static_cast<int>(index));
    } else {
        paths_[index] = restoredPath;
        if (index == currentIndex_) showIndex(currentIndex_);
        else emit stateChanged();
    }
}

QString FullScreenController::revealCurrent() {
    if (currentPath().isEmpty() || PlatformServices::revealInFileManager(currentPath())) return {};
    return QCoreApplication::translate("FileOperations", "Could not open the system file manager. Open it manually and locate the file.");
}

void FullScreenController::showIndex(int index, const QFileInfo& firstFile) {
    if (index < 0 || index >= paths_.size()) return;
    // Navigation stays out of the crash breadcrumbs: paging through a large folder would flush
    // every other operator out of the fixed-size ring.
    diagnostics::event(diagnostics::Level::Debug, diagnostics::browse(),
                       QStringLiteral("fullscreen.index_change"),
                       {{QStringLiteral("index"), index}}, false);
    cancelImageRequests();
    panoramaInfo_ = {};
    panoramaKey_.clear();
    currentIndex_ = index;
    clearSequence();
    frame_.reset();
    detailFrame_.reset();
    requestedDetailRegion_ = {};
    loading_ = true;
    fullRequested_ = false;
    exactResolutionRequested_ = false;
    errorText_.clear();
    const quint64 generation = ++generation_;
    const QString path = currentPath();
    if (!isPanoramaJpeg(path)) {
        applyPanoramaProbe(path, {}, firstFile);
        return;
    }

    panoramaKey_ = panoramaCacheDirectory(path);
    if (const auto* info = panoramaProbes_.object(panoramaKey_)) {
        applyPanoramaProbe(path, *info, firstFile);
        return;
    }

    // Preserve the existing canvas while probing. Adjacent panoramas can then
    // reuse the atlas and shared buffers, while the new image starts blank.
    if (panorama_) panorama_->open({}, {});
    refreshCanvas(true);
    emit stateChanged();
    const bool launching = !firstFile.filePath().isEmpty();
    const auto guard = dispatchGuard_;
    backgroundPool_.start([guard, path, generation, launching] {
        const auto info = probePanorama(path);
        const QMutexLocker lock(&guard->mutex);
        if (!guard->target) return;
        QMetaObject::invokeMethod(guard->target, [guard, path, generation, info, launching] {
            FullScreenController* self = nullptr;
            {
                const QMutexLocker invokeLock(&guard->mutex);
                self = guard->target;
            }
            if (!self || self->generation_ != generation) return;
            if (!self->panoramaKey_.isEmpty())
                self->panoramaProbes_.insert(self->panoramaKey_, new PanoramaInfo(info));
            if (launching && !info.autoPreview) {
                // The flat preview is already in flight. Only publish panorama availability.
                self->panoramaInfo_ = info;
                if (info.canPreview) emit self->stateChanged();
                return;
            }
            if (launching) {
                self->cancelImageRequests();
                ++self->generation_;
            }
            self->applyPanoramaProbe(path, info);
        }, Qt::QueuedConnection);
    }, 25);
    if (launching) startFlatPreview(path, generation, firstFile);
}

void FullScreenController::startFlatPreview(const QString& path, quint64 generation, const QFileInfo& firstFile) {
    const auto rawParameters = rawFrameParameters_ ? rawFrameParameters_ : loader_->rawParameters(path);
    const qreal dpr = canvas_ && canvas_->window() ? canvas_->window()->devicePixelRatio() : 1.0;
    QSize previewSize = canvas_ ? QSize(qRound(canvas_->width() * dpr),
                                       qRound(canvas_->height() * dpr))
                                : QSize(1920, 1200);
    previewSize = previewSize.expandedTo(QSize(960, 720)).boundedTo(QSize(2560, 1600));
    if (rawParameters && !rawParameters->isYuv()) {
        previewSize = previewSize.boundedTo(QSize(1280, 800));
    }
    const bool quick = QFileInfo(path).suffix().compare(QStringLiteral("yuv"), Qt::CaseInsensitive) == 0 &&
        !loader_->isCached({path, DecodePurpose::Preview, previewSize, rawFrameParameters_, frameIndex_});
    requestPreview(path, generation, previewSize, quick, firstFile);
}

void FullScreenController::requestPreview(const QString& path, quint64 generation, QSize size, bool quick,
                                          const QFileInfo& firstFile) {
    const QPointer<FullScreenController> self(this);
    DecodeRequest request{path, DecodePurpose::Preview, quick ? QSize(512, 512) : size,
                          rawFrameParameters_, frameIndex_};
    auto completed = [self, generation, path, size, quick](quint64 id, const DecodeResult& result) {
        if (!self || id != generation || self->generation_ != generation ||
            self->currentPath() != path || self->fullRequested_) return;
        if (!result.frame) {
            self->loading_ = false;
            self->rawParametersRequired_ = result.rawParametersRequired;
            self->errorText_ = result.error;
            emit self->stateChanged();
            return;
        }
        const bool resetView = !self->frame_ && self->frameCount_ <= 1;
        self->frame_ = result.frame;
        self->discoverSequence(*result.frame);
        self->loading_ = false;
        self->refreshCanvas(resetView);
        emit self->stateChanged();
        if (self->exactResolutionRequested_) {
            self->actualPixels();
        } else if (quick) {
            QTimer::singleShot(0, self, [self, path, generation, size] {
                if (self && self->generation_ == generation && self->currentPath() == path && !self->fullRequested_)
                    self->requestPreview(path, generation, size, false);
            });
        } else {
            // Defer adjacent prefetch until the foreground full decode finishes (or is skipped)
            // so neighbor decodes never compete for disk, CPU, or memory budget.
            const bool alreadyFull = self->frame_->mappedPixels.isNull() &&
                                     !self->frame_->sourceSamplesPending &&
                                     self->frame_->descriptor.size == self->imageSize();
            if (alreadyFull) {
                self->loader_->prefetchAdjacentImages(self->paths_, self->currentIndex_,
                                                      self->frame_->descriptor.size);
            } else {
                self->scheduleFullFrame(path, generation);
            }
        }
    };
    const RequestOptions options{LoadCategory::Interactive, quick ? 30 : 20, QStringLiteral("fullscreen-preview")};
    previewHandle_ = firstFile.filePath().isEmpty()
        ? loader_->request(generation, std::move(request), std::move(completed), options)
        : loader_->requestFirstPreview(generation, std::move(request), std::move(completed), options, firstFile);
}

void FullScreenController::scheduleFullFrame(const QString& path, quint64 generation) {
    if (path != currentPath() || generation != generation_ || fullRequested_) {
        return;
    }
    fullLoadTimer_.start();
}

QRect FullScreenController::visibleSourceRegion(const ViewState& state) const {
    if (!canvas_) return {};
    const QSize source = imageSize();
    const QSizeF viewport(canvas_->width(), canvas_->height());
    if (source.isEmpty() || viewport.isEmpty()) return {};
    const QPointF first = ViewTransform::widgetToImage({}, viewport, source, state);
    const QPointF last = ViewTransform::widgetToImage(QPointF(viewport.width(), viewport.height()),
                                                     viewport, source, state);
    return QRectF(first, last).toAlignedRect().intersected(QRect(QPoint{}, source));
}

void FullScreenController::updateZoomDetail(const ViewState& state, bool force) {
    if (detailFrame_) refreshCanvas(false);
    if (!canvas_ || !frame_ || fullRequested_ || state.fitMode != FitMode::Manual) return;
    const QSize source = imageSize();
    const QSize preview = frame_->descriptor.size;
    if (source.isEmpty() || preview.isEmpty()) return;
    if (!frame_->mappedPixels.isNull() || (source == preview && !frame_->sourceSamplesPending)) return;
    const qreal dpr = canvas_->window() ? canvas_->window()->effectiveDevicePixelRatio() : 1.0;
    const double previewScale = std::max(double(preview.width()) / source.width(),
                                         double(preview.height()) / source.height());
    if (!force && state.pixelsPerImagePixel * dpr <= previewScale * 1.05) return;

    const QRect visible = visibleSourceRegion(state);
    if (visible.isEmpty()) return;
    if ((detailFrame_ && detailFrame_->decodedRegion.contains(visible)) ||
        requestedDetailRegion_.contains(visible)) return;

    const QRect region = visible.adjusted(-128, -128, 128, 128).intersected(QRect(QPoint{}, source));
    const QString& format = frame_->metadata.format;
    constexpr qsizetype maximumRegionBytes = 32LL * 1024 * 1024;
    const qsizetype sourceBytes = estimatedPixelBytes(source, 4);
    if (!detailFrame_ && requestedDetailRegion_.isEmpty() &&
        (format == QStringLiteral("JPG") || format == QStringLiteral("JPEG")) &&
        sourceBytes > 2 * maximumRegionBytes &&
        estimatedPixelBytes(region.size(), 4) <= std::min(maximumRegionBytes, sourceBytes / 4)) {
        requestDetailRegion(region);
    } else {
        requestFullFrame(currentPath(), generation_);
    }
}

void FullScreenController::requestDetailRegion(const QRect& region) {
    fullLoadTimer_.stop();
    requestedDetailRegion_ = region;
    const QString path = currentPath();
    const quint64 generation = generation_;
    DecodeRequest request{path, DecodePurpose::Region};
    request.sourceRegion = region;
    const QPointer<FullScreenController> self(this);
    detailHandle_ = loader_->request(generation, std::move(request),
        [self, generation, path, region](quint64 id, const DecodeResult& result) {
            if (!self || id != generation || self->generation_ != generation ||
                self->currentPath() != path || self->requestedDetailRegion_ != region) return;
            self->requestedDetailRegion_ = {};
            if (!result.frame || result.frame->decodedRegion != region ||
                result.frame->metadata.sourceSize != self->imageSize()) {
                if (self->canvas_ && self->canvas_->effectiveViewState(0).fitMode == FitMode::Manual)
                    self->requestFullFrame(path, generation);
                return;
            }
            self->detailFrame_ = result.frame;
            self->refreshCanvas(false);
        }, RequestOptions{LoadCategory::Interactive, 10, QStringLiteral("fullscreen-detail")});
}

void FullScreenController::requestFullFrame(const QString& path, quint64 generation) {
    if (panoramaEnabled_ || fullRequested_ || (frame_ && !frame_->mappedPixels.isNull()) ||
        path != currentPath() || generation != generation_) {
        return;
    }
    fullRequested_ = true;
    fullLoadTimer_.stop();
    previewHandle_.cancel(); // A late preview must never replace exact pixels.
    detailHandle_.cancel();
    requestedDetailRegion_ = {};
    const QPointer<FullScreenController> self(this);
    fullHandle_ = loader_->request(generation, {path, DecodePurpose::Full, {}, rawFrameParameters_, frameIndex_},
                     [self, generation, path](quint64 id, const DecodeResult& result) {
        if (!self || id != generation || self->generation_ != generation ||
            self->currentPath() != path) return;
        if (!result.frame) {
            self->fullRequested_ = false;
            self->errorText_ = result.error;
            emit self->stateChanged();
            return;
        }
        self->detailFrame_.reset();
        self->frame_ = withPngDetail(self->frame_, result.frame);
        self->discoverSequence(*result.frame);
        self->refreshCanvas(false);
        emit self->stateChanged();
        self->loader_->prefetchAdjacentImages(self->paths_, self->currentIndex_,
                                              self->frame_->descriptor.size);
    }, RequestOptions{LoadCategory::Interactive, 0, QStringLiteral("fullscreen-full")});
}

void FullScreenController::refreshCanvas(bool resetView) {
    if (!canvas_) return;
    ImageFramePtr displayFrame = frame_;
    if (!resetView && detailFrame_) {
        const auto state = canvas_->effectiveViewState(0);
        const QRect visible = visibleSourceRegion(state);
        if (state.fitMode == FitMode::Manual && !visible.isEmpty() &&
            detailFrame_->decodedRegion.contains(visible)) {
            displayFrame = detailFrame_;
        }
    }
    if (resetView || canvas_->frameAt(0) != displayFrame)
        canvas_->setFrames({displayFrame}, 0, resetView);
    canvas_->setPresentationMode(0);
    canvas_->setSynchronized(false);
}

} // namespace mvpview
