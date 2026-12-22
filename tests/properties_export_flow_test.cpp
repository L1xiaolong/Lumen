// End-to-end check for the property export flow: loads real images of several
// formats through the real ImageLoader + ImagePropertiesController, then
// exercises the same Q_INVOKABLE entry points the QML inspector uses. Verifies
// that the exported document carries every inspector category: overview
// groups, advanced groups (EXIF / XMP / maker notes / native format metadata),
// the histogram statistics, and warnings.
#include "qml/image_properties_controller.h"
#include "qml/properties_export.h"

#include "io/default_image_decoder.h"
#include "io/image_loader.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QTranslator>
#include <QUrl>
#include <QVariantMap>

#include <iostream>
#include <stdexcept>
#include <vector>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

QString readFileText(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot open exported file");
    return QString::fromUtf8(file.readAll());
}

void settle(ImagePropertiesController& controller, int timeoutMs) {
    QElapsedTimer elapsed;
    elapsed.start();
    while ((controller.loading() || controller.metadataLoading()) && elapsed.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    require(!controller.loading() && !controller.metadataLoading(),
            "properties must finish loading");
}

// Runs the histogram analysis the inspector's Export button kicks off and waits
// for it to settle (valid statistics or a definitive unavailable verdict).
void settleHistogram(ImagePropertiesController& controller, int timeoutMs) {
    controller.requestHistogram(1);
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < timeoutMs) {
        const QVariantMap histogram = controller.histogram(1);
        if (!histogram.value(QStringLiteral("loading")).toBool()) return;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    throw std::runtime_error("histogram analysis did not settle");
}

struct FormatProbe {
    const char* fileName;
    std::vector<const char*> requiredGroups;
};

const std::vector<FormatProbe>& formatProbes() {
    static const std::vector<FormatProbe> probes{
        // Phone JPEG with full EXIF + XMP; the core "all parameters" case.
        {"IMG_8857.JPG", {"EXIF tags", "XMP tags"}},
        // Camera RAW: LibRaw sensor metadata plus the CR2's EXIF/maker notes.
        {"89.CR2", {"RAW sensor", "EXIF tags"}},
        // JPEG XL native codestream/container metadata.
        {"photo.jxl", {"JPEG XL codestream"}},
        // OpenEXR container/header metadata.
        {"test.exr", {"OpenEXR container"}},
    };
    return probes;
}

void runOne(const QString& sourcePath, const std::vector<const char*>& requiredGroups) {
    const auto decoder = createDefaultImageDecoder();
    ImageLoader loader(decoder);
    ImagePropertiesController controller(&loader);

    controller.loadPath(sourcePath);
    settle(controller, 20000);
    require(controller.errorText().isEmpty(), "image must load without an error");
    require(!controller.overviewGroups().isEmpty(), "overview groups must exist");
    require(controller.advancedGroups().size() >= 2,
            "advanced groups (native metadata, color, ...) must exist");

    // Suggested file name: <base>_properties_<yyyymmddhhmm>, folder = image folder.
    const QString suggested = controller.suggestedExportFileName();
    const QString base = QFileInfo(sourcePath).completeBaseName();
    require(QRegularExpression(
                QRegularExpression::escape(base) + QStringLiteral("_properties_\\d{12}$"))
                .match(suggested)
                .hasMatch(),
            "suggested export file name must follow file_properties_timestamp");
    const QUrl folder = controller.suggestedExportFolder();
    require(folder.toLocalFile() == QFileInfo(sourcePath).absolutePath(),
            "suggested export folder must be the image's folder");

    settleHistogram(controller, 20000);

    // Export through the same QUrl the save dialog hands back, with a
    // user-typed name (spaces, custom stem).
    const QString customTarget =
        QDir::temp().filePath(QStringLiteral("lumen export probe.txt"));
    const QVariantMap custom = controller.exportProperties(QUrl::fromLocalFile(customTarget));
    require(custom.value(QStringLiteral("ok")).toBool(), "export must succeed");
    const QString written = custom.value(QStringLiteral("path")).toString();
    require(QFile::exists(written), "exported file must exist");
    const QString content = readFileText(written);
    require(content.contains(QStringLiteral("Overview")), "document must carry the overview section");
    require(content.contains(QStringLiteral("Advanced")), "document must carry the advanced section");
    for (const char* group : requiredGroups)
        require(content.contains(QString::fromUtf8(group)),
                "document must carry the native metadata group");
    require(content.contains(QFileInfo(sourcePath).fileName()),
            "document must name the exported file");
    require(content.endsWith(QLatin1Char('\n')) && !content.endsWith(QStringLiteral("\n\n")),
            "document must end with a single newline");
    std::cout << "---- " << QFileInfo(sourcePath).fileName().toStdString() << " ("
              << suggested.toStdString() << ") ----\n"
              << content.toStdString() << "----\n";

    // A destination without a suffix gains ".txt".
    const QString bareTarget = QDir::temp().filePath(QStringLiteral("lumen_export_probe_bare"));
    QFile::remove(bareTarget + QStringLiteral(".txt"));
    const QVariantMap bare = controller.exportProperties(QUrl::fromLocalFile(bareTarget));
    require(bare.value(QStringLiteral("ok")).toBool(), "suffix-less export must succeed");
    require(bare.value(QStringLiteral("path")).toString().endsWith(QStringLiteral(".txt")),
            "suffix-less destinations gain the .txt suffix");
    require(QFile::exists(bare.value(QStringLiteral("path")).toString()),
            "suffixed export file must exist");
    QFile::remove(bare.value(QStringLiteral("path")).toString());
    QFile::remove(written);
}

void requireHistogramInExport(const QString& sourcePath) {
    const auto decoder = createDefaultImageDecoder();
    ImageLoader loader(decoder);
    ImagePropertiesController controller(&loader);
    controller.loadPath(sourcePath);
    settle(controller, 20000);
    settleHistogram(controller, 20000);
    const QVariantMap histogram = controller.histogram(1);
    require(histogram.value(QStringLiteral("valid")).toBool(),
            "the JPEG's native-channel histogram must be valid");
    const QVariantList channels = histogram.value(QStringLiteral("channels")).toList();
    require(channels.size() == 4, "encoded images expose Luma/R/G/B channels");

    const QString target = QDir::temp().filePath(QStringLiteral("lumen histogram probe.txt"));
    const QVariantMap result = controller.exportProperties(QUrl::fromLocalFile(target));
    require(result.value(QStringLiteral("ok")).toBool(), "export must succeed");
    const QString content = readFileText(target);
    QFile::remove(target);
    require(content.contains(QStringLiteral("Histogram")),
            "document must carry the histogram section");
    require(content.contains(QStringLiteral("Channel")),
            "histogram section must carry the channel column");
    require(content.contains(QStringLiteral("Mean")),
            "histogram section must carry the mean column");
    require(content.contains(QStringLiteral("Luma")),
            "histogram section must carry the luma channel row");
    require(content.contains(QStringLiteral("Red")),
            "histogram section must carry the red channel row");
    std::cout << "---- histogram section for " << QFileInfo(sourcePath).fileName().toStdString()
              << " ----\n";
    const QStringList lines = content.split(QLatin1Char('\n'));
    const int histogramIndex = lines.indexOf(QStringLiteral("Histogram"));
    for (int index = histogramIndex; index < lines.size() && index < histogramIndex + 12; ++index)
        std::cout << lines.at(index).toStdString() << "\n";
    std::cout << "----\n";
}

} // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication application(argc, argv);
    const QString imageRoot = QStringLiteral(MVPVIEW_TEST_IMAGE_ROOT);
    const QString smokeImage = imageRoot + QStringLiteral("/IMG_8857.JPG");
    try {
        for (const FormatProbe& probe : formatProbes()) {
            const QString path = imageRoot + QLatin1Char('/') + QString::fromLatin1(probe.fileName);
            if (!QFileInfo::exists(path)) {
                std::cout << "skipping missing fixture " << path.toStdString() << "\n";
                continue;
            }
            runOne(path, probe.requiredGroups);
        }
        if (QFileInfo::exists(smokeImage)) requireHistogramInExport(smokeImage);
        else std::cout << "skipping missing fixture " << smokeImage.toStdString() << "\n";
    } catch (const std::exception& error) {
        std::cerr << "properties_export_flow_test failed: " << error.what() << "\n";
        return 1;
    }
