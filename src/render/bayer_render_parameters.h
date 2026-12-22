#pragma once

#include "core/raw_image_parameters.h"

#include <array>

namespace mvpview {

enum class BayerRaw16Storage {
    BytePairsR8 = 2,
    NormalizedR16 = 3,
    BytePairsRG8 = 4,
};

// Matches the std140 BayerParameters block used by the image shaders. RAW bytes remain in their
// source packing; the shader uses these values to unpack and reproduce the CPU reference
// display transform without changing the original values used by pixel inspection.
// imageAndStorage.z carries the CFA sample-block edge (1 for standard Bayer, 2 for Quad Bayer).
// imageAndStorage.w carries the storage packing mode:
//   0 = MIPI RAW10 (R8), 1 = MIPI RAW12 (R8),
//   2 = RAW16 byte pairs (R8), 3 = RAW16 normalized (R16), 4 = RAW16 byte pairs (RG8).
// whiteBalance.w carries the display mode: -1 = CFA grayscale, 0 = CFA false colour, 1 = demosaic RGB.
// displayGamut maps CCM-corrected linear sRGB into the active display colour space primaries.
// displayColorParams.x carries the DisplayTransfer enum, .y is 1.0 when targeting a wide-gamut
// display space (non-sRGB).
[[nodiscard]] std::array<float, 44>
makeBayerRenderUniformData(const RawImageParameters& parameters,
                           BayerRaw16Storage raw16Storage = BayerRaw16Storage::BytePairsR8);

} // namespace mvpview
