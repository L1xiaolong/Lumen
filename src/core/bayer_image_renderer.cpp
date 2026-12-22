#include "core/bayer_image_renderer.h"

#include "core/color_conversion.h"
#include "core/raw_plane_access.h"

#include <QColorSpace>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace mvpview {
namespace {

int toByte(double value) {
    return std::clamp(static_cast<int>(std::lround(value * 255.0)), 0, 255);
}

quint16 read16(const char* bytes, bool littleEndian) {
    const auto* source = reinterpret_cast<const uchar*>(bytes);
    return littleEndian ? qFromLittleEndian<quint16>(source)
                        : qFromBigEndian<quint16>(source);
}

qsizetype rowStride(const RawImageParameters& parameters) {
    return parameters.rowStride > 0 ? parameters.rowStride : minimumRowStride(parameters);
}

int cfaChannel(BayerPattern pattern, BayerSampling sampling, int x, int y) {
    const int blockSize = bayerSampleBlockSize(sampling);
    const bool evenX = ((x / blockSize) & 1) == 0;
    const bool evenY = ((y / blockSize) & 1) == 0;
    switch (pattern) {
    case BayerPattern::RGGB:
        return evenY ? (evenX ? 0 : 1) : (evenX ? 1 : 2);
    case BayerPattern::GRBG:
        return evenY ? (evenX ? 1 : 0) : (evenX ? 2 : 1);
    case BayerPattern::GBRG:
        return evenY ? (evenX ? 1 : 2) : (evenX ? 0 : 1);
    case BayerPattern::BGGR:
        return evenY ? (evenX ? 2 : 1) : (evenX ? 1 : 0);
    }
    return 1;
}

std::optional<quint16> packedBayerValue(const QByteArray& bytes,
                                        const RawImageParameters& parameters, int x, int y) {
    if (x < 0 || y < 0 || x >= parameters.size.width() || y >= parameters.size.height()) {
        return std::nullopt;
    }
    const qsizetype stride = rowStride(parameters);
    const char* row = bytes.constData() + y * stride;
    switch (parameters.format) {
    case RawPixelFormat::MipiRaw10: {
        const int groupX = x / 4;
        const int lane = x % 4;
        const auto* group = reinterpret_cast<const uchar*>(row + groupX * 5);
        return static_cast<quint16>((group[lane] << 2) | ((group[4] >> (lane * 2)) & 0x03));
    }
    case RawPixelFormat::MipiRaw12: {
        const int groupX = x / 2;
        const int lane = x % 2;
        const auto* group = reinterpret_cast<const uchar*>(row + groupX * 3);
        const int lowShift = lane * 4;
        return static_cast<quint16>((group[lane] << 4) | ((group[2] >> lowShift) & 0x0F));
    }
    case RawPixelFormat::Raw16: {
        quint16 value = read16(row + x * 2, parameters.littleEndian);
        if (parameters.validBits() < 16) {
            const quint16 mask = static_cast<quint16>((1U << parameters.validBits()) - 1U);
            value = parameters.msbAligned
                        ? static_cast<quint16>(value >> (16 - parameters.validBits()))
                        : static_cast<quint16>(value & mask);
        }
        return value;
    }
    default:
        return std::nullopt;
    }
}

QImage convertBayer(const QByteArray& bytes, const RawImageParameters& parameters,
                    const QSize& outputSize, DisplayColorSpace displaySpace,
                    const std::function<bool()>& cancelled) {
    if (parameters.size.isEmpty() || outputSize.isEmpty() || parameters.isYuv()) return {};
    const qsizetype stride = rowStride(parameters);
    const qsizetype minStride = minimumRowStride(parameters);
    const qsizetype required = frameByteSize(parameters);
    if (stride <= 0 || minStride <= 0 || stride < minStride || required <= 0 || bytes.size() < required)
        return {};
    const int width = parameters.size.width();
    const int height = parameters.size.height();
    const int maximum = parameters.whiteLevel > parameters.blackLevel
                            ? parameters.whiteLevel
                            : parameters.maximumSampleValue();
    const double levelRange = maximum > parameters.blackLevel
                                  ? static_cast<double>(maximum - parameters.blackLevel)
                                  : 1.0;
    const double maxSample = static_cast<double>(std::max(1, parameters.maximumSampleValue()));
    const auto& gains = parameters.whiteBalanceGains;
    const auto gamutMatrix =
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(displaySpace));
    const DisplayTransfer targetTransfer = displayTransfer(displaySpace);
    const bool useDisplayTransfer =
        displaySpace != DisplayColorSpace::Srgb && std::abs(parameters.displayGamma - 2.2) < 0.001;
    const double invGamma = 1.0 / std::max(parameters.displayGamma, 0.001);
    auto normalized = [&](int x, int y) {
        const int raw = packedBayerValue(bytes, parameters, x, y).value_or(0);
        return std::clamp((raw - parameters.blackLevel) / levelRange, 0.0, 1.0);
    };
    const auto mosaicDisplayValue = [&](int x, int y) {
        return packedBayerValue(bytes, parameters, x, y).value_or(0) / maxSample;
    };

