#include "io/codec_plugin_abi.h"
#include "io/metadata_exiv2_lock.h"
#include "io/metadata_reader.h"
#include "io/metadata_writer.h"

#if MVPVIEW_HAS_EXIV2
#include <exiv2/exiv2.hpp>
#endif

namespace mvpview {

void MetadataReader::decodeJpegExifApp1(QByteArrayView payload, int& orientation,
                                        QByteArray& thumbnail) {
#if MVPVIEW_HAS_EXIV2
    if (payload.isEmpty()) return;
    try {
        const std::scoped_lock lock(exiv2MetadataMutex());
        Exiv2::ExifData exif;
        Exiv2::ExifParser::decode(exif,
                                  reinterpret_cast<const Exiv2::byte*>(payload.data()),
                                  static_cast<size_t>(payload.size()));
        const auto orient = exif.findKey(Exiv2::ExifKey("Exif.Image.Orientation"));
        if (orient != exif.end() && orient->count() > 0) {
            orientation = static_cast<int>(orient->toInt64());
        }
        const auto thumb = Exiv2::ExifThumbC(exif).copy();
        if (thumb.size() > 0 && thumb.size() < 65536) {
            thumbnail = QByteArray(reinterpret_cast<const char*>(thumb.c_data()),
                                   static_cast<qsizetype>(thumb.size()));
        }
    } catch (const Exiv2::Error&) {
    }
#else
    Q_UNUSED(payload);
    Q_UNUSED(orientation);
    Q_UNUSED(thumbnail);
#endif
}

MVPVIEW_PLUGIN_EXPORT void lumen_exiv2_version(QString* out) {
    if (out) *out = MetadataReader::version();
}

MVPVIEW_PLUGIN_EXPORT void lumen_exiv2_enrich(const CodecHostApi* host,
                                              const QString& path,
                                              ImageMetadata& metadata) {
    setPluginHostApi(host);
    MetadataReader::enrich(path, metadata);
}

MVPVIEW_PLUGIN_EXPORT void lumen_exiv2_copy_transform(const QString& sourcePath,
                                                      QByteArray& encodedImage,
                                                      const QSize& pixelSize,
                                                      QString* out) {
    if (out) *out = MetadataWriter::copyForImageTransform(sourcePath, encodedImage, pixelSize);
}

MVPVIEW_PLUGIN_EXPORT void lumen_exiv2_decode_jpeg_app1(QByteArrayView payload,
                                                        int& orientation,
                                                        QByteArray& thumbnail) {
    MetadataReader::decodeJpegExifApp1(payload, orientation, thumbnail);
}

} // namespace mvpview
