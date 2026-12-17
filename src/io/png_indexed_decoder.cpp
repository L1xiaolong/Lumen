#include "io/png_indexed_decoder.h"
#include "io/image_decoder.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QScopeGuard>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QtEndian>
#include <libdeflate.h>
#include <png.h>

#include <algorithm>
#include <cstring>
#include <memory>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#endif

namespace mvpview {
namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 maxRaster = 2048 * MiB;
constexpr qint64 maxInput = 1024 * MiB;

qint64 availableMemory() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) return qint64(std::min(m.ullAvailPhys, m.ullAvailPageFile));
#elif defined(Q_OS_LINUX)
    const auto pages = sysconf(_SC_AVPHYS_PAGES);
    const auto size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && size > 0) return qint64(pages) * size;
#elif defined(Q_OS_MACOS)
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64,
                          reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS)
        return (qint64(stats.free_count) + stats.inactive_count) * vm_page_size;
#endif
    return 0;
}

// One deflate stream spans all consecutive IDAT chunks. Verify the container CRCs
// here and the stream's Adler-32 in libdeflate before publishing any image.
bool readStream(QFile& file, const DecodeRequest& request, QByteArray& compressed) {
    if (!file.seek(8)) return false;
    bool ended = false;
    const auto size = file.size();
    if (size <= 0 || size > maxInput) return false;
    compressed.resize(size);
    qsizetype used = 0;
    while (!request.isCancelled()) {
        uchar header[8], crc[4];
        if (file.read(reinterpret_cast<char*>(header), 8) != 8) return false;
        const qint64 length = qFromBigEndian<quint32>(header);
        const auto* tag = header + 4;
        if (length > size - file.pos() - 4) return false;
        const bool data = std::memcmp(tag, "IDAT", 4) == 0;
        if (!data && used) ended = true;
        if (data && ended) return false;
        if (!data && !(tag[0] & 32) && std::memcmp(tag, "IHDR", 4) &&
            std::memcmp(tag, "PLTE", 4) && std::memcmp(tag, "IEND", 4)) return false;
        auto* dest = compressed.data() + used;
        if (file.read(dest, length) != length || file.read(reinterpret_cast<char*>(crc), 4) != 4)
            return false;
        const auto hash = libdeflate_crc32(libdeflate_crc32(0, tag, 4), dest, size_t(length));
        if (hash != qFromBigEndian<quint32>(crc)) return false;
        if (data) used += length;
        if (std::memcmp(tag, "IEND", 4) == 0) {
            compressed.resize(used);
            return used > 0 && length == 0;
        }
    }
    return false;
}

// Palette PNGs have one byte per pixel. Sub is a prefix sum modulo 256.
void undoSub(uchar* row, int width) {
    int x = 0;
    uchar carry = 0;
#if defined(__SSE2__)
    __m128i previous = _mm_setzero_si128();
    for (; x + 16 <= width; x += 16) {
        auto v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 1));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 2));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 4));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 8));
        v = _mm_add_epi8(v, previous);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(row + x), v);
        const auto last = _mm_unpackhi_epi8(v, v);
        previous = _mm_shuffle_epi32(_mm_shufflehi_epi16(last, 0xff), 0xff);
    }
    if (x) carry = row[x - 1];
#endif
    for (; x < width; ++x) row[x] = carry = uchar(carry + row[x]);
}

bool undoFilter(uchar* row, const uchar* above, int width, int filter) {
    if (filter == PNG_FILTER_VALUE_NONE) return true;
    if (filter == PNG_FILTER_VALUE_SUB) {
        undoSub(row, width);
    } else if (filter == PNG_FILTER_VALUE_UP) {
        if (above) for (int x = 0; x < width; ++x) row[x] += above[x];
    } else if (filter == PNG_FILTER_VALUE_AVG || filter == PNG_FILTER_VALUE_PAETH) {
        for (int x = 0; x < width; ++x) {
            const int a = x ? row[x - 1] : 0;
            const int b = above ? above[x] : 0;
            const int c = above && x ? above[x - 1] : 0;
            const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2*c);
            const int prediction = filter == PNG_FILTER_VALUE_AVG ? (a + b) / 2 :
                (pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
            row[x] = uchar(row[x] + prediction);
        }
    } else return false;
    return true;
}

