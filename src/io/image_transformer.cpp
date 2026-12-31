#include "core/format_registry.h"
#include "io/image_transformer.h"
#include "platform/legacy_compat.h"

#include "io/jxl_exr_decoder.h"
#include "io/metadata_writer.h"
#include "io/qt_image_decoder.h"
#include "io/raw_image_decoder.h"
#include "io/raw_preset_store.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QColorSpace>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

namespace mvpview {
namespace {

double cubicWeight(double value) {
    // Keys' cubic convolution with a=-0.5 (Catmull-Rom): interpolating, sharp, and separable.
    const double x = std::abs(value);
    if (x <= 1.0) return 1.5 * x * x * x - 2.5 * x * x + 1.0;
    if (x < 2.0) return -0.5 * x * x * x + 2.5 * x * x - 4.0 * x + 2.0;
    return 0.0;
}

std::size_t planeIndex(int x, int y, int width) {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
           static_cast<std::size_t>(x);
}

struct CubicTap4 {
    std::array<int, 4> index{};
    std::array<float, 4> weight{};
};

std::vector<CubicTap4> buildCubicTaps(int sourceExtent, int targetExtent) {
    std::vector<CubicTap4> taps(static_cast<std::size_t>(targetExtent));
    const double scale = static_cast<double>(sourceExtent) / static_cast<double>(targetExtent);
    for (int i = 0; i < targetExtent; ++i) {
        const double srcPos = (i + 0.5) * scale - 0.5;
        const int base = static_cast<int>(std::floor(srcPos));
        double sum = 0.0;
        std::array<double, 4> w{};
        auto& tap = taps[static_cast<std::size_t>(i)];
        for (int k = 0; k < 4; ++k) {
            const int sampleIdx = base + (k - 1);
            tap.index[static_cast<std::size_t>(k)] = std::clamp(sampleIdx, 0, sourceExtent - 1);
            w[static_cast<std::size_t>(k)] = cubicWeight(srcPos - sampleIdx);
            sum += w[static_cast<std::size_t>(k)];
        }
        const double inv = sum != 0.0 ? 1.0 / sum : 0.0;
        for (int k = 0; k < 4; ++k) {
            tap.weight[static_cast<std::size_t>(k)] = static_cast<float>(w[static_cast<std::size_t>(k)] * inv);
        }
    }
    return taps;
}

template <typename Fn>
void runParallelBands(int rows, qint64 workPixels, Fn&& fn) {
    const unsigned hw = std::max(1U, std::thread::hardware_concurrency());
    const int threads = (workPixels >= 250'000 && rows >= 64)
        ? std::min<int>(static_cast<int>(hw), 6)
        : 1;
    if (threads <= 1) {
        fn(0, rows);
        return;
    }
    std::vector<std::thread> workers;
    workers.reserve(static_cast<std::size_t>(threads - 1));
    std::mutex exceptionMutex;
    std::exception_ptr firstException;
    const auto captureException = [&] {
        std::lock_guard lock(exceptionMutex);
        if (!firstException) firstException = std::current_exception();
    };
    auto joinWorkers = qScopeGuard([&] {
        for (auto& worker : workers) {
            if (worker.joinable()) worker.join();
        }
    });
    std::vector<std::pair<int, int>> fallbackBands;
    for (int t = 1; t < threads; ++t) {
        const int y0 = (rows * t) / threads;
        const int y1 = (rows * (t + 1)) / threads;
        try {
            workers.emplace_back([&, y0, y1] {
                try {
                    fn(y0, y1);
                } catch (...) {
                    captureException();
                }
            });
        } catch (const std::system_error&) {
            fallbackBands.emplace_back(y0, y1);
        }
    }
    try {
        fn(0, rows / threads);
        for (const auto& [y0, y1] : fallbackBands) fn(y0, y1);
    } catch (...) {
        captureException();
    }
    // Join all workers before rethrowing so no joinable std::thread unwinds.
    joinWorkers.dismiss();
    for (auto& worker : workers) {
        if (worker.joinable()) worker.join();
    }
    if (firstException) std::rethrow_exception(firstException);
}

template <typename T>
std::vector<T> resizePlane(const std::vector<T>& source, int sourceWidth, int sourceHeight,
                           int targetWidth, int targetHeight, int maximum) {
    std::vector<T> result(static_cast<std::size_t>(targetWidth) *
                          static_cast<std::size_t>(targetHeight));
    const auto xTaps = buildCubicTaps(sourceWidth, targetWidth);
    const auto yTaps = buildCubicTaps(sourceHeight, targetHeight);
    const float maxF = static_cast<float>(maximum);

    // 2-pass separable Catmull-Rom executed in L2-resident horizontal strips.
    runParallelBands(targetHeight, qint64(targetWidth) * targetHeight, [&](int yBegin, int yEnd) {
        constexpr int kStrip = 64;
        std::vector<float> horiz;
        for (int stripY = yBegin; stripY < yEnd; stripY += kStrip) {
            const int stripEnd = std::min(stripY + kStrip, yEnd);
            int syMin = sourceHeight - 1;
            int syMax = 0;
            for (int y = stripY; y < stripEnd; ++y) {
                for (int sy : yTaps[static_cast<std::size_t>(y)].index) {
                    syMin = std::min(syMin, sy);
                    syMax = std::max(syMax, sy);
                }
            }
            const int neededRows = syMax - syMin + 1;
            horiz.resize(static_cast<std::size_t>(neededRows) * static_cast<std::size_t>(targetWidth));
            for (int sy = syMin; sy <= syMax; ++sy) {
                const T* srcRow = source.data() + planeIndex(0, sy, sourceWidth);
                float* dstRow = horiz.data() + static_cast<std::size_t>(sy - syMin) *
                                               static_cast<std::size_t>(targetWidth);
                for (int x = 0; x < targetWidth; ++x) {
                    const auto& t = xTaps[static_cast<std::size_t>(x)];
                    dstRow[x] = srcRow[t.index[0]] * t.weight[0] +
                                srcRow[t.index[1]] * t.weight[1] +
                                srcRow[t.index[2]] * t.weight[2] +
                                srcRow[t.index[3]] * t.weight[3];
                }
            }
            for (int y = stripY; y < stripEnd; ++y) {
                const auto& ty = yTaps[static_cast<std::size_t>(y)];
                const float* r0 = horiz.data() + static_cast<std::size_t>(ty.index[0] - syMin) * static_cast<std::size_t>(targetWidth);
                const float* r1 = horiz.data() + static_cast<std::size_t>(ty.index[1] - syMin) * static_cast<std::size_t>(targetWidth);
                const float* r2 = horiz.data() + static_cast<std::size_t>(ty.index[2] - syMin) * static_cast<std::size_t>(targetWidth);
                const float* r3 = horiz.data() + static_cast<std::size_t>(ty.index[3] - syMin) * static_cast<std::size_t>(targetWidth);
                const float w0 = ty.weight[0], w1 = ty.weight[1], w2 = ty.weight[2], w3 = ty.weight[3];
                T* outRow = result.data() + planeIndex(0, y, targetWidth);
                for (int x = 0; x < targetWidth; ++x) {
                    const float val = r0[x] * w0 + r1[x] * w1 + r2[x] * w2 + r3[x] * w3;
                    outRow[x] = static_cast<T>(std::clamp(static_cast<int>(std::lround(val)), 0, maximum));
                    (void)maxF;
                }
            }
        }
    });
    return result;
}

template <typename T>
std::vector<T> rotatePlane(const std::vector<T>& source, int width, int height,
                           QuarterTurn direction) {
    std::vector<T> result(source.size());
    const int targetWidth = height;
    const bool cw = direction == QuarterTurn::Clockwise;
    constexpr int kTile = 32;
    // 32x32 cache-blocked transpose keeps both source reads and destination writes in L1 cache.
    for (int by = 0; by < height; by += kTile) {
        const int yEnd = std::min(by + kTile, height);
        for (int bx = 0; bx < width; bx += kTile) {
            const int xEnd = std::min(bx + kTile, width);
            for (int y = by; y < yEnd; ++y) {
                const T* srcRow = source.data() + planeIndex(0, y, width);
                const int tx = cw ? height - 1 - y : y;
                for (int x = bx; x < xEnd; ++x) {
                    const int ty = cw ? x : width - 1 - x;
                    result[planeIndex(tx, ty, targetWidth)] = srcRow[x];
                }
            }
        }
    }
    return result;
}

QImage rotateEncoded90(const QImage& input, QuarterTurn direction) {
    if (input.isNull()) return {};
    const int w = input.width();
    const int h = input.height();
    const bool cw = direction == QuarterTurn::Clockwise;
    const QImage::Format fmt = input.format();
    const int bpp = (fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32 ||
                     fmt == QImage::Format_ARGB32_Premultiplied ||
                     fmt == QImage::Format_RGBA8888 || fmt == QImage::Format_RGBX8888 ||
                     fmt == QImage::Format_RGBA8888_Premultiplied) ? 4
                  : (fmt == QImage::Format_RGBA64 || fmt == QImage::Format_RGBX64 ||
                     fmt == QImage::Format_RGBA64_Premultiplied) ? 8
                  : 0;
    if (bpp == 0) {
        QTransform transform;
        transform.rotate(cw ? 90 : -90);
        return input.transformed(transform);
    }
    QImage output(h, w, fmt);
    if (output.isNull()) return {};
    output.setColorSpace(input.colorSpace());
    output.setDotsPerMeterX(input.dotsPerMeterY());
    output.setDotsPerMeterY(input.dotsPerMeterX());

    constexpr int kTile = 32;
    const uchar* srcBase = input.constBits();
    const qsizetype srcStride = input.bytesPerLine();
    uchar* dstBase = output.bits();
    const qsizetype dstStride = output.bytesPerLine();

    auto runBand = [&](int yBegin, int yEnd) {
        if (bpp == 4) {
            for (int by = yBegin; by < yEnd; by += kTile) {
                const int byEnd = std::min(by + kTile, yEnd);
                for (int bx = 0; bx < w; bx += kTile) {
                    const int bxEnd = std::min(bx + kTile, w);
                    for (int y = by; y < byEnd; ++y) {
                        const auto* sRow = reinterpret_cast<const quint32*>(srcBase + y * srcStride);
                        const int tx = cw ? (h - 1 - y) : y;
                        for (int x = bx; x < bxEnd; ++x) {
                            const int ty = cw ? x : (w - 1 - x);
                            reinterpret_cast<quint32*>(dstBase + ty * dstStride)[tx] = sRow[x];
                        }
                    }
                }
            }
        } else {
            for (int by = yBegin; by < yEnd; by += kTile) {
                const int byEnd = std::min(by + kTile, yEnd);
                for (int bx = 0; bx < w; bx += kTile) {
                    const int bxEnd = std::min(bx + kTile, w);
                    for (int y = by; y < byEnd; ++y) {
                        const auto* sRow = reinterpret_cast<const quint64*>(srcBase + y * srcStride);
                        const int tx = cw ? (h - 1 - y) : y;
                        for (int x = bx; x < bxEnd; ++x) {
                            const int ty = cw ? x : (w - 1 - x);
                            reinterpret_cast<quint64*>(dstBase + ty * dstStride)[tx] = sRow[x];
                        }
                    }
                }
            }
        }
    };
    runParallelBands(h, qint64(w) * h, runBand);
    return output;
}

QImage bicubicImage(const QImage& input, const QSize& size) {
    if (input.isNull() || size.isEmpty()) return {};
    const int dstW = size.width();
    const int dstH = size.height();
    if (input.depth() > 32) {
        const QImage source = input.format() == QImage::Format_RGBA64_Premultiplied
            ? input : input.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        if (source.isNull()) return {};
        QImage result(size, QImage::Format_RGBA64_Premultiplied);
        if (result.isNull()) return {};
        const auto xTaps = buildCubicTaps(source.width(), dstW);
        const auto yTaps = buildCubicTaps(source.height(), dstH);
        const int srcH = source.height();
        runParallelBands(dstH, qint64(dstW) * dstH, [&](int yBegin, int yEnd) {
            constexpr int kStrip = 64;
            std::vector<float> horiz;
            const std::size_t rowFloats = static_cast<std::size_t>(dstW) * 4;
            for (int stripY = yBegin; stripY < yEnd; stripY += kStrip) {
                const int stripEnd = std::min(stripY + kStrip, yEnd);
                int syMin = srcH - 1, syMax = 0;
                for (int y = stripY; y < stripEnd; ++y) {
                    for (int sy : yTaps[static_cast<std::size_t>(y)].index) {
                        syMin = std::min(syMin, sy);
                        syMax = std::max(syMax, sy);
                    }
                }
                horiz.resize(static_cast<std::size_t>(syMax - syMin + 1) * rowFloats);
                for (int sy = syMin; sy <= syMax; ++sy) {
                    const auto* sRow = reinterpret_cast<const QRgba64*>(source.constScanLine(sy));
                    float* dRow = horiz.data() + static_cast<std::size_t>(sy - syMin) * rowFloats;
                    for (int x = 0; x < dstW; ++x) {
                        const auto& t = xTaps[static_cast<std::size_t>(x)];
                        const QRgba64 p0 = sRow[t.index[0]], p1 = sRow[t.index[1]],
                                      p2 = sRow[t.index[2]], p3 = sRow[t.index[3]];
                        const float w0 = t.weight[0], w1 = t.weight[1], w2 = t.weight[2], w3 = t.weight[3];
                        float* out = dRow + static_cast<std::size_t>(x) * 4;
                        out[0] = p0.red() * w0 + p1.red() * w1 + p2.red() * w2 + p3.red() * w3;
                        out[1] = p0.green() * w0 + p1.green() * w1 + p2.green() * w2 + p3.green() * w3;
                        out[2] = p0.blue() * w0 + p1.blue() * w1 + p2.blue() * w2 + p3.blue() * w3;
                        out[3] = p0.alpha() * w0 + p1.alpha() * w1 + p2.alpha() * w2 + p3.alpha() * w3;
                    }
                }
                for (int y = stripY; y < stripEnd; ++y) {
                    const auto& ty = yTaps[static_cast<std::size_t>(y)];
                    const float* r0 = horiz.data() + static_cast<std::size_t>(ty.index[0] - syMin) * rowFloats;
                    const float* r1 = horiz.data() + static_cast<std::size_t>(ty.index[1] - syMin) * rowFloats;
                    const float* r2 = horiz.data() + static_cast<std::size_t>(ty.index[2] - syMin) * rowFloats;
                    const float* r3 = horiz.data() + static_cast<std::size_t>(ty.index[3] - syMin) * rowFloats;
                    const float w0 = ty.weight[0], w1 = ty.weight[1], w2 = ty.weight[2], w3 = ty.weight[3];
                    auto* dst = reinterpret_cast<QRgba64*>(result.scanLine(y));
                    for (int x = 0; x < dstW; ++x) {
                        const std::size_t o = static_cast<std::size_t>(x) * 4;
                        const auto clamp16 = [](float v) {
                            return static_cast<quint16>(std::clamp(static_cast<int>(v + 0.5F), 0, 65535));
                        };
                        dst[x] = QRgba64::fromRgba64(
                            clamp16(r0[o + 0] * w0 + r1[o + 0] * w1 + r2[o + 0] * w2 + r3[o + 0] * w3),
                            clamp16(r0[o + 1] * w0 + r1[o + 1] * w1 + r2[o + 1] * w2 + r3[o + 1] * w3),
                            clamp16(r0[o + 2] * w0 + r1[o + 2] * w1 + r2[o + 2] * w2 + r3[o + 2] * w3),
                            clamp16(r0[o + 3] * w0 + r1[o + 3] * w1 + r2[o + 3] * w2 + r3[o + 3] * w3));
                    }
                }
            }
        });
        result.setColorSpace(source.colorSpace());
        result.setDotsPerMeterX(input.dotsPerMeterX());
        result.setDotsPerMeterY(input.dotsPerMeterY());
        return input.format() == QImage::Format_RGBA64_Premultiplied
            ? result : result.convertToFormat(QImage::Format_RGBA64);
    }

    const QImage source = input.format() == QImage::Format_RGBA8888_Premultiplied
        ? input : input.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (source.isNull()) return {};
    QImage result(size, QImage::Format_RGBA8888_Premultiplied);
    if (result.isNull()) return {};
    const auto xTaps = buildCubicTaps(source.width(), dstW);
    const auto yTaps = buildCubicTaps(source.height(), dstH);
    const int srcH = source.height();
    runParallelBands(dstH, qint64(dstW) * dstH, [&](int yBegin, int yEnd) {
        constexpr int kStrip = 64;
        std::vector<float> horiz;
        const std::size_t rowFloats = static_cast<std::size_t>(dstW) * 4;
        for (int stripY = yBegin; stripY < yEnd; stripY += kStrip) {
            const int stripEnd = std::min(stripY + kStrip, yEnd);
            int syMin = srcH - 1, syMax = 0;
            for (int y = stripY; y < stripEnd; ++y) {
                for (int sy : yTaps[static_cast<std::size_t>(y)].index) {
                    syMin = std::min(syMin, sy);
                    syMax = std::max(syMax, sy);
                }
            }
            horiz.resize(static_cast<std::size_t>(syMax - syMin + 1) * rowFloats);
            for (int sy = syMin; sy <= syMax; ++sy) {
                const uchar* sRow = source.constScanLine(sy);
                float* dRow = horiz.data() + static_cast<std::size_t>(sy - syMin) * rowFloats;
                for (int x = 0; x < dstW; ++x) {
                    const auto& t = xTaps[static_cast<std::size_t>(x)];
                    const uchar* p0 = sRow + t.index[0] * 4;
                    const uchar* p1 = sRow + t.index[1] * 4;
                    const uchar* p2 = sRow + t.index[2] * 4;
                    const uchar* p3 = sRow + t.index[3] * 4;
                    const float w0 = t.weight[0], w1 = t.weight[1], w2 = t.weight[2], w3 = t.weight[3];
                    float* out = dRow + static_cast<std::size_t>(x) * 4;
                    out[0] = p0[0] * w0 + p1[0] * w1 + p2[0] * w2 + p3[0] * w3;
                    out[1] = p0[1] * w0 + p1[1] * w1 + p2[1] * w2 + p3[1] * w3;
                    out[2] = p0[2] * w0 + p1[2] * w1 + p2[2] * w2 + p3[2] * w3;
                    out[3] = p0[3] * w0 + p1[3] * w1 + p2[3] * w2 + p3[3] * w3;
                }
            }
            for (int y = stripY; y < stripEnd; ++y) {
                const auto& ty = yTaps[static_cast<std::size_t>(y)];
                const float* r0 = horiz.data() + static_cast<std::size_t>(ty.index[0] - syMin) * rowFloats;
                const float* r1 = horiz.data() + static_cast<std::size_t>(ty.index[1] - syMin) * rowFloats;
                const float* r2 = horiz.data() + static_cast<std::size_t>(ty.index[2] - syMin) * rowFloats;
                const float* r3 = horiz.data() + static_cast<std::size_t>(ty.index[3] - syMin) * rowFloats;
                const float w0 = ty.weight[0], w1 = ty.weight[1], w2 = ty.weight[2], w3 = ty.weight[3];
                uchar* dst = result.scanLine(y);
                for (int x = 0; x < dstW; ++x) {
                    const std::size_t o = static_cast<std::size_t>(x) * 4;
                    const auto clamp8 = [](float v) {
                        return static_cast<uchar>(std::clamp(static_cast<int>(v + 0.5F), 0, 255));
                    };
                    dst[o + 0] = clamp8(r0[o + 0] * w0 + r1[o + 0] * w1 + r2[o + 0] * w2 + r3[o + 0] * w3);
                    dst[o + 1] = clamp8(r0[o + 1] * w0 + r1[o + 1] * w1 + r2[o + 1] * w2 + r3[o + 1] * w3);
                    dst[o + 2] = clamp8(r0[o + 2] * w0 + r1[o + 2] * w1 + r2[o + 2] * w2 + r3[o + 2] * w3);
                    dst[o + 3] = clamp8(r0[o + 3] * w0 + r1[o + 3] * w1 + r2[o + 3] * w2 + r3[o + 3] * w3);
                }
            }
        }
    });
    result.setColorSpace(source.colorSpace());
    result.setDotsPerMeterX(input.dotsPerMeterX());
    result.setDotsPerMeterY(input.dotsPerMeterY());
    return input.format() == QImage::Format_RGBA8888_Premultiplied
        ? result : result.convertToFormat(QImage::Format_RGBA8888);
}

QString writeEncoded(const QString& path, const QImage& image) {
    QImage outputImage = image;
    const QColorSpace srgb(QColorSpace::SRgb);
    if (!outputImage.colorSpace().isValid()) {
        // Untagged encoded images follow the viewer's documented sRGB assumption. Persist the
        // assumption when the writer supports profiles instead of producing another ambiguous
        // file after an edit.
        outputImage.setColorSpace(srgb);
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    if ((suffix == QStringLiteral("bmp") || suffix == QStringLiteral("dib")) &&
        outputImage.colorSpace().isValid() && outputImage.colorSpace() != srgb) {
        // BMP writers do not reliably retain arbitrary ICC profiles. Bake those pixels into
        // the fixed sRGB interchange space before writing.
        outputImage = outputImage.convertedToColorSpace(srgb);
    }
    QByteArray encodedImage;
    QBuffer encodedBuffer(&encodedImage);
    if (!encodedBuffer.open(QIODevice::WriteOnly)) return encodedBuffer.errorString();
    const QByteArray writerFormat =
        suffix == QStringLiteral("dib") ? QByteArrayLiteral("bmp") : suffix.toLatin1();
    QImageWriter writer(&encodedBuffer, writerFormat);
    writer.setQuality(95);
    if (!writer.write(outputImage)) {
        return writer.errorString();
    }
    encodedBuffer.close();
    if (writerFormat != QByteArrayLiteral("bmp")) {
        if (const QString metadataError =
                MetadataWriter::copyForImageTransform(path, encodedImage, outputImage.size());
            !metadataError.isEmpty()) {
            return metadataError;
        }
    }

    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)) return output.errorString();
    if (output.write(encodedImage) != encodedImage.size()) {
        output.cancelWriting();
        return output.errorString();
    }
    if (!output.commit()) return output.errorString();
    return {};
}

quint16 read16(const char* bytes, bool littleEndian) {
    const auto* value = reinterpret_cast<const uchar*>(bytes);
    return littleEndian ? static_cast<quint16>(value[0] | (value[1] << 8))
                        : static_cast<quint16>((value[0] << 8) | value[1]);
}

void write16(char* bytes, quint16 value, bool littleEndian) {
    if (littleEndian) {
        bytes[0] = static_cast<char>(value & 0xff);
        bytes[1] = static_cast<char>(value >> 8);
    } else {
        bytes[0] = static_cast<char>(value >> 8);
        bytes[1] = static_cast<char>(value & 0xff);
    }
}

struct RawPlanes {
    std::vector<quint16> first;
    std::vector<quint16> second;
    std::vector<quint16> third;
};

int bayerChannel(BayerPattern pattern, BayerSampling sampling, int x, int y) {
    static constexpr int layouts[4][4] = {
        {0, 1, 1, 2}, {1, 0, 2, 1}, {1, 2, 0, 1}, {2, 1, 1, 0}};
    const int blockSize = bayerSampleBlockSize(sampling);
    return layouts[static_cast<int>(pattern)]
                  [((y / blockSize) & 1) * 2 + ((x / blockSize) & 1)];
}

BayerPattern rotatedBayerPattern(BayerPattern source, BayerSampling sampling,
                                 int width, int height,
                                 QuarterTurn direction) {
    std::array<int, 4> target{};
    const int blockSize = bayerSampleBlockSize(sampling);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const int tx = x * blockSize;
            const int ty = y * blockSize;
            const int sx = direction == QuarterTurn::Clockwise ? ty : width - 1 - ty;
            const int sy = direction == QuarterTurn::Clockwise ? height - 1 - tx : tx;
            target[static_cast<std::size_t>(y * 2 + x)] =
                bayerChannel(source, sampling, sx, sy);
        }
    }
    static constexpr std::array<std::array<int, 4>, 4> layouts{{
        {0, 1, 1, 2}, {1, 0, 2, 1}, {1, 2, 0, 1}, {2, 1, 1, 0}}};
    for (int index = 0; index < static_cast<int>(layouts.size()); ++index)
        if (target == layouts[static_cast<std::size_t>(index)])
            return static_cast<BayerPattern>(index);
    return source;
}

