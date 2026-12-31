#include "diagnostics/diagnostics.h"
#include "qml/file_operations_service.h"
#include "qml/compare_controller.h"
#include "qml/file_catalog_bus.h"
#include "qml/preferences_store.h"
#include "render/qml_image_canvas.h"

#include "core/comparison_pixel_probe.h"
#include "core/display_histogram.h"
#include "core/format_utils.h"
#include "core/raw_plane_access.h"
#include "io/image_loader.h"
#include "io/raw_image_decoder.h"
#include "io/raw_preset_store.h"
#include "io/image_transformer.h"
#include "platform/platform_services.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QSet>
#include <QThreadPool>
#include <QJsonArray>
#include <QLocale>
#include <QPointer>
#include <QQuickWindow>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>

namespace mvpview {
namespace {

template <typename Bins>
double medianFor(const Bins& bins, quint64 samples) {
    if (samples == 0) return 0.0;
    const quint64 firstTarget = (samples - 1) / 2;
    const quint64 secondTarget = samples / 2;
    quint64 cumulative = 0;
    int first = -1;
    int second = -1;
    for (qsizetype index = 0; index < static_cast<qsizetype>(bins.size()); ++index) {
        cumulative += bins.at(static_cast<typename Bins::size_type>(index));
        if (first < 0 && cumulative > firstTarget) first = static_cast<int>(index);
        if (cumulative > secondTarget) { second = static_cast<int>(index); break; }
    }
    return (std::max(0, first) + std::max(0, second)) / 2.0;
}

QVariantList binsFor(const auto& bins) {
    QVariantList values;
    values.reserve(static_cast<qsizetype>(bins.size()));
    for (const auto value : bins) values.append(QVariant::fromValue<qulonglong>(value));
    return values;
}

QVariantMap histogramChannel(const QString& name, const QString& color, const auto& bins,
                            quint64 samples, double mean, double deviation, int minimum, int maximum) {
    return {{QStringLiteral("name"), name}, {QStringLiteral("color"), color},
            {QStringLiteral("bins"), binsFor(bins)}, {QStringLiteral("mean"), mean},
            {QStringLiteral("variance"), deviation * deviation}, {QStringLiteral("min"), minimum},
            {QStringLiteral("max"), maximum}, {QStringLiteral("median"), medianFor(bins, samples)}};
}

QVariantMap displayHistogramMap(const DisplayHistogram& histogram) {
    if (!histogram.isValid()) return {{QStringLiteral("valid"), false}, {QStringLiteral("summary"), QCoreApplication::translate("ImageProperties", "Display histogram unavailable")}};
    QVariantList channels;
    const quint64 samples = static_cast<quint64>(std::max<qint64>(0, histogram.sampledPixelCount));
    channels << histogramChannel(QCoreApplication::translate("ImageProperties", "Luma"), QStringLiteral("#F4F5F2"),
                                 histogram.luma.bins, samples, histogram.luma.mean,
                                 histogram.luma.standardDeviation, histogram.luma.minimum,
                                 histogram.luma.maximum);
    return {{QStringLiteral("valid"), true},
            {QStringLiteral("maximumValue"), histogram.maximumValue},
            {QStringLiteral("channels"), channels}};
}

} // namespace

CompareController::CompareController(ImageLoader* loader, QObject* parent)
    : QObject(parent), loader_(loader) {
    rotationPool_.setMaxThreadCount(1);
    for (auto& probe : pixelProbes_) {
        probe.changed = [this] {
            if (pixelSourceSlot_ >= 0) emit pixelTextsChanged(pixelSourceSlot_, pixelSourcePoint_);
        };
    }
    if (loader_) {
        connect(loader_, &ImageLoader::rawParametersChanged, this, [this](const QString& path) {
            reloadImage(path);
        });
        connect(loader_, &ImageLoader::rawPresetsChanged, this, [this] {
            for (const QString& path : std::as_const(paths_)) {
                if (RawPresetStore::isHeaderlessImage(path) && !loader_->rawParameters(path)) {
                    reloadImage(path);
                }
            }
        });
    }
    auto& bus = FileCatalogBus::instance();
    connect(&bus, &FileCatalogBus::fileMoved, this, &CompareController::applyFileMove);
    connect(&bus, &FileCatalogBus::fileRemoved, this, [this](const QString& path) {
        applyFileMove(path, {});
    });
    connect(&bus, &FileCatalogBus::fileEdited, this, &CompareController::reloadImage);
    connect(&bus, &FileCatalogBus::fileUndone, this, &CompareController::applyFileUndo);
    automaticFullLoadTimer_.setSingleShot(true);
    automaticFullLoadTimer_.setInterval(250);
    connect(&automaticFullLoadTimer_, &QTimer::timeout, this,
            &CompareController::requestAutomaticFullFrames);
    fileInformationVisible_ =
        PreferencesStore::value(PreferencesStore::Keys::kCompareFileInfoVisible, true).toBool();
    exifVisible_ = PreferencesStore::value(PreferencesStore::Keys::kCompareExifVisible, false).toBool();
    histogramVisible_ =
        PreferencesStore::value(PreferencesStore::Keys::kCompareHistogramVisible, false).toBool();
    pixelValueVisible_ =
        PreferencesStore::value(PreferencesStore::Keys::kComparePixelValueVisible, false).toBool();
    thumbnailVisible_ =
        PreferencesStore::value(PreferencesStore::Keys::kCompareThumbnailVisible, true).toBool();
}

CompareController::~CompareController() {
    {
        std::lock_guard lock(dispatchGuard_->mutex);
        dispatchGuard_->alive = false;
    }
    rotationPool_.waitForDone();
    if (!rotatingPaths_.isEmpty()) {
        FileOperationsService::instance().clearImageOperationPaths();
        rotatingPaths_.clear();
    }
}

ImageFramePtr CompareController::frame(int slot) const {
    return slot >= 0 && slot < frames_.size() ? frames_.at(slot) : ImageFramePtr{};
}

QString CompareController::slotError(int slot) const {
    return errors_.value(slot);
}

bool CompareController::slotLoading(int slot) const {
    return slot >= 0 && slot < paths_.size() && !frame(slot) && errors_.value(slot).isEmpty();
}

bool CompareController::canRotateSlot(int slot) const {
    if (slot < 0 || slot >= paths_.size())
        return false;
    return ImageTransformer::supportsEditing(paths_.at(slot));
}

QString CompareController::fileText(int slot) const {
    const auto value = frame(slot);
    if (!value)
        return errors_.value(slot);

    const QString path = paths_.value(slot);
    const QFileInfo info(path);
    const QString fileName = !value->metadata.fileName.isEmpty()
                                 ? value->metadata.fileName
                                 : info.fileName();
    const QSize imageSize = ComparisonPixelProbe::logicalFrameSize(*value);
    const QString resolution = formatDimensions(imageSize);
    const qint64 fileSize = value->metadata.fileSize;
    const QString sizeText = fileSize >= 0 ? formatFileSizeDecimal(fileSize) : QStringLiteral("—");
    return QStringLiteral("%1 · %2 · %3").arg(fileName, resolution, sizeText);
}

QString CompareController::cameraText(int slot) const {
    const auto value = frame(slot);
    const auto details = metadata_.value(slot);
    if (!value || !details.camera) return QCoreApplication::translate("ImageProperties", "No EXIF camera data");
    const auto& camera = *details.camera;
    QStringList parts;
    const QString model = QStringLiteral("%1 %2").arg(camera.make, camera.model).trimmed();
    if (!model.isEmpty()) parts.append(model);
    if (camera.exposureSeconds > 0.0) parts.append(camera.exposureSeconds < 1.0
        ? QStringLiteral("1/%1 s").arg(qRound(1.0 / camera.exposureSeconds))
        : QStringLiteral("%1 s").arg(camera.exposureSeconds, 0, 'g', 4));
    if (camera.aperture > 0.0) parts.append(QStringLiteral("f/%1").arg(camera.aperture, 0, 'g', 3));
    if (camera.iso > 0) parts.append(QStringLiteral("ISO %1").arg(camera.iso));
    if (camera.focalLengthMm > 0.0) parts.append(QStringLiteral("%1 mm").arg(camera.focalLengthMm, 0, 'g', 4));
    return parts.isEmpty()
        ? QCoreApplication::translate("ImageProperties", "No EXIF camera data")
        : parts.join(QStringLiteral(", "));
}

void CompareController::setPaths(const QStringList& requested) {
    const QStringList bounded = requested.mid(0, 4);
    if (bounded == paths_) return;
    clearPixelTexts();
    automaticFullLoadTimer_.stop();
    for (const LoadHandle& handle : previewHandles_) handle.cancel();
    for (const LoadHandle& handle : fullHandles_) handle.cancel();
    paths_ = bounded;
    frames_.fill({}, paths_.size());
    errors_.fill({}, paths_.size());
    generations_.resize(paths_.size());
    for (quint64& generation : generations_) generation = ++nextGeneration_;
    for (const auto& handle : metadataHandles_) handle.cancel();
    metadataHandles_.fill({}, paths_.size());
    metadata_.fill({}, paths_.size());
    for (const auto& handle : histogramHandles_) handle.cancel();
    histogramHandles_.fill({}, paths_.size());
    histogramGenerations_.resize(paths_.size());
    for (quint64& generation : histogramGenerations_) generation = ++nextHistogramGeneration_;
    histogramRequested_.fill(false, paths_.size());
    displayHistograms_.fill({}, paths_.size());
    previewHandles_.fill({}, paths_.size());
    fullHandles_.fill({}, paths_.size());
    fullRequested_.fill(false, paths_.size());
    fullResolution_.fill(false, paths_.size());
    holdCandidate_ = false;
    QJsonArray files;
    for (const QString& path : paths_) files.append(diagnostics::fileId(path));
    diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
                       QStringLiteral("compare.session_open"),
                       {{QStringLiteral("slots"), static_cast<int>(paths_.size())},
                        {QStringLiteral("files"), files}},
                       true);
    emit pathsChanged();
    emit holdCandidateChanged();
    refreshCanvas(-1, true);
    for (int slot = 0; slot < paths_.size(); ++slot) requestFrame(slot, paths_.at(slot));
}

