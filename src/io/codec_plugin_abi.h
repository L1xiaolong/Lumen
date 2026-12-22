#pragma once

#include "core/display_color_space.h"
#include "core/image_types.h"
#include "io/image_decoder.h"
#include "io/jxl_exr_decoder.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QImage>
#include <QSize>
#include <QString>

#include <functional>

#if defined(_WIN32)
#define MVPVIEW_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#define MVPVIEW_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace mvpview {

struct CodecHostApi {
    bool (*autoOrientationEnabled)() = nullptr;
    bool (*preserveHighBitDepth)() = nullptr;
    bool (*colorManagementEnabled)() = nullptr;
    DisplayColorSpace (*displayColorSpace)() = nullptr;
    void (*normalizeToDisplay)(QImage& image, ImageMetadata& metadata) = nullptr;
    bool (*readJxlNativeMetadata)(const QString& path, ImageMetadata& metadata) = nullptr;
};

// Shared across translation units inside a codec plugin.
void setPluginHostApi(const CodecHostApi* api);
const CodecHostApi* pluginHostApi();

// Entrypoint function pointer types exported by the 4 lazy codec plugins.
// All C-linkage entrypoints return void or bool (using out-parameters for C++
// objects) to avoid -Wreturn-type-c-linkage warnings across compilers.
using LibRawDecodeFn = void (*)(const CodecHostApi* host, const DecodeRequest& request,
                                DecodeResult* out);

using JxlExrDecodeFn = void (*)(const CodecHostApi* host, const DecodeRequest& request,
                                DecodeResult* out);
using JxlExrAnalyzeExrFn = void (*)(const CodecHostApi* host, const QString& path,
                                    const std::function<bool()>& cancelled, ExrHistogram* out);
using JxlReadNativeMetadataFn = bool (*)(const QString& path, ImageMetadata& metadata);

using Exiv2VersionFn = void (*)(QString* out);
using Exiv2EnrichFn = void (*)(const CodecHostApi* host, const QString& path,
                               ImageMetadata& metadata);
using Exiv2CopyTransformFn = void (*)(const QString& sourcePath, QByteArray& encodedImage,
                                      const QSize& pixelSize, QString* out);
using Exiv2DecodeApp1Fn = void (*)(QByteArrayView payload, int& orientation, QByteArray& thumbnail);

using Lcms2VersionFn = void (*)(QString* out);
using Lcms2NormalizeFn = void (*)(QImage& image, ImageMetadata& metadata, DisplayColorSpace target,
                                  bool enabled);

} // namespace mvpview
