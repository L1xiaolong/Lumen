#pragma once

#include "qml/raster_viewport.h"
#include <QQuickItem>
#include <QtQmlIntegration/qqmlintegration.h>

namespace mvpview {

// Reposition the overview and detail textures as the gallery flickable moves.
class PngViewportItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PngViewport)
    Q_PROPERTY(QImage preview MEMBER preview_ NOTIFY previewChanged)
    Q_PROPERTY(QVariant raster READ raster WRITE setRaster NOTIFY rasterChanged)
    Q_PROPERTY(QRectF imageRect MEMBER imageRect_ NOTIFY imageRectChanged)

  public:
    explicit PngViewportItem(QQuickItem* parent = nullptr);
    ~PngViewportItem() override;
    QVariant raster() const { return QVariant::fromValue(raster_); }
    void setRaster(const QVariant& value) {
        const auto raster = value.value<PngRaster>();
        if (raster_.tiles == raster.tiles && raster_.image.cacheKey() == raster.image.cacheKey()) return;
        raster_ = raster;
        emit rasterChanged();
    }

  signals:
    void previewChanged();
    void rasterChanged();
    void imageRectChanged();

  protected:
    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

  private:
    void refreshViewport();
    QImage preview_;
    PngRaster raster_;
    QRectF imageRect_;
    RasterViewport viewport_;
};

} // namespace mvpview
