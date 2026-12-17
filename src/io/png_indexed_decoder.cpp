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
#include <zstd.h>
#include "../../third_party/deflate_stream/stream.h"
#include <QCache>
#include <QThreadPool>
#include <QSemaphore>
#include <vector>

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

// Flatten IDAT chunks without copying the entire file. A short read marks
// the end of the zlib stream. No image is published until IEND and Adler pass.
struct PngInput {
    QFile& file;
    const DecodeRequest& request;
    qint64 remaining = 0;
    quint32 crc = 0;
    bool data = false, started = false, closed = false, ended = false, failed = false;

    size_t read(uchar* dest, size_t count) {
        size_t used = 0;
        while (used < count && !ended && !failed) {
            if (request.isCancelled()) { failed = true; break; }
            if (!remaining) {
                uchar word[4];
                if (started && (file.read(reinterpret_cast<char*>(word), 4) != 4 ||
                                qFromBigEndian<quint32>(word) != crc)) {
                    failed = true;
                    break;
                }
                uchar header[8];
                if (file.read(reinterpret_cast<char*>(header), 8) != 8) { failed = true; break; }
                const auto* tag = header + 4;
                remaining = qFromBigEndian<quint32>(header);
                started = true;
                crc = libdeflate_crc32(0, tag, 4);
                const bool idat = !std::memcmp(tag, "IDAT", 4);
                if (data && !idat) closed = true;
                data = idat;
                if (idat && closed) { failed = true; break; }
                if (!std::memcmp(tag, "IEND", 4)) {
                    ended = closed && !remaining && file.read(reinterpret_cast<char*>(word), 4) == 4 &&
                            qFromBigEndian<quint32>(word) == crc;
                    failed = !ended;
                    break;
                }
                if (!idat && !(tag[0] & 32) && std::memcmp(tag, "IHDR", 4) &&
                    std::memcmp(tag, "PLTE", 4)) { failed = true; break; }
                if (!remaining) continue;
            }
            const auto take = std::min(size_t(remaining), count - used);
            if (file.read(reinterpret_cast<char*>(dest + used), qint64(take)) != qint64(take)) {
                failed = true;
                break;
            }
            crc = libdeflate_crc32(crc, dest + used, take);
            remaining -= qint64(take);
            if (data) used += take;
        }
        return used;
    }
};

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

constexpr int tileWidth = 512;
constexpr int tileHeight = 128;
constexpr int tileArea = tileWidth * tileHeight;

struct Raster final : PngTiles {
    int columns = 0;
    std::vector<QByteArray> blocks;
    mutable QMutex mutex;
    mutable QCache<int, QByteArray> cache{256}; // 16 MiB of hot source pixels

    qsizetype cost() const override {
        qsizetype total = overview.sizeInBytes() + 256 * tileArea;
        for (const auto& block : blocks) total += block.capacity();
        return total;
    }

    QByteArray tile(int id) const {
        {
            QMutexLocker lock(&mutex);
            if (auto* hit = cache.object(id)) return *hit;
        }
        const auto& encoded = blocks[size_t(id)];
        if (encoded.size() == tileArea) return encoded;
        QByteArray raw(tileArea, Qt::Uninitialized);
        if (ZSTD_decompress(raw.data(), tileArea, encoded.constData(), size_t(encoded.size())) != tileArea)
            return {};
        QMutexLocker lock(&mutex);
        cache.insert(id, new QByteArray(raw));
        return raw;
    }

    QColor pixel(QPoint point) const override {
        if (!QRect(QPoint{}, extent).contains(point)) return {};
        const int x = point.x(), y = point.y();
        const auto block = tile((y / tileHeight) * columns + x / tileWidth);
        if (block.isEmpty()) return {};
        return QColor::fromRgba(overview.color(uchar(block[(y % tileHeight) * tileWidth + x % tileWidth])));
    }

    QImage read(QRect region, QSize output) const override {
        if (output.isEmpty() || !QRect(QPoint{}, extent).contains(region)) return {};
        QImage result(output, QImage::Format_Indexed8);
        if (result.isNull()) return {};
        result.setColorTable(overview.colorTable());
        result.setColorSpace(overview.colorSpace());
        const auto sample = [](int i, int length, int n) { return int((2LL*i+1)*length/(2LL*n)); };
        for (int y = 0; y < output.height(); ++y) {
            const int sy = region.top() + sample(y, region.height(), output.height());
            auto* dst = result.scanLine(y);
            for (int x = 0; x < output.width();) {
                const int sx = region.left() + sample(x, region.width(), output.width());
                const auto block = tile((sy / tileHeight) * columns + sx / tileWidth);
                if (block.isEmpty()) return {};
                const auto* row = block.constData() + (sy % tileHeight) * tileWidth;
                if (region.width() == output.width()) {
                    const int n = std::min(tileWidth - sx % tileWidth, output.width() - x);
                    std::memcpy(dst+x, row + sx % tileWidth, size_t(n));
                    x += n;
                } else {
                    int col = sx;
                    do {
                        dst[x++] = uchar(row[col % tileWidth]);
                        if (x == output.width()) break;
                        col = region.left() + sample(x, region.width(), output.width());
                    } while (col / tileWidth == sx / tileWidth);
                }
            }
        }
        return result.convertToFormat(QImage::Format_RGBA8888);
    }

