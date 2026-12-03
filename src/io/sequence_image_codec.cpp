#include "io/sequence_image_codec.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QTransform>
#include <QtEndian>

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

#ifdef LUMEN_MULTIFRAME_TIFF
#include <tiffio.h>
#endif
#ifdef LUMEN_MULTIFRAME_WEBP
#include <webp/demux.h>
#include <webp/encode.h>
#endif
#ifdef LUMEN_MULTIFRAME_GIF_WRITE
#include <gif_lib.h>
#endif

#include <algorithm>
#include <array>
#include <cstring>

namespace mvpview {
namespace {

SequenceImage invalid(const QString& format) {
    return {{}, 1, format, QStringLiteral("Could not decode the requested image frame")};
}

bool prepare(const DecodeRequest& request, QSize size, qsizetype bytesPerPixel) {
    return !size.isEmpty() && request.prepareAllocation(estimatedPixelBytes(size, bytesPerPixel));
}

constexpr QByteArrayView pngSignature("\x89PNG\r\n\x1a\n", 8);

quint32 read32(QByteArrayView bytes, qsizetype index = 0) {
    return qFromBigEndian<quint32>(bytes.data() + index);
}

void append32(QByteArray& bytes, quint32 value) {
    char buffer[4];
    qToBigEndian(value, buffer);
    bytes.append(buffer, sizeof buffer);
}

void appendPngChunk(QByteArray& png, QByteArrayView name, QByteArrayView bytes = {}) {
    append32(png, quint32(bytes.size()));
    const qsizetype start = png.size();
    png.append(name);
    png.append(bytes);
    append32(png, quint32(mz_crc32(0, reinterpret_cast<const unsigned char*>(png.constData() + start),
                                 std::size_t(name.size() + bytes.size()))));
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
    QByteArray framePng;
    QImage canvas;
    PngFrame frame;
    QSize canvasSize;
    int count = 0;
    int current = -1;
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
        auto checksum = mz_crc32(0, reinterpret_cast<const unsigned char*>(type.data()), 4);
        checksum = mz_crc32(checksum, reinterpret_cast<const unsigned char*>(data.constData()),
                           std::size_t(data.size()));
        if (quint32(checksum) != read32(crc)) break;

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
            QByteArray frameHeader = header;
            qToBigEndian(width, frameHeader.data());
            qToBigEndian(height, frameHeader.data() + 4);
            framePng = pngSignature.toByteArray();
            appendPngChunk(framePng, "IHDR", frameHeader);
            framePng.append(sharedChunks);
        } else if (type == "IDAT" || type == "fdAT") {
            if (current < 0 || (type == "fdAT" && (data.size() < 4 || read32(data) != sequence++)) ||
                framePng.size() + data.size() > chunkLimit) break;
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
    reader.setAutoTransform(true);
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
    switch (orientation) {
    case ORIENTATION_TOPRIGHT: return image.flipped(Qt::Horizontal);
    case ORIENTATION_BOTRIGHT: return image.flipped(Qt::Horizontal | Qt::Vertical);
    case ORIENTATION_BOTLEFT: return image.flipped(Qt::Vertical);
    case ORIENTATION_LEFTTOP: return image.flipped(Qt::Vertical).transformed(QTransform().rotate(90));
    case ORIENTATION_RIGHTTOP: return image.transformed(QTransform().rotate(90));
    case ORIENTATION_RIGHTBOT: return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(90));
    case ORIENTATION_LEFTBOT: return image.transformed(QTransform().rotate(270));
    default: return image;
    }
}

SequenceImage readTiff(const DecodeRequest& request) {
    const QString format = QFileInfo(request.path).suffix().toLower();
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
    if (index >= pages.size() || !TIFFSetDirectory(tiff.get(), pages.at(index))) return invalid(format);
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
    if (width > INT_MAX || height > INT_MAX || !prepare(request, QSize(int(width), int(height)), 24))
        return invalid(format);
    const QSize size{int(width), int(height)};
    QImage image;
    const bool gray = (photo == PHOTOMETRIC_MINISBLACK || photo == PHOTOMETRIC_MINISWHITE) && sampleCount == 1;
    if (bits == 16 && sampleFormat == SAMPLEFORMAT_UINT &&
        interleave == PLANARCONFIG_CONTIG && (gray || (photo == PHOTOMETRIC_RGB && sampleCount >= 3))) {
        const bool tiled = TIFFIsTiled(tiff.get());
        uint32_t blockWidth = width, blockHeight = 1;
        if (tiled && (!TIFFGetField(tiff.get(), TIFFTAG_TILEWIDTH, &blockWidth) ||
                      !TIFFGetField(tiff.get(), TIFFTAG_TILELENGTH, &blockHeight))) return invalid(format);
        const auto blockBytes = tiled ? TIFFTileSize(tiff.get()) : TIFFScanlineSize(tiff.get());
        const quint64 rowSamples = quint64(blockWidth) * sampleCount;
        if (!blockWidth || !blockHeight || blockWidth > INT_MAX || blockHeight > INT_MAX ||
            blockBytes <= 0 || rowSamples * 2 > quint64(blockBytes) / blockHeight ||
            !request.prepareAllocation(addedAllocationBytes(estimatedPixelBytes(size, 24), blockBytes)))
            return invalid(format);
        uint16_t extras = 0;
        uint16_t* extraTypes = nullptr;
        TIFFGetField(tiff.get(), TIFFTAG_EXTRASAMPLES, &extras, &extraTypes);
        const bool alpha = !gray && sampleCount >= 4 && extras > 0 &&
            (extraTypes[0] == EXTRASAMPLE_UNASSALPHA || extraTypes[0] == EXTRASAMPLE_ASSOCALPHA);
        image = QImage(size, gray ? QImage::Format_Grayscale16 :
            alpha && extraTypes[0] == EXTRASAMPLE_ASSOCALPHA ? QImage::Format_RGBA64_Premultiplied
                                                            : QImage::Format_RGBA64);
        if (image.isNull()) return invalid(format);
        QByteArray block(blockBytes, Qt::Uninitialized);
        for (uint32_t y = 0; y < height; y += blockHeight) {
            for (uint32_t x = 0; x < width; x += blockWidth) {
                if (request.isCancelled()) return invalid(format);
                if (tiled ? TIFFReadTile(tiff.get(), block.data(), x, y, 0, 0) < tmsize_t(rowSamples * 2 * blockHeight)
                          : TIFFReadScanline(tiff.get(), block.data(), y) < 0) return invalid(format);
                for (uint32_t row = 0; row < std::min(blockHeight, height - y); ++row) {
                    const auto* from = reinterpret_cast<const quint16*>(block.constData()) + rowSamples * row;
                    auto* to = reinterpret_cast<quint16*>(image.scanLine(int(y + row))) + qsizetype(x) * (gray ? 1 : 4);
                    for (uint32_t column = 0; column < std::min(blockWidth, width - x); ++column, from += sampleCount) {
                        if (gray) *to++ = photo == PHOTOMETRIC_MINISWHITE ? quint16(65535 - *from) : *from;
                        else {
                            *to++ = from[0];
                            *to++ = from[1];
                            *to++ = from[2];
                            *to++ = alpha ? from[3] : 65535;
                        }
                    }
                }
            }
        }
        image = orientTiff(std::move(image), orientation);
    } else {
        if (bits > 8) {
            QImageReader reader(request.path, "tiff");
            reader.setAutoTransform(true);
            if (!reader.jumpToImage(int(pages.at(index)))) return invalid(format);
            image = reader.read();
        } else {
            image = QImage(size, QImage::Format_RGBA8888_Premultiplied);
            // Let Qt apply transposed EXIF orientations after libtiff assembles the raster.
            if (orientation >= ORIENTATION_LEFTTOP &&
                !TIFFSetField(tiff.get(), TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT)) return invalid(format);
            if (image.isNull() || !TIFFReadRGBAImageOriented(tiff.get(), width, height,
                    reinterpret_cast<uint32_t*>(image.bits()), ORIENTATION_TOPLEFT, 1)) return invalid(format);
            if (orientation >= ORIENTATION_LEFTTOP) image = orientTiff(std::move(image), orientation);
        }
    }
    uint32_t profileSize = 0;
    void* profile = nullptr;
    if (TIFFGetField(tiff.get(), TIFFTAG_ICCPROFILE, &profileSize, &profile) && profile)
        image.setColorSpace(QColorSpace::fromIccProfile(QByteArray(static_cast<const char*>(profile), profileSize)));
    return {std::move(image), int(pages.size()), format, {}};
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
    if (index >= count || !prepare(request, size, 24)) return invalid(format);
    const std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)>
        decoder(WebPAnimDecoderNew(&data, nullptr), WebPAnimDecoderDelete);
    if (!decoder) return invalid(format);
    uint8_t* pixels = nullptr;
    int timestamp = 0;
    for (int frame = 0; frame <= index; ++frame) {
        if (request.isCancelled() || !WebPAnimDecoderGetNext(decoder.get(), &pixels, &timestamp)) return invalid(format);
    }
    QImage image = QImage(pixels, size.width(), size.height(), QImage::Format_RGBA8888).copy();
    WebPChunkIterator chunk{};
    if (WebPDemuxGetChunk(demux.get(), "ICCP", 1, &chunk)) {
        image.setColorSpace(QColorSpace::fromIccProfile(QByteArray::fromRawData(
            reinterpret_cast<const char*>(chunk.chunk.bytes), qsizetype(chunk.chunk.size))));
        WebPDemuxReleaseChunkIterator(&chunk);
    }
    return {std::move(image), count, format, {}};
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
    if (!image.save(&buffer, "PNG") || png.size() < 33) return false;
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
#ifdef LUMEN_MULTIFRAME_HEIF
    suffixes.append({QStringLiteral("heif"), QStringLiteral("heic"), QStringLiteral("heifs"),
                     QStringLiteral("heics"), QStringLiteral("avif"), QStringLiteral("avifs")});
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
#ifdef LUMEN_MULTIFRAME_HEIF
    for (const auto& format : {QStringLiteral("heif"), QStringLiteral("heic"), QStringLiteral("avif")}) {
        if (suffix == format || suffix == format + QLatin1Char('s')) return readHeifFrame(request, format);
    }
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
#ifdef LUMEN_MULTIFRAME_HEIF
    if (canWriteHeifFrame(format)) return true;
#endif
#ifdef LUMEN_MULTIFRAME_DICOM
    if (isDicomFrameFormat(format)) return true;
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
#ifdef LUMEN_MULTIFRAME_HEIF
    else if (canWriteHeifFrame(format)) okay = writeHeifFrame(file, image, format);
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