void CompareController::closeSession() {
    const int slotCount = static_cast<int>(paths_.size());
    setPaths({});
    if (slotCount > 0)
        diagnostics::event(diagnostics::Level::Info, diagnostics::browse(),
                           QStringLiteral("compare.session_close"),
                           {{QStringLiteral("slots"), slotCount}}, true);
    if (canvas_) canvas_->setFrames({}, -1, true);
    // Shared caches survive session transitions; the loader enforces their budget.
}

void CompareController::reload() {
    if (paths_.isEmpty())
        return;
    const QStringList currentPaths = paths_;
    paths_.clear();
    setPaths(currentPaths);
}

void CompareController::retranslate() {
    bool histogramUpdated = false;
    for (int slot = 0; slot < displayHistograms_.size(); ++slot) {
        QVariantMap& entry = displayHistograms_[slot];
        if (entry.isEmpty()) continue;
        if (entry.value(QStringLiteral("valid")).toBool()) {
            QVariantList channels = entry.value(QStringLiteral("channels")).toList();
            for (QVariant& item : channels) {
                QVariantMap channel = item.toMap();
                channel.insert(QStringLiteral("name"),
                               QCoreApplication::translate("ImageProperties", "Luma"));
                item = channel;
            }
            entry.insert(QStringLiteral("channels"), channels);
            histogramUpdated = true;
            emit histogramChanged(slot);
        } else if (!entry.value(QStringLiteral("loading")).toBool() &&
                   entry.contains(QStringLiteral("summary"))) {
            entry.insert(QStringLiteral("summary"),
                         QCoreApplication::translate("ImageProperties", "Display histogram unavailable"));
            histogramUpdated = true;
            emit histogramChanged(slot);
        }
    }
    if (histogramUpdated) {
        ++histogramRevision_;
        emit histogramRevisionChanged();
    }
    ++revision_;
    emit revisionChanged();
    if (pixelSourceSlot_ >= 0) {
        emit pixelTextsChanged(pixelSourceSlot_, pixelSourcePoint_);
    }
}