    bool compressBand(const QByteArray& band, int top, const DecodeRequest& request) {
        const int rows = std::min(tileHeight, extent.height() - top);
        std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> ctx(ZSTD_createCCtx(), ZSTD_freeCCtx);
        if (!ctx) return false;
        QByteArray scratch(tileArea, 0), compressed(tileArea, Qt::Uninitialized);
        for (int col = 0; col < columns; ++col) {
            if (request.isCancelled()) return false;
            const int x = col * tileWidth;
            const int width = std::min(tileWidth, extent.width() - x);
            if (width < tileWidth) scratch.fill(0);
            for (int y = 0; y < rows; ++y)
                std::memcpy(scratch.data() + y * tileWidth,
                            band.constData() + y * extent.width() + x, size_t(width));
            const size_t n = ZSTD_compressCCtx(ctx.get(), compressed.data(), tileArea,
                                              scratch.constData(), tileArea, 1);
            blocks[size_t(top / tileHeight * columns + col)] =
                n >= tileArea ? QByteArray(scratch.constData(), tileArea) :
                                QByteArray(compressed.constData(), qsizetype(n));
        }
        return true;
    }
};

// One sequential PNG filter chain, with independent compression workers.
// At most four completed bands and two inflate buffers can wait for a worker.
struct Pipeline {
    PngInput input;
    Raster& raster;
    std::atomic_bool failed{false};
    quint32 adler = 1;
    int y = 0, oy = 0, used = 0;
    QByteArray row, previous, band;
    QSemaphore bandSlots{4}, chunkSlots{2};
    QThreadPool compression, filters, reader;
    // Two slots overlap file I/O and CRC verification with the serial Huffman decoder.
    QByteArray chunks[2];
    // The consumer is ordered. With at most two outstanding chunks the third
    // window is always available to the decoder without copying its output.
    QByteArray windows[3];
    int writing = 0;
    QSemaphore freeSlots{2}, ready;
    std::atomic_bool stopping{false};
    int chunkIndex = 0;
    qsizetype offset = 0;

    void prefetch() {
        reader.start([this] {
            for (int i = 0; ; i ^= 1) {
                freeSlots.acquire();
                if (stopping) return;
                auto& chunk = chunks[i];
                try {
                    chunk.resize(2 * MiB);
                    chunk.resize(qsizetype(input.read(reinterpret_cast<uchar*>(chunk.data()), size_t(chunk.size()))));
                } catch (...) {
                    failed = true;
                    chunk.clear();
                }
                const bool last = chunk.size() < 2 * MiB;
                ready.release();
                if (last) return;
            }
        });
    }

    Pipeline(QFile& file, const DecodeRequest& request, Raster& target)
        : input{file, request}, raster(target), row(target.extent.width()+1, Qt::Uninitialized) {
        for (auto& window : windows) window.resize(LUMEN_INFLATE_WINDOW);
        filters.setMaxThreadCount(1);
        compression.setMaxThreadCount(4);
    }

