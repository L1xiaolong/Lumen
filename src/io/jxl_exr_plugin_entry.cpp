#include "io/codec_plugin_abi.h"
#include "io/jxl_exr_decoder.h"
#include "io/jxl_native_metadata.h"

#include <exception>

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_jxl_exr_decode(const CodecHostApi* host,
                                                const DecodeRequest& request,
                                                DecodeResult* out) {
    setPluginHostApi(host);
    if (!out) return;
    try {
        JxlExrDecoder decoder;
        *out = decoder.decode(request);
    } catch (const std::exception& error) {
        *out = {{}, QString::fromUtf8(error.what())};
    } catch (...) {
        *out = {{}, QStringLiteral("Unexpected error in JXL/EXR decoder plugin")};
    }
}

MVPVIEW_PLUGIN_EXPORT void lumen_jxl_exr_analyze_exr(const CodecHostApi* host,
                                                     const QString& path,
                                                     const std::function<bool()>& cancelled,
                                                     ExrHistogram* out) {
    setPluginHostApi(host);
    if (!out) return;
    try {
        *out = JxlExrDecoder::analyzeExr(path, cancelled);
    } catch (...) {
        *out = {};
    }
}

MVPVIEW_PLUGIN_EXPORT bool lumen_jxl_read_native_metadata(const QString& path,
                                                          ImageMetadata& metadata) {
    try {
        return readJxlNativeMetadata(path, metadata);
    } catch (...) {
        return false;
    }
}

} // namespace mvpview