void CompareController::reloadImage(const QString& path) {
    const auto slot = paths_.indexOf(path);
    if (slot < 0) return;
    previewHandles_[slot].cancel();
    fullHandles_[slot].cancel();
    fullRequested_[slot] = false;
    fullResolution_[slot] = false;
    requestFrame(static_cast<int>(slot), path);
}

void CompareController::applyFileMove(const QString& source, const QString& destination) {
    const qsizetype slot = paths_.indexOf(source);
    if (slot < 0) return;
    QStringList paths = paths_;
    if (destination.isEmpty()) paths.removeAt(slot);
    else paths[slot] = destination;
    setPaths(paths);
}

void CompareController::applyFileUndo(const QString& previousPath, const QString& restoredPath) {
    const qsizetype slot = paths_.indexOf(previousPath);
    if (slot < 0) return;
    QStringList paths = paths_;
    if (restoredPath.isEmpty()) paths.removeAt(slot);
    else paths[slot] = restoredPath;
    setPaths(paths);
}

void CompareController::requestFrame(int slot, const QString& path) {
    if (!loader_) return;
    std::optional<RawImageParameters> rawParameters = loader_->rawParameters(path);
    const QString suffix = QFileInfo(path).suffix().toLower();
    const quint64 generation = ++nextGeneration_;
    generations_[slot] = generation;
    const qreal dpr = canvas_ && canvas_->window() ? canvas_->window()->devicePixelRatio() : 1.0;
    const int slotCount = std::max(1, static_cast<int>(paths_.size()));
    QSize previewSize = canvas_ ? QSize(qRound(canvas_->width() * dpr / slotCount),
                                       qRound(canvas_->height() * dpr))
                                : QSize(1280, 1000);
    previewSize = previewSize.expandedTo(QSize(640, 480)).boundedTo(QSize(1920, 1600));
    const bool quick = ((rawParameters && rawParameters->isYuv()) ||
                        (!rawParameters && suffix == QStringLiteral("yuv"))) &&
        !loader_->isCached({path, DecodePurpose::Preview, previewSize, rawParameters, 0});
    requestPreview(slot, path, generation, previewSize, rawParameters, quick);
}