    bool consume(const char* bytes, int n) {
        const int width = raster.extent.width(), height = raster.extent.height();
        auto& overview = raster.overview;
        adler = libdeflate_adler32(adler, bytes, size_t(n));
        while (n > 0) {
            if (y >= height || failed || input.request.isCancelled()) return false;
            const int take = std::min(n, width + 1 - used);
            const bool whole = take == width + 1;
            const auto* src = whole ? bytes : row.constData();
            if (!whole) std::memcpy(row.data() + used, bytes, size_t(take));
            used += take;
            bytes += take;
            n -= take;
            if (used < width + 1) continue;
            used = 0;
            if (y % tileHeight == 0) band.resize(qsizetype(width) * tileHeight);
            auto* dst = reinterpret_cast<uchar*>(band.data()) + (y % tileHeight) * width;
            const auto* above = y % tileHeight ? dst - width :
                y ? reinterpret_cast<const uchar*>(previous.constData()) : nullptr;
            std::memcpy(dst, src+1, size_t(width));
            if (!undoFilter(dst, above, width, uchar(src[0]))) return false;
            if (oy < overview.height() && y == (2LL*oy+1)*height/(2LL*overview.height())) {
                auto* out = overview.scanLine(oy++);
                for (int x = 0; x < overview.width(); ++x)
                    out[x] = dst[(2LL*x+1)*width/(2LL*overview.width())];
            }
            ++y;
            if (y == height || y % tileHeight == 0) {
                previous = QByteArray(reinterpret_cast<char*>(dst), width);
                bandSlots.acquire();
                compression.start([this, data = std::move(band), top = (y-1)/tileHeight*tileHeight] {
                    const auto release = qScopeGuard([this] { bandSlots.release(); });
                    try {
                        if (!raster.compressBand(data, top, input.request)) failed = true;
                    } catch (...) { failed = true; }
                });
            }
        }
        return true;
    }

    static size_t read(void* context, uchar* dest, size_t count) {
        auto& self = *static_cast<Pipeline*>(context);
        size_t used = 0;
        while (used < count) {
            if (!self.offset) self.ready.acquire();
            const auto& chunk = self.chunks[self.chunkIndex];
            const size_t n = std::min(count-used, size_t(chunk.size()-self.offset));
            std::memcpy(dest+used, chunk.constData()+self.offset, n);
            used += n;
            self.offset += qsizetype(n);
            if (self.offset == chunk.size()) {
                if (chunk.size() < 2 * MiB) break;
                self.chunkIndex ^= 1;
                self.offset = 0;
                self.freeSlots.release();
            }
        }
        return used;
    }

    static uchar* write(void* context, size_t size) {
        auto& self = *static_cast<Pipeline*>(context);
        if (self.failed || self.input.request.isCancelled()) return 0;
        try {
            self.chunkSlots.acquire();
            const auto* data = self.windows[self.writing].constData();
            self.filters.start([&self, data, size] {
                const auto release = qScopeGuard([&self] { self.chunkSlots.release(); });
                try {
                    if (!self.consume(data, int(size))) self.failed = true;
                } catch (...) { self.failed = true; }
            });
            self.writing = (self.writing + 1) % 3;
            return reinterpret_cast<uchar*>(self.windows[self.writing].data());
        } catch (...) { return nullptr; }
    }
};

bool inflateImage(Raster& raster, QFile& file, QSize size, const DecodeRequest& request) {
    if (!file.seek(8)) return false;
    raster.extent = size;
    raster.columns = (size.width() + tileWidth - 1) / tileWidth;
    raster.blocks.resize(size_t(raster.columns) * ((size.height()+tileHeight-1)/tileHeight));
    Pipeline pipeline(file, request, raster);
    uchar header[2];
    if (pipeline.input.read(header, 2) != 2 || (header[0] & 15) != 8 || header[0] > 120 ||
        header[1] & 32 || qFromBigEndian<quint16>(header) % 31) return false;
    lumen_stream stream{&pipeline, Pipeline::read, Pipeline::write,
                        reinterpret_cast<uchar*>(pipeline.windows[0].data()), {}};
    pipeline.prefetch();
    const bool ok = lumen_inflate(&stream);
    pipeline.stopping = true;
    pipeline.freeSlots.release();
    pipeline.reader.waitForDone();
    pipeline.filters.waitForDone();
    pipeline.compression.waitForDone();
    return ok && pipeline.input.ended && !pipeline.input.failed && !pipeline.failed &&
           pipeline.y == size.height() && pipeline.used == 0 &&
           pipeline.adler == qFromBigEndian<quint32>(stream.trailing);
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
                                  QSize source, QSize output, QImage& overview, PngRaster& pixels) {
    const qint64 bytes = ((qint64(source.width()) + 4) & ~3LL) * source.height();
    if (bytes > maxRaster || overview.isNull() || source.width() > 131072 ||
        source.width() < 256 || source.height() < 128) return IndexedPngResult::Unavailable;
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
            availableMemory() < bytes + 512 * MiB)
            return IndexedPngResult::Unavailable;
        const auto previewBytes = output == source ? 0 : estimatedPixelBytes(output, 24);
        if (!request.prepareAllocation(addedAllocationBytes(previewBytes,
                bytes + 2 * overview.sizeInBytes() + 128 * MiB)))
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
            if (availableMemory() < bytes + 512 * MiB)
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
    pixels.tiles = std::move(raster);
    return IndexedPngResult::Ready;
}
} // namespace mvpview
