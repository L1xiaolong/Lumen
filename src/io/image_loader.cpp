#include "io/image_loader.h"

#include "core/platform_path.h"
#include <QSet>

#include "io/jpeg_stripe_cache.h"
#include "diagnostics/diagnostics.h"
#include "core/nominal_gpu_bytes.h"
#include "io/metadata_reader.h"
#include "io/raw_image_decoder.h"
#include "io/raw_preset_store.h"
#include "io/thumbnail_disk_cache.h"

#include <QFileInfo>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QImageReader>
#include <QMetaObject>
#include <QMutexLocker>
#include <QPointer>
#include <QThread>
#include <QThreadPool>

#include <limits>
#include <new>
#include <exception>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <sys/sysctl.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

namespace mvpview {
namespace {

// Enumeration filters (hidden names, symlinks) must not reject a file explicitly
// opened from Explorer, Finder or a file dialog.
bool readableImageSource(const QFileInfo& file) {
    return file.isFile() && file.isReadable();
}

int priorityFor(const RequestOptions& options) {
    int base = 0;
    switch (options.category) {
    case LoadCategory::Interactive: base = 100; break;
    case LoadCategory::VisibleThumbnail: base = 60; break;
    case LoadCategory::NearViewport: base = 20; break;
    case LoadCategory::Metadata: base = -20; break;
    case LoadCategory::Background: base = -60; break;
    }
    return base + options.priorityAdjustment;
}

QString cacheKeyPrefix(const DecodeRequest& request, const QString& path, qint64 size, qint64 modifiedMs) {
    QString key = path + QLatin1Char('|') + QString::number(size) +
        QLatin1Char('|') + QString::number(modifiedMs) +
        QLatin1Char('|') + QString::number(request.maximumSize.width()) + QLatin1Char('x') +
        QString::number(request.maximumSize.height()) + QLatin1Char('|') +
        QString::number(static_cast<int>(request.purpose) + (request.metadataSource ? 100 : 0) +
                        (request.requireDisplayImage ? 200 : 0));
    if (request.purpose == DecodePurpose::Region) {
        const QRect region = request.sourceRegion;
        key += QStringLiteral("|%1,%2,%3,%4").arg(region.x()).arg(region.y())
                   .arg(region.width()).arg(region.height());
    }
    if (request.frameIndex && *request.frameIndex !=
        (request.rawParameters ? request.rawParameters->frameIndex : 0)) {
        key += QStringLiteral("|frame=%1").arg(*request.frameIndex);
    }
    return key;
}

QString computeDisplayRevision(const IImageDecoder& decoder) {
    return QString::fromLatin1(QCryptographicHash::hash(decoder.cacheIdentity().toUtf8(),
        QCryptographicHash::Sha256).toHex().left(16));
}

} // namespace

void LoadHandle::cancel() const {
    if (!state_) return;
    const QMutexLocker nextLock(&state_->nextMutex);
    if (state_->next) LoadHandle(state_->next).cancel();
    bool expected = false;
    if (state_->cancelled.compare_exchange_strong(expected, true, std::memory_order_relaxed) &&
        state_->activeConsumers) {
        int consumers = state_->activeConsumers->load(std::memory_order_relaxed);
        while (consumers > 0 &&
               !state_->activeConsumers->compare_exchange_weak(
                   consumers, consumers == 1 ? -1 : consumers - 1, std::memory_order_relaxed)) {
        }
        if (consumers == 1) {
            if (auto budget = state_->workingBudget.lock()) budget->wakeWaiters();
            if (auto budget = state_->resultBudget.lock()) budget->wakeWaiters();
        }
    }
}

bool LoadHandle::isCancelled() const {
    return state_ && state_->cancelled.load(std::memory_order_relaxed);
}

ImageLoader::ImageLoader(std::shared_ptr<const IImageDecoder> decoder, QObject* parent,
                         std::shared_ptr<ThumbnailDiskCache> diskCache)
    : QObject(parent), decoder_(std::move(decoder)),
      diskCache_(diskCache ? std::move(diskCache) : std::make_shared<ThumbnailDiskCache>()) {
    Q_ASSERT(decoder_);
    statClock_.start();
    RawPresetStore::preload();
    const auto cacheObserver = [ledger = cacheAccounting_](const ImageFramePtr& frame, bool added) {
        PixelStorageFootprint footprint; frame->appendPixelStorage(footprint);
        ledger->adjust(footprint, added);
    };
    thumbnailCache_.setObserver(cacheObserver);
    previewCache_.setObserver(cacheObserver);
    fullCache_.setObserver(cacheObserver);
    const auto cacheRetirer = [this](auto owner, qsizetype cost) {
        retireCacheOwner(std::move(owner), cost);
    };
    thumbnailCache_.setRetirer(cacheRetirer);
    previewCache_.setRetirer(cacheRetirer);
    fullCache_.setRetirer(cacheRetirer);
    sourceCache_->setRetirer(cacheRetirer);
    setMemoryBudget(recommendedMemoryBudget());
    pool_.setMaxThreadCount(qBound(2, QThread::idealThreadCount() - 1, 6));
    pool_.setExpiryTimeout(10'000);
    serializedPool_.setMaxThreadCount(1);
    serializedPool_.setExpiryTimeout(10'000);
    writePool_.setMaxThreadCount(1);
    retirePool_.setMaxThreadCount(1);
    retirePool_.setExpiryTimeout(10'000);
    dispatchTimer_.setInterval(16);
    connect(&dispatchTimer_, &QTimer::timeout, this, &ImageLoader::dispatch);
    dispatchWake_.setSingleShot(true);
    dispatchWake_.setInterval(0);
    connect(&dispatchWake_, &QTimer::timeout, this, &ImageLoader::dispatch);
    // Demand-driven single-shot reclamation timer (0 Hz when idle).
    resourceMaintenanceTimer_.setSingleShot(true);
    resourceMaintenanceTimer_.setInterval(150);
    connect(&resourceMaintenanceTimer_, &QTimer::timeout, this, &ImageLoader::reclaimInactiveResources);
    backgroundTrimTimer_.setSingleShot(true);
    backgroundTrimTimer_.setInterval(5000);
    connect(&backgroundTrimTimer_, &QTimer::timeout, this, &ImageLoader::trimForBackground);
    if (auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        sawActiveApplication_ = guiApp->applicationState() == Qt::ApplicationActive;
        connect(guiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive) {
                sawActiveApplication_ = true;
                backgroundTrimTimer_.stop();
                restoreFromBackground();
            } else if (sawActiveApplication_ && !viewerStandby_) {
                if (!backgroundTrimTimer_.isActive()) backgroundTrimTimer_.start();
            }
        });
    }
}

ImageLoader::~ImageLoader() {
    dispatchTimer_.stop();
    dispatchWake_.stop();
    resourceMaintenanceTimer_.stop();
    backgroundTrimTimer_.stop();
    for (auto& job : inFlight_) job.activeConsumers->store(-1);
    resultBufferBudget_->close(); // Wake workers before waiting for them on the GUI thread.
    decodeWorkingBudget_->close();
    pool_.waitForDone();
    serializedPool_.waitForDone();
    // Empty caches while their retirement callbacks and writer are still alive.
    sourceCache_->clear();
    thumbnailCache_.clear();
    previewCache_.clear();
    fullCache_.clear();
    sourceCache_->setRetirer({});
    writePool_.waitForDone();
    retirePool_.waitForDone();
}

LoadHandle ImageLoader::request(quint64 requestId, DecodeRequest request, Callback callback,
                                int priority) {
    return requestImpl(requestId, std::move(request), std::move(callback), priority);
}

LoadHandle ImageLoader::request(quint64 requestId, DecodeRequest request, Callback callback,
                                RequestOptions options) {
    return requestImpl(requestId, std::move(request), std::move(callback), priorityFor(options), options.viewportManaged);
}

LoadHandle ImageLoader::requestFirstPreview(quint64 requestId, DecodeRequest request, Callback callback,
                                           RequestOptions options, const QFileInfo& inspectedFile) {
    std::optional<FileSnapshot> snapshot;
    // Launch routing already inspected this file. Reuse its stat information, while
    // leaving headerless RAW preset discovery on the ordinary worker path.
    if (inspectedFile.filePath() == request.path && !RawPresetStore::isHeaderlessImage(request.path)) {
        snapshot = FileSnapshot{
            .absolutePath = inspectedFile.absoluteFilePath(),
            .size = inspectedFile.size(),
            .modifiedMs = inspectedFile.lastModified().toMSecsSinceEpoch(),
            .browsable = readableImageSource(inspectedFile),
            .inferredRawParameters = std::nullopt,
        };
    }
    const auto handle = requestImpl(requestId, std::move(request), std::move(callback),
                                    priorityFor(options), options.viewportManaged, std::move(snapshot));
    if (handle) startQueuedRequests();
    return handle;
}

LoadHandle ImageLoader::requestAnalysis(AnalysisWork work, std::function<void(QVariantMap)> callback) {
    if (inFlight_.size() >= 512) { callback({}); return {}; }
    auto state = std::make_shared<LoadHandle::State>();
    state->activeConsumers = std::make_shared<std::atomic_int>(1);
    const auto consumers = state->activeConsumers;
    const QString key = QStringLiteral("analysis:%1").arg(++nextInFlightGeneration_);
    InFlightRequest job; job.priority = -20; job.generation = nextInFlightGeneration_; job.queuedAt.start();
    job.activeConsumers = consumers;
    const QPointer<ImageLoader> self(this);
    job.work = [self, consumers, key, work = std::move(work), callback = std::move(callback)] {
        const auto cancelled = [consumers] { return consumers->load() <= 0; };
        QVariantMap result = cancelled() ? QVariantMap{} : work(cancelled);
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, consumers, key, result = std::move(result), callback] {
            if (!self) return;
            --self->parallelRunning_;
            self->completions_.push_back([self, consumers, key, result, callback] {
                if (!self) return;
                self->inFlight_.remove(key);
                if (consumers->load() > 0) callback(result);
            });
            self->scheduleDispatch();
        }, Qt::QueuedConnection);
    };
    inFlight_.insert(key, std::move(job));
    scheduleDispatch();
    return LoadHandle(state);
}

LoadHandle ImageLoader::requestMetadata(quint64 id, ImageFramePtr frame, Callback callback) {
    if (!frame) return {};
    DecodeRequest request{frame->metadata.path, DecodePurpose::Full};
    request.metadataSource = std::move(frame);
    return this->request(id, std::move(request), std::move(callback),
                         RequestOptions{LoadCategory::Metadata, 0, QStringLiteral("metadata")});
}

