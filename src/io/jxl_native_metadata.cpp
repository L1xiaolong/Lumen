#include "io/jxl_native_metadata.h"

#include <jxl/decode.h>

#include <QCoreApplication>
#include <QFile>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>

namespace mvpview {
namespace {

using Property = ImageMetadata::Property;
using Group = ImageMetadata::PropertyGroup;
constexpr qsizetype maximumValueBytes = 64 * 1024;

QString number(float value) {
    return QString::number(value, 'g', 9);
}

QString contentText(QByteArrayView bytes) {
    auto value = QString::fromUtf8(bytes.first(std::min<qsizetype>(bytes.size(), 4096)));
    for (auto& character : value) {
        if (character.category() == QChar::Other_Control &&
            character != QLatin1Char('\n') && character != QLatin1Char('\t'))
            character = QChar::ReplacementCharacter;
    }
    if (bytes.size() > 4096) value += QChar(0x2026);
    return value;
}

QString jxlChannelType(JxlExtraChannelType type) {
    switch (type) {
    case JXL_CHANNEL_ALPHA: return QStringLiteral("Alpha");
    case JXL_CHANNEL_DEPTH: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Depth"));
    case JXL_CHANNEL_SPOT_COLOR: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Spot color"));
    case JXL_CHANNEL_SELECTION_MASK: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Selection mask"));
    case JXL_CHANNEL_BLACK: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Black"));
    case JXL_CHANNEL_CFA: return QStringLiteral("CFA");
    case JXL_CHANNEL_THERMAL: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Thermal"));
    default: return QString::number(type);
    }
}

void addJxlChannels(const JxlDecoder* decoder, const JxlBasicInfo& info, ImageMetadata& metadata) {
    Group group{QStringLiteral("jxl-extra"), QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "JPEG XL extra channels")), {}, {}};
    for (uint32_t i = 0; i < info.num_extra_channels; ++i) {
        JxlExtraChannelInfo channel{};
        if (JxlDecoderGetExtraChannelInfo(decoder, i, &channel) != JXL_DEC_SUCCESS) continue;
        const auto type = jxlChannelType(channel.type);
        auto value = QStringLiteral("%1 · %2 bit · exponent %3 · dim_shift %4")
            .arg(type).arg(channel.bits_per_sample).arg(channel.exponent_bits_per_sample).arg(channel.dim_shift);
        if (channel.type == JXL_CHANNEL_ALPHA)
            value += QStringLiteral(" · alpha_premultiplied %1").arg(channel.alpha_premultiplied);
        if (channel.type == JXL_CHANNEL_CFA)
            value += QStringLiteral(" · cfa_channel %1").arg(channel.cfa_channel);
        if (channel.type == JXL_CHANNEL_SPOT_COLOR)
            value += QStringLiteral(" · RGBA (%1, %2, %3, %4)").arg(number(channel.spot_color[0]),
                number(channel.spot_color[1]), number(channel.spot_color[2]), number(channel.spot_color[3]));
        QString name = QString::number(i + 1);
        if (channel.name_length > 0 && channel.name_length < maximumValueBytes) {
            QByteArray bytes(channel.name_length + 1, '\0');
            if (JxlDecoderGetExtraChannelName(decoder, i, bytes.data(), static_cast<size_t>(bytes.size())) == JXL_DEC_SUCCESS)
                name += QStringLiteral(" · ") + contentText(QByteArrayView(bytes).first(channel.name_length));
        }
        group.properties.append(Property{std::move(name), std::move(value), {}});
    }
    if (!group.properties.isEmpty()) metadata.embeddedProperties.append(std::move(group));
}

QString jxlTransferName(JxlTransferFunction transfer) {
    switch (transfer) {
    case JXL_TRANSFER_FUNCTION_709: return QStringLiteral("BT.709");
    case JXL_TRANSFER_FUNCTION_LINEAR: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Linear"));
    case JXL_TRANSFER_FUNCTION_SRGB: return QStringLiteral("sRGB");
    case JXL_TRANSFER_FUNCTION_PQ: return QStringLiteral("PQ (ST 2084)");
    case JXL_TRANSFER_FUNCTION_DCI: return QStringLiteral("DCI");
    case JXL_TRANSFER_FUNCTION_HLG: return QStringLiteral("HLG");
    case JXL_TRANSFER_FUNCTION_GAMMA: return QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Gamma"));
    default: return QString::number(transfer);
    }
}

