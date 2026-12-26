#pragma once

#include "core/image_types.h"
#include "core/sync_group.h"
#include "core/view_state.h"
#include "render/raster_viewport.h"

#include <QQuickRhiItem>
#include <QVariantMap>
#include <array>

namespace mvpview {

// A single scene-graph item renders the complete 2-4 image comparison. Qt 6.9
// does not reliably composite several sibling QQuickRhiItems on Metal, while a
// single item also avoids duplicating offscreen color buffers and preserves the
// full-resolution GPU RAW/YUV/Bayer path used by ImageCanvas.
class QmlImageCanvas : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(int presentationMode READ presentationMode WRITE setPresentationMode NOTIFY
                   presentationModeChanged)
    Q_PROPERTY(
        qreal compareAmount READ compareAmount WRITE setCompareAmount NOTIFY compareAmountChanged)
    Q_PROPERTY(qreal dividerPosition READ dividerPosition NOTIFY dividerPositionChanged)
    Q_PROPERTY(
        bool viewSynchronized READ synchronized WRITE setSynchronized NOTIFY synchronizedChanged)
    Q_PROPERTY(int imageCount READ imageCount NOTIFY imageCountChanged)
    Q_PROPERTY(int navigationRevision READ navigationRevision NOTIFY navigationRevisionChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY
                   backgroundColorChanged)
    Q_PROPERTY(
        bool smoothDisplay READ smoothDisplay WRITE setSmoothDisplay NOTIFY smoothDisplayChanged)
    Q_PROPERTY(bool pixelInspectionEnabled READ pixelInspectionEnabled WRITE
                   setPixelInspectionEnabled NOTIFY pixelInspectionEnabledChanged)
    Q_PROPERTY(bool dragWindowWhenFit READ dragWindowWhenFit WRITE setDragWindowWhenFit NOTIFY
                   dragWindowWhenFitChanged)
    Q_PROPERTY(bool preventFitUpscale READ preventFitUpscale WRITE setPreventFitUpscale NOTIFY
                   preventFitUpscaleChanged)
    Q_PROPERTY(bool preventZoomBelowFit READ preventZoomBelowFit WRITE setPreventZoomBelowFit NOTIFY
                   preventZoomBelowFitChanged)

  public:
    explicit QmlImageCanvas(QQuickItem* parent = nullptr);
    ~QmlImageCanvas() override;

    int presentationMode() const { return presentationMode_; }
    qreal compareAmount() const { return compareAmount_; }
    qreal dividerPosition() const;
    bool synchronized() const { return synchronized_; }
    int imageCount() const { return static_cast<int>(frames_.size()); }
    int navigationRevision() const { return navigationRevision_; }
    QColor backgroundColor() const { return backgroundColor_; }
    bool smoothDisplay() const { return smoothDisplay_; }
    bool pixelInspectionEnabled() const { return pixelInspectionEnabled_; }
    bool dragWindowWhenFit() const { return dragWindowWhenFit_; }
    bool preventFitUpscale() const { return preventFitUpscale_; }
    bool preventZoomBelowFit() const { return preventZoomBelowFit_; }
    bool viewportTextureEnabled() const { return viewportTextureEnabled_; }
    const QVector<ImageFramePtr>& frames() const { return frames_; }
    const RasterViewport& rasterViewport(int slot) const { return rasterViewports_[size_t(slot)]; }

    void setPresentationMode(int mode);
    void setCompareAmount(qreal amount);
    void setSynchronized(bool enabled);
    void setHoldCandidate(bool active);
    void setBackgroundColor(const QColor& color);
    void setSmoothDisplay(bool enabled);
    void setPixelInspectionEnabled(bool enabled);
    void setDragWindowWhenFit(bool enabled);
    void setPreventFitUpscale(bool enabled);
    void setPreventZoomBelowFit(bool enabled);
    void setSampleRasterOnHover(bool enabled) { sampleRasterOnHover_ = enabled; }
    void setViewportTextureEnabled(bool enabled);
    void setFrames(const QVector<ImageFramePtr>& frames, int changedSlot = -1,
                   bool resetChangedView = false);

