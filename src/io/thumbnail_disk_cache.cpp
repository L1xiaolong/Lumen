#include "io/thumbnail_disk_cache.h"

#include "core/display_color_space.h"
#include "io/disk_cache_manager.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QMutexLocker>
#include <QReadLocker>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QWriteLocker>

#include <libdeflate.h>
#include <turbojpeg.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

namespace mvpview {
namespace {

constexpr quint32 kPackMagic = 0x50544D4C;   // "LMTP"
constexpr quint32 kPackVersion = 3;
constexpr quint32 kRecordMagic = 0x52454333; // "REC3"
constexpr quint8 kFormatJpeg = 1;
constexpr quint8 kFormatPng = 2;
constexpr quint32 kMaxPayloadBytes = 8U * 1024U * 1024U;

#pragma pack(push, 1)
struct PackFileHeader {
    quint32 magic;
    quint32 version;
    quint64 reserved;
};

struct PackRecordHeader {
    quint32 magic;
    quint8 format;
    quint8 colorSpaceTag;
    quint16 validBits;
    qint32 sourceWidth;
    qint32 sourceHeight;
    quint32 payloadSize;
    quint32 crc32;
    quint8 keyHash[16];
};
#pragma pack(pop)

static_assert(sizeof(PackFileHeader) == 16);
static_assert(sizeof(PackRecordHeader) == 40);

QByteArray keyDigest16(const QString& key) {
    return QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).left(16);
}

quint32 computeRecordCrc(const quint8 keyHash[16], const QByteArray& payload) {
    uint32_t crc = libdeflate_crc32(0, keyHash, 16);
    if (!payload.isEmpty()) {
        crc = libdeflate_crc32(crc, payload.constData(), static_cast<std::size_t>(payload.size()));
    }
    return static_cast<quint32>(crc);
}

quint8 encodeColorSpaceTag(const QColorSpace& space) {
    if (!space.isValid()) return 0;
    if (space == QColorSpace(QColorSpace::SRgb)) return 1;
    if (space == QColorSpace(QColorSpace::DisplayP3)) return 2;
    if (space == QColorSpace(QColorSpace::AdobeRgb)) return 3;
    if (space == QColorSpace(QColorSpace::Bt2020)) return 4;
    return 0;
}

QColorSpace decodeColorSpaceTag(quint8 tag) {
    switch (tag) {
    case 1: return QColorSpace(QColorSpace::SRgb);
    case 2: return QColorSpace(QColorSpace::DisplayP3);
    case 3: return QColorSpace(QColorSpace::AdobeRgb);
    case 4: return QColorSpace(QColorSpace::Bt2020);
    default: return {};
    }
}

struct ThreadTurboJpeg {
    tjhandle compressor = nullptr;
    tjhandle decompressor = nullptr;
    ~ThreadTurboJpeg() {
        if (compressor) tjDestroy(compressor);
        if (decompressor) tjDestroy(decompressor);
    }
};

ThreadTurboJpeg& threadTurboJpeg() {
    thread_local ThreadTurboJpeg handles;
    return handles;
}

bool encodeJpegFast(const QImage& image, QByteArray& out) {
    auto& tj = threadTurboJpeg();
    if (!tj.compressor) {
        tj.compressor = tjInitCompress();
        if (!tj.compressor) return false;
    }
    int pixelFormat = -1;
    QImage converted;
    const QImage* src = &image;
    switch (image.format()) {
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
        pixelFormat = TJPF_BGRX;
        break;
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBX8888:
        pixelFormat = TJPF_RGBX;
        break;
    case QImage::Format_RGB888:
        pixelFormat = TJPF_RGB;
        break;
    default:
        converted = image.convertToFormat(QImage::Format_RGB32);
        if (converted.isNull()) return false;
        src = &converted;
        pixelFormat = TJPF_BGRX;
        break;
    }
    unsigned char* jpegBuf = nullptr;
    unsigned long jpegSize = 0;
    const int rc = tjCompress2(
        tj.compressor,
        src->constBits(),
        src->width(),
        static_cast<int>(src->bytesPerLine()),
        src->height(),
        pixelFormat,
        &jpegBuf,
        &jpegSize,
        TJSAMP_420,
        85,
        TJFLAG_FASTDCT);
    if (rc != 0 || !jpegBuf || jpegSize == 0) {
        if (jpegBuf) tjFree(jpegBuf);
        return false;
    }
    out = QByteArray(reinterpret_cast<const char*>(jpegBuf), static_cast<qsizetype>(jpegSize));
    tjFree(jpegBuf);
    return true;
}

QImage decodeJpegFast(const QByteArray& bytes) {
    auto& tj = threadTurboJpeg();
    if (!tj.decompressor) {
        tj.decompressor = tjInitDecompress();
        if (!tj.decompressor) return {};
    }
    int width = 0;
    int height = 0;
    int subsamp = 0;
    int colorspace = 0;
    if (tjDecompressHeader3(tj.decompressor,
                            reinterpret_cast<const unsigned char*>(bytes.constData()),
                            static_cast<unsigned long>(bytes.size()),
                            &width, &height, &subsamp, &colorspace) != 0 ||
        width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        return {};
    }
    QImage image(width, height, QImage::Format_RGB32);
    if (image.isNull()) return {};
    if (tjDecompress2(tj.decompressor,
                      reinterpret_cast<const unsigned char*>(bytes.constData()),
                      static_cast<unsigned long>(bytes.size()),
                      image.bits(), width, static_cast<int>(image.bytesPerLine()), height,
                      TJPF_BGRX, TJFLAG_FASTDCT | TJFLAG_FASTUPSAMPLE) != 0) {
        return {};
    }
    return image;
}

bool imageHasNonOpaqueAlpha(const QImage& image) {
    if (!image.hasAlphaChannel()) return false;
    const QImage probe =
        (image.format() == QImage::Format_ARGB32 || image.format() == QImage::Format_RGBA8888)
            ? image
            : image.convertToFormat(QImage::Format_RGBA8888);
    if (probe.isNull()) return false;
    const bool argb = (probe.format() == QImage::Format_ARGB32);
    for (int y = 0; y < probe.height(); ++y) {
        if (argb) {
            const auto* pixels = reinterpret_cast<const QRgb*>(probe.constScanLine(y));
            for (int x = 0; x < probe.width(); ++x) {
                if (qAlpha(pixels[x]) != 255) return true;
            }
        } else {
            const uchar* row = probe.constScanLine(y);
            const int w = probe.width();
            for (int x = 0; x < w; ++x) {
                if (row[x * 4 + 3] != 255) return true;
            }
        }
    }
    return false;
}

} // namespace