void CompareController::requestPreview(int slot, const QString& path, quint64 generation, QSize size,
                                       std::optional<RawImageParameters> raw, bool quick) {
    const QPointer<CompareController> self(this);
    previewHandles_[slot] = loader_->request(
        generation, {path, DecodePurpose::Preview, quick ? QSize(512, 512) : size, raw, 0},
        [self, slot, path, generation, size, raw, quick](quint64 id, const DecodeResult& result) {
            if (!self || id != generation || slot < 0 || slot >= self->generations_.size() ||
                self->generations_.at(slot) != generation || self->paths_.value(slot) != path || self->fullRequested_.value(slot) ||
                self->fullResolution_.value(slot)) return;
            if (!result.frame) {
                self->errors_[slot] = result.error;
                emit self->loadFailed(slot, result.error);
                ++self->revision_;
                emit self->revisionChanged();
                return;
            }
            self->errors_[slot].clear();
            const bool firstFrame = !self->frames_.value(slot);
            self->frames_[slot] = result.frame;
            self->fullResolution_[slot] = !result.frame->mappedPixels.isNull();
            self->metadata_[slot] = result.frame->metadata;
            if (self->exifVisible_) self->requestMetadata(slot);
            self->refreshCanvas(slot, firstFrame);
            self->clearHistograms(slot);
            if (self->histogramRequested_.value(slot)) self->requestHistogram(slot);
            emit self->frameChanged(slot, self->fullResolution_[slot]);
            ++self->revision_;
            emit self->revisionChanged();
            if (result.frame->needsPngDetail() || self->pixelValueVisible_ || self->histogramVisible_) {
                self->requestFullFrame(slot, LoadCategory::Interactive);
            } else if (quick) {
                QTimer::singleShot(0, self, [self, slot, path, generation, size, raw] {
                    if (self && self->paths_.value(slot) == path && self->generations_.value(slot) == generation &&
                        !self->fullRequested_.value(slot) && !self->fullResolution_.value(slot))
                        self->requestPreview(slot, path, generation, size, raw, false);
                });
            } else {
                self->automaticFullLoadTimer_.start();
            }
        }, RequestOptions{LoadCategory::Interactive, quick ? 30 : 20,
                          QStringLiteral("compare-preview")});
}