void addJxlColor(const JxlDecoder* decoder, ImageMetadata& metadata) {
    Group group{QStringLiteral("jxl-color"), QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "JPEG XL encoded color")), {}, {}};
    const auto add = [&](QString name, QString value) {
        group.properties.append(Property{std::move(name), std::move(value), {}});
    };
    JxlColorEncoding encoding{};
    const bool structured = JxlDecoderGetColorAsEncodedProfile(decoder, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &encoding) == JXL_DEC_SUCCESS;
    size_t size = 0;
    if (JxlDecoderGetICCProfileSize(decoder, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &size) == JXL_DEC_SUCCESS)
        add(structured ? QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "ICC representation size")) : QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Embedded ICC size")),
            QStringLiteral("%1 B").arg(size));
    if (structured) {
        const auto point = [](const double (&xy)[2]) {
            return QStringLiteral("(%1, %2)").arg(xy[0], 0, 'g', 12).arg(xy[1], 0, 'g', 12);
        };
        static constexpr std::array spaces{
            "RGB",
            QT_TRANSLATE_NOOP("ImageProperties", "Gray"),
            "XYB",
            QT_TRANSLATE_NOOP("ImageProperties", "Unknown")};
        const auto space = static_cast<unsigned>(encoding.color_space);
        add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Color space")), space < spaces.size()
            ? QString::fromLatin1(spaces[space]) : QString::number(space));
        add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "White point")), point(encoding.white_point_xy));
        if (encoding.color_space == JXL_COLOR_SPACE_RGB) {
            add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Red primary")), point(encoding.primaries_red_xy));
            add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Green primary")), point(encoding.primaries_green_xy));
            add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Blue primary")), point(encoding.primaries_blue_xy));
        }
        add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Transfer function")), jxlTransferName(encoding.transfer_function));
        if (encoding.transfer_function == JXL_TRANSFER_FUNCTION_GAMMA)
            add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Gamma")), QString::number(encoding.gamma, 'g', 12));
        static constexpr std::array intents{
            QT_TRANSLATE_NOOP("ImageProperties", "Perceptual"),
            QT_TRANSLATE_NOOP("ImageProperties", "Relative colorimetric"),
            QT_TRANSLATE_NOOP("ImageProperties", "Saturation"),
            QT_TRANSLATE_NOOP("ImageProperties", "Absolute colorimetric")};
        const auto intent = static_cast<unsigned>(encoding.rendering_intent);
        add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Rendering intent")), intent < intents.size()
            ? QString::fromLatin1(intents[intent]) : QString::number(intent));
    }
    if (!group.properties.isEmpty()) metadata.embeddedProperties.append(std::move(group));
}

void addJxlBoxes(QFile& file, ImageMetadata& metadata) {
    constexpr int kMaximumJxlBoxes = 512;
    Group group{QStringLiteral("jxl-boxes"), QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "JPEG XL container boxes")), {}, {}, true};
    file.seek(0);
    int index = 0;
    while (index < kMaximumJxlBoxes && file.size() - file.pos() >= 8) {
        const auto offset = file.pos();
        const auto header = file.read(8);
        if (header.size() != 8) break;
        quint64 size = qFromBigEndian<quint32>(header.constData());
        qint64 headerSize = 8;
        if (size == 1) {
            const auto extended = file.read(8);
            if (extended.size() != 8) break;
            size = qFromBigEndian<quint64>(extended.constData());
            headerSize = 16;
        } else if (size == 0) {
            size = static_cast<quint64>(file.size() - offset);
        }
        if (size < static_cast<quint64>(headerSize) || size > static_cast<quint64>(file.size() - offset)) break;
        QString type = contentText(QByteArrayView(header).sliced(4));
        if (type == QStringLiteral("brob") && size >= static_cast<quint64>(headerSize + 4)) {
            const auto brobType = file.read(4);
            if (brobType.size() != 4) break;
            type += QStringLiteral(" · ") + contentText(brobType);
        }
        group.properties.append(Property{QStringLiteral("%1 · %2").arg(++index).arg(type),
            QStringLiteral("%1 B · @ %2").arg(size).arg(offset), {}});
        if (!file.seek(offset + static_cast<qint64>(size))) break;
    }
    if (!group.properties.isEmpty()) metadata.embeddedProperties.append(std::move(group));
}

} // namespace

