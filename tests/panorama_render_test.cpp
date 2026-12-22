#include "io/panorama_source.h"
#include "render/panorama_canvas.h"

#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QLockFile>
#include <QQuickGraphicsConfiguration>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <rhi/qrhi.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class RenderScene {
public:
    explicit RenderScene(QSize pixelSize) : size_(pixelSize), window_(&control_) {
        window_.resize(size_);
        QQuickGraphicsConfiguration configuration;
#if defined(Q_OS_WIN)
        configuration.setPreferSoftwareDevice(qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND"));
#endif
        configuration.setAutomaticPipelineCache(false);
        window_.setGraphicsConfiguration(configuration);
        require(control_.initialize(), "Qt Quick could not initialize a graphics backend");
        backend_ = control_.rhi();
        require(backend_ != nullptr, "Qt Quick did not supply a QRhi");

        color_.reset(backend_->newTexture(QRhiTexture::RGBA8, size_, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        depth_.reset(backend_->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size_, 1));
        require(color_->create() && depth_->create(), "could not allocate offscreen buffers");

        QRhiTextureRenderTargetDescription description{QRhiColorAttachment(color_.get())};
        description.setDepthStencilBuffer(depth_.get());
        target_.reset(backend_->newTextureRenderTarget(description));
        pass_.reset(target_->newCompatibleRenderPassDescriptor());
        target_->setRenderPassDescriptor(pass_.get());
        require(target_->create(), "could not create offscreen render target");
        window_.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target_.get()));
    }

    ~RenderScene() {
        window_.setRenderTarget({});
    }

    QQuickItem* contentItem() const { return window_.contentItem(); }
    const char* backendName() const { return backend_->backendName(); }

    QColor pixelAt(double horizontal) {
        control_.polishItems();
        control_.beginFrame();
        auto* commandBuffer = control_.commandBuffer();
        require(commandBuffer != nullptr, "could not begin an offscreen frame");
        control_.sync();
        control_.render();

        QRhiReadbackResult readback;
        auto* batch = backend_->nextResourceUpdateBatch();
        batch->readBackTexture(color_.get(), &readback);
        commandBuffer->resourceUpdate(batch);
        control_.endFrame();

        require(readback.pixelSize == size_ &&
                readback.data.size() == qsizetype(size_.width()) * size_.height() * 4,
                "offscreen frame could not be read back");
        const QImage pixels(reinterpret_cast<const uchar*>(readback.data.constData()),
                            size_.width(), size_.height(), QImage::Format_RGBA8888);
        return pixels.pixelColor(qRound(horizontal * (size_.width() - 1)), size_.height() / 2);
    }

private:
    QSize size_;
    QQuickRenderControl control_;
    QQuickWindow window_;
    QRhi* backend_ = nullptr;
    std::unique_ptr<QRhiTexture> color_;
    std::unique_ptr<QRhiRenderBuffer> depth_;
    std::unique_ptr<QRhiRenderPassDescriptor> pass_;
    std::unique_ptr<QRhiTextureRenderTarget> target_;
};

bool nearColor(QColor actual, QColor expected) {
    constexpr int tolerance = 12;
    return qAbs(actual.red() - expected.red()) <= tolerance &&
           qAbs(actual.green() - expected.green()) <= tolerance &&
           qAbs(actual.blue() - expected.blue()) <= tolerance;
}

bool waitForColor(RenderScene& scene, const PanoramaCanvas& canvas, QColor expected,
                  double horizontal = 0.5) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 6500) {
        QCoreApplication::processEvents();
        if (!canvas.errorText().isEmpty())
            throw std::runtime_error(canvas.errorText().toStdString());
        if (nearColor(scene.pixelAt(horizontal), expected)) return true;
        QThread::msleep(16);
    }
    return false;
}

