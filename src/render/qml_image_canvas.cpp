#include "diagnostics/diagnostics.h"
#include "render/qml_image_canvas.h"

#include "core/comparison_pixel_probe.h"
#include "core/decode_options.h"
#include "core/nominal_gpu_bytes.h"
#include "render/bayer_render_parameters.h"
#include "render/yuv_render_parameters.h"

#include <QCursor>
#include <QFile>
#include <QHoverEvent>
#include <QMatrix4x4>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QQuickWindow>
#include <QStyleHints>
#include <QWheelEvent>
#include <QtGui/qrgbafloat.h>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace mvpview {
namespace {
bool isIndependentViewAdjustment(Qt::KeyboardModifiers modifiers) {
#if defined(Q_OS_MACOS)
    // Qt exposes the physical Control key as MetaModifier on macOS, while
    // ControlModifier represents Command. Accept both so the documented Ctrl
    // gesture and the platform-equivalent modifier behave consistently.
    return modifiers.testFlag(Qt::MetaModifier) || modifiers.testFlag(Qt::ControlModifier);
#else
    return modifiers.testFlag(Qt::ControlModifier);
#endif
}

constexpr int kMaximumImages = 4;
constexpr qreal kCellSpacing = 1.0;
constexpr qsizetype kMinimumViewportTextureBytes = 64LL * 1024 * 1024;
// Hover positions arrive with sub-pixel accuracy while QCursor reports whole pixels, so a small
// rounding difference is expected. Anything larger means the position does not describe the
// current pointer.
constexpr qreal kHoverPositionTolerance = 2.0;
struct alignas(16) SourceRenderUniforms {
    std::array<float, 4> detailBounds{};
    std::array<float, 4> modeFlags{};
};
static_assert(alignof(SourceRenderUniforms) == 16, "SourceRenderUniforms must be 16-byte aligned");
static_assert(sizeof(SourceRenderUniforms) == 32, "SourceRenderUniforms must match 32-byte std140 UBO");

constexpr std::array<float, 24> kQuadVertices{
    -1.F, -1.F, 0.F, 1.F, 1.F, -1.F, 1.F, 1.F, -1.F, 1.F, 0.F, 0.F,
    -1.F, 1.F,  0.F, 0.F, 1.F, -1.F, 1.F, 1.F, 1.F,  1.F, 1.F, 0.F,
};

QShader loadShader(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader{};
}

QRhiTextureSubresourceUploadDescription planeUpload(const PlaneBufferSet& storage, int planeIndex,
                                                    const QSize& size) {
    const PlaneBuffer& plane = storage.planes.at(planeIndex);
    const QByteArray bytes =
        QByteArray::fromRawData(storage.storage.constData() + plane.offset, plane.byteSize);
    QRhiTextureSubresourceUploadDescription upload(bytes);
    upload.setDataStride(static_cast<quint32>(plane.stride));
    upload.setSourceSize(size);
    return upload;
}

QRhiTextureSubresourceUploadDescription uint16PlaneUpload(const PlaneBufferSet& storage, int index,
                                                          const QSize& size, bool littleEndian) {
    const bool matchesHostEndian = littleEndian == (Q_BYTE_ORDER == Q_LITTLE_ENDIAN);
    if (matchesHostEndian)
        return planeUpload(storage, index, size);
    const PlaneBuffer& plane = storage.planes.at(index);
    QByteArray normalized(plane.byteSize, Qt::Uninitialized);
    const char* source = storage.storage.constData() + plane.offset;
    for (qsizetype offset = 0; offset + 1 < plane.byteSize; offset += 2) {
        normalized[offset] = source[offset + 1];
        normalized[offset + 1] = source[offset];
    }
    QRhiTextureSubresourceUploadDescription upload(std::move(normalized));
    upload.setDataStride(static_cast<quint32>(plane.stride));
    upload.setSourceSize(size);
    return upload;
}

bool supportsGpuYuv(const ImageFramePtr& frame) {
    if (!frame || !frame->rawParameters || !frame->rawParameters->isYuv())
        return false;
    const auto* storage = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&frame->storage);
    if (!storage || !*storage || (*storage)->renderFromDisplayImage)
        return false;
    const bool planar = frame->rawParameters->format == RawPixelFormat::I420;
    const int required = planar ? 3 : 2;
    if ((*storage)->planes.size() < required)
        return false;
    if (frame->rawParameters->format == RawPixelFormat::P010) {
        for (int index = 0; index < required; ++index) {
            const PlaneBuffer& plane = (*storage)->planes.at(index);
            if (plane.stride <= 0 || (plane.stride & 1) != 0 || (plane.byteSize & 1) != 0)
                return false;
        }
    }
    return true;
}

bool supportsGpuBayer(const ImageFramePtr& frame) {
    if (!frame || !frame->rawParameters || frame->rawParameters->isYuv())
        return false;
    const auto* storage = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&frame->storage);
    if (!storage || !*storage || (*storage)->planes.isEmpty() ||
        (*storage)->renderFromDisplayImage)
        return false;
    const PlaneBuffer& plane = (*storage)->planes.constFirst();
    return plane.stride > 0 && plane.stride <= std::numeric_limits<int>::max() &&
           plane.byteSize >= plane.stride * frame->rawParameters->size.height();
}

QImage displayImage(const ImageFramePtr& frame) {
    if (!frame)
        return {};
    const QImage* image = frame->qImage();
    return image ? *image : QImage{};
}

QSize logicalSize(const ImageFramePtr& frame) {
    // Shared with the pixel probe so hover coordinates and sampled pixels can never diverge.
    return frame ? ComparisonPixelProbe::logicalFrameSize(*frame) : QSize{};
}

bool isHighBitDepthImageFormat(QImage::Format format) {
    return format == QImage::Format_RGBA64 || format == QImage::Format_RGBA64_Premultiplied ||
           format == QImage::Format_Grayscale16 || format == QImage::Format_RGBA16FPx4 ||
           format == QImage::Format_RGBA32FPx4;
}

bool frameNeedsHighBitDepth(const ImageFramePtr& frame) {
    if (!frame) return false;
    if (frame->descriptor.validBits > 8) return true;
    // Only require an RGBA16F render target for rawParameters when rendering directly
    // from native sensor/P010 planes; 8-bit embedded RAW JPEG previews stay RGBA8.
    if (frame->rawParameters && frame->rawParameters->validBits() > 8 &&
        (supportsGpuBayer(frame) ||
         (supportsGpuYuv(frame) && frame->rawParameters->format == RawPixelFormat::P010))) {
        return true;
    }
    if (!frame->uploadImage.isNull() && isHighBitDepthImageFormat(frame->uploadImage.format()))
        return true;
    if (const QImage* image = frame->qImage(); image && isHighBitDepthImageFormat(image->format()))
        return true;
    return false;
}

struct EncodedTextureUpload {
    QRhiTexture::Format format = QRhiTexture::RGBA8;
    QRhiTextureSubresourceUploadDescription description;
};

EncodedTextureUpload encodedTextureUpload(const QImage& source, bool allowHighBitDepth) {
    if (allowHighBitDepth && source.format() == QImage::Format_RGBA16FPx4) {
        const QByteArray bytes = QByteArray::fromRawData(
            reinterpret_cast<const char*>(source.constBits()), source.sizeInBytes());
        QRhiTextureSubresourceUploadDescription upload(bytes);
        upload.setDataStride(static_cast<quint32>(source.bytesPerLine()));
        upload.setSourceSize(source.size());
        return {QRhiTexture::RGBA16F, std::move(upload)};
    }
    if (allowHighBitDepth && source.format() == QImage::Format_RGBA32FPx4) {
        const QByteArray bytes = QByteArray::fromRawData(
            reinterpret_cast<const char*>(source.constBits()), source.sizeInBytes());
        QRhiTextureSubresourceUploadDescription upload(bytes);
        upload.setDataStride(static_cast<quint32>(source.bytesPerLine()));
        upload.setSourceSize(source.size());
        return {QRhiTexture::RGBA32F, std::move(upload)};
    }
    if (allowHighBitDepth && source.format() == QImage::Format_RGBA64) {
        const qsizetype pixelStride = qsizetype(sizeof(QRgbaFloat16));
        const qsizetype rowStride = qsizetype(source.width()) * pixelStride;
        QByteArray bytes(rowStride * qsizetype(source.height()), Qt::Uninitialized);
        for (int y = 0; y < source.height(); ++y) {
            const auto* input = reinterpret_cast<const QRgba64*>(source.constScanLine(y));
            auto* output = reinterpret_cast<QRgbaFloat16*>(bytes.data() + qsizetype(y) * rowStride);
            for (int x = 0; x < source.width(); ++x) {
                output[x] = QRgbaFloat16::fromRgba64(input[x].red(), input[x].green(),
                                                     input[x].blue(), input[x].alpha());
            }
        }
        QRhiTextureSubresourceUploadDescription upload(std::move(bytes));
        upload.setDataStride(static_cast<quint32>(rowStride));
        upload.setSourceSize(source.size());
        return {QRhiTexture::RGBA16F, std::move(upload)};
    }
    QImage normalized = source;
    if (normalized.format() != QImage::Format_RGBA8888)
        normalized = normalized.convertToFormat(QImage::Format_RGBA8888);
    return {QRhiTexture::RGBA8, QRhiTextureSubresourceUploadDescription(std::move(normalized))};
}

QRectF comparisonCell(int slot, int count, int presentationMode, const QSize& itemSize) {
    if (slot < 0 || itemSize.isEmpty())
        return {};
    if (presentationMode != 0)
        return (slot == 0 || slot == 1) ? QRectF(QPointF{}, itemSize) : QRectF{};
    const int boundedCount = std::clamp(count, 1, kMaximumImages);
    const int columns = boundedCount == 4 ? 2 : boundedCount;
    const int rows = boundedCount == 4 ? 2 : 1;
    if (slot >= boundedCount)
        return {};
    const qreal cellWidth = (itemSize.width() - kCellSpacing * (columns - 1)) / columns;
    const qreal cellHeight = (itemSize.height() - kCellSpacing * (rows - 1)) / rows;
    const int column = slot % columns;
    const int row = slot / columns;
    return {column * (cellWidth + kCellSpacing), row * (cellHeight + kCellSpacing), cellWidth,
            cellHeight};
}

class Renderer final : public QQuickRhiItemRenderer {
    struct SlotResources {
        std::unique_ptr<QRhiBuffer> matrix;
        std::unique_ptr<QRhiBuffer> yuvUniform;
        std::unique_ptr<QRhiBuffer> bayerUniform;
        std::unique_ptr<QRhiBuffer> sourceUniform;
        std::unique_ptr<QRhiTexture> encoded;
        std::unique_ptr<QRhiTexture> detail;
        std::unique_ptr<QRhiTexture> y;
        std::unique_ptr<QRhiTexture> u;
        std::unique_ptr<QRhiTexture> v;
        std::unique_ptr<QRhiTexture> raw;
        std::unique_ptr<QRhiShaderResourceBindings> sideBindings;
        QRect encodedSourceRect;
        QRect detailRegion;
        qint64 detailKey = 0;
        bool gpuYuv = false;
        bool gpuBayer = false;
        bool encodedMipmapped = false;
        bool detailMipmapped = false;
        BayerRaw16Storage bayerRaw16Storage = BayerRaw16Storage::BytePairsR8;
        std::array<float, 16> lastMatrix{};
        std::array<float, 8> lastSource{};
        ImageFramePtr lastRawUniformFrame;
        BayerRaw16Storage lastRawUniformStorage = BayerRaw16Storage::BytePairsR8;
        bool matrixValid = false;
        bool sourceValid = false;

