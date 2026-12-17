#pragma once

#include <QImage>
#include <QSize>

namespace mvpview {

struct DecodeRequest;

// The display preview stays bounded while the backing image retains native samples.
[[nodiscard]] QImage readPngPreview(const DecodeRequest& request, QSize source, QSize output,
                                    QImage& mappedPixels, bool& transient);

// Sample a visible source rectangle without expanding the entire image.
[[nodiscard]] QImage pngViewport(const QImage& pixels, QRect region, QSize maximum);

} // namespace mvpview
