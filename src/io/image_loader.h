#pragma once
#include "core/result_buffer_budget.h"

#include "core/weighted_lru_cache.h"
#include "io/image_decoder.h"

#include <QObject>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QReadWriteLock>
#include <QThreadPool>
#include <QVector>
#include <QVariantMap>
#include <QTimer>
#include <QElapsedTimer>

#include <deque>
#include <list>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace mvpview {

class ThumbnailDiskCache;

enum class LoadCategory { Interactive, VisibleThumbnail, NearViewport, Metadata, Background };

struct RequestOptions {
    LoadCategory category = LoadCategory::Interactive;
    int priorityAdjustment = 0;
    QString caller;
    // Fixed overlays retain their own consumer priority when browser demand changes.
    bool viewportManaged = true;
};

class LoadHandle final {
  public:
    LoadHandle() = default;
    void cancel() const;
    [[nodiscard]] bool isCancelled() const;
    [[nodiscard]] explicit operator bool() const { return state_ != nullptr; }

  private:
    struct State {
        std::atomic_bool cancelled{false};
        std::shared_ptr<std::atomic_int> activeConsumers;
        std::weak_ptr<ResultBufferBudget> workingBudget;
        std::weak_ptr<ResultBufferBudget> resultBudget;
        QMutex nextMutex;
        std::shared_ptr<State> next;
    };
    explicit LoadHandle(std::shared_ptr<State> state) : state_(std::move(state)) {}
    std::shared_ptr<State> state_;
    friend class ImageLoader;
};

class ImageLoader final : public QObject {
    Q_OBJECT

  public:
    using Callback = std::function<void(quint64, const DecodeResult&)>;

    explicit ImageLoader(std::shared_ptr<const IImageDecoder> decoder, QObject* parent = nullptr,
                         std::shared_ptr<ThumbnailDiskCache> diskCache = {});

    ~ImageLoader() override;

    LoadHandle request(quint64 requestId, DecodeRequest request, Callback callback,
                       int priority = 0);
    LoadHandle request(quint64 requestId, DecodeRequest request, Callback callback,
                       RequestOptions options);
    LoadHandle requestFirstPreview(quint64 requestId, DecodeRequest request, Callback callback,
                                   RequestOptions options, const QFileInfo& inspectedFile);
    void prefetchAdjacentImages(const QStringList& paths, int index, const QSize& previewSize);
    void prefetchAdjacentRawFrames(const QString& path, const RawImageParameters& current,
                                   const QSize& previewSize);
    void setRawParameters(const QString& path, const std::optional<RawImageParameters>& parameters);
    void setRawParametersBatch(const QStringList& paths,
                               const std::optional<RawImageParameters>& parameters,
                               const QString& primaryPath = {});
    // File-derived defaults fill an empty entry; they do not change the rendered pixels.
    bool adoptRawParameters(const QString& path, const RawImageParameters& parameters);
    [[nodiscard]] QString rawParametersRevision(const QString& path) const;
    [[nodiscard]] int rawPresetRevision() const { return rawPresetRevision_; }
    void invalidateRawPresets();
    [[nodiscard]] QString displayRevision() const;
    [[nodiscard]] std::optional<RawImageParameters> rawParameters(const QString& path) const;
    // File-derived defaults remain available to the inspector, but are not decode overrides.
    [[nodiscard]] std::optional<RawImageParameters> rawParametersOverride(const QString& path) const;
    // Non-blocking scheduling hint from the last worker snapshot, not a freshness guarantee.
    [[nodiscard]] bool isCached(DecodeRequest request) const;
    [[nodiscard]] ImageFramePtr cachedFrame(DecodeRequest request) const;
    [[nodiscard]] qsizetype cachedBytes() const;
    [[nodiscard]] qsizetype residentPixelBytes() const;
    [[nodiscard]] qsizetype nominalGpuPixelBytes() const;
    [[nodiscard]] std::shared_ptr<PixelMemoryLedger> residentPixelLedger() const {
        return residentAccounting_;
    }
    [[nodiscard]] qsizetype residentResourceBytes() const;
    // Keep externally held UI pixels registered for the returned token's lifetime.
    [[nodiscard]] PixelMemoryOwnership accountImagePixels(const QImage& image) const;
    [[nodiscard]] qsizetype memoryBudget() const { return memoryBudget_; }
    void setMemoryBudget(qsizetype bytes);
    // Computes a RAM-aware default cache budget: clamp(3% of physical RAM, 64 MiB, 256 MiB).
    [[nodiscard]] static qsizetype recommendedMemoryBudget();
    [[nodiscard]] bool
    canAutomaticallyLoadFull(const QVector<ImageFramePtr>& previewFrames) const;
    using AnalysisWork = std::function<QVariantMap(const std::function<bool()>&)>;
    LoadHandle requestAnalysis(AnalysisWork work, std::function<void(QVariantMap)> callback);
    LoadHandle requestMetadata(quint64 requestId, ImageFramePtr frame, Callback callback);
    LoadHandle requestMetadata(quint64 requestId, const QString& path, Callback callback);
    void updateViewport(const QString& owner, const QHash<QString, int>& priorities, bool fast);
    [[nodiscard]] bool hasInteractiveWork() const;
    [[nodiscard]] bool fastScrolling() const;
    void clearCache();
    void invalidatePaths(const QStringList& paths);
    // Drops cached file stat entries for a directory/file on QFileSystemWatcher notifications
    // without discarding decoded frames whose (size, mtime) still match after re-stat.
    void invalidateFileSnapshots(const QString& pathOrDirectory);
    // Releases large preview/full-resolution frames while retaining inexpensive thumbnails.
    void clearTransientCaches();
    void preserveViewerPreviews(bool enabled) { preserveViewerPreviews_ = enabled; }
    void setViewerStandby(bool idle);
    [[nodiscard]] bool viewerStandby() const { return viewerStandby_; }

