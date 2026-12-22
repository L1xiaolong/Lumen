#pragma once

#include "core/raw_image_parameters.h"
#include "core/pixel_memory_ledger.h"
#include "core/png_raster.h"

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <optional>
#include <variant>

namespace mvpview {

enum class PixelLayout { Interleaved, Planar, SemiPlanar, Bayer, Packed };
enum class SampleType { UInt, SInt, Float };
enum class ChannelOrder { Gray, RGB, BGR, RGBA, BGRA, YUV, YVU, Bayer };

struct ColorDescriptor {
    QString colorSpace = QStringLiteral("sRGB");
    QString primaries = QStringLiteral("sRGB / BT.709");
    QString transferFunction = QStringLiteral("sRGB");
    QString matrixCoefficients = QStringLiteral("RGB");
    QString chromaLocation;
    bool fullRange = true;
};

struct ImageDescriptor {
    QSize size;
    // Presentation grid for images whose samples do not have square display pixels.
    // Storage and source dimensions still describe the decoded and encoded pixels.
    QSize presentationSize;
    PixelLayout layout = PixelLayout::Interleaved;
    SampleType sampleType = SampleType::UInt;
    ChannelOrder channelOrder = ChannelOrder::RGBA;
    int storageBits = 8;
    int validBits = 8;
    ColorDescriptor sourceColor;
    ColorDescriptor displayColor;
};

struct PlaneBuffer {
    qsizetype offset = 0;
    qsizetype stride = 0;
    qsizetype byteSize = 0;
};

struct PlaneBufferSet {
    QByteArray storage;
    QVector<PlaneBuffer> planes;
    // Bounded CPU reference conversion for fallback, probes, and tests. Its size may be
    // smaller than ImageDescriptor::size; supported RAW/YUV formats render full source
    // planes on the GPU.
    QImage displayImage;
    // Camera RAW keeps LibRaw's processed bitmap as the rendered image while the sensor
    // mosaic is exposed to exact pixel probes only.
    bool renderFromDisplayImage = false;
};

struct ImageMetadata {
    enum class Orientation {
        Unspecified = 0,
        Normal = 1,
        MirrorHorizontal = 2,
        Rotate180 = 3,
        MirrorVertical = 4,
        MirrorHorizontalRotate270 = 5,
        Rotate90 = 6,
        MirrorHorizontalRotate90 = 7,
        Rotate270 = 8
    };

    QString path;
    QString fileName;
    QString format;
    qint64 fileSize = 0;
    QSize sourceSize;
    QDateTime modifiedAt;
    QString decoderName;
    QString decoderVersion;
    QString metadataReaderName;
    QString metadataReaderVersion;
    QString metadataWarning;
    Orientation sourceOrientation = Orientation::Unspecified;
    bool gpsMetadataPresent = false;

    struct Property {
        QString name;
        QString value;
        QString type;
    };
    struct PropertyGroup {
        QString id;
        QString title;
        QString detail;
        QVector<Property> properties;
        bool collapsed = false;
    };
    QVector<PropertyGroup> formatProperties;
    QVector<PropertyGroup> embeddedProperties;

    struct Camera {
        QString make;
        QString model;
        QString software;
        QString lens;
        QDateTime capturedAt;
        double exposureSeconds = 0.0;
        double aperture = 0.0;
        double focalLengthMm = 0.0;
        int iso = 0;
        QString exposureProgram;
        QString meteringMode;
        QString exposureCompensation;
        QString flash;
        QString gps;
        QSize sensorSize;
    };
    std::optional<Camera> camera;

    struct Descriptive {
        QString title;
        QString description;
        QString creator;
        QString copyright;
    };
    std::optional<Descriptive> descriptive;

    struct ColorProfile {
        QString sourceDescription;
        QString sourceFingerprint;
        QString destinationColorSpace;
        QString transformEngine;
        QString renderingIntent;
        bool converted = false;
    };
    std::optional<ColorProfile> colorProfile;
    QString colorWarning;
};

using ImageStorage = std::variant<QImage, std::shared_ptr<const PlaneBufferSet>>;

struct ImageFrame {
    ImageDescriptor descriptor;
    ImageMetadata metadata;
    ImageStorage storage;
    QRect decodedRegion;
    // Native samples for the visible region, independent of the display preview.
    PngRaster mappedPixels;
    bool transientPng = false;
    [[nodiscard]] bool needsPngDetail() const { return transientPng && mappedPixels.isNull(); }
    // Immutable upload buffers are prepared on decoder workers, never during scene sync.
    QImage uploadImage;
    std::shared_ptr<const PlaneBufferSet> uploadPlanes;
    std::optional<RawImageParameters> rawParameters;
    int frameIndex = 0;
    int frameCount = 1;
    QString frameFileFormat;
    // Set by decoders when the frame is a bounded proxy whose exact source samples (RAW/YUV
    // planes, camera RAW mosaic) only arrive with a full decode.
    bool sourceSamplesPending = false;
    // Registered after immutable pixel preparation; retained by cache/session/upload owners.
    PixelMemoryOwnership pixelOwnership;

    [[nodiscard]] const PlaneBufferSet* planeBufferSet() const {
        const auto* planes = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&storage);
        return planes && *planes ? planes->get() : nullptr;
    }

    [[nodiscard]] const QImage* qImage() const {
        if (const auto* image = std::get_if<QImage>(&storage)) {
            return image;
        }
        const auto* planes = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&storage);
        return planes && *planes && !(*planes)->displayImage.isNull() ? &(*planes)->displayImage
                                                                      : nullptr;
    }

    void appendPixelStorage(PixelStorageFootprint& footprint) const {
        if (const auto* image = std::get_if<QImage>(&storage)) {
            if (image->constBits() != mappedPixels.constBits()) footprint.add(*image);
        } else if (const auto* planes = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&storage);
                   planes && *planes) {
            footprint.add((*planes)->storage);
            footprint.add((*planes)->displayImage);
        }
        if (mappedPixels.tiles) footprint.addResource(mappedPixels.tiles.get(), mappedPixels.tiles->cost());
        else if (transientPng) footprint.add(mappedPixels.image);
        footprint.add(uploadImage);
        if (uploadPlanes) {
            footprint.add(uploadPlanes->storage);
            footprint.add(uploadPlanes->displayImage);
        }
    }
    [[nodiscard]] qsizetype byteSize() const {
        PixelStorageFootprint footprint;
        appendPixelStorage(footprint);
        return footprint.bytes();
    }
};

using ImageFramePtr = std::shared_ptr<const ImageFrame>;

// Keep the bounded display image on the GPU when a deferred PNG decode finishes.
inline ImageFramePtr withPngDetail(const ImageFramePtr& preview, const ImageFramePtr& full) {
    if (!preview || !preview->needsPngDetail() || !full || full->mappedPixels.isNull()) return full;
    if (preview->metadata.sourceSize != full->mappedPixels.size() ||
        preview->metadata.modifiedAt != full->metadata.modifiedAt ||
        preview->metadata.fileSize != full->metadata.fileSize) return preview;
    auto combined = std::make_shared<ImageFrame>(*preview);
    combined->mappedPixels = full->mappedPixels;
    combined->transientPng = full->transientPng;
    if (auto ledger = full->pixelOwnership.ledger()) {
        PixelStorageFootprint footprint;
        combined->appendPixelStorage(footprint);
        combined->pixelOwnership.attach(ledger, std::move(footprint));
    }
    return combined;
}

} // namespace mvpview