LoadHandle ImageLoader::requestMetadata(quint64 id, const QString& path, Callback callback) {
    auto frame = std::make_shared<ImageFrame>();
    const QFileInfo file(path);
    frame->metadata.path = path;
    frame->metadata.fileName = file.fileName();
    frame->metadata.format = file.suffix().toUpper();
    frame->metadata.fileSize = file.size();
    frame->metadata.modifiedAt = file.lastModified();
    return requestMetadata(id, std::move(frame), std::move(callback));
}

LoadHandle ImageLoader::requestImpl(quint64 requestId, DecodeRequest request, Callback callback,
                                    int priority, bool viewportManaged, std::optional<FileSnapshot> snapshot) {
    Q_ASSERT(thread() == QThread::currentThread());
    if (!snapshot) {
        if (!request.rawParameters) request.rawParameters = rawParameters(request.path);
        const bool inferParameters = !request.rawParameters && !request.metadataSource &&
                                     RawPresetStore::isHeaderlessImage(request.path);
        // Zero-hop fast path: when the path has a fresh FileSnapshot (within TTL and not
        // invalidated by QFileSystemWatcher / edits), serve RAM-cached frames synchronously
        // without spawning a worker stat job or round-tripping through QueuedConnection.
        if (auto fresh = freshFileSnapshot(request.path, inferParameters)) {
            if (!request.metadataSource && fresh->browsable) {
                DecodeRequest probe = request;
                if (probe.purpose == DecodePurpose::Preview && probe.maximumSize.isValid()) {
                    const int edge = std::max(probe.maximumSize.width(), probe.maximumSize.height());
                    for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
                        if (edge <= bucket) { probe.maximumSize = QSize(bucket, bucket); break; }
                    }
                }
                if (!probe.rawParameters) probe.rawParameters = fresh->inferredRawParameters;
                const bool rockchip = RawImageDecoder::isRockchipRaw(probe.path);
                if (!probe.rawParameters && !rockchip &&
                    decoder_->executionMode(probe.path) == DecodeExecutionMode::Parallel) {
                    probe.requireDisplayImage = false;
                }
                const QString decoderIdentity = decoder_->cacheIdentity();
                const auto candidateKey = [&fresh, &decoderIdentity](const DecodeRequest& candidate) {
                    return cacheKeyPrefix(candidate, fresh->absolutePath, fresh->size, fresh->modifiedMs) +
                        QLatin1Char('|') +
                        (candidate.rawParameters ? candidate.rawParameters->cacheKey() : QStringLiteral("encoded")) +
                        QLatin1Char('|') + decoderIdentity;
                };
                ImageFramePtr hit;
                if (probe.purpose == DecodePurpose::Preview) {
                    DecodeRequest candidate = probe;
                    candidate.purpose = DecodePurpose::Full;
                    candidate.maximumSize = {};
                    hit = fullCache_.get(candidateKey(candidate));
                    if (!hit && probe.maximumSize.isValid()) {
                        for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
                            if (bucket < probe.maximumSize.width()) continue;
                            candidate = probe;
                            candidate.maximumSize = QSize(bucket, bucket);
                            if ((hit = previewCache_.get(candidateKey(candidate)))) break;
                        }
                    }
                } else if (probe.purpose == DecodePurpose::Thumbnail && probe.maximumSize.isValid()) {
                    const int edge = std::max(probe.maximumSize.width(), probe.maximumSize.height());
                    for (const int bucket : {128, 256, 384, 512}) {
                        if (bucket < edge) continue;
                        DecodeRequest candidate = probe;
                        candidate.maximumSize = QSize(bucket, bucket);
                        if ((hit = thumbnailCache_.get(candidateKey(candidate)))) break;
                    }
                }
                if (!hit) hit = cacheFor(probe.purpose).get(candidateKey(probe));
                if (hit) {
                    if (probe.purpose == DecodePurpose::Preview && priority >= 100) {
                        scheduleJpegStripes(probe.path, hit->metadata.sourceSize);
                    }
                    if (probe.purpose == DecodePurpose::Thumbnail) {
                        const QSize sourceSize = hit->metadata.sourceSize.isValid()
                                                     ? hit->metadata.sourceSize
                                                     : hit->descriptor.size;
                        const int validBits = hit->rawParameters
                                                  ? hit->rawParameters->validBits()
                                                  : hit->descriptor.validBits;
                        if (!probe.frameIndex) emit thumbnailMetadataReady(probe.path, sourceSize, validBits);
                    }
                    callback(requestId, {std::move(hit), {}});
                    return {};
                }
            }
        }
        if (inFlight_.size() >= 512 && priority < 60) {
            callback(requestId, {{}, QCoreApplication::translate("ImageDecoder", "Background queue is full")});
            return {};
        }
        const int presetRevision = rawPresetRevision_;
        FileSnapshot previous;
        if (inferParameters) {
            const auto existing = fileSnapshots_.constFind(request.path);
            if (existing != fileSnapshots_.cend()) previous = existing->snapshot;
        }
        auto state = std::make_shared<LoadHandle::State>();
        state->activeConsumers = std::make_shared<std::atomic_int>(1);
        state->workingBudget = decodeWorkingBudget_;
        state->resultBudget = resultBufferBudget_;
        const QString key = QStringLiteral("stat:%1").arg(++nextInFlightGeneration_);
        InFlightRequest job;
        job.activeConsumers = state->activeConsumers;
        job.generation = nextInFlightGeneration_;
        job.path = request.path;
        job.priority = priority;
        job.purpose = request.purpose;
        job.viewportPriorityKnown = !viewports_.isEmpty();
        job.pending.push_back({requestId, {}, state, priority, viewportManaged});
        job.queuedAt.start();
        const QPointer<ImageLoader> self(this);
        job.work = [self, key, state, requestId, request = std::move(request),
                    callback = std::move(callback), priority, viewportManaged, inferParameters,
                    presetRevision, previous]() mutable {
            FileSnapshot info;
            if (!state->cancelled.load()) {
                const QFileInfo file(request.path);
                info.absolutePath = file.absoluteFilePath();
                info.browsable = readableImageSource(file);
                info.size = file.size();
                info.modifiedMs = file.lastModified().toMSecsSinceEpoch();
                info.presetRevision = presetRevision;
                if (info.browsable && inferParameters && !state->cancelled.load()) {
                    const bool unchanged = previous.rawParametersChecked &&
                                           previous.size == info.size && previous.modifiedMs == info.modifiedMs;
                    info.rawParametersChecked = true;
                    info.inferredRawParameters = unchanged ? previous.inferredRawParameters
                                                           : RawPresetStore::resolveForFile(file);
                }
            }
            QMetaObject::invokeMethod(self, [self, key, state, requestId, request = std::move(request),
                                            callback = std::move(callback), priority, viewportManaged,
                                            info, inferParameters, presetRevision]() mutable {
                if (!self) return;
                --self->parallelRunning_;
                self->inFlight_.remove(key);
                self->scheduleDispatch();
                if (state->cancelled.load()) return;
                const bool retry = inferParameters && presetRevision != self->rawPresetRevision_;
                if (!retry) {
                    info.validatedAtMs = self->statClock_.elapsed();
                    self->putFileSnapshot(request.path, info);
                }
                auto next = self->requestImpl(requestId, std::move(request),
                    [state, callback = std::move(callback)](quint64 id, const DecodeResult& result) {
                        if (!state->cancelled.load()) callback(id, result);
                    }, priority, viewportManaged, retry ? std::nullopt : std::optional(info));
                const QMutexLocker lock(&state->nextMutex);
                state->next = next.state_;
                if (state->cancelled.load()) next.cancel();
            }, Qt::QueuedConnection);
        };
        inFlight_.insert(key, std::move(job));
        scheduleDispatch();
        return LoadHandle(state);
    }
    if (request.purpose == DecodePurpose::Preview && request.maximumSize.isValid()) {
        const int edge = std::max(request.maximumSize.width(), request.maximumSize.height());
        for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
            if (edge <= bucket) { request.maximumSize = QSize(bucket, bucket); break; }
        }
    }
    const int consumerPriority = priority;
    if (request.purpose == DecodePurpose::Thumbnail) {
        const int demand = viewportPriority(request.path);
        if (demand > -1000) priority = viewportManaged ? demand : std::max(priority, demand);
    }
    const auto& sourceInfo = *snapshot;
    if (!sourceInfo.browsable) {
        callback(requestId, {{}, QCoreApplication::translate("ImageDecoder", "File is unreadable or unavailable")});
        return {};
    }
    if (!request.rawParameters) {
        request.rawParameters = rawParameters(request.path);
        if (!request.rawParameters) request.rawParameters = sourceInfo.inferredRawParameters;
    }
    if (!request.rawParameters && !request.metadataSource &&
        RawPresetStore::isHeaderlessImage(request.path)) {
        emit rawParametersRequired(sourceInfo.absolutePath);
        callback(requestId, {{}, QCoreApplication::translate("RawParameters", "Set image parameters"), true});
        return {};
    }
    const bool rockchip = RawImageDecoder::isRockchipRaw(request.path);
    if (!request.rawParameters && !rockchip &&
        decoder_->executionMode(request.path) == DecodeExecutionMode::Parallel)
        request.requireDisplayImage = false; // Encoded images already contain their full CPU image.
    const QString keyPrefix = cacheKeyPrefix(request, sourceInfo.absolutePath, sourceInfo.size, sourceInfo.modifiedMs);
    const QString decoderIdentity = decoder_->cacheIdentity();
    const auto candidateKey = [&sourceInfo, &decoderIdentity](const DecodeRequest& candidate) {
        return cacheKeyPrefix(candidate, sourceInfo.absolutePath, sourceInfo.size, sourceInfo.modifiedMs) + QLatin1Char('|') +
            (candidate.rawParameters ? candidate.rawParameters->cacheKey() : QStringLiteral("encoded")) +
            QLatin1Char('|') + decoderIdentity;
    };
    const QString key = keyPrefix + QLatin1Char('|') +
        (request.rawParameters ? request.rawParameters->cacheKey() : QStringLiteral("encoded")) +
        QLatin1Char('|') + decoderIdentity;
    ImageFramePtr reusable;
    if (request.purpose == DecodePurpose::Preview) {
        DecodeRequest candidate = request; candidate.purpose = DecodePurpose::Full; candidate.maximumSize = {};
        reusable = fullCache_.get(candidateKey(candidate));
        if (!reusable && request.maximumSize.isValid()) for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
            if (bucket < request.maximumSize.width()) continue;
            candidate = request; candidate.maximumSize = QSize(bucket, bucket);
            if ((reusable = previewCache_.get(candidateKey(candidate)))) break;
        }
    }
    if (!reusable && request.purpose == DecodePurpose::Thumbnail && request.maximumSize.isValid()) {
        for (const int bucket : {128, 256, 384, 512}) {
            if (bucket < std::max(request.maximumSize.width(), request.maximumSize.height())) continue;
            auto candidate = request; candidate.maximumSize = QSize(bucket, bucket);
            if ((reusable = thumbnailCache_.get(candidateKey(candidate)))) break;
        }
    }
    if (auto cached = reusable ? reusable : cacheFor(request.purpose).get(key)) {
        if (request.purpose == DecodePurpose::Preview && priority >= 100)
            scheduleJpegStripes(request.path, cached->metadata.sourceSize);

        if (request.purpose == DecodePurpose::Thumbnail) {
            const QSize sourceSize = cached->metadata.sourceSize.isValid()
                                         ? cached->metadata.sourceSize
                                         : cached->descriptor.size;
            const int validBits = cached->rawParameters
                                      ? cached->rawParameters->validBits()
                                      : cached->descriptor.validBits;
            if (!request.frameIndex) emit thumbnailMetadataReady(request.path, sourceSize, validBits);
        }
        callback(requestId, {std::move(cached), {}});
        return {};
    }
    ImageFramePtr thumbnailSource;
    if (request.purpose == DecodePurpose::Thumbnail && request.maximumSize.isValid()) {
        const int edge = std::max(request.maximumSize.width(), request.maximumSize.height());
        const auto adequate = [edge](const ImageFramePtr& frame) {
            const auto* image = frame ? frame->qImage() : nullptr;
            if (!image || image->isNull()) return false;
            const QSize source = frame->metadata.sourceSize;
            return std::max(image->width(), image->height()) >= edge ||
                (source.isValid() && std::max(source.width(), source.height()) <= edge);
        };
        // Prefer the smallest prepared display preview, not a full source allocation.
        for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
            if (bucket < edge || thumbnailSource) continue;
            for (const bool cpuDisplay : {false, true}) {
                auto candidate = request; candidate.purpose = DecodePurpose::Preview;
                candidate.maximumSize = {bucket, bucket}; candidate.requireDisplayImage = cpuDisplay;
                auto source = previewCache_.get(candidateKey(candidate));
                if (adequate(source)) { thumbnailSource = std::move(source); break; }
            }
        }
        if (!thumbnailSource) for (const bool cpuDisplay : {false, true}) {
            auto candidate = request; candidate.purpose = DecodePurpose::Full;
            candidate.maximumSize = {}; candidate.requireDisplayImage = cpuDisplay;
            auto source = fullCache_.get(candidateKey(candidate));
            if (adequate(source)) { thumbnailSource = std::move(source); break; }
        }
    }
    if (inFlight_.size() >= 512 && priority < 60) {
        callback(requestId, {{}, QCoreApplication::translate("ImageDecoder", "Background queue is full")});
        return {};
    }
    auto state = std::make_shared<LoadHandle::State>();
    state->workingBudget = decodeWorkingBudget_;
    state->resultBudget = resultBufferBudget_;
    if (auto found = inFlight_.find(key); found != inFlight_.end()) {
        int consumers = found->activeConsumers->load(std::memory_order_relaxed);
        while (consumers >= 0) {
            if (found->activeConsumers->compare_exchange_weak(
                    consumers, consumers + 1, std::memory_order_relaxed)) {
                state->activeConsumers = found->activeConsumers;
                found->pending.push_back({requestId, std::move(callback), state, consumerPriority, viewportManaged});
                found->priority = std::max(found->priority, priority);
                if (found->workingPriority) found->workingPriority->store(found->priority);
                decodeWorkingBudget_->wakeWaiters();
                scheduleDispatch();
                return LoadHandle(state);
            }
        }
        // The worker already committed to skipping an unobserved request. Replace that
        // generation instead of attaching a new consumer to a result that will be empty.
        inFlight_.erase(found);
    }
    auto activeConsumers = std::make_shared<std::atomic_int>(1);
    state->activeConsumers = activeConsumers;
    InFlightRequest inFlight;
    inFlight.activeConsumers = activeConsumers;
    inFlight.generation = ++nextInFlightGeneration_;
    const quint64 generation = inFlight.generation;
    inFlight.path = request.path;
    inFlight.priority = priority;
    inFlight.workingPriority = std::make_shared<std::atomic_int>(priority);
    inFlight.purpose = request.purpose;
    inFlight.viewportPriorityKnown = !viewports_.isEmpty();
    // Resizing a cached preview or extracting an embedded RAW thumbnail does not
    // enter the decoder's serialized full-decode pool. Retain the dispatch decision
    // so completion returns the same worker slot.
    const bool serialized = !request.metadataSource && !thumbnailSource &&
        request.purpose != DecodePurpose::Thumbnail &&
        decoder_->executionMode(request.path) == DecodeExecutionMode::Serialized;
    inFlight.serialized = serialized;
    inFlight.queuedAt.start();
    request.activeConsumers = activeConsumers;
    request.sourceCache = sourceCache_;
    inFlight.pending.push_back({requestId, std::move(callback), state, consumerPriority, viewportManaged});
    inFlight_.insert(key, std::move(inFlight));

    const QPointer<ImageLoader> self(this);
    const auto decoder = decoder_;
    const auto diskCache = diskCache_;
    const auto pendingWrites = pendingWrites_;
    const auto resultBufferBudget = resultBufferBudget_;
    const auto decodeWorkingBudget = decodeWorkingBudget_;
    const auto residentAccounting = residentAccounting_;
    const auto workingPriority = inFlight_[key].workingPriority;
    // Preserve this request's file-version snapshot, rather than re-stat a file
    // that may have changed by the time its decode is delivered.
    QStringList obsoletePreviewPrefixes, coveringPreviewPrefixes;
    QString coveringFullPrefix;
    if (!request.metadataSource &&
        (request.purpose == DecodePurpose::Preview || request.purpose == DecodePurpose::Full)) {
        auto candidate = request;
        candidate.purpose = DecodePurpose::Full;
        candidate.maximumSize = {};
        coveringFullPrefix = cacheKeyPrefix(candidate, sourceInfo.absolutePath, sourceInfo.size, sourceInfo.modifiedMs);
        candidate.purpose = DecodePurpose::Preview;
        const int edge = std::max(request.maximumSize.width(), request.maximumSize.height());
        for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
            candidate.maximumSize = {bucket, bucket};
            if ((request.purpose == DecodePurpose::Full && request.maximumSize.isEmpty()) ||
                (request.purpose == DecodePurpose::Preview && edge <= 2560 && bucket < edge))
                obsoletePreviewPrefixes.append(cacheKeyPrefix(candidate, sourceInfo.absolutePath, sourceInfo.size, sourceInfo.modifiedMs));
            else if (bucket > edge)
                coveringPreviewPrefixes.append(cacheKeyPrefix(candidate, sourceInfo.absolutePath, sourceInfo.size, sourceInfo.modifiedMs));
        }
    }
    if (request.rawParameters && !RawPresetStore::isHeaderlessImage(request.path)) {
        // Keep discovered defaults in the cache key, but let the camera decoder
        // recompute them when unpacking reveals more about the sensor.
        const QString parameterKey = PlatformPath::canonicalKey(sourceInfo.absolutePath);
        const QReadLocker lock(&rawParametersLock_);
        const auto defaults = rawParameters_.constFind(parameterKey);
        if (defaults != rawParameters_.cend() &&
            !rawParameterRevisions_.contains(parameterKey) &&
            defaults->cacheKey() == request.rawParameters->cacheKey()) {
            request.rawParameters.reset();
        }
    }
    const QString headerlessKey = request.rawParameters && RawPresetStore::isHeaderlessImage(request.path)
        ? request.rawParameters->cacheKey() : QString{};
    const int presetRevision = rawPresetRevision_;
    inFlight_[key].work =
        [self, decoder, diskCache, request = std::move(request), key, keyPrefix, decoderIdentity, generation,
         activeConsumers, pendingWrites, resultBufferBudget, decodeWorkingBudget, workingPriority, residentAccounting,
         obsoletePreviewPrefixes, coveringPreviewPrefixes, coveringFullPrefix, serialized,
         headerlessKey, presetRevision, rockchip,
         thumbnailSource = std::move(thumbnailSource)]() mutable {
            std::shared_ptr<ResultBufferBudget::Reservation> workingReservation;
            qint64 workingWaitMs = 0;
            request.reserveWorkingMemory = [&](qsizetype bytes) {
                workingReservation.reset();
                QElapsedTimer wait; wait.start();
                workingReservation = decodeWorkingBudget->reserve(bytes,
                    [&request] { return request.isCancelled(); },
                    [workingPriority] { return workingPriority->load(); });
                workingWaitMs += wait.elapsed();

                return bool(workingReservation);
            };
            DecodeResult result;
            const bool abandoned = request.isCancelled();
            std::shared_ptr<ResultBufferBudget::Reservation> resultReservation;
            QElapsedTimer decodeTimer;
            bool diskHit = false;
            qint64 decodeElapsedMs = 0;
            try {
                if (!abandoned && !thumbnailSource && request.purpose == DecodePurpose::Thumbnail) {
                    QImage cachedImage = diskCache->load(key);
                    if (!cachedImage.isNull()) {
                        const QFileInfo info(request.path);
                        auto frame = std::make_shared<ImageFrame>();
                        frame->descriptor.size = cachedImage.size();
                        frame->metadata.path = info.absoluteFilePath();
                        frame->metadata.fileName = info.fileName();
                        frame->metadata.format = info.suffix().toUpper();
                        frame->metadata.fileSize = info.size();
                        frame->metadata.modifiedAt = info.lastModified();
                        frame->descriptor.validBits = request.rawParameters
                                                          ? request.rawParameters->validBits()
                                                          : cachedImage
                                                                .text(QStringLiteral(
                                                                    "mvpview.validBits"))
                                                                .toInt();
                        if (frame->descriptor.validBits <= 0) {
                            frame->descriptor.validBits = 8;
                        }
                        if (request.rawParameters && request.rawParameters->size.isValid()) {
                            frame->metadata.sourceSize = orientedImageSize(request.rawParameters->size,
                                                                           request.rawParameters->orientation);
                        } else {
                            const QSize cachedSourceSize(
                                cachedImage.text(QStringLiteral("mvpview.sourceWidth")).toInt(),
                                cachedImage.text(QStringLiteral("mvpview.sourceHeight")).toInt());
                            if (cachedSourceSize.isValid()) {
                                frame->metadata.sourceSize = cachedSourceSize;
                            }
                            // The disk cache stores only preview pixels. Probe the original header on
                            // this worker thread so legacy cache entries still report source dimensions
                            // instead of the cached 160×120 bitmap size.
                            if (!frame->metadata.sourceSize.isValid()) {
                                QImageReader sourceReader(request.path);
                                frame->metadata.sourceSize = sourceReader.size();
                            }
                        }
                        if (frame->metadata.sourceSize.isValid()) {
                            frame->storage = std::move(cachedImage);
                            result.frame = std::move(frame);
                        }
                        // Formats such as DNG are not understood by QImageReader. When the source
                        // size is unavailable, leave the cache result empty so the decoder rebuilds
                        // the frame with its source metadata and RAW parameters.
                    }
                }
                decodeTimer.start();
                diskHit = bool(result.frame);
                if (!abandoned && !request.isCancelled() && !result.frame) {
                    if (thumbnailSource) {
                        const auto* source = thumbnailSource->qImage();
                        const auto estimate = addedAllocationBytes(estimatedPixelBytes(source->size(),16),
                            estimatedPixelBytes(request.maximumSize,32));
                        if (request.prepareAllocation(estimate)) {
                            QImage image = *source;
                            if (!thumbnailSource->descriptor.presentationSize.isEmpty()) {
                                const auto geometry = thumbnailSource->descriptor.presentationSize.boundedTo(
                                    thumbnailSource->descriptor.presentationSize.scaled(request.maximumSize, Qt::KeepAspectRatio));
                                if (geometry != image.size())
                                    image = image.scaled(geometry.expandedTo({1, 1}), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                            } else if (image.width() > request.maximumSize.width() || image.height() > request.maximumSize.height())
                                image = image.scaled(request.maximumSize,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                            if (!request.isCancelled()) {
                                auto frame = std::make_shared<ImageFrame>();
                                frame->metadata = thumbnailSource->metadata;
                                frame->descriptor = thumbnailSource->descriptor;
                                frame->descriptor.size = image.size();
                                frame->descriptor.layout = PixelLayout::Interleaved;
                                frame->descriptor.channelOrder = ChannelOrder::RGBA;
                                frame->descriptor.storageBits = image.format() == QImage::Format_RGBA32FPx4
                                    ? 32 : image.depth() > 32 ? 16 : 8;
                                frame->descriptor.sampleType = image.format() == QImage::Format_RGBA16FPx4 ||
                                    image.format() == QImage::Format_RGBA32FPx4 ? SampleType::Float : SampleType::UInt;
                                frame->rawParameters = thumbnailSource->rawParameters;
                                frame->sourceSamplesPending = true;
                                frame->storage = std::move(image);
                                result.frame = std::move(frame);
                            }
                        } else result.error = QStringLiteral("Cancelled");
                        thumbnailSource.reset(); // Do not pin the source through result delivery.
                    } else if (request.metadataSource) {
                        auto frame = std::make_shared<ImageFrame>(*request.metadataSource);
                        MetadataReader::enrich(request.path, frame->metadata);
                        result.frame = std::move(frame);
                    } else { result = decoder->decode(request); }
                    if (result.frame && request.purpose == DecodePurpose::Thumbnail &&
                        activeConsumers->load(std::memory_order_relaxed) > 0) {
                        if (const QImage* image = result.frame->qImage()) {
                            const QSize sourceSize = result.frame->metadata.sourceSize.isValid()
                                                         ? result.frame->metadata.sourceSize
                                                         : result.frame->descriptor.size;
                            const int validBits = result.frame->rawParameters
                                                      ? result.frame->rawParameters->validBits()
                                                      : result.frame->descriptor.validBits;
                            const QImage cacheImage = *image;
                            PixelStorageFootprint writingPixels; writingPixels.add(cacheImage);
                            const auto writeOwnership = residentAccounting->retain(std::move(writingPixels));
                            QMetaObject::invokeMethod(self, [self, diskCache, key, cacheImage,
                                                             sourceSize, validBits, pendingWrites, writeOwnership] {
                                if (!self || pendingWrites->load() >= 64) return;
                                ++*pendingWrites;
                                self->writePool_.start([diskCache, key, cacheImage, sourceSize,
                                                        validBits, pendingWrites, writeOwnership] {
                                    (void)diskCache->store(key, cacheImage, sourceSize, validBits);
                                    --*pendingWrites;
                                });
                            }, Qt::QueuedConnection);
                        }
                    }
                }
                if (result.frame && !request.isCancelled() && request.purpose != DecodePurpose::Thumbnail &&
                    !request.metadataSource && !request.requireDisplayImage) {
                    // Do not eagerly duplicate 16-bit RGBA64 frames into a second 400+ MB
                    // RGBA16FPx4 uploadImage copy; QmlImageCanvas converts on the fly only when
                    // an HDR RGBA16F render target is actually active.
                    if (result.frame->rawParameters &&
                        result.frame->rawParameters->format == RawPixelFormat::P010 &&
                        !result.frame->rawParameters->littleEndian) {
                        auto prepared = std::make_shared<ImageFrame>(*result.frame);
                        if (const auto* planes = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&prepared->storage)) {
                            auto normalized = std::make_shared<PlaneBufferSet>(**planes);
                            normalized->displayImage = {};
                            normalized->storage.detach();
                            for (qsizetype i = 0; i + 1 < normalized->storage.size(); i += 2) {
                                if ((i % (1024 * 1024)) == 0 && request.isCancelled()) break;
                                std::swap(normalized->storage[i], normalized->storage[i + 1]);
                            }
                            prepared->uploadPlanes = std::move(normalized);
                        }
                        result.frame = std::move(prepared);
                    }
                }
                decodeElapsedMs = qMax<qint64>(0, decodeTimer.elapsed() - workingWaitMs);
                if (result.frame && !request.isCancelled()) {
                    auto tracked = std::make_shared<ImageFrame>(*result.frame);
                    PixelStorageFootprint footprint; tracked->appendPixelStorage(footprint);
                    tracked->pixelOwnership.attach(residentAccounting, std::move(footprint));
                    result.frame = std::move(tracked);
                }
                if (result.frame && !request.metadataSource) {
                    resultReservation = resultBufferBudget->reserve(result.frame->byteSize(),
                        [&request] { return request.isCancelled(); });
                    if (!resultReservation) result = {{}, QStringLiteral("Cancelled")};
                }
            } catch (const std::bad_alloc&) {
                result = {{}, QCoreApplication::translate("ImageDecoder", "Not enough memory to prepare image")};
            } catch (const std::exception&) {
                result = {{}, QCoreApplication::translate("ImageDecoder", "Image decoding failed")};
            }
            workingReservation.reset(); // Result credits now own the submission phase.
            request.reserveWorkingMemory = {};
            if (!self) return;
            QMetaObject::invokeMethod(
                self,
                [self, completion = [self, resultReservation, result = std::move(result), key, keyPrefix, decoderIdentity, purpose = request.purpose,
                 frameIndex = request.frameIndex.value_or(0),
                 obsoletePreviewPrefixes, coveringPreviewPrefixes, coveringFullPrefix,
                 headerlessKey, presetRevision, rockchip,
                 sourcePath = request.path, generation, activeConsumers, diskHit, metadataOnly = bool(request.metadataSource),
                 elapsedMs = decodeElapsedMs]() {
                    if (!self) {
                        return;
                    }

                    diagnostics::event(diagnostics::Level::Debug, diagnostics::decode(),
                        QStringLiteral("loader.completed"),
                        {{"file", diagnostics::fileId(sourcePath)}, {"generation", qint64(generation)},
                         {"elapsedMs", elapsedMs}, {"diskHit", diskHit},
                         {"succeeded", result.succeeded()}, {"error", result.error},
                         {"cancelled", activeConsumers->load() <= 0},
                         {"cachedBytes", qint64(self->cachedBytes())}}, RawPresetStore::isHeaderlessImage(sourcePath));
                    const auto currentGeneration = self->inFlight_.constFind(key);
                    if (currentGeneration == self->inFlight_.cend() || currentGeneration->generation != generation) return;
                    if (result.frame && activeConsumers->load(std::memory_order_relaxed) > 0) {
                        QString frameKey = key;
                        if (result.frame->rawParameters && !rockchip && !RawPresetStore::isHeaderlessImage(sourcePath) &&
                            self->adoptRawParameters(sourcePath, *result.frame->rawParameters)) {
                            // Subsequent requests include the discovered defaults. Store once
                            // under that identity, retaining the original file-version prefix.
                            frameKey = keyPrefix + QLatin1Char('|') + result.frame->rawParameters->cacheKey() +
                                QLatin1Char('|') + decoderIdentity;
                        }
                        if (!metadataOnly && (!self->viewerStandby_ || purpose == DecodePurpose::Preview)) {
                            // Encoded previews are already served from a larger preview or
                            // full frame in requestImpl(). Retaining every progressive size
                            // wastes pixels without providing another cache hit. RAW keeps
                            // its separate CPU fallback/source-plane representations.
                            const bool compact = !result.frame->rawParameters &&
                                result.frame->qImage() &&
                                (purpose == DecodePurpose::Preview || purpose == DecodePurpose::Full);
                            const QString suffix = frameKey.mid(keyPrefix.size());
                            bool covered = false;
                            if (compact && purpose == DecodePurpose::Preview) {
                                covered = self->fullCache_.contains(coveringFullPrefix + suffix);
                                for (const auto& prefix : coveringPreviewPrefixes)
                                    covered = covered || self->previewCache_.contains(prefix + suffix);
                            }
                            // Native RAM rasters belong to the active view, never to the preview LRU.
                            if (!covered && (!result.frame->transientPng || result.frame->needsPngDetail()))
                                self->cacheFor(purpose).put(frameKey, result.frame, result.frame->byteSize());
                        }
                        self->enforceMemoryBudget(purpose);
                        // Only discard fallbacks after global budget enforcement: a
                        // frame can fit its individual cache but exceed the total budget.
                        if (!metadataOnly && !result.frame->rawParameters && result.frame->qImage() &&
                            !(self->preserveViewerPreviews_ && purpose == DecodePurpose::Full) &&
                            self->cacheFor(purpose).contains(frameKey)) {
                            const QString suffix = frameKey.mid(keyPrefix.size());
                            for (const auto& prefix : obsoletePreviewPrefixes)
                                self->previewCache_.erase(prefix + suffix);
                        }

                        if (purpose == DecodePurpose::Thumbnail && frameIndex == 0) {
                            const QSize sourceSize = result.frame->metadata.sourceSize.isValid()
                                                         ? result.frame->metadata.sourceSize
                                                         : result.frame->descriptor.size;
                            const int validBits = result.frame->rawParameters
                                                      ? result.frame->rawParameters->validBits()
                                                      : result.frame->descriptor.validBits;
                            // A job started before a preset or manual edit still owns its pixels,
                            // but its metadata must not replace the new layout in the browser.
                            bool currentLayout = true;
                            if (!headerlessKey.isEmpty()) {
                                const QString explicitKey = self->rawParametersRevision(sourcePath);
                                const auto snapshotIt = self->fileSnapshots_.constFind(sourcePath);
                                if (!explicitKey.isEmpty()) {
                                    currentLayout = explicitKey == headerlessKey;
                                } else if (snapshotIt != self->fileSnapshots_.cend() &&
                                           snapshotIt->snapshot.rawParametersChecked) {
                                    currentLayout = snapshotIt->snapshot.inferredRawParameters &&
                                        snapshotIt->snapshot.inferredRawParameters->cacheKey() == headerlessKey;
                                } else {
                                    currentLayout = presetRevision == self->rawPresetRevision_;
                                }
                            }
                            if (currentLayout) {
                                emit self->thumbnailMetadataReady(sourcePath, sourceSize, validBits);
                            }
                        }
                    }
                    const auto current = self->inFlight_.constFind(key);
                    if (current == self->inFlight_.cend() ||
                        current->generation != generation) {
                        return;
                    }
                    const InFlightRequest inFlight = self->inFlight_.take(key);
                    if (purpose == DecodePurpose::Preview && result.frame && inFlight.priority >= 100 &&
                        activeConsumers->load() > 0)
                        self->scheduleJpegStripes(sourcePath, result.frame->metadata.sourceSize);
                    for (const PendingRequest& request : inFlight.pending) {
                        if (request.state->cancelled.load(std::memory_order_relaxed)) continue;
                        request.callback(request.requestId, result);
                        if (!self) {
                            break;
                        }
                    }
                }, serialized, purpose = request.purpose, key, generation]() mutable {
                    if (!self) return;
                    if (serialized) --self->serializedRunning_;
                    else --self->parallelRunning_;
                    const auto job = self->inFlight_.constFind(key);
                    if (purpose == DecodePurpose::Preview && job != self->inFlight_.cend() &&
                        job->generation == generation && job->priority >= 100) {
                        completion();
                    } else {
                        self->completions_.push_back(std::move(completion));
                    }
                    if (self) self->scheduleDispatch();
                },
                Qt::QueuedConnection);
        };
    scheduleDispatch();
    return LoadHandle(state);
}

