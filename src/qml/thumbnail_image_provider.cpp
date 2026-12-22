#include "qml/thumbnail_image_provider.h"
#include "qml/accounted_texture_factory.h"

#include "core/raw_image_parameters.h"
#include "diagnostics/diagnostics.h"
#include "io/image_decoder.h"
#include "io/image_loader.h"

#include <QColorSpace>
#include <QEventLoop>
#include <QFileInfo>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMutexLocker>
#include <QPainter>
#include <QPointer>
#include <QQuickTextureFactory>
#include <QSettings>
#include <QStyleHints>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

namespace mvpview {
namespace {
bool useDarkPlaceholder(const QUrlQuery& query) {
    const QString requested = query.queryItemValue(QStringLiteral("theme")).trimmed().toLower();
    if (requested == QStringLiteral("dark")) return true;
    if (requested == QStringLiteral("light")) return false;
    const QString theme = QSettings().value(QStringLiteral("ui/theme"), QStringLiteral("system"))
                              .toString().trimmed().toLower();
    if (theme == QStringLiteral("dark")) return true;
    if (theme == QStringLiteral("light")) return false;
    if (const auto* hints = QGuiApplication::styleHints())
        return hints->colorScheme() == Qt::ColorScheme::Dark;
    return false;
}

QImage placeholder(const QString& text, const QSize& size, bool darkTheme) {
    QImage image(size.expandedTo(QSize(160, 120)), QImage::Format_RGBA8888);
    image.fill(QColor(darkTheme ? QStringLiteral("#25272C") : QStringLiteral("#E8EBEB")));
    QPainter painter(&image);
    painter.setPen(QColor(darkTheme ? QStringLiteral("#A8B0BA") : QStringLiteral("#69747D")));
    painter.drawText(image.rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap,
                     text);
    return image;
}

QImage roundThumbnail(const QImage& image, const QSizeF& frameSize, qreal cornerRadius,
                      bool fill = false) {
    const QSizeF imageSize(image.size());
    const qreal horizontalScale = imageSize.width() / frameSize.width();
    const qreal verticalScale = imageSize.height() / frameSize.height();
    const qreal sourceScale = fill ? qMin(horizontalScale, verticalScale)
                                   : qMax(horizontalScale, verticalScale);
    // In fill mode, round the centered crop so the displayed corners retain their mask.
    const QSizeF cropSize = fill ? frameSize * sourceScale : imageSize;
    const QRectF crop(QPointF((imageSize.width() - cropSize.width()) / 2.0,
                              (imageSize.height() - cropSize.height()) / 2.0), cropSize);
    const qreal outputScale = qMax(1.0, sourceScale);
    const QSize outputSize = (cropSize * (outputScale / sourceScale)).toSize().expandedTo(QSize(1, 1));
    QImage rounded(outputSize, QImage::Format_ARGB32_Premultiplied);
    if (rounded.isNull()) return image;
    rounded.setColorSpace(image.colorSpace());
    rounded.fill(Qt::transparent);

    const qreal radius = qMin(cornerRadius * outputScale, qMin(rounded.width(), rounded.height()) / 2.0);
    const QRectF bounds(rounded.rect());
    QPainter painter(&rounded);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);
    painter.drawRoundedRect(bounds, radius, radius);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.drawImage(bounds, image, crop);
    painter.end();
    return rounded;
}

class ThumbnailImageResponse final : public QQuickImageResponse {
  public:
    ThumbnailImageResponse(ImageLoader* loader, QString id, QSize requestedSize)
        : loader_(loader), id_(std::move(id)), requestedSize_(requestedSize) {
        // Qt creates responses on its image-reader thread, but the loader and
        // callbacks run on the GUI thread. Keep deletion on that same thread:
        // QPointer alone cannot protect a GUI callback from concurrent deletion.
        if (loader) {
            moveToThread(loader->thread());
            QMetaObject::invokeMethod(this, [this] { start(); }, Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(this, [this] { finish(); }, Qt::QueuedConnection);
        }
    }

    QQuickTextureFactory* textureFactory() const override {
        const QMutexLocker lock(&mutex_);
        return AccountedTextureFactory::create(image_, imageOwnership_.ledger());
    }

    void cancel() override {
        cancelled_.store(true, std::memory_order_relaxed);
        {
            // Qt can cancel on its image-loading thread. Signal the shared decode
            // context now, rather than waiting for the next GUI event-loop turn.
            const QMutexLocker lock(&mutex_);
            handle_.cancel();
        }
        QMetaObject::invokeMethod(this, [this] { finish(); }, Qt::QueuedConnection);
    }

    [[nodiscard]] QImage image() const {
        const QMutexLocker lock(&mutex_);
        return image_;
    }

  private:
    void start() {
        if (cancelled_.load(std::memory_order_relaxed)) { finish(); return; }
        if (!loader_) { finish(); return; }
        const QString path = QUrl::fromPercentEncoding(
            id_.section(QLatin1Char('?'), 0, 0).toUtf8());
        const QUrlQuery query(id_.section(QLatin1Char('?'), 1));
        std::optional<RawImageParameters> parameters = loader_->rawParameters(path);
        const QPointer<ThumbnailImageResponse> self(this);
        const QString purposeValue = query.queryItemValue(QStringLiteral("purpose"));
        const bool galleryFull = purposeValue == QStringLiteral("gallery-full");
        const bool navigation = purposeValue == QStringLiteral("navigation");
        std::optional<int> navigationFrame;
        if (navigation) {
            bool hasFrameIndex = false;
            const int frameIndex = query.queryItemValue(QStringLiteral("frame")).toInt(&hasFrameIndex);
            if (hasFrameIndex && frameIndex >= 0) navigationFrame = frameIndex;
        }
        const bool galleryThumbnail = purposeValue == QStringLiteral("gallery-thumbnail");
        const bool galleryPreview = purposeValue == QStringLiteral("gallery");
        const LoadCategory category = galleryFull || galleryPreview || galleryThumbnail
                                          ? LoadCategory::Interactive
                                          : query.queryItemValue(QStringLiteral("priority")) == QStringLiteral("near")
                                                ? LoadCategory::NearViewport
                                                : LoadCategory::VisibleThumbnail;
        const DecodePurpose purpose = galleryFull
                                          ? DecodePurpose::Full
                                          : galleryPreview || navigationFrame ? DecodePurpose::Preview
                                                           : DecodePurpose::Thumbnail;
        DecodeRequest request{path, purpose, requestedSize_, parameters, navigationFrame};
        request.requireDisplayImage = galleryFull || galleryPreview;
        auto handle = loader_->request(
            ++requestCounter_, std::move(request),
            [self](quint64, const DecodeResult& result) {
                if (!self) return;
                // Queue completion so the engine cannot reclaim the response inside a loader callback.
                // Publish the handle and leave start() before emitting finished:
                // the engine can reclaim the response as soon as it receives it.
                QMetaObject::invokeMethod(self, [self, result] {
                    if (self) self->complete(result);
                }, Qt::QueuedConnection);
            },
            RequestOptions{category, 0, navigation ? QStringLiteral("qml-navigation") : QStringLiteral("qml-thumbnail"),
                           !navigation && !galleryThumbnail && !galleryPreview && !galleryFull});
        const QMutexLocker lock(&mutex_);
        handle_ = std::move(handle);
        // Cancellation may have arrived between start()'s first check and attaching
        // the handle. Reconcile it without leaving an unowned shared consumer.
        if (cancelled_.load(std::memory_order_relaxed)) handle_.cancel();
    }

    void complete(const DecodeResult& result) {
        if (finished_ || cancelled_.load(std::memory_order_relaxed)) return;
        QImage image;
        if (result.frame && result.frame->qImage()) image = *result.frame->qImage();
        if (!image.isNull() && !firstReadyLogged_.exchange(true)) {
            // The first decoded thumbnail marks the end of the perceived startup path:
            // click, window, first frame, folder content, first image on screen.
            mvpview::diagnostics::event(mvpview::diagnostics::Level::Info, mvpview::diagnostics::decode(),
                QStringLiteral("thumbnail.first_ready"), mvpview::diagnostics::startupContext(), true);
        }
        const QUrlQuery query(id_.section(QLatin1Char('?'), 1));
        if (image.isNull()) {
            image = placeholder(
                result.rawParametersRequired
                    ? result.error
                    : QCoreApplication::translate("ThumbnailImageProvider", "Preview unavailable"),
                requestedSize_, useDarkPlaceholder(query));
        }
        const QString shape = query.queryItemValue(QStringLiteral("shape"));
        if (shape == QStringLiteral("list")) {
            image = roundThumbnail(image, QSizeF(18, 18), 2.0);
        } else if (shape.startsWith(QStringLiteral("grid"))) {
            image = roundThumbnail(image, QSizeF(160, 120), 4.0, shape.endsWith(QStringLiteral("-fill")));
        } else if (shape.startsWith(QStringLiteral("strip"))) {
            image = roundThumbnail(image, QSizeF(114, 72), 4.0, shape.endsWith(QStringLiteral("-fill")));
        }
        {
            const QMutexLocker lock(&mutex_);
            image_ = std::move(image);
            if (loader_) imageOwnership_ = loader_->accountImagePixels(image_);
        }
        finish(); // Final access to this response; finished() permits its destruction.
    }

    void finish() { if (!finished_) { finished_ = true; emit finished(); } }
    bool finished_ = false;
    QPointer<ImageLoader> loader_;
    QString id_;
    QSize requestedSize_;
    LoadHandle handle_;
    mutable QMutex mutex_;
    QImage image_;
    PixelMemoryOwnership imageOwnership_;
    std::atomic_bool cancelled_{false};
    inline static std::atomic<quint64> requestCounter_{0};
    inline static std::atomic_bool firstReadyLogged_{false};
};
} // namespace

ThumbnailImageProvider::ThumbnailImageProvider(ImageLoader* loader) : loader_(loader) {}

QQuickImageResponse* ThumbnailImageProvider::requestImageResponse(const QString& id,
                                                                  const QSize& requestedSize) {
    const QUrlQuery query(id.section(QLatin1Char('?'), 1));
    const QString purposeValue = query.queryItemValue(QStringLiteral("purpose"));
    const bool galleryFull = purposeValue == QStringLiteral("gallery-full");
    const bool galleryPreview = purposeValue == QStringLiteral("gallery");
    const QSize target = galleryFull
                             ? QSize{}
                             : galleryPreview ? requestedSize.boundedTo(QSize(2048, 2048))
                                              : bucketedSize(requestedSize);
    return new ThumbnailImageResponse(loader_, id, target);
}

QImage ThumbnailImageProvider::requestImage(const QString& id, QSize* size,
                                            const QSize& requestedSize) {
    auto* response = static_cast<ThumbnailImageResponse*>(requestImageResponse(id, requestedSize));
    QEventLoop loop;
    QObject::connect(response, &QQuickImageResponse::finished, &loop, &QEventLoop::quit);
    loop.exec();
    QImage image = response->image();
    if (size) *size = image.size();
    response->deleteLater(); // Response lifetime belongs to the loader's thread.
    return image;
}

QSize ThumbnailImageProvider::bucketedSize(const QSize& requestedSize) {
    const QSize fallback(256, 256);
    const int edge = qMax(requestedSize.isValid() ? qMax(requestedSize.width(), requestedSize.height())
                                                   : fallback.width(),
                          1);
    for (const int bucket : {128, 256, 384, 512}) {
        if (edge <= bucket) return {bucket, bucket};
    }
    return {512, 512};
}
} // namespace mvpview