quint16 unpackBayer(const char* row, int x, const RawImageParameters& parameters) {
    switch (parameters.format) {
    case RawPixelFormat::MipiRaw10: {
        const auto* group = reinterpret_cast<const uchar*>(row + (x / 4) * 5);
        const int lane = x % 4;
        return static_cast<quint16>((group[lane] << 2) | ((group[4] >> (lane * 2)) & 3));
    }
    case RawPixelFormat::MipiRaw12: {
        const auto* group = reinterpret_cast<const uchar*>(row + (x / 2) * 3);
        const int lane = x % 2;
        return static_cast<quint16>((group[lane] << 4) | ((group[2] >> (lane * 4)) & 15));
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
    default: return 0;
    }
}

void packBayer(char* row, int x, quint16 sample, const RawImageParameters& parameters) {
    switch (parameters.format) {
    case RawPixelFormat::MipiRaw10: {
        auto* group = reinterpret_cast<uchar*>(row + (x / 4) * 5);
        const int lane = x % 4;
        group[lane] = static_cast<uchar>(sample >> 2);
        group[4] = static_cast<uchar>((group[4] & ~(3 << (lane * 2))) |
                                     ((sample & 3) << (lane * 2)));
        break;
    }
    case RawPixelFormat::MipiRaw12: {
        auto* group = reinterpret_cast<uchar*>(row + (x / 2) * 3);
        const int lane = x % 2;
        group[lane] = static_cast<uchar>(sample >> 4);
        group[2] = static_cast<uchar>((group[2] & ~(15 << (lane * 4))) |
                                     ((sample & 15) << (lane * 4)));
        break;
    }
    case RawPixelFormat::Raw16: {
        const quint16 stored =
            parameters.msbAligned && parameters.validBits() < 16
                ? static_cast<quint16>(sample << (16 - parameters.validBits()))
                : sample;
        write16(row + x * 2, stored, parameters.littleEndian);
        break;
    }
    default: break;
    }
}

RawPlanes unpackFrame(const QByteArray& frame, const RawImageParameters& parameters) {
    RawPlanes planes;
    const int width = parameters.size.width();
    const int height = parameters.size.height();
    const qsizetype yStride =
        parameters.rowStride > 0 ? parameters.rowStride : minimumRowStride(parameters);
    planes.first.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    if (!parameters.isYuv()) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                planes.first[planeIndex(x, y, width)] =
                    unpackBayer(frame.constData() + y * yStride, x, parameters);
        return planes;
    }
    const int bytes = parameters.format == RawPixelFormat::P010 ? 2 : 1;
    auto sample = [&](qsizetype offset) {
        quint16 value = bytes == 1 ? static_cast<uchar>(frame.at(offset))
                                   : read16(frame.constData() + offset, parameters.littleEndian);
        return static_cast<quint16>(bytes == 2 && parameters.msbAligned ? value >> 6 : value);
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            planes.first[planeIndex(x, y, width)] =
                sample(y * yStride + x * bytes);
    const int cw = (width + 1) / 2;
    const int ch = (height + 1) / 2;
    const qsizetype cStride = parameters.chromaStride > 0
                                  ? parameters.chromaStride
                                  : minimumChromaRowStride(parameters);
    const qsizetype yBytes = yStride * height;
    planes.second.resize(static_cast<std::size_t>(cw) * static_cast<std::size_t>(ch));
    planes.third.resize(static_cast<std::size_t>(cw) * static_cast<std::size_t>(ch));
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            if (parameters.format == RawPixelFormat::I420) {
                planes.second[planeIndex(x, y, cw)] =
                    sample(yBytes + y * cStride + x);
                planes.third[planeIndex(x, y, cw)] =
                    sample(yBytes + cStride * ch + y * cStride + x);
            } else {
                const qsizetype offset = yBytes + y * cStride + x * bytes * 2;
                const quint16 a = sample(offset);
                const quint16 b = sample(offset + bytes);
                const bool vu = parameters.format == RawPixelFormat::NV21;
                planes.second[planeIndex(x, y, cw)] = vu ? b : a;
                planes.third[planeIndex(x, y, cw)] = vu ? a : b;
            }
        }
    }
    return planes;
}

