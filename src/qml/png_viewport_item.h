#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QtQmlIntegration/qqmlintegration.h>

namespace mvpview {

// A viewport-sized texture even when the flickable spans tens of thousands of pixels.
class PngViewportItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PngViewport)
    Q_PROPERTY(QImage raster READ raster WRITE setRaster NOTIFY rasterChanged)
    Q_PROPERTY(QRectF imageRect MEMBER imageRect_ NOTIFY imageRectChanged)

  public:
    explicit PngViewportItem(QQuickItem* parent = nullptr);
    QImage raster() const { return raster_; }
    void setRaster(const QImage& raster) {
        if (raster_.cacheKey() == raster.cacheKey()) return;
        raster_ = raster;
        emit rasterChanged();
    }
    void paint(QPainter* painter) override;

  signals:
    void rasterChanged();
    void imageRectChanged();

  private:
    QImage raster_;
    QRectF imageRect_;
};

} // namespace mvpview