struct Raster {
    QByteArray bytes;
    QImage overview;
};

bool inflateImage(Raster& raster, QFile& file, QSize size, const DecodeRequest& request) {
    const qsizetype rowBytes = size.width() + 1;
    const qsizetype stride = (size.width() + 3) & ~3;
    const qsizetype packed = rowBytes * size.height();
    raster.bytes.resize(std::max(rowBytes, stride) * size.height());
    auto* base = reinterpret_cast<uchar*>(raster.bytes.data());
    // Allow for 4-byte QImage alignment without a second raster allocation.
    auto* filtered = base + (raster.bytes.size() - packed);
    {
        QByteArray stream;
        if (!readStream(file, request, stream) || request.isCancelled()) return false;
        std::unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)> decoder(
            libdeflate_alloc_decompressor(), libdeflate_free_decompressor);
        size_t consumed = 0;
        if (!decoder || libdeflate_zlib_decompress_ex(decoder.get(), stream.constData(), stream.size(),
                filtered, packed, &consumed, nullptr) != LIBDEFLATE_SUCCESS ||
                consumed != size_t(stream.size())) return false;
    }
    auto& overview = raster.overview;
    int oy = 0;
    for (int y = 0; y < size.height(); ++y) {
        if (request.isCancelled()) return false;
        auto* row = base + y * stride;
        const auto* source = filtered + y * rowBytes;
        const int filter = source[0];
        std::memmove(row, source + 1, size_t(size.width()));
        if (!undoFilter(row, y ? row - stride : nullptr, size.width(), filter)) return false;
        if (oy < overview.height() && y == (2LL * oy + 1) * size.height() / (2LL * overview.height())) {
            auto* out = overview.scanLine(oy++);
            for (int x = 0; x < overview.width(); ++x)
                out[x] = row[(2LL * x + 1) * size.width() / (2LL * overview.width())];
        }
    }
    return true;
}

bool readOverview(const QString& path, QImage& overview) {
    QFile file(path);
    uchar crc[4];
    const auto bytes = overview.sizeInBytes();
    return !path.isEmpty() && file.open(QIODevice::ReadOnly) && file.size() == bytes + 4 &&
           file.read(reinterpret_cast<char*>(crc), 4) == 4 &&
           file.read(reinterpret_cast<char*>(overview.bits()), bytes) == bytes &&
           qFromBigEndian<quint32>(crc) == libdeflate_crc32(0, overview.constBits(), bytes);
}

void storeOverview(const QString& path, const QImage& overview) {
    if (path.isEmpty()) return;
    const QDir directory = QFileInfo(path).dir();
    if (!directory.mkpath(".")) return;
    QSaveFile output(path);
    const auto bytes = overview.sizeInBytes();
    uchar crc[4];
    qToBigEndian<quint32>(libdeflate_crc32(0, overview.constBits(), bytes), crc);
    if (!output.open(QIODevice::WriteOnly) || output.write(reinterpret_cast<char*>(crc), 4) != 4 ||
        output.write(reinterpret_cast<const char*>(overview.constBits()), bytes) != bytes ||
        !output.commit()) return;
    qint64 used = 0;
    for (const auto& file : directory.entryInfoList({"*.idx8"}, QDir::Files, QDir::Time)) {
        used += file.size();
        if (used > 256 * MiB) QFile::remove(file.absoluteFilePath());
    }
}

// Weak entries let the gallery, fullscreen and comparison views share a raster.
// A thumbnail arriving first can hand it off to the pending preview for a few seconds.
struct ActiveRasters {
    QMutex mutex;
    QHash<QString, std::weak_ptr<Raster>> entries;
    std::shared_ptr<Raster> handoff;
};

ActiveRasters& activeRasters() {
    static ActiveRasters rasters;
    return rasters;
}

void offerHandoff(ActiveRasters& active, const std::shared_ptr<Raster>& raster) {
    if (!QCoreApplication::instance()) return;
    active.handoff = raster;
    QTimer::singleShot(5000, QCoreApplication::instance(), [weak = std::weak_ptr<Raster>(raster)] {
        auto& pool = activeRasters();
        QMutexLocker lock(&pool.mutex);
        if (pool.handoff == weak.lock()) pool.handoff.reset();
    });
}
} // namespace

