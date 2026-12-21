#include "io/thumbnail_disk_cache.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QBuffer>
#include <QDateTime>
#include <QScopeGuard>
#include <QFileInfo>
#include <QImageWriter>
#include <QMutexLocker>
#include <QLockFile>
#include <QStandardPaths>

#include <algorithm>

namespace mvpview {
namespace {
QImage readCacheImage(const QString& path, const char* format) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = file.readAll();
    static const QByteArray pngTrailer = QByteArray::fromHex("0000000049454e44ae426082");
    static const QByteArray jpegTrailer = QByteArray::fromHex("ffd9");
    if (!bytes.endsWith(format[0] == 'P' ? pngTrailer : jpegTrailer)) return {};
    QImage image;
    return image.loadFromData(bytes, format) ? image : QImage{};
}
} // namespace

ThumbnailDiskCache::ThumbnailDiskCache(QString rootDirectory)
    : rootDirectory_(std::move(rootDirectory)) {
    if (rootDirectory_.isEmpty()) {
        rootDirectory_ = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                         QStringLiteral("/thumbnails-v2");
    }
    maintenancePool_.setMaxThreadCount(1);
    QDir().mkpath(rootDirectory_);
}

QImage ThumbnailDiskCache::load(const QString& key) const {
    // A writer publishes a new immutable entry directly. Do not decode its
    // unfinished bytes, including when another process is filling this cache.
    {
        const QMutexLocker lock(&writeKeysMutex_);
        if (writingKeys_.contains(key)) return {};
    }
    // Valid entries are immutable. A locked writer may replace a corrupt entry;
    // concurrent readers reject incomplete payloads and fall back to the source.
    const QString base = pathForKey(key);
    for (const auto* format : {"PNG", "JPEG"}) {
        const QImage image = readCacheImage(
            base + (format[0] == 'P' ? QStringLiteral(".png") : QStringLiteral(".jpg")), format);
        if (!image.isNull()) return image;
    }
    return {};
}

bool ThumbnailDiskCache::store(const QString& key, const QImage& image,
                               const QSize& sourceSize, int validBits) const {
    if (image.isNull()) {
        return false;
    }
    {
        const QMutexLocker lock(&writeKeysMutex_);
        if (writingKeys_.contains(key)) return false;
        writingKeys_.insert(key);
    }
    const auto releaseKey = qScopeGuard([this, &key] {
        const QMutexLocker lock(&writeKeysMutex_);
        writingKeys_.remove(key);
    });
    bool hasTransparency = false;
    if (image.hasAlphaChannel()) {
        const QImage alphaProbe =
            image.format() == QImage::Format_ARGB32 ||
                    image.format() == QImage::Format_RGBA8888
                ? image
                : image.convertToFormat(QImage::Format_RGBA8888);
        for (int y = 0; y < alphaProbe.height() && !hasTransparency; ++y) {
            const auto* pixels = reinterpret_cast<const QRgb*>(alphaProbe.constScanLine(y));
            for (int x = 0; x < alphaProbe.width(); ++x) {
                if (qAlpha(pixels[x]) != 255) {
                    hasTransparency = true;
                    break;
                }
            }
        }
    }
    const QString suffix = hasTransparency ? QStringLiteral(".png") : QStringLiteral(".jpg");
    const QString path = pathForKey(key) + suffix;
    const char* format = hasTransparency ? "PNG" : "JPEG";
    // Cooperating processes hold this lock through validation, repair and publication.
    // Never delete a partial file while another writer is still filling it.
    QLockFile entryLock(pathForKey(key) + QStringLiteral(".lock"));
    entryLock.setStaleLockTime(30'000); // Recover cleanly after a crashed writer.
    if (!entryLock.tryLock(0)) return false;
    if (!readCacheImage(path, format).isNull()) return true;
    if (QFile::exists(path) && !QFile::remove(path)) return false;
    const int quality = hasTransparency ? 20 : 85;
    QByteArray encoded;
    QBuffer buffer(&encoded);
    if (!buffer.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    // Metadata belongs to the encoded entry. Setting it on a shared QImage
    // detaches and copies all pixels even though their contents never change.
    if (sourceSize.isValid()) {
        writer.setText(QStringLiteral("mvpview.sourceWidth"), QString::number(sourceSize.width()));
        writer.setText(QStringLiteral("mvpview.sourceHeight"), QString::number(sourceSize.height()));
    }
    if (validBits > 0)
        writer.setText(QStringLiteral("mvpview.validBits"), QString::number(validBits));
    if (!writer.write(image)) return false;
    // These files are disposable, content-addressed cache entries. Replacing
    // hundreds of them through QSaveFile triggers process termination on some
    // Windows installations. Create each key once without temporary-file renames;
    // a partial entry is rejected by load() and repaired by the next locked writer.
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return !readCacheImage(path, format).isNull();
    if (file.write(encoded) != encoded.size() || !file.flush()) {
        file.close();
        (void)file.remove();
        return false;
    }
    file.close();
    if ((++storeCount_ % 64U) == 0U) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        qint64 previous = lastTrimMs_.load();
        bool idle = false;
        if (now - previous >= 60'000 && lastTrimMs_.compare_exchange_strong(previous, now) &&
            maintenanceScheduled_.compare_exchange_strong(idle, true)) {
            maintenancePool_.start([this] {
                const auto finished = qScopeGuard([this] { maintenanceScheduled_.store(false); });
                trimIfNeeded();
            });
        }
    }
    return true;
}

QString ThumbnailDiskCache::pathForKey(const QString& key) const {
    const QByteArray digest =
        QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex();
    return rootDirectory_ + QLatin1Char('/') + QString::fromLatin1(digest);
}

void ThumbnailDiskCache::trimIfNeeded() const {
    constexpr qint64 maximumBytes = 512LL * 1024 * 1024;
    const QMutexLocker lock(&trimMutex_);
    QDir directory(rootDirectory_);
    // Reclaim orphaned .lock files left behind by crashed writers.
    const QDateTime staleLockCutoff = QDateTime::currentDateTimeUtc().addSecs(-60);
    const QFileInfoList lockFiles = directory.entryInfoList(
        {QStringLiteral("*.lock")}, QDir::Files, QDir::Time | QDir::Reversed);
    for (const QFileInfo& lockInfo : lockFiles) {
        if (lockInfo.lastModified().toUTC() >= staleLockCutoff) continue;
        QLockFile orphanLock(lockInfo.absoluteFilePath());
        orphanLock.setStaleLockTime(30'000);
        if (orphanLock.tryLock(0)) orphanLock.unlock();
    }
    QFileInfoList files = directory.entryInfoList(
        {QStringLiteral("*.png"), QStringLiteral("*.jpg")}, QDir::Files | QDir::Readable,
        QDir::Time | QDir::Reversed);
    qint64 totalBytes = 0;
    for (const QFileInfo& file : std::as_const(files)) totalBytes += file.size();
    if (totalBytes <= maximumBytes) return;
    const qint64 targetBytes = maximumBytes * 9 / 10;
    for (const QFileInfo& file : std::as_const(files)) {
        if (totalBytes <= targetBytes) break;
        const QString entryLockPath =
            file.absolutePath() + QLatin1Char('/') + file.completeBaseName() + QStringLiteral(".lock");
        QLockFile entryLock(entryLockPath);
        entryLock.setStaleLockTime(30'000);
        if (!entryLock.tryLock(0)) continue;
        const qint64 size = file.size();
        if (QFile::remove(file.absoluteFilePath())) totalBytes -= size;
    }
}

} // namespace mvpview
