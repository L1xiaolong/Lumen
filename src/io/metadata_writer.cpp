#include "io/metadata_writer.h"

#include "io/metadata_exiv2_lock.h"
#include "io/qfile_exiv2_io.h"

#include <QCoreApplication>

#include <exiv2/exiv2.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>

namespace mvpview {
namespace {

Exiv2::Image::UniquePtr openSource(const QString& path) {
    return Exiv2::ImageFactory::open(std::make_unique<QFileExiv2Io>(path));
}

template <typename T>
void updateExifIfPresent(Exiv2::ExifData& exif, const char* key, T value) {
    if (exif.findKey(Exiv2::ExifKey(key)) != exif.end()) {
        exif[key] = value;
    }
}

template <typename T>
void updateXmpIfPresent(Exiv2::XmpData& xmp, const char* key, T value) {
    if (xmp.findKey(Exiv2::XmpKey(key)) != xmp.end()) {
        xmp[key] = value;
    }
}

std::optional<qint64> xmpIntValue(const Exiv2::XmpData& xmp, const char* key) {
    const auto it = xmp.findKey(Exiv2::XmpKey(key));
    if (it == xmp.end()) return std::nullopt;
    bool ok = false;
    const qint64 value = QString::fromStdString(it->toString()).trimmed().toLongLong(&ok);
    return ok ? std::optional<qint64>(value) : std::nullopt;
}

void updateGpanoDimensions(Exiv2::XmpData& xmp, const QSize& size) {
    bool hasGpano = false;
    for (const auto& datum : xmp) {
        if (datum.key().starts_with("Xmp.GPano.")) {
            hasGpano = true;
            break;
        }
    }
    if (!hasGpano) return;

    const auto fullW = xmpIntValue(xmp, "Xmp.GPano.FullPanoWidthPixels");
    const auto fullH = xmpIntValue(xmp, "Xmp.GPano.FullPanoHeightPixels");
    const auto cropW = xmpIntValue(xmp, "Xmp.GPano.CroppedAreaImageWidthPixels");
    const auto cropH = xmpIntValue(xmp, "Xmp.GPano.CroppedAreaImageHeightPixels");
    const auto left = xmpIntValue(xmp, "Xmp.GPano.CroppedAreaLeftPixels").value_or(0);
    const auto top = xmpIntValue(xmp, "Xmp.GPano.CroppedAreaTopPixels").value_or(0);
    const bool validEquirectangularSize = !size.isEmpty() &&
        std::abs(qint64(size.width()) - 2 * qint64(size.height())) <= std::max(1, size.width() / 100);
    const bool fullFramePano = fullW && fullH && cropW && cropH &&
        *fullW > 0 && *fullH > 0 && *fullW == *cropW && *fullH == *cropH && left == 0 && top == 0;

    if (validEquirectangularSize && fullFramePano) {
        xmp["Xmp.GPano.FullPanoWidthPixels"] = static_cast<int32_t>(size.width());
        xmp["Xmp.GPano.FullPanoHeightPixels"] = static_cast<int32_t>(size.height());
        xmp["Xmp.GPano.CroppedAreaImageWidthPixels"] = static_cast<int32_t>(size.width());
        xmp["Xmp.GPano.CroppedAreaImageHeightPixels"] = static_cast<int32_t>(size.height());
        return;
    }

    // Stale panorama projection metadata after rotation, crop, or non-2:1 resize must be cleared.
    for (auto it = xmp.begin(); it != xmp.end();) {
        if (it->key().starts_with("Xmp.GPano.")) {
            it = xmp.erase(it);
        } else {
            ++it;
        }
    }
}

void updateDimensions(Exiv2::ExifData& exif, Exiv2::XmpData& xmp, const QSize& size) {
    if (!exif.empty()) {
        Exiv2::ExifThumb(exif).erase();
        updateExifIfPresent(exif, "Exif.Image.Orientation", static_cast<uint16_t>(1));
        updateExifIfPresent(exif, "Exif.Image.ImageWidth", static_cast<uint32_t>(size.width()));
        updateExifIfPresent(exif, "Exif.Image.ImageLength", static_cast<uint32_t>(size.height()));
        updateExifIfPresent(exif, "Exif.Photo.PixelXDimension", static_cast<uint32_t>(size.width()));
        updateExifIfPresent(exif, "Exif.Photo.PixelYDimension", static_cast<uint32_t>(size.height()));
    }
    if (!xmp.empty()) {
        updateXmpIfPresent(xmp, "Xmp.tiff.Orientation", static_cast<int32_t>(1));
        updateXmpIfPresent(xmp, "Xmp.tiff.ImageWidth", static_cast<int32_t>(size.width()));
        updateXmpIfPresent(xmp, "Xmp.tiff.ImageLength", static_cast<int32_t>(size.height()));
        updateXmpIfPresent(xmp, "Xmp.exif.PixelXDimension", static_cast<int32_t>(size.width()));
        updateXmpIfPresent(xmp, "Xmp.exif.PixelYDimension", static_cast<int32_t>(size.height()));
        updateGpanoDimensions(xmp, size);
    }
}

} // namespace

QString MetadataWriter::copyForImageTransform(const QString& sourcePath,
                                              QByteArray& encodedImage,
                                              const QSize& pixelSize) {
    const std::scoped_lock lock(exiv2MetadataMutex());
    try {
        Exiv2::Image::UniquePtr source = openSource(sourcePath);
        if (!source) {
            return QCoreApplication::translate("FileOperations", "Exiv2 could not open the source metadata.");
        }
        source->readMetadata();
        Exiv2::ExifData exif = source->exifData();
        Exiv2::IptcData iptc = source->iptcData();
        Exiv2::XmpData xmp = source->xmpData();
        const std::string comment = source->comment();
        if (exif.empty() && iptc.empty() && xmp.empty() && comment.empty()) {
            return {};
        }

        updateDimensions(exif, xmp, pixelSize);
        auto output = Exiv2::ImageFactory::open(
            reinterpret_cast<const Exiv2::byte*>(encodedImage.constData()),
            static_cast<std::size_t>(encodedImage.size()));
        if (!output) {
            return QCoreApplication::translate("FileOperations", "Exiv2 could not open the transformed image.");
        }
        output->readMetadata();
        output->setExifData(exif);
        output->setIptcData(iptc);
        output->setXmpData(xmp);
        output->setComment(comment);
        output->writeMetadata();

        Exiv2::BasicIo& io = output->io();
        const std::size_t outputSize = io.size();
        if (outputSize > static_cast<std::size_t>(std::numeric_limits<qsizetype>::max())) {
            return QCoreApplication::translate("FileOperations", "The transformed image is too large to save.");
        }
        const Exiv2::byte* outputBytes = io.mmap();
        if (!outputBytes && outputSize != 0) {
            return QCoreApplication::translate("FileOperations", "Exiv2 could not return the transformed image data.");
        }
        encodedImage = QByteArray(reinterpret_cast<const char*>(outputBytes),
                                  static_cast<qsizetype>(outputSize));
        io.munmap();
        return {};
    } catch (const Exiv2::Error& error) {
        return QCoreApplication::translate("FileOperations", "Could not preserve image metadata: %1")
            .arg(QString::fromUtf8(error.what()));
    } catch (const std::exception& error) {
        return QCoreApplication::translate("FileOperations", "Could not preserve image metadata: %1")
            .arg(QString::fromUtf8(error.what()));
    } catch (...) {
        return QCoreApplication::translate("FileOperations", "Could not preserve image metadata.");
    }
}

} // namespace mvpview
