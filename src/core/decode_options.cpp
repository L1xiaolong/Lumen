#include "core/decode_options.h"

#include <atomic>

namespace mvpview {
namespace {
std::atomic_bool gAutoOrientation{true};
std::atomic_bool gPreserveHighBitDepth{true};
std::atomic_bool gColorManagementEnabled{true};
} // namespace

DecodeOptionsSnapshot DecodeOptions::current() {
    return DecodeOptionsSnapshot{
        gAutoOrientation.load(std::memory_order_relaxed),
        gPreserveHighBitDepth.load(std::memory_order_relaxed),
        gColorManagementEnabled.load(std::memory_order_relaxed),
        currentDisplayColorSpace(),
    };
}

bool DecodeOptions::autoOrientationEnabled() {
    return gAutoOrientation.load(std::memory_order_relaxed);
}

void DecodeOptions::setAutoOrientationEnabled(bool enabled) {
    gAutoOrientation.store(enabled, std::memory_order_relaxed);
}

bool DecodeOptions::preserveHighBitDepth() {
    return gPreserveHighBitDepth.load(std::memory_order_relaxed);
}

void DecodeOptions::setPreserveHighBitDepth(bool enabled) {
    gPreserveHighBitDepth.store(enabled, std::memory_order_relaxed);
}

bool DecodeOptions::colorManagementEnabled() {
    return gColorManagementEnabled.load(std::memory_order_relaxed);
}

void DecodeOptions::setColorManagementEnabled(bool enabled) {
    gColorManagementEnabled.store(enabled, std::memory_order_relaxed);
}

} // namespace mvpview
