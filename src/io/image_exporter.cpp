#include "io/image_exporter.h"

#include "core/platform_path.h"
#include "io/default_image_decoder.h"
#include "io/image_decoder.h"
#include "io/qt_image_decoder.h"
#include "io/raw_preset_store.h"
#include "io/sequence_image_codec.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSaveFile>
#include <QTemporaryFile>

#include <algorithm>
#include <exception>
#include <new>
#include <utility>

namespace mvpview {
namespace {

QString message(const char* source) {
    return QCoreApplication::translate("ImageExport", source);
}

QString readPixels(const ImageExportSource& source, const IImageDecoder& decoder, QImage& image,
                   std::optional<int> index = std::nullopt) {
    DecodeRequest request{source.path, DecodePurpose::Full, {}, source.raw, index};
    if (QtImageDecoder::supportedSuffixes().contains(QFileInfo(source.path).suffix().toLower())) {
        if (auto frame = readSequenceImage(request)) {
            image = std::move(frame->pixels);
            return image.isNull() ? (frame->error.isEmpty()
                ? message(QT_TRANSLATE_NOOP("ImageExport", "Could not decode the requested image frame."))
                : frame->error) : QString{};
        }
        // Export encoded pixels from the file in their source color space, with orientation applied.
        QImageReader reader(source.path);
        if (QtImageDecoder::isDisabledFormat(reader.format()))
            return message(QT_TRANSLATE_NOOP("ImageExport", "Could not decode the requested image frame."));
        reader.setAutoTransform(true);
        const QSize probed = reader.size();
        const int allocLimitMb = QImageReader::allocationLimit();
        const bool hugePng = QFileInfo(source.path).suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0 &&
            allocLimitMb > 0 && probed.isValid() &&
            qint64(probed.width()) * probed.height() * 8 > qint64(allocLimitMb) * 1024 * 1024;
        if (hugePng) {
            request.requireDisplayImage = true;
            const DecodeResult result = decoder.decode(request);
            if (result.frame) {
                if (const QImage* pixels = result.frame->qImage(); pixels && !pixels->isNull()) {
                    image = *pixels;
                    return {};
                }
            }
        }
        if (index && !QtImageDecoder::seekFrame(reader, *index, request))
            return message(QT_TRANSLATE_NOOP("ImageExport", "Could not decode the requested image frame."));
        image = reader.read();
        return image.isNull() ? reader.errorString() : QString{};
    }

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
    if (QtImageDecoder::isDisabledFormat(format.toLatin1()))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Could not export the image."));
    if (canWriteSequenceImage(format)) return writeSequenceImage(file, image, format);
    QImageWriter writer(&file, format.toLatin1());
    if (format == QStringLiteral("jpg")) writer.setQuality(95);
    return writer.write(image) ? QString{} : writer.errorString();
}

QString destinationExists() {
    return message(QT_TRANSLATE_NOOP("ImageExport", "The destination already exists. Choose another name or confirm replacement."));
}

QString publishOutput(QTemporaryFile& file, const QString& target, const QString& numberedBase,
                      const QString& format, const QString& sidecar, QString& savedPath) {
    const bool numbered = !numberedBase.isEmpty();
    const QDir directory(target);
    for (qsizetype number = 1; ; ++number) {
        const QString serial = number == 1 ? QString{} : QStringLiteral("-%1").arg(number);
        const auto destination = numbered
            ? directory.filePath(numberedBase + serial + QLatin1Char('.') + format) : target;
        const QFileInfo existing(destination);
        if (existing.exists() || existing.isSymLink()) {
            if (!numbered) return destinationExists();
            continue;
        }
        QString sidecarDestination;
        if (RawPresetStore::isHeaderlessImage(destination)) {
            sidecarDestination = RawPresetStore::sidecarPath(destination);
            const QFileInfo metadata(sidecarDestination);
            if (metadata.exists() || metadata.isSymLink()) {
                if (!numbered) return destinationExists();
                continue;
            }
            if (!sidecar.isEmpty() && !QFile::rename(sidecar, sidecarDestination)) {
                if (numbered && QFileInfo::exists(sidecarDestination)) continue;
                return message(QT_TRANSLATE_NOOP("ImageExport", "Could not save the RAW/YUV parameters."));
            }
        }
        if (file.rename(destination)) {
            file.setAutoRemove(false);
            savedPath = destination;
            return {};
        }
        if (!sidecar.isEmpty() && !QFile::rename(sidecarDestination, sidecar))
            return message(QT_TRANSLATE_NOOP("ImageExport", "Could not save the RAW/YUV parameters."));
        const QFileInfo conflict(destination);
        if (!conflict.exists() && !conflict.isSymLink()) return file.errorString();
        if (!numbered) return destinationExists();
    }
}

template<class Writer>
QString saveOutput(const QString& source, const QString& destination, const QString& format,
                   bool batch, bool overwrite, const std::optional<RawImageParameters>& raw,
                   Writer write, QString& savedPath) {
    if (!batch) {
        if (const auto error = imageExportDestinationError(source, destination, format); !error.isEmpty())
            return error;
    }
    if (overwrite && !batch) {
        const QFileInfo metadata(RawPresetStore::sidecarPath(destination));
        if (RawPresetStore::isHeaderlessImage(destination) &&
            (metadata.isSymLink() || (metadata.exists() && (!metadata.isFile() || !raw)))) {
            return message(QT_TRANSLATE_NOOP("ImageExport", "Choose another name to avoid replacing the destination's RAW/YUV parameters."));
        }
        QSaveFile file(destination);
        if (!file.open(QIODevice::WriteOnly)) return file.errorString();
        if (const auto error = write(file); !error.isEmpty()) return error;

        QSaveFile sidecar(metadata.filePath());
        if (raw) {
            const QByteArray data = RawPresetStore::sidecarData(*raw);
            if (!sidecar.open(QIODevice::WriteOnly) || sidecar.write(data) != data.size())
                return sidecar.errorString();
        }
        if (!file.commit()) return file.errorString();
        if (raw && !sidecar.commit()) return sidecar.errorString();
        savedPath = destination;
        return {};
    }

    const QDir directory(batch ? destination : QFileInfo(destination).absolutePath());
    QTemporaryFile file(directory.filePath(QStringLiteral(".lumen-export-XXXXXX")));
    if (!file.open()) return file.errorString();
    if (const auto error = write(file); !error.isEmpty()) return error;
    if (!file.flush()) return file.errorString();
    QString sidecar;
    if (raw) {
        QString error;
        if (!RawPresetStore::saveSidecar(file.fileName(), *raw, &error)) return error;
        sidecar = RawPresetStore::sidecarPath(file.fileName());
    }
    const QString base = batch ? QFileInfo(source).completeBaseName() + QStringLiteral("-export") : QString{};
    const auto error = publishOutput(file, destination, base, format, sidecar, savedPath);
    if (!sidecar.isEmpty()) QFile::remove(sidecar);
    return error;
}

bool copyRawBytes(QFile& input, QIODevice& output, QByteArray& buffer, qint64 count) {
    while (count > 0) {
        const qint64 read = input.read(buffer.data(), std::min<qint64>(count, buffer.size()));
        if (read <= 0 || output.write(buffer.constData(), read) != read) return false;
        count -= read;
    }
    return true;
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

QStringList imageExportFormats(const QStringList& paths) {
    auto formats = writableExportFormats();
    if (paths.isEmpty() || !RawPresetStore::isHeaderlessImage(paths.first())) return formats;
    const auto originalFormat = QFileInfo(paths.first()).suffix().toLower();
    if (std::all_of(paths.cbegin(), paths.cend(), [&originalFormat](const QString& path) {
            return QFileInfo(path).suffix().compare(originalFormat, Qt::CaseInsensitive) == 0;
        })) {
        formats.append(originalFormat);
    }
    return formats;
}

QStringList frameExportFormats(const QString& sourceFormat) {
    auto formats = writableExportFormats();
    if (QtImageDecoder::isDisabledFormat(sourceFormat.toLatin1())) return formats;
    bool canPreserveSequence = canWriteSequenceImage(sourceFormat);
#ifdef LUMEN_MULTIFRAME_DICOM
    canPreserveSequence = canPreserveSequence || isDicomFrameFormat(sourceFormat);
#endif
    if (sourceFormat == QStringLiteral("raw") || sourceFormat == QStringLiteral("yuv") ||
        canPreserveSequence ||
        QImageWriter::supportedImageFormats().contains(sourceFormat.toLatin1())) {
        formats.removeAll(sourceFormat);
        formats.prepend(sourceFormat);
    }
    return formats;
}

ImageExportResult splitImageFrames(const ImageExportSource& source, int count,
                                  const QString& destination, const QString& format,
                                  const std::function<void(qsizetype)>& progress,
                                  const std::atomic<bool>* cancel) {
    ImageExportResult result;
    const QDir directory(destination);
    const QFileInfo sourceInfo(source.path);
    const auto decoder = createDefaultImageDecoder();
    const bool preserveRaw = source.raw && format == sourceInfo.suffix().toLower() &&
        RawPresetStore::isHeaderlessImage(source.path);
    const qsizetype rawBytes = preserveRaw ? frameByteSize(*source.raw) : 0;
    QFile rawFile(source.path);
    if (preserveRaw && (count > availableFrameCount(sourceInfo.size(), *source.raw) ||
                        !rawFile.open(QIODevice::ReadOnly))) {
        result.errors.append(message(QT_TRANSLATE_NOOP("ImageExport", "Could not read the RAW/YUV frames.")));
        return result;
    }
    const QString sourceSuffix = sourceInfo.suffix().toLower();
    const bool useQtStreamReader = !preserveRaw &&
        !(format == QStringLiteral("jpg") && sourceSuffix == QStringLiteral("mpo")) &&
#ifdef LUMEN_MULTIFRAME_DICOM
        !isDicomFrameFormat(format) &&
#endif
        sourceSuffix != QStringLiteral("png") &&
        !sequenceImageSuffixes().contains(sourceSuffix) &&
        QtImageDecoder::supportedSuffixes().contains(sourceSuffix);

    std::optional<QImageReader> streamReader;
    bool streamReaderValid = false;
    if (useQtStreamReader) {
        streamReader.emplace(source.path);
        if (!QtImageDecoder::isDisabledFormat(streamReader->format())) {
            streamReader->setAutoTransform(true);
            streamReaderValid = true;
        } else {
            streamReader.reset();
        }
    }

    QByteArray buffer(preserveRaw ? std::min<qsizetype>(rawBytes, 1024 * 1024) : 0, Qt::Uninitialized);
    for (int index = 0; index < count; ++index) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            result.cancelled = true;
            break;
        }
        QString error;
        QString path;
        const auto number = QStringLiteral("%1").arg(index + 1, 4, 10, QLatin1Char('0'));
        QTemporaryFile file(directory.filePath(QStringLiteral(".lumen-frame-XXXXXX")));
        QString sidecar;
        try {
            if (!file.open()) error = file.errorString();
            else if (preserveRaw) {
                if (!rawFile.seek(source.raw->headerOffset + qint64(index) * rawBytes))
                    error = rawFile.errorString();
                if (error.isEmpty() && !copyRawBytes(rawFile, file, buffer, rawBytes))
                    error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not copy a complete RAW/YUV frame."));
                if (error.isEmpty()) {
                    RawImageParameters parameters = *source.raw;
                    parameters.frameIndex = 0;
                    parameters.headerOffset = 0;
                    sidecar = RawPresetStore::sidecarPath(file.fileName());
                    if (!RawPresetStore::saveSidecar(file.fileName(), parameters, &error) && error.isEmpty())
                        error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not save the RAW/YUV parameters."));
                }
            } else if (format == QStringLiteral("jpg") && sourceSuffix == QStringLiteral("mpo")) {
                error = copyMpoFrame(file, source.path, index);
            }
#ifdef LUMEN_MULTIFRAME_DICOM
            else if (isDicomFrameFormat(format)) {
                error = copyDicomFrame(file, source.path, index);
            }
#endif
            else if (streamReaderValid && streamReader) {
                // Single-pass O(N) streaming decode for GIF/ICO/multi-frame Qt formats
                // instead of reopening and seeking from frame 0 on every frame (O(N^2)).
                // Qt's sequential handlers (including GIF) advance automatically on read().
                QImage pixels = streamReader->read();
                if (pixels.isNull() && index > 0 && streamReader->jumpToImage(index)) {
                    pixels = streamReader->read();
                }
                if (pixels.isNull()) {
                    error = streamReader->errorString().isEmpty()
                        ? message(QT_TRANSLATE_NOOP("ImageExport", "Could not decode the requested image frame."))
                        : streamReader->errorString();
                }
                if (error.isEmpty() && (format == QStringLiteral("jpg") || format == QStringLiteral("gif") ||
                                        format == QStringLiteral("webp")))
                    pixels = preparePixels(std::move(pixels), format == QStringLiteral("jpg"));
                if (error.isEmpty()) error = writePixels(file, pixels, format);
            } else {
                QImage pixels;
                error = readPixels(source, *decoder, pixels, index);
                if (error.isEmpty() && (format == QStringLiteral("jpg") || format == QStringLiteral("gif") ||
                                        format == QStringLiteral("webp")))
                    pixels = preparePixels(std::move(pixels), format == QStringLiteral("jpg"));
                if (error.isEmpty()) error = writePixels(file, pixels, format);
            }
            if (error.isEmpty() && !file.flush()) error = file.errorString();
            if (error.isEmpty()) {
                error = publishOutput(file, destination, sourceInfo.completeBaseName() + QLatin1Char('-') + number,
                                      format, sidecar, path);
            }
        } catch (const std::exception&) {
            error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not export the image."));
        }
        if (!sidecar.isEmpty()) QFile::remove(sidecar);
        if (error.isEmpty()) result.savedPaths.append(path);
        else result.errors.append(QStringLiteral("%1: %2").arg(number, error));
        if (progress) progress(index + 1);
    }
    return result;
}

QString imageExportDestinationError(const QString& source, const QString& destination,
                                    const QString& format) {
    if (destination.isEmpty())
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a local file to save to."));
    const QFileInfo target(destination);
    const QString extension = target.suffix().toLower();
    if (extension != format && !(format == QStringLiteral("jpg") && extension == QStringLiteral("jpeg")))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Use the .%1 extension for the selected format.")).arg(format);
    if (PlatformPath::samePath(target.absoluteFilePath(), source))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a different name to keep the original image."));
    if (target.isSymLink() || (target.exists() && !target.isFile()))
        return message(QT_TRANSLATE_NOOP("ImageExport", "Choose a regular file as the destination."));
    return {};
}

ImageExportResult exportImages(const QVector<ImageExportSource>& sources, const QString& destination,
                               const QString& format, bool batch, bool overwrite,
                               const std::function<void(qsizetype)>& progress,
                               const std::atomic<bool>* cancel) {
    ImageExportResult result;
    const auto decoder = createDefaultImageDecoder();
    for (const auto& source : sources) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            result.cancelled = true;
            break;
        }
        QString error;
        QString savedPath;
        try {
            if (format == QStringLiteral("raw") || format == QStringLiteral("yuv")) {
                const QFileInfo inputInfo(source.path);
                if (inputInfo.suffix().compare(format, Qt::CaseInsensitive) != 0) {
                    error = message(QT_TRANSLATE_NOOP("ImageExport", "This export format is unavailable."));
                } else {
                    const auto raw = source.raw ? source.raw : RawPresetStore::resolveForFile(inputInfo);
                    error = saveOutput(source.path, destination, format, batch, overwrite, raw,
                        [&source](QIODevice& output) -> QString {
                            QFile input(source.path);
                            if (!input.open(QIODevice::ReadOnly)) return input.errorString();
                            QByteArray buffer(1024 * 1024, Qt::Uninitialized);
                            if (copyRawBytes(input, output, buffer, input.size()) && input.atEnd()) return {};
                            return message(QT_TRANSLATE_NOOP("ImageExport", "Could not copy the complete RAW/YUV file."));
                        }, savedPath);
                }
            } else {
                QImage image;
                error = readPixels(source, *decoder, image);
                if (error.isEmpty()) {
                    image = preparePixels(std::move(image), format == QStringLiteral("jpg"));
                    if (image.isNull())
                        error = message(QT_TRANSLATE_NOOP("ImageExport", "Could not prepare pixels for export."));
                    else
                        error = saveOutput(source.path, destination, format, batch, overwrite, {},
                            [&image, &format](QIODevice& output) { return writePixels(output, image, format); },
                            savedPath);
                }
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
