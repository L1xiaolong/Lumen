#include "io/sequence_image_codec.h"

#include <QColorSpace>
#include <QFile>
#include <QtEndian>

#include <libheif/heif.h>
#include <libheif/heif_sequences.h>

#include <algorithm>
#include <cstring>

namespace mvpview {
namespace {

template<class T, auto release> using HeifPtr = std::unique_ptr<T, decltype(release)>;

bool okay(heif_error result) { return result.code == heif_error_Ok; }

bool initializeHeif() {
    static const bool initialized = okay(heif_init(nullptr));
    return initialized;
}

struct Box {
    QByteArrayView type;
    QByteArrayView contents;
};

std::optional<Box> nextBox(QByteArrayView& bytes) {
    if (bytes.size() < 8) return std::nullopt;
    const auto type = bytes.sliced(4, 4);
    quint64 size = qFromBigEndian<quint32>(bytes.data());
    int header = 8;
    if (size == 1) {
        if (bytes.size() < 16) return std::nullopt;
        size = qFromBigEndian<quint64>(bytes.data() + 8);
        header = 16;
    } else if (size == 0) {
        size = quint64(bytes.size());
    }
    if (size < quint64(header) || size > quint64(bytes.size())) return std::nullopt;
    const Box result{type, bytes.sliced(header, qsizetype(size) - header)};
    bytes = bytes.sliced(qsizetype(size));
    return result;
}

QByteArrayView childBox(QByteArrayView boxes, QByteArrayView type) {
    while (const auto box = nextBox(boxes))
        if (box->type == type) return box->contents;
    return {};
}

int trackFrameCount(QByteArrayView bytes, quint32 trackId) {
    auto tracks = childBox(bytes, "moov");
    while (const auto box = nextBox(tracks)) {
        if (box->type != "trak") continue;
        const auto header = childBox(box->contents, "tkhd");
        if (header.size() < 16) continue;
        const int idOffset = header.at(0) == 1 ? 20 : 12;
        if (header.size() < idOffset + 4 || qFromBigEndian<quint32>(header.data() + idOffset) != trackId)
            continue;
        const auto media = childBox(box->contents, "mdia");
        const auto table = childBox(childBox(media, "minf"), "stbl");
        auto sizes = childBox(table, "stsz");
        if (sizes.isEmpty()) sizes = childBox(table, "stz2");
        const auto count = sizes.size() >= 12 ? qFromBigEndian<quint32>(sizes.data() + 8) : 0;
        return count <= INT_MAX ? int(count) : 0;
    }
    return 0;
}

QImage imageFromHeif(const heif_image* image, bool highDepth) {
    const int width = heif_image_get_width(image, heif_channel_interleaved);
    const int height = heif_image_get_height(image, heif_channel_interleaved);
    size_t stride = 0;
    const auto* plane = heif_image_get_plane_readonly2(image, heif_channel_interleaved, &stride);
    if (!plane || width <= 0 || height <= 0 || stride > std::size_t(std::numeric_limits<qsizetype>::max()) ||
        stride < std::size_t(width) * (highDepth ? 8 : 4)) return {};
    QImage pixels(width, height, highDepth ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    if (pixels.isNull()) return {};
    if (highDepth) {
        const int bits = heif_image_get_bits_per_pixel_range(image, heif_channel_interleaved);
        if (bits < 8 || bits > 16) return {};
        const quint32 maxValue = (1u << bits) - 1;
        for (int y = 0; y < height; ++y) {
            auto* target = reinterpret_cast<quint16*>(pixels.scanLine(y));
            const auto* source = plane + std::size_t(y) * stride;
            for (qsizetype i = 0; i < qsizetype(width) * 4; ++i)
                target[i] = quint16(std::min(maxValue, quint32(qFromLittleEndian<quint16>(source + i * 2))) *
                                    65535u / maxValue);
        }
    } else {
        for (int y = 0; y < height; ++y)
            std::memcpy(pixels.scanLine(y), plane + std::size_t(y) * stride, std::size_t(width) * 4);
    }
    const auto profileSize = heif_image_get_raw_color_profile_size(image);
    if (profileSize > 0 && profileSize <= 16 * 1024 * 1024) {
        QByteArray profile(qsizetype(profileSize), Qt::Uninitialized);
        if (okay(heif_image_get_raw_color_profile(image, profile.data())))
            pixels.setColorSpace(QColorSpace::fromIccProfile(profile));
    }
    return pixels;
}

heif_compression_format compression(const QString& format) {
    if (format == QStringLiteral("avif")) return heif_compression_AV1;
    if (format == QStringLiteral("heif") || format == QStringLiteral("heic")) return heif_compression_HEVC;
    return heif_compression_undefined;
}

} // namespace

SequenceImage readHeifFrame(const DecodeRequest& request, const QString& format) {
    const SequenceImage invalid{{}, 1, format, QStringLiteral("Could not decode the requested HEIF frame")};
    QFile file(request.path);
    if (!initializeHeif() || !file.open(QIODevice::ReadOnly) || file.size() <= 0 ||
        quint64(file.size()) > quint64(std::numeric_limits<qsizetype>::max())) return invalid;
    const auto* mapped = file.map(0, file.size());
    if (!mapped) return invalid;
    const QByteArrayView bytes(reinterpret_cast<const char*>(mapped), qsizetype(file.size()));
    HeifPtr<heif_context, heif_context_free> context(heif_context_alloc(), heif_context_free);
    if (!context || !okay(heif_context_read_from_memory_without_copy(
            context.get(), bytes.data(), std::size_t(bytes.size()), nullptr))) return invalid;
    heif_context_set_max_decoding_threads(context.get(), 2);
    HeifPtr<heif_decoding_options, heif_decoding_options_free>
        options(heif_decoding_options_alloc(), heif_decoding_options_free);
    if (!options) return invalid;
    options->num_codec_threads = 2;
    options->cancel_decoding = [](void* argument) -> int {
        return static_cast<const DecodeRequest*>(argument)->isCancelled() ? 1 : 0;
    };
    options->progress_user_data = const_cast<DecodeRequest*>(&request);
    options->ignore_sequence_editlist = 1;
    const int index = request.frameIndex.value_or(0);
    heif_image* decoded = nullptr;
    int count = 0;
    bool highDepth = true;
    const HeifPtr<heif_track, heif_track_release> track(
        heif_context_has_sequence(context.get()) ? heif_context_get_track(context.get(), 0) : nullptr,
        heif_track_release);
    if (track) {
        uint16_t width = 0, height = 0;
        count = trackFrameCount(bytes, heif_track_get_id(track.get()));
        if (index >= count || !okay(heif_track_get_image_resolution(track.get(), &width, &height)) ||
            !width || !height || !request.prepareAllocation(estimatedPixelBytes(QSize(width, height), 64)))
            return invalid;
        for (int frame = 0; frame <= index; ++frame) {
            if (request.isCancelled()) return invalid;
            const auto status = heif_track_decode_next_image(track.get(), &decoded, heif_colorspace_RGB,
                                                            heif_chroma_interleaved_RRGGBBAA_LE, options.get());
            if (!okay(status) || frame != index) {
                if (decoded) heif_image_release(decoded);
                decoded = nullptr;
            }
            if (!okay(status)) return invalid;
        }
    } else {
        count = heif_context_get_number_of_top_level_images(context.get());
        if (index >= count) return invalid;
        std::vector<heif_item_id> images(std::size_t(count), 0);
        if (heif_context_get_list_of_top_level_image_IDs(context.get(), images.data(), count) != count)
            return invalid;
        heif_item_id primary = 0;
        if (okay(heif_context_get_primary_image_ID(context.get(), &primary))) {
            const auto first = std::find(images.begin(), images.end(), primary);
            if (first != images.end()) std::rotate(images.begin(), first, first + 1);
        }
        heif_image_handle* rawHandle = nullptr;
        if (!okay(heif_context_get_image_handle(context.get(), images.at(std::size_t(index)), &rawHandle)))
            return invalid;
        const HeifPtr<heif_image_handle, heif_image_handle_release> handle(rawHandle, heif_image_handle_release);
        const QSize size(heif_image_handle_get_width(handle.get()), heif_image_handle_get_height(handle.get()));
        if (size.isEmpty() || !request.prepareAllocation(estimatedPixelBytes(size, 64))) return invalid;
        highDepth = heif_image_handle_get_luma_bits_per_pixel(handle.get()) > 8;
        const auto status = heif_decode_image(handle.get(), &decoded, heif_colorspace_RGB,
            highDepth ? heif_chroma_interleaved_RRGGBBAA_LE : heif_chroma_interleaved_RGBA, options.get());
        if (!okay(status)) {
            if (decoded) heif_image_release(decoded);
            return invalid;
        }
    }
    const HeifPtr<heif_image, heif_image_release> image(decoded, heif_image_release);
    return image ? SequenceImage{imageFromHeif(image.get(), highDepth), count, format, {}} : invalid;
}

bool canWriteHeifFrame(const QString& format) {
    const auto codec = compression(format);
    return codec != heif_compression_undefined && initializeHeif() && heif_have_encoder_for_format(codec);
}

bool writeHeifFrame(QIODevice& file, const QImage& image, const QString& format) {
    HeifPtr<heif_context, heif_context_free> context(heif_context_alloc(), heif_context_free);
    heif_encoder* encoderPtr = nullptr;
    if (!context || !okay(heif_context_get_encoder_for_format(context.get(), compression(format), &encoderPtr)))
        return false;
    const HeifPtr<heif_encoder, heif_encoder_release> encoder(encoderPtr, heif_encoder_release);
    if (!okay(heif_encoder_set_lossy_quality(encoder.get(), 95))) return false;
    const bool highDepth = image.depth() > 32 || image.format() == QImage::Format_Grayscale16;
    const int depth = highDepth ? 12 : 8;
    const QImage pixels = image.convertToFormat(highDepth ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    heif_image* pointer = nullptr;
    if (pixels.isNull() || !okay(heif_image_create(pixels.width(), pixels.height(), heif_colorspace_RGB,
            highDepth ? heif_chroma_interleaved_RRGGBBAA_LE : heif_chroma_interleaved_RGBA, &pointer))) return false;
    const HeifPtr<heif_image, heif_image_release> frame(pointer, heif_image_release);
    if (!okay(heif_image_add_plane(frame.get(), heif_channel_interleaved, pixels.width(), pixels.height(), depth)))
        return false;
    size_t stride = 0;
    auto* data = heif_image_get_plane2(frame.get(), heif_channel_interleaved, &stride);
    if (!data || stride < std::size_t(pixels.width()) * (highDepth ? 8 : 4)) return false;
    for (int row = 0; row < pixels.height(); ++row) {
        auto* target = data + std::size_t(row) * stride;
        if (highDepth) {
            const auto* source = reinterpret_cast<const quint16*>(pixels.constScanLine(row));
            for (qsizetype i = 0; i < qsizetype(pixels.width()) * 4; ++i)
                qToLittleEndian(quint16(source[i] >> 4), target + i * 2);
        } else {
            std::memcpy(target, pixels.constScanLine(row), std::size_t(pixels.width()) * 4);
        }
    }
    const auto profile = pixels.colorSpace().iccProfile();
    if (!profile.isEmpty() && !okay(heif_image_set_raw_color_profile(frame.get(), "prof", profile.constData(),
                                                                   std::size_t(profile.size())))) return false;
    if (!okay(heif_context_encode_image(context.get(), frame.get(), encoder.get(), nullptr, nullptr))) return false;
    heif_writer writer{1, [](heif_context*, const void* bytes, size_t size, void* argument) -> heif_error {
        auto& output = *static_cast<QIODevice*>(argument);
        if (size > std::size_t(std::numeric_limits<qint64>::max()) ||
            output.write(static_cast<const char*>(bytes), qint64(size)) != qint64(size))
            return {heif_error_Encoding_error, heif_suberror_Unspecified, "Could not write HEIF frame"};
        return {heif_error_Ok, heif_suberror_Unspecified, nullptr};
    }};
    return okay(heif_context_write(context.get(), &writer, &file));
}

} // namespace mvpview
