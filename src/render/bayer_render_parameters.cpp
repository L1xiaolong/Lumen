#include "render/bayer_render_parameters.h"
#include "core/color_conversion.h"

#include <cstring>

namespace mvpview {
namespace {

float shaderFormat(RawPixelFormat format, BayerRaw16Storage raw16Storage) {
    switch (format) {
    case RawPixelFormat::MipiRaw10:
        return 0.0F;
    case RawPixelFormat::MipiRaw12:
        return 1.0F;
    case RawPixelFormat::Raw16:
        return static_cast<float>(static_cast<int>(raw16Storage));
    default:
        return -1.0F;
    }
}

} // namespace

BayerRenderUniforms makeBayerRenderUniforms(const RawImageParameters& parameters,
                                            BayerRaw16Storage raw16Storage) {
    BayerRenderUniforms ubo{};
    ubo.imageAndStorage[0] = static_cast<float>(parameters.size.width());
    ubo.imageAndStorage[1] = static_cast<float>(parameters.size.height());
    ubo.imageAndStorage[2] = static_cast<float>(bayerSampleBlockSize(parameters.bayerSampling));
    ubo.imageAndStorage[3] = shaderFormat(parameters.format, raw16Storage);

    ubo.packing[0] = static_cast<float>(parameters.bayerPattern);
    ubo.packing[1] = parameters.littleEndian ? 1.0F : 0.0F;
    ubo.packing[2] = parameters.msbAligned ? 1.0F : 0.0F;
    ubo.packing[3] = static_cast<float>(parameters.validBits());

    ubo.levelsAndOrientation[0] = static_cast<float>(parameters.blackLevel);
    ubo.levelsAndOrientation[1] = static_cast<float>(parameters.whiteLevel > parameters.blackLevel
                                                         ? parameters.whiteLevel
                                                         : parameters.maximumSampleValue());
    ubo.levelsAndOrientation[2] = static_cast<float>(parameters.displayGamma);
    ubo.levelsAndOrientation[3] = static_cast<float>(parameters.orientation);

    for (std::size_t channel = 0; channel < parameters.whiteBalanceGains.size(); ++channel) {
        ubo.whiteBalance[channel] = static_cast<float>(parameters.whiteBalanceGains[channel]);
    }
    if (parameters.demosaic) ubo.whiteBalance[3] = 1.0F;
    else if (!parameters.colorRendering) ubo.whiteBalance[3] = -1.0F;

    // GLSL matrices are column-major. The public parameter is row-major, so each std140
    // vec4 below receives one matrix column and leaves its padding component at zero.
    std::array<std::array<float, 4>*, 3> ccmCols{&ubo.ccmCol0, &ubo.ccmCol1, &ubo.ccmCol2};
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            (*ccmCols[column])[row] =
                static_cast<float>(parameters.colorCorrectionMatrix[row * 3 + column]);
        }
    }

    const DisplayColorSpace displaySpace = currentDisplayColorSpace();
    const auto gamutMatrix =
        yuvPrimariesToDisplayMatrix(YuvPrimaries::BT709, displayPrimaries(displaySpace));
    std::array<std::array<float, 4>*, 3> gamutCols{
        &ubo.displayGamutCol0, &ubo.displayGamutCol1, &ubo.displayGamutCol2};
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            (*gamutCols[column])[row] = static_cast<float>(gamutMatrix[row * 3 + column]);
        }
    }
    static_assert(static_cast<int>(DisplayTransfer::Srgb) == 0, "Shader contract");
    static_assert(static_cast<int>(DisplayTransfer::AdobeGamma1998) == 1, "Shader contract");
    static_assert(static_cast<int>(DisplayTransfer::Bt2020) == 2, "Shader contract");
    ubo.displayColorParams[0] = static_cast<float>(displayTransfer(displaySpace));
    ubo.displayColorParams[1] = displaySpace != DisplayColorSpace::Srgb ? 1.0F : 0.0F;
    for (std::size_t i = 0; i < 4; ++i) {
        ubo.channelBlackOffsets[i] = static_cast<float>(parameters.channelBlackOffsets[i]);
    }
    return ubo;
}

std::array<float, 48> makeBayerRenderUniformData(const RawImageParameters& parameters,
                                                 BayerRaw16Storage raw16Storage) {
    const BayerRenderUniforms ubo = makeBayerRenderUniforms(parameters, raw16Storage);
    std::array<float, 48> values{};
    static_assert(sizeof(values) == sizeof(ubo), "Bayer UBO float array size mismatch");
    std::memcpy(values.data(), &ubo, sizeof(ubo));
    return values;
}

} // namespace mvpview