bool readJxlNativeMetadata(const QString& path, ImageMetadata& metadata) {
    QFile file(path);
    try {
        if (!file.open(QIODevice::ReadOnly))
            throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "Could not open image metadata"));
        const std::unique_ptr<JxlDecoder, decltype(&JxlDecoderDestroy)> decoder(
            JxlDecoderCreate(nullptr), JxlDecoderDestroy);
        if (!decoder || JxlDecoderSetKeepOrientation(decoder.get(), JXL_TRUE) != JXL_DEC_SUCCESS ||
            JxlDecoderSubscribeEvents(decoder.get(), JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING) != JXL_DEC_SUCCESS)
            throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "Could not initialize JPEG XL metadata reader"));
        QByteArray input;
        qint64 totalRead = 0;
        constexpr qint64 kMaxTotalMetadataBytes = 16LL * 1024 * 1024;
        bool container = false;
        bool eof = false;
        for (;;) {
            const auto status = JxlDecoderProcessInput(decoder.get());
            if (status == JXL_DEC_NEED_MORE_INPUT && !eof) {
                const auto remaining = static_cast<qsizetype>(JxlDecoderReleaseInput(decoder.get()));
                if (remaining > kMaxTotalMetadataBytes || totalRead >= kMaxTotalMetadataBytes)
                    throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "JPEG XL header exceeds the metadata read limit"));
                const qsizetype consumed = input.size() - remaining;
                if (consumed > 0) input.remove(0, consumed);
                const QByteArray chunk = file.read(std::min<qint64>(maximumValueBytes, kMaxTotalMetadataBytes - totalRead));
                totalRead += chunk.size();
                input.append(chunk);
                if (JxlDecoderSetInput(decoder.get(), reinterpret_cast<const uint8_t*>(input.constData()),
                                       static_cast<size_t>(input.size())) != JXL_DEC_SUCCESS)
                    throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "Could not read JPEG XL input"));
                eof = file.atEnd() || totalRead >= kMaxTotalMetadataBytes;
                if (eof) JxlDecoderCloseInput(decoder.get());
            } else if (status == JXL_DEC_BASIC_INFO) {
                JxlBasicInfo info{};
                if (JxlDecoderGetBasicInfo(decoder.get(), &info) != JXL_DEC_SUCCESS)
                    throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "Invalid JPEG XL basic info"));
                if (info.orientation >= 1 && info.orientation <= 8)
                    metadata.sourceOrientation = static_cast<ImageMetadata::Orientation>(info.orientation);
                container = info.have_container;
                Group group{QStringLiteral("jxl"), QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "JPEG XL codestream")), {}, {}};
                const auto add = [&](QString name, QString value) {
                    group.properties.append(Property{std::move(name), std::move(value), {}});
                };
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Storage")), container ? QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Container")) : QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Codestream")));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Encoded dimensions")), QStringLiteral("%1 × %2").arg(info.xsize).arg(info.ysize));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Bit depth")), QString::number(info.bits_per_sample));
                if (info.exponent_bits_per_sample) add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Exponent bits")), QString::number(info.exponent_bits_per_sample));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Color channels")), QString::number(info.num_color_channels));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Extra channels")), QString::number(info.num_extra_channels));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Orientation")), QString::number(info.orientation));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Original profile used")), QString::number(info.uses_original_profile));
                if (info.alpha_bits) {
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Alpha bit depth")), QString::number(info.alpha_bits));
                    if (info.alpha_exponent_bits)
                        add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Alpha exponent bits")), QString::number(info.alpha_exponent_bits));
                }
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Intensity target")), QStringLiteral("%1 cd/m²").arg(number(info.intensity_target)));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Minimum luminance")), QStringLiteral("%1 cd/m²").arg(number(info.min_nits)));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Linear below")), number(info.linear_below));
                add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Relative to peak luminance")), QString::number(info.relative_to_max_display));
                if (info.intrinsic_xsize && info.intrinsic_ysize)
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Intrinsic dimensions")), QStringLiteral("%1 × %2").arg(info.intrinsic_xsize).arg(info.intrinsic_ysize));
                if (info.have_preview)
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Preview dimensions")), QStringLiteral("%1 × %2").arg(info.preview.xsize).arg(info.preview.ysize));
                if (info.have_animation) {
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Animation time base")), QStringLiteral("%1 / %2 Hz").arg(info.animation.tps_numerator).arg(info.animation.tps_denominator));
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Animation loop count")), info.animation.num_loops ? QString::number(info.animation.num_loops) : QStringLiteral("∞"));
                    add(QStringLiteral(QT_TRANSLATE_NOOP("ImageProperties", "Animation time codes")), QString::number(info.animation.have_timecodes));
                }
                metadata.embeddedProperties.append(std::move(group));
                addJxlChannels(decoder.get(), info, metadata);
            } else if (status == JXL_DEC_COLOR_ENCODING) {
                addJxlColor(decoder.get(), metadata);
                if (container) addJxlBoxes(file, metadata);
                return container;
            } else {
                throw std::runtime_error(QT_TRANSLATE_NOOP("ImageProperties", "Incomplete JPEG XL header"));
            }
        }
    } catch (const std::exception& error) {
        metadata.metadataWarning = QString::fromUtf8(error.what());
        return true;
    }
}

} // namespace mvpview
