#include "io/sequence_image_codec.h"
#include "io/qt_image_decoder.h"

#include <QBuffer>
#include <QCache>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QDateTime>
#include <QMutex>
#include <QPainter>
#include <QTransform>
#include <QThread>
#include <QThreadPool>
#include <QtEndian>

#include <zlib.h>

#ifdef LUMEN_MULTIFRAME_TIFF
#include <tiffio.h>
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#endif
#ifdef LUMEN_MULTIFRAME_GIF_WRITE
#include <gif_lib.h>
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace mvpview {
namespace {

SequenceImage invalid(const QString& format) {
    return {{}, 1, format, QStringLiteral("Could not decode the requested image frame")};
}

bool prepare(const DecodeRequest& request, QSize size, qsizetype bytesPerPixel) {
    return !size.isEmpty() && request.prepareAllocation(estimatedPixelBytes(size, bytesPerPixel));
}

QImage orientImage(QImage image, uint16_t orientation) {
    switch (orientation) {
    case 2: return image.flipped(Qt::Horizontal);
    case 3: return image.flipped(Qt::Horizontal | Qt::Vertical);
    case 4: return image.flipped(Qt::Vertical);
    case 5: return image.flipped(Qt::Vertical).transformed(QTransform().rotate(90));
    case 6: return image.transformed(QTransform().rotate(90));
    case 7: return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(90));
    case 8: return image.transformed(QTransform().rotate(270));
    default: return image;
    }
}

#ifdef LUMEN_MULTIFRAME_WEBP
uint16_t parseExifOrientation(const uint8_t* bytes, std::size_t size) {
    if (!bytes || size < 8) return 1;
    if (size >= 6 && std::memcmp(bytes, "Exif\0\0", 6) == 0) {
        bytes += 6;
        size -= 6;
    }
    if (size < 8) return 1;
    const bool littleEndian = bytes[0] == 'I' && bytes[1] == 'I';
    const bool bigEndian = bytes[0] == 'M' && bytes[1] == 'M';
    if (!littleEndian && !bigEndian) return 1;
    const auto read16 = [&](std::size_t offset) -> uint16_t {
        return littleEndian ? qFromLittleEndian<uint16_t>(bytes + offset)
                            : qFromBigEndian<uint16_t>(bytes + offset);
    };
    const auto read32 = [&](std::size_t offset) -> uint32_t {
        return littleEndian ? qFromLittleEndian<uint32_t>(bytes + offset)
                            : qFromBigEndian<uint32_t>(bytes + offset);
    };
    if (read16(2) != 42) return 1;
    const uint32_t ifdOffset = read32(4);
    if (ifdOffset > size || size - ifdOffset < 2) return 1;
    const uint16_t entryCount = read16(ifdOffset);
    std::size_t cursor = std::size_t(ifdOffset) + 2;
    for (uint16_t i = 0; i < entryCount && cursor + 12 <= size; ++i, cursor += 12) {
        const uint16_t tag = read16(cursor);
        const uint16_t type = read16(cursor + 2);
        const uint32_t count = read32(cursor + 4);
        if (tag == 0x0112 && type == 3 && count >= 1) {
            const uint16_t orientation = read16(cursor + 8);
            return orientation >= 1 && orientation <= 8 ? orientation : 1;
        }
    }
    return 1;
}
#endif

constexpr QByteArrayView pngSignature("\x89PNG\r\n\x1a\n", 8);

quint32 read32(QByteArrayView bytes, qsizetype index = 0) {
    return qFromBigEndian<quint32>(bytes.data() + index);
}

void append32(QByteArray& bytes, quint32 value) {
    char buffer[4];
    qToBigEndian(value, buffer);
    bytes.append(buffer, sizeof buffer);
}

quint32 computeCrc32(quint32 seed, const void* data, std::size_t length) {
    uLong crc = static_cast<uLong>(seed);
    const auto* bytes = static_cast<const Bytef*>(data);
    while (length > 0) {
        const auto chunk = static_cast<uInt>(std::min<std::size_t>(
            length, static_cast<std::size_t>(std::numeric_limits<uInt>::max())));
        crc = ::crc32(crc, bytes, chunk);
        bytes += chunk;
        length -= chunk;
    }
    return static_cast<quint32>(crc);
}

void appendPngChunk(QByteArray& png, QByteArrayView name, QByteArrayView bytes = {}) {
    append32(png, quint32(bytes.size()));
    const qsizetype start = png.size();
    png.append(name);
    png.append(bytes);
    append32(png, computeCrc32(0, png.constData() + start, std::size_t(name.size() + bytes.size())));
}

struct PngFrame {
    QRect rectangle;
    quint8 disposal = 0;
    quint8 blend = 0;
};

std::optional<SequenceImage> readApng(const DecodeRequest& request) {
    QFile file(request.path);
    if (!file.open(QIODevice::ReadOnly) || QByteArrayView(file.read(8)) != pngSignature) return std::nullopt;
    const QString format = QStringLiteral("apng");
    const int index = request.frameIndex.value_or(0);
    QByteArray header;
    QByteArray sharedChunks;
    QByteArray pendingFrameHeader;
    QByteArray framePng;
    QImage canvas;
    PngFrame frame;
    QSize canvasSize;
    int count = 0;
    int current = -1;
    bool frameHeaderPending = false;
    bool hasCompressedData = false;
    bool seenIdat = false;
    quint32 sequence = 0;

    const auto composite = [&]() -> bool {
        if (!hasCompressedData) return false;
        appendPngChunk(framePng, "IEND");
        const QImage patch = QImage::fromData(framePng, "PNG");
        if (patch.isNull() || patch.size() != frame.rectangle.size()) return false;
        if (patch.colorSpace().isValid() && !canvas.colorSpace().isValid())
            canvas.setColorSpace(patch.colorSpace());
        const QImage previous = frame.disposal == 2 && current < index
            ? canvas.copy(frame.rectangle) : QImage{};
        QPainter painter(&canvas);
        painter.setCompositionMode(frame.blend ? QPainter::CompositionMode_SourceOver
                                                 : QPainter::CompositionMode_Source);
        painter.drawImage(frame.rectangle.topLeft(), patch);
        if (current < index && frame.disposal != 0) {
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            if (previous.isNull()) painter.fillRect(frame.rectangle, Qt::transparent);
            else painter.drawImage(frame.rectangle.topLeft(), previous);
        }
        return true;
    };

    // Fast-path probe for ordinary static PNGs: scan chunk headers only (seeking past chunk
    // payloads without reading or computing CRC32) until encountering acTL or IDAT/IEND.
    // Static PNGs (>99% of .png files) exit in a single tiny buffered read with zero allocations.
    {
        const bool explicitApngSuffix =
            QFileInfo(request.path).suffix().compare(QStringLiteral("apng"), Qt::CaseInsensitive) == 0;
        if (!explicitApngSuffix) {
            bool foundActl = false;
            const qint64 totalSize = file.size();
            char hdr[8];
            while (file.read(hdr, 8) == 8) {
                const quint32 chunkLen = qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(hdr));
                if (std::memcmp(hdr + 4, "acTL", 4) == 0) {
                    foundActl = true;
                    break;
                }
                if (std::memcmp(hdr + 4, "IDAT", 4) == 0 || std::memcmp(hdr + 4, "IEND", 4) == 0) {
                    break;
                }
                const qint64 nextPos = file.pos() + qint64(chunkLen) + 4;
                if (nextPos > totalSize || !file.seek(nextPos)) break;
            }
            if (!foundActl) return std::nullopt;
            if (!file.seek(pngSignature.size())) return std::nullopt;
        }
    }

    while (!request.isCancelled()) {
        const QByteArray prefix = file.read(8);
        if (prefix.size() != 8) break;
        const quint32 length = read32(prefix);
        const QByteArrayView type(prefix.constData() + 4, 4);
        if (qint64(length) + 4 > file.size() - file.pos()) break;
        if (type == "IDAT" && count == 0) return std::nullopt;
        if ((type == "fcTL" || type == "IEND") && current >= 0) {
            if (!composite()) break;
            if (current == index) return SequenceImage{std::move(canvas), count, format, {}};
        }
        // The default PNG may be a standalone cover, preceding all animation frames.
        if ((type == "IDAT" && current < 0) ||
            (seenIdat && type != "IDAT" && type != "fdAT" && type != "fcTL")) {
            if (type == "IEND") break;
            seenIdat |= type == "IDAT";
            if (!file.seek(file.pos() + length + 4)) break;
            continue;
        }
        const qint64 chunkLimit = count > 0
            ? std::max<qint64>(16 * 1024 * 1024, estimatedPixelBytes(canvasSize, 12)) : 16 * 1024 * 1024;
        if (length > chunkLimit) break;
        const QByteArray data = file.read(length);
        const QByteArray crc = file.read(4);
        if (data.size() != length || crc.size() != 4) break;
        auto checksum = computeCrc32(0, type.data(), 4);
        checksum = computeCrc32(checksum, data.constData(), std::size_t(data.size()));
        if (checksum != read32(crc)) break;

        if (type == "IHDR") {
            if (data.size() != 13 || !header.isEmpty() ||
                read32(data) > INT_MAX || read32(data, 4) > INT_MAX) break;
            header = data;
            canvasSize = QSize(int(read32(data)), int(read32(data, 4)));
        } else if (type == "acTL") {
            if (data.size() != 8 || header.isEmpty() || count != 0 ||
                read32(data) > INT_MAX || read32(data) <= quint32(index) ||
                !prepare(request, canvasSize, 56)) return invalid(format);
            count = int(read32(data));
            canvas = QImage(canvasSize, quint8(header.at(8)) == 16
                ? QImage::Format_RGBA64_Premultiplied : QImage::Format_ARGB32_Premultiplied);
            if (canvas.isNull()) return invalid(format);
            canvas.fill(Qt::transparent);
        } else if (type == "fcTL") {
            if (count == 0 || data.size() != 26 || read32(data) != sequence++) break;
            const auto width = read32(data, 4), height = read32(data, 8);
            const auto x = read32(data, 12), y = read32(data, 16);
            if (!width || !height || quint64(x) + width > quint32(canvasSize.width()) ||
                quint64(y) + height > quint32(canvasSize.height()) ||
                quint8(data.at(24)) > 2 || quint8(data.at(25)) > 1) break;
            frame = {QRect(int(x), int(y), int(width), int(height)), quint8(data.at(24)),
                     quint8(data.at(25))};
            ++current;
            hasCompressedData = false;
            pendingFrameHeader = header;
            qToBigEndian(width, pendingFrameHeader.data());
            qToBigEndian(height, pendingFrameHeader.data() + 4);
            framePng.clear();
            frameHeaderPending = true;
        } else if (type == "IDAT" || type == "fdAT") {
            if (current < 0 || (type == "fdAT" && (data.size() < 4 || read32(data) != sequence++)))
                break;
            if (frameHeaderPending) {
                // Assemble IHDR + sharedChunks (PLTE/tRNS/iCCP/...) on the first compressed chunk
                // so palettes and profiles placed between fcTL and IDAT are preserved on frame 0.
                framePng = pngSignature.toByteArray();
                appendPngChunk(framePng, "IHDR", pendingFrameHeader);
                framePng.append(sharedChunks);
                frameHeaderPending = false;
            }
            if (framePng.size() + data.size() > chunkLimit) break;
            appendPngChunk(framePng, "IDAT", type == "IDAT" ? QByteArrayView(data)
                                                             : QByteArrayView(data).sliced(4));
            hasCompressedData = true;
            seenIdat = true;
        } else if (type == "IEND") {
            break;
        } else if (type == "PLTE" || type == "tRNS" || type == "iCCP" || type == "cICP" ||
                   type == "sRGB" || type == "gAMA" || type == "cHRM" || type == "sBIT" || type == "pHYs") {
            if (sharedChunks.size() + data.size() > 16 * 1024 * 1024) break;
            appendPngChunk(sharedChunks, type, data);
        }
    }
    return count > 0 || QFileInfo(request.path).suffix().compare(QStringLiteral("apng"), Qt::CaseInsensitive) == 0
        ? std::optional<SequenceImage>(invalid(format)) : std::nullopt;
}