QByteArray packFrame(const RawPlanes& planes, const RawImageParameters& parameters) {
    QByteArray frame(frameByteSize(parameters), '\0');
    const int width = parameters.size.width();
    const int height = parameters.size.height();
    const qsizetype yStride = minimumRowStride(parameters);
    if (!parameters.isYuv()) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                packBayer(frame.data() + y * yStride, x,
                          planes.first[planeIndex(x, y, width)], parameters);
        return frame;
    }
    const int bytes = parameters.format == RawPixelFormat::P010 ? 2 : 1;
    auto store = [&](qsizetype offset, quint16 sample) {
        if (bytes == 1) frame[offset] = static_cast<char>(sample);
        else write16(frame.data() + offset,
                     parameters.msbAligned ? static_cast<quint16>(sample << 6) : sample,
                     parameters.littleEndian);
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            store(y * yStride + x * bytes,
                  planes.first[planeIndex(x, y, width)]);
    const int cw = (width + 1) / 2;
    const int ch = (height + 1) / 2;
    const qsizetype cStride = minimumChromaRowStride(parameters);
    const qsizetype yBytes = yStride * height;
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            const quint16 u = planes.second[planeIndex(x, y, cw)];
            const quint16 v = planes.third[planeIndex(x, y, cw)];
            if (parameters.format == RawPixelFormat::I420) {
                store(yBytes + y * cStride + x, u);
                store(yBytes + cStride * ch + y * cStride + x, v);
            } else {
                const qsizetype offset = yBytes + y * cStride + x * bytes * 2;
                const bool vu = parameters.format == RawPixelFormat::NV21;
                store(offset, vu ? v : u);
                store(offset + bytes, vu ? u : v);
            }
        }
    }
    return frame;
}

