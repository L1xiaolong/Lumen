#pragma once

#include <QImage>
#include <QTransform>

namespace mvpview {

// Unified EXIF/TIFF/JXL orientation (1..8) image pixel transform.
// Replaces duplicated orientation switches across JXL, TIFF/WebP, and Panorama decoders.
[[nodiscard]] inline QImage applyExifOrientation(QImage image, int orientation) {
    switch (orientation) {
    case 2: return image.flipped(Qt::Horizontal);
    case 3: return image.flipped(Qt::Horizontal | Qt::Vertical);
    case 4: return image.flipped(Qt::Vertical);
    case 5: return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(270));
    case 6: return image.transformed(QTransform().rotate(90));
    case 7: return image.flipped(Qt::Horizontal).transformed(QTransform().rotate(90));
    case 8: return image.transformed(QTransform().rotate(270));
    default: return image;
    }
}

[[nodiscard]] inline bool exifOrientationSwapsAxes(int orientation) noexcept {
    return orientation >= 5 && orientation <= 8;
}

} // namespace mvpview
