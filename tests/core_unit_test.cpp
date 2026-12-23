#include "core/bayer_image_renderer.h"
#include "core/comparison_pixel_probe.h"
#include "core/decode_options.h"
#include "core/display_histogram.h"
#include "core/format_registry.h"
#include "core/image_orientation.h"
#include "core/nominal_gpu_bytes.h"
#include "core/platform_path.h"
#include "core/raw_image_parameters.h"
#include "core/raw_plane_access.h"
#include "core/sync_group.h"
#include "core/view_state.h"
#include "core/weighted_lru_cache.h"

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QString>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testFormatRegistry() {
    require(!FormatRegistry::cameraRawSuffixes().isEmpty(), "cameraRawSuffixes should not be empty");
    require(FormatRegistry::isCameraRawSuffix(QStringLiteral("dng")), "dng must be camera RAW");
    require(FormatRegistry::isCameraRawSuffix(QStringLiteral("CR3")), "CR3 must be case-insensitive");
    require(FormatRegistry::isJxlExrSuffix(QStringLiteral("jxl")), "jxl must be JXL/EXR");
    require(FormatRegistry::isJxlExrSuffix(QStringLiteral("EXR")), "EXR must be JXL/EXR");
    require(FormatRegistry::isRawBufferSuffix(QStringLiteral("rkraw")), "rkraw must be raw buffer");

    // Strict editable whitelist check
    require(FormatRegistry::isEditableSuffix(QStringLiteral("jpg")), "jpg must be editable");
    require(FormatRegistry::isEditableSuffix(QStringLiteral("png")), "png must be editable");
    require(FormatRegistry::isEditableSuffix(QStringLiteral("dib")), "dib must be editable");
    require(FormatRegistry::isEditableSuffix(QStringLiteral("yuv")), "yuv must be editable");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("dng")), "dng must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("exr")), "exr must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("gif")), "gif must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("webp")), "webp must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("tiff")), "tiff must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("mpo")), "mpo must be read-only");
    require(!FormatRegistry::isEditableSuffix(QStringLiteral("dcm")), "dcm must be read-only");

    require(FormatRegistry::canonicalQtFormat(QStringLiteral("dib")) == "bmp", "dib -> bmp");
    require(FormatRegistry::canonicalQtFormat(QStringLiteral("jpg")) == "jpeg", "jpg -> jpeg");
    require(FormatRegistry::classifySuffix(QStringLiteral("arw")) == ImageFormatCategory::Raw, "arw -> Raw");
    require(FormatRegistry::classifySuffix(QStringLiteral("yuv")) == ImageFormatCategory::Yuv, "yuv -> Yuv");
    require(FormatRegistry::classifySuffix(QStringLiteral("exr")) == ImageFormatCategory::Hdr, "exr -> Hdr");
    require(FormatRegistry::classifySuffix(QStringLiteral("png")) == ImageFormatCategory::Standard, "png -> Standard");
    require(FormatRegistry::suffixFromPath(QStringLiteral("/a/b/photo.JPEG")) == QStringLiteral("jpeg"),
            "suffixFromPath extracts lowercase extension");

    const QByteArray pngMagic("\x89PNG\r\n\x1a\n", 8);
    const QByteArray jpgMagic("\xFF\xD8\xFF\xE0", 4);
    const QByteArray exrMagic("\x76\x2F\x31\x01", 4);
    const QByteArray jxlMagic("\xFF\x0A\x00\x00", 4);
    require(FormatRegistry::detectMagicSuffix(pngMagic) == QStringLiteral("png"), "PNG magic");
    require(FormatRegistry::detectMagicSuffix(jpgMagic) == QStringLiteral("jpg"), "JPEG magic");
    require(FormatRegistry::detectMagicSuffix(exrMagic) == QStringLiteral("exr"), "EXR magic");
    require(FormatRegistry::detectMagicSuffix(jxlMagic) == QStringLiteral("jxl"), "JXL magic");
}

void testDecodeOptions() {
    const auto original = DecodeOptions::current();
    DecodeOptions::setAutoOrientationEnabled(false);
    DecodeOptions::setPreserveHighBitDepth(false);
    DecodeOptions::setColorManagementEnabled(false);
    const auto updated = DecodeOptions::current();
    require(!updated.autoOrientation && !updated.preserveHighBitDepth &&
                !updated.colorManagementEnabled,
            "DecodeOptions snapshot must reflect updated flags");
    DecodeOptions::setAutoOrientationEnabled(original.autoOrientation);
    DecodeOptions::setPreserveHighBitDepth(original.preserveHighBitDepth);
    DecodeOptions::setColorManagementEnabled(original.colorManagementEnabled);
}