struct MpoFrame {
    QByteArrayView jpeg;
    int count;
};

std::optional<MpoFrame> mpoFrame(QFile& file, const DecodeRequest& request) {
    if (!file.open(QIODevice::ReadOnly) || file.read(2) != QByteArrayLiteral("\xff\xd8")) return std::nullopt;
    const int index = request.frameIndex.value_or(0);
    while (!request.isCancelled()) {
        const auto marker = file.read(4);
        if (marker.size() != 4 || quint8(marker.at(0)) != 0xff ||
            quint8(marker.at(1)) == 0xda || quint8(marker.at(1)) == 0xd9) break;
        const auto size = qFromBigEndian<quint16>(marker.constData() + 2);
        if (size < 2) break;
        const qint64 base = file.pos() + 4;
        const auto payload = file.read(size - 2);
        if (quint8(marker.at(1)) != 0xe2 || !payload.startsWith(QByteArrayLiteral("MPF\0")) ||
            payload.size() < 14) continue;
        const auto tiff = QByteArrayView(payload).sliced(4);
        const bool little = tiff.startsWith("II");
        if (!little && !tiff.startsWith("MM")) break;
        const auto u16 = [&](qsizetype offset) {
            return little ? qFromLittleEndian<quint16>(tiff.data() + offset)
                          : qFromBigEndian<quint16>(tiff.data() + offset);
        };
        const auto u32 = [&](qsizetype offset) {
            return little ? qFromLittleEndian<quint32>(tiff.data() + offset)
                          : qFromBigEndian<quint32>(tiff.data() + offset);
        };
        const qsizetype directory = u32(4);
        if (u16(2) != 42 || directory > tiff.size() - 2) break;
        const int entries = u16(directory);
        if (entries > (tiff.size() - directory - 2) / 12) break;
        quint32 count = 0, table = 0, tableBytes = 0;
        for (int entry = 0; entry < entries; ++entry) {
            const qsizetype pos = directory + 2 + 12 * entry;
            if (u16(pos) == 0xb001) count = u32(pos + 8);
            if (u16(pos) == 0xb002) {
                tableBytes = u32(pos + 4);
                table = u32(pos + 8);
            }
        }
        if (!count || count <= quint32(index) || quint64(count) * 16 > tableBytes ||
            quint64(table) + tableBytes > quint64(tiff.size())) break;
        const qsizetype entry = qsizetype(table) + qsizetype(index) * 16;
        const qint64 bytes = u32(entry + 4);
        const qint64 offset = index == 0 ? 0 : base + u32(entry + 8);
        if (bytes <= 0 || bytes > file.size() - offset || !file.seek(offset)) break;
        auto* contents = file.map(offset, bytes);
        if (!contents) break;
        return MpoFrame{{reinterpret_cast<const char*>(contents), qsizetype(bytes)}, int(count)};
    }
    return std::nullopt;
}

