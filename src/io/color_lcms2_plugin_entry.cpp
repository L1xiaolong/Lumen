#include "io/codec_plugin_abi.h"
#include "io/encoded_color_management.h"

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_lcms2_version(QString* out) {
    if (out) *out = EncodedColorManagement::version();
}

MVPVIEW_PLUGIN_EXPORT void lumen_lcms2_normalize(QImage& image,
                                                 ImageMetadata& metadata,
                                                 DisplayColorSpace target,
                                                 bool enabled) {
    EncodedColorManagement::setEnabled(enabled);
    EncodedColorManagement::normalizeToDisplay(image, metadata, target);
}

} // namespace mvpview
