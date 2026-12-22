#pragma once

#include "core/raw_image_parameters.h"

#include <array>
#include <cstddef>
#include <type_traits>

namespace mvpview {

// Matches the std140 YuvParameters uniform block used by yuv_compare.frag and qml_side.frag.
// Keeping the conversion in a testable function with compile-time layout assertions prevents
// CPU and GPU paths from drifting when a new matrix, range, bit alignment, or display space is added.
struct alignas(16) YuvRenderUniforms {
    // [crToR, cbToG, crToG, cbToB]
    std::array<float, 4> yuvCoefficients{};
    // [lumaOffset, lumaScale, chromaMid, chromaScale]
    std::array<float, 4> rangeAndBias{};
    // [isI420, isNv21, orientation, yuvTransfer]
    std::array<float, 4> layoutAndTransfer{};
    // Column-major 3x3 primary transform stored as three std140 vec4 columns.
    std::array<float, 4> primaryMatrixCol0{};
    std::array<float, 4> primaryMatrixCol1{};
    std::array<float, 4> primaryMatrixCol2{};
    // [chromaLocation, width, height, displayTransferEnum]
    std::array<float, 4> chromaAndDisplay{};
};

static_assert(alignof(YuvRenderUniforms) == 16, "std140 uniform block must be 16-byte aligned");
static_assert(sizeof(YuvRenderUniforms) == 112, "YuvRenderUniforms size must match 112-byte std140 UBO");
static_assert(std::is_trivially_copyable_v<YuvRenderUniforms>, "UBO must be trivially copyable");
static_assert(offsetof(YuvRenderUniforms, rangeAndBias) == 16, "std140 offset mismatch");
static_assert(offsetof(YuvRenderUniforms, layoutAndTransfer) == 32, "std140 offset mismatch");
static_assert(offsetof(YuvRenderUniforms, primaryMatrixCol0) == 48, "std140 offset mismatch");
static_assert(offsetof(YuvRenderUniforms, chromaAndDisplay) == 96, "std140 offset mismatch");

[[nodiscard]] YuvRenderUniforms makeYuvRenderUniforms(const RawImageParameters& parameters);

[[nodiscard]] std::array<float, 28>
makeYuvRenderUniformData(const RawImageParameters& parameters);

} // namespace mvpview
