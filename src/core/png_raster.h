#pragma once
#include <QImage>
#include <QMetaType>
#include <memory>

namespace mvpview {

class PixelMemoryLedger;

// Native source samples independent of the texture used to fit the image.
// Providers may read compressed source blocks on demand.
struct PngTiles {
    virtual ~PngTiles() = default;
    virtual QImage read(QRect region, QSize output) const = 0;
    virtual QColor pixel(QPoint point) const = 0;
    // Sequential sources can produce a histogram grid in a single pass.
    virtual bool prefersBulkSampling() const { return false; }
    virtual qsizetype cost() const = 0;
    QSize extent;
    QImage overview;
};

struct PngRaster {
    QImage image;
    std::shared_ptr<const PngTiles> tiles;
    std::weak_ptr<PixelMemoryLedger> pixelLedger;
    bool isNull() const { return !tiles && image.isNull(); }
    QSize size() const { return tiles ? tiles->extent : image.size(); }
    int width() const { return size().width(); }
    int height() const { return size().height(); }
    QRect rect() const { return QRect(QPoint{}, size()); }
    QColor pixelColor(QPoint point) const { return tiles ? tiles->pixel(point) : image.pixelColor(point); }
    const uchar* constBits() const { return image.constBits(); }
};
} // namespace mvpview
Q_DECLARE_METATYPE(mvpview::PngRaster)