SequenceImage readMpo(const DecodeRequest& request) {
    const QString format = QStringLiteral("jpg");
    QFile file(request.path);
    const auto frame = mpoFrame(file, request);
    if (!frame) return invalid(format);
    QBuffer frameData;
    frameData.setData(QByteArray::fromRawData(frame->jpeg.data(), frame->jpeg.size()));
    QImageReader reader(&frameData, "jpeg");
    reader.setAutoTransform(QtImageDecoder::autoOrientationEnabled());
    if (!prepare(request, reader.size(), 24)) return invalid(format);
    return {reader.read(), frame->count, format, {}};
}

#ifdef LUMEN_MULTIFRAME_TIFF
using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

TiffPtr openTiff(QIODevice& file, const char* mode) {
    return {TIFFClientOpen("Lumen", mode, &file,
        [](thandle_t handle, void* data, tmsize_t size) -> tmsize_t {
            return tmsize_t(static_cast<QIODevice*>(handle)->read(static_cast<char*>(data), size));
        },
        [](thandle_t handle, void* data, tmsize_t size) -> tmsize_t {
            return tmsize_t(static_cast<QIODevice*>(handle)->write(static_cast<const char*>(data), size));
        },
        [](thandle_t handle, toff_t offset, int origin) -> toff_t {
            auto* device = static_cast<QIODevice*>(handle);
            const qint64 base = origin == SEEK_CUR ? device->pos() : origin == SEEK_END ? device->size() : 0;
            const qint64 delta = qint64(offset);
            if (delta > std::numeric_limits<qint64>::max() - base || delta < -base ||
                !device->seek(base + delta)) return toff_t(-1);
            return toff_t(device->pos());
        },
        [](thandle_t) -> int { return 0; },
        [](thandle_t handle) -> toff_t { return toff_t(static_cast<QIODevice*>(handle)->size()); },
        nullptr, nullptr), TIFFClose};
}

QImage orientTiff(QImage image, uint16_t orientation) {
    return orientImage(std::move(image), orientation);
}

// Shared by the normal decoder and the viewport reader so it treats alpha and
// grayscale identically at fit size, 1:1 zoom, and export.
struct TiffLayout {
    QSize size;
    QSize block;
    uint16_t samples;
    uint16_t bits;
    uint16_t orientation;
    bool tiled;
    bool gray;
    bool whiteIsZero;
    bool alpha;
    bool associated;
    qsizetype blockBytes;

    bool transposed() const {
        return orientation >= ORIENTATION_LEFTTOP && orientation <= ORIENTATION_LEFTBOT;
    }

    QImage::Format format() const {
        if (bits == 8) return (gray && !alpha) ? QImage::Format_Grayscale8 :
            associated ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_RGBA8888;
        return (gray && !alpha) ? QImage::Format_Grayscale16 :
            associated ? QImage::Format_RGBA64_Premultiplied : QImage::Format_RGBA64;
    }

    template<typename Channel>
    void copyPixel(const Channel* source, Channel* target) const {
        constexpr auto opaque = std::numeric_limits<Channel>::max();
        if (gray) {
            const Channel value = whiteIsZero ? Channel(opaque - source[0]) : source[0];
            if (!alpha) {
                target[0] = value;
                return;
            }
            target[0] = value;
            target[1] = value;
            target[2] = value;
            target[3] = source[1];
            return;
        }
        target[0] = source[0];
        target[1] = source[1];
        target[2] = source[2];
        target[3] = alpha ? source[3] : opaque;
    }

    QPoint toStored(QPoint point) const {
        const int right = size.width() - 1, bottom = size.height() - 1;
        const int x = point.x(), y = point.y();
        switch (orientation) {
        case ORIENTATION_TOPRIGHT: return {right - x, y};
        case ORIENTATION_BOTRIGHT: return {right - x, bottom - y};
        case ORIENTATION_BOTLEFT: return {x, bottom - y};
        case ORIENTATION_LEFTTOP: return {y, x};
        case ORIENTATION_RIGHTTOP: return {y, bottom - x};
        case ORIENTATION_RIGHTBOT: return {right - y, bottom - x};
        case ORIENTATION_LEFTBOT: return {right - y, x};
        default: return point;
        }
    }
};

constexpr qsizetype tiffBlockLimit = 8 * 1024 * 1024;
constexpr qsizetype tiffCacheLimit = 40 * 1024 * 1024;

class TiffViewportRaster final : public PngTiles {
public:
    TiffViewportRaster(const QFileInfo& source, tdir_t directory, TiffLayout layout,
                       QColorSpace colorSpace)
        : path_(source.absoluteFilePath()), modified_(source.lastModified()), bytes_(source.size()),
          directory_(directory), layout_(layout), colorSpace_(std::move(colorSpace)),
          columns_((layout.size.width() - 1) / layout.block.width() + 1) {
        extent = layout.transposed() ? layout.size.transposed() : layout.size;
    }