        void resetTextures() {
            sideBindings.reset();
            encoded.reset();
            detail.reset();
            detailRegion = {};
            detailKey = 0;
            y.reset();
            u.reset();
            v.reset();
            raw.reset();
            encodedSourceRect = {};
            gpuYuv = false;
            gpuBayer = false;
            encodedMipmapped = false;
            detailMipmapped = false;
            bayerRaw16Storage = BayerRaw16Storage::BytePairsR8;
        }

        void resetAll() {
            resetTextures();
            matrix.reset();
            yuvUniform.reset();
            bayerUniform.reset();
            sourceUniform.reset();
            lastRawUniformFrame.reset();
            matrixValid = false;
            sourceValid = false;
        }
    };

    QRhi* rhi_ = nullptr;
    QVector<ImageFramePtr> frames_;
    QVector<QImage> displayImages_;
    QVector<ViewState> viewStates_;
    std::array<RasterDetail, kMaximumImages> details_;
    std::array<bool, kMaximumImages> detailVisible_{};
    QSize itemSize_;
    QPointer<QmlImageCanvas> canvas_;
    QQuickWindow* startupTraceWindow_ = nullptr;
    bool startupSubmissionTracked_ = false;
    bool notifyImageFrame_ = false;
    bool renderedImages_ = false;
    int presentationMode_ = 0;
    int referenceSourceSlot_ = 0;
    qreal dividerPosition_ = 0.0;
    bool highBitDepthBuffer_ = false;
    QColor backgroundColor_{160, 160, 160};
    bool smoothDisplay_ = true;
    bool viewportTextureEnabled_ = false;
    QRect viewportSourceRect_;
    int viewportSampleStep_ = 1;
    bool samplerDirty_ = true;
    bool resourcesDirty_ = true;
    bool resourceFailure_ = false;
    int preparedSlotCount_ = 0;
    std::array<bool, kMaximumImages> slotDirty_{true, true, true, true};
    std::unique_ptr<QRhiBuffer> vertices_;
    std::unique_ptr<QRhiSampler> sampler_;
    std::unique_ptr<QRhiSampler> encodedSampler_;
    std::array<SlotResources, kMaximumImages> slots_;
    std::unique_ptr<QRhiShaderResourceBindings> coverBindings_;
    std::unique_ptr<QRhiGraphicsPipeline> sidePipeline_;
    QVector<quint32> pipelinePassFormat_;
    int pipelineSampleCount_ = 0;
    std::shared_ptr<PixelMemoryLedger> gpuLedger_;
    PixelMemoryOwnership gpuOwnership_;

    static qsizetype textureBytes(const QRhiTexture* texture) {
        if (!texture) return 0;
        int channels = 4;
        switch (texture->format()) {
        case QRhiTexture::R8: channels = 1; break;
        case QRhiTexture::R16: case QRhiTexture::RG8: channels = 2; break;
        case QRhiTexture::RG16: channels = 4; break;
        case QRhiTexture::RGBA16F: channels = 8; break;
        case QRhiTexture::RGBA32F: channels = 16; break;
        default: break;
        }
        return nominalTextureBytes(texture->pixelSize(), channels, texture->sampleCount(),
                                   texture->flags().testFlag(QRhiTexture::MipMapped));
    }

    // Called only in initialize/render, where Qt permits querying target resources.
    void accountGpuResources() {
        if (!gpuLedger_) return;
        PixelStorageFootprint footprint;
        for (const auto& slot : slots_) {
            for (const auto* texture : {slot.encoded.get(), slot.detail.get(), slot.y.get(), slot.u.get(), slot.v.get(), slot.raw.get()})
                footprint.addResource(texture, textureBytes(texture));
        }
        footprint.addResource(colorTexture(), textureBytes(colorTexture()));
        footprint.addResource(resolveTexture(), textureBytes(resolveTexture()));
        for (const auto* buffer : {msaaColorBuffer(), depthStencilBuffer()}) {
            if (buffer) footprint.addResource(buffer,
                nominalGpuBytes(buffer->pixelSize(), 4, buffer->sampleCount()));
        }
        gpuOwnership_.attach(gpuLedger_, std::move(footprint));
    }

    void resetPipelines() {
        sidePipeline_.reset();
        pipelinePassFormat_.clear();
        pipelineSampleCount_ = 0;
    }

    void resetAll() {
        renderedImages_ = false;
        preparedSlotCount_ = 0;
        resetPipelines();
        coverBindings_.reset();
        for (auto& slot : slots_)
            slot.resetAll();
        sampler_.reset();
        encodedSampler_.reset();
        vertices_.reset();
        gpuOwnership_ = {};
        samplerDirty_ = true;
        resourceFailure_ = false;
    }

    bool resourceCreated(bool succeeded, const char* name) {
        if (succeeded) return true;
        resourceFailure_ = true;
        diagnostics::event(diagnostics::Level::Error, diagnostics::render(),
            QStringLiteral("rhi.resource_failed"), {{"resource", name}}, true);
        return false;
    }

