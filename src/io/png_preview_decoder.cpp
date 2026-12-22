// libpng jumps across C frames on malformed input. MinGW's SEH unwinder can
// reject that stack. All resources live in the caller, outside the jump.
#if defined(__MINGW32__) && !defined(__USE_MINGW_SETJMP_NON_SEH)
#define __USE_MINGW_SETJMP_NON_SEH
#endif

#include "io/png_preview_decoder.h"

#include "io/disk_cache_manager.h"
#include "io/image_decoder.h"
#include "io/png_indexed_decoder.h"
#include "io/encoded_color_management.h"

#include <QColorSpace>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <QDateTime>
#include <QtEndian>

#include "png.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>

namespace mvpview {
namespace {

struct PngReadState {
    ~PngReadState() {
        if (png) png_destroy_read_struct(&png, &info, nullptr);
    }

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    QImage image;
    QByteArray row;
    QList<QRgb> palette;
    QColorSpace colorSpace;
    QImage overview;
    PngRaster mapped;
    QTemporaryFile temporary;
    std::unique_ptr<QLockFile> lock;
    QString cachePath;
    bool transient = false;
};

void readFromFile(png_structp png, png_bytep data, png_size_t bytes) {
    auto& file = *static_cast<QFile*>(png_get_io_ptr(png));
    if (file.read(reinterpret_cast<char*>(data), qint64(bytes)) != qint64(bytes)) {
        png_error(png, "Could not read PNG data");
    }
}

int sampleCoordinate(int index, int sourceLength, int outputLength) {
    return int((2LL * index + 1) * sourceLength / (2LL * outputLength));
}

QColorSpace pngColorSpace(png_structp png, png_infop info) {
    png_charp profileName = nullptr;
    int compression = 0;
    png_bytep profile = nullptr;
    png_uint_32 profileSize = 0;
    if (png_get_iCCP(png, info, &profileName, &compression, &profile, &profileSize)) {
        const auto space = QColorSpace::fromIccProfile(
            QByteArray(reinterpret_cast<const char*>(profile), qsizetype(profileSize)));
        if (space.isValid()) return space;
    }
    int intent = 0;
    if (png_get_sRGB(png, info, &intent)) return QColorSpace::SRgb;

    double gamma = 0.0;
    if (!png_get_gAMA(png, info, &gamma) || gamma <= 0.0) return {};
    double wx, wy, rx, ry, gx, gy, bx, by;
    const auto transferGamma = float(1.0 / gamma);
    if (png_get_cHRM(png, info, &wx, &wy, &rx, &ry, &gx, &gy, &bx, &by)) {
        return QColorSpace({wx, wy}, {rx, ry}, {gx, gy}, {bx, by},
                           QColorSpace::TransferFunction::Gamma, transferGamma);
    }
    return QColorSpace(QColorSpace::Primaries::SRgb, transferGamma);
}

} // namespace

QString pngCacheKey(const QFileInfo& source) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(source.absoluteFilePath().toUtf8());
    hash.addData("|");
    hash.addData(QByteArray::number(source.size()));
    hash.addData("|");
    hash.addData(QByteArray::number(source.lastModified().toMSecsSinceEpoch()));
    return QString::fromLatin1(hash.result().toHex());
}