ThumbnailDiskCache::ThumbnailDiskCache(QString rootDirectory)
    : rootDirectory_(std::move(rootDirectory)) {
    if (rootDirectory_.isEmpty()) {
        rootDirectory_ = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                         QStringLiteral("/thumbnails-v3");
    }
    packPath_ = rootDirectory_ + QStringLiteral("/thumbnails.pack");
    maintenancePool_.setMaxThreadCount(1);
    maintenancePool_.setExpiryTimeout(10'000);
}

ThumbnailDiskCache::~ThumbnailDiskCache() {
    maintenancePool_.clear();
    maintenancePool_.waitForDone();
    const QWriteLocker lock(&lock_);
    if (packFile_.isOpen()) packFile_.close();
#ifdef Q_OS_UNIX
    if (posixReadFd_ >= 0) {
        ::close(posixReadFd_);
        posixReadFd_ = -1;
    }
#endif
}

bool ThumbnailDiskCache::ensureOpened() const {
    {
        const QReadLocker rlock(&lock_);
        if (opened_) return true;
    }
    const QWriteLocker wlock(&lock_);
    if (opened_) return true;
    QDir().mkpath(rootDirectory_);
    packFile_.setFileName(packPath_);
    if (!packFile_.open(QIODevice::ReadWrite | QIODevice::Unbuffered)) {
        return false;
    }
    if (packFile_.size() < static_cast<qint64>(sizeof(PackFileHeader))) {
        packFile_.resize(0);
        const PackFileHeader hdr{kPackMagic, kPackVersion, 0};
        if (packFile_.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr)) != sizeof(hdr) ||
            !packFile_.flush()) {
            packFile_.close();
            return false;
        }
        packSize_ = sizeof(hdr);
    } else {
        PackFileHeader hdr{};
        packFile_.seek(0);
        if (packFile_.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) != sizeof(hdr) ||
            hdr.magic != kPackMagic || hdr.version != kPackVersion) {
            packFile_.resize(0);
            const PackFileHeader fresh{kPackMagic, kPackVersion, 0};
            if (packFile_.write(reinterpret_cast<const char*>(&fresh), sizeof(fresh)) != sizeof(fresh) ||
                !packFile_.flush()) {
                packFile_.close();
                return false;
            }
            packSize_ = sizeof(fresh);
        } else {
            loadIndexFromPackLocked();
        }
    }
