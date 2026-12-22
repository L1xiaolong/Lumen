#pragma once

#include "core/display_color_space.h"
#include "core/raw_image_parameters.h"
#include "core/raw_plane_access.h"

#include <QByteArray>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <array>
#include <functional>

namespace mvpview {

struct BayerEvaluatedPixel {
    // Demosaiced, highlight-limited, CCM-corrected linear sRGB in [0, 1].
    std::array<double, 3> linearSrgb{};
    // Encoded RGB in the target display colour space in [0, 1].
    std::array<double, 3> displayRgb{};
    // Rounded 8-bit display RGB in [0, 255].
    std::array<int, 3> displayBytes{};
};

// Shared highlight desaturation matching limitBayerHighlights() in bayer_highlights.glsl.
[[nodiscard]] std::array<double, 3>
limitBayerHighlights(const std::array<double, 3>& linearRgb,
                     const std::array<double, 3>& peaks,
                     const std::array<double, 3>& gains);

// Encodes CCM-corrected linear sRGB into the requested display colour space, matching
// encodeBayerDisplay() in bayer_highlights.glsl.
[[nodiscard]] std::array<double, 3>
encodeBayerDisplayRgb(const std::array<double, 3>& linearSrgb,
                      double displayGamma,
                      DisplayColorSpace targetSpace = currentDisplayColorSpace());

// Single CPU reference evaluator shared by pixel probes and histograms.
[[nodiscard]] BayerEvaluatedPixel
evaluateBayerPixel(const RawPlaneAccessor& accessor,
                   const RawImageParameters& parameters,
                   const QPoint& sourcePixel,
                   DisplayColorSpace targetSpace = currentDisplayColorSpace(),
                   bool forceDemosaic = false);

// Develops a Bayer buffer with the same black/white levels, demosaic, white balance,
// colour matrix, and display transfer used by the GPU renderer. This is also the bounded
// fallback for camera RAW files whose full sensor mosaic is rendered on the GPU.
[[nodiscard]] QImage renderBayerImage(const QByteArray& bytes,
                                      const RawImageParameters& parameters,
                                      const QSize& outputSize = {},
                                      const std::function<bool()>& cancelled = {});

} // namespace mvpview
