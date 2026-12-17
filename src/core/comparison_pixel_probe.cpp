#include "core/comparison_pixel_probe.h"
#include "core/color_conversion.h"

#include <QtCore/qfloat16.h>
#include <QColorTransform>

#include <algorithm>
#include <array>
#include <cmath>

namespace mvpview {
namespace {

QPoint pixelAtNormalizedPoint(const QPointF& normalizedPoint, const QSize& size) {
    if (size.isEmpty() || !std::isfinite(normalizedPoint.x()) ||
        !std::isfinite(normalizedPoint.y()) || normalizedPoint.x() < 0.0 ||
        normalizedPoint.x() > 1.0 || normalizedPoint.y() < 0.0 || normalizedPoint.y() > 1.0) {
        return {-1, -1};
    }
    const double u = normalizedPoint.x();
    const double v = normalizedPoint.y();
    return {std::min(static_cast<int>(std::floor(u * size.width())), size.width() - 1),
            std::min(static_cast<int>(std::floor(v * size.height())), size.height() - 1)};
}

QString rgbText(const QColor& color) {
    return color.isValid() ? QStringLiteral("RGB(%1,%2,%3)")
                                 .arg(color.red())
                                 .arg(color.green())
                                 .arg(color.blue())
                           : QString{};
}

QString encodedRgbText(const QImage& image, int x, int y, const QColor& color) {
    switch (image.format()) {
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
    case QImage::Format_Grayscale16: {
        const QRgba64 pixel = color.rgba64();
        return QStringLiteral("RGB(%1,%2,%3)")
            .arg(pixel.red())
            .arg(pixel.green())
            .arg(pixel.blue());
    }
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA32FPx4: {
        // Read the stored samples instead of routing them through QColor, which quantizes a
        // floating point frame to 16-bit integers and would print noisy digits such as
        // 0.5000076 for an HDR sample of 0.5.
        constexpr int channelsPerPixel = 4;
        std::array<double, 3> channels{};
        if (image.format() == QImage::Format_RGBA32FPx4) {
            const auto* line = reinterpret_cast<const float*>(image.constScanLine(y));
            for (std::size_t channel = 0; channel < channels.size(); ++channel) {
                channels[channel] =
                    static_cast<double>(line[x * channelsPerPixel + static_cast<int>(channel)]);
            }
        } else {
            const auto* line = reinterpret_cast<const qfloat16*>(image.constScanLine(y));
            for (std::size_t channel = 0; channel < channels.size(); ++channel) {
                channels[channel] = static_cast<double>(static_cast<float>(
                    line[x * channelsPerPixel + static_cast<int>(channel)]));
            }
        }
        return QStringLiteral("RGB(%1,%2,%3)")
            .arg(QString::number(channels[0], 'g', 7))
            .arg(QString::number(channels[1], 'g', 7))
            .arg(QString::number(channels[2], 'g', 7));
    }
    default:
        return rgbText(color);
    }
}

int toByte(double value) {
    return std::clamp(static_cast<int>(std::lround(value * 255.0)), 0, 255);
}

// Rounds a normalized sample into the source container's numeric range so reported values keep
// the RAW/YUV bit depth instead of collapsing to 8-bit display units.
int toSourceSample(double value, int maximum) {
    return std::clamp(static_cast<int>(std::lround(value * maximum)), 0, maximum);
}

QString sourceRgbValueText(const std::array<double, 3>& rgb, int maximum) {
    return QStringLiteral("RGB(%1,%2,%3)")
        .arg(toSourceSample(rgb[0], maximum))
        .arg(toSourceSample(rgb[1], maximum))
        .arg(toSourceSample(rgb[2], maximum));
}

// Sample range of the source container: ten bits for P010, eight for the byte oriented YUV
// formats, and the RAW container's own depth for Bayer frames.
int sourceSampleMaximum(const RawImageParameters& parameters) {
    if (!parameters.isYuv()) {
        return parameters.maximumSampleValue();
    }
    return parameters.format == RawPixelFormat::P010 ? 1023 : 255;
}

std::array<double, 2> interpolatedChromaAt(const RawImageParameters& parameters,
                                           const RawPlaneAccessor& accessor,
                                           const QPoint& sourcePixel) {
    const QSize sourceSize = accessor.sourceSize();
    const QSize chromaSize((sourceSize.width() + 1) / 2, (sourceSize.height() + 1) / 2);
    const double chromaX = std::clamp(
        parameters.chromaLocation == ChromaLocation::Left
            ? static_cast<double>(sourcePixel.x()) * chromaSize.width() / sourceSize.width()
            : (sourcePixel.x() + 0.5) * chromaSize.width() / sourceSize.width() - 0.5,
        0.0, static_cast<double>(chromaSize.width() - 1));
    const double chromaY = std::clamp(
        (sourcePixel.y() + 0.5) * chromaSize.height() / sourceSize.height() - 0.5,
        0.0, static_cast<double>(chromaSize.height() - 1));
    const int x0 = static_cast<int>(std::floor(chromaX));
    const int y0 = static_cast<int>(std::floor(chromaY));
    const int x1 = std::min(x0 + 1, chromaSize.width() - 1);
    const int y1 = std::min(y0 + 1, chromaSize.height() - 1);
    const double fx = chromaX - x0;
    const double fy = chromaY - y0;
    const auto at = [&](int x, int y) {
        const auto value = accessor.yuvAtSourcePixel({x * 2, y * 2});
        return value ? std::array<double, 2>{static_cast<double>(value->u),
                                             static_cast<double>(value->v)}
                     : std::array<double, 2>{};
    };
    const auto topLeft = at(x0, y0);
    const auto topRight = at(x1, y0);
    const auto bottomLeft = at(x0, y1);
    const auto bottomRight = at(x1, y1);
    std::array<double, 2> result{};
    for (std::size_t channel = 0; channel < result.size(); ++channel) {
        const double top = topLeft[channel] * (1.0 - fx) + topRight[channel] * fx;
        const double bottom = bottomLeft[channel] * (1.0 - fx) + bottomRight[channel] * fx;
        result[channel] = top * (1.0 - fy) + bottom * fy;
    }
    return result;
}

std::array<double, 3> yuvRgb(const RawImageParameters& parameters, const RawPlaneAccessor& accessor,
                             const YuvPlaneSample& sample) {
    const auto coefficients = yuvCoefficients(parameters.yuvMatrix);
    const int bits = parameters.format == RawPixelFormat::P010 ? 10 : 8;
    const double maximum = static_cast<double>((1 << bits) - 1);
    const double levelScale = static_cast<double>(1 << (bits - 8));
    const double yOffset =
        parameters.range == QuantizationRange::Limited ? 16.0 * levelScale : 0.0;
    const double yScale =
        parameters.range == QuantizationRange::Limited ? 219.0 * levelScale : maximum;
    const double chromaCenter = static_cast<double>(1 << (bits - 1));
    const double chromaScale =
        parameters.range == QuantizationRange::Limited ? 224.0 * levelScale : maximum;
    const double y = (sample.y - yOffset) / yScale;
    const auto chroma = interpolatedChromaAt(parameters, accessor, sample.sourcePixel);
    const double u = (chroma[0] - chromaCenter) / chromaScale;
    const double v = (chroma[1] - chromaCenter) / chromaScale;
    return yuvRgbToDisplay(
        {y + coefficients.redV * v,
         y - coefficients.greenU * u - coefficients.greenV * v,
         y + coefficients.blueU * u},
        parameters);
}

QColor yuvDisplayColor(const RawImageParameters& parameters, const RawPlaneAccessor& accessor,
                       const YuvPlaneSample& sample) {
    const auto rgb = yuvRgb(parameters, accessor, sample);
    return QColor::fromRgb(toByte(rgb[0]), toByte(rgb[1]), toByte(rgb[2]));
}

// Demosaiced RAW values before display encoding: black level removal, white balance, and the
// colour correction matrix, kept in normalized units so callers can report them in RAW units.
std::array<double, 3> bayerLinearRgb(const RawImageParameters& parameters,
                                     const RawPlaneAccessor& accessor,
                                     const BayerPlaneSample& center) {
    const int white = parameters.whiteLevel > parameters.blackLevel
                          ? parameters.whiteLevel
                          : parameters.maximumSampleValue();
    const auto normalized = [&parameters, &accessor, white](const QPoint& pixel) {
        const auto sample = accessor.bayerAtSourcePixel(pixel);
        if (!sample || white <= parameters.blackLevel)
            return 0.0;
        return std::clamp((sample->value - parameters.blackLevel) /
                              static_cast<double>(white - parameters.blackLevel),
                          0.0, 1.0);
    };
    std::array<double, 3> sums{};
    std::array<int, 3> counts{};
    const int radius = bayerSampleBlockSize(parameters.bayerSampling);
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const QPoint samplePixel(
                std::clamp(center.sourcePixel.x() + dx, 0, parameters.size.width() - 1),
                std::clamp(center.sourcePixel.y() + dy, 0, parameters.size.height() - 1));
            const auto channel =
                RawPlaneAccessor::channelAtSourcePixel(parameters.bayerPattern, samplePixel,
                                                       parameters.bayerSampling);
            const int channelIndex = channel == BayerSampleChannel::Red
                                         ? 0
                                     : channel == BayerSampleChannel::Blue ? 2
                                                                          : 1;
            sums[static_cast<std::size_t>(channelIndex)] += normalized(samplePixel);
            ++counts[static_cast<std::size_t>(channelIndex)];
        }
    }
    std::array<double, 3> balanced{};
    for (std::size_t channel = 0; channel < balanced.size(); ++channel) {
        balanced[channel] = counts[channel] > 0
                                ? sums[channel] / counts[channel] *
                                      parameters.whiteBalanceGains[channel]
                                : 0.0;
    }
    std::array<double, 3> corrected{};
    for (std::size_t output = 0; output < corrected.size(); ++output) {
        double correctedValue = 0.0;
        for (std::size_t input = 0; input < balanced.size(); ++input) {
            correctedValue +=
                parameters.colorCorrectionMatrix[output * 3 + input] * balanced[input];
        }
        corrected[output] = std::clamp(correctedValue, 0.0, 1.0);
    }
    return corrected;
}

