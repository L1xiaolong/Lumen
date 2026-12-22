#include "io/codec_plugin_abi.h"

#include "io/encoded_color_management.h"
#include "io/jxl_native_metadata.h"
#include "io/qt_image_decoder.h"

#include <atomic>

namespace mvpview {
namespace {
std::atomic<const CodecHostApi*> gHostApi{nullptr};
} // namespace

void setPluginHostApi(const CodecHostApi* api) {
    gHostApi.store(api, std::memory_order_release);
    if (api && api->displayColorSpace) {
        setCurrentDisplayColorSpace(api->displayColorSpace());
    }
}

const CodecHostApi* pluginHostApi() {
    return gHostApi.load(std::memory_order_acquire);
}

#ifdef MVPVIEW_PLUGIN_NEEDS_QT_BRIDGE
bool QtImageDecoder::autoOrientationEnabled() {
    const auto* api = pluginHostApi();
    return api && api->autoOrientationEnabled ? api->autoOrientationEnabled() : true;
}

bool QtImageDecoder::preserveHighBitDepth() {
    const auto* api = pluginHostApi();
    return api && api->preserveHighBitDepth ? api->preserveHighBitDepth() : false;
}

QString QtImageDecoder::cacheIdentity() const {
    return {};
}
#endif

#ifdef MVPVIEW_PLUGIN_NEEDS_COLOR_BRIDGE
bool EncodedColorManagement::isEnabled() {
    const auto* api = pluginHostApi();
    return api && api->colorManagementEnabled ? api->colorManagementEnabled() : true;
}

void EncodedColorManagement::normalizeToDisplay(QImage& image, ImageMetadata& metadata) {
    const auto* api = pluginHostApi();
    if (api && api->normalizeToDisplay) {
        api->normalizeToDisplay(image, metadata);
    }
}
#endif

#ifdef MVPVIEW_PLUGIN_NEEDS_JXL_META_BRIDGE
bool readJxlNativeMetadata(const QString& path, ImageMetadata& metadata) {
    const auto* api = pluginHostApi();
    if (api && api->readJxlNativeMetadata) {
        return api->readJxlNativeMetadata(path, metadata);
    }
    return true;
}
#endif

} // namespace mvpview
