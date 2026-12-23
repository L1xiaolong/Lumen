#include "qml/properties_export.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QStringList>
#include <QTime>
#include <QVariantList>
#include <QVariantMap>

#include <iostream>
#include <stdexcept>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

QVariantMap field(const QString& label, const QString& value,
                  const QVariantList& matrix = {}) {
    QVariantMap result{{QStringLiteral("id"), QString()},
                       {QStringLiteral("label"), label},
                       {QStringLiteral("value"), value},
                       {QStringLiteral("mono"), true}};
    if (!matrix.isEmpty()) result.insert(QStringLiteral("matrix"), matrix);
    return result;
}

QVariantMap group(const QString& title, const QVariantList& fields) {
    return QVariantMap{{QStringLiteral("id"), QString()},
                       {QStringLiteral("title"), title},
                       {QStringLiteral("fields"), fields}};
}

// One channel row shaped like the controller's native-channel histogram map.
QVariantMap channel(const QString& name, double mean, double variance, double min, double max,
                    double median, qlonglong sampleCount) {
    return QVariantMap{{QStringLiteral("name"), name},
                       {QStringLiteral("mean"), mean},
                       {QStringLiteral("variance"), variance},
                       {QStringLiteral("min"), min},
                       {QStringLiteral("max"), max},
                       {QStringLiteral("median"), median},
                       {QStringLiteral("sampleCount"), QVariant::fromValue(sampleCount)}};
}

QVariantMap histogramMap(const QVariantList& channels, const QString& summary = QString(),
                         bool floatingPoint = false) {
    QVariantMap result{{QStringLiteral("valid"), true},
                       {QStringLiteral("floatingPoint"), floatingPoint},
                       {QStringLiteral("channels"), channels}};
    if (!summary.isEmpty()) result.insert(QStringLiteral("summary"), summary);
    return result;
}

QString rule(QChar fill) {
    return QString(80, fill);
}

QString pad(int count) {
    return QString(count, QLatin1Char(' '));
}

void requireSuggestedFileNames() {
    const QDateTime stamp(QDate(2026, 11, 26), QTime(22, 48));
    require(PropertiesExport::suggestedFileName(
                QStringLiteral("/Users/li/Pictures/IMG_4012.jpg"), stamp)
                == QStringLiteral("IMG_4012_properties_202611262248"),
            "file name must be <base>_properties_<yyyymmddhhmm>");
    require(PropertiesExport::suggestedFileName(
                QStringLiteral("/Users/li/Pictures/panorama"), stamp)
                .startsWith(QStringLiteral("panorama_properties_202611262248")),
            "extension-less files keep the whole base name");
    require(PropertiesExport::suggestedFileName(QString(), stamp)
                .startsWith(QStringLiteral("image_properties_")),
            "an empty source path falls back to a generic base name");
    const QDateTime morning(QDate(2026, 11, 26), QTime(9, 5));
    require(PropertiesExport::suggestedFileName(QStringLiteral("/x/a.jpg"), morning)
                .endsWith(QStringLiteral("_202611260905")),
            "hours and minutes are zero padded");
}

