#include "io/image_exporter.h"

#include "io/default_image_decoder.h"
#include "io/image_decoder.h"
#include "io/qt_image_decoder.h"
#include "io/raw_preset_store.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSaveFile>
#include <QTemporaryFile>

#include <exception>
#include <new>
#include <utility>

namespace mvpview {
namespace {

QString message(const char* source) {
    return QCoreApplication::translate("ImageExport", source);
}

QString readPixels(const ImageExportSource& source, const IImageDecoder& decoder, QImage& image) {
    if (QtImageDecoder::supportedSuffixes().contains(QFileInfo(source.path).suffix().toLower())) {
        // Export encoded pixels from the file in their source color space, with orientation applied.
        QImageReader reader(source.path);
        reader.setAutoTransform(true);
        image = reader.read();
        return image.isNull() ? reader.errorString() : QString{};
    }

    DecodeRequest request{source.path, DecodePurpose::Full, {}, source.raw};
    if (!request.rawParameters && RawPresetStore::isHeaderlessImage(source.path))
        request.rawParameters = RawPresetStore::resolveForFile(QFileInfo(source.path));
    request.requireDisplayImage = true;
    const DecodeResult result = decoder.decode(request);
    if (result.rawParametersRequired)
        return QCoreApplication::translate("FileOperations", "Configure the RAW/YUV dimensions and pixel format first.");
    if (!result.frame) return result.error;
    if (const QImage* pixels = result.frame->qImage(); pixels &&
        pixels->size() == result.frame->descriptor.size) {
        image = *pixels;
    }
    if (image.isNull()) return message(QT_TRANSLATE_NOOP("ImageExport", "Full-resolution pixels are unavailable."));
    return {};
}

QImage preparePixels(QImage image, bool jpeg) {
    const QColorSpace srgb(QColorSpace::SRgb);
    const bool alpha = image.hasAlphaChannel();
    const bool highDepth = !jpeg && (image.depth() > 32 || image.format() == QImage::Format_Grayscale16);
    const auto pixelFormat = highDepth ? (alpha ? QImage::Format_RGBA64 : QImage::Format_RGBX64)
                                      : (alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (image.colorSpace().isValid() && image.colorSpace() != srgb) {
        image = std::move(image).convertedToColorSpace(srgb, pixelFormat);
    } else {
        image = std::move(image).convertToFormat(pixelFormat);
    }
    if (image.isNull()) return {};
    image.setColorSpace(srgb);
    if (!jpeg || !alpha) return image;

    QImage flattened(image.size(), QImage::Format_RGB32);
    if (flattened.isNull()) return {};
    flattened.setColorSpace(srgb);
    flattened.setDotsPerMeterX(image.dotsPerMeterX());
    flattened.setDotsPerMeterY(image.dotsPerMeterY());
    flattened.fill(Qt::white);
    QPainter painter(&flattened);
    painter.drawImage(flattened.rect(), image);
    painter.end();
    return flattened;
}

QString writePixels(QIODevice& file, const QImage& image, const QString& format) {
    QImageWriter writer(&file, format.toLatin1());
    if (format == QStringLiteral("jpg")) writer.setQuality(95);
    return writer.write(image) ? QString{} : writer.errorString();
}

QString savePixels(const QImage& image, const QString& source, const QString& destination,
                   const QString& format, bool batch, bool overwrite, QString& savedPath) {
    if (!batch) {
        const QString error = imageExportDestinationError(source, destination, format);
        if (!error.isEmpty()) return error;
    }
    if (overwrite && !batch) {
        QSaveFile file(destination);
        if (!file.open(QIODevice::WriteOnly)) return file.errorString();
        const QString error = writePixels(file, image, format);
        if (!error.isEmpty()) return error;
        if (!file.commit()) return file.errorString();
        savedPath = destination;
        return {};
    }

    // Publish the complete encoded file without replacing any entry that appeared meanwhile.
    const QDir directory(batch ? destination : QFileInfo(destination).absolutePath());
    QTemporaryFile file(directory.filePath(QStringLiteral(".lumen-export-XXXXXX")));
    if (!file.open()) return file.errorString();
    const QString error = writePixels(file, image, format);
    if (!error.isEmpty()) return error;
    if (!file.flush()) return file.errorString();

    const QString base = QFileInfo(source).completeBaseName() + QStringLiteral("-export");
    for (qsizetype number = 1; ; ++number) {
        QString candidate = destination;
        if (batch) {
            const QString serial = number == 1 ? QString{} : QStringLiteral("-%1").arg(number);
            candidate = directory.filePath(base + serial + QLatin1Char('.') + format);
        }
        if (file.rename(candidate)) {
            file.setAutoRemove(false);
            savedPath = candidate;
            return {};
        }
        const QFileInfo info(candidate);
        if (!info.exists() && !info.isSymLink()) return file.errorString();
        if (!batch) return message(QT_TRANSLATE_NOOP("ImageExport", "The destination already exists. Choose another name or confirm replacement."));
    }
}

} // namespace

QStringList writableExportFormats() {
    static const QStringList formats = [] {
        const auto supported = QImageWriter::supportedImageFormats();
        QStringList result;
        if (supported.contains("png")) result.append(QStringLiteral("png"));
        if (supported.contains("jpg")) result.append(QStringLiteral("jpg"));
        return result;
    }();
    return formats;
}

QString imageExportDestinationError(const QString& source, const QString& destination,
                                    const QString& format) {
    if (destination.isEmpty())
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a local file to save to."));
    const QFileInfo target(destination);
    const QString extension = target.suffix().toLower();
    if (extension != format && !(format == QStringLiteral("jpg") && extension == QStringLiteral("jpeg")))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Use the .%1 extension for the selected format.")).arg(format);
    if (target == QFileInfo(source))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a different name to keep the original image."));
    if (target.isSymLink() || (target.exists() && !target.isFile()))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a regular file as the destination."));
    return {};
}

ImageExportResult exportImages(const QVector<ImageExportSource>& sources, const QString& destination,
                               const QString& format, bool batch, bool overwrite,
                               const std::function<void(qsizetype)>& progress) {
    ImageExportResult result;
    const auto decoder = createDefaultImageDecoder();
    for (const auto& source : sources) {
        QString error;
        QString savedPath;
        try {
            QImage image;
            error = readPixels(source, *decoder, image);
            if (error.isEmpty()) {
                image = preparePixels(std::move(image), format == QStringLiteral("jpg"));
                if (image.isNull())
                    error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not prepare pixels for export."));
                else
                    error = savePixels(image, source.path, destination, format, batch, overwrite, savedPath);
            }
        } catch (const std::bad_alloc&) {
            error = QCoreApplication::translate("FileOperations", "Not enough memory to process the image. Close other images and try again.");
        } catch (const std::exception&) {
            error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not export the image."));
        }
        if (error.isEmpty()) result.savedPaths.append(savedPath);
        else result.errors.append(QStringLiteral("%1: %2").arg(QFileInfo(source.path).fileName(), error));
        if (progress) progress(result.savedPaths.size() + result.errors.size());
    }
    return result;
}

} // namespace mvpview
