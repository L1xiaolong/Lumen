#pragma once

#include "core/image_types.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

namespace mvpview {

// Exiv2 adapter. Third-party metadata types deliberately stop at this boundary.
// Failures are reported on ImageMetadata and never turn a successful pixel decode into an error.
class MetadataReader final {
  public:
    [[nodiscard]] static bool isAvailable();
    [[nodiscard]] static QString version();
    static void enrich(const QString& path, ImageMetadata& metadata);
    // Decodes an in-memory JPEG EXIF APP1 payload (after the "Exif\0\0" header)
    // to extract orientation and embedded thumbnail bytes without linking Exiv2 into core IO.
    static void decodeJpegExifApp1(QByteArrayView payload, int& orientation, QByteArray& thumbnail);
};

} // namespace mvpview