    bool prepareSlotBuffers() {
        const int count = std::min(kMaximumImages, static_cast<int>(frames_.size()));
        for (; preparedSlotCount_ < count; ++preparedSlotCount_) {
            auto& slot = slots_[static_cast<std::size_t>(preparedSlotCount_)];
            const auto createUniform = [this](auto& buffer, quint32 size, const char* name) {
                buffer.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, size));
                return resourceCreated(buffer->create(), name);
            };
            if (!createUniform(slot.matrix, static_cast<quint32>(sizeof(slot.lastMatrix)), "matrix") ||
                !createUniform(slot.yuvUniform, static_cast<quint32>(sizeof(YuvRenderUniforms)), "yuvUniform") ||
                !createUniform(slot.bayerUniform, static_cast<quint32>(sizeof(BayerRenderUniforms)), "bayerUniform") ||
                !createUniform(slot.sourceUniform, static_cast<quint32>(sizeof(SourceRenderUniforms)), "sourceUniform"))
                return false;
        }
        return true;
    }

    void rebuildSampler() {
        resetPipelines();
        coverBindings_.reset();
        for (auto& slot : slots_)
            slot.sideBindings.reset();
        const auto filter = smoothDisplay_ ? QRhiSampler::Linear : QRhiSampler::Nearest;
        sampler_.reset(rhi_->newSampler(filter, filter, QRhiSampler::None,
                                        QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        encodedSampler_.reset(rhi_->newSampler(filter, filter,
                                               smoothDisplay_ ? QRhiSampler::Linear : QRhiSampler::None,
                                               QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!resourceCreated(sampler_->create(), "sampler") ||
            !resourceCreated(encodedSampler_->create(), "encodedSampler")) return;
        samplerDirty_ = false;
        if (slots_[0].encoded && !resourcesDirty_)
            rebuildBindings();
    }

    bool ensureTexture(std::unique_ptr<QRhiTexture>& texture, QRhiTexture::Format format, QSize size,
                       QRhiTexture::Flags flags = {}) {
        const int maximum = rhi_->resourceLimit(QRhi::TextureSizeMax);
        if (size.isEmpty() || size.width() > maximum || size.height() > maximum ||
            !rhi_->isTextureFormatSupported(format)) {
            texture.reset();
            return false;
        }
        if (texture && texture->format() == format && texture->pixelSize() == size &&
            texture->flags() == flags) return true;
        texture.reset(rhi_->newTexture(format, size, 1, flags));
        if (texture->create()) return true;
        texture.reset();
        return false;
    }

    bool uploadYuv(const ImageFramePtr& frame, SlotResources& slot,
                   QRhiResourceUpdateBatch* updates, qint64& uploadedBytes) {
        if (!supportsGpuYuv(frame))
            return false;
        const auto* source = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&frame->storage);
        const PlaneBufferSet& storage = **source;
        const RawImageParameters& parameters = *frame->rawParameters;
        const bool highBitDepth = parameters.format == RawPixelFormat::P010;
        const bool planar = parameters.format == RawPixelFormat::I420;
        const QSize chroma((parameters.size.width() + 1) / 2, (parameters.size.height() + 1) / 2);
        if (!ensureTexture(slot.y, highBitDepth ? QRhiTexture::R16 : QRhiTexture::R8, parameters.size) ||
            !ensureTexture(slot.u, planar ? QRhiTexture::R8 : (highBitDepth ? QRhiTexture::RG16 : QRhiTexture::RG8), chroma) ||
            !ensureTexture(slot.v, QRhiTexture::R8, planar ? chroma : QSize(1, 1))) return false;
        const auto plane = [&storage, &parameters, highBitDepth, &frame](int index, const QSize& size) {
            if (frame->uploadPlanes) return planeUpload(*frame->uploadPlanes, index, size);
            return highBitDepth ? uint16PlaneUpload(storage, index, size, parameters.littleEndian)
                                : planeUpload(storage, index, size);
        };
        updates->uploadTexture(slot.y.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                                                 0, 0, plane(0, parameters.size))));
        updates->uploadTexture(slot.u.get(), QRhiTextureUploadDescription(
                                                 QRhiTextureUploadEntry(0, 0, plane(1, chroma))));
        if (planar) {
            updates->uploadTexture(
                slot.v.get(), QRhiTextureUploadDescription(
                                  QRhiTextureUploadEntry(0, 0, planeUpload(storage, 2, chroma))));
        }
        uploadedBytes += storage.planes.at(0).byteSize + storage.planes.at(1).byteSize;
        if (planar) uploadedBytes += storage.planes.at(2).byteSize;
        return true;
    }

    bool uploadBayer(const ImageFramePtr& frame, SlotResources& slot,
                     QRhiResourceUpdateBatch* updates, qint64& uploadedBytes) {
        if (!supportsGpuBayer(frame))
            return false;
        const auto* source = std::get_if<std::shared_ptr<const PlaneBufferSet>>(&frame->storage);
        const PlaneBufferSet& storage = **source;
        const RawImageParameters& parameters = *frame->rawParameters;
        const PlaneBuffer& plane = storage.planes.constFirst();
        slot.bayerRaw16Storage = BayerRaw16Storage::BytePairsR8;

        // Upload RAW16 at native pixel width (R16, falling back to RG8) so high-resolution
        // sensors up to TextureSizeMax (16,384 px wide) stay on the GPU instead of hitting
        // the 2x-width R8 limit at 8,192 px.
        const bool evenRaw16 = parameters.format == RawPixelFormat::Raw16 &&
                               (plane.stride & 1) == 0 && (plane.byteSize & 1) == 0 &&
                               plane.stride >= qsizetype(parameters.size.width()) * 2;
        if (evenRaw16) {
            if (ensureTexture(slot.raw, QRhiTexture::R16, parameters.size)) {
                slot.bayerRaw16Storage = BayerRaw16Storage::NormalizedR16;
                updates->uploadTexture(
                    slot.raw.get(),
                    QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                        0, 0, uint16PlaneUpload(storage, 0, parameters.size, parameters.littleEndian))));
                uploadedBytes += plane.byteSize;
                return true;
            }
            if (ensureTexture(slot.raw, QRhiTexture::RG8, parameters.size)) {
                slot.bayerRaw16Storage = BayerRaw16Storage::BytePairsRG8;
                updates->uploadTexture(
                    slot.raw.get(),
                    QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                        0, 0, planeUpload(storage, 0, parameters.size))));
                uploadedBytes += plane.byteSize;
                return true;
            }
        }

        const int stride = static_cast<int>(plane.stride);
        const QSize storageSize(stride, parameters.size.height());
        if (!ensureTexture(slot.raw, QRhiTexture::R8, storageSize)) return false;
        updates->uploadTexture(slot.raw.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(
                                                   0, 0, planeUpload(storage, 0, storageSize))));
        uploadedBytes += plane.byteSize;
        return true;
    }

    void ensurePlaceholder(std::unique_ptr<QRhiTexture>& texture, QRhiTexture::Format format,
                           QRhiResourceUpdateBatch* updates) {
        if (texture)
            return;
        texture.reset(rhi_->newTexture(format, QSize(1, 1), 1));
        if (!resourceCreated(texture->create(), "placeholder"))
            return;
        if (updates) {
            int bytesPerPixel = 4;
            switch (format) {
            case QRhiTexture::R8: bytesPerPixel = 1; break;
            case QRhiTexture::RG8:
            case QRhiTexture::R16: bytesPerPixel = 2; break;
            default: break;
            }
            QByteArray zeroed(bytesPerPixel, '\0');
            QRhiTextureSubresourceUploadDescription upload(std::move(zeroed));
            upload.setDataStride(static_cast<quint32>(bytesPerPixel));
            upload.setSourceSize(QSize(1, 1));
            updates->uploadTexture(texture.get(),
                                   QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, upload)));
        }
    }

    bool bindSideResources(std::unique_ptr<QRhiShaderResourceBindings>& bindings,
                           const SlotResources& source, QRhiBuffer* matrix) {
        if (!bindings)
            bindings.reset(rhi_->newShaderResourceBindings());
        QRhiSampler* encodedSamp = source.encodedMipmapped ? encodedSampler_.get() : sampler_.get();
        QRhiTexture* detailTex = source.detail ? source.detail.get() : source.encoded.get();
        QRhiSampler* detailSamp = (source.detail ? source.detailMipmapped : source.encodedMipmapped)
            ? encodedSampler_.get() : sampler_.get();
        bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage,
                                                     matrix),
            QRhiShaderResourceBinding::sampledTexture(
                1, QRhiShaderResourceBinding::FragmentStage, source.encoded.get(), encodedSamp),
            QRhiShaderResourceBinding::sampledTexture(
                2, QRhiShaderResourceBinding::FragmentStage, source.y.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(
                3, QRhiShaderResourceBinding::FragmentStage, source.u.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(
                4, QRhiShaderResourceBinding::FragmentStage, source.v.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(
                5, QRhiShaderResourceBinding::FragmentStage, source.raw.get(), sampler_.get()),
            QRhiShaderResourceBinding::uniformBuffer(
                6, QRhiShaderResourceBinding::FragmentStage, source.yuvUniform.get()),
            QRhiShaderResourceBinding::uniformBuffer(
                7, QRhiShaderResourceBinding::FragmentStage, source.bayerUniform.get()),
            QRhiShaderResourceBinding::uniformBuffer(
                8, QRhiShaderResourceBinding::FragmentStage, source.sourceUniform.get()),
            QRhiShaderResourceBinding::sampledTexture(
                9, QRhiShaderResourceBinding::FragmentStage, detailTex, detailSamp),
        });
        return resourceCreated(bindings->create(), "sideBindings");
    }

    void rebuildBindings() {
        // Pipelines retain the binding object used to create their layout. Keep that
        // object alive across asynchronous texture changes and recreate its native
        // bindings in place; replacing it leaves existing pipelines with stale state.
        const auto sideCount = std::max<qsizetype>(frames_.size(), 1);
        for (std::size_t index = 0; index < slots_.size(); ++index) {
            auto& slot = slots_[index];
            if (index >= static_cast<std::size_t>(sideCount) && !slot.sideBindings) continue;
            if (!bindSideResources(slot.sideBindings, slot, slot.matrix.get())) return;
        }
        // Both panes can draw B's textures in the same pass, with a matrix for each pane.
        if (frames_.size() == 2) {
            bindSideResources(coverBindings_, slots_[1], slots_[0].matrix.get());
        } else {
            coverBindings_.reset();
        }
    }

    void updateDetailTextures(QRhiCommandBuffer* commandBuffer) {
        QRhiResourceUpdateBatch* updates = nullptr;
        std::vector<QImage> pinnedImages;
        bool rebind = false;
        for (int index = 0; index < kMaximumImages; ++index) {
            auto& slot = slots_[size_t(index)];
            const auto& detail = details_[size_t(index)];
            if (slot.detailKey == detail.image.cacheKey()) continue;
            slot.detailKey = detail.image.cacheKey();
            slot.detailRegion = {};
            if (detail.image.isNull()) {
                rebind |= bool(slot.detail);
                slot.detail.reset();
                continue;
            }
            QImage image = detail.image;
            const int maximum = rhi_->resourceLimit(QRhi::TextureSizeMax);
            if (maximum > 0 && (image.width() > maximum || image.height() > maximum))
                image = image.scaled(maximum, maximum, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            auto upload = encodedTextureUpload(image, highBitDepthBuffer_);
            if (!rhi_->isTextureFormatSupported(upload.format)) {
                image.convertTo(QImage::Format_RGBA8888);
                upload = encodedTextureUpload(image, false);
            }
            const bool mipmap = upload.format == QRhiTexture::RGBA8 &&
                                image.width() > 1 && image.height() > 1;
            const QRhiTexture::Flags texFlags = mipmap
                ? (QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips)
                : QRhiTexture::Flags{};
            const bool replace = !slot.detail || slot.detail->format() != upload.format ||
                slot.detail->pixelSize() != image.size() || slot.detailMipmapped != mipmap;
            if (ensureTexture(slot.detail, upload.format, image.size(), texFlags)) {
                // Keep float QImage buffers alive across non-owning fromRawData() uploads until
                // resourceUpdate() consumes the batch below.
                pinnedImages.push_back(image);
                if (!updates) updates = rhi_->nextResourceUpdateBatch();
                updates->uploadTexture(slot.detail.get(), QRhiTextureUploadDescription(
                    QRhiTextureUploadEntry(0, 0, upload.description)));
                if (mipmap) updates->generateMips(slot.detail.get());
                slot.detailMipmapped = mipmap;
                slot.detailRegion = detail.region;
            } else {
                slot.detailMipmapped = false;
            }
            rebind |= replace;
        }
        if (updates) commandBuffer->resourceUpdate(updates);
        if (rebind) {
            rebuildBindings();
            accountGpuResources();
        }
    }

    std::array<float, 4> detailTransform(int index) const {
        const auto& slot = slots_[size_t(index)];
        if (!detailVisible_[size_t(index)] || slot.detailRegion.isEmpty()) return {};
        const QRect base = slot.encodedSourceRect.isEmpty()
            ? QRect(QPoint{}, logicalSize(frames_.value(index))) : slot.encodedSourceRect;
        if (base.isEmpty()) return {};
        return {float(slot.detailRegion.x() - base.x()) / base.width(),
                float(slot.detailRegion.y() - base.y()) / base.height(),
                float(slot.detailRegion.width()) / base.width(),
                float(slot.detailRegion.height()) / base.height()};
    }

    void updateViewportTexture() {
        QRect visible;
        int sampleStep = 1;
        const QImage image = displayImages_.value(0);
        if (viewportTextureEnabled_ && presentationMode_ == 0 && frames_.size() == 1 &&
            image.format() == QImage::Format_RGBA8888 && image.sizeInBytes() > kMinimumViewportTextureBytes &&
            !itemSize_.isEmpty()) {
            const ViewState state = viewStates_.value(0);
            const QSize sourceSize = logicalSize(frames_.value(0));
            if (sourceSize == image.size()) {
                const QRectF region = ViewTransform::visibleNormalizedRect(itemSize_, sourceSize, state);
                visible = QRectF(region.x() * sourceSize.width(), region.y() * sourceSize.height(),
                                 region.width() * sourceSize.width(), region.height() * sourceSize.height())
                              .toAlignedRect().intersected(image.rect());
                const QSize outputSize = renderTarget()->pixelSize();
                const double dpr = std::max(double(outputSize.width()) / itemSize_.width(),
                                            double(outputSize.height()) / itemSize_.height());
                const double displayScale = state.pixelsPerImagePixel * dpr;
                while (sampleStep < 64 && displayScale * sampleStep <= 0.5) sampleStep *= 2;
            }
        }
        if (visible.isEmpty() ? viewportSourceRect_.isEmpty()
                              : viewportSampleStep_ == sampleStep && viewportSourceRect_.contains(visible) &&
                                    image.rect().contains(viewportSourceRect_)) {
            return;
        }
        const int margin = 64 * sampleStep;
        viewportSourceRect_ = visible.isEmpty() ? QRect{} :
            visible.adjusted(-margin, -margin, margin, margin).intersected(image.rect());
        viewportSampleStep_ = sampleStep;
        slotDirty_[0] = resourcesDirty_ = true;
    }

    QImage viewportImage(const QImage& source) const {
        if (viewportSampleStep_ == 1) return source.copy(viewportSourceRect_);
        const QSize extent = viewportSourceRect_.size();
        const int step = viewportSampleStep_;
        const QSize size((extent.width() + step - 1) / step,
                         (extent.height() + step - 1) / step);
        QImage image(size, source.format());
        if (image.isNull()) return {};
        if (source.format() == QImage::Format_RGBA8888) {
            const int sx0 = viewportSourceRect_.x();
            const int sy0 = viewportSourceRect_.y();
            const int srcW = extent.width();
            const int srcH = extent.height();
            const int dstW = size.width();
            const int dstH = size.height();
            if (!smoothDisplay_) {
                for (int y = 0; y < dstH; ++y) {
                    const uchar* sRow = source.constScanLine(sy0 + std::min(y * step, srcH - 1)) + sx0 * 4;
                    uchar* dRow = image.scanLine(y);
                    for (int x = 0; x < dstW; ++x) {
                        const int sx = std::min(x * step, srcW - 1) * 4;
                        std::memcpy(dRow + x * 4, sRow + sx, 4);
                    }
                }
                return image;
            }
            if (step == 2) {
                for (int y = 0; y < dstH; ++y) {
                    const int syA = sy0 + y * 2;
                    const int syB = sy0 + std::min(y * 2 + 1, srcH - 1);
                    const uchar* r0 = source.constScanLine(syA) + sx0 * 4;
                    const uchar* r1 = source.constScanLine(syB) + sx0 * 4;
                    uchar* dst = image.scanLine(y);
                    const int fullPairs = srcW / 2;
                    for (int x = 0; x < fullPairs; ++x) {
                        const int off = x * 8;
                        dst[x * 4 + 0] = uchar((r0[off + 0] + r0[off + 4] + r1[off + 0] + r1[off + 4] + 2) >> 2);
                        dst[x * 4 + 1] = uchar((r0[off + 1] + r0[off + 5] + r1[off + 1] + r1[off + 5] + 2) >> 2);
                        dst[x * 4 + 2] = uchar((r0[off + 2] + r0[off + 6] + r1[off + 2] + r1[off + 6] + 2) >> 2);
                        dst[x * 4 + 3] = uchar((r0[off + 3] + r0[off + 7] + r1[off + 3] + r1[off + 7] + 2) >> 2);
                    }
                    if (fullPairs < dstW) {
                        const int off = (srcW - 1) * 4;
                        for (int c = 0; c < 4; ++c)
                            dst[fullPairs * 4 + c] = uchar((r0[off + c] + r1[off + c] + 1) >> 1);
                    }
                }
                return image;
            }
            // Power-of-2 step >= 4: 4x4 stratified box average (exact for step==4,
            // bounded constant-cost anti-aliased downsample for step 8..64).
            const int subStep = std::max(1, step / 4);
            for (int y = 0; y < dstH; ++y) {
                const int yStart = y * step;
                const int yEnd = std::min(yStart + step, srcH);
                const uchar* rows[4];
                int rowCount = 0;
                for (int sy = yStart; sy < yEnd && rowCount < 4; sy += subStep)
                    rows[rowCount++] = source.constScanLine(sy0 + sy) + sx0 * 4;
                uchar* dst = image.scanLine(y);
                for (int x = 0; x < dstW; ++x) {
                    const int xStart = x * step;
                    const int xEnd = std::min(xStart + step, srcW);
                    unsigned sumR = 0, sumG = 0, sumB = 0, sumA = 0, count = 0;
                    for (int ry = 0; ry < rowCount; ++ry) {
                        const uchar* r = rows[ry];
                        int colCount = 0;
                        for (int sx = xStart; sx < xEnd && colCount < 4; sx += subStep, ++colCount) {
                            const int off = sx * 4;
                            sumR += r[off + 0];
                            sumG += r[off + 1];
                            sumB += r[off + 2];
                            sumA += r[off + 3];
                            ++count;
                        }
                    }
                    const unsigned half = count >> 1;
                    dst[x * 4 + 0] = uchar((sumR + half) / count);
                    dst[x * 4 + 1] = uchar((sumG + half) / count);
                    dst[x * 4 + 2] = uchar((sumB + half) / count);
                    dst[x * 4 + 3] = uchar((sumA + half) / count);
                }
            }
            return image;
        }
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, smoothDisplay_);
        painter.drawImage(QRectF(image.rect()), source, QRectF(viewportSourceRect_));
        painter.end();
        return image;
    }

    void rebuildResources(QRhiCommandBuffer* commandBuffer) {
        auto* updates = rhi_->nextResourceUpdateBatch();
        std::vector<QImage> pinnedImages;
        for (int index = 0; index < preparedSlotCount_; ++index) {
            if (!slotDirty_[static_cast<std::size_t>(index)]) continue;
            SlotResources& slot = slots_[static_cast<std::size_t>(index)];
            const ImageFramePtr frame = frames_.value(index);
            qint64 uploadedBytes = 0;
            slot.gpuYuv = uploadYuv(frame, slot, updates, uploadedBytes);
            slot.gpuBayer = uploadBayer(frame, slot, updates, uploadedBytes);
            // Partial native-plane allocation failure must release those resources
            // before binding the bounded CPU fallback and small dummy textures.
            if (!slot.gpuYuv) { slot.y.reset(); slot.u.reset(); slot.v.reset(); }
            if (!slot.gpuBayer) slot.raw.reset();

            QImage encoded = displayImages_.value(index);
            if (encoded.isNull() || slot.gpuYuv || slot.gpuBayer) {
                encoded = QImage(1, 1, QImage::Format_RGBA8888);
                encoded.fill(Qt::transparent);
            }
            slot.encodedSourceRect = frame ? frame->decodedRegion : QRect{};
            if (index == 0 && !viewportSourceRect_.isEmpty()) {
                QImage region = viewportImage(encoded);
                if (!region.isNull()) {
                    encoded = std::move(region);
                    slot.encodedSourceRect = viewportSourceRect_;
                }
            }
            const int maximum = rhi_->resourceLimit(QRhi::TextureSizeMax);
            if (maximum > 0 && (encoded.width() > maximum || encoded.height() > maximum))
                encoded = encoded.scaled(QSize(maximum, maximum), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            EncodedTextureUpload upload = encodedTextureUpload(encoded, highBitDepthBuffer_);
            bool mipmap = upload.format == QRhiTexture::RGBA8 &&
                          encoded.width() > 1 && encoded.height() > 1;
            QRhiTexture::Flags texFlags = mipmap
                ? (QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips)
                : QRhiTexture::Flags{};
            if (!ensureTexture(slot.encoded, upload.format, encoded.size(), texFlags)) {
                // Unsupported HDR formats and allocation pressure can still display
                // an inexpensive RGBA8 preview. Never submit a null texture.
                encoded = encoded.scaled(QSize(256, 256), Qt::KeepAspectRatio, Qt::SmoothTransformation)
                              .convertedTo(QImage::Format_RGBA8888);
                upload = encodedTextureUpload(encoded, false);
                mipmap = false;
                if (!resourceCreated(ensureTexture(slot.encoded, upload.format, encoded.size()), "encoded")) {
                    updates->release();
                    return;
                }
            }
            slot.encodedMipmapped = mipmap;
            // Pin the owning QImage until commandBuffer->resourceUpdate(updates) completes so
            // non-owning float uploads never dangle after the loop iteration ends.
            pinnedImages.push_back(encoded);
            updates->uploadTexture(
                slot.encoded.get(),
                QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, upload.description)));
            if (mipmap) updates->generateMips(slot.encoded.get());

            ensurePlaceholder(slot.y, QRhiTexture::R8, updates);
            ensurePlaceholder(slot.u, QRhiTexture::RG8, updates);
            ensurePlaceholder(slot.v, QRhiTexture::R8, updates);
            ensurePlaceholder(slot.raw, QRhiTexture::R8, updates);
            if (resourceFailure_) { updates->release(); return; }
            uploadedBytes += encoded.sizeInBytes();
            slotDirty_[static_cast<std::size_t>(index)] = false;
        }
        commandBuffer->resourceUpdate(updates);
        rebuildBindings();
        // Binding layouts stay compatible across texture content/size changes.
        resourcesDirty_ = false;
    }

    void createPipelines() {
        const auto* passDesc = renderTarget() ? renderTarget()->renderPassDescriptor() : nullptr;
        const QVector<quint32> currentFormat = passDesc ? passDesc->serializedFormat() : QVector<quint32>{};
        const int currentSamples = renderTarget() ? renderTarget()->sampleCount() : 1;
        if (!pipelinePassFormat_.isEmpty() &&
            (pipelinePassFormat_ != currentFormat || pipelineSampleCount_ != currentSamples)) {
            resetPipelines();
        }
        // All side-by-side and scissor-clipped split-compare slots share a single binding layout.
        auto* pipeline = &sidePipeline_;
        auto* bindings = slots_[0].sideBindings.get();
        const auto fragment = QStringLiteral(":/shaders/qml_side.frag.qsb");
        if (*pipeline) return;

        QRhiVertexInputLayout layout;
        layout.setBindings({{4 * sizeof(float)}});
        layout.setAttributes({
            {0, 0, QRhiVertexInputAttribute::Float2, 0},
            {0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float)},
        });
        auto* target = rhi_->newGraphicsPipeline();
        pipeline->reset(target);
        target->setShaderStages({
            {QRhiShaderStage::Vertex, loadShader(QStringLiteral(":/shaders/image.vert.qsb"))},
            {QRhiShaderStage::Fragment, loadShader(fragment)},
        });
        target->setVertexInputLayout(layout);
        target->setShaderResourceBindings(bindings);
        target->setFlags(QRhiGraphicsPipeline::UsesScissor);
        target->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
        if (resourceCreated(target->create(), "pipeline")) {
            pipelinePassFormat_ = currentFormat;
            pipelineSampleCount_ = currentSamples;
        }
    }

    QMatrix4x4 matrixFor(int slot, int sourceSlot) const {
        QMatrix4x4 matrix = rhi_->clipSpaceCorrMatrix();
        const QSize imageSize = logicalSize(frames_.value(sourceSlot));
        const QRectF cell =
            comparisonCell(slot, static_cast<int>(frames_.size()), presentationMode_, itemSize_);
        if (imageSize.isEmpty() || cell.isEmpty() || itemSize_.isEmpty()) {
            matrix.scale(0.F);
            return matrix;
        }
        const ViewState state = viewStates_.value(sourceSlot);
        const QRect sourceRect = slots_[static_cast<std::size_t>(sourceSlot)].encodedSourceRect;
        const QRectF region = sourceRect.isEmpty() ? QRectF(QPointF{}, imageSize) : QRectF(sourceRect);
        const double imageWidth = region.width() * state.pixelsPerImagePixel;
        const double imageHeight = region.height() * state.pixelsPerImagePixel;
        QPointF center = cell.topLeft() + ViewTransform::imageToWidget(
            region.center(), cell.size(), imageSize, state);
        if (detailVisible_[size_t(sourceSlot)] && !slots_[size_t(sourceSlot)].detailRegion.isEmpty() &&
            qFuzzyCompare(state.pixelsPerImagePixel, 1.0)) {
            // Odd dimensions can leave the texture half a texel off the pixel grid.
            const QPointF halfExtent(imageWidth / 2, imageHeight / 2);
            center = QPointF((center - halfExtent).toPoint()) + halfExtent;
        }
        const float ndcX = static_cast<float>(2.0 * center.x() / itemSize_.width() - 1.0);
        const float ndcY = static_cast<float>(1.0 - 2.0 * center.y() / itemSize_.height());
        QMatrix4x4 model;
        model.translate(ndcX, ndcY);
        model.scale(static_cast<float>(imageWidth / itemSize_.width()),
                    static_cast<float>(imageHeight / itemSize_.height()));
        matrix *= model;
        return matrix;
    }

    QRhiScissor scissorFor(int slot, const QSize& outputSize) const {
        const QRectF cell =
            comparisonCell(slot, static_cast<int>(frames_.size()), presentationMode_, itemSize_);
        const qreal scaleX = itemSize_.width() > 0
                                 ? static_cast<qreal>(outputSize.width()) / itemSize_.width()
                                 : 1.0;
        const qreal scaleY = itemSize_.height() > 0
                                 ? static_cast<qreal>(outputSize.height()) / itemSize_.height()
                                 : 1.0;
        const int left = std::clamp(qRound(cell.left() * scaleX), 0, outputSize.width());
        const int right = std::clamp(qRound(cell.right() * scaleX), left, outputSize.width());
        const int top = std::clamp(qRound(cell.top() * scaleY), 0, outputSize.height());
        const int bottom = std::clamp(qRound(cell.bottom() * scaleY), top, outputSize.height());
        const int width = right - left;
        const int height = bottom - top;
        // QQuickRhiItem renders into an offscreen texture that is sampled by
        // the scene graph. Its render-target Y axis is opposite to QQuickItem's
        // top-left geometry regardless of the final window backend.
        const int y = outputSize.height() - bottom;
        return {left, y, width, height};
    }

    bool ensureCommonBuffers(QRhiCommandBuffer* commandBuffer) {
        if (vertices_) return true;
        vertices_.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer,
                                        sizeof(kQuadVertices)));
        if (!resourceCreated(vertices_->create(), "vertices")) return false;
        auto* updates = rhi_->nextResourceUpdateBatch();
        updates->uploadStaticBuffer(vertices_.get(), kQuadVertices.data());
        commandBuffer->resourceUpdate(updates);
        return true;
    }

  protected:
    void initialize(QRhiCommandBuffer* commandBuffer) override {
        if (rhi_ != rhi()) {
            resetAll();
            rhi_ = rhi();
            if (rhi_) diagnostics::event(diagnostics::Level::Info, diagnostics::render(), QStringLiteral("rhi.initialized"),
                {{"backend", static_cast<int>(rhi_->backend())},
                 {"backendName", QString::fromLatin1(rhi_->backendName())},
                 {"device", QString::fromUtf8(rhi_->driverInfo().deviceName)}}, true);
            resourcesDirty_ = true;
            slotDirty_.fill(true);
        }
        if (!rhi_ || resourceFailure_) return;
        if (!ensureCommonBuffers(commandBuffer)) return;
        if (renderedImages_) accountGpuResources();
    }

    void synchronize(QQuickRhiItem* item) override {
        auto* canvas = static_cast<QmlImageCanvas*>(item);
        canvas_ = canvas;
        if (!startupSubmissionTracked_ && qEnvironmentVariableIsSet("LUMEN_STARTUP_TRACE") &&
            canvas->window() && canvas->window()->objectName() == QStringLiteral("standaloneViewerWindow"))
            startupTraceWindow_ = canvas->window();
        const QVector<ImageFramePtr> incoming = canvas->frames();
        const QSize incomingSize(qRound(canvas->width()), qRound(canvas->height()));
        notifyImageFrame_ = notifyImageFrame_ || frames_ != incoming || itemSize_ != incomingSize;
        const int incomingMode = canvas->presentationMode();
        const bool incomingHighBitDepth =
            canvas->colorBufferFormat() == QQuickRhiItem::TextureFormat::RGBA16F;
        if (frames_ != incoming || ((presentationMode_ == 0) != (incomingMode == 0)) ||
            highBitDepthBuffer_ != incomingHighBitDepth) {
            const bool modeChanged = ((presentationMode_ == 0) != (incomingMode == 0));
            const bool depthChanged = highBitDepthBuffer_ != incomingHighBitDepth;
            if (resourceFailure_) {
                // Recover from transient GPU resource failures once new frames/state arrive.
                resourceFailure_ = false;
                slotDirty_.fill(true);
            }
            for (int index = 0; index < kMaximumImages; ++index)
                slotDirty_[static_cast<std::size_t>(index)] = slotDirty_[static_cast<std::size_t>(index)] ||
                    modeChanged || depthChanged || frames_.value(index) != incoming.value(index);
            frames_ = incoming;
            highBitDepthBuffer_ = incomingHighBitDepth;
            for (const auto& frame : frames_) {
                if (!frame) continue;
                if (const auto ledger = frame->pixelOwnership.ledger()) {
                    gpuLedger_ = ledger->gpuResources();
                    break;
                }
            }
            displayImages_.clear();
            displayImages_.reserve(frames_.size());
            for (const auto& frame : frames_)
                displayImages_.append(frame && !frame->uploadImage.isNull() ? frame->uploadImage : displayImage(frame));
            resourcesDirty_ = true;
        }
        presentationMode_ = incomingMode;
        referenceSourceSlot_ = canvas->displayedSourceSlot(0);
        dividerPosition_ = canvas->dividerPosition();
        backgroundColor_ = canvas->backgroundColor();
        viewportTextureEnabled_ = canvas->viewportTextureEnabled();
        const bool incomingSmoothDisplay = canvas->smoothDisplay();
        if (smoothDisplay_ != incomingSmoothDisplay) {
            smoothDisplay_ = incomingSmoothDisplay;
            samplerDirty_ = true;
            if (!viewportSourceRect_.isEmpty() && viewportSampleStep_ > 1)
                slotDirty_[0] = resourcesDirty_ = true;
        }
        viewStates_.clear();
        viewStates_.reserve(frames_.size());
        for (int slot = 0; slot < frames_.size(); ++slot)
            viewStates_.append(canvas->effectiveViewState(slot));
        for (int slot = 0; slot < kMaximumImages; ++slot) {
            const auto& viewport = canvas->rasterViewport(slot);
            details_[size_t(slot)] = viewport.detail();
            detailVisible_[size_t(slot)] = viewport.detailVisible();
        }
        itemSize_ = QSize(qRound(canvas->width()), qRound(canvas->height()));
    }

    void render(QRhiCommandBuffer* commandBuffer) override {
        // Failed native resources are unusable even when their C++ wrapper exists.
        // Clear the canvas instead of recording uploads/bindings/draws with them.
        const auto clearFailedCanvas = [&] {
            commandBuffer->beginPass(renderTarget(), backgroundColor_, {1.F, 0});
            commandBuffer->endPass();
        };
        if (resourceFailure_ ||
            (!renderedImages_ && std::none_of(frames_.cbegin(), frames_.cend(),
                                             [](const auto& frame) { return bool(frame); })) ||
            !ensureCommonBuffers(commandBuffer) ||
            !prepareSlotBuffers()) {
            clearFailedCanvas();
            return;
        }
        updateViewportTexture();
        const bool resourcesChanged = resourcesDirty_;
        if (samplerDirty_ || !sampler_)
            rebuildSampler();
        if (resourceFailure_) { clearFailedCanvas(); return; }
        if (resourcesDirty_)
            rebuildResources(commandBuffer);
        if (resourceFailure_) { accountGpuResources(); clearFailedCanvas(); return; }
        updateDetailTextures(commandBuffer);
        if (resourceFailure_) { clearFailedCanvas(); return; }
        createPipelines();
        if (resourceFailure_) { clearFailedCanvas(); return; }

        if (resourcesChanged) accountGpuResources();

        const QSize outputSize = renderTarget()->pixelSize();
        const float dpr = (!itemSize_.isEmpty() && outputSize.width() > 0)
            ? std::max(1.0F, static_cast<float>(outputSize.width()) / static_cast<float>(itemSize_.width()))
            : 1.0F;
        QRhiResourceUpdateBatch* updates = nullptr;
        const auto ensureUpdates = [&]() -> QRhiResourceUpdateBatch* {
            if (!updates) updates = rhi_->nextResourceUpdateBatch();
            return updates;
        };
        for (int slot = 0; slot < std::min(kMaximumImages, static_cast<int>(frames_.size())); ++slot) {
            auto& res = slots_[static_cast<std::size_t>(slot)];
            const QMatrix4x4 matrix = matrixFor(slot, slot == 0 ? referenceSourceSlot_ : slot);
            if (!res.matrixValid ||
                std::memcmp(res.lastMatrix.data(), matrix.constData(), 64) != 0) {
                std::memcpy(res.lastMatrix.data(), matrix.constData(), 64);
                res.matrixValid = true;
                ensureUpdates()->updateDynamicBuffer(res.matrix.get(), 0, 64, res.lastMatrix.data());
            }
            const ImageFramePtr frame = frames_.value(slot);
            if (frame && frame->rawParameters) {
                if (res.lastRawUniformFrame != frame ||
                    res.lastRawUniformStorage != res.bayerRaw16Storage) {
                    res.lastRawUniformFrame = frame;
                    res.lastRawUniformStorage = res.bayerRaw16Storage;
                    if (frame->rawParameters->isYuv()) {
                        const auto values = makeYuvRenderUniformData(*frame->rawParameters);
                        ensureUpdates()->updateDynamicBuffer(
                            res.yuvUniform.get(), 0,
                            static_cast<quint32>(sizeof(values)), values.data());
                    } else {
                        const auto values = makeBayerRenderUniformData(
                            *frame->rawParameters, res.bayerRaw16Storage);
                        ensureUpdates()->updateDynamicBuffer(
                            res.bayerUniform.get(), 0,
                            static_cast<quint32>(sizeof(values)), values.data());
                    }
                }
            }
            const auto detail = detailTransform(slot);
            const std::array<float, 8> sourceValues{
                res.gpuYuv ? 1.F : res.gpuBayer ? 2.F : 0.F,
                dpr, 0.F, 0.F, detail[0], detail[1], detail[2], detail[3]};
            if (!res.sourceValid ||
                std::memcmp(res.lastSource.data(), sourceValues.data(), sizeof(sourceValues)) != 0) {
                res.lastSource = sourceValues;
                res.sourceValid = true;
                ensureUpdates()->updateDynamicBuffer(res.sourceUniform.get(),
                                                     0, static_cast<quint32>(sizeof(sourceValues)),
                                                     res.lastSource.data());
            }
        }

        commandBuffer->beginPass(renderTarget(), backgroundColor_, {1.F, 0}, updates);
        commandBuffer->setViewport(QRhiViewport(0, 0, static_cast<float>(outputSize.width()),
                                                static_cast<float>(outputSize.height())));
        const QRhiCommandBuffer::VertexInput input(vertices_.get(), 0);

        if (presentationMode_ != 0 && frames_.size() == 2) {
            // Render each image with its own aspect-preserving matrix and GPU shader path,
            // clipped to its side of the split divider so mismatched aspect ratios and missing
            // slot-0 frames never stretch or hide slot 1.
            const qreal scaleX = itemSize_.width() > 0
                                     ? static_cast<qreal>(outputSize.width()) / itemSize_.width()
                                     : 1.0;
            const qreal scaleY = itemSize_.height() > 0
                                     ? static_cast<qreal>(outputSize.height()) / itemSize_.height()
                                     : 1.0;
            const int splitX = std::clamp(qRound(dividerPosition_ * scaleX), 0, outputSize.width());
            const int splitTopY = std::clamp(qRound(dividerPosition_ * scaleY), 0, outputSize.height());
            const std::array<QRhiScissor, 2> splitScissors = presentationMode_ == 1
                ? std::array<QRhiScissor, 2>{
                      QRhiScissor{0, 0, splitX, outputSize.height()},
                      QRhiScissor{splitX, 0, outputSize.width() - splitX, outputSize.height()}}
                : std::array<QRhiScissor, 2>{
                      QRhiScissor{0, outputSize.height() - splitTopY, outputSize.width(), splitTopY},
                      QRhiScissor{0, 0, outputSize.width(), outputSize.height() - splitTopY}};
            for (int slot = 0; slot < 2; ++slot) {
                if (!frames_.at(slot)) continue;
                const QRhiScissor scissor = splitScissors[static_cast<std::size_t>(slot)];
                if (scissor.scissor()[2] <= 0 || scissor.scissor()[3] <= 0) continue;
                commandBuffer->setGraphicsPipeline(sidePipeline_.get());
                commandBuffer->setViewport(QRhiViewport(0, 0,
                                                        static_cast<float>(outputSize.width()),
                                                        static_cast<float>(outputSize.height())));
                commandBuffer->setVertexInput(0, 1, &input);
                commandBuffer->setShaderResources(slots_[static_cast<std::size_t>(slot)].sideBindings.get());
                commandBuffer->setScissor(scissor);
                commandBuffer->draw(6);
            }
        } else {
            for (int slot = 0; slot < frames_.size() && slot < kMaximumImages; ++slot) {
                if (!frames_.at(slot))
                    continue;
                const QRhiScissor scissor = scissorFor(slot, outputSize);
                if (scissor.scissor()[2] <= 0 || scissor.scissor()[3] <= 0)
                    continue;
                const auto index = static_cast<std::size_t>(slot);
                QRhiGraphicsPipeline* pipeline = sidePipeline_.get();
                QRhiShaderResourceBindings* bindings = slot == 0 && referenceSourceSlot_ == 1
                    ? coverBindings_.get() : slots_[index].sideBindings.get();
                commandBuffer->setGraphicsPipeline(pipeline);
                // Viewport is dynamic RHI state. Re-issue it after every
                // pipeline change; otherwise Metal can keep the first draw's
                // state while a different encoded/YUV/Bayer pipeline is bound.
                commandBuffer->setViewport(QRhiViewport(0, 0,
                                                        static_cast<float>(outputSize.width()),
                                                        static_cast<float>(outputSize.height())));
                commandBuffer->setVertexInput(0, 1, &input);
                commandBuffer->setShaderResources(bindings);
                commandBuffer->setScissor(scissor);
                commandBuffer->draw(6);
            }
        }
        commandBuffer->endPass();
        renderedImages_ = true;
        if (notifyImageFrame_ && canvas_ && frames_.value(0) && !itemSize_.isEmpty()) {
            notifyImageFrame_ = false;
            if (startupTraceWindow_ && !startupSubmissionTracked_) {
                startupSubmissionTracked_ = true;
                qInfo() << "viewer.render_thread_draw" << diagnostics::startupElapsedMs() << "ms";
                QObject::connect(startupTraceWindow_, &QQuickWindow::frameSwapped, startupTraceWindow_, [] {
                    const auto timing = diagnostics::startupContext();
                    diagnostics::event(diagnostics::Level::Info, diagnostics::startup(),
                                       QStringLiteral("viewer.first_image_submitted"), timing, false);
                    qInfo() << "viewer.first_image_submitted" << timing.value(QStringLiteral("elapsedMs")).toInt() << "ms";
                }, Qt::ConnectionType(Qt::DirectConnection | Qt::SingleShotConnection));
            }
            // A decode callback only supplies CPU data. Reveal the viewer after its texture
            // upload and draw commands exist; the following scene-graph frame removes the cover.
            const auto canvas = canvas_;
            const auto frames = frames_;
            const auto size = itemSize_;
            QMetaObject::invokeMethod(canvas, [canvas, frames, size] {
                if (canvas && canvas->frames() == frames &&
                    QSize(qRound(canvas->width()), qRound(canvas->height())) == size) {
                    emit canvas->imageFrameRendered();
                }
            }, Qt::QueuedConnection);
        }
    }
};
} // namespace