    [[nodiscard]] static QString cacheKey(const DecodeRequest& request,
                                          const QString& decoderIdentity = {});

  signals:
    void displayRevisionChanged();
    void rawParametersChanged(const QString& path);
    void rawPresetsChanged();
    void rawParametersRequired(const QString& path);
    void thumbnailMetadataReady(const QString& path, const QSize& sourceSize, int validBits);

  private:
    mutable QString displayRevision_;
    struct PendingRequest {
        quint64 requestId = 0;
        Callback callback;
        std::shared_ptr<LoadHandle::State> state;
        int initialPriority = 0;
        bool viewportManaged = true;
    };

    struct InFlightRequest {
        QVector<PendingRequest> pending;
        std::shared_ptr<std::atomic_int> activeConsumers;
        quint64 generation = 0;
        QString path;
        int priority = 0;
        std::shared_ptr<std::atomic_int> workingPriority;
        bool serialized = false;
        bool running = false;
        DecodePurpose purpose = DecodePurpose::Preview;
        bool viewportPriorityKnown = false;
        QElapsedTimer queuedAt;
        std::function<void()> work;
    };

    struct FileSnapshot {
        QString absolutePath;
        qint64 size = 0;
        qint64 modifiedMs = 0;
        qint64 validatedAtMs = 0;
        int presetRevision = 0;
        bool browsable = false;
        bool rawParametersChecked = false;
        std::optional<RawImageParameters> inferredRawParameters;
    };
    struct FileSnapshotNode {
        FileSnapshot snapshot;
        std::list<QString>::iterator lruIt;
    };
    static constexpr qsizetype kMaxFileSnapshots = 4096;
    static constexpr qint64 kStatCacheTtlMs = 2000;
    QElapsedTimer statClock_;
    std::list<QString> fileSnapshotOrder_;
    QHash<QString, FileSnapshotNode> fileSnapshots_;
    void putFileSnapshot(const QString& path, FileSnapshot snapshot);
    std::optional<FileSnapshot> freshFileSnapshot(const QString& path, bool requireRawChecked);
    void clearFileSnapshots();
    int rawPresetRevision_ = 0;
    [[nodiscard]] LoadHandle requestImpl(quint64 requestId, DecodeRequest request,
                                         Callback callback, int priority, bool viewportManaged = true,
                                         std::optional<FileSnapshot> snapshot = std::nullopt);
    bool refreshThumbnailPriority(InFlightRequest& request);
    [[nodiscard]] WeightedLruCache<ImageFrame>& cacheFor(DecodePurpose purpose);
    void scheduleJpegStripes(const QString& path, QSize size);
    [[nodiscard]] const WeightedLruCache<ImageFrame>& cacheFor(DecodePurpose purpose) const;
    void enforceMemoryBudget(DecodePurpose insertedPurpose);
    [[nodiscard]] static qsizetype estimatedFullFrameCost(const ImageFrame& preview);
    [[nodiscard]] static qsizetype estimatedFullTextureCost(const ImageFrame& preview);