    QImage buildOverview(QSize output, const DecodeRequest& request) {
        const auto image = readRegion(QRect(QPoint{}, extent), output, &request);
        overview = image;
        return image;
    }

    qsizetype cost() const override {
        return overview.sizeInBytes() + tiffCacheLimit;
    }

    QImage read(QRect region, QSize output) const override {
        return readRegion(region, output, nullptr);
    }

    QColor pixel(QPoint point) const override {
        const auto image = read(QRect(point, QSize(1, 1)), {1, 1});
        return image.isNull() ? QColor{} : image.pixelColor(0, 0);
    }

private:
    QImage readRegion(QRect region, QSize output, const DecodeRequest* overviewRequest) const {
        if (region.isEmpty() || !QRect(QPoint{}, extent).contains(region) || output.isEmpty())
            return {};
        const auto first = layout_.toStored(region.topLeft());
        const auto last = layout_.toStored(region.bottomRight());
        // QRect endpoints are inclusive. Order the transformed corners before
        // constructing the rectangle, so a reflected axis keeps both edge pixels.
        const QRect stored(QPoint(std::min(first.x(), last.x()), std::min(first.y(), last.y())),
                           QPoint(std::max(first.x(), last.x()), std::max(first.y(), last.y())));
        const auto size = layout_.transposed() ? output.transposed() : output;
        QImage pixels(size, layout_.format());
        if (pixels.isNull()) return {};
        auto* destination = pixels.bits();
        const auto stride = pixels.bytesPerLine();
        const auto fill = [&](int first, int last) {
            Reader reader(path_, overviewRequest);
            return layout_.bits == 8
                ? readPixels<quint8>(reader, stored, size, destination, stride, first, last)
                : readPixels<quint16>(reader, stored, size, destination, stride, first, last);
        };
        if (overviewRequest && !layout_.tiled && layout_.block.height() == 1 &&
            size.height() >= 512 && QThread::idealThreadCount() >= 4) {
            // Independent single-row strips can be decoded in parallel. Each
            // worker owns its file handle, scratch data and destination rows.
            bool first = false, second = false;
            QThreadPool pool;
            pool.setMaxThreadCount(2);
            const int third = size.height() / 3;
            const auto fillOnWorker = [&](int begin, int end, bool& success) {
                try {
                    success = fill(begin, end);
                } catch (const std::bad_alloc&) {
                    success = false;
                }
            };
            pool.start([&] { fillOnWorker(0, third, first); });
            pool.start([&] { fillOnWorker(third, 2 * third, second); });
            const bool last = fill(2 * third, size.height());
            pool.waitForDone();
            if (!first || !second || !last) return {};
        } else {
            // A QFile is opened only on a cache miss and released before returning.
            // Serialize shared-cache access between render and analysis threads.
            QMutexLocker lock(&mutex_);
            if (!fill(0, size.height())) return {};
        }
        pixels.setColorSpace(colorSpace_);
        return orientTiff(std::move(pixels), layout_.orientation);
    }

    struct Reader {
        Reader(const QString& path, const DecodeRequest* request) : file(path), overviewRequest(request) {}
        QFile file;
        TiffPtr tiff{nullptr, TIFFClose};
        const DecodeRequest* overviewRequest;
        QByteArray scratch;
    };

    const QByteArray* block(Reader& reader, uint32_t index, int blockY) const {
        if (!reader.overviewRequest) {
            if (const auto* hit = cache_.object(index)) return hit;
        }
        if (!reader.tiff) {
            const QFileInfo current(reader.file.fileName());
            if (current.size() != bytes_ || current.lastModified() != modified_ ||
                !reader.file.open(QIODevice::ReadOnly)) return nullptr;
            reader.tiff = openTiff(reader.file, "r");
            if (!reader.tiff || (directory_ != TIFFCurrentDirectory(reader.tiff.get()) &&
                !TIFFSetDirectory(reader.tiff.get(), directory_))) return nullptr;
        }
        const auto encodedSize = TIFFGetStrileByteCount(reader.tiff.get(), index);
        if (!encodedSize || encodedSize > tiffBlockLimit) return nullptr;
        const auto rows = layout_.tiled ? layout_.block.height() :
            std::min(layout_.block.height(), layout_.size.height() - blockY);
        const auto size = layout_.blockBytes / layout_.block.height() * rows;
        reader.scratch.resize(size);
        const auto decoded = layout_.tiled
            ? TIFFReadEncodedTile(reader.tiff.get(), index, reader.scratch.data(), size)
            : TIFFReadEncodedStrip(reader.tiff.get(), index, reader.scratch.data(), size);
        if (decoded != size) return nullptr;
        if (reader.overviewRequest) return &reader.scratch;
        if (!cache_.insert(index, new QByteArray(std::move(reader.scratch)), size)) return nullptr;
        return cache_.object(index);
    }

    template<typename Channel>
    bool readPixels(Reader& reader, const QRect& region, QSize output, uchar* destination,
                    qsizetype stride, int firstRow, int lastRow) const {
        const int blockWidth = layout_.block.width(), blockHeight = layout_.block.height();
        const qsizetype rowBytes = layout_.blockBytes / blockHeight;
        const int channels = layout_.gray ? 1 : 4;
        const bool contiguous = region.width() == output.width();
        const bool direct = (layout_.gray && !layout_.whiteIsZero) || (layout_.samples == 4 && layout_.alpha);
        const auto sample = [](int offset, int length, int count) {
            return int((2LL * offset + 1) * length / (2LL * count));
        };
        struct Span { int begin, end, column; };
        QList<Span> spans;
        QList<int> columns(output.width());
        for (int x = 0; x < output.width(); ++x) {
            const int sx = region.left() + (contiguous ? x : sample(x, region.width(), output.width()));
            const int column = sx / blockWidth;
            columns[x] = sx % blockWidth;
            if (spans.isEmpty() || spans.last().column != column) spans.append({x, x + 1, column});
            else spans.last().end = x + 1;
        }
        const auto* sourceColumns = columns.constData();
        const auto sampleY = [&](int y) {
            return region.top() + (region.height() == output.height() ?
                y : sample(y, region.height(), output.height()));
        };
        for (int y = firstRow; y < lastRow;) {
            if (reader.overviewRequest && reader.overviewRequest->isCancelled()) return false;
            const int blockRow = sampleY(y) / blockHeight;
            int endY = y + 1;
            while (endY < lastRow && sampleY(endY) / blockHeight == blockRow) ++endY;
            for (const auto& span : std::as_const(spans)) {
                const uint32_t index = uint32_t(quint64(blockRow) * columns_ + span.column);
                const auto* data = block(reader, index, blockRow * blockHeight);
                if (!data) return false;
                for (int dy = y; dy < endY; ++dy) {
                    const int sy = sampleY(dy);
                    auto* target = reinterpret_cast<Channel*>(destination + qsizetype(dy) * stride) +
                        qsizetype(span.begin) * channels;
                    const auto* source = reinterpret_cast<const Channel*>(
                        data->constData() + (sy % blockHeight) * rowBytes);
                    if (contiguous && direct) {
                        std::memcpy(target, source + qsizetype(sourceColumns[span.begin]) * channels,
                                    size_t(span.end - span.begin) * channels * sizeof(Channel));
                    } else {
                        for (int dx = span.begin; dx < span.end; ++dx, target += channels)
                            layout_.copyPixel(source + qsizetype(sourceColumns[dx]) * layout_.samples, target);
                    }
                }
            }
            y = endY;
        }
        return true;
    }