std::vector<quint16> resizeBayer(const std::vector<quint16>& mosaic, const QSize& source,
                                 const QSize& target, int maximum,
                                 BayerSampling sampling = BayerSampling::Standard2x2) {
    std::vector<quint16> result(static_cast<std::size_t>(target.width()) *
                                static_cast<std::size_t>(target.height()));
    // Interpolate each CFA phase site independently to preserve the Bayer mosaic.
    const int period = bayerSampleBlockSize(sampling) * 2;
    for (int row = 0; row < period; ++row) {
        for (int column = 0; column < period; ++column) {
            const int sw = (source.width() + period - 1 - column) / period;
            const int sh = (source.height() + period - 1 - row) / period;
            const int tw = (target.width() + period - 1 - column) / period;
            const int th = (target.height() + period - 1 - row) / period;
            if (sw <= 0 || sh <= 0 || tw <= 0 || th <= 0) continue;
            std::vector<quint16> site(static_cast<std::size_t>(sw) * static_cast<std::size_t>(sh));
            for (int y = 0; y < sh; ++y)
                for (int x = 0; x < sw; ++x)
                    site[planeIndex(x, y, sw)] =
                        mosaic[planeIndex(x * period + column, y * period + row, source.width())];
            const auto scaled = resizePlane(site, sw, sh, tw, th, maximum);
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x)
                    result[planeIndex(x * period + column, y * period + row, target.width())] =
                        scaled[planeIndex(x, y, tw)];
        }
    }
    return result;
}