QmlImageCanvas::QmlImageCanvas(QQuickItem* parent) : QQuickRhiItem(parent) {
    setMirrorVertically(false);
    setAlphaBlending(false);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    for (auto& viewport : rasterViewports_) viewport.changed = [this] { update(); };
    rasterProbe_.changed = [this] {
        if (cursorInside_) probeHoverScenePosition(lastHoverScenePosition_, true);
    };
    connect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::refreshRasterViewports);
    connect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::updateColorBufferFormat);
    connect(this, &QQuickItem::visibleChanged, this, &QmlImageCanvas::updateHoverPolling);
    // Observe window-level movement directly via an event filter instead of polling
    // on a 62.5 Hz timer, keeping idle CPU wakeups at 0 Hz while still receiving
    // pointer movement even when Qt Quick overlay items sit above this canvas.
    connect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::attachHoverWindow);
    attachHoverWindow(window());
    connect(this, &QQuickItem::widthChanged, this,
            &QmlImageCanvas::handleItemGeometryChanged);
    connect(this, &QQuickItem::heightChanged, this,
            &QmlImageCanvas::handleItemGeometryChanged);
}

QmlImageCanvas::~QmlImageCanvas() {
    // QQuickItem re-emits its geometry and window signals while its own destructor tears the
    // scene down, which would call back into this already partially destroyed object. Release
    // the hover plumbing here, while every member is still alive.
    disconnect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::attachHoverWindow);
    disconnect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::refreshRasterViewports);
    disconnect(this, &QQuickItem::windowChanged, this, &QmlImageCanvas::updateColorBufferFormat);
    disconnect(this, &QQuickItem::visibleChanged, this, &QmlImageCanvas::updateHoverPolling);
    disconnect(this, &QQuickItem::widthChanged, this,
               &QmlImageCanvas::handleItemGeometryChanged);
    disconnect(this, &QQuickItem::heightChanged, this,
               &QmlImageCanvas::handleItemGeometryChanged);
    if (hoverWindow_) {
        hoverWindow_->removeEventFilter(this);
        disconnect(hoverWindow_, &QWindow::visibleChanged, this, &QmlImageCanvas::updateHoverPolling);
        disconnect(hoverWindow_, &QWindow::windowStateChanged, this, &QmlImageCanvas::updateHoverPolling);
    }
}