void requireDocumentLayout() {
    const QDateTime stamp(QDate(2026, 11, 26), QTime(22, 48));
    const QVariantList overview{
        group(QStringLiteral("Image"),
              {field(QStringLiteral("Format"), QStringLiteral("JPEG")),
               field(QStringLiteral("Dimensions"), QStringLiteral("4032 × 3024 px"))})};
    const QVariantList advanced{
        group(QStringLiteral("Color"),
              {field(QStringLiteral("Source primaries"), QStringLiteral("BT.709")),
               field(QStringLiteral("Color correction matrix"), QStringLiteral("ignored"),
                    {QStringLiteral("0.4360"), QStringLiteral("0.3851"), QStringLiteral("0.1789"),
                     QStringLiteral("0.2225"), QStringLiteral("0.7170"), QStringLiteral("0.0605"),
                     QStringLiteral("0.0139"), QStringLiteral("0.0971"), QStringLiteral("0.7141")})})};
    // Small sample counts avoid locale-specific digit grouping in the table.
    const QVariantMap histogram = histogramMap(
        {channel(QStringLiteral("Luma"), 123.45, 2109.87, 0, 255, 125.0, 42),
         channel(QStringLiteral("Red"), 130.11, 1980.44, 2, 255, 132.0, 42)},
        QStringLiteral("4096 × 3072 analysis · 42 samples"));
    const QString document = PropertiesExport::documentText(
        QStringLiteral("IMG_4012.jpg"), QStringLiteral("/Users/li/Pictures/IMG_4012.jpg"),
        overview, advanced, {QStringLiteral("Color profile mismatch")}, histogram, stamp);

    // The tests run without installed translators, so labels are source text.
    // Per-group value alignment: "Image" labels pad to 10 columns ("Dimensions"),
    // "Color" labels to 23 ("Color correction matrix").
    QStringList expected;
    expected << rule(QLatin1Char('='))
             << pad(29) + QStringLiteral("Lumen Image Properties")
             << rule(QLatin1Char('='))
             << QStringLiteral("  File:") + pad(7) + QStringLiteral("IMG_4012.jpg")
             << QStringLiteral("  Path:") + pad(7)
                + QDir::toNativeSeparators(QStringLiteral("/Users/li/Pictures/IMG_4012.jpg"))
             << QStringLiteral("  Exported:") + pad(3)
                + QLocale().toString(stamp, QLocale::ShortFormat)
             << QString() << QString()
             << rule(QLatin1Char('-')) << QStringLiteral("Overview") << rule(QLatin1Char('-'))
             << QString()
             << QStringLiteral("Image")
             << QStringLiteral("  Format:") + pad(6) + QStringLiteral("JPEG")
             << QStringLiteral("  Dimensions:") + pad(2) + QStringLiteral("4032 × 3024 px")
             << QString() << QString()
             << rule(QLatin1Char('-')) << QStringLiteral("Advanced") << rule(QLatin1Char('-'))
             << QString()
             << QStringLiteral("Color")
             << QStringLiteral("  Source primaries:") + pad(9) + QStringLiteral("BT.709")
             << QStringLiteral("  Color correction matrix:")
             << pad(4) + QStringLiteral("0.4360, 0.3851, 0.1789")
             << pad(4) + QStringLiteral("0.2225, 0.7170, 0.0605")
             << pad(4) + QStringLiteral("0.0139, 0.0971, 0.7141")
             << QString() << QString()
             << rule(QLatin1Char('-')) << QStringLiteral("Histogram") << rule(QLatin1Char('-'))
             << QString()
             << QStringLiteral("  4096 × 3072 analysis · 42 samples")
             << QString()
             << QStringLiteral("  Channel") + pad(2) + QStringLiteral("Mean") + pad(4)
                + QStringLiteral("Variance") + pad(2) + QStringLiteral("Min") + pad(2)
                + QStringLiteral("Max") + pad(2) + QStringLiteral("Median") + pad(2)
                + QStringLiteral("Samples")
             << QStringLiteral("  Luma") + pad(5) + QStringLiteral("123.45") + pad(2)
                + QStringLiteral("2109.87") + pad(3) + QStringLiteral("0") + pad(4)
                + QStringLiteral("255") + pad(2) + QStringLiteral("125.0") + pad(3)
                + QStringLiteral("42")
             << QStringLiteral("  Red") + pad(6) + QStringLiteral("130.11") + pad(2)
                + QStringLiteral("1980.44") + pad(3) + QStringLiteral("2") + pad(4)
                + QStringLiteral("255") + pad(2) + QStringLiteral("132.0") + pad(3)
                + QStringLiteral("42")
             << QString() << QString()
             << rule(QLatin1Char('-')) << QStringLiteral("Warnings") << rule(QLatin1Char('-'))
             << QStringLiteral("  - Color profile mismatch");
    const QString expectedDocument = expected.join(QLatin1Char('\n')) + QLatin1Char('\n');
    if (document != expectedDocument) {
        for (int index = 0; index < qMax(document.size(), expectedDocument.size()); ++index) {
            const QChar actualChar = index < document.size() ? document.at(index) : QChar(u'\0');
            const QChar expectedChar = index < expectedDocument.size() ? expectedDocument.at(index) : QChar(u'\0');
            if (actualChar != expectedChar) {
                std::cout << "first diff at index " << index << " (line "
                          << static_cast<int>(QStringView(document.left(index)).count(QLatin1Char('\n'))) + 1
                          << "): actual char code " << static_cast<int>(actualChar.unicode())
                          << " expected char code " << static_cast<int>(expectedChar.unicode())
                          << "\n";
                const QStringList actualLines = document.split(QLatin1Char('\n'));
                const QStringList expectedLines = expectedDocument.split(QLatin1Char('\n'));
                const int lineNumber = static_cast<int>(QStringView(document.left(index)).count(QLatin1Char('\n')));
                if (lineNumber < actualLines.size())
                    std::cout << "actual   line " << lineNumber + 1 << ": [" << actualLines.at(lineNumber).toStdString() << "]\n";
                if (lineNumber < expectedLines.size())
                    std::cout << "expected line " << lineNumber + 1 << ": [" << expectedLines.at(lineNumber).toStdString() << "]\n";
                break;
            }
        }
    }
    require(document == expectedDocument,
            "document layout must match the aligned plain-text format");
    require(document.endsWith(QLatin1Char('\n')) && !document.endsWith(QStringLiteral("\n\n")),
            "document must end with exactly one newline");
    require(!document.contains(QLatin1String("| ")),
            "matrix values must not use the inline pipe separator");
}

