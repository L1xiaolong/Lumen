#pragma once

#include "io/image_decoder.h"

#include <QByteArrayView>
#include <QStringList>

class QImageReader;

namespace mvpview {

class QtImageDecoder final : public IImageDecoder {
  public:
    [[nodiscard]] static bool autoOrientationEnabled();
    [[nodiscard]] static bool preserveHighBitDepth();
    [[nodiscard]] static QStringList supportedSuffixes();
    [[nodiscard]] static bool isDisabledFormat(QByteArrayView format);
    [[nodiscard]] static bool seekFrame(QImageReader& reader, int index,
                                        const DecodeRequest& request);
    static void setAutoOrientationEnabled(bool enabled);
    static void setPreserveHighBitDepth(bool enabled);

    [[nodiscard]] QString cacheIdentity() const override;
    [[nodiscard]] bool canDecode(const QString& path) const override;
    [[nodiscard]] DecodeResult decode(const DecodeRequest& request) const override;
};

} // namespace mvpview
