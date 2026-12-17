#include "qml/png_viewport_item.h"

#include "io/png_preview_decoder.h"

#include <QPainter>

namespace mvpview {

PngViewportItem::PngViewportItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &PngViewportItem::previewChanged, this, [this] { update(); });
    connect(this, &PngViewportItem::rasterChanged, this, [this] { update(); });
    connect(this, &PngViewportItem::imageRectChanged, this, [this] { update(); });
    connect(this, &QQuickItem::smoothChanged, this, [this] { update(); });
}

void PngViewportItem::paint(QPainter* painter) {
    if (imageRect_.isEmpty()) return;
    // Use the already color-managed overview immediately, including while native
    // detail is loading. Clip to the viewport for very large manual zooms.
    if (!preview_.isNull() && (raster_.isNull() ||
        imageRect_.width() * painter->device()->devicePixelRatioF() <= preview_.width())) {
        const QRectF target = imageRect_.intersected(boundingRect());
        if (target.isEmpty()) return;
        const double xScale = preview_.width() / imageRect_.width();
        const double yScale = preview_.height() / imageRect_.height();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, smooth());
        painter->drawImage(target, preview_, QRectF((target.x()-imageRect_.x()) * xScale,
            (target.y()-imageRect_.y()) * yScale, target.width() * xScale, target.height() * yScale));
        return;
    }
    if (raster_.isNull()) return;
    const double sx = imageRect_.width() / raster_.width();
    const double sy = imageRect_.height() / raster_.height();
    const QRect region = QRectF(-imageRect_.x() / sx, -imageRect_.y() / sy,
                                width() / sx, height() / sy).toAlignedRect().intersected(raster_.rect());
    if (region.isEmpty()) return;
    const QRectF target(imageRect_.x() + region.x() * sx, imageRect_.y() + region.y() * sy,
                        region.width() * sx, region.height() * sy);
    const auto maximum = (target.size() * painter->device()->devicePixelRatioF()).toSize()
                             .expandedTo({1, 1});
    const auto image = pngViewport(raster_, region, maximum);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, smooth() && !qFuzzyCompare(sx, 1.0));
    painter->drawImage(target, image);
}

} // namespace mvpview
