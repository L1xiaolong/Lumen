#include "io/camera_raw_decoder.h"
#include "io/codec_plugin_abi.h"

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_libraw_decode(const CodecHostApi* host,
                                               const DecodeRequest& request,
                                               DecodeResult* out) {
    setPluginHostApi(host);
    if (!out) return;
    CameraRawDecoder decoder;
    *out = decoder.decode(request);
}

} // namespace mvpview
