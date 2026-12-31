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

#ifdef LUMEN_FAST_INDEXED_PNG
#include <libdeflate.h>
#else
#include <zlib.h>
#endif
#ifdef MVPVIEW_JPEG_STRIPES
#include <turbojpeg.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <sys/file.h>
#include <cerrno>
#endif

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

// Lock a stable sibling, not the pack inode that QSaveFile replaces. The OS
// releases the lock after a crash. A generation change invalidates old handles.
class PackLock {
public:
    explicit PackLock(QFile& file) : file_(file) {
        if (!file.isOpen() && !file.open(QIODevice::ReadWrite | QIODevice::Unbuffered)) return;
#ifdef Q_OS_WIN
        handle_ = reinterpret_cast<HANDLE>(_get_osfhandle(file.handle()));
        acquired = LockFileEx(handle_, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &range_) != 0;
#else
        do { acquired = ::flock(file.handle(), LOCK_EX) == 0; } while (!acquired && errno == EINTR);
#endif
    }
    ~PackLock() {
        if (!acquired) return;
#ifdef Q_OS_WIN
        UnlockFileEx(handle_, 0, 1, 0, &range_);
#else
        ::flock(file_.handle(), LOCK_UN);
#endif
    }
    Q_DISABLE_COPY(PackLock)
    bool acquired = false;
private:
    QFile& file_;
#ifdef Q_OS_WIN
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    OVERLAPPED range_{};
#endif
};

bool openPack(QFile& file, const QString& path) {
    constexpr auto mode = QIODevice::ReadWrite | QIODevice::Unbuffered;
#ifdef Q_OS_WIN
    // A peer may still be reading the old generation during an atomic swap.
    // QFile's default sharing mode would prevent the replacement on Windows.
    const auto native = QDir::toNativeSeparators(path);
    HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_BINARY | _O_RDWR);
    if (fd < 0) {
        CloseHandle(handle);
        return false;
    }
    if (file.open(fd, mode, QFileDevice::AutoCloseHandle)) return true;
    _close(fd);
    return false;
#else
    file.setFileName(path);
    return file.open(mode);
#endif
}

#ifdef Q_OS_WIN
bool publishPack(const QString& staging, const QString& path) {
    // MoveFileEx rejects an open destination even with FILE_SHARE_DELETE.
    // Windows 10+ supports replacing its name while existing readers finish.
    const auto source = QDir::toNativeSeparators(staging).toStdWString();
    const auto target = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    HANDLE handle = CreateFileW(source.c_str(), DELETE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const auto length = static_cast<DWORD>(target.size() * sizeof(wchar_t));
    QByteArray storage(sizeof(FILE_RENAME_INFO) + length, 0);
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
#if defined(FILE_RENAME_FLAG_POSIX_SEMANTICS) && NTDDI_VERSION >= 0x0A000002
    constexpr auto renameEx = FileRenameInfoEx;
    rename->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
#else
    // Older SDK targets hide FileRenameInfoEx and the Flags union.
    constexpr auto renameEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
    const DWORD flags = 0x1 | 0x2;
    std::memcpy(storage.data(), &flags, sizeof(flags));
#endif
    rename->FileNameLength = length;
    std::memcpy(rename->FileName, target.c_str(), length);
    const bool replaced = SetFileInformationByHandle(handle, renameEx, rename,
                                                      static_cast<DWORD>(storage.size()));
    CloseHandle(handle);
    return replaced || MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
}
#endif

quint32 computeRecordCrc(const quint8 keyHash[16], const QByteArray& payload) {
#ifdef LUMEN_FAST_INDEXED_PNG
    const auto crc = libdeflate_crc32(0, keyHash, 16);
    return libdeflate_crc32(crc, payload.constData(), static_cast<std::size_t>(payload.size()));
#else
    const auto crc = crc32(0, keyHash, 16);
    return static_cast<quint32>(crc32(crc, reinterpret_cast<const Bytef*>(payload.constData()),
                                     static_cast<uInt>(payload.size())));
#endif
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

#ifdef MVPVIEW_JPEG_STRIPES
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

#else
bool encodeJpegFast(const QImage&, QByteArray&) { return false; }
QImage decodeJpegFast(const QByteArray&) { return {}; }
#endif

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
        rootDirectory_ = DiskCacheManager::directory(DiskCacheManager::Category::Thumbnails);
    }
    if (rootDirectory_.isEmpty()) return;
    packPath_ = rootDirectory_ + QStringLiteral("/thumbnails.pack");
    guardFile_.setFileName(packPath_ + QStringLiteral(".guard"));
    maintenancePool_.setMaxThreadCount(1);
    maintenancePool_.setExpiryTimeout(10'000);
}

ThumbnailDiskCache::~ThumbnailDiskCache() {
    maintenancePool_.clear();
    maintenancePool_.waitForDone();
    const QWriteLocker lock(&lock_);
    closePackLocked();
}

void ThumbnailDiskCache::closePackLocked() const {
    opened_ = false;
    packSize_ = 0;
    index_.clear();
    lruOrder_.clear();
    packFile_.close();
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
    if (rootDirectory_.isEmpty() || !QDir().mkpath(rootDirectory_)) return false;
    PackLock guard(guardFile_);
    return guard.acquired && refreshPackLocked();
}

bool ThumbnailDiskCache::refreshPackLocked() const {
    // Caller owns the instance write lock and the cross-process pack lock.
    quint64 epoch = 0;
    if (guardFile_.size() != 0 && (!guardFile_.seek(0) ||
        guardFile_.read(reinterpret_cast<char*>(&epoch), sizeof(epoch)) != sizeof(epoch))) return false;
    if (opened_ && epoch != generation_) closePackLocked();
    if (opened_) {
        if (packFile_.size() == packSize_) return true;
        if (packFile_.size() > packSize_) return loadIndexFromPackLocked();
        closePackLocked();
    }
    if (!openPack(packFile_, packPath_)) return false;
    const auto rollback = qScopeGuard([this] { if (!opened_) closePackLocked(); });
    PackFileHeader hdr{};
    bool validHeader = false;
    if (packFile_.size() >= qint64(sizeof(hdr))) {
        if (packFile_.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
            hdr.magic == kPackMagic && hdr.version == kPackVersion) {
            validHeader = true;
        }
    }
    if (!validHeader) {
        hdr = {kPackMagic, kPackVersion, 0};
        if (!packFile_.resize(0) || !packFile_.seek(0) ||
            packFile_.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr)) != sizeof(hdr) ||
            !packFile_.flush()) return false;
    }
    generation_ = epoch;
    packSize_ = sizeof(hdr);
    if (!loadIndexFromPackLocked()) return false;
