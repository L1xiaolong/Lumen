#include "io/camera_raw_decoder.h"
#include "io/codec_plugin_abi.h"

#include <exception>

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_libraw_decode(const CodecHostApi* host,
                                               const DecodeRequest& request,
                                               DecodeResult* out) {
    setPluginHostApi(host);
    if (!out) return;
    try {
        CameraRawDecoder decoder;
        *out = decoder.decode(request);
    } catch (const std::exception& error) {
        *out = {{}, QString::fromUtf8(error.what())};
    } catch (...) {
        *out = {{}, QStringLiteral("Unexpected error in Camera RAW decoder plugin")};
    }
}

} // namespace mvpview
