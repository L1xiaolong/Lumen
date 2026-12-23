#pragma once

#include <QString>
#include <QtGlobal>

namespace mvpview {

// Unified disk cache quota manager coordinating all 5 on-disk cache subsystems
// (thumbnails, panorama tiles, PNG mapped rasters, JPEG stripes, PNG indexed overviews)
// under a single configurable aggregate budget (default 1 GiB instead of ~19.25 GiB).
class DiskCacheManager {
public:
    enum class Category {
        Thumbnails,
        Panorama,
        PngRaster,
        JpegStripes,
        PngOverview,
    };

    static constexpr qint64 kMiB = 1024LL * 1024LL;
    static constexpr qint64 kDefaultTotalBudgetBytes = 1024LL * kMiB; // 1 GiB
    static constexpr qint64 kMinTotalBudgetBytes = 256LL * kMiB;
    static constexpr qint64 kMaxTotalBudgetBytes = 8192LL * kMiB;

    [[nodiscard]] static qint64 totalBudgetBytes();
    static void setTotalBudgetBytes(qint64 bytes);

    // Per-category soft quota derived proportionally from totalBudgetBytes().
    [[nodiscard]] static qint64 budgetFor(Category category);
    [[nodiscard]] static QString directory(Category category);

    // Current aggregate disk usage across all cache directories under CacheLocation.
    [[nodiscard]] static qint64 currentUsageBytes();

    // Evicts oldest unpinned entries across all cache categories if total usage exceeds
    // totalBudgetBytes(). Safe to call from any background worker thread.
    static bool enforceGlobalQuota(const QString& keepPath = {}, qint64 incomingBytes = 0);

    // Dedicated volume-backed directory for edit undo snapshots (off Linux tmpfs /tmp).
    [[nodiscard]] static QString undoSnapshotsDirectory();

    // Directory for cached directory snapshots under CacheLocation (excluded from OS backups).
    [[nodiscard]] static QString directorySnapshotsDirectory();
};

} // namespace mvpview