void QmlImageCanvas::itemChange(ItemChange change, const ItemChangeData& data) {
    QQuickRhiItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemVisibleHasChanged)
        refreshRasterViewports();
}

void QmlImageCanvas::handleItemGeometryChanged() {
    emit dividerPositionChanged();
    notifyNavigationChanged();
    if (cursorInside_ && pixelInspectionEnabled_ && window()) {
        probeHoverScenePosition(liveCursorScenePosition(), true);
    }
}

void QmlImageCanvas::attachHoverWindow(QWindow* window) {
    if (hoverWindow_ == window) {
        return;
    }
    if (hoverWindow_) {
        hoverWindow_->removeEventFilter(this);
        disconnect(hoverWindow_, &QWindow::visibleChanged, this, &QmlImageCanvas::updateHoverPolling);
        disconnect(hoverWindow_, &QWindow::windowStateChanged, this, &QmlImageCanvas::updateHoverPolling);
    }
    hoverWindow_ = window;
    if (hoverWindow_) {
        hoverWindow_->installEventFilter(this);
        connect(hoverWindow_, &QWindow::visibleChanged, this, &QmlImageCanvas::updateHoverPolling);
        connect(hoverWindow_, &QWindow::windowStateChanged, this, &QmlImageCanvas::updateHoverPolling);
    }
    hasLastHoverScenePosition_ = false;
    updateHoverPolling();
}

