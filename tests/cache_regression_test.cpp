#include "io/disk_cache_manager.h"
#include "io/png_preview_decoder.h"
#include "io/qt_image_decoder.h"
#include "io/thumbnail_disk_cache.h"
#include "core/display_histogram.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <cstring>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace mvpview;
using Cache = DiskCacheManager;

namespace {
bool writeBatch(const QString& root, const QString& prefix) {
    ThumbnailDiskCache cache(root);
    QImage image(128, 96, QImage::Format_RGB32);
    for (int i = 0; i < 80; ++i) {
        image.fill(qRgb(i, 120, 222));
        if (!cache.store(prefix + QString::number(i), image, {800 + i, 600}, 12)) return false;
    }
    return true;
}

bool sharedPack(const QString& root) {
    QImage image(48, 48, QImage::Format_RGB32);
    image.fill(Qt::cyan);
    {
        ThumbnailDiskCache a(root), b(root);
        if (!a.store("a", image) || !b.store("b", image) || !a.store("c", image) ||
            a.load("b").isNull() || b.load("c").isNull()) return false;
    }
    QFile pack(root + "/thumbnails.pack");
    if (!pack.open(QIODevice::Append) || pack.write("partial") != 7) return false;
    pack.close();
    QProcess peer;
#ifdef Q_OS_WIN
    peer.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    peer.start(QCoreApplication::applicationFilePath(), {"--write", root});
    if (!peer.waitForStarted() || !writeBatch(root, "left") ||
        !peer.waitForFinished() || peer.exitCode() != 0) return false;
    ThumbnailDiskCache reopened(root);
    for (auto key : {"a", "b", "c"})
        if (reopened.load(key).size() != image.size()) return false;
    for (auto prefix : {"left", "right"}) {
        for (int i = 0; i < 80; ++i) {
            const auto hit = reopened.load(prefix + QString::number(i));
            if (hit.size() != QSize(128, 96) || hit.text("mvpview.sourceWidth").toInt() != 800 + i)
                return false;
        }
    }
    return true;
}

bool compactSharedPack(const QString& root) {
    // Seed the v3 pack with sparse records so the test doesn't have to
    // encode 64 MiB of thumbnails. Only the real images are read back.
    QImage image(48, 48, QImage::Format_RGB32);
    image.fill(Qt::cyan);
    ThumbnailDiskCache peer(root);
    if (!peer.store("hot", image) || !peer.store("cold", image)) return false;
    const auto path = root + "/thumbnails.pack";
    QFile pack(path);
    if (!pack.open(QIODevice::ReadWrite) || !pack.seek(16)) return false;
    auto record = pack.read(40);
    if (record.size() != 40 || !pack.seek(pack.size())) return false;
    const quint32 payload = 8 * Cache::kMiB;
    std::memcpy(record.data() + 16, &payload, sizeof(payload));
    for (char i = 0; i < 8; ++i) {
        record[24] = i;
        if (pack.write(record) != record.size() || !pack.seek(pack.pos() + payload)) return false;
    }
    if (!pack.resize(pack.pos())) return false;
    pack.close();
    {
        ThumbnailDiskCache writer(root);
        if (writer.load("hot").isNull() || !writer.store("latest", image)) return false;
        QElapsedTimer timer;
        timer.start();
        while (QFileInfo(path).size() > 64 * Cache::kMiB && timer.elapsed() < 5000)
            QThread::msleep(10);
        if (QFileInfo(path).size() > 64 * Cache::kMiB) {
            qWarning("Compaction timed out, size %lld, epoch bytes %lld",
                     QFileInfo(path).size(), QFileInfo(path + ".guard").size());
            return false;
        }
        if (!peer.store("after", image) || writer.load("after").isNull()) return false;
    }
    ThumbnailDiskCache reopened(root);
    return !reopened.load("hot").isNull() && reopened.load("cold").isNull() &&
           !reopened.load("latest").isNull() && !reopened.load("after").isNull();
}

bool diskBudget(const QString& root) {
    Cache::setTotalBudgetBytes(256 * Cache::kMiB);
    const auto file = [](const QString& path, qint64 mib) {
        QFile f(path);
        return QDir().mkpath(QFileInfo(path).absolutePath()) &&
               f.open(QIODevice::NewOnly | QIODevice::WriteOnly) && f.resize(mib * Cache::kMiB);
    };
    const auto keep = root + "/png-rasters-v1/test.pixels";
    if (!file(keep, 210) || !file(root + "/png-overviews-v1/test.idx8", 12) ||
        !file(root + "/panorama-v2/" + QString(64, 'a') + "/preview.png", 70)) return false;
    if (Cache::currentUsageBytes() != 292 * Cache::kMiB || !Cache::enforceGlobalQuota(keep) ||
        Cache::currentUsageBytes() > Cache::totalBudgetBytes() || !QFile::exists(keep)) return false;
    if (Cache::enforceGlobalQuota(keep, 50 * Cache::kMiB)) return false;
    // The order of equally old files is filesystem dependent.
    QFile::remove(root + "/png-overviews-v1/test.idx8");
    QDir().rmdir(root + "/png-overviews-v1");
    QDir().rmdir(root + "/panorama-v2");
    return QFile::remove(keep);
}

bool uncachedPng(const QString& root, QImage::Format format) {
    // Force the same fallback as an over-quota raster without a GiB allocation.
    const auto path = root + "/input.png";
    QImage src(1100, 512, format);
    for (int y = 0; y < src.height(); ++y)
        for (int x = 0; x < src.width(); ++x)
            src.setPixelColor(x, y, QColor::fromRgba64(quint16(x * 55), quint16(y * 100),
                                                       quint16(x + y), 49155));
    if (!src.save(path)) return false;
    QtImageDecoder decoder;
    auto preview = decoder.decode({path, DecodePurpose::Preview, {160, 160}});
    if (!preview.frame || !preview.frame->mappedPixels.tiles) return false;
    const auto& raster = preview.frame->mappedPixels;
    const QRect area(1036, 448, 64, 64);
    const auto crop = pngViewport(raster, area, area.size());
    if (crop.size() != area.size() || raster.pixelColor(area.center()) != src.pixelColor(area.center()))
        return false;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            if (crop.pixelColor(x, y) != src.pixelColor(area.topLeft() + QPoint(x, y))) return false;
    if (!DisplayHistogramAnalyzer::analyzeNativeRgb(*preview.frame).isValid()) return false;
    const auto full = decoder.decode({path, DecodePurpose::Full});
    if (!full.frame || !full.frame->qImage() || full.frame->qImage()->size() != src.size() ||
        full.frame->qImage()->pixelColor(area.center()) != src.pixelColor(area.center())) return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.close();
    return pngViewport(raster, area, area.size()).isNull() && !raster.pixelColor(area.center()).isValid();
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && app.arguments().at(1) == "--write")
        return writeBatch(app.arguments().at(2), "right") ? 0 : 1;
    QStandardPaths::setTestModeEnabled(true);
    const auto root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (root.isEmpty() || !QDir().mkpath(root)) return 1;
    QTemporaryDir dir(root + "/cache-regression-XXXXXX");
    if (!dir.isValid()) return 2;
    app.setApplicationName(QDir(dir.path()).dirName());
    QImageReader::setAllocationLimit(1);
    if (!sharedPack(dir.filePath("pack"))) return 3;
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cache.isEmpty() || !cache.contains(app.applicationName()) || !diskBudget(cache)) return 4;
    const auto rasters = Cache::directory(Cache::Category::PngRaster);
    if (!QDir().rmdir(rasters)) return 5;
    QFile block(rasters);
    if (!block.open(QIODevice::NewOnly | QIODevice::WriteOnly)) return 6;
    block.close();
    if (!uncachedPng(dir.path(), QImage::Format_RGB32)) return 7;
    if (!uncachedPng(dir.path(), QImage::Format_RGBA64)) return 8;
    if (!block.remove()) return 9;
    QDir().rmdir(cache);
    if (QFileInfo(cache).dir().dirName() == app.applicationName())
        QDir().rmdir(QFileInfo(cache).absolutePath());
    if (!compactSharedPack(dir.filePath("compact"))) return 10;
    return 0;
}
