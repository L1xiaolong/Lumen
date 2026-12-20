#pragma once

#include "core/png_raster.h"
#include <QSize>
#include <vector>

namespace mvpview {

struct DecodeRequest;

// Bounded display-only decode. Does not build or wait on the disk raster.
// A startup window may defer freeing large temporary blocks until after
// presenting its first frame. The image itself owns all its pixels.
[[nodiscard]] QImage quickPngPreview(const DecodeRequest& request,
                                     std::vector<QByteArray>* retireAfterPaint = nullptr);

// The display preview stays bounded while the backing image retains native samples.
[[nodiscard]] QImage readPngPreview(const DecodeRequest& request, QSize source, QSize output,
                                    PngRaster& mappedPixels, bool& transient);

// Sample a visible source rectangle without expanding the entire image.
[[nodiscard]] QImage pngViewport(const PngRaster& pixels, QRect region, QSize maximum);

} // namespace mvpview