QColor bayerDisplayColor(const RawImageParameters& parameters,
                         const RawPlaneAccessor& accessor,
                         const BayerPlaneSample& center) {
    if (!parameters.demosaic) {
        const auto sample = accessor.bayerAtSourcePixel(center.sourcePixel);
        const double normalized =
            sample && parameters.maximumSampleValue() > 0
                ? sample->value / static_cast<double>(parameters.maximumSampleValue())
                : 0.0;
        const int encoded = toByte(normalized);
        if (!parameters.colorRendering) return QColor::fromRgb(encoded, encoded, encoded);
        switch (sample ? sample->channel : center.channel) {
        case BayerSampleChannel::Red:
            return QColor::fromRgb(encoded, 0, 0);
        case BayerSampleChannel::GreenRedRow:
        case BayerSampleChannel::GreenBlueRow:
            return QColor::fromRgb(0, encoded, 0);
        case BayerSampleChannel::Blue:
            return QColor::fromRgb(0, 0, encoded);
        }
        return {};
    }
    const auto corrected = bayerLinearRgb(parameters, accessor, center);
    const auto encoded = [&parameters](double value) {
        return toByte(std::pow(value, 1.0 / parameters.displayGamma));
    };
    return QColor::fromRgb(encoded(corrected[0]), encoded(corrected[1]), encoded(corrected[2]));
}

} // namespace