void testPlatformPath() {
    require(PlatformPath::isPathInside(QStringLiteral("/tmp/a/b"), QStringLiteral("/tmp/a")),
            "child path must be inside ancestor");
    require(!PlatformPath::isPathInside(QStringLiteral("/tmp/ab"), QStringLiteral("/tmp/a")),
            "sibling prefix must not be inside ancestor");
    const QStringList rel =
        PlatformPath::relativePathSegments(QStringLiteral("/root/a/b/c"), QStringLiteral("/root"));
    require(rel == QStringList({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}),
            "relativePathSegments must return nested segments");
    // 80 Chinese characters = 240 UTF-8 bytes > 215 safe limit
    const QString longCjk(80, QChar(0x4E2D));
    require(longCjk.toUtf8().size() > PlatformPath::kMaximumPortableFileNameUtf8Bytes,
            "80 CJK chars exceed safe UTF-8 filename limit");
    const QString longWin = QStringLiteral("C:/") + QString(250, QLatin1Char('a')) + QStringLiteral(".jpg");
    require(PlatformPath::formatWin32LongPath(longWin).startsWith(QStringLiteral("\\\\?\\")),
            "long Windows path must receive \\\\?\\ prefix");
}

void testViewStateAndSyncGroup() {
    const double fit = ViewTransform::fitScale(QSize(1600, 1200), QSize(800, 600));
    require(std::abs(fit - 0.5) < 1e-6, "fitScale computes 0.5");

    ViewState view;
    view.pixelsPerImagePixel = fit;
    view.fitMode = FitMode::Fit;

    // Zero pan delta must keep Fit mode (OPT-029)
    const ViewState zeroPanned = ViewTransform::panBy(view, QPointF(0.0, 0.0), QSize(1600, 1200));
    require(zeroPanned.fitMode == FitMode::Fit, "zero pan must not switch to Manual");

    const ViewState zoomed =
        ViewTransform::zoomAt(view, 1.0, QPointF(400, 300), QSizeF(800, 600), QSize(1600, 1200));
    require(zoomed.fitMode == FitMode::Manual, "zoom switches to Manual");
    require(std::abs(zoomed.pixelsPerImagePixel - 1.0) < 1e-6, "zoom reaches 1.0");

    SyncGroup group;
    group.setZoomSynchronized(true);
    group.setPanSynchronized(true);
    const ViewState synced = group.synchronizedState(zoomed, view);
    require(std::abs(synced.pixelsPerImagePixel - 1.0) < 1e-6, "SyncGroup synchronizes zoom");
}

void testRawParametersAndBayerRenderer() {
    RawImageParameters params;
    params.format = RawPixelFormat::Raw16;
    params.size = QSize(4, 4);
    params.validBitsOverride = 12;
    params.bayerPattern = BayerPattern::RGGB;
    params.blackLevel = 0;
    params.whiteLevel = 4095;
    require(params.validBits() == 12, "validBits should be 12");
    require(params.hasValidDisplayTransform(), "valid display transform expected");

    RawImageParameters invalid = params;
    invalid.blackLevel = 4095;
    invalid.whiteLevel = 4095;
    require(!invalid.hasValidDisplayTransform(), "blackLevel >= whiteLevel must be invalid");

    // Truncated byte buffer must return null QImage instead of crashing (OPT-004)
    const QImage bad = renderBayerImage(QByteArray(4, '\0'), params);
    require(bad.isNull(), "truncated Bayer buffer must fail safely");

    // Valid 4x4 Raw16 buffer (32 bytes)
    QByteArray validBytes(32, '\0');
    auto* pixels = reinterpret_cast<std::uint16_t*>(validBytes.data());
    for (int i = 0; i < 16; ++i) pixels[i] = 2048;
    const QImage rendered = renderBayerImage(validBytes, params);
    require(!rendered.isNull() && rendered.size() == QSize(4, 4),
            "valid 4x4 Bayer buffer must render 4x4 image");
    params.validBitsOverride = 16;
    params.whiteLevel = 65535;
    params.demosaic = true;
    for (int level : {0, 1, 4, 7, 8, 12, 127, 1023, 1024, 1025}) {
        std::fill_n(pixels, 16, static_cast<quint16>(level));
        const auto dark = renderBayerImage(validBytes, params);
        const int expected = qRound(255 * std::pow(level / 65535.0, 1.0 / params.displayGamma));
        require(std::abs(qRed(dark.pixel(1, 1)) - expected) <= 1, "Bayer shadow precision");
    }
}

