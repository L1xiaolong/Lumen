#pragma once

#include "core/bayer_image_renderer.h"
#include "io/image_decoder.h"

#include <optional>

namespace mvpview {

class RawImageDecoder final : public IImageDecoder {
  public:
    [[nodiscard]] QString cacheIdentity() const override;
    [[nodiscard]] bool canDecode(const QString& path) const override;
    [[nodiscard]] DecodeResult decode(const DecodeRequest& request) const override;

    [[nodiscard]] static bool isRockchipRaw(const QString& path);
    [[nodiscard]] static std::optional<RawImageParameters> rockchipParameters(const QString& path);
    static void applyRockchipProcessing(RawImageParameters& layout, const RawImageParameters& processing);
    using RockchipTransform = std::function<QByteArray(const QByteArray&, const RawImageParameters&,
                                                       RawImageParameters&)>;
    [[nodiscard]] static QString rewriteRockchipRaw(const QString& path, std::optional<QSize> resize,
                                                    const RockchipTransform& transform);
    [[nodiscard]] static std::optional<quint16> bayerValueAt(const ImageFrame& frame, int x, int y);
    [[nodiscard]] static QString pixelDescription(const ImageFrame& frame, int x, int y);
};

} // namespace mvpview
