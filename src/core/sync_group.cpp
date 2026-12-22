#include "core/sync_group.h"

#include "core/view_state.h"

#include <algorithm>
#include <cmath>

namespace mvpview {

ViewState SyncGroup::synchronizedState(const ViewState& source, const ViewState& target) const {
    ViewState result = target;
    if (syncZoom_) {
        result.pixelsPerImagePixel = source.pixelsPerImagePixel;
        result.fitMode = source.fitMode;
    }
    if (syncPan_) {
        result.normalizedCenter = source.normalizedCenter;
    }
    if (syncRoi_) {
        result.normalizedRoi = source.normalizedRoi;
    }
    return result;
}

ViewState SyncGroup::relativelySynchronizedState(const ViewState& previousSource,
                                                 const ViewState& source,
                                                 const QSize& sourceImageSize,
                                                 const ViewState& target,
                                                 const QSize& targetImageSize) const {
    ViewState result = target;
    if (syncZoom_ && source.pixelsPerImagePixel != previousSource.pixelsPerImagePixel
        && std::isfinite(previousSource.pixelsPerImagePixel)
        && previousSource.pixelsPerImagePixel > 0.0
        && std::isfinite(source.pixelsPerImagePixel)) {
        const double ratio = source.pixelsPerImagePixel / previousSource.pixelsPerImagePixel;
        result.pixelsPerImagePixel =
            std::clamp(target.pixelsPerImagePixel * ratio,
                       ViewTransform::kMinimumZoom, ViewTransform::kMaximumZoom);
        result.fitMode = FitMode::Manual;
    }
    if (syncPan_) {
        // Move the point that was at each viewport's center by the same screen distance.
        // With the shared zoom ratio, this also preserves the cursor anchor across panes.
        const QPointF centerShift = previousSource.normalizedCenter - source.normalizedCenter;
        if (!qFuzzyIsNull(centerShift.x()) || !qFuzzyIsNull(centerShift.y())) {
            const QSizeF displayedSize = QSizeF(sourceImageSize) * source.pixelsPerImagePixel;
            const QPointF viewportDelta(centerShift.x() * displayedSize.width(),
                                        centerShift.y() * displayedSize.height());
            result = ViewTransform::panBy(result, viewportDelta, targetImageSize);
        }
    }
    if (syncRoi_) {
        result.normalizedRoi = source.normalizedRoi;
    }
    return result;
}

} // namespace mvpview