void CompareController::requestFullFrame(int slot, LoadCategory category) {
    if (!loader_ || slot < 0 || slot >= frames_.size() || !frames_.value(slot) ||
        fullRequested_.value(slot) || fullResolution_.value(slot)) {
        return;
    }
    fullRequested_[slot] = true;
    previewHandles_[slot].cancel();
    const quint64 generation = generations_.at(slot);
    const QString path = paths_.at(slot);
    const QPointer<CompareController> self(this);
    fullHandles_[slot] = loader_->request(
        generation, {path, DecodePurpose::Full, {}, {}, 0},
        [self, slot, generation](quint64 fullId, const DecodeResult& full) {
            if (!self || fullId != generation || slot < 0 ||
                slot >= self->generations_.size() ||
                self->generations_.at(slot) != generation) {
                return;
            }
            self->fullRequested_[slot] = false;
            if (!full.frame) {
                return;
            }
            self->fullResolution_[slot] = true;
            self->frames_[slot] = withPngDetail(self->frames_[slot], full.frame);
            self->refreshCanvas(slot, false);
            self->clearHistograms(slot);
            if (self->histogramRequested_.value(slot)) {
                self->requestHistogram(slot);
            }
            emit self->frameChanged(slot, true);
            ++self->revision_;
            emit self->revisionChanged();
        },
        RequestOptions{category, 0, QStringLiteral("compare-full")});
}

void CompareController::requestAutomaticFullFrames() {
    if (loader_ && !frames_.isEmpty() && (loader_->fastScrolling() || loader_->hasInteractiveWork())) {
        automaticFullLoadTimer_.start();
        return;
    }
    if (!loader_ || frames_.isEmpty() || !loader_->canAutomaticallyLoadFull(frames_)) {
        return;
    }
    for (int slot = 0; slot < frames_.size(); ++slot) {
        requestFullFrame(slot, LoadCategory::NearViewport);
    }
}