    QImage image(outputSize, QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    const bool fullSize = outputSize == parameters.size;
    for (int y = 0; y < outputSize.height(); ++y) {
        if (cancelled && cancelled()) return {};
        auto* destination = image.scanLine(y);
        for (int x = 0; x < outputSize.width(); ++x) {
            const int centerX =
                fullSize ? x
                         : std::clamp(static_cast<int>((x + 0.5) * width / outputSize.width()), 0,
                                      width - 1);
            const int centerY =
                fullSize ? y
                         : std::clamp(static_cast<int>((y + 0.5) * height / outputSize.height()), 0,
                                      height - 1);
            if (!parameters.demosaic) {
                const uchar encoded =
                    static_cast<uchar>(toByte(mosaicDisplayValue(centerX, centerY)));
                if (parameters.colorRendering) {
                    const int channel = cfaChannel(parameters.bayerPattern,
                                                   parameters.bayerSampling, centerX, centerY);
                    destination[x * 4 + 0] = channel == 0 ? encoded : 0;
                    destination[x * 4 + 1] = channel == 1 ? encoded : 0;
                    destination[x * 4 + 2] = channel == 2 ? encoded : 0;
                } else {
                    std::fill_n(destination + x * 4, 3, encoded);
                }
                destination[x * 4 + 3] = 255;
                continue;
            }
            std::array<double, 3> channels{};
            std::array<double, 3> peaks{};
            std::array<int, 3> counts{};
            const int radius = bayerSampleBlockSize(parameters.bayerSampling);
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int sx = std::clamp(centerX + dx, 0, width - 1);
                    const int sy = std::clamp(centerY + dy, 0, height - 1);
                    const auto channel = static_cast<std::size_t>(
                        cfaChannel(parameters.bayerPattern, parameters.bayerSampling, sx, sy));
                    const double sample = normalized(sx, sy);
                    channels[channel] += sample;
                    peaks[channel] = std::max(peaks[channel], sample);
                    ++counts[channel];
                }
            }
            std::array<double, 3> linear{};
            for (std::size_t channel = 0; channel < linear.size(); ++channel) {
                linear[channel] = counts[channel] > 0 ? channels[channel] / counts[channel] : 0.0;
            }
            const auto balanced = limitBayerHighlights(linear, peaks, gains);
            std::array<double, 3> linearSrgb{};
            for (std::size_t outputChannel = 0; outputChannel < linearSrgb.size(); ++outputChannel) {
                double corrected = 0.0;
                for (std::size_t inputChannel = 0; inputChannel < balanced.size(); ++inputChannel) {
                    corrected +=
                        parameters.colorCorrectionMatrix[outputChannel * 3 + inputChannel] *
                        balanced[inputChannel];
                }
                linearSrgb[outputChannel] = std::clamp(corrected, 0.0, 1.0);
            }
            for (std::size_t outputChannel = 0; outputChannel < linearSrgb.size(); ++outputChannel) {
                double displayLinear = 0.0;
                for (std::size_t inputChannel = 0; inputChannel < linearSrgb.size(); ++inputChannel) {
                    displayLinear += gamutMatrix[outputChannel * 3 + inputChannel] * linearSrgb[inputChannel];
                }
                displayLinear = std::clamp(displayLinear, 0.0, 1.0);
                const double encoded = useDisplayTransfer
                    ? encodeForDisplay(displayLinear, targetTransfer)
                    : std::pow(displayLinear, invGamma);
                destination[x * 4 + static_cast<int>(outputChannel)] =
                    static_cast<uchar>(toByte(encoded));
            }
            destination[x * 4 + 3] = 255;
        }
    }
    return image;
}

} // namespace

