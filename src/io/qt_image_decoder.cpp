#include "core/decode_options.h"
#include "core/format_registry.h"
#include "io/qt_image_decoder.h"

#include "io/encoded_color_management.h"
#include "io/jpeg_stripe_cache.h"
#include "io/metadata_reader.h"
#include "io/png_preview_decoder.h"
#include "io/sequence_image_codec.h"

#include <QColorSpace>
#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>

#include "png.h"
#ifdef LUMEN_MULTIFRAME_TIFF
#include <tiffio.h>
#endif

#include <algorithm>
#include <atomic>

namespace mvpview {
namespace {

const QList<QByteArray>& availableFormats() {
    static const QList<QByteArray> formats = [] {
        QList<QByteArray> result = QImageReader::supportedImageFormats();
        for (QByteArray& format : result) {
            format = format.toLower();
        }
        return result;
    }();
    return formats;
}

bool containsAny(const QList<QByteArray>& formats,
                 std::initializer_list<QByteArray> candidates) {
    return std::any_of(candidates.begin(), candidates.end(), [&formats](const QByteArray& value) {
        return formats.contains(value);
    });
}

QByteArray readerFormatForSuffix(const QString& suffix) {
    return FormatRegistry::canonicalQtFormat(suffix);
}

bool swapsImageAxes(const QImageReader& reader) {
    return reader.autoTransform() &&
           reader.transformation().testFlag(QImageIOHandler::TransformationRotate90);
}

bool isJpeg(const QByteArray& format) {
    return format == "jpeg" || format == "jpg";
}

QSize scaledDecodeSize(QSize source, QSize maximum, bool preferNativeJpegScale) {
    if (source.isEmpty() || maximum.isEmpty() ||
        (source.width() <= maximum.width() && source.height() <= maximum.height())) {
        return source;
    }
    const QSize target = source.scaled(maximum, Qt::KeepAspectRatio);
    if (preferNativeJpegScale) {
        constexpr qint64 minimumNativeScalePercent = 97;
        for (const int divisor : {2, 4, 8}) {
            if (source.width() % divisor != 0 || source.height() % divisor != 0) continue;
            const QSize nativeSize(source.width() / divisor, source.height() / divisor);
            if (nativeSize.width() <= target.width() && nativeSize.height() <= target.height() &&
                100LL * nativeSize.width() >= minimumNativeScalePercent * target.width() &&
                100LL * nativeSize.height() >= minimumNativeScalePercent * target.height()) {
                return nativeSize;
            }
        }
    }
    return target;
}

bool needsStreamingPng(const QImageReader& reader, QSize source) {
    if (reader.format() != "png" || source.isEmpty()) return false;
    const int qtLimitMiB = QImageReader::allocationLimit();
    const int limitMiB = qtLimitMiB > 0 ? std::min(qtLimitMiB, 512) : 512;
    const auto nativeBits = QImage::toPixelFormat(reader.imageFormat()).bitsPerPixel();
    // Qt decodes a native PNG image first, even when setScaledSize() was specified.
    return estimatedPixelBytes(source, std::max(4, nativeBits / 8)) > qsizetype(limitMiB) * 1024 * 1024;
}
}

bool QtImageDecoder::autoOrientationEnabled() {
    return DecodeOptions::autoOrientationEnabled();
}

bool QtImageDecoder::preserveHighBitDepth() {
    return DecodeOptions::preserveHighBitDepth();
}

QStringList QtImageDecoder::supportedSuffixes() {
    static const QStringList suffixes = [] {
        const QList<QByteArray>& formats = availableFormats();
        QStringList result;
        if (containsAny(formats, {QByteArrayLiteral("jpg"), QByteArrayLiteral("jpeg")})) {
            result.append({QStringLiteral("jpg"), QStringLiteral("jpeg")});
        }
        if (formats.contains(QByteArrayLiteral("png"))) {
            result.append(QStringLiteral("png"));
        }
        if (formats.contains(QByteArrayLiteral("bmp"))) {
            result.append({QStringLiteral("bmp"), QStringLiteral("dib")});
        }
        for (const auto& format : {QByteArrayLiteral("gif"), QByteArrayLiteral("webp"),
                                   QByteArrayLiteral("tiff")}) {
            if (formats.contains(format)) result.append(QString::fromLatin1(format));
        }
        if (formats.contains(QByteArrayLiteral("tiff"))) result.append(QStringLiteral("tif"));
        result.append(sequenceImageSuffixes());
        result.removeDuplicates();
        return result;
    }();
    return suffixes;
}

bool QtImageDecoder::isDisabledFormat(QByteArrayView format) {
    // An externally installed Qt image plugin may still recognize these formats.
    for (const QByteArrayView disabled : {"heif", "heic", "avif", "heifs", "heics", "avifs"}) {
        if (format.compare(disabled, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
}

void QtImageDecoder::setAutoOrientationEnabled(bool enabled) {
    DecodeOptions::setAutoOrientationEnabled(enabled);
}

void QtImageDecoder::setPreserveHighBitDepth(bool enabled) {
    DecodeOptions::setPreserveHighBitDepth(enabled);
}

QString QtImageDecoder::cacheIdentity() const {
    const QString colorIdentity =
        EncodedColorManagement::isAvailable()
            ? QStringLiteral("lcms-%1").arg(EncodedColorManagement::version())
            : QStringLiteral("lcms-disabled");
    return QStringLiteral("qt-image-v10|qt-%1|formats-%2|%3|icc-%4|orientation-%5|depth-%6|display-%7")
        .arg(QString::fromLatin1(qVersion()), supportedSuffixes().join(QLatin1Char(',')),
             colorIdentity,
             EncodedColorManagement::isEnabled() ? QStringLiteral("on") : QStringLiteral("off"),
             autoOrientationEnabled() ? QStringLiteral("on") : QStringLiteral("off"),
             preserveHighBitDepth() ? QStringLiteral("native") : QStringLiteral("8"),
             displayColorSpaceKey(currentDisplayColorSpace()));
}

bool QtImageDecoder::canDecode(const QString& path) const {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return supportedSuffixes().contains(suffix);
}

bool QtImageDecoder::seekFrame(QImageReader& reader, int index, const DecodeRequest& request) {
    if (index < 0) return false;
    if (index == 0 || reader.jumpToImage(index)) return true;
    // Some animated Qt handlers, including GIF, only support sequential reads.
    for (int frame = 0; frame < index; ++frame) {
        if (request.isCancelled() || reader.read().isNull()) return false;
    }
    return true;
}

DecodeResult QtImageDecoder::decode(const DecodeRequest& request) const {
    if (request.isCancelled()) return {{}, QStringLiteral("Cancelled")};
    if (!canDecode(request.path)) {
        return {{}, QCoreApplication::translate("ImageDecoder", "Unsupported image format")};
    }

    const QString suffix = QFileInfo(request.path).suffix().toLower();
    const QByteArray readerFormat = readerFormatForSuffix(suffix);
    QImageReader reader(request.path, readerFormat);
    reader.setAutoTransform(autoOrientationEnabled());
    // The registry has already validated the suffix. Selecting the corresponding Qt
    // decoder explicitly avoids a second content probe for correctly named images.
    reader.setDecideFormatFromContent(false);
    QString fileFormat = QFileInfo(request.path).suffix().toUpper();
    QSize sourceSize;
    bool swapAxes = false;
    const bool regional = request.purpose == DecodePurpose::Region;
    QImage image;
    int frameCount = 1;
    const int frameIndex = request.frameIndex.value_or(0);
    QString frameFileFormat = suffix;
    bool fromStripes = false;
    bool streamedPng = false;
    bool transientPng = false;
    PngRaster mappedPixels;
    const auto sequence = regional ? std::optional<SequenceImage>{} : readSequenceImage(request);
    if (sequence) {
        if (sequence->pixels.isNull()) return {{}, sequence->error.isEmpty()
            ? QCoreApplication::translate("ImageDecoder", "Could not decode the requested image frame") : sequence->error};
        image = sequence->pixels;
        sourceSize = sequence->sourceSize.isEmpty() ? image.size() : sequence->sourceSize;
        mappedPixels.tiles = sequence->raster;
        frameCount = sequence->count;
        frameFileFormat = sequence->format;
        if (sequence->format == QStringLiteral("apng")) fileFormat = QStringLiteral("APNG");
        if (!request.maximumSize.isEmpty()) {
            const QSize target = scaledDecodeSize(image.size(), request.maximumSize, false);
            if (target != image.size()) image = image.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    } else {
        sourceSize = reader.size();
        swapAxes = sourceSize.isValid() && swapsImageAxes(reader);
        if (regional && (!isJpeg(reader.format()) || request.sourceRegion.isEmpty() ||
                         !QRect(QPoint{}, sourceSize).contains(request.sourceRegion) ||
                         !reader.supportsOption(QImageIOHandler::ClipRect) ||
                         (reader.autoTransform() && reader.transformation() != QImageIOHandler::TransformationNone))) {
            return {{}, QCoreApplication::translate("ImageDecoder", "Regional JPEG decode unavailable")};
        }

        const auto prepareReader = [&request, regional, &streamedPng](QImageReader& reader, QSize source) {
            streamedPng = false;
            if (source.isEmpty()) return request.prepareAllocation(512LL * 1024 * 1024);
            const QByteArray format = reader.format();
            const bool jpeg = isJpeg(format);
            const QSize output = regional ? request.sourceRegion.size() :
                scaledDecodeSize(source, request.maximumSize, jpeg && request.purpose == DecodePurpose::Preview);
            if (regional) reader.setClipRect(request.sourceRegion);
            else if (needsStreamingPng(reader, source)) {
                streamedPng = true;
                reader.setScaledSize(output.expandedTo(QSize(1, 1)));
                return !request.isCancelled();
            } else if (output != source) reader.setScaledSize(output);
            // PNG/JPEG/BMP have integer output up to RGBA64. Other plugins can expose
            // RGBA32F. Include native pixels even if a plugin scales after decoding,
            // and two output images for conversion/color or upload preparation.
            const bool integerFormat = jpeg || format == "png" || format == "bmp";
            return request.prepareAllocation(addedAllocationBytes(
                estimatedPixelBytes(source, integerFormat ? 8 : 16),
                estimatedPixelBytes(output, integerFormat ? 16 : 32)));
        };
        if (!prepareReader(reader, sourceSize)) return {{}, QStringLiteral("Cancelled")};
        if (!regional) {
            frameCount = std::max(1, reader.imageCount());
            if (frameIndex < 0 || frameIndex >= frameCount || !seekFrame(reader, frameIndex, request))
                return {{}, QCoreApplication::translate("ImageDecoder", "Could not locate the requested image frame")};
            if (frameIndex != 0 && reader.size().isValid()) {
                sourceSize = reader.size();
                swapAxes = swapsImageAxes(reader);
                if (!prepareReader(reader, sourceSize)) return {{}, QStringLiteral("Cancelled")};
            }
        }
#ifdef MVPVIEW_JPEG_STRIPES
        if (request.purpose != DecodePurpose::Thumbnail && isJpeg(reader.format()) &&
            (!reader.autoTransform() || reader.transformation() == QImageIOHandler::TransformationNone)) {
            image = JpegStripeCache::read(request, sourceSize, reader.scaledSize());
        }
#endif
        fromStripes = !image.isNull();
        if (request.isCancelled()) return {{}, QStringLiteral("Cancelled")};
        const auto readPixels = [&request, &streamedPng, &mappedPixels, &transientPng](QImageReader& reader, QSize source) {
            return streamedPng ? readPngPreview(request, source, reader.scaledSize(), mappedPixels, transientPng) : reader.read();
        };
        if (!fromStripes) image = readPixels(reader, sourceSize);
        if (image.isNull()) {
            if (streamedPng) return {{}, request.isCancelled() ? QStringLiteral("Cancelled")
                : QCoreApplication::translate("ImageDecoder", "Could not decode the PNG preview")};
            if (regional || frameIndex != 0) return {{}, reader.errorString()};
            // Some camera exports keep an old extension when replacing a damaged file. Let Qt
            // inspect the signature if the suffix-selected decoder could not read its contents.
            const auto detectedFormat = QImageReader::imageFormat(request.path);
            if (isDisabledFormat(detectedFormat)) return {{}, QCoreApplication::translate("ImageDecoder", "Unsupported image format")};
            QImageReader contentReader(request.path);
            contentReader.setAutoTransform(autoOrientationEnabled());
            contentReader.setDecideFormatFromContent(true);
            sourceSize = contentReader.size();
            swapAxes = sourceSize.isValid() && swapsImageAxes(contentReader);
            if (!prepareReader(contentReader, sourceSize)) return {{}, QStringLiteral("Cancelled")};
            image = readPixels(contentReader, sourceSize);
            if (image.isNull()) return {{}, request.isCancelled() ? QStringLiteral("Cancelled")
                : streamedPng ? QCoreApplication::translate("ImageDecoder", "Could not decode the PNG preview")
                              : contentReader.errorString()};
            fileFormat = QString::fromLatin1(detectedFormat).toUpper();
            frameCount = std::max(1, contentReader.imageCount());
        }
    }

    if (request.isCancelled()) return {{}, QStringLiteral("Cancelled")};
    if (regional && image.size() != request.sourceRegion.size()) {
        return {{}, QCoreApplication::translate("ImageDecoder", "JPEG decoder did not return the requested region")};
    }
    const bool sourceHighBitDepth = image.depth() > 32 || image.format() == QImage::Format_Grayscale16;
    const bool highBitDepth = sourceHighBitDepth && preserveHighBitDepth();
    const bool mappedFull = !mappedPixels.isNull() && image.constBits() == mappedPixels.constBits();
    if (highBitDepth) {
        if (image.format() == QImage::Format_RGBX16FPx4 ||
            image.format() == QImage::Format_RGBA16FPx4_Premultiplied) {
            image.convertTo(QImage::Format_RGBA16FPx4);
        } else if (image.format() == QImage::Format_RGBX32FPx4 ||
                   image.format() == QImage::Format_RGBA32FPx4_Premultiplied) {
            image.convertTo(QImage::Format_RGBA32FPx4);
        } else if (image.format() != QImage::Format_RGBA64 &&
                   image.format() != QImage::Format_RGBA16FPx4 &&
                   image.format() != QImage::Format_RGBA32FPx4) {
            image.convertTo(QImage::Format_RGBA64);
        }
    } else if (!mappedFull && image.format() != QImage::Format_RGBA8888) {
        image.convertTo(QImage::Format_RGBA8888);
    }
    if (image.isNull()) {
        return {{}, QCoreApplication::translate("ImageDecoder", "Could not convert image pixel format")};
    }

    const QFileInfo fileInfo(request.path);
    auto frame = std::make_shared<ImageFrame>();
    frame->frameCount = frameCount;
    frame->frameIndex = frameIndex;
    frame->frameFileFormat = std::move(frameFileFormat);
    if (regional) frame->decodedRegion = request.sourceRegion;
    frame->descriptor.size = image.size();
    frame->descriptor.layout = PixelLayout::Interleaved;
    frame->descriptor.channelOrder = ChannelOrder::RGBA;
    frame->metadata.path = fileInfo.absoluteFilePath();
    frame->metadata.fileName = fileInfo.fileName();
    frame->metadata.format = fileFormat;
    frame->metadata.fileSize = fileInfo.size();
    if (swapAxes) sourceSize.transpose();
    frame->metadata.sourceSize = sourceSize.isValid() ? sourceSize : image.size();
    frame->metadata.modifiedAt = fileInfo.lastModified();
    frame->metadata.decoderName = QStringLiteral("Qt Image Formats");
    frame->metadata.decoderVersion = QString::fromLatin1(qVersion());
#ifdef LUMEN_MULTIFRAME_TIFF
    if (sequence && (suffix == QStringLiteral("tif") || suffix == QStringLiteral("tiff"))) {
        frame->metadata.decoderName = QStringLiteral("libtiff");
        frame->metadata.decoderVersion = QString::fromLatin1(TIFFGetVersion()).section(QLatin1Char('\n'), 0, 0);
    }
#endif
    if (streamedPng) {
        frame->metadata.decoderName = transientPng ? QStringLiteral("libpng + libdeflate (tiles)")
                                                  : QStringLiteral("libpng (scanlines)");
        frame->metadata.decoderVersion = QString::fromLatin1(png_get_libpng_ver(nullptr));
    }
#ifdef MVPVIEW_JPEG_STRIPES
    if (fromStripes) {
        frame->metadata.decoderName = QStringLiteral("TurboJPEG (parallel stripes)");
        frame->metadata.decoderVersion = QStringLiteral(MVPVIEW_TURBOJPEG_VERSION);
    }
#endif
    if (!mappedFull) EncodedColorManagement::normalizeToDisplay(image, frame->metadata);
    frame->mappedPixels = std::move(mappedPixels);
    frame->transientPng = transientPng && request.purpose != DecodePurpose::Thumbnail;
    frame->descriptor.sampleType =
        image.format() == QImage::Format_RGBA16FPx4 ||
                image.format() == QImage::Format_RGBA32FPx4
            ? SampleType::Float
            : SampleType::UInt;
    frame->descriptor.storageBits = image.format() == QImage::Format_RGBA32FPx4
                                        ? 32
                                        : (image.depth() > 32 ? 16 : 8);
    frame->descriptor.validBits = frame->descriptor.storageBits;
    // Untagged files keep the documented sRGB assumption as their source space.
    applyDisplayColor(frame->descriptor.displayColor);
    if (frame->metadata.colorProfile) {
        frame->descriptor.sourceColor.colorSpace =
            frame->metadata.colorProfile->sourceDescription;
        frame->descriptor.sourceColor.primaries = QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Defined by ICC"));
        frame->descriptor.sourceColor.transferFunction = QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Defined by ICC"));
        if (!frame->metadata.colorProfile->converted) {
            frame->descriptor.displayColor = frame->descriptor.sourceColor;
        }
    }
    // Descriptive metadata is requested separately; ICC and orientation remain on this path.
    frame->storage = std::move(image);
    return {std::move(frame), {}};
}

} // namespace mvpview