int ImageLoader::viewportPriority(const QString& path) const {
    int priority = -1000;
    for (const auto& viewport : viewports_)
        priority = std::max(priority, viewport.priorities.value(path, -1000));
    return priority;
}

void ImageLoader::updateViewport(const QString& owner, const QHash<QString, int>& priorities,
                                 bool fast) {
    if (priorities.isEmpty()) { viewports_.remove(owner); ownerService_.remove(owner); }
    else viewports_.insert(owner, {priorities, fast});
    if (fast) {
        for (const auto& handle : imagePrefetchHandles_) handle.cancel();
        for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    }
    for (auto it = inFlight_.begin(); it != inFlight_.end(); ++it) {
        if (it->purpose == DecodePurpose::Thumbnail) {
            it->viewportPriorityKnown = true;
            refreshThumbnailPriority(*it);
        }
    }
    decodeWorkingBudget_->wakeWaiters();
    scheduleDispatch();
}

bool ImageLoader::refreshThumbnailPriority(InFlightRequest& request) {
    const int demand = viewportPriority(request.path);
    int priority = -1000;
    for (const auto& consumer : request.pending) {
        if (consumer.state->cancelled.load(std::memory_order_relaxed)) continue;
        priority = std::max(priority, consumer.viewportManaged && request.viewportPriorityKnown
            ? demand : consumer.initialPriority);
    }
    if (priority == request.priority) return false;
    request.priority = priority;
    if (request.workingPriority) request.workingPriority->store(priority);
    return true;
}