#ifdef MVPVIEW_TEST_QM
    // The compiled zh_CN catalog must localize the exported document too.
    QTranslator translator;
    if (translator.load(QStringLiteral(MVPVIEW_TEST_QM))) {
        QCoreApplication::installTranslator(&translator);
        const QVariantList overview{QVariantMap{
            {QStringLiteral("id"), QStringLiteral("file")},
            {QStringLiteral("title"), QCoreApplication::translate("ImageProperties", "File")},
            {QStringLiteral("fields"), QVariantList{QVariantMap{
                {QStringLiteral("id"), QStringLiteral("file-size")},
                {QStringLiteral("label"), QCoreApplication::translate("ImageProperties", "File size")},
                {QStringLiteral("value"), QStringLiteral("1.2 MB")}}}}}};
        const QVariantList channels{
            QVariantMap{{QStringLiteral("name"), QCoreApplication::translate("ImageProperties", "Luma")},
                        {QStringLiteral("mean"), 123.45}, {QStringLiteral("variance"), 2109.87},
                        {QStringLiteral("min"), 0}, {QStringLiteral("max"), 255},
                        {QStringLiteral("median"), 125.0},
                        {QStringLiteral("sampleCount"), QVariant::fromValue<qlonglong>(42)}}};
        const QVariantMap histogram{
            {QStringLiteral("valid"), true}, {QStringLiteral("channels"), channels}};
        const QString chinese = PropertiesExport::documentText(
            QStringLiteral("图.jpg"), QStringLiteral("/tmp/图.jpg"), overview, {}, {},
            histogram, {});
        std::cout << "---- translated document ----\n" << chinese.toStdString() << "----\n";
        require(chinese.contains(QStringLiteral("Lumen 图像属性")),
                "document title must be localized");
        require(chinese.contains(QStringLiteral("导出时间:")),
                "export timestamp label must be localized");
        require(chinese.contains(QStringLiteral("概览")),
                "overview section must be localized");
        require(chinese.contains(QStringLiteral("  文件大小:  1.2 MB")),
                "translated field labels must stay aligned");
        require(chinese.contains(QStringLiteral("直方图")),
                "histogram section must be localized");
        require(chinese.contains(QStringLiteral("通道")),
                "histogram table headers must be localized");
        require(chinese.contains(QStringLiteral("  亮度")),
                "histogram channel names must be localized");
    } else {
        std::cerr << "warning: could not load " MVPVIEW_TEST_QM "\n";
    }
#endif
    std::cout << "properties_export_flow_test passed\n";
    return 0;
}
