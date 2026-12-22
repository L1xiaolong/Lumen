#include "io/panorama_source.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>

#include <jpeglib.h>

#if defined(Q_OS_WIN)
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

QByteArray jpegFixture() {
    QImage image(1100, 550, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            row[x] = qRgb((x / 3 + y) % 256, (x + y / 8) % 256, (y / 4) % 256);
    }
    QBuffer buffer;
    require(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "JPEG", 93),
            "could not create JPEG fixture");
    return buffer.data();
}

QString writeFixture(const QString& directory, const QString& name, const QByteArray& jpeg,
                     const QByteArray& attributes = {}) {
    const QString path = directory + QLatin1Char('/') + name;
    QFile output(path);
    require(output.open(QIODevice::WriteOnly), "could not open fixture");
    if (attributes.isEmpty()) {
        require(output.write(jpeg) == jpeg.size(), "could not write JPEG");
        return path;
    }
    const auto xmp = QByteArray("http://ns.adobe.com/xap/1.0/\0", 29) +
        "<rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
        "<rdf:Description xmlns:p='http://ns.google.com/photos/1.0/panorama/'"
        " p:ProjectionType='equirectangular' p:InitialHorizontalFOVDegrees='44' " +
        attributes + "/></rdf:RDF>";
    const auto length = xmp.size() + 2;
    const char header[]{char(0xff), char(0xe1), char(length >> 8), char(length)};
    require(output.write(jpeg.constData(), 2) == 2 && output.write(header, 4) == 4 &&
            output.write(xmp) == xmp.size() &&
            output.write(jpeg.constData() + 2, jpeg.size() - 2) == jpeg.size() - 2,
            "could not write GPano fixture");
    return path;
}

QByteArray largeJpegFixture() {
    // Generate an asymmetric image one scanline at a time so the fixture itself
    // does not spend the memory the integration test is trying to bound.
    constexpr int width = 32768;
    jpeg_compress_struct encoder{};
    jpeg_error_mgr errors{};
    encoder.err = jpeg_std_error(&errors);
    jpeg_create_compress(&encoder);
    unsigned char* bytes = nullptr;
    unsigned long length = 0;
    jpeg_mem_dest(&encoder, &bytes, &length);
    encoder.image_width = width;
    encoder.image_height = width / 2;
    encoder.input_components = 3;
    encoder.in_color_space = JCS_RGB;
    jpeg_set_defaults(&encoder);
    jpeg_set_quality(&encoder, 90, TRUE);
    jpeg_start_compress(&encoder, TRUE);

    QByteArray scanline(width * 3, Qt::Uninitialized);
    auto* pixels = reinterpret_cast<JSAMPROW>(scanline.data());
    for (unsigned row = 0; row < encoder.image_height; ++row) {
        if (row % 64 == 0) {
            const auto green = uchar(55 + row / 64 % 80);
            for (int x = 0; x < width; ++x) {
                const auto highlight = uchar(x / 64 % 32);
                pixels[x * 3] = x < width / 2 ? uchar(208 + highlight) : uchar(24);
                pixels[x * 3 + 1] = green;
                pixels[x * 3 + 2] = x < width / 2 ? uchar(24) : uchar(208 + highlight);
            }
        }
        jpeg_write_scanlines(&encoder, &pixels, 1);
    }
    jpeg_finish_compress(&encoder);
    jpeg_destroy_compress(&encoder);
    const std::unique_ptr<unsigned char, decltype(&std::free)> encoded(bytes, &std::free);
    return QByteArray(reinterpret_cast<const char*>(encoded.get()), qsizetype(length));
}

qint64 peakResidentBytes() {
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, counters.cb)) return -1;
    return qint64(counters.PeakWorkingSetSize);
#else
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return -1;
#if defined(Q_OS_MACOS)
    return usage.ru_maxrss;
#else
    return qint64(usage.ru_maxrss) * 1024;
#endif
#endif
}

