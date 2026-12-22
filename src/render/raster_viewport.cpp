#include "render/raster_viewport.h"

#include "io/encoded_color_management.h"
#include "io/png_preview_decoder.h"

#include <QPromise>
#include <QThreadPool>
#include <algorithm>
#include <cmath>

namespace mvpview {
namespace {

template <typename Result, typename Work, typename Deliver>
void runRead(QFutureWatcher<Result>& watcher, Work work, Deliver deliver) {
    // The watcher belongs to the GUI object. The worker owns everything it
    // needs and may finish safely after that object is destroyed.
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = QObject::connect(&watcher, &QFutureWatcher<Result>::finished, &watcher,
        [&watcher, connection, deliver = std::move(deliver)] {
            QObject::disconnect(*connection);
            deliver(watcher.future().takeResult());
        });
    QPromise<Result> promise;
    promise.start();
    watcher.setFuture(promise.future());
    QThreadPool::globalInstance()->start(
        [promise = std::move(promise), work = std::move(work)]() mutable {
            Result result;
            try {
                result = work();
            } catch (const std::bad_alloc&) {
                // Keep displaying the overview under memory pressure.
            }
            promise.addResult(std::move(result));
            promise.finish();
        });
}

} // namespace

void RasterViewport::setPixelLedger(std::shared_ptr<PixelMemoryLedger> ledger) {
    ledger_ = std::move(ledger);
    if (ledger_ && !detail_.image.isNull()) {
        PixelStorageFootprint footprint;
        footprint.add(detail_.image);
        detailOwnership_.attach(ledger_, std::move(footprint));
    } else if (!ledger_) {
        detailOwnership_ = {};
    }
}

void RasterViewport::setSource(const PngRaster& raster) {
    const auto space = currentDisplayColorSpace();
    const bool applyProfile = EncodedColorManagement::isEnabled();
    if (source_.tiles == raster.tiles && source_.image.cacheKey() == raster.image.cacheKey() &&
        displaySpace_ == space && applyColorProfile_ == applyProfile) return;
    source_ = raster;
    displaySpace_ = space;
    applyColorProfile_ = applyProfile;
    ++generation_;
    visible_ = {};
    attempted_ = {};
    loaded_ = {};
    detail_ = {};
    detailOwnership_ = {};
}

void RasterViewport::setView(QRect visible, double scale, int previewWidth) {
    visible_ = {};
    if (source_.isNull() || scale <= 0 || scale * source_.width() <= previewWidth) {
        const bool hadDetail = !detail_.image.isNull();
        attempted_ = {};
        loaded_ = {};
        detail_ = {};
        detailOwnership_ = {};
        if (hadDetail && changed) changed();
        return;
    }
    visible_ = visible.intersected(source_.rect());
    if (visible_.isEmpty()) {
        const bool hadDetail = !detail_.image.isNull();
        attempted_ = {};
        loaded_ = {};
        detail_ = {};
        detailOwnership_ = {};
        if (hadDetail && changed) changed();
        return;
    }
    step_ = 1;
    while (step_ < 65536 && scale * step_ <= 0.5) step_ *= 2;
    // Snap to the same source grid throughout a zoom level. Bound the output
    // area even on unusually large windows or very high DPI displays.
    while (step_ < 65536 && (std::max(visible_.width(), visible_.height()) > 5760LL * step_ ||
           double(visible_.width()) * visible_.height() > 8500000.0 * step_ * step_))
        step_ *= 2;
    startRead();
}

void RasterViewport::startRead() {
    if (visible_.isEmpty() || read_.future().isValid()) return;
    const int marginX = std::max(48 * step_, visible_.width() / 8);
    const int marginY = std::max(48 * step_, visible_.height() / 8);
    const int width = source_.width(), height = source_.height();
    const int left = int(std::max(0LL, qint64(visible_.x()) - marginX) / step_ * step_);
    const int top = int(std::max(0LL, qint64(visible_.y()) - marginY) / step_ * step_);
    const int right = int(std::min<qint64>(width, (qint64(visible_.right()) + marginX + step_) / step_ * step_));
    const int bottom = int(std::min<qint64>(height, (qint64(visible_.bottom()) + marginY + step_) / step_ * step_));
    const Request request{QRect(left, top, right - left, bottom - top), step_};
    // Start refreshing inside the guard band so small pans can continue using
    // the current texture as the worker approaches the next group of strips.
    const QRect inner(QPoint(std::max(0, visible_.left() - marginX / 4),
                             std::max(0, visible_.top() - marginY / 4)),
                      QPoint(int(std::min<qint64>(width - 1, qint64(visible_.right()) + marginX / 4)),
                             int(std::min<qint64>(height - 1, qint64(visible_.bottom()) + marginY / 4))));
    if ((loaded_.step == step_ && loaded_.region.contains(inner)) || request == attempted_) return;
    attempted_ = request;
    runRead(read_, [source = source_, request] {
        const auto size = request.region.size();
        const QSize maximum(1 + (size.width() - 1) / request.step, 1 + (size.height() - 1) / request.step);
        return RasterDetail{request.region, pngViewport(source, request.region, maximum)};
    }, [this, generation = generation_, request](RasterDetail result) {
        read_.setFuture({});
        if (generation == generation_ && !result.image.isNull()) {
            if (request.region.intersects(visible_)) {
                loaded_ = request;
                detail_ = std::move(result);
                if (ledger_) {
                    PixelStorageFootprint footprint;
                    footprint.add(detail_.image);
                    detailOwnership_.attach(ledger_, std::move(footprint));
                }
                if (changed) changed();
            } else {
                attempted_ = {};
            }
        }
        startRead();
    });
}

void RasterPixelProbe::request(ImageFramePtr frame, QPoint point, QSize logicalSize) {
    requested_ = {std::move(frame), point, logicalSize};
    startRead();
}

void RasterPixelProbe::clear() {
    requested_ = {};
    sampled_ = {};
}

const ComparisonPixelSample* RasterPixelProbe::sample() const {
    return requested_.frame && requested_ == sampled_ ? &sample_ : nullptr;
}

void RasterPixelProbe::startRead() {
    if (!requested_.frame || requested_ == sampled_ || read_.future().isValid()) return;
    const auto request = requested_;
    runRead(read_, [request] {
        return ComparisonPixelProbe::sampleAtLogicalPixel(*request.frame, request.point, request.logicalSize);
    }, [this, request](ComparisonPixelSample result) {
        read_.setFuture({});
        if (requested_ == request) {
            sampled_ = request;
            sample_ = std::move(result);
            if (changed) changed();
            return;
        }
        startRead();
    });
}

} // namespace mvpview
