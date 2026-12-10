#pragma once

#include <QImage>
#include <QQuickImageProvider>

namespace mvpview {

class ImageLoader;

// Cross-platform image provider for QML thumbnails. The URL contains only an encoded local path;
// decoding and RAW/YUV parameter inference stay in the existing IO layer.
class ThumbnailImageProvider final : public QQuickAsyncImageProvider {
  public:
    explicit ThumbnailImageProvider(ImageLoader* loader);

    QQuickImageResponse* requestImageResponse(const QString& id,
                                              const QSize& requestedSize) override;
    // Synchronous compatibility helper for callers that need an immediate image.
    QImage requestImage(const QString& id, QSize* size,
                        const QSize& requestedSize) override;
    [[nodiscard]] static QSize bucketedSize(const QSize& requestedSize);

  private:
    ImageLoader* loader_ = nullptr;
};

} // namespace mvpview