bool ImageLoader::fastScrolling() const {
    for (const auto& viewport : viewports_) if (viewport.fast) return true;
    return false;
}

bool ImageLoader::hasInteractiveWork() const {
    // Visible thumbnail batches (priority >= 60) are steady background demand, not
    // user-blocking interaction. Counting them here starved the automatic
    // full-resolution upgrade and adjacent prefetches for as long as a large folder
    // kept the grid busy. Match dispatch()'s cutoff that reserves a worker for
    // priority >= 100, which is exactly the Interactive category.
    for (const auto& job : inFlight_)
        if (job.priority >= 100 && job.activeConsumers->load() > 0) return true;
    return false;
}

void ImageLoader::scheduleDispatch() {
    if (!dispatchTimer_.isActive()) dispatchTimer_.start();
    // New demand preempts a pending completion deadline without waiting a frame.
    if (!dispatchWake_.isActive() || dispatchWake_.remainingTime() > 0) dispatchWake_.start(0);
}

void ImageLoader::dispatch() {
    const QPointer<ImageLoader> alive(this);
    const bool commitNow = !completionClock_.isValid() || completionClock_.elapsed() >= 16;
    if (commitNow && !completions_.empty()) completionClock_.start();
    QElapsedTimer completionBudget; completionBudget.start();
    while (commitNow && !completions_.empty() && completionBudget.elapsed() < 4) {
        auto completion = std::move(completions_.front()); completions_.pop_front();
        completion();
        if (!alive) return;
    }
    startQueuedRequests();
    if (!completions_.empty() && !dispatchWake_.isActive())
        dispatchWake_.start(std::max(1, 16 - int(completionClock_.elapsed())));
    if (inFlight_.isEmpty() && completions_.empty()) dispatchTimer_.stop();
    scheduleResourceMaintenance();
}

