#include "io/qt_image_decoder.h"
#include "io/sequence_image_codec.h"
#include "io/supported_image_formats.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QTemporaryDir>
#include <tiffio.h>

#include <memory>

namespace {

using namespace mvpview;

template<typename Channel>
bool writePage(TIFF* tiff, int width, int height, uint16_t orientation) {
    const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    if (!TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, uint32_t(width)) ||
        !TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, uint32_t(height)) ||
        !TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, uint32_t(1)) ||
        !TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 4) ||
        !TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, int(sizeof(Channel) * 8)) ||
        !TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
        !TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) ||
        !TIFFSetField(tiff, TIFFTAG_ORIENTATION, int(orientation)) ||
        !TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_LZW) ||
        !TIFFSetField(tiff, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL) ||
        !TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &alpha))
        return false;
    QList<Channel> row(width * 4);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            row[4 * x] = Channel(x + 59);
            row[4 * x + 1] = Channel(y + 123);
            row[4 * x + 2] = Channel(sizeof(Channel) == 1 ? 41 : 41001);
            row[4 * x + 3] = Channel(1);
        }
        if (TIFFWriteScanline(tiff, row.data(), uint32_t(y)) < 0) return false;
    }
    return TIFFWriteDirectory(tiff) == 1;
}

bool verifyViewport(const QTemporaryDir& directory, bool tiled) {
    constexpr int width = 4117, height = 4097;
    constexpr int tileWidth = 128, tileHeight = 64;
    const auto path = directory.filePath(tiled ? "tiled.tiff" : "stripped.tif");
#ifdef Q_OS_WIN
    auto* opened = TIFFOpenW(path.toStdWString().c_str(), "w8");
#else
    auto* opened = TIFFOpen(QFile::encodeName(path).constData(), "w8");
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(opened, TIFFClose);
    const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    if (!tiff || !TIFFSetField(opened, TIFFTAG_IMAGEWIDTH, uint32_t(width)) ||
        !TIFFSetField(opened, TIFFTAG_IMAGELENGTH, uint32_t(height)) ||
        !TIFFSetField(opened, TIFFTAG_SAMPLESPERPIXEL, 4) ||
        !TIFFSetField(opened, TIFFTAG_BITSPERSAMPLE, 8) ||
        !TIFFSetField(opened, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
        !TIFFSetField(opened, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) ||
        !TIFFSetField(opened, TIFFTAG_COMPRESSION, COMPRESSION_LZW) ||
        !TIFFSetField(opened, TIFFTAG_EXTRASAMPLES, 1, &alpha) ||
        !TIFFSetField(opened, TIFFTAG_ORIENTATION, tiled ? ORIENTATION_RIGHTTOP : ORIENTATION_TOPLEFT))
        return false;
    const auto fillPixel = [](uchar* p, int x, int y) {
        p[0] = uchar(x);
        p[1] = uchar(y);
        p[2] = uchar(x ^ y);
        p[3] = uchar(1 + x % 255);
    };
    if (tiled) {
        if (!TIFFSetField(opened, TIFFTAG_TILEWIDTH, uint32_t(tileWidth)) ||
            !TIFFSetField(opened, TIFFTAG_TILELENGTH, uint32_t(tileHeight))) return false;
        QByteArray pixels(tileWidth * tileHeight * 4, Qt::Uninitialized);
        for (int top = 0; top < height; top += tileHeight) {
            for (int left = 0; left < width; left += tileWidth) {
                auto* dst = reinterpret_cast<uchar*>(pixels.data());
                for (int y = 0; y < tileHeight; ++y)
                    for (int x = 0; x < tileWidth; ++x, dst += 4)
                        fillPixel(dst, left + x, top + y);
                if (TIFFWriteTile(opened, pixels.data(), uint32_t(left), uint32_t(top), 0, 0) < 0)
                    return false;
            }
        }
    } else {
        if (!TIFFSetField(opened, TIFFTAG_ROWSPERSTRIP, uint32_t(11))) return false;
        QByteArray row(width * 4, Qt::Uninitialized);
        for (int y = 0; y < height; ++y) {
            auto* dst = reinterpret_cast<uchar*>(row.data());
            for (int x = 0; x < width; ++x, dst += 4) fillPixel(dst, x, y);
            if (TIFFWriteScanline(opened, row.data(), uint32_t(y)) < 0) return false;
        }
    }
    if (!TIFFWriteDirectory(opened)) return false;
    tiff.reset();

    QtImageDecoder decoder;
    const auto preview = decoder.decode({path, DecodePurpose::Preview, {128, 128}});
    const auto dims = tiled ? QSize(height, width) : QSize(width, height);
    if (!preview.frame || !preview.frame->mappedPixels.tiles ||
        preview.frame->metadata.sourceSize != dims || preview.frame->descriptor.size.width() > 128) {
        qWarning() << "Large TIFF preview" << tiled << preview.error
                   << (preview.frame ? preview.frame->metadata.sourceSize : QSize{})
                   << (preview.frame ? preview.frame->descriptor.size : QSize{})
                   << (preview.frame && bool(preview.frame->mappedPixels.tiles));
        return false;
    }
    const auto& raster = preview.frame->mappedPixels.tiles;
    const QRect region(dims.width() - 195, dims.height() - 183, 195, 183);
    const auto tile = raster->read(region, region.size());
    if (tile.isNull()) {
        qWarning() << "TIFF region could not be read" << tiled << region;
        return false;
    }
    for (int y = 0; y < tile.height(); ++y) {
        for (int x = 0; x < tile.width(); ++x) {
            const QPoint point = region.topLeft() + QPoint(x, y);
            const int sx = tiled ? point.y() : point.x();
            const int sy = tiled ? height - 1 - point.x() : point.y();
            uchar pixel[4];
            fillPixel(pixel, sx, sy);
            const QColor expected(pixel[0], pixel[1], pixel[2], pixel[3]);
            if (tile.pixelColor(x, y) != expected || (x % 37 == 0 && raster->pixel(point) != expected)) {
                qWarning() << "TIFF sample differs" << tiled << point << expected
                           << tile.pixelColor(x, y) << raster->pixel(point);
                return false;
            }
        }
    }
    return true;
}

bool verifyGrayscaleAlphaViewport(const QTemporaryDir& directory) {
    // 4117x4097 RGBA8888 output exceeds the 64 MiB viewport threshold and exercises
    // 2-channel Grayscale+Alpha (layout_.gray && layout_.alpha -> 4-channel RGBA target).
    constexpr int width = 4117, height = 4097;
    const auto path = directory.filePath("gray-alpha.tif");
#ifdef Q_OS_WIN
    auto* opened = TIFFOpenW(path.toStdWString().c_str(), "w8");
#else
    auto* opened = TIFFOpen(QFile::encodeName(path).constData(), "w8");
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(opened, TIFFClose);
    const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    if (!tiff || !TIFFSetField(opened, TIFFTAG_IMAGEWIDTH, uint32_t(width)) ||
        !TIFFSetField(opened, TIFFTAG_IMAGELENGTH, uint32_t(height)) ||
        !TIFFSetField(opened, TIFFTAG_ROWSPERSTRIP, uint32_t(16)) ||
        !TIFFSetField(opened, TIFFTAG_SAMPLESPERPIXEL, 2) ||
        !TIFFSetField(opened, TIFFTAG_BITSPERSAMPLE, 8) ||
        !TIFFSetField(opened, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
        !TIFFSetField(opened, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) ||
        !TIFFSetField(opened, TIFFTAG_COMPRESSION, COMPRESSION_LZW) ||
        !TIFFSetField(opened, TIFFTAG_EXTRASAMPLES, 1, &alpha))
        return false;
    QByteArray row(width * 2, Qt::Uninitialized);
    for (int y = 0; y < height; ++y) {
        auto* dst = reinterpret_cast<uchar*>(row.data());
        for (int x = 0; x < width; ++x, dst += 2) {
            dst[0] = uchar((x + y * 3) & 255);
            dst[1] = uchar(1 + ((x ^ y) % 255));
        }
        if (TIFFWriteScanline(opened, row.data(), uint32_t(y)) < 0) return false;
    }
    if (!TIFFWriteDirectory(opened)) return false;
    tiff.reset();

    QtImageDecoder decoder;
    const auto preview = decoder.decode({path, DecodePurpose::Preview, {128, 128}});
    if (!preview.frame || !preview.frame->mappedPixels.tiles ||
        preview.frame->metadata.sourceSize != QSize(width, height)) {
        qWarning() << "Large Grayscale+Alpha TIFF preview failed" << preview.error;
        return false;
    }
    const auto& raster = preview.frame->mappedPixels.tiles;
    const QRect region(width - 131, height - 97, 131, 97);
    const auto tile = raster->read(region, region.size());
    if (tile.isNull() || tile.size() != region.size()) return false;
    for (int y = 0; y < tile.height(); ++y) {
        for (int x = 0; x < tile.width(); ++x) {
            const int sx = region.left() + x;
            const int sy = region.top() + y;
            const uchar gray = uchar((sx + sy * 3) & 255);
            const uchar a = uchar(1 + ((sx ^ sy) % 255));
            const QColor expected(gray, gray, gray, a);
            if (tile.pixelColor(x, y) != expected) {
                qWarning() << "Grayscale+Alpha TIFF pixel mismatch at" << QPoint(sx, sy)
                           << expected << tile.pixelColor(x, y);
                return false;
            }
        }
    }
    const auto scaled = raster->read(region, QSize(65, 49));
    return !scaled.isNull() && scaled.size() == QSize(65, 49);
}

bool verify() {
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    const QString path = directory.filePath("fixture.tif");
#ifdef Q_OS_WIN
    auto* opened = TIFFOpenW(path.toStdWString().c_str(), "w");
#else
    auto* opened = TIFFOpen(QFile::encodeName(path).constData(), "w");
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(opened, TIFFClose);
    if (!tiff || !writePage<quint8>(tiff.get(), 91, 64, ORIENTATION_TOPLEFT) ||
        !writePage<quint16>(tiff.get(), 91, 64, ORIENTATION_RIGHTTOP)) return false;
    tiff.reset();
    const QString alias = directory.filePath("fixture.TIFF");
    if (!QFile::copy(path, alias) || !hasSupportedImageSuffix(path) || !hasSupportedImageSuffix(alias))
        return false;

    QtImageDecoder decoder;
    const auto preview = decoder.decode({path, DecodePurpose::Preview, {19, 19}});
    if (!preview.frame || preview.frame->frameCount != 2 ||
        preview.frame->metadata.sourceSize != QSize(91, 64) ||
        preview.frame->descriptor.size != QSize(19, 13)) {
        qWarning() << "TIFF preview did not preserve source dimensions or page count";
        return false;
    }
    const auto first = decoder.decode({alias, DecodePurpose::Full});
    const auto second = decoder.decode({alias, DecodePurpose::Full, {}, {}, 1});
    const auto missing = decoder.decode({path, DecodePurpose::Full, {}, {}, 2});
    if (!first.frame || !second.frame || missing.frame ||
        first.frame->qImage()->pixelColor(17, 29) != QColor(76, 152, 41, 1) ||
        second.frame->qImage()->size() != QSize(64, 91) ||
        second.frame->qImage()->pixelColor(34, 17).rgba64() != QRgba64::fromRgba64(76, 152, 41001, 1)) {
        qWarning() << "TIFF native samples or page orientation changed";
        return false;
    }
    if (!verifyViewport(directory, false) || !verifyViewport(directory, true) ||
        !verifyGrayscaleAlphaViewport(directory)) {
        qWarning() << "TIFF viewport failed on an edge strip, rotated tile, or grayscale+alpha image";
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    return verify() ? 0 : 1;
}
