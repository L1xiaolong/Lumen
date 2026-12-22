#pragma once

#include "core/image_types.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QSize>
#include <QString>

namespace mvpview {

// Pluggable C-ABI-friendly metadata backend vtable. Allows swapping out the
// default lazy-loaded Exiv2 plugin (GPL-2.0+) for an alternative metadata
// implementation without relinking core IO or the main executable.
struct MetadataBackendVTable {
    bool (*isAvailable)() = nullptr;
    void (*version)(QString* out) = nullptr;
    void (*enrich)(const QString& path, ImageMetadata& metadata) = nullptr;
    void (*decodeJpegExifApp1)(QByteArrayView payload, int& orientation,
                               QByteArray& thumbnail) = nullptr;
    void (*copyForImageTransform)(const QString& sourcePath, QByteArray& encodedImage,
                                  const QSize& pixelSize, QString* outError) = nullptr;
};

// Metadata adapter boundary. Third-party metadata types deliberately stop here.
// Failures are reported on ImageMetadata and never turn a successful pixel decode into an error.
class MetadataReader final {
  public:
    static void setCustomBackend(const MetadataBackendVTable* backend);
    [[nodiscard]] static const MetadataBackendVTable* customBackend();

    [[nodiscard]] static bool isAvailable();
    [[nodiscard]] static QString version();
    static void enrich(const QString& path, ImageMetadata& metadata);
    // Decodes an in-memory JPEG EXIF APP1 payload (after the "Exif\0\0" header)
    // to extract orientation and embedded thumbnail bytes without linking Exiv2 into core IO.
    static void decodeJpegExifApp1(QByteArrayView payload, int& orientation, QByteArray& thumbnail);
};

} // namespace mvpview