    QString path_;
    QDateTime modified_;
    qint64 bytes_;
    tdir_t directory_;
    TiffLayout layout_;
    QColorSpace colorSpace_;
    int columns_;
    mutable QMutex mutex_;
    mutable QCache<uint32_t, QByteArray> cache_{tiffCacheLimit};
};

SequenceImage readTiff(const DecodeRequest& request) {
    QFileInfo source(request.path);
    source.stat();
    const QString format = source.suffix().toLower();
    QFile file(request.path);
    if (!file.open(QIODevice::ReadOnly)) return invalid(format);
    auto tiff = openTiff(file, "r");
    if (!tiff) return invalid(format);
    // Ignore reduced previews and masks on the main chain, as well as SubIFDs.
    QList<tdir_t> pages;
    do {
        uint32_t subfile = 0;
        TIFFGetField(tiff.get(), TIFFTAG_SUBFILETYPE, &subfile);
        if (!(subfile & (FILETYPE_REDUCEDIMAGE | FILETYPE_MASK))) pages.append(TIFFCurrentDirectory(tiff.get()));
        if (request.isCancelled()) return invalid(format);
    } while (TIFFReadDirectory(tiff.get()));
    const int index = request.frameIndex.value_or(0);
    if (index < 0 || index >= pages.size() || !TIFFSetDirectory(tiff.get(), pages.at(index))) return invalid(format);
    uint32_t width = 0, height = 0;
    uint16_t bits = 0, sampleCount = 0, photo = 0, interleave = 0, orientation = 0, sampleFormat = 0;
    TIFFGetField(tiff.get(), TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tiff.get(), TIFFTAG_IMAGELENGTH, &height);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, &sampleCount);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_PHOTOMETRIC, &photo);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_PLANARCONFIG, &interleave);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_ORIENTATION, &orientation);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_SAMPLEFORMAT, &sampleFormat);
    if (!width || !height || width > INT_MAX || height > INT_MAX) return invalid(format);
    const bool autoOrient = QtImageDecoder::autoOrientationEnabled();
    if (!autoOrient) orientation = ORIENTATION_TOPLEFT;
    const QSize size{int(width), int(height)};
    const bool transpose = orientation >= ORIENTATION_LEFTTOP && orientation <= ORIENTATION_LEFTBOT;
    const QSize sourceSize = transpose ? size.transposed() : size;
    QColorSpace colorSpace;
    uint32_t profileSize = 0;
    void* profile = nullptr;
    if (TIFFGetField(tiff.get(), TIFFTAG_ICCPROFILE, &profileSize, &profile) && profile)
        colorSpace = QColorSpace::fromIccProfile(QByteArray(static_cast<const char*>(profile), profileSize));
    uint16_t extras = 0;
    uint16_t* extraTypes = nullptr;
    TIFFGetField(tiff.get(), TIFFTAG_EXTRASAMPLES, &extras, &extraTypes);
    const bool hasExtraAlpha = extras > 0 && extraTypes &&
        (extraTypes[0] == EXTRASAMPLE_UNASSALPHA || extraTypes[0] == EXTRASAMPLE_ASSOCALPHA);
    const bool extraAssociated = hasExtraAlpha && extraTypes[0] == EXTRASAMPLE_ASSOCALPHA;
    QImage image;
    const bool grayPhoto = photo == PHOTOMETRIC_MINISBLACK || photo == PHOTOMETRIC_MINISWHITE;
    const bool gray = grayPhoto && (sampleCount == 1 || (sampleCount == 2 && hasExtraAlpha));
    const bool rgb = photo == PHOTOMETRIC_RGB && sampleCount >= 3;
    if ((bits == 8 || bits == 16) && sampleFormat == SAMPLEFORMAT_UINT &&
        interleave == PLANARCONFIG_CONTIG && (gray || rgb)) {
        const bool tiled = TIFFIsTiled(tiff.get());
        uint32_t blockWidth = width, blockHeight = 1;
        if (tiled && (!TIFFGetField(tiff.get(), TIFFTAG_TILEWIDTH, &blockWidth) ||
                      !TIFFGetField(tiff.get(), TIFFTAG_TILELENGTH, &blockHeight))) return invalid(format);
        const auto blockBytes = tiled ? TIFFTileSize(tiff.get()) : TIFFScanlineSize(tiff.get());
        const quint64 rowSamples = quint64(blockWidth) * sampleCount;
        if (!blockWidth || !blockHeight || blockWidth > INT_MAX || blockHeight > INT_MAX ||
            blockBytes <= 0 || rowSamples * (bits / 8) > quint64(blockBytes) / blockHeight)
            return invalid(format);

        QSize output = size;
        uint32_t rowsPerStrip = 0;
        TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_ROWSPERSTRIP, &rowsPerStrip);
        if (!tiled && rowsPerStrip == 1 && !request.maximumSize.isEmpty()) {
            // Independent strips support random scanline access. Oversample the
            // overview so Qt can apply a smooth filter at the final display size.
            const auto limit = request.maximumSize.boundedTo({INT_MAX / 2, INT_MAX / 2}) * 2;
            const auto bound = transpose ? limit.transposed() : limit;
            if (width > uint32_t(bound.width()) || height > uint32_t(bound.height()))
                output = size.scaled(bound, Qt::KeepAspectRatio).expandedTo({1, 1});
        }
        if (!request.prepareAllocation(addedAllocationBytes(estimatedPixelBytes(output, 24), blockBytes)))
            return invalid(format);

        const bool alpha = hasExtraAlpha && ((rgb && sampleCount >= 4) || (gray && sampleCount == 2));
        const bool associated = alpha && extraAssociated;
        const TiffLayout layout{size, {int(blockWidth), int(blockHeight)}, sampleCount, bits, orientation,
            tiled, gray, photo == PHOTOMETRIC_MINISWHITE, alpha, associated, blockBytes};
        const bool singleChannelGray = gray && !alpha;
        constexpr qsizetype viewportThreshold = 64 * 1024 * 1024;
        if (request.purpose == DecodePurpose::Preview &&
            estimatedPixelBytes(sourceSize, (bits / 8) * (singleChannelGray ? 1 : 4)) > viewportThreshold) {
            const auto stripHeight = std::clamp(rowsPerStrip, uint32_t(1), height);
            const auto nativeBlockBytes = tiled ? uint64_t(blockBytes) : TIFFStripSize64(tiff.get());
            const auto count = tiled ? TIFFNumberOfTiles(tiff.get()) : TIFFNumberOfStrips(tiff.get());
            // Avoid a viewport path when a single file block already needs a large allocation.
            bool boundedBlocks = nativeBlockBytes > 0 && nativeBlockBytes <= tiffBlockLimit && count > 0;
            uint64_t largestEncodedBlock = 0;
            for (uint32_t block = 0; boundedBlocks && block < count; ++block) {
                if (request.isCancelled()) return invalid(format);
                const auto encodedSize = TIFFGetStrileByteCount(tiff.get(), block);
                boundedBlocks = encodedSize > 0 && encodedSize <= tiffBlockLimit;
                largestEncodedBlock = std::max(largestEncodedBlock, encodedSize);
            }
            if (boundedBlocks) {
                auto native = layout;
                if (!tiled) native.block.setHeight(int(stripHeight));
                native.blockBytes = qsizetype(nativeBlockBytes);
                // One bounded overview is enough for fit view; exact pixels come from the file.
                const QSize maximum = request.maximumSize.isEmpty() ? QSize(2048, 2048) : request.maximumSize;
                const auto limit = (maximum.boundedTo({4096, 4096}) * 1.25).boundedTo({4096, 4096});
                const auto overviewSize = (limit.expandedTo(sourceSize) == limit ? sourceSize :
                    sourceSize.scaled(limit, Qt::KeepAspectRatio)).expandedTo({1, 1});
                const qsizetype scratch = qsizetype(nativeBlockBytes + largestEncodedBlock) *
                    (!tiled && stripHeight == 1 ? 3 : 1);
                if (!request.prepareAllocation(addedAllocationBytes(estimatedPixelBytes(overviewSize, 24), scratch)))
                    return invalid(format);
                auto raster = std::make_shared<TiffViewportRaster>(source, pages.at(index), native, colorSpace);
                image = raster->buildOverview(overviewSize, request);
                if (image.isNull()) return invalid(format);
                return {std::move(image), int(pages.size()), format, {}, sourceSize, std::move(raster)};
            }
        }

        const auto decode = [&]<typename Channel>() -> QImage {
            QImage pixels(output, layout.format());
            if (pixels.isNull()) return {};
            QByteArray block(blockBytes, Qt::Uninitialized);
            const int channels = singleChannelGray ? 1 : 4;
            if (output != size) {
                const auto sample = [](int i, int extent, int count) {
                    return (2LL * i + 1) * extent / (2LL * count);
                };
                for (int y = 0; y < output.height(); ++y) {
                    const auto sy = uint32_t(sample(y, size.height(), output.height()));
                    if (request.isCancelled() || TIFFReadScanline(tiff.get(), block.data(), sy) < 0)
                        return {};
                    const auto* row = reinterpret_cast<const Channel*>(block.constData());
                    auto* to = reinterpret_cast<Channel*>(pixels.scanLine(y));
                    for (int x = 0; x < output.width(); ++x, to += channels)
                        layout.copyPixel(row + sample(x, size.width(), output.width()) * sampleCount, to);
                }
            } else {
                for (uint32_t y = 0; y < height; y += blockHeight) {
                    for (uint32_t x = 0; x < width; x += blockWidth) {
                        if (request.isCancelled()) return {};
                        if (tiled ? TIFFReadTile(tiff.get(), block.data(), x, y, 0, 0) < blockBytes
                                  : TIFFReadScanline(tiff.get(), block.data(), y) < 0)
                            return {};
                        for (uint32_t row = 0; row < std::min(blockHeight, height - y); ++row) {
                            const auto* from = reinterpret_cast<const Channel*>(block.constData()) + rowSamples * row;
                            auto* to = reinterpret_cast<Channel*>(pixels.scanLine(int(y + row))) + qsizetype(x) * channels;
                            for (uint32_t col = 0; col < std::min(blockWidth, width - x); ++col) {
                                layout.copyPixel(from, to);
                                from += sampleCount;
                                to += channels;
                            }
                        }
                    }
                }
            }
            return orientTiff(std::move(pixels), orientation);
        };
        // Copy straight alpha directly so low-alpha RGB values survive a full decode.
        image = bits == 8 ? decode.template operator()<quint8>() : decode.template operator()<quint16>();
    } else {
        if (!prepare(request, size, 24)) return invalid(format);
        if (bits > 8) {
            QImageReader reader(request.path, "tiff");
            reader.setAutoTransform(autoOrient);
            if (pages.at(index) != 0 && !reader.jumpToImage(int(pages.at(index)))) return invalid(format);
            image = reader.read();
        } else {
            // TIFFReadRGBAImageOriented premultiplies associated/unassociated alpha in libtiff,
            // while opaque images have A=255. Always read un-oriented and apply orientation via Qt
            // so autoOrientationEnabled() is respected for all 8 EXIF orientations.
            const QImage::Format rgbaFormat = hasExtraAlpha
                ? QImage::Format_RGBA8888_Premultiplied
                : QImage::Format_RGBA8888;
            image = QImage(size, rgbaFormat);
            if (!TIFFSetField(tiff.get(), TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT))
                return invalid(format);
            if (image.isNull() || !TIFFReadRGBAImageOriented(tiff.get(), width, height,
                    reinterpret_cast<uint32_t*>(image.bits()), ORIENTATION_TOPLEFT, 1)) return invalid(format);
            if (hasExtraAlpha && !extraAssociated) image = image.convertToFormat(QImage::Format_RGBA8888);
            if (orientation != ORIENTATION_TOPLEFT) image = orientTiff(std::move(image), orientation);
        }
    }
    if (image.isNull()) return invalid(format);
    image.setColorSpace(colorSpace);
    return {std::move(image), int(pages.size()), format, {}, sourceSize};
}

