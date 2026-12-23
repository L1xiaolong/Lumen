#include "io/default_image_decoder.h"
#include "io/image_loader.h"

#include <QCoreApplication>
#include <QDebug>
#include <QEventLoop>
#include <QTimer>

using namespace mvpview;

namespace {

DecodeResult load(ImageLoader& loader, DecodeRequest request) {
    DecodeResult result{{}, QStringLiteral("RAW load timed out")};
    bool completed = false;
    QEventLoop loop;
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    const auto handle = loader.request(1, std::move(request), [&](quint64, const DecodeResult& decoded) {
        result = decoded;
        completed = true;
        loop.quit();
    });
    if (!completed) loop.exec();
    handle.cancel();
    return result;
}

bool verifyCalibration(const QString& path) {
    const auto decoder = createDefaultImageDecoder();
    const auto reference = decoder->decode({path, DecodePurpose::Full});
    if (!reference.frame || !reference.frame->rawParameters) {
        qWarning() << path << "Direct RAW decode did not return sensor parameters" << reference.error;
        return false;
    }

    ImageLoader loader(decoder);
    const auto preview = load(loader, {path, DecodePurpose::Preview, {512, 512}});
    if (!preview.frame || !loader.rawParameters(path)) {
        qWarning() << path << "RAW preview did not register sensor defaults" << preview.error;
        return false;
    }

    const auto full = load(loader, {path, DecodePurpose::Full});
    const auto& expected = *reference.frame->rawParameters;
    if (!full.frame || !full.frame->rawParameters || full.frame->rawParameters->blackLevel != expected.blackLevel ||
        full.frame->rawParameters->channelBlackOffsets != expected.channelBlackOffsets) {
        qWarning() << path << "Full RAW decode after preview did not use the unpacked black levels" << full.error;
        return false;
    }

    auto edited = *full.frame->rawParameters;
    edited.blackLevel += 64;
    loader.setRawParameters(path, edited);
    const auto editedFull = load(loader, {path, DecodePurpose::Full});
    if (!editedFull.frame || !editedFull.frame->rawParameters ||
        editedFull.frame->rawParameters->blackLevel != edited.blackLevel) {
        qWarning() << path << "Full RAW decode did not preserve an explicit black-level edit" << editedFull.error;
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto paths = app.arguments().mid(1);
    bool passed = !paths.isEmpty();
    for (const auto& path : paths)
        passed = verifyCalibration(path) && passed;
    return passed ? 0 : 1;
}
