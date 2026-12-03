#pragma once

#include "io/image_decoder.h"

class QIODevice;

namespace mvpview {

struct SequenceImage {
    QImage pixels;
    int count = 1;
    QString format;
    QString error;
};

[[nodiscard]] QStringList sequenceImageSuffixes();
// An empty optional leaves the image to the installed Qt reader.
[[nodiscard]] std::optional<SequenceImage> readSequenceImage(const DecodeRequest& request);
[[nodiscard]] bool canWriteSequenceImage(const QString& format);
[[nodiscard]] QString writeSequenceImage(QIODevice& file, const QImage& image, const QString& format);
[[nodiscard]] QString copyMpoFrame(QIODevice& file, const QString& path, int index);

#ifdef LUMEN_MULTIFRAME_HEIF
[[nodiscard]] SequenceImage readHeifFrame(const DecodeRequest& request, const QString& format);
[[nodiscard]] bool canWriteHeifFrame(const QString& format);
[[nodiscard]] bool writeHeifFrame(QIODevice& file, const QImage& image, const QString& format);
#endif
#ifdef LUMEN_MULTIFRAME_DICOM
[[nodiscard]] SequenceImage readDicomFrame(const DecodeRequest& request, const QString& format);
[[nodiscard]] bool isDicomFrameFormat(const QString& format);
[[nodiscard]] QString copyDicomFrame(QIODevice& output, const QString& source, int index);
#endif

} // namespace mvpview