#ifdef Q_OS_UNIX
    const QByteArray nativePath = QFile::encodeName(packPath_);
    posixReadFd_ = ::open(nativePath.constData(), O_RDONLY | O_CLOEXEC);
#endif
    opened_ = true;
    return true;
}

void ThumbnailDiskCache::loadIndexFromPackLocked() const {
    index_.clear();
    lruOrder_.clear();
    const qint64 fileSize = packFile_.size();
    qint64 offset = sizeof(PackFileHeader);
    while (offset + static_cast<qint64>(sizeof(PackRecordHeader)) <= fileSize) {
        if (!packFile_.seek(offset)) break;
        PackRecordHeader rec{};
        if (packFile_.read(reinterpret_cast<char*>(&rec), sizeof(rec)) != sizeof(rec)) break;
        if (rec.magic != kRecordMagic || rec.payloadSize == 0 || rec.payloadSize > kMaxPayloadBytes) {
            // Stop at a partial tail record left by a crashed process and truncate cleanly.
            packFile_.resize(offset);
            break;
        }
        const qint64 payloadOffset = offset + static_cast<qint64>(sizeof(PackRecordHeader));
        const qint64 nextOffset = payloadOffset + static_cast<qint64>(rec.payloadSize);
        if (nextOffset > fileSize) {
            packFile_.resize(offset);
            break;
        }
        const QByteArray keyHash(reinterpret_cast<const char*>(rec.keyHash), 16);
        auto existing = index_.find(keyHash);
        if (existing != index_.end()) {
            lruOrder_.erase(existing->lruIt);
            index_.erase(existing);
        }
        lruOrder_.push_back(keyHash);
        auto it = std::prev(lruOrder_.end());
        index_.insert(keyHash, PackEntry{
            payloadOffset, rec.payloadSize, rec.crc32, rec.format, rec.colorSpaceTag,
            rec.validBits, rec.sourceWidth, rec.sourceHeight, it
        });
        offset = nextOffset;
    }
    packSize_ = offset;
}

QByteArray ThumbnailDiskCache::readPayload(qint64 offset, quint32 size) const {
    QByteArray data(static_cast<qsizetype>(size), Qt::Uninitialized);
#ifdef Q_OS_UNIX
    if (posixReadFd_ >= 0) {
        qsizetype total = 0;
        while (total < data.size()) {
            const ssize_t n = ::pread(posixReadFd_, data.data() + total,
                                      static_cast<std::size_t>(data.size() - total),
                                      static_cast<off_t>(offset + total));
            if (n <= 0) return {};
            total += n;
        }
        return data;
    }
#endif
    const QWriteLocker wlock(&lock_);
    if (!packFile_.isOpen() || !packFile_.seek(offset)) return {};
    if (packFile_.read(data.data(), data.size()) != data.size()) return {};
    return data;
}

QImage ThumbnailDiskCache::load(const QString& key) const {
    if (!ensureOpened()) return {};
    const QByteArray digest = keyDigest16(key);
    PackEntry entry{};
    QByteArray payload;
    {
        const QReadLocker rlock(&lock_);
        const auto found = index_.constFind(digest);
        if (found == index_.cend()) return {};
        entry = *found;
#ifdef Q_OS_UNIX
        // Hold shared read lock across pread() so background compaction cannot swap fd mid-read.
        payload = readPayload(entry.payloadOffset, entry.payloadSize);
#endif
    }
#ifndef Q_OS_UNIX
    payload = readPayload(entry.payloadOffset, entry.payloadSize);
#endif
    if (payload.size() != static_cast<qsizetype>(entry.payloadSize)) return {};
    if (computeRecordCrc(reinterpret_cast<const quint8*>(digest.constData()), payload) != entry.crc32) {
        return {};
    }

    QImage image;
    if (entry.format == kFormatJpeg) {
        image = decodeJpegFast(payload);
        if (image.isNull()) {
            (void)image.loadFromData(payload, "JPEG");
        }
    } else if (entry.format == kFormatPng) {
        (void)image.loadFromData(payload, "PNG");
    }
    if (image.isNull()) return {};

    if (const QColorSpace cs = decodeColorSpaceTag(entry.colorSpaceTag); cs.isValid()) {
        image.setColorSpace(cs);
    }
    if (entry.sourceWidth > 0 && entry.sourceHeight > 0) {
        image.setText(QStringLiteral("mvpview.sourceWidth"), QString::number(entry.sourceWidth));
        image.setText(QStringLiteral("mvpview.sourceHeight"), QString::number(entry.sourceHeight));
    }
    if (entry.validBits > 0) {
        image.setText(QStringLiteral("mvpview.validBits"), QString::number(entry.validBits));
    }
    return image;
}

