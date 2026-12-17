#pragma once

#include "core/png_raster.h"
#include <QQuickPaintedItem>
#include <QtQmlIntegration/qqmlintegration.h>

namespace mvpview {

// A viewport-sized texture even when the flickable spans tens of thousands of pixels.
class PngViewportItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PngViewport)
    Q_PROPERTY(QImage preview MEMBER preview_ NOTIFY previewChanged)
    Q_PROPERTY(QVariant raster READ raster WRITE setRaster NOTIFY rasterChanged)
    Q_PROPERTY(QRectF imageRect MEMBER imageRect_ NOTIFY imageRectChanged)

  public:
    explicit PngViewportItem(QQuickItem* parent = nullptr);
    QVariant raster() const { return QVariant::fromValue(raster_); }
    void setRaster(const QVariant& value) {
        const auto raster = value.value<PngRaster>();
        if (raster_.tiles == raster.tiles && raster_.image.cacheKey() == raster.image.cacheKey()) return;
        raster_ = raster;
        emit rasterChanged();
    }
    void paint(QPainter* painter) override;

  signals:
    void previewChanged();
    void rasterChanged();
    void imageRectChanged();

  private:
    QImage preview_;
    PngRaster raster_;
    QRectF imageRect_;
};

} // namespace mvpview
