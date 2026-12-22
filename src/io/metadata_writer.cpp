#include "io/metadata_writer.h"

#include "io/metadata_exiv2_lock.h"
#include "io/qfile_exiv2_io.h"

#include <QCoreApplication>

#include <exiv2/exiv2.hpp>

#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace mvpview {
namespace {

Exiv2::Image::UniquePtr openSource(const QString& path) {
    return Exiv2::ImageFactory::open(std::make_unique<QFileExiv2Io>(path));
}

void updateDimensions(Exiv2::ExifData& exif, Exiv2::XmpData& xmp, const QSize& size) {
    Exiv2::ExifThumb(exif).erase();
    exif["Exif.Image.Orientation"] = static_cast<uint16_t>(1);
    exif["Exif.Image.ImageWidth"] = static_cast<uint32_t>(size.width());
    exif["Exif.Image.ImageLength"] = static_cast<uint32_t>(size.height());
    exif["Exif.Photo.PixelXDimension"] = static_cast<uint32_t>(size.width());
    exif["Exif.Photo.PixelYDimension"] = static_cast<uint32_t>(size.height());

    xmp["Xmp.tiff.Orientation"] = static_cast<int32_t>(1);
    xmp["Xmp.tiff.ImageWidth"] = static_cast<int32_t>(size.width());
    xmp["Xmp.tiff.ImageLength"] = static_cast<int32_t>(size.height());
    xmp["Xmp.exif.PixelXDimension"] = static_cast<int32_t>(size.width());
    xmp["Xmp.exif.PixelYDimension"] = static_cast<int32_t>(size.height());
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
