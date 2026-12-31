#include "render/png_viewport_item.h"

#include "core/nominal_gpu_bytes.h"
#include "core/pixel_memory_ledger.h"

#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGTexture>
#include <rhi/qrhi.h>
#include <array>

namespace mvpview {
namespace {

class TextureLayer : public QSGNode {
public:
    ~TextureLayer() override { clear(); }

    void setImage(QQuickWindow* window, const QImage& image, bool smooth,
                  const std::shared_ptr<PixelMemoryLedger>& gpuLedger) {
        const bool wantMipmap = smooth && image.width() > 1 && image.height() > 1;
        if (key_ == image.cacheKey() && mipmapped_ == wantMipmap) return;
        clear();
        key_ = image.cacheKey();
        mipmapped_ = wantMipmap;
        if (image.isNull() || !window) return;
        QImage upload = image;
        if (auto* rhi = window->rhi()) {
            const int maxSize = rhi->resourceLimit(QRhi::TextureSizeMax);
            if (maxSize > 0 && (upload.width() > maxSize || upload.height() > maxSize)) {
                upload = upload.scaled(QSize(maxSize, maxSize), Qt::KeepAspectRatio,
                                       Qt::SmoothTransformation);
            }
        }
        const QQuickWindow::CreateTextureOptions opts =
            wantMipmap ? QQuickWindow::TextureHasMipmaps : QQuickWindow::CreateTextureOptions{};
        texture_.reset(window->createTextureFromImage(upload, opts));
        if (texture_) {
            texture_->setMipmapFiltering(wantMipmap ? QSGTexture::Linear : QSGTexture::None);
            if (gpuLedger) {
                PixelStorageFootprint footprint;
                footprint.addResource(texture_.get(),
                                      nominalTextureBytes(texture_->textureSize(), 4, 1, wantMipmap));
                gpuOwnership_.attach(gpuLedger, std::move(footprint));
            }
        }
    }

    bool available() const { return bool(texture_); }

    void place(QQuickWindow* window, size_t index, const QRectF& target, const QRectF& imageRect,
               QSGTexture::Filtering filtering) {
        auto*& node = nodes_[index];
        if (target.isEmpty() || !texture_) {
            delete node;
            node = nullptr;
            return;
        }
        if (!node) {
            node = window->createImageNode();
            node->setTexture(texture_.get());
            appendChildNode(node);
        }
        const qreal sx = texture_->textureSize().width() / imageRect.width();
        const qreal sy = texture_->textureSize().height() / imageRect.height();
        node->setFiltering(filtering);
        node->setRect(target);
        node->setSourceRect(QRectF((target.x() - imageRect.x()) * sx,
                                   (target.y() - imageRect.y()) * sy,
                                   target.width() * sx, target.height() * sy));
    }

private:
    void clear() {
        for (auto*& node : nodes_) {
            delete node;
            node = nullptr;
        }
        texture_.reset();
        gpuOwnership_ = {};
    }

    qint64 key_ = 0;
    bool mipmapped_ = false;
    std::unique_ptr<QSGTexture> texture_;
    PixelMemoryOwnership gpuOwnership_;
    std::array<QSGImageNode*, 4> nodes_{};
};

struct ViewportNode : QSGNode {
    ViewportNode() {
        appendChildNode(new TextureLayer);
        appendChildNode(new TextureLayer);
    }
    TextureLayer& overview() { return *static_cast<TextureLayer*>(firstChild()); }
    TextureLayer& detail() { return *static_cast<TextureLayer*>(lastChild()); }
};

} // namespace

PngViewportItem::PngViewportItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    viewport_.changed = [this] { update(); };
    connect(this, &PngViewportItem::previewChanged, this, &PngViewportItem::refreshViewport);
    connect(this, &PngViewportItem::rasterChanged, this, &PngViewportItem::refreshViewport);
    connect(this, &PngViewportItem::imageRectChanged, this, &PngViewportItem::refreshViewport);
    connect(this, &QQuickItem::windowChanged, this, &PngViewportItem::refreshViewport);
    connect(this, &QQuickItem::smoothChanged, this, [this] { update(); });
}