void ImageLoader::startQueuedRequests() {
    // Keep QThreadPool's own queue empty: queued jobs remain mutable and cancellable here.
    const bool resourcePressure = residentResourceBytes() > memoryBudget_ * 3 / 4;
    if (resourcePressure) {
        for (const auto& handle : imagePrefetchHandles_) handle.cancel();
        for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    }
    for (auto it = inFlight_.begin(); it != inFlight_.end();) {
        if (it->purpose == DecodePurpose::Thumbnail && refreshThumbnailPriority(*it))
            decodeWorkingBudget_->wakeWaiters();
        if (!it->running && it->activeConsumers->load() <= 0) it = inFlight_.erase(it);
        else ++it;
    }
    for (;;) {
        // Reserve a result slot before starting work. A fast decoder must not grow
        // pixel buffers without bound while GUI completion commits are time-sliced.
        constexpr qsizetype resultCapacity = 64;
        if (qsizetype(completions_.size()) + parallelRunning_ + serializedRunning_ >= resultCapacity) break;
        auto best = inFlight_.end();
        auto ownerFor = [this](const QString& path) {
            QString owner;
            for (auto viewport = viewports_.cbegin(); viewport != viewports_.cend(); ++viewport)
                if (viewport->priorities.contains(path) &&
                    (owner.isEmpty() || ownerService_.value(viewport.key()) < ownerService_.value(owner)))
                    owner = viewport.key();
            return owner;
        };
        for (auto it = inFlight_.begin(); it != inFlight_.end(); ++it) {
            if (it->purpose == DecodePurpose::Thumbnail && it->priority <= -1000) continue;
            if (it->running || !it->work || it->activeConsumers->load() <= 0) continue;
            if (it->serialized ? serializedRunning_ >= 1
                               : parallelRunning_ >= pool_.maxThreadCount()) continue;
            if (fastScrolling() && it->priority < 60) continue;
            if (resourcePressure && it->purpose == DecodePurpose::Thumbnail && it->priority < 60) continue;
            // Visible thumbnail workers can also wait for byte credits. Keep one
            // existing channel available for the current image/exact inspection,
            // so budget waiters cannot occupy the entire ordinary pool.
            if (!it->serialized && it->priority < 100 &&
                parallelRunning_ >= pool_.maxThreadCount() - 1) continue;
            const int category = it->priority >= 100 ? 3 : it->priority >= 60 ? 2 : it->priority >= 20 ? 1 : 0;
            const int bestCategory = best == inFlight_.end() ? -1 :
                best->priority >= 100 ? 3 : best->priority >= 60 ? 2 : best->priority >= 20 ? 1 : 0;
            const quint64 served = ownerService_.value(ownerFor(it->path));
            const quint64 bestServed = best == inFlight_.end() ? 0 : ownerService_.value(ownerFor(best->path));
            if (category > bestCategory || (category == bestCategory &&
                (served < bestServed || (served == bestServed &&
                 (it->priority > best->priority || (it->priority == best->priority && it->generation < best->generation)))))) best = it;
        }
        if (best == inFlight_.end()) break;
        ownerService_[ownerFor(best->path)] = ++serviceSequence_;
        best->running = true;

        diagnostics::event(diagnostics::Level::Debug, diagnostics::decode(),
            QStringLiteral("loader.dispatched"),
            {{"file", diagnostics::fileId(best->path)}, {"generation", qint64(best->generation)},
             {"queueMs", best->queuedAt.elapsed()}, {"priority", best->priority},
             {"pending", inFlight_.size()}}, RawPresetStore::isHeaderlessImage(best->path));
        if (best->serialized) { ++serializedRunning_; serializedPool_.start(std::move(best->work)); }
        else { ++parallelRunning_; pool_.start(std::move(best->work)); }
    }
}

void ImageLoader::scheduleJpegStripes(const QString& path, QSize size) {
#ifdef MVPVIEW_JPEG_STRIPES
    const auto schedule = ++stripeSchedule_;
    const QString suffix = QFileInfo(path).suffix().toLower();
    if ((suffix != QStringLiteral("jpg") && suffix != QStringLiteral("jpeg")) || !JpegStripeCache::eligible(size)) return;
    QTimer::singleShot(900, this, [this, path, size, schedule] {
        if (schedule != stripeSchedule_) return;
        // TurboJPEG materializes full-image coefficients while transforming all
        // stripes. Do not use the budget's oversized-request exception for
        // unbounded background work while a large image is being viewed.
        const qint64 encodedBytes = QFileInfo(path).size();
        const auto transformBytes = estimatedPixelBytes(size, 12);
        if (transformBytes >= memoryBudget_ || encodedBytes <= 0 ||
            encodedBytes > memoryBudget_ - transformBytes) return;
        const auto workingBytes = transformBytes + qsizetype(encodedBytes);
        const bool started = writePool_.tryStart([path, size, workingBytes, budget = decodeWorkingBudget_] {
            if (JpegStripeCache::exists(path)) return;
            const auto reservation = budget->reserve(workingBytes, [] { return false; }, [] { return -50; });
            if (reservation) JpegStripeCache::build(path, size);
        });
        Q_UNUSED(started);
    });
#else
    Q_UNUSED(path);
    Q_UNUSED(size);
#endif
}

