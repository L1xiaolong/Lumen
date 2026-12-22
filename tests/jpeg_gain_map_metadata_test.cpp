#include "io/metadata_reader.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QtEndian>

#include <algorithm>
#include <stdexcept>

namespace {

const QByteArray isoSignature("urn:iso:std:iso:ts:21496:-1\0",
                              sizeof("urn:iso:std:iso:ts:21496:-1"));

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename T>
void appendWord(QByteArray& bytes, T value, bool littleEndian = false) {
    const auto offset = bytes.size();
    bytes.resize(offset + qsizetype(sizeof(T)));
    if (littleEndian) qToLittleEndian(value, bytes.data() + offset);
    else qToBigEndian(value, bytes.data() + offset);
}

QByteArray app2(const QByteArray& data) {
    QByteArray segment = QByteArray::fromHex("ffe2");
    appendWord(segment, quint16(data.size() + 2));
    return segment + data;
}

QByteArray jpeg(QSize size, QImage::Format format) {
    QImage image(size, format);
    image.fill(0x77777777);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    require(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "JPEG"), "create JPEG fixture");
    return bytes;
}

QByteArray gainMapJpeg(bool rgb, bool badDenominator, bool badIndex) {
    const bool littleEndian = rgb;
    QByteArray metadata(4, '\0');
    metadata.append(rgb ? '\x88' : '\x40');
    if (rgb) appendWord(metadata, quint32(badDenominator ? 0 : 2));
    const auto fraction = [&](qint32 numerator) {
        appendWord(metadata, numerator);
        if (!rgb) appendWord(metadata, quint32(2));
    };
    fraction(0);
    fraction(6);
    for (int channel = 0; channel < (rgb ? 3 : 1); ++channel) {
        fraction(-1 - channel);
        fraction(4 + channel);
        fraction(2);
        fraction(0);
        fraction(1);
    }
    const QByteArray map = jpeg({8, 10}, rgb ? QImage::Format_RGB32 : QImage::Format_Grayscale8);
    const QByteArray auxiliary = map.first(2) + app2(isoSignature + metadata) + map.sliced(2);

    const auto base = jpeg({16, 20}, QImage::Format_RGB32);
    const auto primaryStart = base.first(2) + app2(isoSignature + QByteArray(4, '\0'));
    constexpr quint32 entriesOffset = 8 + 2 + 3 * 12 + 4;
    const auto tiffOffset = quint32(primaryStart.size() + 8);
    const auto primarySize = tiffOffset + entriesOffset + 32 + quint32(base.size() - 2);
    QByteArray index(littleEndian ? "II" : "MM");
    const auto shortWord = [&](quint16 value) { appendWord(index, value, littleEndian); };
    const auto longWord = [&](quint32 value) { appendWord(index, value, littleEndian); };
    shortWord(42);
    longWord(8);
    shortWord(3);
    shortWord(0xb000); shortWord(7); longWord(4); index.append("0100");
    shortWord(0xb001); shortWord(4); longWord(1); longWord(2);
    shortWord(0xb002); shortWord(7); longWord(32); longWord(entriesOffset);
    longWord(0);
    longWord(0x030000); longWord(primarySize + (rgb ? 20u : 0u)); longWord(0); longWord(0);
    longWord(0); longWord(quint32(auxiliary.size()));
    longWord(badIndex ? 0xffffffffu : primarySize - tiffOffset); longWord(0);
    return primaryStart + app2(QByteArray("MPF\0", 4) + index) + base.sliced(2) + auxiliary;
}

mvpview::ImageMetadata readMetadata(const QString& path) {
    const QFileInfo file(path);
    mvpview::ImageMetadata metadata;
    metadata.path = file.absoluteFilePath();
    metadata.fileSize = file.size();
    metadata.modifiedAt = file.lastModified();
    mvpview::MetadataReader::enrich(path, metadata);
    return metadata;
}

auto gainGroup(const mvpview::ImageMetadata& metadata) {
    return std::ranges::find(metadata.embeddedProperties, QStringLiteral("iso-gain-map"),
                             &mvpview::ImageMetadata::PropertyGroup::id);
}

QString value(const mvpview::ImageMetadata& metadata, const QString& name) {
    const auto group = gainGroup(metadata);
    require(group != metadata.embeddedProperties.end(), "ISO gain map must be detected");
    const auto item = std::ranges::find(group->properties, name, &mvpview::ImageMetadata::Property::name);
    require(item != group->properties.end(), "expected ISO gain map field");
    return item->value;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir directory;
        require(directory.isValid(), "create fixture directory");
        const auto fixture = [&](const QString& name, const QByteArray& contents) {
            QFile file(directory.filePath(name));
            require(file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size(),
                    "write JPEG fixture");
            file.close();
            return readMetadata(file.fileName());
        };
        const auto normal = fixture(QStringLiteral("ordinary.jpg"), jpeg({5, 4}, QImage::Format_RGB32));
        require(gainGroup(normal) == normal.embeddedProperties.end() && normal.metadataWarning.isEmpty(),
                "ordinary JPEG is detected without a gain map or warning");
        const auto gray = fixture(QStringLiteral("gray.jpg"), gainMapJpeg(false, false, false));
        require(value(gray, QStringLiteral("Gain map dimensions")) == QStringLiteral("8 × 10 px") &&
                value(gray, QStringLiteral("Gain map JPEG components")) == QStringLiteral("1") &&
                value(gray, QStringLiteral("Gain map minimum (log₂)")) == QStringLiteral("-0.5 (-1/2)"),
                "read the grayscale auxiliary JPEG and signed ISO rationals");
        const auto rgb = fixture(QStringLiteral("rgb.jpg"), gainMapJpeg(true, false, false));
        require(value(rgb, QStringLiteral("Gain map metadata channels")) == QStringLiteral("3 (RGB)") &&
                value(rgb, QStringLiteral("Gain map maximum (log₂)")) == QStringLiteral("2 (4/2) · 2.5 (5/2) · 3 (6/2)"),
                "follow the little-endian MPF offset despite a stale primary length and read all three channels");
        const auto badFraction = fixture(QStringLiteral("bad-fraction.jpg"), gainMapJpeg(true, true, false));
        const auto badIndex = fixture(QStringLiteral("bad-index.jpg"), gainMapJpeg(false, false, true));
        for (const auto* malformed : {&badFraction, &badIndex})
            require(gainGroup(*malformed) == malformed->embeddedProperties.end() &&
                    malformed->metadataWarning.contains(QStringLiteral("ISO 21496-1")),
                    "report malformed ISO data without displaying an incorrect gain map");

        if (argc > 1) {
            const auto sample = readMetadata(QString::fromLocal8Bit(argv[1]));
            require(value(sample, QStringLiteral("Gain map dimensions")) == QStringLiteral("1536 × 2040 px") &&
                    value(sample, QStringLiteral("Gain map file offset")) == QStringLiteral("3121164 B") &&
                    value(sample, QStringLiteral("Alternate HDR headroom (log₂)")) ==
                        QStringLiteral("2.97852 (2978520/1000000)"),
                    "read dimensions, MPF offset and ISO headroom from 111.jpg");
        }
    } catch (const std::exception& error) {
        qCritical("%s", error.what());
        return 1;
    }
    return 0;
}
