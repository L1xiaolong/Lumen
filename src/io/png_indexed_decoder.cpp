#include "io/png_indexed_decoder.h"
#include "io/png_parallel_preview_p.h"
#include "io/disk_cache_manager.h"
#include "io/image_decoder.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLockFile>
#include <QScopeGuard>
#include <QMutex>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QtEndian>
#include <libdeflate.h>
#include "png.h"
#include <zstd.h>
#include "../../third_party/deflate_stream/stream.h"
#include <QCache>
#include <QThreadPool>
#include <QSemaphore>
#include <vector>

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/sysctl.h>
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
    QFile meminfo(QStringLiteral("/proc/meminfo"));
    if (meminfo.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!meminfo.atEnd()) {
            const QByteArray line = meminfo.readLine();
            if (line.startsWith("MemAvailable:")) {
                const QList<QByteArray> parts = line.mid(13).simplified().split(' ');
                bool ok = false;
                const qint64 kib = parts.isEmpty() ? 0 : parts.constFirst().toLongLong(&ok);
                if (ok && kib > 0) return kib * 1024;
                break;
            }
        }
    }
    const auto pages = sysconf(_SC_AVPHYS_PAGES);
    const auto size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && size > 0) return qint64(pages) * size;
#elif defined(Q_OS_MACOS)
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64,
                          reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS) {
        const qint64 pageSize = static_cast<qint64>(vm_page_size);
        qint64 available = (qint64(stats.free_count) + qint64(stats.inactive_count) +
                            qint64(stats.purgeable_count)) * pageSize;
        uint64_t totalMem = 0;
        size_t totalMemSize = sizeof(totalMem);
        if (sysctlbyname("hw.memsize", &totalMem, &totalMemSize, nullptr, 0) == 0 && totalMem > 0) {
            const qint64 nonReclaimable =
                (qint64(stats.wire_count) + qint64(stats.compressor_page_count) +
                 qint64(stats.internal_page_count) - qint64(stats.purgeable_count)) * pageSize;
            const qint64 reclaimable =
                static_cast<qint64>(totalMem) - std::max<qint64>(0, nonReclaimable);
            available = std::min<qint64>(static_cast<qint64>(totalMem),
                                         std::max(available, reclaimable));
        }
        return std::max<qint64>(0, available);
    }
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
#elif defined(__ARM_NEON) || defined(__aarch64__)
    const uint8x16_t zero = vdupq_n_u8(0);
    uint8x16_t previous = zero;
    for (; x + 16 <= width; x += 16) {
        uint8x16_t v = vld1q_u8(row + x);
        v = vaddq_u8(v, vextq_u8(zero, v, 15));
        v = vaddq_u8(v, vextq_u8(zero, v, 14));
        v = vaddq_u8(v, vextq_u8(zero, v, 12));
        v = vaddq_u8(v, vextq_u8(zero, v, 8));
        v = vaddq_u8(v, previous);
        vst1q_u8(row + x, v);
        previous = vdupq_laneq_u8(v, 15);
    }
    if (x) carry = row[x - 1];
#endif
    for (; x < width; ++x) row[x] = carry = uchar(carry + row[x]);
}

// Each RGB channel has an independent prefix sum. Shift the last pixel into
// the low bytes before calculating the sums for the next vector.
template<int channels>
void undoColorSub(uchar* row, int width) {
    int x = 0;
#if defined(__SSE2__)
    auto carry = _mm_setzero_si128();
    for (; x + 16 <= width; x += 16) {
        auto v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x));
        v = _mm_add_epi8(v, carry);
        v = _mm_add_epi8(v, _mm_slli_si128(v, channels));
        v = _mm_add_epi8(v, _mm_slli_si128(v, 2 * channels));
        if constexpr (channels == 3) v = _mm_add_epi8(v, _mm_slli_si128(v, 12));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(row + x), v);
        carry = _mm_srli_si128(v, 16 - channels);
    }
#elif defined(__ARM_NEON) || defined(__aarch64__)
    const uint8x16_t zero = vdupq_n_u8(0);
    uint8x16_t carry = zero;
    for (; x + 16 <= width; x += 16) {
        uint8x16_t v = vld1q_u8(row + x);
        v = vaddq_u8(v, carry);
        v = vaddq_u8(v, vextq_u8(zero, v, 16 - channels));
        v = vaddq_u8(v, vextq_u8(zero, v, 16 - 2 * channels));
        if constexpr (channels == 3) v = vaddq_u8(v, vextq_u8(zero, v, 4));
        vst1q_u8(row + x, v);
        carry = vextq_u8(v, zero, 16 - channels);
    }