void QmlImageCanvas::updateHoverPolling() {
    const bool needed = pixelInspectionEnabled_ && isVisible() && !frames_.isEmpty() &&
        hoverWindow_ && hoverWindow_->isVisible() &&
        !hoverWindow_->windowStates().testFlag(Qt::WindowMinimized);
    if (!needed) {
        clearPixelProbe();
    } else if (cursorInside_ || liveCursorIsInside()) {
        probeHoverScenePosition(liveCursorScenePosition(), true);
    }
}

bool QmlImageCanvas::eventFilter(QObject* watched, QEvent* event) {
    if (watched != hoverWindow_) {
        return QQuickRhiItem::eventFilter(watched, event);
    }
    if (!pixelInspectionEnabled_) {
        return QQuickRhiItem::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::Enter:
        if (isVisible() && hoverWindow_ && hoverWindow_->isVisible()) {
            probeHoverScenePosition(liveCursorScenePosition());
        }
        break;
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
        probePlatformHoverPosition(static_cast<QHoverEvent*>(event)->scenePosition());
        break;
    case QEvent::MouseMove:
        probePlatformHoverPosition(static_cast<QMouseEvent*>(event)->scenePosition());
        break;
    case QEvent::Wheel:
        probePlatformHoverPosition(static_cast<QWheelEvent*>(event)->scenePosition());
        break;
    case QEvent::HoverLeave:
    case QEvent::Leave:
        // The platform also republishes a stale leave; only a cursor that really left closes the
        // readout.
        if (!liveCursorIsInside())
            clearPixelProbe();
        break;
    case QEvent::WindowDeactivate:
        clearPixelProbe();
        break;
    default:
        break;
    }
    return QQuickRhiItem::eventFilter(watched, event);
}

QPointF QmlImageCanvas::liveCursorScenePosition() const {
    const QQuickWindow* quickWindow = window();
    if (!quickWindow)
        return {};
    return QPointF(quickWindow->mapFromGlobal(QCursor::pos()));
}

bool QmlImageCanvas::liveCursorIsInside() const {
    return window() && contains(mapFromScene(liveCursorScenePosition()));
}

void QmlImageCanvas::probePlatformHoverPosition(const QPointF& scenePosition) {
    // Qt Quick can replay an earlier pointer position when it updates the scene. Discard it if
    // the cursor has moved, so a replay cannot overwrite a reading from the current position.
    if (window()) {
        const QPointF livePosition = liveCursorScenePosition();
        if (std::abs(scenePosition.x() - livePosition.x()) > kHoverPositionTolerance ||
            std::abs(scenePosition.y() - livePosition.y()) > kHoverPositionTolerance) {
            return;
        }
    }
    probeHoverScenePosition(scenePosition);
}

void QmlImageCanvas::probeHoverScenePosition(const QPointF& scenePosition, bool force) {
    if (!pixelInspectionEnabled_) {
        if (cursorInside_) clearPixelProbe();
        return;
    }
    const bool navigationChanged = lastHoverNavigationRevision_ != navigationRevision_;
    if (!force && !navigationChanged && hasLastHoverScenePosition_ &&
        scenePosition == lastHoverScenePosition_) {
        return;
    }
    lastHoverScenePosition_ = scenePosition;
    lastHoverNavigationRevision_ = navigationRevision_;
    hasLastHoverScenePosition_ = true;
    const QPointF localPosition = mapFromScene(scenePosition);
    if (contains(localPosition)) {
        cursorInside_ = true;
        emitPixelAt(localPosition);
    } else if (cursorInside_) {
        clearPixelProbe();
    }
}

void QmlImageCanvas::setPresentationMode(int mode) {
    const int bounded = std::clamp(mode, 0, 1);
    if (presentationMode_ == bounded)
        return;
    presentationMode_ = bounded;
    dividerDragging_ = false;
    unsetCursor();
    emit presentationModeChanged();
    emit dividerPositionChanged();
    notifyNavigationChanged();
    update();
}

void QmlImageCanvas::setCompareAmount(qreal amount) {
    const qreal bounded = std::clamp(amount, qreal(0), qreal(1));
    if (qFuzzyCompare(compareAmount_, bounded))
        return;
    compareAmount_ = bounded;
    emit compareAmountChanged();
    emit dividerPositionChanged();
    update();
}

void QmlImageCanvas::setSynchronized(bool enabled) {
    if (synchronized_ == enabled)
        return;
    synchronized_ = enabled;
    emit synchronizedChanged();
}

void QmlImageCanvas::setPixelInspectionEnabled(bool enabled) {
    if (pixelInspectionEnabled_ == enabled)
        return;
    pixelInspectionEnabled_ = enabled;
    emit pixelInspectionEnabledChanged();
    updateHoverPolling();
}

void QmlImageCanvas::setDragWindowWhenFit(bool enabled) {
    if (dragWindowWhenFit_ == enabled)
        return;
    dragWindowWhenFit_ = enabled;
    if (!dragWindowWhenFit_)
        windowMoveCandidate_ = false;
    emit dragWindowWhenFitChanged();
}

void QmlImageCanvas::setPreventFitUpscale(bool enabled) {
    if (preventFitUpscale_ == enabled)
        return;
    preventFitUpscale_ = enabled;
    emit preventFitUpscaleChanged();
    notifyNavigationChanged();
    update();
}