void verifyRender(const QString& fixtureDirectory) {
    const QColor west(24, 54, 214);
    const QColor east(26, 210, 48);
    const QColor seam(222, 106, 24);
    const QColor north(216, 219, 32);
    const QColor south(24, 195, 212);
    const QColor previewColor(228, 38, 142);
    const QString path = fixtureDirectory + QStringLiteral("/panorama.jpg");
    QImage source(1536, 768, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
        if (y < source.height() / 8 || y >= source.height() * 7 / 8) {
            std::fill_n(row, source.width(), (y < source.height() / 8 ? north : south).rgb());
            continue;
        }
        std::fill_n(row, source.width() / 2, west.rgb());
        std::fill_n(row + source.width() / 2, source.width() / 2, east.rgb());
        std::fill_n(row, source.width() / 24, seam.rgb());
        std::fill_n(row + source.width() * 23 / 24, source.width() / 24, seam.rgb());
    }
    require(source.save(path, "JPEG", 94), "could not write render fixture");

    auto info = probePanorama(path);
    require(info.canPreview, "render fixture was not accepted");
    info.initialHeading = 60;
    info.initialHorizontalFov = 22;

    const auto cache = panoramaCacheDirectory(path);
    require(!cache.isEmpty(), "could not identify the test cache");
    const auto cleanup = qScopeGuard([&] { QDir(cache).removeRecursively(); });
    QImage fallback(256, 128, QImage::Format_RGBA8888);
    fallback.fill(previewColor);
    // Polar longitudes converge into one point, so the shader may need the low
    // resolution image there. Give the base image the actual polar colors.
    for (int y = 0; y < fallback.height(); ++y) {
        if (y >= fallback.height() / 8 && y < fallback.height() * 7 / 8) continue;
        for (int x = 0; x < fallback.width(); ++x)
            fallback.setPixelColor(x, y, y < fallback.height() / 8 ? north : south);
    }
    savePanoramaPreview(cache, fallback);
    require(!readPanoramaPreview(cache).isNull(), "could not write preview fixture");

    const QSize frameSize(256, 144);
    RenderScene scene(frameSize);
    PanoramaCanvas canvas(scene.contentItem());
    canvas.setSize(frameSize);

    // Hold the import lock for the first open so the fallback and the
    // atlas are checked independently, regardless of worker timing.
    QLockFile importLock(cache + QStringLiteral(".lock"));
    require(importLock.tryLock(0), "could not reserve the test cache");
    canvas.open(path, info);
    require(waitForColor(scene, canvas, previewColor), "rendered frame did not show the base panorama");
    importLock.unlock();

    canvas.open(path, info);
    require(waitForColor(scene, canvas, east), "visible atlas tile did not replace the preview");
    canvas.turn(-90, 0);
    require(waitForColor(scene, canvas, west), "panning did not render the opposite atlas tile");

    canvas.resetView();
    canvas.turn(-27, 0);  // Move the center to about +20°.
    require(waitForColor(scene, canvas, east, 0.1), "narrow FOV did not show the expected left edge");
    const double originalVertical = canvas.verticalFieldOfView();
    canvas.setFieldOfView(76);
    require(qAbs(canvas.verticalFieldOfView() - originalVertical) < 0.001,
            "setting horizontal FOV changed the initial vertical FOV");
    require(waitForColor(scene, canvas, west, 0.1), "wider FOV did not reveal the western region");
    require(waitForColor(scene, canvas, east), "changing FOV moved the center direction");
    const QPointF topCenter(frameSize.width() / 2.0, 0);
    canvas.inspectPixel(topCenter);
    const auto originalTop = canvas.navigationRectangles().first().toRectF().top();
    canvas.setVerticalFieldOfView(100);
    require(qAbs(canvas.fieldOfView() - 76) < 0.001, "setting vertical FOV changed horizontal FOV");
    require(canvas.navigationRectangles().first().toRectF().top() < originalTop,
            "vertical FOV did not expand the navigation viewport");
    auto waitForPixel = [&](const QString& expected) {
        QElapsedTimer timer;
        timer.start();
        while (!canvas.pixelReadout().startsWith(expected) && timer.elapsed() < 2500) {
            QCoreApplication::processEvents();
            QThread::msleep(5);
        }
        return canvas.pixelReadout().startsWith(expected);
    };
    canvas.lookAtSource(0.5, 0.5);
    require(waitForPixel(QStringLiteral("(768,170) RGB(")), "hover did not read the original tile at the projected position");
    canvas.setFieldOfView(85);
    require(qAbs(canvas.verticalFieldOfView() - 100) < 0.001,
            "setting horizontal FOV overwrote the custom vertical FOV");
    canvas.clearPixelInspection();
    require(canvas.pixelReadout().isEmpty(), "hover readout was not cleared");

    canvas.resetView();
    canvas.turn(80, 0);  // Approach +180° from the east before crossing to the west.
    require(waitForColor(scene, canvas, seam, 0.2) && waitForColor(scene, canvas, seam, 0.8),
            "adjacent atlas tiles did not cover the longitude seam");
    require(canvas.navigationRectangles().size() == 2, "navigation did not split at the seam");
    canvas.turn(4, 0);
    require(waitForColor(scene, canvas, seam), "heading did not wrap past +180°");

    canvas.resetView();
    canvas.turn(0, 70);
    require(waitForColor(scene, canvas, north), "north pole did not render");
    require(canvas.navigationRectangles().first().toRectF().top() == 0 &&
            canvas.navigationRectangles().first().toRectF().width() == 1,
            "navigation did not include the north pole");
    canvas.turn(0, -140);
    require(waitForColor(scene, canvas, south), "south pole did not render");
    canvas.open({}, {});
    std::cout << "Panorama fallback, atlas, FOV, longitude seam, and poles on " << scene.backendName() << '\n';
}

} // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("LumenTests"));
    QCoreApplication::setApplicationName(QStringLiteral("PanoramaRender"));
#if defined(Q_OS_WIN)
    if (qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
#endif
    QTimer::singleShot(0, &app, [&app] {
        try {
            QTemporaryDir directory;
            require(directory.isValid(), "could not allocate test fixture directory");
            verifyRender(directory.path());
            app.exit(0);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            app.exit(1);
        }
    });
    return app.exec();
}