PngViewportItem::~PngViewportItem() {
    disconnect(this, &QQuickItem::windowChanged, this, &PngViewportItem::refreshViewport);
}

void PngViewportItem::releaseResources() {
    viewport_.setView({}, 0, 0);
}

void PngViewportItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) refreshViewport();
}

void PngViewportItem::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemVisibleHasChanged) refreshViewport();
}

void PngViewportItem::refreshViewport() {
    viewport_.setPixelLedger(raster_.pixelLedger.lock());
    viewport_.setSource(raster_);
    QRect region;
    double scale = 0;
    const QRectF target = boundingRect().intersected(imageRect_);
    if (isVisible() && window() && !raster_.isNull() && !target.isEmpty()) {
        const double sx = double(raster_.width()) / imageRect_.width();
        const double sy = double(raster_.height()) / imageRect_.height();
        region = QRectF((target.x() - imageRect_.x()) * sx, (target.y() - imageRect_.y()) * sy,
                        target.width() * sx, target.height() * sy).toAlignedRect();
        scale = window()->effectiveDevicePixelRatio() / sx;
    }
    viewport_.setView(region, scale, preview_.width());
    update();
}

QSGNode* PngViewportItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
    const QRectF target = imageRect_.intersected(boundingRect());
    if (!isVisible() || target.isEmpty()) {
        delete oldNode;
        return nullptr;
    }
    const auto ledger = raster_.pixelLedger.lock();
    const auto gpuLedger = ledger ? ledger->gpuResources() : nullptr;
    auto* node = oldNode ? static_cast<ViewportNode*>(oldNode) : new ViewportNode;
    node->overview().setImage(window(), preview_, smooth(), gpuLedger);
    const auto& detail = viewport_.detail();
    QRectF detailRect;
    const bool showDetail = !detail.image.isNull() && !raster_.isNull() &&
        imageRect_.width() * window()->effectiveDevicePixelRatio() > preview_.width();
    if (showDetail) {
        const qreal sx = imageRect_.width() / raster_.width();
        const qreal sy = imageRect_.height() / raster_.height();
        const auto& r = detail.region;
        detailRect = QRectF(imageRect_.x() + r.x() * sx, imageRect_.y() + r.y() * sy,
                            r.width() * sx, r.height() * sy);
        node->detail().setImage(window(), detail.image, smooth(), gpuLedger);
    } else {
        // Release the GPU detail texture immediately whenever zoomed back out to overview.
        node->detail().setImage(window(), {}, false, nullptr);
    }
    const QRectF patch = node->detail().available() ? detailRect.intersected(target) : QRectF{};
    const auto filter = smooth() ? QSGTexture::Linear : QSGTexture::Nearest;
    const auto detailFilter = qFuzzyCompare(imageRect_.width(), double(raster_.width()))
        ? QSGTexture::Nearest : filter;
    node->detail().place(window(), 0, patch, detailRect, detailFilter);
    // Cover the exposed areas with the overview. Drawing it behind a detail
    // patch would composite translucent pixels twice.
    std::array<QRectF, 4> overview{target, {}, {}, {}};
    if (!patch.isEmpty()) {
        overview = {QRectF(target.left(), target.top(), target.width(), patch.top() - target.top()),
                    QRectF(target.left(), patch.bottom(), target.width(), target.bottom() - patch.bottom()),
                    QRectF(target.left(), patch.top(), patch.left() - target.left(), patch.height()),
                    QRectF(patch.right(), patch.top(), target.right() - patch.right(), patch.height())};
    }
    for (size_t i = 0; i < overview.size(); ++i)
        node->overview().place(window(), i, overview[i], imageRect_, filter);
    return node;
}

} // namespace mvpview