void QmlImageCanvas::setPreventZoomBelowFit(bool enabled) {
    if (preventZoomBelowFit_ == enabled)
        return;
    preventZoomBelowFit_ = enabled;
    emit preventZoomBelowFitChanged();
    notifyNavigationChanged();
}

void QmlImageCanvas::setHoldCandidate(bool active) {
    if (holdCandidate_ == active)
        return;
    holdCandidate_ = active;
    notifyNavigationChanged();
    update();
}

void QmlImageCanvas::setBackgroundColor(const QColor& color) {
    if (backgroundColor_ == color)
        return;
    backgroundColor_ = color;
    emit backgroundColorChanged();
    update();
}

void QmlImageCanvas::setSmoothDisplay(bool enabled) {
    if (smoothDisplay_ == enabled)
        return;
    smoothDisplay_ = enabled;
    emit smoothDisplayChanged();
    update();
}

void QmlImageCanvas::setViewportTextureEnabled(bool enabled) {
    if (viewportTextureEnabled_ == enabled) return;
    viewportTextureEnabled_ = enabled;
    refreshRasterViewports();
}

void QmlImageCanvas::updateColorBufferFormat() {
    bool wantHighBitDepth = DecodeOptions::preserveHighBitDepth() &&
        std::any_of(frames_.cbegin(), frames_.cend(), frameNeedsHighBitDepth);
    if (wantHighBitDepth && window() && window()->rhi() &&
        !window()->rhi()->isTextureFormatSupported(QRhiTexture::RGBA16F)) {
        wantHighBitDepth = false;
    }
    const auto targetFormat = wantHighBitDepth
        ? QQuickRhiItem::TextureFormat::RGBA16F
        : QQuickRhiItem::TextureFormat::RGBA8;
    if (colorBufferFormat() != targetFormat) {
        setColorBufferFormat(targetFormat);
    }
}

void QmlImageCanvas::setFrames(const QVector<ImageFramePtr>& frames, int changedSlot,
                               bool resetChangedView) {
    const int oldCount = static_cast<int>(frames_.size());
    frames_ = frames.mid(0, kMaximumImages);
    updateColorBufferFormat();
    updateHoverPolling();
    viewStates_.resize(frames_.size());
    probeFullResolutionRequested_.resize(frames_.size());
    if (resetChangedView && changedSlot >= 0 && changedSlot < viewStates_.size()) {
        viewStates_[changedSlot] = {};
        viewStates_[changedSlot].fitMode = FitMode::Fit;
        viewStates_[changedSlot].normalizedCenter = {0.5, 0.5};
    }
    if (oldCount != frames_.size())
        emit imageCountChanged();
    emit dividerPositionChanged();
    notifyNavigationChanged();
    update();
}

ImageFramePtr QmlImageCanvas::frameAt(int slot) const {
    return slot >= 0 && slot < frames_.size() ? frames_.at(slot) : ImageFramePtr{};
}

int QmlImageCanvas::displayedSourceSlot(int slot) const {
    if (slot == 0 && holdCandidate_ && presentationMode_ == 0 &&
        frames_.size() == 2 && frames_.at(0) && frames_.at(1)) {
        return 1;
    }
    return slot;
}

QSize QmlImageCanvas::logicalImageSize(int slot) const { return logicalSize(frameAt(slot)); }

QRectF QmlImageCanvas::cellRect(int slot) const {
    return comparisonCell(slot, static_cast<int>(frames_.size()), presentationMode_,
                          QSize(qRound(width()), qRound(height())));
}

double QmlImageCanvas::fitScaleForSlot(int slot) const {
    const QSize imageSize = logicalImageSize(slot);
    const QRectF cell = cellRect(slot);
    if (imageSize.isEmpty() || cell.isEmpty())
        return 0.0;
    const double scale = ViewTransform::fitScale(imageSize, cell.size().toSize());
    return preventFitUpscale_ ? std::min(1.0, scale) : scale;
}

ViewState QmlImageCanvas::resolvedViewState(int slot, ViewState state) const {
    if (state.fitMode == FitMode::Manual && !preventZoomBelowFit_)
        return state;
    const double fit = fitScaleForSlot(slot);
    if (fit <= 0)
        return state;
    if (state.fitMode == FitMode::Manual) {
        if (state.pixelsPerImagePixel > fit && !qFuzzyCompare(state.pixelsPerImagePixel, fit))
            return state;
        // Discard the cursor anchor at the limit and follow future window resizes.
        state.fitMode = FitMode::Fit;
        state.normalizedCenter = {0.5, 0.5};
    }
    state.pixelsPerImagePixel = fit;
    return state;
}

ViewState QmlImageCanvas::effectiveViewState(int slot) const {
    return resolvedViewState(slot, viewStates_.value(slot));
}

qreal QmlImageCanvas::dividerPosition() const {
    if (presentationMode_ == 0 || frames_.isEmpty())
        return 0.0;
    const QRectF cell = cellRect(0);
    if (cell.isEmpty())
        return 0.0;
    const int referenceSlot = !logicalImageSize(0).isEmpty() ? 0
        : (frames_.size() > 1 && !logicalImageSize(1).isEmpty() ? 1 : -1);
    if (referenceSlot < 0)
        return presentationMode_ == 1 ? cell.x() + compareAmount_ * cell.width()
                                      : cell.y() + compareAmount_ * cell.height();
    const QSize imageSize = logicalImageSize(referenceSlot);
    const QPointF imagePoint =
        presentationMode_ == 1
            ? QPointF(compareAmount_ * imageSize.width(), imageSize.height() * 0.5)
            : QPointF(imageSize.width() * 0.5, compareAmount_ * imageSize.height());
    const QPointF local =
        ViewTransform::imageToWidget(imagePoint, cell.size(),
                                     imageSize, effectiveViewState(referenceSlot));
    return presentationMode_ == 1 ? cell.x() + local.x() : cell.y() + local.y();
}

QVariantMap QmlImageCanvas::navigationState(int slot) const {
    const int sourceSlot = displayedSourceSlot(slot);
    const QSize imageSize = logicalImageSize(sourceSlot);
    const QRectF cell = (presentationMode_ != 0 && slot == 1) ? cellRect(0) : cellRect(slot);
    const ViewState state = effectiveViewState(sourceSlot);
    if (imageSize.isEmpty() || cell.isEmpty())
        return {{QStringLiteral("visible"), false}};
    const double percent = state.pixelsPerImagePixel * 100.0;
    const QString zoom = std::abs(percent - std::round(percent)) < 0.05
                             ? QStringLiteral("%1%").arg(qRound(percent))
                             : QStringLiteral("%1%").arg(QString::number(percent, 'f', 1));
    const int availableWidth = std::max(24, std::min(90, qRound(cell.width()) / 6));
    const int availableHeight = std::max(18, std::min(65, qRound(cell.height()) / 6));
    const QSize contentSize =
        imageSize.scaled(availableWidth, availableHeight, Qt::KeepAspectRatio);
    return {
        {QStringLiteral("visible"), true},
        {QStringLiteral("width"), contentSize.width() + 6},
        {QStringLiteral("height"), contentSize.height() + 6},
        {QStringLiteral("viewport"),
         ViewTransform::visibleNormalizedRect(cell.size(), imageSize, state)},
        {QStringLiteral("zoom"), zoom},
        {QStringLiteral("fit"), state.fitMode == FitMode::Fit},
        {QStringLiteral("actualPixelsAllowed"),
         !preventZoomBelowFit_ || fitScaleForSlot(sourceSlot) <= 1.0},
    };
}

void QmlImageCanvas::notifyNavigationChanged() {
    refreshRasterViewports();
    ++navigationRevision_;
    emit navigationRevisionChanged();
}

void QmlImageCanvas::refreshRasterViewports() {
    const double dpr = window() && isVisible() ? window()->effectiveDevicePixelRatio() : 0;
    for (int index = 0; index < kMaximumImages; ++index) {
        auto& viewport = rasterViewports_[size_t(index)];
        const auto frame = frameAt(index);
        viewport.setPixelLedger(frame ? frame->pixelOwnership.ledger() : nullptr);
        viewport.setSource(frame ? frame->mappedPixels : PngRaster{});
        if (!frame || frame->mappedPixels.isNull()) continue;
        // Both side-by-side and scissor-clipped split compare draw each slot with its own
        // image matrix and viewport, so each detail raster tracks its own view state.
        const auto cell = cellRect(index);
        const auto referenceSize = logicalImageSize(index);
        const auto state = effectiveViewState(index);
        const auto normalized = ViewTransform::visibleNormalizedRect(cell.size(), referenceSize, state);
        const auto size = frame->mappedPixels.size();
        const auto* image = frame->uploadImage.isNull() ? frame->qImage() : &frame->uploadImage;
        if (viewportTextureEnabled_ && frames_.size() == 1 && presentationMode_ == 0 && image &&
            image->size() == referenceSize && image->format() == QImage::Format_RGBA8888 &&
            image->sizeInBytes() > kMinimumViewportTextureBytes) {
            // This frame already uses a bounded viewport from its decoded QImage.
            viewport.setView({}, 0, 0);
            continue;
        }
        const QRect visible = QRectF(normalized.x() * size.width(), normalized.y() * size.height(),
                                    normalized.width() * size.width(), normalized.height() * size.height())
                                  .toAlignedRect();
        const double scale = state.pixelsPerImagePixel * dpr * referenceSize.width() / size.width();
        viewport.setView(visible, scale, frame->descriptor.size.width());
    }
    update();
}

void QmlImageCanvas::setViewState(int slot, const ViewState& state, bool notify,
                                  bool synchronizeViews) {
    if (slot < 0 || slot >= viewStates_.size())
        return;
    const ViewState previousSource = effectiveViewState(slot);
    const ViewState next = resolvedViewState(slot, state);
    viewStates_[slot] = next;
    if (preventZoomBelowFit_ && next == previousSource)
        return;
    const QSize sourceImageSize = logicalImageSize(slot);
    if (synchronized_ && synchronizeViews && !sourceImageSize.isEmpty()) {
        for (int target = 0; target < viewStates_.size(); ++target) {
            if (target == slot)
                continue;
            const QSize targetImageSize = logicalImageSize(target);
            if (targetImageSize.isEmpty())
                continue;
            viewStates_[target] = syncGroup_.relativelySynchronizedState(
                previousSource, next, sourceImageSize, effectiveViewState(target), targetImageSize);
        }
    }
    if (notify)
        emit viewStateChanged(slot, next);
    emit dividerPositionChanged();
    notifyNavigationChanged();
    update();
}

void QmlImageCanvas::zoomBy(qreal factor, int slot) {
    if (!(factor > 0.0) || frames_.isEmpty())
        return;
    const int clampedSlot = std::clamp(slot, 0, static_cast<int>(frames_.size()) - 1);
    const int sourceSlot = displayedSourceSlot(clampedSlot);
    const QSize imageSize = logicalImageSize(sourceSlot);
    const QRectF cell = (presentationMode_ != 0 && clampedSlot == 1) ? cellRect(0) : cellRect(clampedSlot);
    if (imageSize.isEmpty() || cell.isEmpty())
        return;
    const ViewState state = effectiveViewState(sourceSlot);
    const double scale = state.pixelsPerImagePixel * factor;
    const QPointF center(cell.width() * 0.5, cell.height() * 0.5);
    setViewState(sourceSlot,
                 ViewTransform::zoomAt(state, scale, center, cell.size(), imageSize),
                 true, synchronized_);
}