QString ComparisonPixelSample::sourceValueText() const {
    if (sourceSamplesPending) {
        // Mirrors the gallery probe: the exact samples need the full decode that the request
        // this sample triggered will deliver.
        return QStringLiteral("Loading pixel data…");
    }
    if (yuv) {
        QString text = QStringLiteral("YUV(%1,%2,%3)").arg(yuv->y).arg(yuv->u).arg(yuv->v);
        // The converted RGB accompanies the source samples, in the same bit depth, so an
        // operator can read the YUV triple and the resulting colour value together.
        if (!sourceRgbText.isEmpty()) {
            text += QStringLiteral(" · ") + sourceRgbText;
        }
        return text;
    }
    if (bayer) {
        // Without demosaicing the CFA sample occupies only its physical filter channel.
        // Demosaiced frames report the pipeline RGB in the RAW container's own value range.
        if (sourceRgbText.isEmpty()) {
            switch (bayer->channel) {
            case BayerSampleChannel::Red:
                return QStringLiteral("RGB(%1,0,0)").arg(bayer->value);
            case BayerSampleChannel::GreenRedRow:
            case BayerSampleChannel::GreenBlueRow:
                return QStringLiteral("RGB(0,%1,0)").arg(bayer->value);
            case BayerSampleChannel::Blue:
                return QStringLiteral("RGB(0,0,%1)").arg(bayer->value);
            }
        }
        return sourceRgbText;
    }
    const QString text = encodedValueText.isEmpty() ? rgbText(displayColor) : encodedValueText;
    return approximate && !text.isEmpty() ? QStringLiteral("≈%1").arg(text) : text;
}