#ifdef Q_OS_UNIX
    posixReadFd_ = ::dup(packFile_.handle());
#endif
    opened_ = true;
    return true;
}

bool ThumbnailDiskCache::loadIndexFromPackLocked() const {
    const qint64 fileSize = packFile_.size();
    qint64 offset = packSize_;
    while (offset + static_cast<qint64>(sizeof(PackRecordHeader)) <= fileSize) {
        if (!packFile_.seek(offset)) return false;
        PackRecordHeader rec{};
        if (packFile_.read(reinterpret_cast<char*>(&rec), sizeof(rec)) != sizeof(rec)) return false;
        if (rec.magic != kRecordMagic || rec.payloadSize == 0 || rec.payloadSize > kMaxPayloadBytes) {
            // Stop at a partial tail record left by a crashed process and truncate cleanly.
            break;
        }
        const qint64 payloadOffset = offset + static_cast<qint64>(sizeof(PackRecordHeader));
        const qint64 nextOffset = payloadOffset + static_cast<qint64>(rec.payloadSize);
        if (nextOffset > fileSize) {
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
    if (offset < fileSize && !packFile_.resize(offset)) return false;
    packSize_ = offset;
    return true;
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
            if (n < 0) {
                if (errno == EINTR) continue;
                return {};
            }
            if (n == 0) return {};
            total += n;
        }
        return data;
    }
#endif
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
        QReadLocker lock(&lock_);
        if (!index_.contains(digest)) {
            lock.unlock();
            {
                const QWriteLocker writeLock(&lock_);
                if (!missRefreshClock_.isValid()) missRefreshClock_.start();
                const qint64 now = missRefreshClock_.elapsed();
                if (!opened_ || now - lastMissRefreshMs_ >= 1000) {
                    PackLock guard(guardFile_);
                    if (guard.acquired) {
                        lastMissRefreshMs_ = now;
                        if (!refreshPackLocked()) return {};
                    }
                }
            }
            lock.relock();
        }
        const auto found = index_.constFind(digest);
        if (found == index_.cend()) return {};
        entry = *found;
        QMutexLocker reader(&readerMutex_);
        lruOrder_.splice(lruOrder_.end(), lruOrder_, entry.lruIt);
#ifdef Q_OS_UNIX
        if (posixReadFd_ >= 0) reader.unlock();
#endif
        payload = readPayload(entry.payloadOffset, entry.payloadSize);
    }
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
    bool checkQuota = false;
    {
        const QWriteLocker wlock(&lock_);
        PackLock guard(guardFile_);
        if (!guard.acquired || !refreshPackLocked()) return false;
        if (index_.contains(digest)) return true;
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
        if (packSize_ >= nextQuotaCheck_) {
            checkQuota = true;
            nextQuotaCheck_ = packSize_ + DiskCacheManager::kMiB;
        }
        triggerCompact = packSize_ > DiskCacheManager::budgetFor(DiskCacheManager::Category::Thumbnails);
    }

    if (checkQuota && rootDirectory_ == DiskCacheManager::directory(DiskCacheManager::Category::Thumbnails))
        DiskCacheManager::enforceGlobalQuota({}, DiskCacheManager::kMiB);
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
    PackLock guard(guardFile_);
    if (!guard.acquired || !refreshPackLocked() || packSize_ <= maxPackBytes) return;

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

#ifdef Q_OS_WIN
    const auto staging = packPath_ + QStringLiteral(".compact");
    QSaveFile out(staging);
#else
    QSaveFile out(packPath_);
#endif
    if (!out.open(QIODevice::WriteOnly)) return;
    const PackFileHeader hdr{kPackMagic, kPackVersion, 0};
    if (out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr)) != sizeof(hdr)) return;
    for (const QByteArray& keyHash : keepKeys) {
        const auto found = index_.constFind(keyHash);
        if (found == index_.cend()) continue;
        const PackEntry& oldEntry = *found;
        if (!packFile_.seek(oldEntry.payloadOffset)) return;
        const QByteArray payload = packFile_.read(oldEntry.payloadSize);
        if (payload.size() != static_cast<qsizetype>(oldEntry.payloadSize)) return;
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
            out.write(payload) != payload.size()) return;
    }

    // Invalidate peer handles before publishing. A failed commit leaves the
    // original pack intact and every instance rebuilds from the actual file.
    const quint64 next = generation_ + 1;
    if (!guardFile_.seek(0) ||
        guardFile_.write(reinterpret_cast<const char*>(&next), sizeof(next)) != sizeof(next) ||
        !guardFile_.flush()) return;
    closePackLocked();
    nextQuotaCheck_ = 0;
    if (!out.commit()) return;
#ifdef Q_OS_WIN
    if (!publishPack(staging, packPath_)) {
        QFile::remove(staging);
        return;
    }
#endif
    refreshPackLocked();
}

} // namespace mvpview