QString CompareController::rotateSlot(int slot, bool clockwise) {
    if (!loader_ || slot < 0 || slot >= paths_.size())
        return QCoreApplication::translate("FileOperations", "Select an image to rotate.");
    const QString path = paths_.at(slot);
    if (rotatingPaths_.contains(path))
        return {};
    auto& fileOps = FileOperationsService::instance();
    if (fileOps.hasPendingOperations())
        return FileOperationsService::transformInProgressMessage();
    const auto loadedRaw = loader_->rawParameters(path);
    auto raw = loadedRaw;
    const bool headerless = RawPresetStore::isHeaderlessImage(path);
    if (!raw && headerless) raw = RawPresetStore::resolveForFile(QFileInfo(path));
    if (!raw && headerless)
        return QCoreApplication::translate("FileOperations", "Configure the RAW/YUV dimensions and pixel format first.");
    rotatingPaths_.insert(path);
    fileOps.setImageOperationPaths({path});
    const QPointer<CompareController> self(this);
    const auto guard = dispatchGuard_;
    const QuarterTurn direction = clockwise ? QuarterTurn::Clockwise : QuarterTurn::CounterClockwise;
    rotationPool_.start([this, self, guard, slot, path, loadedRaw, raw, direction] {
        FileUndoItems batch;
        const QString error = FileOperationsService::runTrackedEdit(
            path, false, loadedRaw,
            [&] { return ImageTransformer::rotate(path, direction, raw); }, batch);
        const auto updatedRaw = error.isEmpty() ? RawPresetStore::loadForFile(path) : std::nullopt;
        std::lock_guard lock(guard->mutex);
        if (!guard->alive) return;
        QMetaObject::invokeMethod(
            this,
            [self, slot, path, error, updatedRaw, batch = std::move(batch)]() mutable {
                if (!self) return;
                self->rotatingPaths_.remove(path);
                auto& ops = FileOperationsService::instance();
                ops.clearImageOperationPaths();
                if (!error.isEmpty()) {
                    emit self->rotationFinished(slot, path, error);
                    return;
                }
                ops.recordUndo(FileUndoKind::ImageEdit, std::move(batch));
                if (self->loader_) {
                    self->loader_->invalidatePaths({path});
                    if (updatedRaw) self->loader_->setRawParameters(path, *updatedRaw);
                }
                emit self->imageTransformed(path);
                // FileCatalogBus::fileEdited triggers CompareController::reloadImage(path) once.
                FileCatalogBus::instance().publishEdited(path);
                emit self->rotationFinished(slot, path, {});
            },
            Qt::QueuedConnection);
    });
    return {};
}

QString CompareController::rotateClockwise(int slot) { return rotateSlot(slot, true); }

QString CompareController::rotateCounterClockwise(int slot) { return rotateSlot(slot, false); }

void CompareController::ensureFullFrames() {
    automaticFullLoadTimer_.stop();
    for (int slot = 0; slot < frames_.size(); ++slot) {
        requestFullFrame(slot, LoadCategory::Interactive);
    }
}

void CompareController::setSynchronized(bool enabled) {
    if (synchronized_ == enabled) return;
    synchronized_ = enabled;
    if (canvas_) canvas_->setSynchronized(enabled);
    emit synchronizedChanged();
}
void CompareController::setHoldCandidate(bool active) {
    if (frames_.size() != 2 || !frames_.value(0) || !frames_.value(1))
        active = false;
    if (holdCandidate_ == active) return;
    holdCandidate_ = active;
    if (canvas_) canvas_->setHoldCandidate(active);
    emit holdCandidateChanged();
    diagnostics::event(diagnostics::Level::Info, diagnostics::render(),
                       QStringLiteral("compare.hold_compare"),
                       {{QStringLiteral("active"), active}}, true);
}

void CompareController::setFileInformationVisible(bool visible) {
    if (fileInformationVisible_ == visible) return;
    fileInformationVisible_ = visible;
    PreferencesStore::setValue(PreferencesStore::Keys::kCompareFileInfoVisible, visible);
    emit fileInformationVisibleChanged();
}

void CompareController::requestMetadata(int slot) {
    if (slot < 0 || slot >= frames_.size() || !frames_.value(slot)) return;
    metadataHandles_[slot].cancel();
    const quint64 generation = generations_.at(slot);
    const QPointer<CompareController> self(this);
    metadataHandles_[slot] = loader_->requestMetadata(generation, frames_.at(slot),
        [self, slot, generation](quint64, const DecodeResult& result) {
            if (!self || slot >= self->generations_.size() || self->generations_.at(slot) != generation || !result.frame) return;
            self->metadata_[slot] = result.frame->metadata;
            ++self->revision_;
            emit self->revisionChanged();
        });
}