namespace {
QSize boundedSize(QSize source, QSize limit) {
    if (source.width() <= limit.width() && source.height() <= limit.height()) return source;
    return source.scaled(limit, Qt::KeepAspectRatio).expandedTo({1, 1});
}

// Keep palette indices packed at one byte per pixel. The palette and profile are
// read from the current PNG header, so the cache is independent of display settings.
struct RasterLayout {
    QSize size;
    QImage::Format format;
    int pixelBytes;
    bool isValid() const {
        if (size.width() <= 0 || size.height() <= 0 || pixelBytes <= 0) return false;
        const qint64 maxRow = (std::numeric_limits<qint64>::max() - 3) / pixelBytes;
        if (qint64(size.width()) > maxRow) return false;
        const qint64 row = ((qint64(size.width()) * pixelBytes) + 3) & ~qint64(3);
        return row > 0 && row <= std::numeric_limits<qsizetype>::max() &&
               row <= std::numeric_limits<qint64>::max() / size.height();
    }
    qsizetype stride() const { return (qsizetype(size.width()) * pixelBytes + 3) & ~qsizetype(3); }
    qint64 bytes() const { return isValid() ? qint64(stride()) * size.height() : -1; }
};

bool openRaster(PngReadState& state, const RasterLayout& layout) {
    auto file = std::make_unique<QFile>(state.cachePath);
    if (!file->open(QIODevice::ReadOnly) ||
        file->size() != layout.bytes() + state.overview.sizeInBytes()) return false;
    if (!file->seek(layout.bytes()) ||
        file->read(reinterpret_cast<char*>(state.overview.bits()), state.overview.sizeInBytes())
            != state.overview.sizeInBytes()) return false;
    // A private writable mapping reserves commit for the whole raster on Windows.
    const uchar* data = file->map(0, layout.bytes());
    if (!data) return false;
    // The last QImage releases the mapping, including after a cache eviction.
    state.mapped.image = QImage(data, layout.size.width(), layout.size.height(), layout.stride(),
                          layout.format, [](void* handle) { delete static_cast<QFile*>(handle); },
                          file.get());
    if (state.mapped.isNull()) return false;
    file.release();
    if (!state.palette.isEmpty()) state.mapped.image.setColorTable(state.palette);
    state.mapped.image.setColorSpace(state.colorSpace);
    return true;
}

bool prepareRaster(PngReadState& state, const DecodeRequest& request, const RasterLayout& layout) {
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (root.isEmpty()) return false;
    const QDir directory(root + QStringLiteral("/png-rasters-v1"));
    const qint64 singleFileCap = DiskCacheManager::totalBudgetBytes();
    const qint64 categoryBudget = DiskCacheManager::budgetFor(DiskCacheManager::Category::PngRaster);
    if (!layout.isValid() || layout.bytes() <= 0 || layout.bytes() > singleFileCap ||
        !directory.mkpath(QStringLiteral("."))) return false;
    state.cachePath = directory.filePath(pngCacheKey(QFileInfo(request.path)) + QStringLiteral(".pixels"));
    if (openRaster(state, layout)) return true;
    state.lock = std::make_unique<QLockFile>(state.cachePath + QStringLiteral(".lock"));
    state.lock->setStaleLockTime(30'000);
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (!state.lock->tryLock(100)) {
        if (request.isCancelled() || state.lock->error() != QLockFile::LockFailedError ||
            waitTimer.elapsed() >= 30'000) return false;
    }
    if (openRaster(state, layout)) return true;

    {
        static QMutex evictionMutex;
        const QMutexLocker evictionLock(&evictionMutex);
        const QDateTime staleLockCutoff = QDateTime::currentDateTimeUtc().addSecs(-60);
        const auto locks = directory.entryInfoList({QStringLiteral("*.lock")}, QDir::Files);
        for (const auto& lockInfo : locks) {
            if (lockInfo.absoluteFilePath() == state.cachePath + QStringLiteral(".lock") ||
                lockInfo.lastModified().toUTC() >= staleLockCutoff) continue;
            QLockFile orphanLock(lockInfo.absoluteFilePath());
            orphanLock.setStaleLockTime(30'000);
            if (orphanLock.tryLock(0)) orphanLock.unlock();
        }
        const auto files = directory.entryInfoList({QStringLiteral("*.pixels")}, QDir::Files, QDir::Time);
        qint64 used = layout.bytes() + state.overview.sizeInBytes();
        for (const auto& entry : files) {
            if (entry.absoluteFilePath() == state.cachePath) {
                QFile::remove(entry.absoluteFilePath());
            } else if (used > categoryBudget || entry.size() > categoryBudget - used) {
                QLockFile entryLock(entry.absoluteFilePath() + QStringLiteral(".lock"));
                entryLock.setStaleLockTime(30'000);
                if (entryLock.tryLock(0)) QFile::remove(entry.absoluteFilePath());
                else used += entry.size();
            } else {
                used += entry.size();
            }
        }
    }
    DiskCacheManager::enforceGlobalQuota(state.cachePath);
    const QStorageInfo volume(directory);
    if (volume.isValid() && volume.bytesAvailable() < layout.bytes() + 512LL * 1024 * 1024)
        return false;
    state.temporary.setFileTemplate(directory.filePath(QStringLiteral("pending-XXXXXX")));
    return state.temporary.open();
}

bool readRaster(PngReadState& state, const DecodeRequest& request, const RasterLayout& layout,
                int passes) {
    auto& file = state.temporary;
    state.row.fill(0, layout.stride());
    const QSize overviewSize = state.overview.size();
    for (int pass = 0; pass < passes; ++pass) {
        int targetY = 0;
        for (int y = 0; y < layout.size.height(); ++y) {
            if (request.isCancelled()) return false;
            if (pass > 0) {
                const auto offset = qint64(y) * layout.stride();
                if (!file.seek(offset) || file.read(state.row.data(), layout.stride()) != layout.stride()
                    || !file.seek(offset)) return false;
            }
            auto* row = reinterpret_cast<png_bytep>(state.row.data());
            png_read_row(state.png, row, nullptr);
            if (file.write(state.row) != layout.stride()) return false;
            if (pass != passes - 1 || targetY >= overviewSize.height() ||
                y != sampleCoordinate(targetY, layout.size.height(), overviewSize.height())) continue;
            auto* out = state.overview.scanLine(targetY++);
            for (int x = 0; x < overviewSize.width(); ++x) {
                const int sx = sampleCoordinate(x, layout.size.width(), overviewSize.width());
                std::memcpy(out + qsizetype(x) * layout.pixelBytes,
                            row + qsizetype(sx) * layout.pixelBytes,
                            size_t(layout.pixelBytes));
            }
        }
    }
    png_read_end(state.png, nullptr);
    if (request.isCancelled() ||
        file.write(reinterpret_cast<const char*>(state.overview.constBits()), state.overview.sizeInBytes())
            != state.overview.sizeInBytes() || !file.flush()) return false;
    if (QFileInfo(state.cachePath).completeBaseName() != pngCacheKey(QFileInfo(request.path)))
        return false;
    file.close();
    if (!file.rename(state.cachePath)) return false;
    file.setAutoRemove(false);
    return openRaster(state, layout);
}

bool readRows(PngReadState& state, const DecodeRequest& request, QFile& file,
              QSize source, QSize output) {
    const auto png = state.png;
    const auto info = state.info;
    png_set_read_fn(png, &file, readFromFile);
    png_read_info(png, info);

    if (png_get_image_width(png, info) != png_uint_32(source.width()) ||
        png_get_image_height(png, info) != png_uint_32(source.height())) return false;

    const int colorType = png_get_color_type(png, info);
    const int depth = png_get_bit_depth(png, info);
    state.colorSpace = pngColorSpace(png, info);
    const bool indexed = colorType == PNG_COLOR_TYPE_PALETTE;
    const int pixelBytes = indexed ? 1 : depth == 16 ? 8 : 4;
    const RasterLayout layout{source, indexed ? QImage::Format_Indexed8 :
                              depth == 16 ? QImage::Format_RGBA64 : QImage::Format_RGBA8888, pixelBytes};
    const bool hasTransparency = png_get_valid(png, info, PNG_INFO_tRNS);
    if (indexed) {
        png_colorp colors = nullptr;
        png_bytep alpha = nullptr;
        int count = 0, alphaCount = 0;
        if (!png_get_PLTE(png, info, &colors, &count)) return false;
        png_get_tRNS(png, info, &alpha, &alphaCount, nullptr);
        state.palette.fill(0, 256);
        for (int i = 0; i < count; ++i)
            state.palette[i] = qRgba(colors[i].red, colors[i].green, colors[i].blue,
                                     i < alphaCount ? alpha[i] : 255);
    }
    state.overview = QImage(boundedSize(layout.size, {4096, 4096}), layout.format);
    if (state.overview.isNull()) return false;
    state.overview.fill(0);
    if (!state.palette.isEmpty()) state.overview.setColorTable(state.palette);
    state.overview.setColorSpace(state.colorSpace);
#ifdef LUMEN_FAST_INDEXED_PNG
    if (indexed && depth == 8 && png_get_interlace_type(png, info) == PNG_INTERLACE_NONE) {
        const auto result = decodeIndexedPng(request, file, pngCacheKey(QFileInfo(request.path)),
                                             source, output, state.overview, state.mapped);
        if (result == IndexedPngResult::Failed) return false;
        if (result == IndexedPngResult::Ready) {
            state.transient = true;
            return true;
        }
    }
#endif
    const bool cache = prepareRaster(state, request, layout);
    if (request.isCancelled()) return false;
    if (cache && !state.mapped.isNull()) return true;
    if (!cache && output == source) return false;
    if (indexed && cache) {
        if (depth < 8) png_set_packing(png);
    } else if (indexed) png_set_palette_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (hasTransparency && !(indexed && cache)) png_set_tRNS_to_alpha(png);
    if (!(colorType & PNG_COLOR_MASK_COLOR)) png_set_gray_to_rgb(png);
    if (!(indexed && cache) && !(colorType & PNG_COLOR_MASK_ALPHA) && !hasTransparency)
        png_set_add_alpha(png, depth == 16 ? 65535 : 255, PNG_FILLER_AFTER);
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    if (depth == 16) png_set_swap(png);
#endif

    const int passes = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    if (cache) {
        if (png_get_rowbytes(png, info) != png_size_t(source.width()) * png_size_t(pixelBytes)) return false;
        return readRaster(state, request, layout, passes);
    }

    // A read-only or full cache volume can still provide a bounded preview.
    const int displayBytes = depth == 16 ? 8 : 4;
    const qsizetype rowBytes = qsizetype(source.width()) * displayBytes;
    if (png_get_rowbytes(png, info) != png_size_t(rowBytes)) return false;

    state.row.resize(rowBytes);
    state.image = QImage(output, depth == 16 ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    if (state.image.isNull()) return false;

    for (int pass = 0; pass < passes; ++pass) {
        int destinationY = 0;
        int sampleY = sampleCoordinate(0, source.height(), output.height());
        for (int sourceY = 0; sourceY < source.height(); ++sourceY) {
            if (request.isCancelled()) return false;
            const bool sampleRow = sourceY == sampleY;
            const bool readRow = sampleRow && (passes == 1 || PNG_ROW_IN_INTERLACE_PASS(sourceY, pass));
            auto* row = readRow ? reinterpret_cast<png_bytep>(state.row.data()) : nullptr;
            png_read_row(png, row, nullptr);
            if (readRow) {
                auto* destination = state.image.scanLine(destinationY);
                for (int x = 0; x < output.width(); ++x) {
                    const int sourceX = sampleCoordinate(x, source.width(), output.width());
                    // Each Adam7 pass fills only the pixels it owns in this row.
                    if (passes == 1 || PNG_COL_IN_INTERLACE_PASS(sourceX, pass)) {
                        std::memcpy(destination + qsizetype(x) * displayBytes,
                                    row + qsizetype(sourceX) * displayBytes, size_t(displayBytes));
                    }
                }
            }
            if (sampleRow && ++destinationY < output.height())
                sampleY = sampleCoordinate(destinationY, source.height(), output.height());
        }
    }
    png_read_end(png, nullptr);
    state.image.setColorSpace(state.colorSpace);
    return true;
}

bool decodeRows(PngReadState& state, const DecodeRequest& request, QFile& file,
                QSize source, QSize output) {
    // libpng errors jump here. The caller owns all allocations across that jump.
    if (!state.info) return false;
    if (setjmp(png_jmpbuf(state.png))) return false;
    return readRows(state, request, file, source, output);
}

} // namespace

static QImage sampleRaster(const QImage& pixels, QRect region, QSize size) {
    const int bytes = pixels.depth() / 8;
    QImage image(size, pixels.format());
    if (image.isNull()) return {};
    if (bytes == 1) image.setColorTable(pixels.colorTable());
    image.setColorSpace(pixels.colorSpace());
    for (int y = 0; y < size.height(); ++y) {
        const int sy = region.y() + sampleCoordinate(y, region.height(), size.height());
        const auto* row = pixels.constScanLine(sy) + qsizetype(region.x()) * bytes;
        auto* out = image.scanLine(y);
        if (size.width() == region.width()) {
            std::memcpy(out, row, size_t(size.width()) * size_t(bytes));
        } else {
            for (int x = 0; x < size.width(); ++x) {
                const int sx = sampleCoordinate(x, region.width(), size.width());
                if (bytes == 1) out[x] = row[sx];
                else std::memcpy(out + qsizetype(x) * bytes, row + qsizetype(sx) * bytes, size_t(bytes));
            }
        }
    }
    if (bytes == 1) image.convertTo(QImage::Format_RGBA8888);
    return image;
}

QImage pngViewport(const PngRaster& pixels, QRect region, QSize maximum) {
    if (maximum.isEmpty() || region.isEmpty() || !pixels.rect().contains(region)) return {};
    const auto size = boundedSize(region.size(), maximum);
    auto image = pixels.tiles ? pixels.tiles->read(region, size) : sampleRaster(pixels.image, region, size);
    if (image.format() == QImage::Format_Grayscale16 || image.format() == QImage::Format_RGBA64_Premultiplied)
        image.convertTo(QImage::Format_RGBA64);
    ImageMetadata metadata;
    EncodedColorManagement::normalizeToDisplay(image, metadata);
    return image;
}

QImage quickPngPreview([[maybe_unused]] const DecodeRequest& request,
                       [[maybe_unused]] std::vector<QByteArray>* retireAfterPaint) {
#ifdef LUMEN_FAST_INDEXED_PNG
    if (request.isCancelled()) return {};
    QFile file(request.path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    PngReadState state;
    auto* png = state.png;
    auto* info = state.info;
    if (!png || !info || setjmp(png_jmpbuf(png))) return {};
    png_set_read_fn(png, &file, readFromFile);
    png_read_info(png, info);
    const auto type = png_get_color_type(png, info);
    if (png_get_bit_depth(png, info) != 8 || png_get_interlace_type(png, info) != PNG_INTERLACE_NONE ||
        (type != PNG_COLOR_TYPE_RGB && type != PNG_COLOR_TYPE_RGBA) || png_get_valid(png, info, PNG_INFO_tRNS))
        return {};
    const png_uint_32 rawWidth = png_get_image_width(png, info);
    const png_uint_32 rawHeight = png_get_image_height(png, info);
    if (rawWidth == 0 || rawHeight == 0 ||
        rawWidth > static_cast<png_uint_32>(std::numeric_limits<int>::max()) ||
        rawHeight > static_cast<png_uint_32>(std::numeric_limits<int>::max())) {
        return {};
    }
    const QSize source(static_cast<int>(rawWidth), static_cast<int>(rawHeight));
    const QColorSpace colorSpace = pngColorSpace(png, info);
    // Large RGB and RGBA rasters store an RGBA overview after the native
    // rows. Read that suffix directly without mapping the full raster.
    if (source.width() > 4096 || source.height() > 4096) {
        const auto root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (!root.isEmpty() && source.width() <= 32768 && source.height() <= 32768) {
            QFile cached(root + "/png-rasters-v1/" + pngCacheKey(QFileInfo(file)) + ".pixels");
            const auto size = boundedSize(source, {4096, 4096});
            const qint64 offset = qint64(source.width()) * source.height() * 4;
            const qint64 bytes = qint64(size.width()) * size.height() * 4;
            if (cached.open(QIODevice::ReadOnly) && cached.size() == offset + bytes && cached.seek(offset) &&
                request.prepareAllocation(bytes)) {
                QImage image(size, QImage::Format_RGBA8888);
                if (!image.isNull() && cached.read(reinterpret_cast<char*>(image.bits()), bytes) == bytes) {
                    QImage preview = sampleRaster(image, image.rect(), boundedSize(source, {1024, 1024}));
                    if (colorSpace.isValid()) preview.setColorSpace(colorSpace);
                    return preview;
                }
            }
        }
    }
    QImage preview = streamPngOverview(request, file, source, boundedSize(source, {1024, 1024}),
                                       type == PNG_COLOR_TYPE_RGB ? 3 : 4, retireAfterPaint);
    if (!preview.isNull() && colorSpace.isValid()) preview.setColorSpace(colorSpace);
    return preview;
#else
    return {};
#endif
}

QImage readPngPreview(const DecodeRequest& request, QSize source, QSize output,
                      PngRaster& mappedPixels, bool& transient) {
    // Include native and expanded libpng scanlines, codec state and output conversion.
    const QSize overview = boundedSize(source, {4096, 4096});
    const qsizetype workingBytes = addedAllocationBytes(
        qsizetype(source.width()) * 8 * 8 + 16 * 1024 * 1024 + estimatedPixelBytes(overview, 8),
        output == source ? 0 : estimatedPixelBytes(output, 24));
    if (!request.prepareAllocation(workingBytes)) return {};

    QFile file(request.path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    PngReadState state;
    if (!decodeRows(state, request, file, source, output)) return {};
    transient = state.transient;
    if (!transient && state.mapped.isNull()) return std::move(state.image);
    if (request.purpose != DecodePurpose::Thumbnail || output == source) mappedPixels = state.mapped;
    if (source == output && !state.mapped.tiles) return state.mapped.image;
    if (state.mapped.tiles && source == output && estimatedPixelBytes(source, 1) > 32 * 1024 * 1024)
        return state.overview.convertToFormat(QImage::Format_RGBA8888);
    if (output.width() <= overview.width() && output.height() <= overview.height() &&
        source != overview && overview.height() > 1 && overview.width() > 1) {
        auto image = state.overview.scaled(output, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        image.setColorSpace(state.colorSpace);
        return image;
    }
    if (state.mapped.tiles) return state.mapped.tiles->read(state.mapped.rect(), output);
    return sampleRaster(state.mapped.image, state.mapped.rect(), output);
}

} // namespace mvpview
