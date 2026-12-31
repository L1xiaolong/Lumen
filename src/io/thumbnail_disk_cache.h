#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QReadWriteLock>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <list>

namespace mvpview {

// Single-file append-only thumbnail packfile with an in-memory O(1) hash index and
// concurrent pread() reads on POSIX. Eliminates tens of thousands of tiny
// cache/.lock files, ENOENT format probes, and directory-listing evictions.
class ThumbnailDiskCache final {
  public:
    explicit ThumbnailDiskCache(QString rootDirectory = {});
    ~ThumbnailDiskCache();

    [[nodiscard]] QImage load(const QString& key) const;
    [[nodiscard]] bool store(const QString& key, const QImage& image,
                             const QSize& sourceSize = {}, int validBits = 0) const;
    [[nodiscard]] QString rootDirectory() const { return rootDirectory_; }
    [[nodiscard]] QString pathForKey(const QString& key) const;

  private:
    struct PackEntry {
        qint64 payloadOffset = 0;
        quint32 payloadSize = 0;
        quint32 crc32 = 0;
        quint8 format = 0;       // 1 = JPEG, 2 = PNG
        quint8 colorSpaceTag = 0; // 0 = default, 1 = sRGB, 2 = DisplayP3, 3 = AdobeRgb, 4 = Bt2020
        quint16 validBits = 0;
        qint32 sourceWidth = 0;
        qint32 sourceHeight = 0;
        std::list<QByteArray>::iterator lruIt;
    };

    bool ensureOpened() const;
    bool refreshPackLocked() const;
    bool loadIndexFromPackLocked() const;
    void closePackLocked() const;
    void compactIfNeeded() const;
    [[nodiscard]] QByteArray readPayload(qint64 offset, quint32 size) const;

    QString rootDirectory_;
    QString packPath_;
    mutable QReadWriteLock lock_;
    mutable bool opened_ = false;
    mutable int posixReadFd_ = -1;
    mutable QFile packFile_;
    mutable QFile guardFile_;
    mutable quint64 generation_ = 0;
    mutable QElapsedTimer missRefreshClock_;
    mutable qint64 lastMissRefreshMs_ = -1000;
    mutable qint64 nextQuotaCheck_ = 0;
    mutable qint64 packSize_ = 0;
    mutable QMutex readerMutex_;
    mutable std::list<QByteArray> lruOrder_;
    mutable QHash<QByteArray, PackEntry> index_;
    mutable QMutex writeKeysMutex_;
    mutable QSet<QString> writingKeys_;
    mutable std::atomic_bool compactionScheduled_{false};
    mutable QThreadPool maintenancePool_;
};

} // namespace mvpview