void ImageLoader::prefetchAdjacentImages(const QStringList& paths, int index, const QSize& size) {
    for (const auto& handle : imagePrefetchHandles_) handle.cancel();
    imagePrefetchHandles_.clear();
    if (fastScrolling() || hasInteractiveWork() || residentResourceBytes() > memoryBudget_ * 3 / 4) return;
    for (const int delta : {1, -1}) {
        if (index + delta < 0 || index + delta >= paths.size()) continue;
        imagePrefetchHandles_.append(request(0, {paths.at(index + delta), DecodePurpose::Preview, size},
            [](quint64, const DecodeResult&) {}, RequestOptions{LoadCategory::NearViewport, delta > 0 ? 5 : 0,
                                                                            QStringLiteral("image-prefetch")}));
    }
}

void ImageLoader::prefetchAdjacentRawFrames(const QString& path, const RawImageParameters& current,
                                            const QSize& previewSize) {
    for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    rawPrefetchHandles_.clear();
    if (fastScrolling() || hasInteractiveWork() || residentResourceBytes() > memoryBudget_ * 3 / 4) return;
    const auto snapshotIt = fileSnapshots_.constFind(path);
    if (snapshotIt == fileSnapshots_.cend() || !snapshotIt->snapshot.browsable) return;
    const int frameCount = availableFrameCount(snapshotIt->snapshot.size, current);
    const int adjacentCount =
        (current.frameIndex > 0 ? 1 : 0) + (current.frameIndex + 1 < frameCount ? 1 : 0);
    const qsizetype estimatedFrameCost = estimatedFullFrameBytes(current);
    // Full frames have their own budget. Prefetch only when current and adjacent frames can
    // coexist without displacing the active frame immediately.
    const qsizetype fullPrefetchBudget = std::min(fullCache_.maximumCost(), memoryBudget_);
    const bool prefetchFull = adjacentCount > 0 && estimatedFrameCost > 0 &&
                              estimatedFrameCost <= fullPrefetchBudget / (adjacentCount + 1);
    for (const int delta : {-1, 1}) {
        RawImageParameters adjacent = current;
        adjacent.frameIndex += delta;
        if (adjacent.frameIndex < 0 || adjacent.frameIndex >= frameCount) {
            continue;
        }
        rawPrefetchHandles_.append(request(
            0, {path, DecodePurpose::Preview, previewSize, adjacent},
            [](quint64, const DecodeResult&) {},
            RequestOptions{LoadCategory::NearViewport, 0, QStringLiteral("raw-prefetch")}));
        if (prefetchFull) {
            rawPrefetchHandles_.append(request(
                0, {path, DecodePurpose::Full, {}, adjacent}, [](quint64, const DecodeResult&) {},
                RequestOptions{LoadCategory::Background, 0,
                               QStringLiteral("raw-full-prefetch")}));
        }
    }
}

QString ImageLoader::displayRevision() const {
    Q_ASSERT(thread() == QThread::currentThread());
    if (displayRevision_.isEmpty()) displayRevision_ = computeDisplayRevision(*decoder_);
    return displayRevision_;
}

void ImageLoader::invalidatePaths(const QStringList& paths) {
    Q_ASSERT(thread() == QThread::currentThread());
    QSet<QString> affected;
    for (const auto& path : paths) {
        if (!path.isEmpty()) {
            affected.insert(PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(path)));
        }
    }
    if (affected.isEmpty()) return;
    const auto matches = [&affected](const QString& candidate) {
        QString path = PlatformPath::canonicalKey(candidate);
        while (!path.isEmpty()) {
            if (affected.contains(path)) return true;
            const auto slash = path.lastIndexOf(QLatin1Char('/'));
            if (slash < 0) break;
            if (slash == 0) {
                if (path.size() > 1 && affected.contains(QStringLiteral("/"))) return true;
                break;
            }
            path.truncate(slash);
        }
        return false;
    };
    for (auto it = fileSnapshots_.begin(); it != fileSnapshots_.end();) {
        if (matches(it.key())) {
            fileSnapshotOrder_.erase(it->lruIt);
            it = fileSnapshots_.erase(it);
        } else {
            ++it;
        }
    }
    const auto frameMatches = [&](const QString& key) { return matches(key.section('|', 0, 0)); };
    for (auto* cache : {&thumbnailCache_, &previewCache_, &fullCache_})
        cache->eraseIf(frameMatches);
    sourceCache_->eraseIf([&](const QString& key) {
        if (key.startsWith("camera:")) return matches(key.section(':', 1, -5));
        return matches(key.section('|', 1, 1));
    });
}

void ImageLoader::invalidateFileSnapshots(const QString& pathOrDirectory) {
    Q_ASSERT(thread() == QThread::currentThread());
    if (pathOrDirectory.isEmpty() || fileSnapshots_.isEmpty()) return;
    const QString target = PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(pathOrDirectory));
    for (auto it = fileSnapshots_.begin(); it != fileSnapshots_.end();) {
        const QString key = PlatformPath::canonicalKey(it->snapshot.absolutePath.isEmpty()
                                                           ? PlatformPath::normalizeAbsolutePath(it.key())
                                                           : it->snapshot.absolutePath);
        const bool hit = (key == target) ||
                         (key.size() > target.size() && key.startsWith(target) &&
                          (target.endsWith(QLatin1Char('/')) || key.at(target.size()) == QLatin1Char('/')));
        if (hit) {
            fileSnapshotOrder_.erase(it->lruIt);
            it = fileSnapshots_.erase(it);
        } else {
            ++it;
        }
    }
}

void ImageLoader::putFileSnapshot(const QString& path, FileSnapshot snapshot) {
    auto found = fileSnapshots_.find(path);
    if (found != fileSnapshots_.end()) {
        found->snapshot = std::move(snapshot);
        fileSnapshotOrder_.splice(fileSnapshotOrder_.begin(), fileSnapshotOrder_, found->lruIt);
        return;
    }
    fileSnapshotOrder_.push_front(path);
    fileSnapshots_.insert(path, FileSnapshotNode{std::move(snapshot), fileSnapshotOrder_.begin()});
    while (fileSnapshots_.size() > kMaxFileSnapshots && !fileSnapshotOrder_.empty()) {
        const QString oldest = fileSnapshotOrder_.back();
        fileSnapshotOrder_.pop_back();
        fileSnapshots_.remove(oldest);
    }
}

std::optional<ImageLoader::FileSnapshot> ImageLoader::freshFileSnapshot(const QString& path,
                                                                        bool requireRawChecked) {
    auto found = fileSnapshots_.find(path);
    if (found == fileSnapshots_.end()) return std::nullopt;
    const qint64 age = statClock_.elapsed() - found->snapshot.validatedAtMs;
    if (age < 0 || age > kStatCacheTtlMs) return std::nullopt;
    if (requireRawChecked &&
        (!found->snapshot.rawParametersChecked || found->snapshot.presetRevision != rawPresetRevision_)) {
        return std::nullopt;
    }
    fileSnapshotOrder_.splice(fileSnapshotOrder_.begin(), fileSnapshotOrder_, found->lruIt);
    return found->snapshot;
}

void ImageLoader::clearFileSnapshots() {
    fileSnapshots_.clear();
    fileSnapshotOrder_.clear();
}

void ImageLoader::clearCache() {
    sourceCache_->clear();
    thumbnailCache_.clear();
    clearTransientCaches();
    const auto revision = computeDisplayRevision(*decoder_);
    if (revision != displayRevision_) {
        displayRevision_ = revision;
        emit displayRevisionChanged();
    }
}

void ImageLoader::clearTransientCaches() {
    Q_ASSERT(thread() == QThread::currentThread());
    previewCache_.clear();
    fullCache_.clear();
}

void ImageLoader::setViewerStandby(bool idle) {
    Q_ASSERT(thread() == QThread::currentThread());
    if (viewerStandby_ == idle) return;
    viewerStandby_ = idle;
    if (!idle) {
        backgroundTrimmed_ = false;
        sourceCache_->setBudget(std::min<qsizetype>(64LL * 1024 * 1024, memoryBudget_ / 4));
        previewCache_.setMaximumCost(memoryBudget_);
        fullCache_.setMaximumCost(memoryBudget_);
        thumbnailCache_.setMaximumCost(memoryBudget_);
        scheduleResourceMaintenance();
        return;
    }

    resourceMaintenanceTimer_.stop();
    backgroundTrimTimer_.stop();
    ++stripeSchedule_;
    for (const auto& handle : imagePrefetchHandles_) handle.cancel();
    for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    imagePrefetchHandles_.clear();
    rawPrefetchHandles_.clear();
    sourceCache_->setBudget(0);
    fullCache_.clear();
    thumbnailCache_.clear();
    clearFileSnapshots();
    // Keep a few recently decoded previews so the next open can bypass decoding.
    constexpr qsizetype previewBudget = 32LL * 1024 * 1024;
    previewCache_.setMaximumCost(std::min(previewBudget, memoryBudget_));
}

void ImageLoader::setRawParameters(const QString& path, const std::optional<RawImageParameters>& parameters) {
    const QString normalized = PlatformPath::normalizeAbsolutePath(path);
    const QString key = PlatformPath::canonicalKey(normalized);
    {
        QWriteLocker lock(&rawParametersLock_);
        if (!parameters) {
            if (rawParameters_.remove(key) == 0) return;
            rawParameterRevisions_.remove(key);
        } else {
            const auto existing = rawParameters_.constFind(key);
            if (existing != rawParameters_.cend() && existing->cacheKey() == parameters->cacheKey()) return;
            rawParameters_.insert(key, *parameters);
            rawParameterRevisions_.insert(key, parameters->cacheKey());
        }
    }
    emit rawParametersChanged(normalized);
}

