#include "render/yuv_render_parameters.h"
#include "core/color_conversion.h"

#include <cstring>

namespace mvpview {

YuvRenderUniforms makeYuvRenderUniforms(const RawImageParameters& parameters) {
    YuvRenderUniforms ubo{};
    switch (parameters.yuvMatrix) {
    case YuvMatrix::BT601:
        ubo.yuvCoefficients = {1.402F, 0.344136F, 0.714136F, 1.772F};
        break;
    case YuvMatrix::BT2020:
        ubo.yuvCoefficients = {1.4746F, 0.164553F, 0.571353F, 1.8814F};
        break;
    case YuvMatrix::BT709:
        ubo.yuvCoefficients = {1.5748F, 0.187324F, 0.468124F, 1.8556F};
        break;
    }

    const bool highBitDepth = parameters.format == RawPixelFormat::P010;
    const float denominator = highBitDepth ? 65535.0F : 255.0F;
    const float alignment = highBitDepth && parameters.msbAligned ? 64.0F : 1.0F;
    const float levelScale = highBitDepth ? 4.0F : 1.0F;
    ubo.rangeAndBias[0] = parameters.range == QuantizationRange::Limited
                              ? 16.0F * levelScale * alignment / denominator
                              : 0.0F;
    ubo.rangeAndBias[1] = parameters.range == QuantizationRange::Limited
                              ? 219.0F * levelScale * alignment / denominator
                              : ((highBitDepth ? 1023.0F : 255.0F) * alignment / denominator);
    ubo.rangeAndBias[2] = (highBitDepth ? 512.0F : 128.0F) * alignment / denominator;
    ubo.rangeAndBias[3] = parameters.range == QuantizationRange::Limited
                              ? 224.0F * levelScale * alignment / denominator
                              : ((highBitDepth ? 1023.0F : 255.0F) * alignment / denominator);

    ubo.layoutAndTransfer[0] = parameters.format == RawPixelFormat::I420 ? 1.0F : 0.0F;
    ubo.layoutAndTransfer[1] = parameters.format == RawPixelFormat::NV21 ? 1.0F : 0.0F;
    ubo.layoutAndTransfer[2] = static_cast<float>(parameters.orientation);
    ubo.layoutAndTransfer[3] = static_cast<float>(parameters.yuvTransfer);

    const DisplayColorSpace displaySpace = currentDisplayColorSpace();
    const auto primaryMatrix =
        yuvPrimariesToDisplayMatrix(parameters.yuvPrimaries, displayPrimaries(displaySpace));
    std::array<std::array<float, 4>*, 3> cols{
        &ubo.primaryMatrixCol0, &ubo.primaryMatrixCol1, &ubo.primaryMatrixCol2};
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            (*cols[column])[row] = static_cast<float>(primaryMatrix[row * 3 + column]);
        }
    }

    ubo.chromaAndDisplay[0] = static_cast<float>(parameters.chromaLocation);
    ubo.chromaAndDisplay[1] = static_cast<float>(parameters.size.width());
    ubo.chromaAndDisplay[2] = static_cast<float>(parameters.size.height());
    // The shaders switch on this value, so the enum order is part of the uniform contract.
    static_assert(static_cast<int>(DisplayTransfer::Srgb) == 0, "Shader contract");
    static_assert(static_cast<int>(DisplayTransfer::AdobeGamma1998) == 1, "Shader contract");
    static_assert(static_cast<int>(DisplayTransfer::Bt2020) == 2, "Shader contract");
    ubo.chromaAndDisplay[3] = static_cast<float>(displayTransfer(displaySpace));
    return ubo;
}

std::array<float, 28> makeYuvRenderUniformData(const RawImageParameters& parameters) {
    const YuvRenderUniforms ubo = makeYuvRenderUniforms(parameters);
    std::array<float, 28> values{};
    static_assert(sizeof(values) == sizeof(ubo), "YUV UBO float array size mismatch");
    std::memcpy(values.data(), &ubo, sizeof(ubo));
    return values;
}

} // namespace mvpview