bool ThumbnailDiskCache::store(const QString& key, const QImage& image,
                               const QSize& sourceSize, int validBits) const {
    if (image.isNull() || !ensureOpened()) return false;
    const QByteArray digest = keyDigest16(key);
    {
        const QReadLocker rlock(&lock_);
        if (index_.contains(digest)) return true;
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

    // Encode outside the packfile write lock so all decode worker threads encode in parallel.
    const bool hasAlpha = imageHasNonOpaqueAlpha(image);
    const quint8 csTag = encodeColorSpaceTag(image.colorSpace());
    QByteArray encoded;
    quint8 format = kFormatJpeg;
    if (!hasAlpha && (csTag != 0 || !image.colorSpace().isValid())) {
        if (!encodeJpegFast(image, encoded)) {
            QBuffer buffer(&encoded);
            if (!buffer.open(QIODevice::WriteOnly)) return false;
            QImageWriter writer(&buffer, "JPEG");
            writer.setQuality(85);
            if (!writer.write(image)) return false;
        }
    } else {
        format = kFormatPng;
        QBuffer buffer(&encoded);
        if (!buffer.open(QIODevice::WriteOnly)) return false;
        QImageWriter writer(&buffer, "PNG");
        writer.setQuality(20);
        if (!writer.write(image)) return false;
    }
    if (encoded.isEmpty() || static_cast<quint64>(encoded.size()) > kMaxPayloadBytes) {
        return false;
    }

    PackRecordHeader rec{};
    rec.magic = kRecordMagic;
    rec.format = format;
    rec.colorSpaceTag = csTag;
    rec.validBits = static_cast<quint16>(std::clamp(validBits, 0, 65535));
    rec.sourceWidth = sourceSize.isValid() ? sourceSize.width() : 0;
    rec.sourceHeight = sourceSize.isValid() ? sourceSize.height() : 0;
    rec.payloadSize = static_cast<quint32>(encoded.size());
    std::memcpy(rec.keyHash, digest.constData(), 16);
    rec.crc32 = computeRecordCrc(rec.keyHash, encoded);

    QByteArray recordBuffer;
    recordBuffer.resize(static_cast<qsizetype>(sizeof(rec)) + encoded.size());
    std::memcpy(recordBuffer.data(), &rec, sizeof(rec));
    std::memcpy(recordBuffer.data() + sizeof(rec), encoded.constData(),
                static_cast<std::size_t>(encoded.size()));

    bool triggerCompact = false;
    {
        const QWriteLocker wlock(&lock_);
        if (index_.contains(digest)) return true;
        if (!packFile_.isOpen()) return false;
        const qint64 offset = packSize_;
        if (!packFile_.seek(offset)) return false;
        if (packFile_.write(recordBuffer) != recordBuffer.size()) {
            packFile_.resize(offset);
            return false;
        }
        const qint64 payloadOffset = offset + static_cast<qint64>(sizeof(rec));
        packSize_ = payloadOffset + encoded.size();
        lruOrder_.push_back(digest);
        auto it = std::prev(lruOrder_.end());
        index_.insert(digest, PackEntry{
            payloadOffset, rec.payloadSize, rec.crc32, rec.format, rec.colorSpaceTag,
            rec.validBits, rec.sourceWidth, rec.sourceHeight, it
        });
        triggerCompact = packSize_ > DiskCacheManager::budgetFor(DiskCacheManager::Category::Thumbnails);
    }

    if (triggerCompact) {
        bool expected = false;
        if (compactionScheduled_.compare_exchange_strong(expected, true)) {
            maintenancePool_.start([this] {
                const auto done = qScopeGuard([this] { compactionScheduled_.store(false); });
                compactIfNeeded();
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

void ThumbnailDiskCache::compactIfNeeded() const {
    const QWriteLocker wlock(&lock_);
    const qint64 maxPackBytes = DiskCacheManager::budgetFor(DiskCacheManager::Category::Thumbnails);
    const qint64 targetBytes = (maxPackBytes * 80) / 100;
    if (!opened_ || packSize_ <= maxPackBytes || !packFile_.isOpen()) return;

    // Keep the most recent entries fitting within targetBytes.
    std::vector<QByteArray> keepKeys;
    qint64 keptBytes = sizeof(PackFileHeader);
    for (auto it = lruOrder_.rbegin(); it != lruOrder_.rend(); ++it) {
        const auto found = index_.constFind(*it);
        if (found == index_.cend()) continue;
        const qint64 recBytes = static_cast<qint64>(sizeof(PackRecordHeader)) + found->payloadSize;
        if (keptBytes + recBytes > targetBytes) break;
        keptBytes += recBytes;
        keepKeys.push_back(*it);
    }
    std::reverse(keepKeys.begin(), keepKeys.end());

    const QString tmpPath = packPath_ + QStringLiteral(".compact");
    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    const PackFileHeader hdr{kPackMagic, kPackVersion, 0};
    if (out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr)) != sizeof(hdr)) {
        out.close();
        QFile::remove(tmpPath);
        return;
    }

    std::list<QByteArray> newLru;
    QHash<QByteArray, PackEntry> newIndex;
    newIndex.reserve(static_cast<qsizetype>(keepKeys.size()));
    qint64 newOffset = sizeof(PackFileHeader);
    for (const QByteArray& keyHash : keepKeys) {
        const auto found = index_.constFind(keyHash);
        if (found == index_.cend()) continue;
        const PackEntry& oldEntry = *found;
        if (!packFile_.seek(oldEntry.payloadOffset)) continue;
        const QByteArray payload = packFile_.read(oldEntry.payloadSize);
        if (payload.size() != static_cast<qsizetype>(oldEntry.payloadSize)) continue;
        PackRecordHeader rec{};
        rec.magic = kRecordMagic;
        rec.format = oldEntry.format;
        rec.colorSpaceTag = oldEntry.colorSpaceTag;
        rec.validBits = oldEntry.validBits;
        rec.sourceWidth = oldEntry.sourceWidth;
        rec.sourceHeight = oldEntry.sourceHeight;
        rec.payloadSize = oldEntry.payloadSize;
        rec.crc32 = oldEntry.crc32;
        std::memcpy(rec.keyHash, keyHash.constData(), 16);
        if (out.write(reinterpret_cast<const char*>(&rec), sizeof(rec)) != sizeof(rec) ||
            out.write(payload) != payload.size()) {
            out.close();
            QFile::remove(tmpPath);
            return;
        }
        const qint64 payloadOff = newOffset + static_cast<qint64>(sizeof(rec));
        newLru.push_back(keyHash);
        newIndex.insert(keyHash, PackEntry{
            payloadOff, rec.payloadSize, rec.crc32, rec.format, rec.colorSpaceTag,
            rec.validBits, rec.sourceWidth, rec.sourceHeight, std::prev(newLru.end())
        });
        newOffset = payloadOff + payload.size();
    }
    if (!out.flush()) {
        out.close();
        QFile::remove(tmpPath);
        return;
    }
    out.close();

    packFile_.close();
#ifdef Q_OS_UNIX
    if (posixReadFd_ >= 0) {
        ::close(posixReadFd_);
        posixReadFd_ = -1;
    }
#endif
    QFile::remove(packPath_);
    if (!QFile::rename(tmpPath, packPath_)) {
        QFile::remove(tmpPath);
    }
    packFile_.setFileName(packPath_);
    if (packFile_.open(QIODevice::ReadWrite | QIODevice::Unbuffered)) {
        lruOrder_ = std::move(newLru);
        index_ = std::move(newIndex);
        packSize_ = newOffset;
#ifdef Q_OS_UNIX
        const QByteArray nativePath = QFile::encodeName(packPath_);
        posixReadFd_ = ::open(nativePath.constData(), O_RDONLY | O_CLOEXEC);
#endif
    } else {
        opened_ = false;
        lruOrder_.clear();
        index_.clear();
        packSize_ = 0;
    }
}

} // namespace mvpview