void ImageLoader::setRawParametersBatch(const QStringList& paths,
                                        const std::optional<RawImageParameters>& parameters,
                                        const QString& primaryPath) {
    if (paths.isEmpty()) return;
    bool anyChanged = false;
    bool primaryChanged = false;
    const QString primaryNormalized = primaryPath.isEmpty()
        ? QString{} : PlatformPath::normalizeAbsolutePath(primaryPath);
    const QString primaryKey = primaryNormalized.isEmpty()
        ? QString{} : PlatformPath::canonicalKey(primaryNormalized);
    {
        QWriteLocker lock(&rawParametersLock_);
        for (const QString& path : paths) {
            const QString normalized = PlatformPath::normalizeAbsolutePath(path);
            const QString key = PlatformPath::canonicalKey(normalized);
            bool changed = false;
            if (!parameters) {
                if (rawParameters_.remove(key) > 0) {
                    rawParameterRevisions_.remove(key);
                    changed = true;
                }
            } else {
                const auto existing = rawParameters_.constFind(key);
                if (existing == rawParameters_.cend() ||
                    existing->cacheKey() != parameters->cacheKey()) {
                    rawParameters_.insert(key, *parameters);
                    rawParameterRevisions_.insert(key, parameters->cacheKey());
                    changed = true;
                }
            }
            if (changed) {
                anyChanged = true;
                if (key == primaryKey) primaryChanged = true;
            }
        }
    }
    if (primaryChanged && !primaryNormalized.isEmpty()) {
        emit rawParametersChanged(primaryNormalized);
    }
    if (anyChanged) {
        emit displayRevisionChanged();
    }
}

bool ImageLoader::adoptRawParameters(const QString& path, const RawImageParameters& parameters) {
    const QString key = PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(path));
    const QWriteLocker lock(&rawParametersLock_);
    if (rawParameters_.contains(key)) return false;
    rawParameters_.insert(key, parameters);
    return true;
}

QString ImageLoader::rawParametersRevision(const QString& path) const {
    const QString key = PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(path));
    const QReadLocker lock(&rawParametersLock_);
    return rawParameterRevisions_.value(key);
}

void ImageLoader::invalidateRawPresets() {
    Q_ASSERT(thread() == QThread::currentThread());
    ++rawPresetRevision_;
    clearFileSnapshots();
    emit rawPresetsChanged();
}

std::optional<RawImageParameters> ImageLoader::rawParameters(const QString& path) const {
    const QString key = PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(path));
    const QReadLocker lock(&rawParametersLock_);
    const auto found = rawParameters_.constFind(key);
    return found == rawParameters_.cend() ? std::nullopt
                                          : std::optional<RawImageParameters>(*found);
}

std::optional<RawImageParameters> ImageLoader::rawParametersOverride(const QString& path) const {
    const QString key = PlatformPath::canonicalKey(PlatformPath::normalizeAbsolutePath(path));
    const QReadLocker lock(&rawParametersLock_);
    if (!rawParameterRevisions_.contains(key)) return std::nullopt;
    const auto found = rawParameters_.constFind(key);
    return found == rawParameters_.cend() ? std::nullopt
                                          : std::optional<RawImageParameters>(*found);
}

bool ImageLoader::isCached(DecodeRequest request) const {
    return bool(cachedFrame(std::move(request)));
}

ImageFramePtr ImageLoader::cachedFrame(DecodeRequest request) const {
    Q_ASSERT(thread() == QThread::currentThread());
    const auto it = fileSnapshots_.constFind(request.path);
    if (it == fileSnapshots_.cend() || !it->snapshot.browsable) return {};
    const FileSnapshot* snapshot = &it->snapshot;
    const auto keyFor = [&](const DecodeRequest& candidate) {
        return cacheKeyPrefix(candidate, snapshot->absolutePath, snapshot->size, snapshot->modifiedMs) +
            QLatin1Char('|') + (candidate.rawParameters ? candidate.rawParameters->cacheKey() : QStringLiteral("encoded")) +
            QLatin1Char('|') + decoder_->cacheIdentity();
    };
    if (!request.rawParameters) request.rawParameters = rawParameters(request.path);
    if (!request.rawParameters) request.rawParameters = snapshot->inferredRawParameters;
    if (!request.rawParameters && !RawImageDecoder::isRockchipRaw(request.path) &&
        decoder_->executionMode(request.path) == DecodeExecutionMode::Parallel)
        request.requireDisplayImage = false;
    if (request.purpose == DecodePurpose::Preview) {
        DecodeRequest candidate = request;
        candidate.purpose = DecodePurpose::Full;
        candidate.maximumSize = {};
        if (auto frame = fullCache_.peek(keyFor(candidate))) return frame;
        const int edge = std::max(request.maximumSize.width(), request.maximumSize.height());
        for (const int bucket : {512, 1024, 1536, 2048, 2560}) {
            if (bucket < edge) continue;
            candidate = request;
            candidate.maximumSize = QSize(bucket, bucket);
            if (auto frame = previewCache_.peek(keyFor(candidate))) return frame;
        }
    }
    return cacheFor(request.purpose).peek(keyFor(request));
}

qsizetype ImageLoader::cachedBytes() const {
    Q_ASSERT(thread() == QThread::currentThread());
    return cacheAccounting_->bytes();
}

qsizetype ImageLoader::residentPixelBytes() const {
    return residentAccounting_->bytes();
}

qsizetype ImageLoader::nominalGpuPixelBytes() const {
    return residentAccounting_->gpuResources()->bytes();
}

qsizetype ImageLoader::residentResourceBytes() const {
    const auto cpu = residentPixelBytes(), gpu = nominalGpuPixelBytes();
    return gpu > std::numeric_limits<qsizetype>::max() - cpu
        ? std::numeric_limits<qsizetype>::max() : cpu + gpu;
}

PixelMemoryOwnership ImageLoader::accountImagePixels(const QImage& image) const {
    PixelStorageFootprint footprint; footprint.add(image);
    PixelMemoryOwnership ownership;
    ownership.attach(residentAccounting_, std::move(footprint));
    return ownership;
}

qsizetype ImageLoader::recommendedMemoryBudget() {
    constexpr qsizetype kMinBudget = 64LL * 1024 * 1024;
    constexpr qsizetype kMaxBudget = 256LL * 1024 * 1024;
    constexpr qsizetype kFallbackBudget = 192LL * 1024 * 1024;
    quint64 physicalBytes = 0;
#ifdef Q_OS_WIN
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) physicalBytes = status.ullTotalPhys;
#elif defined(Q_OS_MACOS)
    uint64_t memSize = 0;
    size_t len = sizeof(memSize);
    if (sysctlbyname("hw.memsize", &memSize, &len, nullptr, 0) == 0) physicalBytes = memSize;
#elif defined(Q_OS_LINUX)
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0) physicalBytes = quint64(pages) * quint64(pageSize);
#endif
    if (physicalBytes == 0) return kFallbackBudget;
    // Target ~3% of physical RAM, bounded to [64 MiB, 256 MiB] so small machines stay
    // safe from OOM and large workstations never hoard excessive resident cache.
    const qsizetype target = static_cast<qsizetype>(
        std::min<quint64>(physicalBytes / 33ULL, static_cast<quint64>(kMaxBudget)));
    return std::clamp(target, kMinBudget, kMaxBudget);
}

void ImageLoader::setMemoryBudget(qsizetype bytes) {
    Q_ASSERT(thread() == QThread::currentThread());
    memoryBudget_ = std::max<qsizetype>(bytes, 1);
    // Resident caches, in-progress decodes and queued results all consume memory.
    // The per-worker admission limits must follow a reduced loader budget too.
    decodeWorkingBudget_->setMaximumBytes(memoryBudget_ / 2);
    resultBufferBudget_->setMaximumBytes(memoryBudget_ / 4);
    if (!viewerStandby_ && !backgroundTrimmed_) {
        thumbnailCache_.setMaximumCost(memoryBudget_);
        previewCache_.setMaximumCost(memoryBudget_);
        fullCache_.setMaximumCost(memoryBudget_);
        sourceCache_->setBudget(std::min<qsizetype>(64LL * 1024 * 1024, memoryBudget_ / 4));
    }
    automaticFullLoadBudget_ =
        std::min<qsizetype>(192LL * 1024LL * 1024LL, memoryBudget_);
    enforceMemoryBudget(DecodePurpose::Full);
    scheduleResourceMaintenance();
}

void ImageLoader::scheduleResourceMaintenance() {
    if (viewerStandby_) return;
    if (!resourceMaintenanceTimer_.isActive() && residentResourceBytes() > memoryBudget_) {
        resourceMaintenanceTimer_.start();
    }
}

void ImageLoader::trimForBackground() {
    if (viewerStandby_ || backgroundTrimmed_) return;
    backgroundTrimmed_ = true;
    constexpr qsizetype kBackgroundBudget = 32LL * 1024 * 1024;
    const qsizetype limit = std::min(kBackgroundBudget, memoryBudget_);
    for (const auto& handle : imagePrefetchHandles_) handle.cancel();
    for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    imagePrefetchHandles_.clear();
    rawPrefetchHandles_.clear();
    sourceCache_->setBudget(0);
    fullCache_.clear();
    previewCache_.setMaximumCost(limit / 2);
    thumbnailCache_.setMaximumCost(limit);
    enforceMemoryBudget(DecodePurpose::Thumbnail);
}

void ImageLoader::restoreFromBackground() {
    if (!backgroundTrimmed_) return;
    backgroundTrimmed_ = false;
    if (viewerStandby_) return;
    thumbnailCache_.setMaximumCost(memoryBudget_);
    previewCache_.setMaximumCost(memoryBudget_);
    fullCache_.setMaximumCost(memoryBudget_);
    sourceCache_->setBudget(std::min<qsizetype>(64LL * 1024 * 1024, memoryBudget_ / 4));
}