void requireHistogramFormatting() {
    const QDateTime stamp(QDate(2026, 11, 26), QTime(22, 48));
    // Floating-point domains (EXR) use the compact form: integers without
    // decimals, fractions with up to six significant digits.
    const QString document = PropertiesExport::documentText(
        QStringLiteral("a.exr"), QStringLiteral("/tmp/a.exr"), {}, {},
        {}, histogramMap({channel(QStringLiteral("Luma"), 0.5, -12.25, -1, 4, 1.5, 7)},
                         QString(), true),
        stamp);
    const QStringList lines = document.split(QLatin1Char('\n'));
    // Column widths: Channel max(7,4)=7, Mean max(4,3)=4, Variance max(8,6)=8,
    // Min max(3,2)=3, Max max(3,1)=3, Median max(6,3)=6, Samples max(7,1)=7.
    require(lines.contains(QStringLiteral("  Channel") + pad(2) + QStringLiteral("Mean") + pad(2)
                           + QStringLiteral("Variance") + pad(2) + QStringLiteral("Min") + pad(2)
                           + QStringLiteral("Max") + pad(2) + QStringLiteral("Median") + pad(2)
                           + QStringLiteral("Samples")),
            "histogram table headers must align");
    require(lines.contains(QStringLiteral("  Luma") + pad(5) + QStringLiteral("0.5") + pad(3)
                           + QStringLiteral("-12.25") + pad(4) + QStringLiteral("-1") + pad(3)
                           + QStringLiteral("4") + pad(4) + QStringLiteral("1.5") + pad(5)
                           + QStringLiteral("7")),
            "floating-point statistics must use the compact form");

    // Large floating-point statistics round to six significant digits and keep
    // the locale-formatted sample count.
    const QVariantList channels{
        channel(QStringLiteral("Luma"), 4, 123456.789, 0, 65504, 3.5, 65000)};
    const QString large = PropertiesExport::documentText(
        QStringLiteral("b.exr"), QStringLiteral("/tmp/b.exr"), {}, {},
        {}, histogramMap(channels, QString(), true), stamp);
    require(large.contains(QStringLiteral("123457")),
            "floating-point variance rounds to six significant digits");
    require(large.contains(QLocale().toString(qlonglong(65000))),
            "sample counts use the locale digit grouping");

    // Invalid or channel-less histograms contribute no section.
    const QVariantMap invalid{{QStringLiteral("valid"), false}};
    require(!PropertiesExport::documentText(QStringLiteral("a"), QStringLiteral("/a"), {}, {},
                                             {}, invalid, stamp)
                 .contains(QStringLiteral("Histogram")),
            "invalid histograms must be omitted");
    require(!PropertiesExport::documentText(QStringLiteral("a"), QStringLiteral("/a"), {}, {},
                                             {}, histogramMap({}), stamp)
                 .contains(QStringLiteral("Histogram")),
            "channel-less histograms must be omitted");
    require(!PropertiesExport::documentText(QStringLiteral("a"), QStringLiteral("/a"), {}, {},
                                             {}, {}, stamp)
                 .contains(QStringLiteral("Histogram")),
            "absent histograms must be omitted");
}

void requireAlignmentAndOmissions() {
    const QDateTime stamp(QDate(2026, 11, 26), QTime(22, 48));
    // East Asian wide labels occupy two display columns, so every row pads to
    // the same value column even though the character counts differ.
    const QVariantList overview{
        group(QStringLiteral("File"),
              {field(QStringLiteral("文件大小"), QStringLiteral("4.2 MB")),
               field(QStringLiteral("Full path"), QStringLiteral("/x/y.jpg")),
               field(QStringLiteral("Description"), QStringLiteral("first\nsecond"))})};
    const QString document = PropertiesExport::documentText(
        QStringLiteral("y.jpg"), QStringLiteral("/x/y.jpg"), overview, {}, {}, {}, stamp);
    const QStringList lines = document.split(QLatin1Char('\n'));
    require(lines.contains(QStringLiteral("  文件大小:") + pad(5) + QStringLiteral("4.2 MB")),
            "wide labels must align using display columns");
    require(lines.contains(QStringLiteral("  Full path:") + pad(4) + QStringLiteral("/x/y.jpg")),
            "narrow labels must align to the same value column");
    require(lines.contains(QStringLiteral("  Description:") + pad(2) + QStringLiteral("first")),
            "multi-line values keep the aligned first row");
    require(lines.contains(pad(4) + QStringLiteral("second")),
            "multi-line values continue on an indented row");
    require(!lines.contains(QStringLiteral("Advanced")),
            "empty sections must be omitted");
    require(!lines.contains(QStringLiteral("Warnings")),
            "a section without warnings must be omitted");

    // Sections whose groups carry no fields are omitted entirely.
    const QString empty = PropertiesExport::documentText(
        QStringLiteral("y.jpg"), QStringLiteral("/x/y.jpg"),
        {group(QStringLiteral("Empty"), {}), group(QStringLiteral("Empty2"), {})}, {}, {}, {}, stamp);
    require(!empty.contains(QStringLiteral("Empty")),
            "field-less groups must be skipped");
    require(!empty.contains(QStringLiteral("Overview")),
            "sections without field rows must be omitted");
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication application(argc, argv);
    try {
        requireSuggestedFileNames();
        requireDocumentLayout();
        requireHistogramFormatting();
        requireAlignmentAndOmissions();
    } catch (const std::exception& error) {
        std::cerr << "properties_export_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "properties_export_test passed\n";
    return 0;
}