void validate32k(const QString& directory) {
    const auto source = writeFixture(directory, QStringLiteral("32K 球面.jpg"), largeJpegFixture(),
        "p:FullPanoWidthPixels='32768' p:FullPanoHeightPixels='16384'");
    const auto info = probePanorama(source);
    require(info.autoPreview && !info.multipleScans && info.size == QSize(32768, 16384),
            "32K single-scan JPEG was not recognized");
    const auto neverCancel = [] { return false; };
    const auto preview = decodePanoramaPreview(source, info, neverCancel);
    require(preview.size() == QSize(4096, 2048), "32K source did not use bounded preview decoding");

    const auto cache = directory + QStringLiteral("/tiles");
    savePanoramaPreview(cache, preview);
    require(readPanoramaPreview(cache) == preview, "warm preview differs from the decoded preview");
    QSet<int> published;
    require(buildPanoramaTiles(source, info, cache, neverCancel, [&published](int level, int row) {
                published.insert(panoramaRowKey(level, row));
            }), "32K cache generation failed");
    require(panoramaCacheComplete(cache, info.size, published) && published.size() == 62 &&
            availablePanoramaRows(cache) == published, "32K pyramid did not publish all five levels");

    for (const auto& level : {0, 2, 4}) {
        const QSize size = panoramaLevels(info.size).at(level);
        const int lastColumn = size.width() / panoramaTileSize - 1;
        const auto first = readPanoramaTile(cache, {level, 0, 0});
        const auto last = readPanoramaTile(cache, {level, lastColumn, 0});
        require(first.size() == QSize(panoramaTileExtent, panoramaTileExtent) &&
                last.size() == first.size(), "32K longitude edge tiles are incomplete");
        require(qRed(first.pixel(16, 16)) > 160 && qBlue(last.pixel(16, 16)) > 160,
                "pyramid levels do not retain the two sides of the source image");
        require(first.pixel(0, 16) == last.pixel(panoramaTileSize, 16) &&
                last.pixel(panoramaTileSize + panoramaTileBorder, 16) ==
                    first.pixel(panoramaTileBorder, 16), "32K tiles do not wrap across the longitude seam");
    }

    constexpr qint64 mib = 1024 * 1024;
    const auto peak = peakResidentBytes();
    require(peak >= 0, "could not read the test process peak resident memory");
    std::cout << "32K cache, 62 rows. Peak resident memory: " << peak / mib << " MiB\n";
    require(peak <= 512 * mib, "32K cache generation exceeded the process memory budget");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir directory;
        require(directory.isValid(), "could not allocate test directory");
        if (app.arguments().contains(QStringLiteral("--large"))) {
            validate32k(directory.path());
            return 0;
        }
        const auto jpeg = jpegFixture();
        const auto flat = probePanorama(writeFixture(directory.path(), QStringLiteral("wide.jpg"), jpeg));
        const auto source = writeFixture(directory.path(), QStringLiteral("球面.jpg"), jpeg,
                                        "p:FullPanoWidthPixels='1100' p:FullPanoHeightPixels='550'");
        const auto info = probePanorama(source);
        const auto optOut = probePanorama(writeFixture(directory.path(), QStringLiteral("opt-out.jpg"), jpeg,
                                                    "p:UsePanoramaViewer='False'"));
        const auto cropped = probePanorama(writeFixture(directory.path(), QStringLiteral("cropped.jpg"), jpeg,
                                                     "p:CroppedAreaLeftPixels='20'"));
        require(flat.canPreview && !flat.autoPreview, "wide image was classified as an automatic panorama");
        require(info.canPreview && info.autoPreview && info.size == QSize(1100, 550) &&
                info.initialHorizontalFov == 44, "GPano data was lost");
        require(optOut.canPreview && !optOut.autoPreview, "GPano opt-out was ignored");
        require(!cropped.canPreview, "cropped image was accepted as a full sphere");

        const auto neverCancel = [] { return false; };
        const auto preview = decodePanoramaPreview(source, info, neverCancel);
        require(preview.size() == info.size, "small preview differs from the JPEG raster size");

        const auto cache = directory.filePath(QStringLiteral("tiles"));
        int rows = 0;
        require(!buildPanoramaTiles(source, info, cache, [&rows] { return rows > 0; },
                                   [&rows](int, int) { ++rows; }),
                "cancelled build reported success");
        require(!panoramaCacheComplete(cache, info.size, availablePanoramaRows(cache)),
                "cancelled build published a complete cache");
        require(buildPanoramaTiles(source, info, cache, neverCancel, [](int, int) {}),
                "could not rebuild after cancellation");
        require(panoramaCacheComplete(cache, info.size, availablePanoramaRows(cache)) &&
                availablePanoramaRows(cache).size() == 2,
                "cache did not publish both rows");

        const auto northwest = readPanoramaTile(cache, {0, 0, 0});
        const auto southeast = readPanoramaTile(cache, {0, 2, 1});
        require(northwest.size() == QSize(panoramaTileExtent, panoramaTileExtent) &&
                southeast.size() == northwest.size(), "edge cache is incomplete");
        require(northwest.pixel(0, 0) == preview.pixel(1098, 0) &&
                northwest.pixel(2, 2) == preview.pixel(0, 0) &&
                southeast.pixel(77, 39) == preview.pixel(1099, 549) &&
                southeast.pixel(78, 40) == preview.pixel(0, 549),
                "longitude wrapping or pole extension was decoded incorrectly");

        QFile corrupt(directory.filePath(QStringLiteral("tiles/0-0.tiles")));
        require(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                corrupt.write("truncated", 9) == 9, "could not truncate cache");
        corrupt.close();
        require(readPanoramaTile(cache, {0, 0, 0}).isNull(), "bad cache row was decoded");
        require(corrupt.remove(), "could not remove cache row");
        require(!panoramaCacheComplete(cache, info.size, availablePanoramaRows(cache)),
                "completion marker hid a missing row");
        require(buildPanoramaTiles(source, info, cache, neverCancel, [](int, int) {}) &&
                readPanoramaTile(cache, {0, 0, 0}) == northwest,
                "cache with a missing row did not repair on reopen");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