std::array<double, 3> limitBayerHighlights(const std::array<double, 3>& linearRgb,
                                           const std::array<double, 3>& peaks,
                                           const std::array<double, 3>& gains) {
    std::array<double, 3> balanced{
        linearRgb[0] * gains[0],
        linearRgb[1] * gains[1],
        linearRgb[2] * gains[2],
    };
    const double rawPeak = std::max({peaks[0], peaks[1], peaks[2]});
    const double commonWhite = *std::min_element(gains.begin(), gains.end());
    if (rawPeak > 0.90 && commonWhite > 0.0) {
        // Match limitBayerHighlights() in the shaders. Peaks retain evidence of
        // clipping when demosaicing averages a bright edge with darker samples.
        const double lowestPeak = std::min({peaks[0] * gains[0], peaks[1] * gains[1],
                                            peaks[2] * gains[2]});
        const double highlight = std::min(rawPeak, lowestPeak / commonWhite);
        // Some sensors saturate slightly below the declared white level.
        const double t = std::clamp((highlight - 0.90) / (0.95 - 0.90), 0.0, 1.0);
        const double strength = t * t * (3.0 - 2.0 * t);
        const double ceiling = commonWhite * rawPeak;
        const double neutral = (std::min(balanced[0], ceiling) +
                                std::min(balanced[1], ceiling) +
                                std::min(balanced[2], ceiling)) / 3.0;
        for (double& channel : balanced) {
            channel = std::lerp(channel, neutral, strength);
        }
    }
    return balanced;
}

std::array<double, 3> encodeBayerDisplayRgb(const std::array<double, 3>& linearSrgb,
                                            double displayGamma,
                                            DisplayColorSpace targetSpace) {
    const auto gamutMatrix =
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(targetSpace));
    const DisplayTransfer targetTransfer = displayTransfer(targetSpace);
    const bool useDisplayTransfer =
        targetSpace != DisplayColorSpace::Srgb && std::abs(displayGamma - 2.2) < 0.001;
    const double invGamma = 1.0 / std::max(displayGamma, 0.001);
    std::array<double, 3> encoded{};
    for (std::size_t output = 0; output < encoded.size(); ++output) {
        double displayLinear = 0.0;
        for (std::size_t input = 0; input < linearSrgb.size(); ++input) {
            displayLinear += gamutMatrix[output * 3 + input] * std::clamp(linearSrgb[input], 0.0, 1.0);
        }
        displayLinear = std::clamp(displayLinear, 0.0, 1.0);
        encoded[output] = useDisplayTransfer
            ? encodeForDisplay(displayLinear, targetTransfer)
            : std::pow(displayLinear, invGamma);
    }
    return encoded;
}

