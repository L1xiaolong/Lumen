#include "core/comparison_pixel_probe.h"
#include "core/display_histogram.h"
#include "io/png_preview_decoder.h"
#include "io/qt_image_decoder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>

using namespace mvpview;

namespace {

bool checkImage(const QString& path, QImage::Format format, int width = 1027) {
    // Cross a low decoder allocation limit without checking a giant fixture into the tree.
    QImage source(width, 519, format);
    const bool indexed = format == QImage::Format_Indexed8;
    if (indexed) source.setColorTable({qRgba(23, 45, 67, 0), qRgba(89, 11, 53, 149), qRgb(88, 44, 99)});
    for (int y = 0; y < source.height(); ++y) {
        auto* line = source.scanLine(y);
        for (int x = 0; x < source.width(); ++x) {
            if (indexed) line[x] = uchar((x + 2 * y) % 3);
            else reinterpret_cast<QRgba64*>(line)[x] =
                QRgba64::fromRgba64(static_cast<quint16>(x * 61),
                                    static_cast<quint16>(y * 119),
                                    static_cast<quint16>(x + y), 54321);
        }
    }
    if (!source.save(path)) return false;
    QtImageDecoder decoder;
    auto preview = decoder.decode({path, DecodePurpose::Preview, QSize(83, 60)});
    if (!preview.frame || preview.frame->mappedPixels.size() != source.size() ||
        preview.frame->descriptor.size.width() != 83) return false;

    auto full = decoder.decode({path, DecodePurpose::Full});
    if (!full.frame || !full.frame->qImage() || full.frame->qImage()->size() != source.size()) return false;
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            if (source.pixelColor(x, y).rgba64() != full.frame->qImage()->pixelColor(x, y).rgba64())
                return false;
    const QRect region(width - 92, 423, 92, 96);
    const QImage detail = pngViewport(preview.frame->mappedPixels, region, region.size());
    if (detail.size() != region.size()) return false;
    for (int y = 0; y < detail.height(); ++y) {
        for (int x = 0; x < detail.width(); ++x) {
            const auto point = region.topLeft() + QPoint(x, y);
            if (source.pixelColor(point).rgba64() != detail.pixelColor(x, y).rgba64()) return false;
        }
    }

    const auto probe = ComparisonPixelProbe::sampleAtLogicalPixel(
        *preview.frame, region.center(), source.size());
    if (!probe.valid || probe.displayColor.rgba64() != source.pixelColor(region.center()).rgba64())
        return false;
    const auto histogram = DisplayHistogramAnalyzer::analyze(*preview.frame, 1000);
    if (!histogram.isValid() || histogram.logicalSize != source.size()) return false;
    auto thumbnail = decoder.decode({path, DecodePurpose::Thumbnail, QSize(32, 32)});
    if (!thumbnail.frame || !thumbnail.frame->mappedPixels.isNull()) return false;

    if (width > 4096 && preview.frame->transientPng) {
        // Reopen without a resident raster. A cached overview must not count as native detail.
        full.frame.reset();
        preview.frame.reset();
        auto reopened = decoder.decode({path, DecodePurpose::Preview, QSize(83, 60)});
        if (!reopened.frame || !reopened.frame->needsPngDetail()) return false;
        const auto pending = ComparisonPixelProbe::sampleAtLogicalPixel(
            *reopened.frame, region.center(), source.size());
        if (!pending.sourceSamplesPending) return false;
        full = decoder.decode({path, DecodePurpose::Full});
        const auto ready = withPngDetail(reopened.frame, full.frame);
        if (!ready || ready->needsPngDetail() || ready->descriptor.size.width() != 83 ||
            ready->mappedPixels.pixelColor(region.center()) != source.pixelColor(region.center()))
            return false;
    }

    // A changed file must not hit the previous cache or expose an incomplete raster.
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite) || !file.resize(file.size() / 2)) return false;
    file.close();
    return !decoder.decode({path, DecodePurpose::Preview, QSize(83, 60)}).succeeded();
}

// Incompressible data exercises stored DEFLATE blocks, IDAT boundaries,
// ring-buffer wraparound and the raw fallback for an incompressible tile.
bool checkWindowBoundaries(const QString& path) {
    QImage source(5131, 1319, QImage::Format_Indexed8);
    for (int i = 0; i < 256; ++i) source.setColor(i, qRgba(i, 255 - i, 127, i));
    quint32 state = 12345;
    for (int y = 0; y < source.height(); ++y) {
        auto* row = source.scanLine(y);
        for (int x = 0; x < source.width(); ++x) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            row[x] = uchar(state);
        }
    }
    if (!source.save(path)) return false;
    QtImageDecoder decoder;
    const auto decoded = decoder.decode({path, DecodePurpose::Preview, QSize(400, 400)});
    if (!decoded.frame) return false;
    const auto& pixels = decoded.frame->mappedPixels;
    if (pixels.size() != source.size()) return false;
    for (int y = 0; y < source.height(); y += 103) {
        const QRect region(0, y, source.width(), std::min(103, source.height() - y));
        if (pngViewport(pixels, region, region.size()) !=
            source.copy(region).convertToFormat(QImage::Format_RGBA8888)) return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (root.isEmpty() || !QDir().mkpath(root)) return 1;
    QTemporaryDir directory(QDir(root).filePath("png-viewport-XXXXXX"));
    if (!directory.isValid()) return 1;
    app.setApplicationName(QDir(directory.path()).dirName());
    QImageReader::setAllocationLimit(1);
    const bool passed = checkWindowBoundaries(directory.filePath("windows.png")) &&
                        checkImage(directory.filePath("indexed.png"), QImage::Format_Indexed8) &&
                        checkImage(directory.filePath("aligned.png"), QImage::Format_Indexed8, 1028) &&
                        checkImage(directory.filePath("padded.png"), QImage::Format_Indexed8, 1029) &&
                        checkImage(directory.filePath("wide.png"), QImage::Format_Indexed8, 4110) &&
                        checkImage(directory.filePath("rgba64.png"), QImage::Format_RGBA64);
    return passed ? 0 : 1;
}