void CompareController::setExifVisible(bool visible) {
    if (exifVisible_ == visible) return;
    exifVisible_ = visible;
    if (visible) for (int slot = 0; slot < frames_.size(); ++slot) requestMetadata(slot);
    else for (const auto& handle : metadataHandles_) handle.cancel();
    PreferencesStore::setValue(PreferencesStore::Keys::kCompareExifVisible, visible);
    emit exifVisibleChanged();
}

void CompareController::setHistogramVisible(bool visible) {
    if (histogramVisible_ == visible) return;
    histogramVisible_ = visible;
    if (visible) {
        ensureFullFrames();
    }
    PreferencesStore::setValue(PreferencesStore::Keys::kCompareHistogramVisible, visible);
    emit histogramVisibleChanged();
}

void CompareController::setPixelValueVisible(bool visible) {
    if (pixelValueVisible_ == visible) return;
    pixelValueVisible_ = visible;
    if (visible) {
        ensureFullFrames();
    } else {
        clearPixelTexts();
    }
    PreferencesStore::setValue(PreferencesStore::Keys::kComparePixelValueVisible, visible);
    emit pixelValueVisibleChanged();
}

void CompareController::setThumbnailVisible(bool visible) {
    if (thumbnailVisible_ == visible) return;
    thumbnailVisible_ = visible;
    PreferencesStore::setValue(PreferencesStore::Keys::kCompareThumbnailVisible, visible);
    emit thumbnailVisibleChanged();
}

void CompareController::fitAll() {
    if (canvas_) canvas_->fitAll();
}

void CompareController::actualPixelsAll() {
    ensureFullFrames();
    if (canvas_) canvas_->actualPixelsAll();
}

void CompareController::attachCanvas(QObject* object) {
    auto* canvas = qobject_cast<QmlImageCanvas*>(object);
    if (!canvas) return;
    if (canvas_ == canvas) {
        refreshCanvas(-1, false);
        return;
    }
    if (canvasProbeConnection_) disconnect(canvasProbeConnection_);
    canvas_ = canvas;
    canvas_->setSampleRasterOnHover(false);
    // Hovering a RAW/YUV preview promotes it to the full decode so the readout can show exact
    // source samples, exactly like the gallery probe does.
    canvasProbeConnection_ = connect(canvas_, &QmlImageCanvas::pixelProbeFullResolutionRequested, this, [this](int slot) {
        requestFullFrame(slot, LoadCategory::Interactive);
    });
    refreshCanvas(-1, true);
}

void CompareController::refreshCanvas(int changedSlot, bool resetChangedView) {
    if (!canvas_) return;
    canvas_->setFrames(frames_, changedSlot, resetChangedView);
    canvas_->setSynchronized(synchronized_);
    canvas_->setHoldCandidate(holdCandidate_);
}

void CompareController::clearPixelTexts() {
    pixelSourceSlot_ = -1;
    for (auto& probe : pixelProbes_) probe.clear();
}