    void dispatch();
    void startQueuedRequests();
    quint64 stripeSchedule_ = 0;
    void scheduleDispatch();
    void scheduleResourceMaintenance();
    void trimForBackground();
    void restoreFromBackground();
    void reclaimInactiveResources();
    void retireCacheOwner(std::shared_ptr<const void> owner, qsizetype cost);
    int viewportPriority(const QString& path) const;
    struct Viewport { QHash<QString, int> priorities; bool fast = false; };
    QHash<QString, Viewport> viewports_;
    QHash<QString, quint64> ownerService_;
    quint64 serviceSequence_ = 0;
    QVector<LoadHandle> rawPrefetchHandles_;
    QVector<LoadHandle> imagePrefetchHandles_;
    QTimer dispatchTimer_;
    QTimer dispatchWake_;
    QTimer resourceMaintenanceTimer_;
    QTimer backgroundTrimTimer_;
    bool preserveViewerPreviews_ = false;
    bool viewerStandby_ = false;
    bool backgroundTrimmed_ = false;
    bool sawActiveApplication_ = false;
    std::shared_ptr<std::atomic_bool> retirementPending_ = std::make_shared<std::atomic_bool>(false);
    struct CacheRetirementState {
        std::atomic_int owners{0};
        std::atomic<qsizetype> bytes{0};
    };
    std::shared_ptr<CacheRetirementState> cacheRetirement_ = std::make_shared<CacheRetirementState>();
    QElapsedTimer completionClock_;
    std::deque<std::function<void()>> completions_;
    std::shared_ptr<ResultBufferBudget> resultBufferBudget_ =
        std::make_shared<ResultBufferBudget>(128LL * 1024 * 1024);
    std::shared_ptr<ResultBufferBudget> decodeWorkingBudget_ =
        std::make_shared<ResultBufferBudget>(512LL * 1024 * 1024);
    QThreadPool writePool_;
    QThreadPool retirePool_;
    std::shared_ptr<std::atomic_int> pendingWrites_ = std::make_shared<std::atomic_int>(0);
    int parallelRunning_ = 0;
    int serializedRunning_ = 0;
    std::shared_ptr<PixelMemoryLedger> cacheAccounting_ = std::make_shared<PixelMemoryLedger>();
    std::shared_ptr<PixelMemoryLedger> residentAccounting_ = std::make_shared<PixelMemoryLedger>();
    std::shared_ptr<SourceFrameCache> sourceCache_ = std::make_shared<SourceFrameCache>(cacheAccounting_, residentAccounting_);
    std::shared_ptr<const IImageDecoder> decoder_;
    std::shared_ptr<ThumbnailDiskCache> diskCache_;
    static constexpr qsizetype kDefaultMemoryBudget = 384LL * 1024 * 1024;
    WeightedLruCache<ImageFrame> thumbnailCache_{kDefaultMemoryBudget};
    WeightedLruCache<ImageFrame> previewCache_{kDefaultMemoryBudget};
    WeightedLruCache<ImageFrame> fullCache_{kDefaultMemoryBudget};
    qsizetype memoryBudget_ = kDefaultMemoryBudget;
    qsizetype automaticFullLoadBudget_ = 256LL * 1024 * 1024;
    QThreadPool pool_;
    QThreadPool serializedPool_;
    mutable QReadWriteLock rawParametersLock_;
    QHash<QString, RawImageParameters> rawParameters_;
    QHash<QString, QString> rawParameterRevisions_;
    QHash<QString, InFlightRequest> inFlight_;
    quint64 nextInFlightGeneration_ = 0;
};

} // namespace mvpview