QString transformRockchipRaw(const QString& path, std::optional<QSize> size,
                             std::optional<QuarterTurn> turn) {
    return RawImageDecoder::rewriteRockchipRaw(path, size,
        [turn](const QByteArray& bytes, const RawImageParameters& source, RawImageParameters& target) {
            RawPlanes planes = unpackFrame(bytes, source);
            if (turn) {
                planes.first = rotatePlane(planes.first, source.size.width(), source.size.height(), *turn);
                target.bayerPattern = rotatedBayerPattern(source.bayerPattern, source.bayerSampling,
                                                         source.size.width(), source.size.height(), *turn);
            } else {
                planes.first = resizeBayer(planes.first, source.size, target.size,
                                           source.maximumSampleValue(), source.bayerSampling);
            }
            return packFrame(planes, target);
        });
}

// Bound copying independently of file length, including RAW headers/trailers.
QString copyBytes(QIODevice& source, QIODevice& destination, qint64 remaining) {
    while (remaining > 0) {
        const QByteArray chunk = source.read(std::min<qint64>(remaining, 1024 * 1024));
        if (chunk.isEmpty()) return QCoreApplication::translate("FileOperations", "Unable to read the complete source file. Check that the file is complete and try again.");
        if (destination.write(chunk) != chunk.size()) return destination.errorString();
        remaining -= chunk.size();
    }
    return {};
}

