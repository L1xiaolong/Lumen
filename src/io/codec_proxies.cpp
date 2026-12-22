#include "io/camera_raw_decoder.h"
#include "io/codec_plugin_abi.h"
#include "io/codec_plugin_loader.h"
#include "io/encoded_color_management.h"
#include "io/jxl_exr_decoder.h"
#include "io/jxl_native_metadata.h"
#include "io/metadata_reader.h"
#include "io/metadata_writer.h"
#include "io/qt_image_decoder.h"

#include <QColorSpace>
#include <QFileInfo>

#include <atomic>

namespace mvpview {
namespace {

std::atomic_bool gColorManagementEnabled{true};

QStringList cameraRawSuffixList() {
    return {QStringLiteral("dng"), QStringLiteral("cr2"), QStringLiteral("cr3"),
            QStringLiteral("crw"), QStringLiteral("nef"), QStringLiteral("nrw"),
            QStringLiteral("arw"), QStringLiteral("sr2"), QStringLiteral("srf"),
            QStringLiteral("raf"), QStringLiteral("rw2"), QStringLiteral("orf"),
            QStringLiteral("pef"), QStringLiteral("srw"), QStringLiteral("x3f"),
            QStringLiteral("rwl")};
}

bool hostReadJxlNativeMetadata(const QString& path, ImageMetadata& metadata) {
    const auto fn = reinterpret_cast<JxlReadNativeMetadataFn>(
        resolveCodecPluginSymbol("lumen_codec_jxl_exr", "lumen_jxl_read_native_metadata"));
    if (!fn) {
        metadata.metadataWarning = QStringLiteral("JPEG XL metadata plugin is unavailable");
        return true;
    }
    return fn(path, metadata);
}

const CodecHostApi* hostApi() {
    static const CodecHostApi api{
        &QtImageDecoder::autoOrientationEnabled,
        &QtImageDecoder::preserveHighBitDepth,
        &EncodedColorManagement::isEnabled,
        &currentDisplayColorSpace,
        static_cast<void (*)(QImage&, ImageMetadata&)>(&EncodedColorManagement::normalizeToDisplay),
        &hostReadJxlNativeMetadata,
    };
    return &api;
}

} // namespace

// --- CameraRawDecoder (lazy LibRaw plugin) ---

bool CameraRawDecoder::isAvailable() {
#if MVPVIEW_HAS_LIBRAW
    return true;
#else
    return false;
#endif
}

QStringList CameraRawDecoder::supportedSuffixes() {
    return isAvailable() ? cameraRawSuffixList() : QStringList{};
}

QString CameraRawDecoder::cacheIdentity() const {
#if MVPVIEW_HAS_LIBRAW
    return QStringLiteral("camera-raw-v11|libraw-%1|display-%2|orientation-%3|embedded-%4")
        .arg(QStringLiteral(MVPVIEW_LIBRAW_VERSION),
             displayColorSpaceKey(currentDisplayColorSpace()))
        .arg(QtImageDecoder::autoOrientationEnabled())
        .arg(EncodedColorManagement::isEnabled());
#else
    return QStringLiteral("camera-raw-disabled");
#endif
}

DecodeExecutionMode CameraRawDecoder::executionMode(const QString& path) const {
    return canDecode(path) ? DecodeExecutionMode::Serialized : DecodeExecutionMode::Parallel;
}

bool CameraRawDecoder::canDecode(const QString& path) const {
    return isAvailable() && cameraRawSuffixList().contains(QFileInfo(path).suffix().toLower());
}

DecodeResult CameraRawDecoder::decode(const DecodeRequest& request) const {
    if (!canDecode(request.path)) {
        return {{}, QStringLiteral("Camera RAW support is unavailable or the format is unsupported")};
    }
    const auto fn = reinterpret_cast<LibRawDecodeFn>(
        resolveCodecPluginSymbol("lumen_codec_libraw", "lumen_libraw_decode"));
    if (!fn) {
        return {{}, QStringLiteral("Could not load Camera RAW codec plugin")};
    }
    DecodeResult result;
    fn(hostApi(), request, &result);
    return result;
}

// --- JxlExrDecoder (lazy OpenEXR + libjxl plugin) ---

QStringList JxlExrDecoder::supportedSuffixes() {
    return {QStringLiteral("jxl"), QStringLiteral("exr")};
}

bool JxlExrDecoder::supportsPath(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QStringLiteral("jxl") || suffix == QStringLiteral("exr");
}

ExrHistogram JxlExrDecoder::analyzeExr(const QString& path, const std::function<bool()>& cancelled) {
    if (cancelled()) return {};
    const auto fn = reinterpret_cast<JxlExrAnalyzeExrFn>(
        resolveCodecPluginSymbol("lumen_codec_jxl_exr", "lumen_jxl_exr_analyze_exr"));
    ExrHistogram result;
    if (fn) fn(hostApi(), path, cancelled, &result);
    return result;
}

QString JxlExrDecoder::cacheIdentity() const {
    return QStringLiteral("jxl-exr-v2|jxl-%1|exr-%2|%3")
        .arg(QStringLiteral(MVPVIEW_JXL_VERSION),
             QStringLiteral(MVPVIEW_OPENEXR_VERSION),
             QtImageDecoder{}.cacheIdentity());
}

bool JxlExrDecoder::canDecode(const QString& path) const {
    return supportsPath(path);
}

DecodeResult JxlExrDecoder::decode(const DecodeRequest& request) const {
    if (request.isCancelled()) return {{}, QStringLiteral("Cancelled")};
    if (!canDecode(request.path)) return {{}, QStringLiteral("Unsupported image format")};
    const auto fn = reinterpret_cast<JxlExrDecodeFn>(
        resolveCodecPluginSymbol("lumen_codec_jxl_exr", "lumen_jxl_exr_decode"));
    if (!fn) {
        return {{}, QStringLiteral("Could not load JPEG XL / OpenEXR codec plugin")};
    }
    DecodeResult result;
    fn(hostApi(), request, &result);
    return result;
}

// --- MetadataReader / MetadataWriter (lazy Exiv2 plugin) ---

bool MetadataReader::isAvailable() {
#if MVPVIEW_HAS_EXIV2
    return true;
#else
    return false;
#endif
}

QString MetadataReader::version() {
#if MVPVIEW_HAS_EXIV2
    // Return the compile-time Exiv2 version without dlopening the metadata plugin.
    return QStringLiteral(MVPVIEW_EXIV2_VERSION);
#else
    return {};
#endif
}

void MetadataReader::enrich(const QString& path, ImageMetadata& metadata) {
    const auto fn = reinterpret_cast<Exiv2EnrichFn>(
        resolveCodecPluginSymbol("lumen_metadata_exiv2", "lumen_exiv2_enrich"));
    if (fn) {
        fn(hostApi(), path, metadata);
    } else {
        metadata.metadataWarning = QStringLiteral("Metadata plugin is unavailable");
    }
}

void MetadataReader::decodeJpegExifApp1(QByteArrayView payload, int& orientation,
                                        QByteArray& thumbnail) {
    if (payload.isEmpty()) return;
    const auto fn = reinterpret_cast<Exiv2DecodeApp1Fn>(
        resolveCodecPluginSymbol("lumen_metadata_exiv2", "lumen_exiv2_decode_jpeg_app1"));
    if (fn) {
        fn(payload, orientation, thumbnail);
    }
}

QString MetadataWriter::copyForImageTransform(const QString& sourcePath,
                                              QByteArray& encodedImage,
                                              const QSize& pixelSize) {
    const auto fn = reinterpret_cast<Exiv2CopyTransformFn>(
        resolveCodecPluginSymbol("lumen_metadata_exiv2", "lumen_exiv2_copy_transform"));
    if (!fn) {
        return QStringLiteral("Metadata plugin is unavailable");
    }
    QString result;
    fn(sourcePath, encodedImage, pixelSize, &result);
    return result;
}

// --- EncodedColorManagement (lazy LittleCMS2 plugin) ---

bool EncodedColorManagement::isAvailable() {
#if MVPVIEW_HAS_LCMS2
    return true;
#else
    return false;
#endif
}

bool EncodedColorManagement::isEnabled() {
    return gColorManagementEnabled.load(std::memory_order_relaxed);
}

void EncodedColorManagement::setEnabled(bool enabled) {
    gColorManagementEnabled.store(enabled, std::memory_order_relaxed);
}

QString EncodedColorManagement::version() {
#if MVPVIEW_HAS_LCMS2
    // Return the compile-time LittleCMS version without dlopening the color plugin
    // when ImageLoader computes its startup cache identity.
    return QStringLiteral(MVPVIEW_LCMS2_VERSION);
#else
    return {};
#endif
}

void EncodedColorManagement::normalizeToDisplay(QImage& image, ImageMetadata& metadata) {
    normalizeToDisplay(image, metadata, currentDisplayColorSpace());
}

void EncodedColorManagement::normalizeToDisplay(QImage& image, ImageMetadata& metadata,
                                                DisplayColorSpace target) {
    // Fast identity check on host: never dlopen LittleCMS2 when source == display space
    // (e.g. untagged/sRGB images on sRGB displays).
    const QColorSpace targetColorSpace = displayQColorSpace(target);
    const bool tagged = image.colorSpace().isValid();
    const QColorSpace sourceColorSpace =
        tagged ? image.colorSpace() : QColorSpace(QColorSpace::SRgb);
    if (sourceColorSpace == targetColorSpace) {
        return;
    }
    if (sourceColorSpace.iccProfile().isEmpty()) {
        return;
    }
    const auto fn = reinterpret_cast<Lcms2NormalizeFn>(
        resolveCodecPluginSymbol("lumen_color_lcms2", "lumen_lcms2_normalize"));
    if (fn) {
        fn(image, metadata, target, isEnabled());
    }
}

} // namespace mvpview