BayerEvaluatedPixel evaluateBayerPixel(const RawPlaneAccessor& accessor,
                                       const RawImageParameters& parameters,
                                       const QPoint& sourcePixel,
                                       DisplayColorSpace targetSpace,
                                       bool forceDemosaic) {
    BayerEvaluatedPixel result{};
    if (!parameters.demosaic && !forceDemosaic) {
        const auto sample = accessor.bayerAtSourcePixel(sourcePixel);
        const double normalized =
            sample && parameters.maximumSampleValue() > 0
                ? std::clamp(sample->value / static_cast<double>(parameters.maximumSampleValue()), 0.0, 1.0)
                : 0.0;
        if (!parameters.colorRendering) {
            result.linearSrgb = {normalized, normalized, normalized};
        } else {
            const auto channel = sample ? sample->channel
                                        : RawPlaneAccessor::channelAtSourcePixel(
                                              parameters.bayerPattern, sourcePixel, parameters.bayerSampling);
            if (channel == BayerSampleChannel::Red) result.linearSrgb[0] = normalized;
            else if (channel == BayerSampleChannel::Blue) result.linearSrgb[2] = normalized;
            else result.linearSrgb[1] = normalized;
        }
        result.displayRgb = result.linearSrgb;
        result.displayBytes = {toByte(result.displayRgb[0]), toByte(result.displayRgb[1]),
                               toByte(result.displayRgb[2])};
        return result;
    }

    const int white = parameters.whiteLevel > parameters.blackLevel
                          ? parameters.whiteLevel
                          : parameters.maximumSampleValue();
    const double levelRange = white > parameters.blackLevel
                                  ? static_cast<double>(white - parameters.blackLevel)
                                  : 0.0;
    const auto normalized = [&](const QPoint& point) {
        const auto sample = accessor.bayerAtSourcePixel(point);
        if (!sample || levelRange <= 0.0) return 0.0;
        return std::clamp((sample->value - parameters.blackLevel) / levelRange, 0.0, 1.0);
    };

    std::array<double, 3> sums{};
    std::array<double, 3> peaks{};
    std::array<int, 3> counts{};
    const int radius = bayerSampleBlockSize(parameters.bayerSampling);
    const int maxX = std::max(0, parameters.size.width() - 1);
    const int maxY = std::max(0, parameters.size.height() - 1);
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const QPoint point(std::clamp(sourcePixel.x() + dx, 0, maxX),
                               std::clamp(sourcePixel.y() + dy, 0, maxY));
            const BayerSampleChannel channel =
                RawPlaneAccessor::channelAtSourcePixel(parameters.bayerPattern, point,
                                                       parameters.bayerSampling);
            const std::size_t index = channel == BayerSampleChannel::Red
                                          ? 0
                                      : channel == BayerSampleChannel::Blue ? 2 : 1;
            const double sample = normalized(point);
            sums[index] += sample;
            peaks[index] = std::max(peaks[index], sample);
            ++counts[index];
        }
    }

    std::array<double, 3> linear{};
    for (std::size_t channel = 0; channel < linear.size(); ++channel) {
        linear[channel] = counts[channel] > 0 ? sums[channel] / counts[channel] : 0.0;
    }
    const auto balanced = limitBayerHighlights(linear, peaks, parameters.whiteBalanceGains);
    for (std::size_t output = 0; output < result.linearSrgb.size(); ++output) {
        double corrected = 0.0;
        for (std::size_t input = 0; input < balanced.size(); ++input) {
            corrected += parameters.colorCorrectionMatrix[output * 3 + input] * balanced[input];
        }
        result.linearSrgb[output] = std::clamp(corrected, 0.0, 1.0);
    }
    result.displayRgb = encodeBayerDisplayRgb(result.linearSrgb, parameters.displayGamma, targetSpace);
    result.displayBytes = {toByte(result.displayRgb[0]), toByte(result.displayRgb[1]),
                           toByte(result.displayRgb[2])};
    return result;
}

QImage renderBayerImage(const QByteArray& bytes, const RawImageParameters& parameters,
                        const QSize& outputSize, const std::function<bool()>& cancelled) {
    const DisplayColorSpace displaySpace = currentDisplayColorSpace();
    QImage image = convertBayer(bytes, parameters,
                                outputSize.isEmpty() ? parameters.size : outputSize,
                                displaySpace, cancelled);
    image.setColorSpace(displayQColorSpace(displaySpace));
    return image;
}

} // namespace mvpview