#endif
    for (x = std::max(x, channels); x < width; ++x) row[x] += row[x - channels];
}

void undoUp(uchar* row, const uchar* above, int width) {
    if (!above) return;
    int x = 0;
#if defined(__SSE2__)
    for (; x + 16 <= width; x += 16) {
        const __m128i r = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x));
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(above + x));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(row + x), _mm_add_epi8(r, a));
    }
#elif defined(__ARM_NEON) || defined(__aarch64__)
    for (; x + 64 <= width; x += 64) {
        vst1q_u8(row + x,      vaddq_u8(vld1q_u8(row + x),      vld1q_u8(above + x)));
        vst1q_u8(row + x + 16, vaddq_u8(vld1q_u8(row + x + 16), vld1q_u8(above + x + 16)));
        vst1q_u8(row + x + 32, vaddq_u8(vld1q_u8(row + x + 32), vld1q_u8(above + x + 32)));
        vst1q_u8(row + x + 48, vaddq_u8(vld1q_u8(row + x + 48), vld1q_u8(above + x + 48)));
    }
    for (; x + 16 <= width; x += 16) {
        vst1q_u8(row + x, vaddq_u8(vld1q_u8(row + x), vld1q_u8(above + x)));
    }
#endif
    for (; x < width; ++x) row[x] = uchar(row[x] + above[x]);
}

#if defined(__ARM_NEON) || defined(__aarch64__)
template<int channels>
void undoAvgNeon(uchar* row, const uchar* above, int width) {
    int x = 0;
    uint8x8_t a = vdup_n_u8(0);
    if (above) {
        for (; x + 4 <= width; x += channels) {
            uint32_t rawWord = 0;
            uint32_t aboveWord = 0;
            std::memcpy(&rawWord, row + x, 4);
            std::memcpy(&aboveWord, above + x, 4);
            const uint8x8_t r = vreinterpret_u8_u32(vdup_n_u32(rawWord));
            const uint8x8_t b = vreinterpret_u8_u32(vdup_n_u32(aboveWord));
            a = vadd_u8(r, vhadd_u8(a, b));
            const uint32_t out = vget_lane_u32(vreinterpret_u32_u8(a), 0);
            if constexpr (channels == 4) {
                std::memcpy(row + x, &out, 4);
            } else {
                std::memcpy(row + x, &out, 3);
            }
        }
    } else {
        const uint8x8_t zero = vdup_n_u8(0);
        for (; x + 4 <= width; x += channels) {
            uint32_t rawWord = 0;
            std::memcpy(&rawWord, row + x, 4);
            const uint8x8_t r = vreinterpret_u8_u32(vdup_n_u32(rawWord));
            a = vadd_u8(r, vhadd_u8(a, zero));
            const uint32_t out = vget_lane_u32(vreinterpret_u32_u8(a), 0);
            if constexpr (channels == 4) {
                std::memcpy(row + x, &out, 4);
            } else {
                std::memcpy(row + x, &out, 3);
            }
        }
    }
    for (; x < width; ++x) {
        const int av = x >= channels ? row[x - channels] : 0;
        const int bv = above ? above[x] : 0;
        row[x] = uchar(row[x] + ((av + bv) >> 1));
    }
}