bool writeTiff(QIODevice& file, const QImage& image) {
    auto tiff = openTiff(file, "w");
    if (!tiff) return false;
    const bool gray = image.format() == QImage::Format_Grayscale8 || image.format() == QImage::Format_Grayscale16;
    const bool highDepth = gray ? image.depth() == 16 : image.depth() > 32;
    const QImage pixels = gray ? image :
        image.convertToFormat(highDepth ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    if (pixels.isNull()) return false;
    const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    if (!TIFFSetField(tiff.get(), TIFFTAG_IMAGEWIDTH, uint32_t(pixels.width())) ||
        !TIFFSetField(tiff.get(), TIFFTAG_IMAGELENGTH, uint32_t(pixels.height())) ||
        !TIFFSetField(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, gray ? 1 : 4) ||
        !TIFFSetField(tiff.get(), TIFFTAG_BITSPERSAMPLE, highDepth ? 16 : 8) ||
        !TIFFSetField(tiff.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
        !TIFFSetField(tiff.get(), TIFFTAG_PHOTOMETRIC, gray ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB) ||
        !TIFFSetField(tiff.get(), TIFFTAG_COMPRESSION, COMPRESSION_LZW) ||
        (!gray && !TIFFSetField(tiff.get(), TIFFTAG_EXTRASAMPLES, 1, &alpha))) return false;
    const QByteArray profile = image.colorSpace().iccProfile();
    if (!profile.isEmpty()) TIFFSetField(tiff.get(), TIFFTAG_ICCPROFILE, uint32_t(profile.size()), profile.constData());
    for (int row = 0; row < pixels.height(); ++row) {
        if (TIFFWriteScanline(tiff.get(), const_cast<uchar*>(pixels.constScanLine(row)), uint32_t(row)) < 0)
            return false;
    }
    return TIFFWriteDirectory(tiff.get()) == 1;
}
#endif

#ifdef LUMEN_MULTIFRAME_WEBP
SequenceImage readWebp(const DecodeRequest& request) {
    const QString format = QStringLiteral("webp");
    QFile file(request.path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0) return invalid(format);
    const auto* mapped = file.map(0, file.size());
    if (!mapped) return invalid(format);
    const WebPData data{mapped, std::size_t(file.size())};
    const std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
    if (!demux) return invalid(format);
    const int count = int(WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT));
    const QSize size(int(WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_WIDTH)),
                     int(WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_HEIGHT)));
    const int index = request.frameIndex.value_or(0);
    if (index >= count) return invalid(format);

    QImage image;
    QSize sourceSize = size;
    // Fast scaled decode for single-frame WebP thumbnails/previews: decodes directly into
    // target bounds via libwebp's native scaler instead of allocating a full-res 4K/8K canvas.
    if (count == 1 && index == 0 && !request.maximumSize.isEmpty() &&
        (size.width() > request.maximumSize.width() || size.height() > request.maximumSize.height())) {
        const QSize target = size.scaled(request.maximumSize, Qt::KeepAspectRatio).expandedTo({1, 1});
        if (!prepare(request, target, 12)) return invalid(format);
        WebPDecoderConfig config{};
        if (WebPInitDecoderConfig(&config)) {
            config.options.use_scaling = 1;
            config.options.scaled_width = target.width();
            config.options.scaled_height = target.height();
            config.output.colorspace = MODE_RGBA;
            QImage scaled(target, QImage::Format_RGBA8888);
            if (!scaled.isNull()) {
                config.output.is_external_memory = 1;
                config.output.u.RGBA.rgba = scaled.bits();
                config.output.u.RGBA.stride = int(scaled.bytesPerLine());
                config.output.u.RGBA.size = size_t(scaled.sizeInBytes());
                if (WebPDecode(mapped, std::size_t(file.size()), &config) == VP8_STATUS_OK) {
                    image = std::move(scaled);
                }
                WebPFreeDecBuffer(&config.output);
            }
        }
    }
    if (image.isNull()) {
        if (!prepare(request, size, 24)) return invalid(format);
        const std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)>
            decoder(WebPAnimDecoderNew(&data, nullptr), WebPAnimDecoderDelete);
        if (!decoder) return invalid(format);
        uint8_t* pixels = nullptr;
        int timestamp = 0;
        for (int frame = 0; frame <= index; ++frame) {
            if (request.isCancelled() || !WebPAnimDecoderGetNext(decoder.get(), &pixels, &timestamp)) return invalid(format);
        }
        image = QImage(pixels, size.width(), size.height(), QImage::Format_RGBA8888).copy();
    }
    QColorSpace colorSpace;
    WebPChunkIterator chunk{};
    if (WebPDemuxGetChunk(demux.get(), "ICCP", 1, &chunk)) {
        colorSpace = QColorSpace::fromIccProfile(QByteArray::fromRawData(
            reinterpret_cast<const char*>(chunk.chunk.bytes), qsizetype(chunk.chunk.size)));
        WebPDemuxReleaseChunkIterator(&chunk);
    }
    if (QtImageDecoder::autoOrientationEnabled()) {
        WebPChunkIterator exifChunk{};
        if (WebPDemuxGetChunk(demux.get(), "EXIF", 1, &exifChunk)) {
            const uint16_t orientation = parseExifOrientation(exifChunk.chunk.bytes, exifChunk.chunk.size);
            WebPDemuxReleaseChunkIterator(&exifChunk);
            if (orientation > 1) {
                image = orientImage(std::move(image), orientation);
                if (orientation >= 5 && orientation <= 8) sourceSize.transpose();
            }
        }
    }
    if (colorSpace.isValid()) image.setColorSpace(colorSpace);
    return {std::move(image), count, format, {}, sourceSize};
}