IndexedPngResult decodeIndexedPng(const DecodeRequest& request, QFile& file, const QString& key,
                                  QSize source, QSize output, QImage& overview, QImage& pixels) {
    const qint64 bytes = ((qint64(source.width()) + 4) & ~3LL) * source.height();
    if (bytes > maxRaster || overview.isNull()) return IndexedPngResult::Unavailable;
    const bool preview = source != overview.size() && output != source && output.width() <= overview.width() &&
                         output.height() <= overview.height() && overview.width() > 1 && overview.height() > 1;
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString path = root.isEmpty() ? QString{} : root + "/png-overviews-v1/" + key + ".idx8";
    auto& pool = activeRasters();
    std::shared_ptr<Raster> raster;
    {
        QMutexLocker lock(&pool.mutex);
        raster = pool.entries.value(key).lock();
    }
    if (!raster && preview && readOverview(path, overview)) return IndexedPngResult::Ready;
    if (!raster) {
        // Reserve before taking the decode mutex. Another worker may already hold
        // the decode budget while waiting to join this file's decode.
        const QFileInfo before(request.path);
        const auto inputBytes = before.size();
        if (inputBytes <= 0 || inputBytes > maxInput ||
            availableMemory() < 2 * (bytes + inputBytes) + 512 * MiB)
            return IndexedPngResult::Unavailable;
        const auto previewBytes = output == source ? 0 : estimatedPixelBytes(output, 24);
        if (!request.prepareAllocation(addedAllocationBytes(previewBytes,
                bytes + inputBytes + 2 * overview.sizeInBytes() + 16 * MiB)))
            return IndexedPngResult::Failed;

        // Only one working set may contain a full compressed stream at once.
        static QMutex decodeMutex;
        while (!decodeMutex.tryLock(50))
            if (request.isCancelled()) return IndexedPngResult::Failed;
        const auto unlock = qScopeGuard([] { decodeMutex.unlock(); });
        if (request.isCancelled()) return IndexedPngResult::Failed;
        {
            QMutexLocker lock(&pool.mutex);
            raster = pool.entries.value(key).lock();
            if (!raster) {
                pool.handoff.reset();
                pool.entries.removeIf([](QHash<QString, std::weak_ptr<Raster>>::iterator it) { return it.value().expired(); });
                if (pool.entries.size() >= 2) return IndexedPngResult::Unavailable;
            }
        }
        if (!raster) {
            if (availableMemory() < 2 * (bytes + inputBytes) + 512 * MiB)
                return IndexedPngResult::Unavailable;
            raster = std::make_shared<Raster>();
            raster->overview = overview;
            if (file.size() != inputBytes ||
                !inflateImage(*raster, file, source, request) || request.isCancelled() ||
                pngCacheKey(QFileInfo(request.path)) != key) return IndexedPngResult::Failed;
            if (!readOverview(path, overview)) storeOverview(path, raster->overview);
            // The v1 cache held an uncompressed duplicate of the source. Only
            // retire the matching entry once the native decode has succeeded.
            if (!root.isEmpty()) QFile::remove(root + "/png-rasters-v1/" + key + ".pixels");
            QMutexLocker lock(&pool.mutex);
            pool.entries.insert(key, raster);
            if (request.purpose == DecodePurpose::Thumbnail) offerHandoff(pool, raster);
        }
    }
    overview = raster->overview;
    auto handle = std::make_unique<std::shared_ptr<Raster>>(raster);
    pixels = QImage(reinterpret_cast<const uchar*>(raster->bytes.constData()), source.width(),
                    source.height(), (source.width() + 3) & ~3, QImage::Format_Indexed8,
                    [](void* p) { delete static_cast<std::shared_ptr<Raster>*>(p); }, handle.get());
    if (pixels.isNull()) return IndexedPngResult::Failed;
    handle.release();
    pixels.setColorTable(overview.colorTable());
    pixels.setColorSpace(overview.colorSpace());
    return IndexedPngResult::Ready;
}
} // namespace mvpview