QSize ComparisonPixelProbe::logicalFrameSize(const ImageFrame& frame) {
    if (!frame.descriptor.presentationSize.isEmpty()) {
        return frame.descriptor.presentationSize;
    }
    if (frame.rawParameters) {
        const QSize oriented =
            orientedImageSize(frame.rawParameters->size, frame.rawParameters->orientation);
        if (oriented.isValid()) {
            return oriented;
        }
    }
    if (!frame.metadata.sourceSize.isEmpty()) {
        return frame.metadata.sourceSize;
    }
    if (!frame.descriptor.size.isEmpty()) {
        return frame.descriptor.size;
    }
    const QImage* display = frame.qImage();
    return display ? display->size() : QSize{};
}

QPointF ComparisonPixelProbe::normalizedPixelCenter(const QPoint& pixel, const QSize& imageSize) {
    if (imageSize.isEmpty() || !QRect(QPoint{}, imageSize).contains(pixel)) {
        return {};
    }
    return {(pixel.x() + 0.5) / imageSize.width(), (pixel.y() + 0.5) / imageSize.height()};
}

ComparisonPixelSample ComparisonPixelProbe::sample(const ImageFrame& frame,
                                                   const QPointF& normalizedPoint) {
    const QSize logicalSize = logicalFrameSize(frame);
    return sampleAtLogicalPixel(frame, pixelAtNormalizedPoint(normalizedPoint, logicalSize), logicalSize);
}

ComparisonPixelSample ComparisonPixelProbe::sampleAtLogicalPixel(const ImageFrame& frame,
                                                                  const QPoint& logicalPixel,
                                                                  const QSize& logicalSize) {
    const RawPlaneAccessor rawAccessor(frame);
    const QSize samplingSize =
        rawAccessor.isValid() ? rawAccessor.displaySize() :
        !frame.mappedPixels.isNull() ? frame.mappedPixels.size() : frame.descriptor.size;
    // Reject coordinates outside the caller's image before scaling a proxy.
    // Clamping below only handles rounding for valid pixel centres.
    if (samplingSize.isEmpty() || logicalSize.isEmpty() ||
        !QRect(QPoint{}, logicalSize).contains(logicalPixel)) {
        return {};
    }
    if (!frame.decodedRegion.isEmpty()) {
        if (!frame.decodedRegion.contains(logicalPixel)) return {};
        ComparisonPixelSample result = sampleAtDisplayPixel(frame, logicalPixel - frame.decodedRegion.topLeft());
        result.displayPixel = result.sourcePixel = logicalPixel;
        return result;
    }
    if (samplingSize == logicalSize) {
        ComparisonPixelSample result = sampleAtDisplayPixel(frame, logicalPixel);
        result.approximate = result.valid && !frame.descriptor.presentationSize.isEmpty() &&
                             frame.descriptor.size != frame.metadata.sourceSize;
        return result;
    }
    // A bounded preview keeps the full source size as its zoom/pan space while the probe
    // can only read the decoded proxy, so the hovered pixel maps proportionally instead of being
    // rejected as out of range.
    const QPoint samplingPixel(
        std::clamp(static_cast<int>((logicalPixel.x() + 0.5) * samplingSize.width() /
                                    logicalSize.width()),
                   0, samplingSize.width() - 1),
        std::clamp(static_cast<int>((logicalPixel.y() + 0.5) * samplingSize.height() /
                                    logicalSize.height()),
                   0, samplingSize.height() - 1));
    ComparisonPixelSample result = sampleAtDisplayPixel(frame, samplingPixel);
    if (result.valid) {
        // The caller reported a coordinate in its own zoom/pan space, so it stays the pixel of
        // record while sourcePixel keeps addressing the stored plane.
        result.displayPixel = logicalPixel;
        result.approximate = frame.descriptor.presentationSize.isEmpty() ||
                             frame.descriptor.size != frame.metadata.sourceSize;
    }
    return result;
}