bool writeWebp(QIODevice& file, const QImage& image) {
    const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull() || rgba.bytesPerLine() > INT_MAX) return false;
    uint8_t* data = nullptr;
    const auto size = WebPEncodeLosslessRGBA(rgba.constBits(), rgba.width(), rgba.height(),
                                            int(rgba.bytesPerLine()), &data);
    const std::unique_ptr<uint8_t, decltype(&WebPFree)> buffer(data, WebPFree);
    return size > 0 && file.write(reinterpret_cast<const char*>(data), qint64(size)) == qint64(size);
}
#endif

#ifdef LUMEN_MULTIFRAME_GIF_WRITE
bool writeGif(QIODevice& file, const QImage& image) {
    QImage indexed = image.convertToFormat(QImage::Format_Indexed8, Qt::ThresholdAlphaDither);
    if (indexed.isNull() || indexed.width() > 65535 || indexed.height() > 65535) return false;
    const auto palette = indexed.colorTable();
    int paletteSize = 2;
    while (paletteSize < palette.size()) paletteSize *= 2;
    std::array<GifColorType, 256> colors{};
    int transparent = NO_TRANSPARENT_COLOR;
    for (int i = 0; i < palette.size(); ++i) {
        const QRgb rgb = palette.at(i);
        colors[std::size_t(i)] = {GifByteType(qRed(rgb)), GifByteType(qGreen(rgb)), GifByteType(qBlue(rgb))};
        if (qAlpha(rgb) < 128 && transparent == NO_TRANSPARENT_COLOR) transparent = i;
    }
    using Map = std::unique_ptr<ColorMapObject, decltype(&GifFreeMapObject)>;
    const Map map(GifMakeMapObject(paletteSize, colors.data()), GifFreeMapObject);
    if (!map) return false;
    int error = 0;
    auto* gif = EGifOpen(&file, [](GifFileType* sink, const GifByteType* data, int length) -> int {
        return int(static_cast<QIODevice*>(sink->UserData)->write(reinterpret_cast<const char*>(data), length));
    }, &error);
    if (!gif) return false;
    EGifSetGifVersion(gif, true);
    bool okay = EGifPutScreenDesc(gif, indexed.width(), indexed.height(), map->BitsPerPixel, 0, map.get()) == GIF_OK;
    if (okay && transparent != NO_TRANSPARENT_COLOR) {
        const GraphicsControlBlock control{DISPOSAL_UNSPECIFIED, false, 0, transparent};
        GifByteType extension[4];
        EGifGCBToExtension(&control, extension);
        okay = EGifPutExtension(gif, GRAPHICS_EXT_FUNC_CODE, 4, extension) == GIF_OK;
    }
    okay = okay && EGifPutImageDesc(gif, 0, 0, indexed.width(), indexed.height(), false, nullptr) == GIF_OK;
    for (int row = 0; okay && row < indexed.height(); ++row) {
        auto* line = indexed.scanLine(row);
        if (transparent != NO_TRANSPARENT_COLOR) {
            for (int column = 0; column < indexed.width(); ++column)
                if (qAlpha(palette.at(line[column])) < 128) line[column] = GifByteType(transparent);
        }
        okay = EGifPutLine(gif, line, indexed.width()) == GIF_OK;
    }
    return EGifCloseFile(gif, &error) == GIF_OK && okay;
}
#endif