void testTextureBudget() {
    require(nominalTextureBytes({5, 3}, 4, 1, true) == (15 + 2 + 1) * 4, "odd mip chain");
    require(nominalTextureBytes({1, 4}, 4, 1, true) == 28, "thin mip chain");
    require(nominalTextureBytes({5, 3}, 4, 2, false) == 120, "multisample texture");
    require(nominalTextureBytes({INT_MAX, INT_MAX}, 8, 1, true) ==
            std::numeric_limits<qsizetype>::max(), "texture budget overflow");
}

void testImageOrientation() {
    QImage src(3, 2, QImage::Format_RGBA8888);
    src.fill(Qt::black);
    src.setPixelColor(0, 0, Qt::red);
    src.setPixelColor(2, 1, Qt::blue);

    require(!exifOrientationSwapsAxes(1) && !exifOrientationSwapsAxes(4), "1..4 do not swap axes");
    require(exifOrientationSwapsAxes(5) && exifOrientationSwapsAxes(8), "5..8 swap axes");

    const QImage rot90 = applyExifOrientation(src, 6);
    require(rot90.size() == QSize(2, 3), "EXIF 6 rotates 90 CW -> 2x3");
    require(rot90.pixelColor(1, 0) == Qt::red, "EXIF 6 moves (0,0) to (1,0)");

    const QImage rot180 = applyExifOrientation(src, 3);
    require(rot180.size() == QSize(3, 2), "EXIF 3 keeps 3x2");
    require(rot180.pixelColor(2, 1) == Qt::red, "EXIF 3 moves (0,0) to (2,1)");
}

void testHistogramAndPixelProbe() {
    QImage img(64, 64, QImage::Format_RGBA8888);
    img.fill(QColor(200, 100, 50, 255));
    ImageFrame frame;
    frame.descriptor.size = img.size();
    frame.descriptor.validBits = 8;
    frame.storage = img;

    const auto sample = ComparisonPixelProbe::sampleAtDisplayPixel(frame, QPoint(10, 10));
    require(sample.valid, "in-bounds pixel probe must succeed");
    require(sample.displayColor.red() == 200 && sample.displayColor.green() == 100 &&
                sample.displayColor.blue() == 50,
            "pixel probe must report R=200 G=100 B=50");

    const auto oob = ComparisonPixelProbe::sampleAtDisplayPixel(frame, QPoint(100, 100));
    require(!oob.valid, "out-of-bounds pixel probe must be invalid");

    const auto hist = DisplayHistogramAnalyzer::analyzeRegion(
        frame, QRectF(0.0, 0.0, 1.0, 1.0), DisplayHistogramAnalyzer::kDefaultMaximumSamples,
        [] { return false; });
    require(hist.isValid() && hist.sampledPixelCount > 0, "DisplayHistogram must analyze valid frame");
    require(hist.red.bins.size() == 256 && hist.red.bins[200] > 0, "red peak at bin 200");
    require(hist.green.bins[100] > 0 && hist.blue.bins[50] > 0,
            "green/blue peaks match fill color");
}

void testWeightedLruCache() {
    WeightedLruCache<int> cache(100);
    cache.put(QStringLiteral("a"), std::make_shared<const int>(1), 60);
    cache.put(QStringLiteral("b"), std::make_shared<const int>(2), 60);
    require(!cache.contains(QStringLiteral("a")), "LRU should evict 'a' when exceeding 100 bytes");
    require(cache.contains(QStringLiteral("b")) && cache.cost() == 60,
            "'b' should remain with exact 60-byte weight");
    // Over-budget put for existing key must erase stale value (OPT-010)
    cache.put(QStringLiteral("b"), std::make_shared<const int>(3), 200);
    require(!cache.contains(QStringLiteral("b")) && cache.cost() == 0,
            "oversized put must evict old key");
}

} // namespace

int main() {
    try {
        testFormatRegistry();
        testDecodeOptions();
        testPlatformPath();
        testViewStateAndSyncGroup();
        testRawParametersAndBayerRenderer();
        testTextureBudget();
        testImageOrientation();
        testHistogramAndPixelProbe();
        testWeightedLruCache();
        std::cout << "core_unit_test: ALL PASSED\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "core_unit_test FAILED: " << e.what() << "\n";
        return 1;
    }
}
