#include "core/bayer_image_renderer.h"
#include "core/pixel_memory_ledger.h"
#include "core/png_raster.h"
#include "render/bayer_render_parameters.h"
#include "render/raster_viewport.h"
#include "render/yuv_render_parameters.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>

#include <atomic>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testBayerUniformData() {
    RawImageParameters params;
    params.format = RawPixelFormat::Raw16;
    params.size = QSize(4000, 3000);
    params.validBitsOverride = 14;
    params.bayerPattern = BayerPattern::RGGB;
    params.blackLevel = 256;
    params.whiteLevel = 16383;
    params.channelBlackOffsets = {0, 1, 0, 1};
    params.demosaic = true;

    const auto uboR8 = makeBayerRenderUniformData(params, BayerRaw16Storage::BytePairsR8);
    const auto uboR16 = makeBayerRenderUniformData(params, BayerRaw16Storage::NormalizedR16);
    const auto uboRG8 = makeBayerRenderUniformData(params, BayerRaw16Storage::BytePairsRG8);
    require(uboR8.size() == 48, "Bayer UBO must be 48 floats (192 bytes)");
    require(std::abs(uboR8[0] - 4000.0F) < 1e-4F && std::abs(uboR8[1] - 3000.0F) < 1e-4F,
            "Bayer UBO dimensions must match");
    require(std::abs(uboR8[3] - 2.0F) < 1e-4F, "BytePairsR8 storage code == 2");
    require(std::abs(uboR16[3] - 3.0F) < 1e-4F, "NormalizedR16 storage code == 3");
    require(std::abs(uboRG8[3] - 4.0F) < 1e-4F, "BytePairsRG8 storage code == 4");
    require(std::abs(uboR8[7] - 14.0F) < 1e-4F, "validBits == 14");
    require(std::abs(uboR8[15] - 1.0F) < 1e-4F, "demosaic display mode == 1");
    require(std::abs(uboR8[44] - 0.0F) < 1e-4F && std::abs(uboR8[45] - 1.0F) < 1e-4F &&
                std::abs(uboR8[46] - 0.0F) < 1e-4F && std::abs(uboR8[47] - 1.0F) < 1e-4F,
            "channelBlackOffsets must be packed at offset 176 (floats 44..47)");

    // Guard against blackLevel >= whiteLevel division by zero in shader
    RawImageParameters degenerate = params;
    degenerate.blackLevel = 1000;
    degenerate.whiteLevel = 500;
    const auto safeUbo = makeBayerRenderUniformData(degenerate, BayerRaw16Storage::NormalizedR16);
    require(safeUbo[9] > safeUbo[8], "whiteLevel fallback must exceed blackLevel");

    // Verify per-channel black offset validation and cacheKey isolation
    require(params.hasChannelBlackOffsets(), "hasChannelBlackOffsets must report non-zero offsets");
    require(params.hasValidDisplayTransform(), "valid per-channel black offsets must validate");
    RawImageParameters uniformParams = params;
    uniformParams.channelBlackOffsets = {0, 0, 0, 0};
    require(!uniformParams.hasChannelBlackOffsets(), "zero offsets must report false");
    require(params.cacheKey() != uniformParams.cacheKey(),
            "cacheKey must distinguish non-zero channelBlackOffsets");

    // Verify CPU Bayer renderer and pixel evaluator apply identical per-site black offsets
    RawImageParameters blackTest;
    blackTest.size = QSize(4, 4);
    blackTest.format = RawPixelFormat::Raw16;
    blackTest.rowStride = 8;
    blackTest.validBitsOverride = 14;
    blackTest.bayerPattern = BayerPattern::RGGB;
    blackTest.blackLevel = 100;
    blackTest.whiteLevel = 1100;
    blackTest.channelBlackOffsets = {0, 100, 200, 300}; // [R=100, G1=200, G2=300, B=400]
    blackTest.demosaic = true;
    QByteArray plane(4 * 8, Qt::Uninitialized);
    auto* samples = reinterpret_cast<quint16*>(plane.data());
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const auto site = static_cast<std::size_t>(((y & 1) << 1) | (x & 1));
            samples[y * 4 + x] = static_cast<quint16>(blackTest.blackLevel + blackTest.channelBlackOffsets[site]);
        }
    }
    const QImage blackImg = renderBayerImage(plane, blackTest);
    require(!blackImg.isNull() && blackImg.pixelColor(1, 1) == QColor(0, 0, 0),
            "renderBayerImage must subtract per-site black offsets to pure black");
    auto set = std::make_shared<PlaneBufferSet>();
    set->storage = plane;
    set->planes = {{0, 8, plane.size()}};
    ImageFrame frame;
    frame.rawParameters = blackTest;
    frame.storage = std::shared_ptr<const PlaneBufferSet>(set);
    const RawPlaneAccessor accessor(frame);
    const auto eval = evaluateBayerPixel(accessor, blackTest, QPoint(1, 1));
    require(eval.displayBytes == std::array<int, 3>{0, 0, 0},
            "evaluateBayerPixel must subtract per-site black offsets to pure black");
}