template<int channels>
void undoPaethNeon(uchar* row, const uchar* above, int width) {
    if (!above) {
        undoColorSub<channels>(row, width);
        return;
    }
    int x = 0;
    int16x4_t a = vdup_n_s16(0);
    int16x4_t c = vdup_n_s16(0);
    const int16x4_t mask255 = vdup_n_s16(0xff);
    for (; x + 4 <= width; x += channels) {
        uint32_t rawWord = 0;
        uint32_t aboveWord = 0;
        std::memcpy(&rawWord, row + x, 4);
        std::memcpy(&aboveWord, above + x, 4);
        const int16x4_t r = vreinterpret_s16_u16(
            vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(rawWord)))));
        const int16x4_t b = vreinterpret_s16_u16(
            vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(aboveWord)))));
        const int16x4_t pa = vabs_s16(vsub_s16(b, c));
        const int16x4_t pb = vabs_s16(vsub_s16(a, c));
        const int16x4_t pc = vabs_s16(vsub_s16(vadd_s16(a, b), vshl_n_s16(c, 1)));
        const uint16x4_t useA = vand_u16(vcle_s16(pa, pb), vcle_s16(pa, pc));
        const uint16x4_t useB = vcle_s16(pb, pc);
        const int16x4_t pred = vbsl_s16(useA, a, vbsl_s16(useB, b, c));
        a = vand_s16(vadd_s16(r, pred), mask255);
        c = b;
        const uint8x8_t packed = vmovn_u16(vreinterpretq_u16_s16(vcombine_s16(a, a)));
        const uint32_t out = vget_lane_u32(vreinterpret_u32_u8(packed), 0);
        if constexpr (channels == 4) {
            std::memcpy(row + x, &out, 4);
        } else {
            std::memcpy(row + x, &out, 3);
        }
    }
    for (; x < width; ++x) {
        const int av = x >= channels ? row[x - channels] : 0;
        const int bv = above[x];
        const int cv = x >= channels ? above[x - channels] : 0;
        const int pa = std::abs(bv - cv), pb = std::abs(av - cv), pc = std::abs(av + bv - 2 * cv);
        const int pred = pa <= pb && pa <= pc ? av : pb <= pc ? bv : cv;
        row[x] = uchar(row[x] + pred);
    }
}
#endif

