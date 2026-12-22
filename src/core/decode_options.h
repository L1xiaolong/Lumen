#pragma once

#include "core/display_color_space.h"

namespace mvpview {

// Immutable value snapshot of process-wide decode preferences, decoupling
// decoders and renderers from concrete decoder static atomics.
struct DecodeOptionsSnapshot {
    bool autoOrientation = true;
    bool preserveHighBitDepth = true;
    bool colorManagementEnabled = true;
    DisplayColorSpace displayColorSpace = DisplayColorSpace::Srgb;
};

class DecodeOptions final {
  public:
    [[nodiscard]] static DecodeOptionsSnapshot current();
    [[nodiscard]] static bool autoOrientationEnabled();
    static void setAutoOrientationEnabled(bool enabled);
    [[nodiscard]] static bool preserveHighBitDepth();
    static void setPreserveHighBitDepth(bool enabled);
    [[nodiscard]] static bool colorManagementEnabled();
    static void setColorManagementEnabled(bool enabled);
};

} // namespace mvpview
