#include "io/codec_plugin_abi.h"
#include "io/jxl_exr_decoder.h"
#include "io/jxl_native_metadata.h"

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_jxl_exr_decode(const CodecHostApi* host,
                                                const DecodeRequest& request,
                                                DecodeResult* out) {
    setPluginHostApi(host);
    if (!out) return;
    JxlExrDecoder decoder;
    *out = decoder.decode(request);
}

MVPVIEW_PLUGIN_EXPORT void lumen_jxl_exr_analyze_exr(const CodecHostApi* host,
                                                     const QString& path,
                                                     const std::function<bool()>& cancelled,
                                                     ExrHistogram* out) {
    setPluginHostApi(host);
    if (!out) return;
    *out = JxlExrDecoder::analyzeExr(path, cancelled);
}

MVPVIEW_PLUGIN_EXPORT bool lumen_jxl_read_native_metadata(const QString& path,
                                                          ImageMetadata& metadata) {
    return readJxlNativeMetadata(path, metadata);
}

} // namespace mvpview
