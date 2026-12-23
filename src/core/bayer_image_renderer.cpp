#include "core/bayer_image_renderer.h"

#include "core/color_conversion.h"
#include "core/raw_plane_access.h"

#include <QColorSpace>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <optional>
#include <thread>
#include <vector>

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

const std::array<double, 9>& cachedBayerGamutMatrix(DisplayColorSpace targetSpace) {
    static const std::array<std::array<double, 9>, 4> matrices = {
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(DisplayColorSpace::Srgb)),
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(DisplayColorSpace::DisplayP3)),
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(DisplayColorSpace::AdobeRgb)),
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(DisplayColorSpace::Bt2020)),
    };
    const auto idx = static_cast<std::size_t>(targetSpace);
    if (idx < matrices.size()) return matrices[idx];
    return matrices[0];
}

void unpackBayerRowNormalized(const char* rawRow, int rowY, int width,
                              const RawImageParameters& parameters,
                              float* dstPadded, int pad, float blackLevel, float invRange,
                              const float* normLut) {
    float* out = dstPadded + pad;
    const bool perChannelBlack = parameters.hasChannelBlackOffsets();
    const int blockEdge = std::max(1, bayerSampleBlockSize(parameters.bayerSampling));
    const int rowParity = (rowY / blockEdge) & 1;
    const float whiteF = static_cast<float>(parameters.whiteLevel > parameters.blackLevel
                                                ? parameters.whiteLevel
                                                : parameters.maximumSampleValue());
    const float b0 = static_cast<float>(
        parameters.blackLevel + parameters.channelBlackOffsets[static_cast<std::size_t>(rowParity * 2)]);
    const float b1 = static_cast<float>(
        parameters.blackLevel + parameters.channelBlackOffsets[static_cast<std::size_t>(rowParity * 2 + 1)]);
    const float inv0 = 1.0F / std::max(1.0F, whiteF - b0);
    const float inv1 = 1.0F / std::max(1.0F, whiteF - b1);
    const auto normalize = [&](unsigned v, int x) -> float {
        if (perChannelBlack) {
            const bool oddCol = ((x / blockEdge) & 1) != 0;
            return std::clamp((static_cast<float>(v) - (oddCol ? b1 : b0)) * (oddCol ? inv1 : inv0),
                              0.0F, 1.0F);
        }
        return normLut ? normLut[v] : std::clamp((static_cast<float>(v) - blackLevel) * invRange, 0.0F, 1.0F);
    };
    switch (parameters.format) {
    case RawPixelFormat::MipiRaw10: {
        const auto* p = reinterpret_cast<const uchar*>(rawRow);
        int x = 0;
        for (; x + 4 <= width; x += 4, p += 5) {
            const uchar low = p[4];
            const unsigned v0 = (unsigned(p[0]) << 2) | (low & 0x03U);
            const unsigned v1 = (unsigned(p[1]) << 2) | ((low >> 2) & 0x03U);
            const unsigned v2 = (unsigned(p[2]) << 2) | ((low >> 4) & 0x03U);
            const unsigned v3 = (unsigned(p[3]) << 2) | ((low >> 6) & 0x03U);
            if (!perChannelBlack && normLut) {
                out[x + 0] = normLut[v0];
                out[x + 1] = normLut[v1];
                out[x + 2] = normLut[v2];
                out[x + 3] = normLut[v3];
            } else {
                out[x + 0] = normalize(v0, x + 0);
                out[x + 1] = normalize(v1, x + 1);
                out[x + 2] = normalize(v2, x + 2);
                out[x + 3] = normalize(v3, x + 3);
            }
        }
        for (; x < width; ++x) {
            const int lane = x & 3;
            const auto* g = reinterpret_cast<const uchar*>(rawRow + (x / 4) * 5);
            const unsigned v = (unsigned(g[lane]) << 2) | ((g[4] >> (lane * 2)) & 0x03U);
            out[x] = normalize(v, x);
        }
        break;
    }
    case RawPixelFormat::MipiRaw12: {
        const auto* p = reinterpret_cast<const uchar*>(rawRow);
        int x = 0;
        for (; x + 2 <= width; x += 2, p += 3) {
            const uchar low = p[2];
            const unsigned v0 = (unsigned(p[0]) << 4) | (low & 0x0FU);
            const unsigned v1 = (unsigned(p[1]) << 4) | (low >> 4);
            if (!perChannelBlack && normLut) {
                out[x + 0] = normLut[v0];
                out[x + 1] = normLut[v1];
            } else {
                out[x + 0] = normalize(v0, x + 0);
                out[x + 1] = normalize(v1, x + 1);
            }
        }
        if (x < width) {
            const unsigned v0 = (unsigned(p[0]) << 4) | (p[2] & 0x0FU);
            out[x] = normalize(v0, x);
        }
        break;
    }
    case RawPixelFormat::Raw16: {
        const int validBits = parameters.validBits();
        const int shift = 16 - validBits;
        const quint16 mask = validBits < 16 ? static_cast<quint16>((1U << validBits) - 1U) : 0xFFFFU;
        const bool msb = parameters.msbAligned;
        const bool le = parameters.littleEndian;
        if (!perChannelBlack && normLut) {
            for (int x = 0; x < width; ++x) {
                quint16 v = read16(rawRow + x * 2, le);
                if (validBits < 16) v = msb ? static_cast<quint16>(v >> shift) : static_cast<quint16>(v & mask);
                out[x] = normLut[v];
            }
        } else if (perChannelBlack) {
            for (int x = 0; x < width; ++x) {
                quint16 v = read16(rawRow + x * 2, le);
                if (validBits < 16) v = msb ? static_cast<quint16>(v >> shift) : static_cast<quint16>(v & mask);
                const bool oddCol = ((x / blockEdge) & 1) != 0;
                out[x] = std::clamp((float(v) - (oddCol ? b1 : b0)) * (oddCol ? inv1 : inv0),
                                    0.0F, 1.0F);
            }
        } else {
            for (int x = 0; x < width; ++x) {
                quint16 v = read16(rawRow + x * 2, le);
                if (validBits < 16) v = msb ? static_cast<quint16>(v >> shift) : static_cast<quint16>(v & mask);
                out[x] = std::clamp((float(v) - blackLevel) * invRange, 0.0F, 1.0F);
            }
        }
        break;
    }
    default:
        std::fill_n(out, width, 0.0F);
        break;
    }
    for (int i = 0; i < pad; ++i) {
        dstPadded[i] = out[0];
        out[width + i] = out[width - 1];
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
    const int outW = outputSize.width();
    const int outH = outputSize.height();
    const int maximum = parameters.whiteLevel > parameters.blackLevel
                            ? parameters.whiteLevel
                            : parameters.maximumSampleValue();
    const double levelRange = maximum > parameters.blackLevel
                                  ? static_cast<double>(maximum - parameters.blackLevel)
                                  : 1.0;
    const float invRange = static_cast<float>(1.0 / levelRange);
    const float blackF = static_cast<float>(parameters.blackLevel);
    const double maxSample = static_cast<double>(std::max(1, parameters.maximumSampleValue()));
    const auto& gains = parameters.whiteBalanceGains;
    const float gR = static_cast<float>(gains[0]);
    const float gG = static_cast<float>(gains[1]);
    const float gB = static_cast<float>(gains[2]);
    const float commonWhite = std::min({gR, gG, gB});
    const auto& gamutMatrixD = cachedBayerGamutMatrix(displaySpace);
    std::array<float, 9> ccm{}, gamut{};
    for (std::size_t i = 0; i < 9; ++i) {
        ccm[i] = static_cast<float>(parameters.colorCorrectionMatrix[i]);
        gamut[i] = static_cast<float>(gamutMatrixD[i]);
    }
    const DisplayTransfer targetTransfer = displayTransfer(displaySpace);
    const bool useDisplayTransfer =
        displaySpace != DisplayColorSpace::Srgb && std::abs(parameters.displayGamma - 2.2) < 0.001;
    const double invGamma = 1.0 / std::max(parameters.displayGamma, 0.001);

    // Use 16-bit spacing in the first 1/64 of the linear range. Uniform
    // 12-bit spacing would map sensor values 1..7 to black before gamma.
    constexpr int kLutMax = 4096;
    constexpr int kShadowMax = 1024;
    std::array<uchar, kLutMax + 1> encodeLut{};
    std::array<uchar, kShadowMax + 1> shadowLut{};
    const auto encode = [&](double lin) {
        const double enc = useDisplayTransfer ? encodeForDisplay(lin, targetTransfer)
                                              : std::pow(lin, invGamma);
        return static_cast<uchar>(toByte(enc));
    };
    for (std::size_t i = 0; i < encodeLut.size(); ++i)
        encodeLut[i] = encode(static_cast<double>(i) / kLutMax);
    for (std::size_t i = 0; i < shadowLut.size(); ++i)
        shadowLut[i] = encode(static_cast<double>(i) / 65535.0);
    const auto displayByte = [&](float value) {
        if (value < 1.0F / 64)
            return shadowLut[static_cast<std::size_t>(value * 65535.0F + 0.5F)];
        return encodeLut[static_cast<std::size_t>(value * kLutMax + 0.5F)];
    };

    // Precompute sensor normalization LUT for <=12-bit RAW formats.
    const int maxRawSample = parameters.maximumSampleValue();
    std::vector<float> normLut;
    if (!parameters.hasChannelBlackOffsets() &&
        (parameters.format == RawPixelFormat::MipiRaw10 ||
         parameters.format == RawPixelFormat::MipiRaw12 ||
         (parameters.format == RawPixelFormat::Raw16 && maxRawSample <= 4095))) {
        const int lutCount = std::max(4096, maxRawSample + 1);
        normLut.resize(static_cast<std::size_t>(lutCount));
        for (int v = 0; v < lutCount; ++v) {
            normLut[static_cast<std::size_t>(v)] =
                std::clamp((float(v) - blackF) * invRange, 0.0F, 1.0F);
        }
    }
    const float* normLutPtr = normLut.empty() ? nullptr : normLut.data();

    QImage image(outputSize, QImage::Format_RGBA8888);
    if (image.isNull()) return {};

    const bool fullSize = outputSize == parameters.size;
    const int radius = bayerSampleBlockSize(parameters.bayerSampling);
    const int patternPeriod = radius * 2;
    std::array<std::array<int, 4>, 4> cfaLut{};
    for (int py = 0; py < patternPeriod; ++py) {
        for (int px = 0; px < patternPeriod; ++px) {
            cfaLut[static_cast<std::size_t>(py)][static_cast<std::size_t>(px)] =
                cfaChannel(parameters.bayerPattern, parameters.bayerSampling, px, py);
        }
    }

    // For non-demosaic mode, keep the exact direct pixel path (fast, 1 unpack per pixel).
    if (!parameters.demosaic) {
        for (int y = 0; y < outH; ++y) {
            if (cancelled && cancelled()) return {};
            auto* destination = image.scanLine(y);
            const int centerY = fullSize ? y
                : std::clamp(static_cast<int>((y + 0.5) * height / outH), 0, height - 1);
            for (int x = 0; x < outW; ++x) {
                const int centerX = fullSize ? x
                    : std::clamp(static_cast<int>((x + 0.5) * width / outW), 0, width - 1);
                const uchar encoded = static_cast<uchar>(
                    toByte(packedBayerValue(bytes, parameters, centerX, centerY).value_or(0) / maxSample));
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
            }
        }
        return image;
    }

    // Precompute output-to-source X map when scaled.
    std::vector<int> centerXMap;
    if (!fullSize) {
        centerXMap.resize(static_cast<std::size_t>(outW));
        for (int x = 0; x < outW; ++x) {
            centerXMap[static_cast<std::size_t>(x)] =
                std::clamp(static_cast<int>((x + 0.5) * width / outW), 0, width - 1);
        }
    }

    // Precompute 2x2 standard Bayer site role for each (y&1, x&1):
    // 0 = R, 1 = G on R-row (horiz=R, vert=B), 2 = G on B-row (horiz=B, vert=R), 3 = B.
    std::array<std::array<int, 2>, 2> siteRole{};
    if (radius == 1) {
        for (int py = 0; py < 2; ++py) {
            const bool hasR = cfaLut[static_cast<std::size_t>(py)][0] == 0 ||
                              cfaLut[static_cast<std::size_t>(py)][1] == 0;
            for (int px = 0; px < 2; ++px) {
                const int ch = cfaLut[static_cast<std::size_t>(py)][static_cast<std::size_t>(px)];
                siteRole[static_cast<std::size_t>(py)][static_cast<std::size_t>(px)] =
                    ch == 0 ? 0 : ch == 2 ? 3 : (hasR ? 1 : 2);
            }
        }
    }

    std::atomic<bool> aborted{false};
    const auto processBand = [&](int yBegin, int yEnd) {
        const int windowSize = radius * 2 + 1;
        const int paddedWidth = width + radius * 2;
        std::vector<float> ringStorage(static_cast<std::size_t>(windowSize) *
                                       static_cast<std::size_t>(paddedWidth));
        std::vector<int> ringRowIndex(static_cast<std::size_t>(windowSize), -1);
        const char* basePtr = bytes.constData();

        const auto getRow = [&](int sy) -> const float* {
            const int clampedY = std::clamp(sy, 0, height - 1);
            const std::size_t slot = static_cast<std::size_t>(clampedY % windowSize);
            float* buf = ringStorage.data() + slot * static_cast<std::size_t>(paddedWidth);
            if (ringRowIndex[slot] != clampedY) {
                unpackBayerRowNormalized(basePtr + clampedY * stride, clampedY, width, parameters,
                                         buf, radius, blackF, invRange, normLutPtr);
                ringRowIndex[slot] = clampedY;
            }
            return buf + radius;
        };

        const auto shadeAndStore = [&](uchar* dst, float linR, float linG, float linB,
                                       float peakR, float peakG, float peakB) {
            float balR = linR * gR;
            float balG = linG * gG;
            float balB = linB * gB;
            const float rawPeak = std::max({peakR, peakG, peakB});
            if (rawPeak > 0.90F && commonWhite > 0.0F) {
                const float lowestPeak = std::min({peakR * gR, peakG * gG, peakB * gB});
                const float highlight = std::min(rawPeak, lowestPeak / commonWhite);
                const float t = std::clamp((highlight - 0.90F) * 20.0F, 0.0F, 1.0F);
                const float strength = t * t * (3.0F - 2.0F * t);
                const float ceiling = commonWhite * rawPeak;
                const float neutral = (std::min(balR, ceiling) +
                                       std::min(balG, ceiling) +
                                       std::min(balB, ceiling)) * (1.0F / 3.0F);
                balR += (neutral - balR) * strength;
                balG += (neutral - balG) * strength;
                balB += (neutral - balB) * strength;
            }
            const float sR = std::clamp(ccm[0] * balR + ccm[1] * balG + ccm[2] * balB, 0.0F, 1.0F);
            const float sG = std::clamp(ccm[3] * balR + ccm[4] * balG + ccm[5] * balB, 0.0F, 1.0F);
            const float sB = std::clamp(ccm[6] * balR + ccm[7] * balG + ccm[8] * balB, 0.0F, 1.0F);

            const float dR = std::clamp(gamut[0] * sR + gamut[1] * sG + gamut[2] * sB, 0.0F, 1.0F);
            const float dG = std::clamp(gamut[3] * sR + gamut[4] * sG + gamut[5] * sB, 0.0F, 1.0F);
            const float dB = std::clamp(gamut[6] * sR + gamut[7] * sG + gamut[8] * sB, 0.0F, 1.0F);

            dst[0] = displayByte(dR);
            dst[1] = displayByte(dG);
            dst[2] = displayByte(dB);
            dst[3] = 255;
        };

        const auto evalGeneric = [&](uchar* dst, int cx, int cy, const float* const* rows) {
            float sum[3] = {0.0F, 0.0F, 0.0F};
            float peak[3] = {0.0F, 0.0F, 0.0F};
            int cnt[3] = {0, 0, 0};
            for (int dy = -radius; dy <= radius; ++dy) {
                const int sy = std::clamp(cy + dy, 0, height - 1);
                const int py = sy % patternPeriod;
                const float* row = rows[dy + radius];
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int sx = std::clamp(cx + dx, 0, width - 1);
                    const int ch = cfaLut[static_cast<std::size_t>(py)]
                                         [static_cast<std::size_t>(sx % patternPeriod)];
                    const float s = row[sx];
                    sum[ch] += s;
                    if (s > peak[ch]) peak[ch] = s;
                    ++cnt[ch];
                }
            }
            shadeAndStore(dst,
                          cnt[0] ? sum[0] / float(cnt[0]) : 0.0F,
                          cnt[1] ? sum[1] / float(cnt[1]) : 0.0F,
                          cnt[2] ? sum[2] / float(cnt[2]) : 0.0F,
                          peak[0], peak[1], peak[2]);
        };

        const float* rows[5]{};
        for (int y = yBegin; y < yEnd; ++y) {
            if ((y & 15) == 0 && ((cancelled && cancelled()) || aborted.load(std::memory_order_relaxed))) {
                aborted.store(true, std::memory_order_relaxed);
                return;
            }
            const int cy = fullSize ? y
                : std::clamp(static_cast<int>((y + 0.5) * height / outH), 0, height - 1);
            for (int dy = -radius; dy <= radius; ++dy) rows[dy + radius] = getRow(cy + dy);
            uchar* destination = image.scanLine(y);

            if (radius == 1 && cy > 0 && cy < height - 1) {
                const float* r0 = rows[0];
                const float* r1 = rows[1];
                const float* r2 = rows[2];
                const auto& rowRoles = siteRole[static_cast<std::size_t>(cy & 1)];
                for (int x = 0; x < outW; ++x) {
                    const int cx = fullSize ? x : centerXMap[static_cast<std::size_t>(x)];
                    uchar* dst = destination + x * 4;
                    if (cx <= 0 || cx >= width - 1) {
                        evalGeneric(dst, cx, cy, rows);
                        continue;
                    }
                    const int role = rowRoles[static_cast<std::size_t>(cx & 1)];
                    if (role == 0) { // R center
                        const float c = r1[cx];
                        const float g0 = r0[cx], g1 = r2[cx], g2 = r1[cx - 1], g3 = r1[cx + 1];
                        const float b0 = r0[cx - 1], b1 = r0[cx + 1], b2 = r2[cx - 1], b3 = r2[cx + 1];
                        shadeAndStore(dst,
                                      c, (g0 + g1 + g2 + g3) * 0.25F, (b0 + b1 + b2 + b3) * 0.25F,
                                      c, std::max({g0, g1, g2, g3}), std::max({b0, b1, b2, b3}));
                    } else if (role == 3) { // B center
                        const float c = r1[cx];
                        const float g0 = r0[cx], g1 = r2[cx], g2 = r1[cx - 1], g3 = r1[cx + 1];
                        const float a0 = r0[cx - 1], a1 = r0[cx + 1], a2 = r2[cx - 1], a3 = r2[cx + 1];
                        shadeAndStore(dst,
                                      (a0 + a1 + a2 + a3) * 0.25F, (g0 + g1 + g2 + g3) * 0.25F, c,
                                      std::max({a0, a1, a2, a3}), std::max({g0, g1, g2, g3}), c);
                    } else if (role == 1) { // G on R-row: horiz=R, vert=B
                        const float g0 = r1[cx], g1 = r0[cx - 1], g2 = r0[cx + 1],
                                    g3 = r2[cx - 1], g4 = r2[cx + 1];
                        const float h0 = r1[cx - 1], h1 = r1[cx + 1];
                        const float v0 = r0[cx], v1 = r2[cx];
                        shadeAndStore(dst,
                                      (h0 + h1) * 0.5F, (g0 + g1 + g2 + g3 + g4) * 0.2F, (v0 + v1) * 0.5F,
                                      std::max(h0, h1), std::max({g0, g1, g2, g3, g4}), std::max(v0, v1));
                    } else { // G on B-row: horiz=B, vert=R
                        const float g0 = r1[cx], g1 = r0[cx - 1], g2 = r0[cx + 1],
                                    g3 = r2[cx - 1], g4 = r2[cx + 1];
                        const float v0 = r0[cx], v1 = r2[cx];
                        const float h0 = r1[cx - 1], h1 = r1[cx + 1];
                        shadeAndStore(dst,
                                      (v0 + v1) * 0.5F, (g0 + g1 + g2 + g3 + g4) * 0.2F, (h0 + h1) * 0.5F,
                                      std::max(v0, v1), std::max({g0, g1, g2, g3, g4}), std::max(h0, h1));
                    }
                }
            } else {
                for (int x = 0; x < outW; ++x) {
                    const int cx = fullSize ? x : centerXMap[static_cast<std::size_t>(x)];
                    evalGeneric(destination + x * 4, cx, cy, rows);
                }
            }
        }
    };

    const unsigned hwThreads = std::max(1U, std::thread::hardware_concurrency());
    const int workerCount = (qint64(outW) * outH >= 250'000 && outH >= 64)
        ? std::min<int>(static_cast<int>(hwThreads), 6)
        : 1;
    if (workerCount <= 1) {
        processBand(0, outH);
    } else {
        std::vector<std::thread> workers;
        workers.reserve(static_cast<std::size_t>(workerCount - 1));
        for (int t = 1; t < workerCount; ++t) {
            const int yBegin = (outH * t) / workerCount;
            const int yEnd = (outH * (t + 1)) / workerCount;
            workers.emplace_back(processBand, yBegin, yEnd);
        }
        processBand(0, outH / workerCount);
        for (auto& worker : workers) worker.join();
    }
    if (aborted.load(std::memory_order_relaxed)) return {};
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
    const auto& gamutMatrix = cachedBayerGamutMatrix(targetSpace);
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
    const double invLevelRange = levelRange > 0.0 ? 1.0 / levelRange : 0.0;

    std::array<double, 3> sums{};
    std::array<double, 3> peaks{};
    std::array<int, 3> counts{};
    const bool perChannelBlack = parameters.hasChannelBlackOffsets();
    const int radius = bayerSampleBlockSize(parameters.bayerSampling);
    const int maxX = std::max(0, parameters.size.width() - 1);
    const int maxY = std::max(0, parameters.size.height() - 1);
    for (int dy = -radius; dy <= radius; ++dy) {
        const int sy = std::clamp(sourcePixel.y() + dy, 0, maxY);
        for (int dx = -radius; dx <= radius; ++dx) {
            const int sx = std::clamp(sourcePixel.x() + dx, 0, maxX);
            const auto bayerSample = accessor.bayerAtSourcePixel(QPoint(sx, sy));
            if (!bayerSample) continue;
            const std::size_t index = bayerSample->channel == BayerSampleChannel::Red
                                          ? 0
                                      : bayerSample->channel == BayerSampleChannel::Blue ? 2 : 1;
            double sample = 0.0;
            if (perChannelBlack) {
                const std::size_t site =
                    static_cast<std::size_t>((((sy / radius) & 1) << 1) | ((sx / radius) & 1));
                const double black =
                    static_cast<double>(parameters.blackLevel + parameters.channelBlackOffsets[site]);
                const double range = static_cast<double>(white) - black;
                sample = range > 0.0 ? std::clamp((bayerSample->value - black) / range, 0.0, 1.0) : 0.0;
            } else {
                sample = invLevelRange > 0.0
                    ? std::clamp((bayerSample->value - parameters.blackLevel) * invLevelRange, 0.0, 1.0)
                    : 0.0;
            }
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