    ImageFramePtr frameAt(int slot) const;
    QSize logicalImageSize(int slot) const;
    ViewState effectiveViewState(int slot) const;
    int displayedSourceSlot(int slot) const;

    Q_INVOKABLE void fitAll();
    Q_INVOKABLE void actualPixelsAll();
    Q_INVOKABLE void zoomBy(qreal factor, int slot = 0);
    Q_INVOKABLE QVariantMap navigationState(int slot) const;
    // The fullscreen HoverHandler forwards positions here for the same validation as canvas events.
    Q_INVOKABLE void probePixelAt(const QPointF& position);
    Q_INVOKABLE void clearPixelProbe();

  signals:
    // Delivered on the GUI thread after rendering the current image at the current size.
    void imageFrameRendered();
    void presentationModeChanged();
    void compareAmountChanged();
    void dividerPositionChanged();
    void synchronizedChanged();
    void imageCountChanged();
    void navigationRevisionChanged();
    void backgroundColorChanged();
    void smoothDisplayChanged();
    void pixelInspectionEnabledChanged();
    void dragWindowWhenFitChanged();
    void preventFitUpscaleChanged();
    void preventZoomBelowFitChanged();
    void viewStateChanged(int slot, const mvpview::ViewState& state);
    void pixelHovered(int sourceSlot, const QPoint& pixel, const QString& valueText, bool valid);
    // Emitted when a probe needs source samples that only a full decode provides.
    void pixelProbeFullResolutionRequested(int sourceSlot);
    void slotActivated(int slot);

  protected:
    QQuickRhiItemRenderer* createRenderer() override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;

  private:
    QVector<ImageFramePtr> frames_;
    QVector<ViewState> viewStates_;
    // Frame that already reported a missing full decode per slot, so hovering keeps working
    // without repeating the request.
    QVector<const ImageFrame*> probeFullResolutionRequested_;
    SyncGroup syncGroup_;
    int presentationMode_ = 0;
    qreal compareAmount_ = 0.5;
    bool synchronized_ = true;
    bool holdCandidate_ = false;
    bool dragging_ = false;
    bool dividerDragging_ = false;
    bool windowMoveCandidate_ = false;
    int activeSlot_ = -1;
    QPointF lastMousePosition_;
    QPointF pressMousePosition_;
    int navigationRevision_ = 0;
    QColor backgroundColor_{160, 160, 160};
    bool smoothDisplay_ = true;
    bool pixelInspectionEnabled_ = true;
    bool dragWindowWhenFit_ = false;
    bool preventFitUpscale_ = false;
    bool preventZoomBelowFit_ = false;
    bool sampleRasterOnHover_ = true;
    bool viewportTextureEnabled_ = false;
    std::array<RasterViewport, 4> rasterViewports_;
    RasterPixelProbe rasterProbe_;
    QPointer<QWindow> hoverWindow_;
    // Scene coordinates of the last probed cursor position. Events are published by the window,
    // the item, and the cursor poll, so an exact match suppresses the duplicate reports while a
    // real move always refreshes the probe.
    QPointF lastHoverScenePosition_;
    int lastHoverNavigationRevision_ = -1;
    bool hasLastHoverScenePosition_ = false;
    bool cursorInside_ = false;

    QRectF cellRect(int slot) const;
    int slotAt(const QPointF& position) const;
    QPointF normalizedPoint(int slot, const QPointF& position) const;
    double fitScaleForSlot(int slot) const;
    ViewState resolvedViewState(int slot, ViewState state) const;
    void setViewState(int slot, const ViewState& state, bool notify = true,
                      bool synchronizeViews = true);
    void notifyNavigationChanged();
    void refreshRasterViewports();
    void updateColorBufferFormat();
    void handleItemGeometryChanged();
    void attachHoverWindow(QWindow* window);
    void updateHoverPolling();
    void probeHoverScenePosition(const QPointF& scenePosition, bool force = false);
    // Hover positions published by the platform can be stale after the in-place full-display
    // transition. They are only published while they still agree with the live cursor position.
    void probePlatformHoverPosition(const QPointF& scenePosition);
    [[nodiscard]] QPointF liveCursorScenePosition() const;
    [[nodiscard]] bool liveCursorIsInside() const;
    void emitPixelAt(const QPointF& position);
};

} // namespace mvpview