QString transformRaw(const QString& path, RawImageParameters sourceParameters,
                     const QSize& targetSize, std::optional<QuarterTurn> turn,
                     bool* primaryCommitted = nullptr) {
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return input.errorString();
    const qint64 inputSize = input.size();
    const qsizetype sourceFrameSize = frameByteSize(sourceParameters);
    if (sourceFrameSize <= 0 || sourceParameters.headerOffset < 0 || sourceParameters.headerOffset > inputSize)
        return QCoreApplication::translate("FileOperations", "Invalid RAW/YUV layout. Check the parameters and try again.");
    const qint64 frameCount =
        (inputSize - sourceParameters.headerOffset) / sourceFrameSize;
    if (frameCount <= 0) return QCoreApplication::translate("FileOperations", "Cannot read a complete RAW/YUV frame with these parameters. Check the file and layout parameters.");

    if (!turn && !sourceParameters.isYuv()) {
        const int alignment = bayerSampleBlockSize(sourceParameters.bayerSampling) * 2;
        if (targetSize.width() < alignment || targetSize.height() < alignment ||
            (targetSize.width() % alignment) != 0 || (targetSize.height() % alignment) != 0) {
            return QCoreApplication::translate(
                "FileOperations",
                "Bayer RAW output dimensions must be even (multiples of %1).")
                .arg(alignment);
        }
    }

    RawImageParameters targetParameters = sourceParameters;
    targetParameters.size = targetSize;
    targetParameters.rowStride = 0;
    targetParameters.chromaStride = 0;
    if (turn && !sourceParameters.isYuv())
        targetParameters.bayerPattern =
            rotatedBayerPattern(sourceParameters.bayerPattern, sourceParameters.bayerSampling,
                                sourceParameters.size.width(), sourceParameters.size.height(),
                                *turn);
    const int maximum = sourceParameters.maximumSampleValue();
    QSaveFile saved(path);
    if (!saved.open(QIODevice::WriteOnly)) return saved.errorString();
    if (const auto error = copyBytes(input, saved, sourceParameters.headerOffset); !error.isEmpty()) return error;
    for (qint64 frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        const QByteArray frame = input.read(sourceFrameSize);
        if (frame.size() != sourceFrameSize) return QCoreApplication::translate("FileOperations", "Unable to read a complete RAW/YUV frame. Check the file and layout parameters.");
        RawPlanes planes = unpackFrame(frame, sourceParameters);
        const int sw = sourceParameters.size.width();
        const int sh = sourceParameters.size.height();
        const int tw = targetSize.width();
        const int th = targetSize.height();
        if (turn) {
            planes.first = rotatePlane(planes.first, sw, sh, *turn);
            if (sourceParameters.isYuv()) {
                planes.second = rotatePlane(planes.second, (sw + 1) / 2, (sh + 1) / 2, *turn);
                planes.third = rotatePlane(planes.third, (sw + 1) / 2, (sh + 1) / 2, *turn);
            }
        } else if (sourceParameters.isYuv()) {
            planes.first = resizePlane(planes.first, sw, sh, tw, th, maximum);
            planes.second = resizePlane(planes.second, (sw + 1) / 2, (sh + 1) / 2,
                                        (tw + 1) / 2, (th + 1) / 2, maximum);
            planes.third = resizePlane(planes.third, (sw + 1) / 2, (sh + 1) / 2,
                                       (tw + 1) / 2, (th + 1) / 2, maximum);
        } else {
            planes.first = resizeBayer(planes.first, sourceParameters.size, targetSize, maximum,
                                       sourceParameters.bayerSampling);
        }
        const QByteArray output = packFrame(planes, targetParameters);
        if (saved.write(output) != output.size()) return saved.errorString();
    }
    if (const auto error = copyBytes(input, saved, inputSize - input.pos()); !error.isEmpty()) return error;
    // Windows requires closing the original before atomic replacement.
    input.close();
    if (!saved.commit()) return saved.errorString();
    if (primaryCommitted) *primaryCommitted = true;
    RawPresetStore::saveForFile(path, targetParameters);
    QString sidecarError;
    if (!RawPresetStore::saveSidecar(path, targetParameters, &sidecarError)) return sidecarError;
    return {};
}