bool writeApng(QIODevice& file, const QImage& image) {
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG") || png.size() < 33) return false;
    // The generated PNG starts with the signature and IHDR, so the animation
    // metadata can precede its first IDAT without touching the pixel encoding.
    QByteArray chunks;
    appendPngChunk(chunks, "acTL", QByteArrayLiteral("\0\0\0\1\0\0\0\1"));
    QByteArray control(4, '\0');
    append32(control, quint32(image.width()));
    append32(control, quint32(image.height()));
    control.append(QByteArrayLiteral("\0\0\0\0\0\0\0\0\0\1\0\x64\0\0"));
    appendPngChunk(chunks, "fcTL", control);
    png.insert(33, chunks);
    return file.write(png) == png.size();
}

} // namespace

QStringList sequenceImageSuffixes() {
    QStringList suffixes{QStringLiteral("apng"), QStringLiteral("mpo")};
#ifdef LUMEN_MULTIFRAME_TIFF
    suffixes.append({QStringLiteral("tif"), QStringLiteral("tiff")});
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
    suffixes.append(QStringLiteral("webp"));
#endif
#ifdef LUMEN_MULTIFRAME_DICOM
    suffixes.append({QStringLiteral("dcm"), QStringLiteral("dicom")});
#endif
    return suffixes;
}

std::optional<SequenceImage> readSequenceImage(const DecodeRequest& request) {
    const auto suffix = QFileInfo(request.path).suffix().toLower();
    if (request.frameIndex.value_or(0) < 0) return invalid(suffix);
    if (suffix == QStringLiteral("png") || suffix == QStringLiteral("apng")) return readApng(request);
    if (suffix == QStringLiteral("mpo")) return readMpo(request);
#ifdef LUMEN_MULTIFRAME_TIFF
    if (suffix == QStringLiteral("tif") || suffix == QStringLiteral("tiff")) return readTiff(request);
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
    if (suffix == QStringLiteral("webp")) return readWebp(request);
#endif
#ifdef LUMEN_MULTIFRAME_DICOM
    if (isDicomFrameFormat(suffix)) return readDicomFrame(request, suffix);
#endif
    return std::nullopt;
}

bool canWriteSequenceImage(const QString& format) {
    if (format == QStringLiteral("apng")) return true;
#ifdef LUMEN_MULTIFRAME_TIFF
    if (format == QStringLiteral("tiff") || format == QStringLiteral("tif")) return true;
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
    if (format == QStringLiteral("webp")) return true;
#endif
#ifdef LUMEN_MULTIFRAME_GIF_WRITE
    if (format == QStringLiteral("gif")) return true;
#endif
    return false;
}

QString writeSequenceImage(QIODevice& file, const QImage& image, const QString& format) {
    bool okay = false;
    if (format == QStringLiteral("apng")) okay = writeApng(file, image);
#ifdef LUMEN_MULTIFRAME_TIFF
    else if (format == QStringLiteral("tiff") || format == QStringLiteral("tif")) okay = writeTiff(file, image);
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
    else if (format == QStringLiteral("webp")) okay = writeWebp(file, image);
#endif
#ifdef LUMEN_MULTIFRAME_GIF_WRITE
    else if (format == QStringLiteral("gif")) okay = writeGif(file, image);
#endif
    return okay ? QString{} : QStringLiteral("Could not encode the image as %1").arg(format.toUpper());
}

QString copyMpoFrame(QIODevice& output, const QString& path, int index) {
    const QString error = QStringLiteral("Could not extract the embedded JPEG frame");
    QFile file(path);
    const auto frame = mpoFrame(file, {path, DecodePurpose::Full, {}, {}, index});
    if (!frame || !frame->jpeg.startsWith("\xff\xd8") || !frame->jpeg.endsWith("\xff\xd9")) return error;
    // Strip the MP index and image attributes, which refer to the original
    // multi-picture file. The standalone JPEG keeps its compressed pixels.
    qsizetype start = 0;
    qsizetype marker = 2;
    while (marker + 4 <= frame->jpeg.size() && quint8(frame->jpeg.at(marker)) == 0xff) {
        const auto type = quint8(frame->jpeg.at(marker + 1));
        if (type == 0xda || type == 0xd9) break;
        if (type == 0xff) { ++marker; continue; }
        const auto length = qFromBigEndian<quint16>(frame->jpeg.data() + marker + 2);
        const qsizetype end = marker + 2 + length;
        if (length < 2 || end > frame->jpeg.size()) return error;
        if (type == 0xe2 && frame->jpeg.sliced(marker + 4, length - 2).startsWith(QByteArrayView("MPF\0", 4))) {
            if (output.write(frame->jpeg.data() + start, marker - start) != marker - start) return error;
            start = end;
        }
        marker = end;
    }
    const auto bytes = frame->jpeg.size() - start;
    return output.write(frame->jpeg.data() + start, bytes) == bytes ? QString{} : error;
}

} // namespace mvpview