void testYuvUniformData() {
    RawImageParameters params;
    params.format = RawPixelFormat::NV12;
    params.size = QSize(1920, 1080);
    params.yuvMatrix = YuvMatrix::BT709;
    params.range = QuantizationRange::Limited;

    const auto ubo = makeYuvRenderUniformData(params);
    require(ubo.size() == 28, "YUV UBO must be 28 floats (112 bytes)");
    require(std::abs(ubo[0] - 1.5748F) < 1e-4F, "BT.709 Cr->R coefficient");
    require(ubo[4] > 0.0F && ubo[5] < 1.0F, "Limited range luma offset/span");
    require(std::abs(ubo[25] - 1920.0F) < 1e-4F && std::abs(ubo[26] - 1080.0F) < 1e-4F,
            "YUV dimensions in UBO");

    params.format = RawPixelFormat::P010;
    params.msbAligned = true;
    params.range = QuantizationRange::Full;
    const auto p010 = makeYuvRenderUniformData(params);
    require(std::abs(p010[4]) < 1e-6F, "Full range luma offset == 0");
    require(p010[5] > 0.99F, "P010 MSB full range scale ~1.0");
}

void testRasterViewportLifecycleAndLedger() {
    auto ledger = std::make_shared<PixelMemoryLedger>();
    QImage backing(2048, 2048, QImage::Format_RGBA8888);
    backing.fill(QColor(40, 80, 120));

    PngRaster raster;
    raster.image = backing;

    RasterViewport viewport;
    viewport.setPixelLedger(ledger);
    std::atomic<bool> ready{false};
    viewport.changed = [&] { ready.store(true); };
    viewport.setSource(raster);
    viewport.setView(QRect(200, 200, 800, 600), 1.0, 512);

    QElapsedTimer timer;
    timer.start();
    while (!ready.load() && timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }

    require(!viewport.detail().image.isNull(), "zoomed-in RasterViewport must decode detail");
    require(ledger->bytes() == viewport.detail().image.sizeInBytes(),
            "PixelMemoryLedger must track detail_ bytes");

    // Zooming back out to overview must release detail_ and ledger bytes immediately (OPT-070/072)
    viewport.setView(QRect(0, 0, 2048, 2048), 0.2, 512);
    require(viewport.detail().image.isNull(), "zoom-out must release detail_ immediately");
    require(ledger->bytes() == 0, "PixelMemoryLedger must return to 0 on zoom-out");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        testBayerUniformData();
        testYuvUniformData();
        testRasterViewportLifecycleAndLedger();
        std::cout << "render_unit_test: ALL PASSED\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "render_unit_test FAILED: " << e.what() << "\n";
        return 1;
    }
}