ComparisonPixelSample ComparisonPixelProbe::sampleAtDisplayPixel(const ImageFrame& frame,
                                                                  const QPoint& displayPixel) {
    const RawPlaneAccessor rawAccessor(frame);
    const QSize logicalSize =
        rawAccessor.isValid() ? rawAccessor.displaySize() :
        !frame.mappedPixels.isNull() ? frame.mappedPixels.size() : frame.descriptor.size;
    if (!QRect(QPoint{}, logicalSize).contains(displayPixel)) {
        return {};
    }

    ComparisonPixelSample result;
    result.valid = true;
    result.displayPixel = displayPixel;
    result.sourcePixel = displayPixel;
    result.sourceSamplesPending = frame.sourceSamplesPending || frame.needsPngDetail();
    const auto* planes = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&frame.storage);
    const bool renderedBitmap = planes && *planes && (*planes)->renderFromDisplayImage;
    if (rawAccessor.isValid()) {
        if (rawAccessor.isYuv()) {
            result.yuv = rawAccessor.yuvAtDisplayPixel(displayPixel);
            if (result.yuv) {
                result.sourcePixel = result.yuv->sourcePixel;
                result.displayColor =
                    yuvDisplayColor(*frame.rawParameters, rawAccessor, *result.yuv);
                result.sourceRgbText = sourceRgbValueText(
                    yuvRgb(*frame.rawParameters, rawAccessor, *result.yuv),
                    sourceSampleMaximum(*frame.rawParameters));
            }
        } else {
            result.bayer = rawAccessor.bayerAtDisplayPixel(displayPixel);
            if (result.bayer) {
                result.sourcePixel = result.bayer->sourcePixel;
                if (!renderedBitmap) {
                    result.displayColor = bayerDisplayColor(*frame.rawParameters, rawAccessor, *result.bayer);
                    if (frame.rawParameters->demosaic) {
                        result.sourceRgbText = sourceRgbValueText(
                            bayerLinearRgb(*frame.rawParameters, rawAccessor, *result.bayer),
                            sourceSampleMaximum(*frame.rawParameters));
                    }
                }
            }
        }
    }

    const auto& tiles = frame.mappedPixels.tiles;
    if (tiles) {
        result.displayColor = tiles->pixel(displayPixel);
        if (!result.displayColor.isValid()) return {};
        result.encodedValueText = encodedRgbText(tiles->overview, 0, 0, result.displayColor);
        if (frame.metadata.colorProfile && frame.metadata.colorProfile->converted) {
            const auto cs = tiles->overview.colorSpace();
            result.displayColor = (cs.isValid() ? cs : QColorSpace(QColorSpace::SRgb))
                .transformationToColorSpace(displayQColorSpace(currentDisplayColorSpace())).map(result.displayColor);
        }
        return result;
    }
    const QImage* display = frame.mappedPixels.isNull() ? frame.qImage() : &frame.mappedPixels.image;
    if (!result.displayColor.isValid() && display && !display->isNull()) {
        const int sampleX = std::clamp(
            static_cast<int>((displayPixel.x() + 0.5) * display->width() / logicalSize.width()), 0,
            display->width() - 1);
        const int sampleY = std::clamp(
            static_cast<int>((displayPixel.y() + 0.5) * display->height() / logicalSize.height()),
            0, display->height() - 1);
        result.displayColor = display->pixelColor(sampleX, sampleY);
        result.encodedValueText =
            encodedRgbText(*display, sampleX, sampleY, result.displayColor);
        if (!frame.mappedPixels.isNull() && frame.metadata.colorProfile && frame.metadata.colorProfile->converted) {
            const auto space = display->colorSpace().isValid() ? display->colorSpace() : QColorSpace(QColorSpace::SRgb);
            result.displayColor = space.transformationToColorSpace(displayQColorSpace(currentDisplayColorSpace()))
                                      .map(result.displayColor);
        }
    }
    return result;
}

} // namespace mvpview