void QmlImageCanvas::fitAll() {
    dragging_ = false;
    windowMoveCandidate_ = false;
    activeSlot_ = -1;
    unsetCursor();
    for (int slot = 0; slot < viewStates_.size(); ++slot) {
        viewStates_[slot] = {};
        viewStates_[slot].fitMode = FitMode::Fit;
        viewStates_[slot].normalizedCenter = {0.5, 0.5};
        emit viewStateChanged(slot, effectiveViewState(slot));
    }
    emit dividerPositionChanged();
    notifyNavigationChanged();
    update();
}

void QmlImageCanvas::actualPixelsAll() {
    for (int slot = 0; slot < viewStates_.size(); ++slot) {
        ViewState state = viewStates_.at(slot);
        state.fitMode = FitMode::Manual;
        state.pixelsPerImagePixel = 1.0;
        state.normalizedCenter = {0.5, 0.5};
        state = resolvedViewState(slot, state);
        viewStates_[slot] = state;
        emit viewStateChanged(slot, state);
    }
    emit dividerPositionChanged();
    notifyNavigationChanged();
    update();
}

int QmlImageCanvas::slotAt(const QPointF& position) const {
    if (presentationMode_ != 0) {
        if (frames_.isEmpty())
            return -1;
        if (frames_.size() >= 2) {
            const qreal pointer = presentationMode_ == 1 ? position.x() : position.y();
            if (pointer > dividerPosition())
                return 1;
        }
        return 0;
    }
    for (int slot = 0; slot < frames_.size(); ++slot)
        if (cellRect(slot).contains(position))
            return slot;
    return -1;
}

QPointF QmlImageCanvas::normalizedPoint(int slot, const QPointF& position) const {
    const QSize imageSize = logicalImageSize(slot);
    const QRectF cell = cellRect(slot);
    if (imageSize.isEmpty() || cell.isEmpty())
        return {};
    const QPointF local = position - cell.topLeft();
    const QPointF image =
        ViewTransform::widgetToImage(local, cell.size(),
                                     imageSize, effectiveViewState(slot));
    return {std::clamp(image.x() / imageSize.width(), 0.0, 1.0),
            std::clamp(image.y() / imageSize.height(), 0.0, 1.0)};
}

void QmlImageCanvas::emitPixelAt(const QPointF& position) {
    if (!pixelInspectionEnabled_) {
        return;
    }
    const int slot = slotAt(position);
    const int sourceSlot = displayedSourceSlot(slot);
    const QSize imageSize = logicalImageSize(sourceSlot);
    const ImageFramePtr frame = frameAt(sourceSlot);
    if (!frame || imageSize.isEmpty()) {
        rasterProbe_.clear();
        emit pixelHovered(sourceSlot, {}, {}, false);
        return;
    }
    const QRectF cell = cellRect(slot);
    const auto pixel = ViewTransform::imagePixelAtWidgetPoint(
        position - cell.topLeft(), cell.size(), imageSize, effectiveViewState(sourceSlot));
    if (!pixel) {
        rasterProbe_.clear();
        emit pixelHovered(sourceSlot, {}, {}, false);
        return;
    }
    ComparisonPixelSample sample;
    if (frame->mappedPixels.tiles) {
        if (!sampleRasterOnHover_) {
            emit pixelHovered(sourceSlot, *pixel, {}, true);
            return;
        }
        rasterProbe_.request(frame, *pixel, imageSize);
        if (const auto* ready = rasterProbe_.sample()) sample = *ready;
        else {
            // Use the existing loading message without requesting another decode.
            sample.sourceSamplesPending = true;
            emit pixelHovered(sourceSlot, *pixel, sample.sourceValueText(), true);
            return;
        }
    } else {
        rasterProbe_.clear();
        sample = ComparisonPixelProbe::sampleAtLogicalPixel(*frame, *pixel, imageSize);
    }
    if (sample.sourceSamplesPending && sourceSlot < probeFullResolutionRequested_.size() &&
        probeFullResolutionRequested_.at(sourceSlot) != frame.get()) {
        probeFullResolutionRequested_[sourceSlot] = frame.get();
        emit pixelProbeFullResolutionRequested(sourceSlot);
    }
    emit pixelHovered(sourceSlot, *pixel, sample.sourceValueText(), sample.valid);
}

void QmlImageCanvas::probePixelAt(const QPointF& position) {
    probePlatformHoverPosition(mapToScene(position));
}

void QmlImageCanvas::clearPixelProbe() {
    const bool wasInside = cursorInside_;
    cursorInside_ = false;
    hasLastHoverScenePosition_ = false;
    rasterProbe_.clear();
    if (wasInside) {
        // Qt publishes a leave to both the window and the item, so clearing stays idempotent.
        emit pixelHovered(-1, {}, {}, false);
    }
}

void QmlImageCanvas::wheelEvent(QWheelEvent* event) {
    const int slot = slotAt(event->position());
    const int sourceSlot = displayedSourceSlot(slot);
    const QSize imageSize = logicalImageSize(sourceSlot);
    const QRectF cell = cellRect(slot);
    if (slot < 0 || imageSize.isEmpty() || cell.isEmpty()) {
        event->ignore();
        return;
    }
    const ViewState state = effectiveViewState(sourceSlot);
    const double scale = state.pixelsPerImagePixel * std::pow(1.2, event->angleDelta().y() / 120.0);
    const QPointF local = event->position() - cell.topLeft();
    const bool controlHeld = isIndependentViewAdjustment(event->modifiers());
    setViewState(sourceSlot,
                 ViewTransform::zoomAt(state, scale, local,
                                       cell.size(),
                                       imageSize),
                 true, !controlHeld);
    // The zoom anchors on the cursor, so the pixel below it changes even when the pointer
    // does not move. Probing with this exact event position keeps the reported pixel aligned
    // with the magnified image instead of waiting for the rounded cursor poll.
    probeHoverScenePosition(event->scenePosition(), true);
    event->accept();
}

void QmlImageCanvas::mousePressEvent(QMouseEvent* event) {
    activeSlot_ = slotAt(event->position());
    int activatedSlot = activeSlot_;
    if (presentationMode_ == 1 && frames_.size() >= 2 && event->position().x() > dividerPosition())
        activatedSlot = 1;
    if (event->button() != Qt::LeftButton || activeSlot_ < 0 ||
        logicalImageSize(activeSlot_).isEmpty()) {
        if (activatedSlot >= 0)
            emit slotActivated(activatedSlot);
        event->ignore();
        return;
    }
    if (presentationMode_ != 0) {
        const qreal pointer =
            presentationMode_ == 1 ? event->position().x() : event->position().y();
        if (std::abs(pointer - dividerPosition()) <= 12.0)
            dividerDragging_ = true;
    }
    if (!dividerDragging_) {
        if (activatedSlot >= 0)
            emit slotActivated(activatedSlot);
        const int sourceSlot = displayedSourceSlot(activeSlot_);
        const QSize imageSize = logicalImageSize(sourceSlot);
        const QRectF cell = cellRect(activeSlot_);
        const ViewState state = effectiveViewState(sourceSlot);
        const bool imageFitsViewport =
            state.fitMode == FitMode::Fit ||
            (imageSize.width() * state.pixelsPerImagePixel <= cell.width() + 0.5 &&
             imageSize.height() * state.pixelsPerImagePixel <= cell.height() + 0.5);
        windowMoveCandidate_ = dragWindowWhenFit_ && presentationMode_ == 0 && imageFitsViewport &&
            window() && window()->visibility() == QWindow::Windowed;
        dragging_ = !windowMoveCandidate_;
        pressMousePosition_ = event->position();
        lastMousePosition_ = event->position();
    }
    event->accept();
}

void QmlImageCanvas::mouseMoveEvent(QMouseEvent* event) {
    probeHoverScenePosition(event->scenePosition());
    if (windowMoveCandidate_) {
        const int threshold = QGuiApplication::styleHints()
            ? QGuiApplication::styleHints()->startDragDistance() : 10;
        const QPointF delta = event->position() - pressMousePosition_;
        if (std::hypot(delta.x(), delta.y()) >= threshold) {
            windowMoveCandidate_ = false;
            if (window() && window()->visibility() == QWindow::Windowed)
                window()->startSystemMove();
        }
        event->accept();
        return;
    }
    if (dividerDragging_) {
        const int referenceSlot = !logicalImageSize(0).isEmpty() ? 0
            : (frames_.size() > 1 && !logicalImageSize(1).isEmpty() ? 1 : -1);
        const QPointF normalized = referenceSlot >= 0
            ? normalizedPoint(referenceSlot, event->position())
            : QPointF(width() > 0 ? std::clamp(event->position().x() / width(), 0.0, 1.0) : 0.5,
                      height() > 0 ? std::clamp(event->position().y() / height(), 0.0, 1.0) : 0.5);
        setCompareAmount(presentationMode_ == 1 ? normalized.x() : normalized.y());
        event->accept();
        return;
    }
    if (dragging_ && activeSlot_ >= 0) {
        const int sourceSlot = displayedSourceSlot(activeSlot_);
        const ViewState state = effectiveViewState(sourceSlot);
        const bool controlHeld = isIndependentViewAdjustment(event->modifiers());
        setViewState(sourceSlot,
                     ViewTransform::panBy(state, event->position() - lastMousePosition_,
                                          logicalImageSize(sourceSlot)),
                     true, !controlHeld);
        lastMousePosition_ = event->position();
        event->accept();
        return;
    }
    if (presentationMode_ != 0) {
        const qreal pointer =
            presentationMode_ == 1 ? event->position().x() : event->position().y();
        if (std::abs(pointer - dividerPosition()) <= 12.0)
            setCursor(presentationMode_ == 1 ? Qt::SplitHCursor : Qt::SplitVCursor);
        else
            unsetCursor();
    }
    QQuickRhiItem::mouseMoveEvent(event);
}

void QmlImageCanvas::mouseReleaseEvent(QMouseEvent* event) {
    dragging_ = false;
    dividerDragging_ = false;
    windowMoveCandidate_ = false;
    activeSlot_ = -1;
    unsetCursor();
    QQuickRhiItem::mouseReleaseEvent(event);
}

void QmlImageCanvas::hoverMoveEvent(QHoverEvent* event) {
    probePlatformHoverPosition(event->scenePosition());
    if (presentationMode_ != 0 && !dragging_ && !dividerDragging_) {
        const qreal pointer =
            presentationMode_ == 1 ? event->position().x() : event->position().y();
        if (std::abs(pointer - dividerPosition()) <= 12.0)
            setCursor(presentationMode_ == 1 ? Qt::SplitHCursor : Qt::SplitVCursor);
        else
            unsetCursor();
    }
    QQuickRhiItem::hoverMoveEvent(event);
}

void QmlImageCanvas::hoverLeaveEvent(QHoverEvent* event) {
    unsetCursor();
    if (!liveCursorIsInside())
        clearPixelProbe();
    QQuickRhiItem::hoverLeaveEvent(event);
}

QQuickRhiItemRenderer* QmlImageCanvas::createRenderer() { return new Renderer; }
} // namespace mvpview