QVariantList CompareController::pixelTexts(int sourceSlot, int x, int y) {
    const auto source = frame(sourceSlot);
    // The canvas reports hover coordinates in a frame's zoom/pan space, so the source slot is
    // sampled directly and the remaining slots map through the normalized pixel center.
    const QSize sourceSize =
        source ? ComparisonPixelProbe::logicalFrameSize(*source) : QSize{};
    if (!source || sourceSize.isEmpty()) return {};
    pixelSourceSlot_ = sourceSlot;
    pixelSourcePoint_ = {x, y};
    const QPointF normalized = ComparisonPixelProbe::normalizedPixelCenter(pixelSourcePoint_, sourceSize);
    QVariantList values;
    values.reserve(frames_.size());
    for (int candidateSlot = 0; candidateSlot < frames_.size(); ++candidateSlot) {
        const auto& candidate = frames_.at(candidateSlot);
        auto& probe = pixelProbes_[size_t(candidateSlot)];
        if (!candidate || !candidate->mappedPixels.tiles) probe.clear();
        if (!candidate) {
            values.append(QString{});
            continue;
        }
        ComparisonPixelSample sample;
        if (candidate->mappedPixels.tiles) {
            const QSize size = ComparisonPixelProbe::logicalFrameSize(*candidate);
            const QPoint point = candidateSlot == sourceSlot ? pixelSourcePoint_
                : QPoint(int(normalized.x() * size.width()), int(normalized.y() * size.height()));
            probe.request(candidate, point, size);
            if (const auto* ready = probe.sample()) {
                sample = *ready;
            } else {
                values.append(QCoreApplication::translate("FileOperations", "Loading pixel data…"));
                continue;
            }
        } else {
            sample = candidateSlot == sourceSlot
                ? ComparisonPixelProbe::sampleAtLogicalPixel(*candidate, pixelSourcePoint_, sourceSize)
                : ComparisonPixelProbe::sample(*candidate, normalized);
        }
        values.append(sample.valid
                          ? QStringLiteral("(%1,%2) %3")
                                .arg(sample.displayPixel.x())
                                .arg(sample.displayPixel.y())
                                .arg(sample.sourceValueText())
                          : QCoreApplication::translate("ImageProperties", "Outside image"));
    }
    return values;
}

void CompareController::requestHistogram(int slot) {
    if (slot < 0 || slot >= frames_.size()) return;
    histogramRequested_[slot] = true;
    if (!frames_.value(slot)) return;
    requestFullFrame(slot, LoadCategory::Interactive);
    // A preview has already changed the pixel distribution. Wait for the full decode.
    if (!fullResolution_.value(slot)) return;
    const QVariantMap& existing = displayHistograms_.at(slot);
    if (existing.value(QStringLiteral("valid")).toBool() ||
        existing.value(QStringLiteral("loading")).toBool()) return;
    displayHistograms_[slot] = {{QStringLiteral("loading"), true}};
    ++histogramRevision_;
    emit histogramRevisionChanged();
    emit histogramChanged(slot);
    const quint64 generation = ++nextHistogramGeneration_;
    histogramGenerations_[slot] = generation;
    const ImageFramePtr frame = frames_.at(slot);
    const QPointer<CompareController> self(this);
    histogramHandles_[slot] = loader_->requestAnalysis([frame](const auto& cancelled) {
        return displayHistogramMap(DisplayHistogramAnalyzer::analyzeLuma(*frame, cancelled));
    }, [self, slot, generation](QVariantMap result) {
        if (self) self->completeHistogram(slot, generation, std::move(result));
    });
}

QVariantMap CompareController::histogram(int slot) const {
    return slot >= 0 && slot < frames_.size() ? displayHistograms_.value(slot) : QVariantMap{};
}

void CompareController::completeHistogram(int slot, quint64 generation, QVariantMap value) {
    if (slot < 0 || slot >= histogramGenerations_.size()
        || histogramGenerations_.at(slot) != generation) return;
    displayHistograms_[slot] = std::move(value);
    ++histogramRevision_;
    emit histogramChanged(slot);
    emit histogramRevisionChanged();
}

void CompareController::clearHistograms(int slot) {
    if (slot < 0 || slot >= frames_.size()) return;
    histogramHandles_[slot].cancel();
    histogramGenerations_[slot] = ++nextHistogramGeneration_;
    displayHistograms_[slot] = {};
    ++histogramRevision_;
    emit histogramChanged(slot);
    emit histogramRevisionChanged();
}

} // namespace mvpview
