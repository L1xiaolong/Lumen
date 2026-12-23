#pragma once

#include "core/raw_image_parameters.h"

#include <array>
#include <cstddef>
#include <type_traits>

namespace mvpview {

enum class BayerRaw16Storage {
    BytePairsR8 = 2,
    NormalizedR16 = 3,
    BytePairsRG8 = 4,
};

// Matches the std140 BayerParameters uniform block used by bayer_compare.frag and qml_side.frag.
// RAW bytes remain in their source packing; the shader uses these fields to unpack and reproduce
// the CPU reference display transform without altering original values used by pixel inspection.
struct alignas(16) BayerRenderUniforms {
    // [width, height, cfaSampleBlockEdge (1 or 2), storageMode (0..4)]
    std::array<float, 4> imageAndStorage{};
    // [bayerPattern, littleEndian, msbAligned, validBits]
    std::array<float, 4> packing{};
    // [blackLevel, whiteLevel, displayGamma, orientation]
    std::array<float, 4> levelsAndOrientation{};
    // [wbR, wbG, wbB, displayMode (-1=gray, 0=CFA color, 1=demosaic RGB)]
    std::array<float, 4> whiteBalance{};
    // Column-major 3x3 CCM stored as three std140 vec4 columns.
    std::array<float, 4> ccmCol0{};
    std::array<float, 4> ccmCol1{};
    std::array<float, 4> ccmCol2{};
    // Column-major 3x3 display gamut transform stored as three std140 vec4 columns.
    std::array<float, 4> displayGamutCol0{};
    std::array<float, 4> displayGamutCol1{};
    std::array<float, 4> displayGamutCol2{};
    // [displayTransferEnum, wideGamutFlag, 0, 0]
    std::array<float, 4> displayColorParams{};
    // Additive per-CFA-site black offsets relative to levelsAndOrientation.x [TL, TR, BL, BR].
    std::array<float, 4> channelBlackOffsets{};
};

static_assert(alignof(BayerRenderUniforms) == 16, "std140 uniform block must be 16-byte aligned");
static_assert(sizeof(BayerRenderUniforms) == 192, "BayerRenderUniforms size must match 192-byte std140 UBO");
static_assert(std::is_trivially_copyable_v<BayerRenderUniforms>, "UBO must be trivially copyable");
static_assert(offsetof(BayerRenderUniforms, packing) == 16, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, levelsAndOrientation) == 32, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, whiteBalance) == 48, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, ccmCol0) == 64, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, displayGamutCol0) == 112, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, displayColorParams) == 160, "std140 offset mismatch");
static_assert(offsetof(BayerRenderUniforms, channelBlackOffsets) == 176, "std140 offset mismatch");

[[nodiscard]] BayerRenderUniforms
makeBayerRenderUniforms(const RawImageParameters& parameters,
                        BayerRaw16Storage raw16Storage = BayerRaw16Storage::BytePairsR8);

[[nodiscard]] std::array<float, 48>
makeBayerRenderUniformData(const RawImageParameters& parameters,
                           BayerRaw16Storage raw16Storage = BayerRaw16Storage::BytePairsR8);

} // namespace mvpview
