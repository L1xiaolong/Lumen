#pragma once

#include "core/comparison_pixel_probe.h"
#include "core/display_color_space.h"
#include "core/pixel_memory_ledger.h"

#include <QFutureWatcher>
#include <functional>

namespace mvpview {

struct RasterDetail {
    QRect region;
    QImage image;
};

// Each viewport can have one read running. While it runs, navigation replaces
// the requested view in place, and the renderer can reuse the last texture.
class RasterViewport {
public:
    void setSource(const PngRaster& raster);
    void setPixelLedger(std::shared_ptr<PixelMemoryLedger> ledger);
    void setView(QRect visible, double scale, int previewWidth);
    const RasterDetail& detail() const { return detail_; }
    bool detailVisible() const { return detail_.region.intersects(visible_); }
    std::function<void()> changed;

private:
    struct Request {
        QRect region;
        int step = 1;
        bool operator==(const Request&) const = default;
    };

    void startRead();
    PngRaster source_;
    DisplayColorSpace displaySpace_ = DisplayColorSpace::Srgb;
    bool applyColorProfile_ = false;
    quint64 generation_ = 0;
    QRect visible_;
    int step_ = 1;
    Request attempted_;
    Request loaded_;
    RasterDetail detail_;
    std::shared_ptr<PixelMemoryLedger> ledger_;
    PixelMemoryOwnership detailOwnership_;
    QFutureWatcher<RasterDetail> read_;
};

// Tile-backed probes may decompress a strip. Deliver only the latest
// requested sample and keep both the UI and render threads out of that work.
class RasterPixelProbe {
public:
    void request(ImageFramePtr frame, QPoint point, QSize logicalSize);
    void clear();
    const ComparisonPixelSample* sample() const;
    std::function<void()> changed;

private:
    struct Request {
        ImageFramePtr frame;
        QPoint point;
        QSize logicalSize;
        bool operator==(const Request&) const = default;
    };
    void startRead();
    Request requested_;
    Request sampled_;
    ComparisonPixelSample sample_;
    QFutureWatcher<ComparisonPixelSample> read_;
};

} // namespace mvpview
