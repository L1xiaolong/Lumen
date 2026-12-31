#include "io/codec_plugin_abi.h"
#include "io/encoded_color_management.h"

namespace mvpview {

MVPVIEW_PLUGIN_EXPORT void lumen_lcms2_version(QString* out) {
    if (!out) return;
    try {
        *out = EncodedColorManagement::version();
    } catch (...) {
        out->clear();
    }
}

MVPVIEW_PLUGIN_EXPORT void lumen_lcms2_normalize(QImage& image,
                                                 ImageMetadata& metadata,
                                                 DisplayColorSpace target,
                                                 bool enabled) {
    try {
        EncodedColorManagement::setEnabled(enabled);
        EncodedColorManagement::normalizeToDisplay(image, metadata, target);
    } catch (...) {
    }
}

} // namespace mvpview