qsizetype ImageLoader::estimatedFullFrameCost(const ImageFrame& preview) {
    const QSize sourceSize = preview.rawParameters ? preview.rawParameters->size
                             : preview.metadata.sourceSize.isValid()
                                 ? preview.metadata.sourceSize
                                 : preview.descriptor.size;
    if (sourceSize.isEmpty()) {
        return 0;
    }
    // Demosaiced camera RAW frames render directly from the sensor mosaic on the GPU
    // and retain only a bounded 960x720 CPU fallback rather than a full-size bitmap.
    if (preview.rawParameters && !preview.rawParameters->isYuv() &&
        preview.rawParameters->demosaic &&
        !RawPresetStore::isHeaderlessImage(preview.metadata.path)) {
        const auto source = frameByteSize(*preview.rawParameters);
        const QSize fallbackSize = sourceSize.scaled(QSize(960, 720), Qt::KeepAspectRatio)
                                       .boundedTo(sourceSize);
        const qsizetype fallbackBytes = estimatedPixelBytes(fallbackSize, 4);
        if (source <= 0 || source > std::numeric_limits<qsizetype>::max() - fallbackBytes)
            return std::numeric_limits<qsizetype>::max();
        return source + fallbackBytes;
    }
    // RGBA64 retains native samples plus its prepared half-float upload buffer.
    qsizetype bytesPerPixel = preview.descriptor.storageBits > 8 ? 16 : 4;
    if (const auto* image = preview.qImage()) {
        switch (image->format()) {
        case QImage::Format_RGBA64: case QImage::Format_RGBX64: bytesPerPixel = 16; break;
        case QImage::Format_RGBA32FPx4: case QImage::Format_RGBX32FPx4: bytesPerPixel = 16; break;
        case QImage::Format_RGBA16FPx4: case QImage::Format_RGBX16FPx4: bytesPerPixel = 8; break;
        default: bytesPerPixel = 4; break;
        }
    } else if (preview.rawParameters) bytesPerPixel = 4;
    const qint64 pixels = static_cast<qint64>(sourceSize.width()) * sourceSize.height();
    if (pixels <= 0 || pixels > std::numeric_limits<qsizetype>::max() / bytesPerPixel) {
        return std::numeric_limits<qsizetype>::max();
    }
    qsizetype cost = static_cast<qsizetype>(pixels) * bytesPerPixel;
    if (preview.rawParameters) {
        const auto source = frameByteSize(*preview.rawParameters);
        if (source <= 0 || source > std::numeric_limits<qsizetype>::max() - cost)
            return std::numeric_limits<qsizetype>::max();
        cost += source;
        // Big-endian P010 retains a separate normalized upload plane allocation.
        if (preview.rawParameters->format == RawPixelFormat::P010 && !preview.rawParameters->littleEndian) {
            if (source > std::numeric_limits<qsizetype>::max() - cost)
                return std::numeric_limits<qsizetype>::max();
            cost += source;
        }
    }
    return cost;
}

qsizetype ImageLoader::estimatedFullTextureCost(const ImageFrame& preview) {
    const QSize size = preview.rawParameters ? preview.rawParameters->size
                       : preview.metadata.sourceSize.isValid() ? preview.metadata.sourceSize : preview.descriptor.size;
    if (preview.rawParameters && !preview.rawParameters->isYuv() &&
        preview.rawParameters->demosaic &&
        !RawPresetStore::isHeaderlessImage(preview.metadata.path)) {
        constexpr qsizetype dummyTextures = 64;
        const auto rawBytes = frameByteSize(*preview.rawParameters);
        return rawBytes <= 0 || rawBytes > std::numeric_limits<qsizetype>::max() - dummyTextures
            ? std::numeric_limits<qsizetype>::max() : rawBytes + dummyTextures;
    }
    int bytesPerPixel = preview.descriptor.storageBits > 8 ? 8 : 4;
    if (preview.descriptor.sampleType == SampleType::Float && preview.descriptor.storageBits > 16)
        bytesPerPixel = 16;
    if (const auto* image = preview.qImage()) {
        switch (image->format()) {
        case QImage::Format_RGBA64: case QImage::Format_RGBX64:
        case QImage::Format_RGBA16FPx4: case QImage::Format_RGBX16FPx4: bytesPerPixel = 8; break;
        case QImage::Format_RGBA32FPx4: case QImage::Format_RGBX32FPx4: bytesPerPixel = 16; break;
        default: bytesPerPixel = 4; break;
        }
    } else if (preview.rawParameters) bytesPerPixel = 4;
    const bool mipmapped = bytesPerPixel == 4 && size.width() > 1 && size.height() > 1 &&
                           !preview.rawParameters;
    auto cost = nominalTextureBytes(size, bytesPerPixel, 1, mipmapped);
    if (preview.rawParameters) cost = std::max(cost, frameByteSize(*preview.rawParameters));
    constexpr qsizetype dummyTextures = 64;
    return cost > std::numeric_limits<qsizetype>::max() - dummyTextures
        ? std::numeric_limits<qsizetype>::max() : cost + dummyTextures;
}

bool ImageLoader::canAutomaticallyLoadFull(
    const QVector<ImageFramePtr>& previewFrames) const {
    if (previewFrames.isEmpty() || fastScrolling() || hasInteractiveWork()) return false;
    qsizetype activePreviewBytes = 0;
    for (const ImageFramePtr& frame : previewFrames) {
        if (!frame) return false;
        const qsizetype frameBytes = frame->byteSize();
        if (frameBytes > 0 && frameBytes <= std::numeric_limits<qsizetype>::max() - activePreviewBytes)
            activePreviewBytes += frameBytes;
    }
    // Evictable background caches (thumbnails, prefetched neighbors, inactive full frames)
    // must not starve the active foreground image's automatic full-resolution upgrade.
    const auto rawResident = residentResourceBytes();
    const auto evictableCacheBytes = std::max<qsizetype>(0, cacheAccounting_->bytes() - activePreviewBytes);
    const auto resident = std::max(activePreviewBytes, rawResident - evictableCacheBytes);
    if (resident > memoryBudget_) return false;
    qsizetype total = 0, prospective = resident;
    for (const ImageFramePtr& frame : previewFrames) {
        const qsizetype cost = estimatedFullFrameCost(*frame);
        if (cost <= 0 || cost > automaticFullLoadBudget_ - total) {
            return false;
        }
        total += cost;
        const auto gpu = estimatedFullTextureCost(*frame);
        // Preserve old preview pixels/textures until the new upload is complete.
        if (cost > memoryBudget_ - prospective || gpu > memoryBudget_ - prospective - cost) {
            return false;
        }
        prospective += cost + gpu;
    }
    return total <= automaticFullLoadBudget_;
}

void ImageLoader::enforceMemoryBudget(DecodePurpose insertedPurpose) {
    const qsizetype reserve = std::min<qsizetype>(48LL * 1024 * 1024, memoryBudget_ / 4);
    auto evictOne = [](WeightedLruCache<ImageFrame>& cache) {
        return cache.evictLeastRecentlyUsed() > 0;
    };
    while (cachedBytes() > memoryBudget_) {
        bool evicted = false;
        if (fullCache_.cost() > 0 &&
            (insertedPurpose != DecodePurpose::Full ||
             fullCache_.cost() > memoryBudget_ / 2)) {
            evicted = evictOne(fullCache_);
        }
        if (!evicted && sourceCache_->cost() > memoryBudget_ / 8) {
            evicted = sourceCache_->evictLeastRecentlyUsed() > 0;
        }
        if (!evicted && previewCache_.cost() > reserve) {
            evicted = evictOne(previewCache_);
        }
        if (!evicted && thumbnailCache_.cost() > reserve) {
            evicted = evictOne(thumbnailCache_);
        }
        if (!evicted && sourceCache_->cost() > 0) {
            evicted = sourceCache_->evictLeastRecentlyUsed() > 0;
        }
        if (!evicted && fullCache_.cost() > 0) {
            evicted = evictOne(fullCache_);
        }
        if (!evicted && previewCache_.cost() > 0) {
            evicted = evictOne(previewCache_);
        }
        if (!evicted && thumbnailCache_.cost() > 0) {
            evicted = evictOne(thumbnailCache_);
        }
        if (!evicted) {
            break;
        }
    }
}

void ImageLoader::retireCacheOwner(std::shared_ptr<const void> owner, qsizetype cost) {
    // Small allocations are inexpensive; source-cache trims already on a worker
    // must not enqueue themselves back onto the writer.
    if (QThread::currentThread() != thread() || cost < 1024 * 1024) return;
    constexpr qsizetype maximumBytes = kDefaultMemoryBudget;
    const auto state = cacheRetirement_;
    auto bytes = state->bytes.load();
    if (state->owners.load() >= 64 || cost > maximumBytes - bytes) {

        return; // Preserve the bound; release synchronously under saturation.
    }
    // Only the GUI admits owners; workers only subtract counters.
    state->bytes.fetch_add(cost);
    ++state->owners;

    retirePool_.start([owner = std::move(owner), state, cost]() mutable {
        owner.reset();
        state->bytes.fetch_sub(cost);
        --state->owners;

    }, 100);
}

void ImageLoader::reclaimInactiveResources() {
    if (retirementPending_->load() || residentResourceBytes() <= memoryBudget_) return;
    for (const auto& handle : imagePrefetchHandles_) handle.cancel();
    for (const auto& handle : rawPrefetchHandles_) handle.cancel();
    const auto deficit = residentResourceBytes() - memoryBudget_;
    QVector<std::shared_ptr<const void>> retired;
    qsizetype retiredCost = 0;
    QElapsedTimer timer;timer.start();
    const auto collect = [&](auto result) {
        retiredCost += result.cost;
        for (auto& owner : result.retired) retired.append(std::move(owner));
    };
    for (auto* cache : {&fullCache_, &previewCache_, &thumbnailCache_}) {
        if (timer.elapsed() >= 4 || retiredCost >= deficit) break;
        collect(cache->pruneUnused(32,deficit-retiredCost));
    }
    if (timer.elapsed() < 4 && retiredCost < deficit)
        collect(sourceCache_->pruneUnused(32,deficit-retiredCost));
    if (retired.isEmpty()) return;

    retirementPending_->store(true);
    const auto pending = retirementPending_;
    const QPointer<ImageLoader> self(this);
    // Run memory retirement on a dedicated thread so disk cache / JPEG stripe builds
    // in writePool_ never block cache reclamation.
    retirePool_.start([owners = std::move(retired), pending, self]() mutable {
        owners.clear();
        pending->store(false);
        if (self) {
            QMetaObject::invokeMethod(self, [self] {
                if (self) self->scheduleResourceMaintenance();
            }, Qt::QueuedConnection);
        }
    }, 100);
}

WeightedLruCache<ImageFrame>& ImageLoader::cacheFor(DecodePurpose purpose) {
    switch (purpose) {
    case DecodePurpose::Thumbnail: return thumbnailCache_;
    case DecodePurpose::Region:
    case DecodePurpose::Preview: return previewCache_;
    case DecodePurpose::Full: return fullCache_;
    }
    return previewCache_;
}

const WeightedLruCache<ImageFrame>& ImageLoader::cacheFor(DecodePurpose purpose) const {
    switch (purpose) {
    case DecodePurpose::Thumbnail: return thumbnailCache_;
    case DecodePurpose::Region:
    case DecodePurpose::Preview: return previewCache_;
    case DecodePurpose::Full: return fullCache_;
    }
    return previewCache_;
}

QString ImageLoader::cacheKey(const DecodeRequest& request, const QString& decoderIdentity) {
    const QFileInfo info(request.path);
    return cacheKeyPrefix(request, info.absoluteFilePath(), info.size(), info.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') +
        (request.rawParameters ? request.rawParameters->cacheKey() : QStringLiteral("encoded")) +
        QLatin1Char('|') + decoderIdentity;
}

} // namespace mvpview
