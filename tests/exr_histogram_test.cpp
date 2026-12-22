#include "io/jxl_exr_decoder.h"

#include <OpenEXR/ImfChannelList.h>
#include <OpenEXR/ImfFrameBuffer.h>
#include <OpenEXR/ImfHeader.h>
#include <OpenEXR/ImfOutputFile.h>
#include <OpenEXR/ImfStringAttribute.h>
#include <OpenEXR/ImfTiledOutputFile.h>

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#include <array>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace Exr = OPENEXR_IMF_NAMESPACE;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void writeFixture(const QString& path, bool tiled) {
    const IMATH_NAMESPACE::Box2i display({-9, 0}, {20, 60});
    const IMATH_NAMESPACE::Box2i data({-7, 4}, {-3, 46});
    Exr::Header header(display, data);
    header.channels().insert("beauty.R", Exr::Channel(Exr::FLOAT));
    header.channels().insert("beauty.G", Exr::Channel(Exr::UINT));
    header.channels().insert("beauty.B", Exr::Channel(Exr::FLOAT));
    header.insert("colorInteropID", Exr::StringAttribute("data"));

    constexpr unsigned int large = 4'000'000'007;
    constexpr int height = 43;
    constexpr std::array values{-2.0f, -0.125f, 0.25f, 4.0f, 15.0f};
    std::vector<float> red(height * values.size());
    std::vector<unsigned int> green(red.size(), large);
    std::vector<float> blue(red.size(), std::numeric_limits<float>::quiet_NaN());
    for (size_t i = 0; i < red.size(); ++i) red[i] = values[i % values.size()];
    Exr::FrameBuffer buffer;
    buffer.insert("beauty.R", Exr::Slice::Make(Exr::FLOAT, red.data(), data));
    buffer.insert("beauty.G", Exr::Slice::Make(Exr::UINT, green.data(), data));
    buffer.insert("beauty.B", Exr::Slice::Make(Exr::FLOAT, blue.data(), data));
    const auto name = QFile::encodeName(path);
    if (tiled) {
        header.setTileDescription(Exr::TileDescription(3, 20));
        Exr::TiledOutputFile file(name.constData(), header, 0);
        file.setFrameBuffer(buffer);
        file.writeTiles(0, file.numXTiles() - 1, 0, file.numYTiles() - 1);
    } else {
        Exr::OutputFile file(name.constData(), header, 0);
        file.setFrameBuffer(buffer);
        file.writePixels(height);
    }
}

void checkFixture(const QString& path, bool tiled) {
    writeFixture(path, tiled);
    const auto histogram = mvpview::JxlExrDecoder::analyzeExr(path, [] { return false; });
    const auto& red = histogram.channels[1];
    require(red.minimum == -2.0 && red.maximum == 15.0 && red.median == 0.25,
            "stored EXR float values must be preserved");
    require(red.sampleCount == 215 && std::accumulate(red.bins.cbegin(), red.bins.cend(), quint64{0}) == 215,
            "count exactly the stored pixels without display padding");
    require(histogram.channels[2].maximum == 4'000'000'007.0, "preserve exact unsigned samples");
    require(histogram.channels[0].sampleCount == 0 && histogram.channels[3].sampleCount == 0,
            "data channels have no luminance, and non-finite samples are excluded");
    require(red.axisMinimum == -2.0 && red.axisMaximum == 15.0,
            "the selected channel retains its range in a mixed-type file");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir directory;
        require(directory.isValid(), "create fixture directory");
        checkFixture(directory.filePath(QStringLiteral("scanline.exr")), false);
        checkFixture(directory.filePath(QStringLiteral("tiled.exr")), true);
    } catch (const std::exception& error) {
        qCritical("%s", error.what());
        return 1;
    }
    return 0;
}
