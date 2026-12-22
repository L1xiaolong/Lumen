#include "io/disk_cache_manager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>

#include <algorithm>
#include <atomic>
#include <vector>

namespace mvpview {
namespace {

std::atomic<qint64> gTotalBudgetBytes{DiskCacheManager::kDefaultTotalBudgetBytes};

struct CacheEntry {
    QString path;
    qint64 bytes = 0;
    qint64 modifiedMs = 0;
    bool isDirectory = false;
};

QString cacheRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
}

qint64 directoryBytes(const QDir& dir) {
    qint64 total = 0;
    for (const auto& info : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        total += info.size();
    }
    return total;
}

} // namespace

qint64 DiskCacheManager::totalBudgetBytes() {
    return gTotalBudgetBytes.load(std::memory_order_relaxed);
}

void DiskCacheManager::setTotalBudgetBytes(qint64 bytes) {
    const qint64 clamped = std::clamp(bytes, kMinTotalBudgetBytes, kMaxTotalBudgetBytes);
    gTotalBudgetBytes.store(clamped, std::memory_order_relaxed);
}

qint64 DiskCacheManager::budgetFor(Category category) {
    const qint64 total = totalBudgetBytes();
    switch (category) {
    case Category::Thumbnails:  return (total * 25) / 100;   // 256 MiB at 1 GiB
    case Category::Panorama:    return (total * 3125) / 10000; // 320 MiB at 1 GiB
    case Category::PngRaster:   return (total * 25) / 100;   // 256 MiB at 1 GiB
    case Category::JpegStripes: return (total * 125) / 1000; // 128 MiB at 1 GiB
    case Category::PngOverview: return (total * 625) / 10000; // 64 MiB at 1 GiB
    }
    return total / 5;
}

qint64 DiskCacheManager::currentUsageBytes() {
    const QString root = cacheRoot();
    if (root.isEmpty()) return 0;
    qint64 total = 0;
    const QStringList subdirs{
        QStringLiteral("thumbnails-v3"),
        QStringLiteral("panorama-tiles"),
        QStringLiteral("png-rasters-v1"),
        QStringLiteral("jpeg-stripes-v1"),
        QStringLiteral("png-indexed"),
    };
    for (const QString& sub : subdirs) {
        const QDir dir(root + QLatin1Char('/') + sub);
        if (!dir.exists()) continue;
        total += directoryBytes(dir);
        for (const auto& child : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            total += directoryBytes(QDir(child.absoluteFilePath()));
        }
    }
    return total;
}

void DiskCacheManager::enforceGlobalQuota(const QString& keepPath) {
    static QMutex quotaMutex;
    const QMutexLocker guard(&quotaMutex);
    const QString root = cacheRoot();
    if (root.isEmpty()) return;

    const qint64 budget = totalBudgetBytes();
    const QString canonicalKeep = keepPath.isEmpty() ? QString{} : QFileInfo(keepPath).absoluteFilePath();

    // Account for thumbnail packfile (managed via its own compactor) and collect evictable
    // file/directory cache entries from the other four cache subdirectories.
    qint64 fixedBytes = 0;
    const QFileInfo packInfo(root + QStringLiteral("/thumbnails-v3/thumbnails.pack"));
    if (packInfo.exists()) fixedBytes += packInfo.size();

    std::vector<CacheEntry> entries;
    qint64 evictableTotal = 0;

    auto collectFiles = [&](const QString& subdir, const QStringList& filters) {
        const QDir dir(root + QLatin1Char('/') + subdir);
        if (!dir.exists()) return;
        for (const auto& info : dir.entryInfoList(filters, QDir::Files | QDir::NoDotAndDotDot)) {
            const qint64 sz = info.size();
            entries.push_back({info.absoluteFilePath(), sz,
                               info.lastModified().toMSecsSinceEpoch(), false});
            evictableTotal += sz;
        }
    };
    collectFiles(QStringLiteral("png-rasters-v1"), {QStringLiteral("*.pixels")});
    collectFiles(QStringLiteral("jpeg-stripes-v1"), {QStringLiteral("*.stripes")});
    collectFiles(QStringLiteral("png-indexed"), {QStringLiteral("*.idx8")});

    const QDir panoDir(root + QStringLiteral("/panorama-tiles"));
    if (panoDir.exists()) {
        for (const auto& info : panoDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (info.fileName().size() != 64) continue;
            const qint64 sz = directoryBytes(QDir(info.absoluteFilePath()));
            entries.push_back({info.absoluteFilePath(), sz,
                               info.lastModified().toMSecsSinceEpoch(), true});
            evictableTotal += sz;
        }
    }

    qint64 total = fixedBytes + evictableTotal;
    if (total <= budget) return;

    // Evict oldest entries across all categories first (global LRU).
    std::sort(entries.begin(), entries.end(), [](const CacheEntry& a, const CacheEntry& b) {
        return a.modifiedMs < b.modifiedMs;
    });

    for (const auto& entry : entries) {
        if (total <= budget) break;
        if (!canonicalKeep.isEmpty() && entry.path == canonicalKeep) continue;
        QLockFile lock(entry.path + QStringLiteral(".lock"));
        lock.setStaleLockTime(30'000);
        if (!lock.tryLock(0)) continue;
        bool removed = false;
        if (entry.isDirectory) {
            removed = QDir(entry.path).removeRecursively();
        } else {
            removed = QFile::remove(entry.path);
        }
        lock.unlock();
        if (removed) {
            total -= entry.bytes;
        }
    }
}

QString DiskCacheManager::undoSnapshotsDirectory() {
    const QString root = cacheRoot();
    if (!root.isEmpty()) {
        const QString dir = root + QStringLiteral("/undo-snapshots");
        if (QDir().mkpath(dir)) return dir;
    }
    return QDir::tempPath();
}

QString DiskCacheManager::directorySnapshotsDirectory() {
    const QString root = cacheRoot();
    if (!root.isEmpty()) {
        return root + QStringLiteral("/directory-snapshots");
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
           QStringLiteral("/directory-snapshots");
}

} // namespace mvpview