bool isAnimatedPngFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    if (file.read(8) != QByteArrayLiteral("\x89PNG\r\n\x1a\n")) return false;
    while (!file.atEnd()) {
        const QByteArray header = file.read(8);
        if (header.size() != 8) return false;
        const quint32 length =
            (static_cast<quint32>(static_cast<uchar>(header.at(0))) << 24) |
            (static_cast<quint32>(static_cast<uchar>(header.at(1))) << 16) |
            (static_cast<quint32>(static_cast<uchar>(header.at(2))) << 8) |
            static_cast<quint32>(static_cast<uchar>(header.at(3)));
        const QByteArrayView type(header.constData() + 4, 4);
        if (type == "acTL") return true;
        if (type == "IDAT" || type == "IEND") return false;
        if (!file.seek(file.pos() + static_cast<qint64>(length) + 4)) return false;
    }
    return false;
}

QString loadEncoded(const QString& path, QImage& image) {
    const QByteArray format = QFileInfo(path).suffix().compare(QStringLiteral("dib"), Qt::CaseInsensitive) == 0
        ? QByteArrayLiteral("bmp")
        : QByteArray{};
    QImageReader reader(path, format);
    reader.setDecideFormatFromContent(true);
    if (QtImageDecoder::isDisabledFormat(reader.format()))
        return QCoreApplication::translate("FileOperations", "This image format is read-only.");
    if (reader.imageCount() > 1 ||
        (reader.format().compare("png", Qt::CaseInsensitive) == 0 && isAnimatedPngFile(path))) {
        return QCoreApplication::translate("FileOperations", "Multi-frame and animated images are read-only.");
    }
    reader.setAutoTransform(true);
    image = reader.read();
    return image.isNull() ? reader.errorString() : QString{};
}

} // namespace

QString ImageTransformer::backupPath(const QString& path) {
    return path + QString::fromLatin1(LegacyCompat::kOriginalBackupSuffix);
}

bool ImageTransformer::canRestore(const QString& path) {
    return QFileInfo::exists(backupPath(path)) && QFileInfo::exists(backupManifestPath(path));
}

QString ImageTransformer::backupManifestPath(const QString& path) {
    return path + QString::fromLatin1(LegacyCompat::kOriginalBackupManifestSuffix);
}

QStringList ImageTransformer::companionPaths(const QString& path) {
    return {RawPresetStore::sidecarPath(path), backupPath(path), backupManifestPath(path),
            RawPresetStore::sidecarPath(backupPath(path))};
}

QString ImageTransformer::ensureBackup(const QString& path) {
    if (canRestore(path)) return {};
    if (!QFileInfo::exists(path)) return QCoreApplication::translate("FileOperations", "The selected image no longer exists.");
    // Self-heal any orphaned or partial backup artifacts left by an interrupted edit.
    const QString backup = backupPath(path);
    const QString manifestPath = backupManifestPath(path);
    QFile::remove(backup);
    QFile::remove(manifestPath);
    QFile::remove(RawPresetStore::sidecarPath(backup));

    QFile sourceFile(path);
    if (!sourceFile.open(QIODevice::ReadOnly))
        return QCoreApplication::translate("FileOperations", "Unable to create the original backup. Choose another location and try again.");
    QSaveFile savedBackup(backup);
    if (!savedBackup.open(QIODevice::WriteOnly) ||
        !copyBytes(sourceFile, savedBackup, sourceFile.size()).isEmpty() ||
        !savedBackup.commit()) {
        savedBackup.cancelWriting();
        return QCoreApplication::translate("FileOperations", "Unable to create the original backup. Choose another location and try again.");
    }
    sourceFile.close();

    QJsonObject manifest;
    const QString rawSidecar = RawPresetStore::sidecarPath(path);
    if (QFile sidecar(rawSidecar); sidecar.open(QIODevice::ReadOnly))
        manifest.insert(QStringLiteral("rawSidecar"),
                        QString::fromLatin1(sidecar.readAll().toBase64()));
    manifest.insert(QStringLiteral("hadRawSidecar"), QFileInfo::exists(rawSidecar));
    QSaveFile saved(manifestPath);
    if (!saved.open(QIODevice::WriteOnly) ||
        saved.write(QJsonDocument(manifest).toJson(QJsonDocument::Compact)) < 0 ||
        !saved.commit()) {
        QFile::remove(backup);
        return QCoreApplication::translate("FileOperations", "Unable to save restore information. Choose another location and try again.");
    }
    return {};
}

bool ImageTransformer::supportsEditing(const QString& path) {
    const QString suffix = FormatRegistry::suffixFromPath(path);
    if (suffix.isEmpty() || QtImageDecoder::isDisabledFormat(suffix.toLatin1())) return false;
    return FormatRegistry::isEditableSuffix(suffix);
}