bool undoFilter(uchar* row, const uchar* above, int width, int filter, int channels) {
    if (filter == PNG_FILTER_VALUE_NONE) return true;
    if (filter == PNG_FILTER_VALUE_SUB) {
        if (channels == 1) undoSub(row, width);
        else if (channels == 3) undoColorSub<3>(row, width);
        else undoColorSub<4>(row, width);
    } else if (filter == PNG_FILTER_VALUE_UP) {
        undoUp(row, above, width);
    } else if (filter == PNG_FILTER_VALUE_AVG) {
#if defined(__ARM_NEON) || defined(__aarch64__)
        if (channels == 4) { undoAvgNeon<4>(row, above, width); return true; }
        if (channels == 3) { undoAvgNeon<3>(row, above, width); return true; }
#endif
        for (int x = 0; x < width; ++x) {
            const int a = x >= channels ? row[x - channels] : 0;
            const int b = above ? above[x] : 0;
            row[x] = uchar(row[x] + ((a + b) >> 1));
        }
    } else if (filter == PNG_FILTER_VALUE_PAETH) {
#if defined(__ARM_NEON) || defined(__aarch64__)
        if (channels == 4) { undoPaethNeon<4>(row, above, width); return true; }
        if (channels == 3) { undoPaethNeon<3>(row, above, width); return true; }
#endif
        for (int x = 0; x < width; ++x) {
            const int a = x >= channels ? row[x - channels] : 0;
            const int b = above ? above[x] : 0;
            const int c = above && x >= channels ? above[x - channels] : 0;
            const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
            const int prediction = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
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
    const int channels;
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

    Pipeline(QFile& file, const DecodeRequest& request, Raster& target, int pixelBytes)
        : input{file, request}, raster(target), channels(pixelBytes),
          row(target.extent.width()*channels+1, Qt::Uninitialized) {
        for (auto& window : windows) window.resize(LUMEN_INFLATE_WINDOW);
        filters.setMaxThreadCount(1);
        compression.setMaxThreadCount(4);
    }

    bool consume(const char* bytes, int n) {
        const int width = raster.extent.width() * channels, height = raster.extent.height();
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
            // The startup overview needs only two rows. Only palette images
            // retain compressed bands for subsequent full-resolution zoom.
            const int rows = channels == 1 ? tileHeight : 2;
            if (y % rows == 0) band.resize(qsizetype(width) * rows);
            auto* dst = reinterpret_cast<uchar*>(band.data()) + (y % rows) * width;
            const auto* above = y % rows ? dst - width : !y ? nullptr :
                channels == 1 ? reinterpret_cast<const uchar*>(previous.constData()) : dst + width;
            std::memcpy(dst, src+1, size_t(width));
            if (!undoFilter(dst, above, width, uchar(src[0]), channels)) return false;
            if (oy < overview.height() && y == (2LL*oy+1)*height/(2LL*overview.height())) {
                auto* out = overview.scanLine(oy++);
                for (int x = 0; x < overview.width(); ++x) {
                    const int sx = int((2LL*x+1)*raster.extent.width()/(2LL*overview.width()));
                    if (channels == 1) out[x] = dst[sx];
                    else {
                        const auto* p = dst + sx * channels;
                        reinterpret_cast<QRgb*>(out)[x] = qRgba(p[0], p[1], p[2], channels == 4 ? p[3] : 255);
                    }
                }
            }
            ++y;
            if (channels == 1 && (y == height || y % tileHeight == 0)) {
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

bool inflateImage(Raster& raster, QFile& file, QSize size, const DecodeRequest& request, int channels = 1) {
    if (!file.seek(8)) return false;
    raster.extent = size;
    raster.columns = (size.width() + tileWidth - 1) / tileWidth;
    if (channels == 1) raster.blocks.resize(size_t(raster.columns) * ((size.height()+tileHeight-1)/tileHeight));
    Pipeline pipeline(file, request, raster, channels);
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
    static QMutex evictionMutex;
    const QMutexLocker evictionLock(&evictionMutex);
    const QString keepPath = QFileInfo(path).absoluteFilePath();
    const qint64 overviewBudget = DiskCacheManager::budgetFor(DiskCacheManager::Category::PngOverview);
    qint64 used = 0;
    for (const auto& file : directory.entryInfoList({"*.idx8"}, QDir::Files, QDir::Time)) {
        used += file.size();
        if (used > overviewBudget && file.absoluteFilePath() != keepPath)
            QFile::remove(file.absoluteFilePath());
    }
    DiskCacheManager::enforceGlobalQuota(keepPath);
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
    auto* app = QCoreApplication::instance();
    if (!app) return;
    active.handoff = raster;
    const std::weak_ptr<Raster> weak(raster);
    // Worker threads have no Qt event loop, so create the expiration timer on the
    // application's main thread where timers reliably fire.
    QMetaObject::invokeMethod(app, [app, weak] {
        QTimer::singleShot(5000, app, [weak] {
            auto& pool = activeRasters();
            QMutexLocker lock(&pool.mutex);
            if (pool.handoff == weak.lock()) pool.handoff.reset();
        });
    }, Qt::QueuedConnection);
}
// Rows using None or Sub have no dependencies on other rows. For Up,
// Average and Paeth start at the nearest preceding independent row.
bool parallelOverview(const DecodeRequest& request, QFile& file, QSize size, int channels, QImage& image,
                      std::vector<QByteArray>* retireAfterPaint) {
    using namespace png_preview;
    const int width = size.width()*channels;
    const int stride = width+1;
    const auto rawBytes = qint64(stride)*size.height();
    if (file.size() < 6*MiB || rawBytes < 8*MiB || std::thread::hardware_concurrency() < 4 ||
        availableMemory() < rawBytes*2 + file.size() + 768*MiB ||
        !request.prepareAllocation(rawBytes*2 + file.size() + 96*MiB)) return false;
    std::vector<Part> parts;
    const auto cancelled = [&] { return request.isCancelled(); };
    if (!inflate(file, size_t(rawBytes), parts, cancelled)) return false;
    // Build row pointers after validating every section and the zlib checksum.
    // A scanline crossing a boundary is copied to a small scratch buffer.
    std::vector<const uchar*> lines(size.height());
    std::vector<QByteArray> split;
    size_t section = 0;
    for (int y = 0; y < size.height(); ++y) {
        const size_t pos = size_t(y)*stride;
        while (section < parts.size() && pos >= parts[section].offset + parts[section].written) ++section;
        if (section == parts.size()) return false;
        const auto& p = parts[section];
        const auto left = p.offset+p.written-pos;
        lines[y] = p.pixels() + (pos-p.offset);
        if (left < size_t(stride)) {
            if (section+1 >= parts.size() || parts[section+1].written < stride-left) return false;
            auto& row = split.emplace_back(stride, Qt::Uninitialized);
            std::memcpy(row.data(), lines[y], left);
            std::memcpy(row.data()+left, parts[section+1].pixels(), stride-left);
            lines[y] = reinterpret_cast<const uchar*>(row.constData());
        }
        if (*lines[y] > PNG_FILTER_VALUE_PAETH) return false;
    }
    const int ow = image.width(), oh = image.height();
    auto* pixels = reinterpret_cast<QRgb*>(image.bits());
    const auto sy = [&](int y) { return int((2LL*y+1)*size.height()/(2LL*oh)); };
    // Group rows at restart points, so long Paeth chains are decoded once.
    std::vector<int> ranges{0};
    for (int y = 1; y < oh; ++y) {
        if (y-ranges.back() < 16) continue;
        for (int k = sy(y); k > sy(y-1); --k)
            if (*lines[k] <= PNG_FILTER_VALUE_SUB) { ranges.push_back(y); break; }
    }
    ranges.push_back(oh);
    const bool ok = run<QByteArray>(ranges.size()-1, [&](size_t range, QByteArray& row) {
        row.resize(width);
        QByteArray previous;
        int last = -1;
        for (int y = ranges[range]; y < ranges[range+1]; ++y) {
            const int target = sy(y);
            int start = target;
            while (start > last+1 && *lines[start] > PNG_FILTER_VALUE_SUB) --start;
            for (int k = start; k <= target; ++k) {
                if (cancelled()) return false;
                std::memcpy(row.data(), lines[k]+1, width);
                if (!undoFilter(reinterpret_cast<uchar*>(row.data()),
                                previous.isEmpty() ? nullptr : reinterpret_cast<const uchar*>(previous.constData()),
                                width, *lines[k], channels)) return false;
                row.swap(previous);
                if (row.isEmpty()) row.resize(width);
            }
            last = target;
            for (int x = 0; x < ow; ++x) {
                const auto* p = reinterpret_cast<const uchar*>(previous.constData()) +
                                ((2LL*x+1)*size.width()/(2LL*ow))*channels;
                pixels[y*ow+x] = qRgba(p[0], p[1], p[2], channels == 4 ? p[3] : 255);
            }
        }
        return true;
    });
    if (ok && retireAfterPaint) {
        retireAfterPaint->reserve(parts.size());
        for (auto& part : parts) retireAfterPaint->push_back(std::move(part.bytes));
    }
    return ok;
}
} // namespace

QImage streamPngOverview(const DecodeRequest& request, QFile& file, QSize source, QSize output,
                         int channels, std::vector<QByteArray>* retireAfterPaint) {
    if ((channels != 3 && channels != 4) || source.isEmpty() || source.width() > 32768 ||
        source.height() > 32768 || qint64(source.width()) * source.height() > 200000000 ||
        file.size() > maxInput || !request.prepareAllocation(20 * MiB)) return {};
    Raster raster;
    raster.overview = QImage(output, channels == 4 ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (raster.overview.isNull()) return {};
    if (parallelOverview(request, file, source, channels, raster.overview, retireAfterPaint))
        return std::move(raster.overview);
    if (!request.prepareAllocation(20 * MiB) || !inflateImage(raster, file, source, request, channels)) return {};
    return std::move(raster.overview);
}

IndexedPngResult decodeIndexedPng(const DecodeRequest& request, QFile& file, const QString& key,
                                  QSize source, QSize output, QImage& overview, PngRaster& pixels) {
    const qint64 bytes = ((qint64(source.width()) + 4) & ~3LL) * source.height();
    if (bytes > maxRaster || overview.isNull() || source.width() > 131072 ||
        source.width() < 256 || source.height() < 128) return IndexedPngResult::Unavailable;
    const bool preview = source != overview.size() && output != source && output.width() <= overview.width() &&
                         output.height() <= overview.height() && overview.width() > 1 && overview.height() > 1;
    const QString root = DiskCacheManager::directory(DiskCacheManager::Category::PngOverview);
    const QString path = root.isEmpty() ? QString{} : root + "/" + key + ".idx8";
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
            if (!root.isEmpty()) {
                const QString legacyPath = DiskCacheManager::directory(DiskCacheManager::Category::PngRaster) + QLatin1Char('/') + key + QStringLiteral(".pixels");
                QLockFile legacyLock(legacyPath + QStringLiteral(".lock"));
                legacyLock.setStaleLockTime(30'000);
                if (legacyLock.tryLock(0)) QFile::remove(legacyPath);
            }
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
