#include "io/image_decoder.h"
#include "io/panorama_source.h"
#include "io/png_preview_decoder.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

using namespace mvpview;

namespace {

bool truncateFixture(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadWrite) && file.resize(file.size() / 2);
}

// Cross the parallel decoder thresholds. Check all sampled rows against
// source coordinates, including the rows that span compressed sections.
bool largePreviews(const QString& path) {
    QImage source(4096, 2048, QImage::Format_RGB32);
    quint32 rng = 987654321;
    for (int y = 0; y < source.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            const int v = int(rng & 255);
            row[x] = qRgb(v, v, v);
        }
    }
    if (!source.save(path, "JPEG", 96)) return false;
    const auto preview = quickJpegPreview(path, true, [] { return false; });
    if (preview.size() != QSize(512, 256)) return false;
    for (int y = 0; y < preview.height(); ++y) {
        for (int x = 0; x < preview.width(); ++x) {
            int sum = 0;
            for (int j = 0; j < 8; ++j) {
                const auto* row = reinterpret_cast<const QRgb*>(source.constScanLine(y*8+j));
                for (int i = 0; i < 8; ++i) sum += qRed(row[x*8+i]);
            }
            if (qAbs(qRed(preview.pixel(x,y)) - (sum+32)/64) > 2) return false;
        }
    }
#ifdef LUMEN_FAST_INDEXED_PNG
    const auto pngPath = path + ".png";
    if (!source.save(pngPath, "PNG", 90)) return false;
    DecodeRequest request(pngPath, DecodePurpose::Preview);
    const auto overview = quickPngPreview(request);
    if (overview.size() != QSize(1024,512)) return false;
    for (int y = 0; y < overview.height(); ++y)
        for (int x = 0; x < overview.width(); ++x)
            if (overview.pixel(x,y) != source.pixel(x*4+2,y*4+2)) return false;
    // Deny the larger reservation and compare against the streaming fallback.
    request.reserveWorkingMemory = [](qsizetype n) { return n <= (24 << 20); };
    if (quickPngPreview(request) != overview) return false;
    request.reserveWorkingMemory = {};
    QFile file(pngPath);
    if (!file.open(QIODevice::ReadWrite)) return false;
    const auto pos = file.size()/2;
    char byte = 0;
    if (!file.seek(pos) || !file.getChar(&byte) || !file.seek(pos) || !file.putChar(byte ^ 1)) return false;
    file.close();
    if (!quickPngPreview(request).isNull()) return false;
#endif
    return true;
}

bool jpeg(const QString& path) {
    // Odd dimensions force partial edge blocks and a partial last MCU.
    QImage source(4003, 515, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixel(x, y, qRgb((x / 32 * 37) % 256, y / 3, (x / 32 * 11) % 256));
    if (!source.save(path, "JPEG", 96)) return false;
    const auto read = [&] { return quickJpegPreview(path, true, [] { return false; }); };
    const auto image = read();
    if (image.size() != QSize(501, 65)) return false;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto a = image.pixelColor(x, y);
            const auto b = source.pixelColor(qMin(x * 8 + 4, source.width() - 1),
                                             qMin(y * 8 + 4, source.height() - 1));
            if (qAbs(a.red() - b.red()) > 6 || qAbs(a.green() - b.green()) > 6 ||
                qAbs(a.blue() - b.blue()) > 6) return false;
        }
    }
    return quickJpegPreview(path, true, [] { return true; }).isNull() &&
           truncateFixture(path) && read().isNull();
}

#ifdef LUMEN_FAST_INDEXED_PNG
bool png(const QString& path, QImage::Format format) {
    // Exercise RGB carry across SIMD and DEFLATE window boundaries, including alpha.
    QImage source(1007, 791, format);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixel(x, y, qRgba(x & 255, (x * y) & 255, y & 255, (x + y) & 255));
    if (!source.save(path)) return false;
    DecodeRequest request(path, DecodePurpose::Preview);
    if (quickPngPreview(request) != source) return false;
    request.activeConsumers = std::make_shared<std::atomic_int>(0);
    if (!quickPngPreview(request).isNull()) return false;
    request.activeConsumers.reset();
    return truncateFixture(path) && quickPngPreview(request).isNull();
}
#endif

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid() || !jpeg(dir.filePath("preview.jpg"))) return 1;
    if (!largePreviews(dir.filePath("large.jpg"))) return 4;
#ifdef LUMEN_FAST_INDEXED_PNG
    if (!png(dir.filePath("rgb.png"), QImage::Format_RGB32)) return 2;
    if (!png(dir.filePath("rgba.png"), QImage::Format_ARGB32)) return 3;
#endif
    return 0;
}