QString ImageTransformer::rotate(const QString& path, QuarterTurn direction,
                                 const std::optional<RawImageParameters>& raw) {
    if (!supportsEditing(path))
        return QCoreApplication::translate("FileOperations", "This image format is read-only.");
    const bool rockchip = RawImageDecoder::isRockchipRaw(path);
    if (!rockchip && !raw && RawPresetStore::isHeaderlessImage(path))
        return QCoreApplication::translate("FileOperations", "Configure the RAW/YUV dimensions and pixel format first.");
    const bool createdBackup = !canRestore(path);
    if (const QString error = ensureBackup(path); !error.isEmpty()) return error;
    if (!rockchip && raw && !QFileInfo::exists(RawPresetStore::sidecarPath(backupPath(path)))) {
        QString backupError;
        if (!RawPresetStore::saveSidecar(backupPath(path), *raw, &backupError)) {
            if (createdBackup) {
                QFile::remove(backupPath(path));
                QFile::remove(backupManifestPath(path));
            }
            return backupError;
        }
    }
    QString error;
    bool primaryCommitted = false;
    try {
        if (rockchip) {
            error = transformRockchipRaw(path, {}, direction);
        } else if (raw) {
            error = transformRaw(path, *raw, {raw->size.height(), raw->size.width()}, direction,
                                 &primaryCommitted);
        } else {
            QImage image;
            error = loadEncoded(path, image);
            if (error.isEmpty()) {
                const QImage rotated = rotateEncoded90(image, direction);
                if (rotated.isNull())
                    error = QCoreApplication::translate("FileOperations", "Not enough memory to rotate image.");
                else
                    error = writeEncoded(path, rotated);
            }
        }
    } catch (const std::bad_alloc&) {
        error = QCoreApplication::translate("FileOperations", "Not enough memory to rotate image.");
    } catch (const std::exception& exception) {
        error = QString::fromUtf8(exception.what());
    }
    // Never delete the original backup once the primary file was already committed.
    if (!error.isEmpty() && createdBackup && !primaryCommitted) {
        QFile::remove(backupPath(path));
        QFile::remove(backupManifestPath(path));
        QFile::remove(RawPresetStore::sidecarPath(backupPath(path)));
    }
    return error;
}

QString ImageTransformer::resize(const QString& path, const QSize& size,
                                 const std::optional<RawImageParameters>& raw) {
    if (!supportsEditing(path))
        return QCoreApplication::translate("FileOperations", "This image format is read-only.");
    if (size.isEmpty()) return QCoreApplication::translate("FileOperations", "Width and height must be greater than zero.");
    if (static_cast<qint64>(size.width()) * size.height() > 250'000'000)
        return QCoreApplication::translate("FileOperations", "The requested image exceeds the 250-megapixel safety limit.");
    const bool rockchip = RawImageDecoder::isRockchipRaw(path);
    if (!rockchip && !raw && RawPresetStore::isHeaderlessImage(path))
        return QCoreApplication::translate("FileOperations", "Configure the RAW/YUV dimensions and pixel format first.");
    const bool createdBackup = !canRestore(path);
    if (const QString error = ensureBackup(path); !error.isEmpty()) return error;
    if (!rockchip && raw && !QFileInfo::exists(RawPresetStore::sidecarPath(backupPath(path)))) {
        QString backupError;
        if (!RawPresetStore::saveSidecar(backupPath(path), *raw, &backupError)) {
            if (createdBackup) {
                QFile::remove(backupPath(path));
                QFile::remove(backupManifestPath(path));
            }
            return backupError;
        }
    }
    QString error;
    bool primaryCommitted = false;
    try {
        if (rockchip) {
            error = transformRockchipRaw(path, size, {});
        } else if (raw) {
            error = transformRaw(path, *raw, size, {}, &primaryCommitted);
        } else {
            QImage image;
            error = loadEncoded(path, image);
            if (error.isEmpty()) {
                const QImage resized = bicubicImage(image, size);
                if (resized.isNull())
                    error = QCoreApplication::translate("FileOperations", "Not enough memory to resize image.");
                else
                    error = writeEncoded(path, resized);
            }
        }
    } catch (const std::bad_alloc&) {
        error = QCoreApplication::translate("FileOperations", "Not enough memory to resize image.");
    } catch (const std::exception& exception) {
        error = QString::fromUtf8(exception.what());
    }
    // Never delete the original backup once the primary file was already committed.
    if (!error.isEmpty() && createdBackup && !primaryCommitted) {
        QFile::remove(backupPath(path));
        QFile::remove(backupManifestPath(path));
        QFile::remove(RawPresetStore::sidecarPath(backupPath(path)));
    }
    return error;
}

QString ImageTransformer::restore(const QString& path) {
    if (!canRestore(path)) return QCoreApplication::translate("FileOperations", "No original image backup is available.");
    QFile source(backupPath(path));
    if (!source.open(QIODevice::ReadOnly)) return source.errorString();
    QSaveFile destination(path);
    if (!destination.open(QIODevice::WriteOnly)) return destination.errorString();
    if (const auto error = copyBytes(source, destination, source.size()); !error.isEmpty()) return error;
    source.close();
    if (!destination.commit()) return destination.errorString();

    const QString backupRawSidecar = RawPresetStore::sidecarPath(backupPath(path));
    if (QFileInfo::exists(backupRawSidecar)) {
        if (const auto originalRaw = RawPresetStore::loadForFile(backupPath(path))) {
            RawPresetStore::saveForFile(path, *originalRaw);
            QString ignoredError;
            (void)RawPresetStore::saveSidecar(path, *originalRaw, &ignoredError);
        }
    } else if (QFile manifest(backupManifestPath(path)); manifest.open(QIODevice::ReadOnly)) {
        const QJsonObject values = QJsonDocument::fromJson(manifest.readAll()).object();
        const QString sidecarPath = RawPresetStore::sidecarPath(path);
        if (values.value(QStringLiteral("hadRawSidecar")).toBool()) {
            QSaveFile sidecar(sidecarPath);
            const QByteArray data =
                QByteArray::fromBase64(values.value(QStringLiteral("rawSidecar")).toString().toLatin1());
            if (sidecar.open(QIODevice::WriteOnly)) {
                sidecar.write(data);
                sidecar.commit();
            }
        } else {
            QFile::remove(sidecarPath);
        }
    }
    QFile::remove(backupPath(path));
    QFile::remove(backupManifestPath(path));
    QFile::remove(backupRawSidecar);
    return {};
}

} // namespace mvpview
