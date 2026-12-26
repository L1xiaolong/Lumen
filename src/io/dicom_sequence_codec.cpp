#include "io/sequence_image_codec.h"

#include "core/platform_path.h"

#include <QFile>

#include <dcmtk/config/osconfig.h>
#include <dcmtk/dcmdata/dcvrat.h>
#include <dcmtk/dcmdata/dcistrmf.h>
#include <dcmtk/dcmdata/dcostrma.h>
#include <dcmtk/dcmdata/dcrledrg.h>
#include <dcmtk/dcmdata/dctk.h>
#include <dcmtk/dcmimage/diregist.h>
#include <dcmtk/dcmimgle/dcmimage.h>
#include <dcmtk/dcmjpeg/djdecode.h>
#include <dcmtk/dcmjpls/djdecode.h>

#include <cstring>
#include <mutex>

namespace mvpview {
namespace {

OFFilename makeDicomFilename(const QString& path) {
#if defined(Q_OS_WIN) && defined(WIDE_CHAR_FILE_IO_FUNCTIONS)
    const QString nativePath = PlatformPath::toWin32LongPath(path);
    return OFFilename(reinterpret_cast<const wchar_t*>(nativePath.utf16()));
#else
    return OFFilename(QFile::encodeName(path).constData());
#endif
}

class FileProducer final : public DcmProducer {
  public:
    FileProducer(const QString& path, qint64 offset)
        : file_(PlatformPath::toWin32LongPath(path)) {
        okay_ = file_.open(QIODevice::ReadOnly) && file_.seek(offset);
    }
    OFBool good() const override { return okay_; }
    OFCondition status() const override { return okay_ ? OFCondition(EC_Normal) : OFCondition(EC_InvalidStream); }
    OFBool eos() override { return !okay_ || file_.atEnd(); }
    offile_off_t avail() override { return okay_ ? file_.size() - file_.pos() : 0; }
    offile_off_t read(void* buffer, offile_off_t size) override {
        if (!okay_) return 0;
        const auto bytes = file_.read(static_cast<char*>(buffer), size);
        okay_ = bytes >= 0;
        return okay_ ? bytes : 0;
    }
    offile_off_t skip(offile_off_t size) override {
        if (!okay_ || size < 0) return 0;
        const auto bytes = std::min<qint64>(size, avail());
        okay_ = file_.seek(file_.pos() + bytes);
        return okay_ ? bytes : 0;
    }
    void putback(offile_off_t size) override {
        okay_ = okay_ && size >= 0 && size <= file_.pos() && file_.seek(file_.pos() - size);
    }
  private:
    QFile file_;
    bool okay_ = false;
};

class InputStream final : public DcmInputStream {
  public:
    explicit InputStream(const QString& path, qint64 offset = 0)
        : DcmInputStream(&source_), source_(path, offset), path_(path), offset_(offset) {}

    DcmInputStreamFactory* newFactory() const override {
        // The native factory type supplies the filename to DCMTK's file cache.
        class Factory final : public DcmInputFileStreamFactory {
          public:
            Factory(const QString& path, qint64 offset)
                : DcmInputFileStreamFactory(makeDicomFilename(path), offset),
                  path_(path), offset_(offset) {}
            DcmInputStream* create() const override { return new InputStream(path_, offset_); }
            DcmInputStreamFactory* clone() const override { return new Factory(path_, offset_); }
          private:
            QString path_;
            qint64 offset_;
        };
        // A deflate filter changes the byte offsets. Its values must be read inline.
        if (compressed_) return nullptr;
        return new Factory(path_, offset_ + tell());
    }
    OFCondition installCompressionFilter(E_StreamCompression type) override {
        const auto result = DcmInputStream::installCompressionFilter(type);
        if (result.good()) compressed_ = true;
        return result;
    }
  private:
    FileProducer source_;
    QString path_;
    qint64 offset_;
    bool compressed_ = false;
};

class FileConsumer final : public DcmConsumer {
  public:
    explicit FileConsumer(QIODevice& output) : output_(output) {}
    OFBool good() const override { return okay_; }
    OFCondition status() const override { return okay_ ? OFCondition(EC_Normal) : OFCondition(EC_InvalidStream); }
    OFBool isFlushed() const override { return OFTrue; }
    offile_off_t avail() const override { return okay_ ? std::numeric_limits<offile_off_t>::max() : 0; }
    offile_off_t write(const void* buffer, offile_off_t size) override {
        if (!okay_) return 0;
        const auto bytes = output_.write(static_cast<const char*>(buffer), size);
        okay_ = bytes == size;
        return qMax<qint64>(0, bytes);
    }
    void flush() override {}
  private:
    QIODevice& output_;
    bool okay_ = true;
};

class OutputStream final : public DcmOutputStream {
  public:
    explicit OutputStream(QIODevice& output) : DcmOutputStream(&sink_), sink_(output) {}
  private:
    FileConsumer sink_;
};

void registerDecoders() {
    static std::once_flag once;
    std::call_once(once, [] {
        DJDecoderRegistration::registerCodecs(EDC_photometricInterpretation, EUC_never, EPC_colorByPixel);
        DJLSDecoderRegistration::registerCodecs(EJLSUC_never, EJLSPC_colorByPixel);
        DcmRLEDecoderRegistration::registerCodecs();
    });
}

bool readDicom(DcmFileFormat& file, const QString& path) {
    registerDecoders();
    InputStream input(path);
    if (!input.good()) return false;
    file.transferInit();
    const auto status = file.read(input);
    file.transferEnd();
    return status.good();
}

int frameCount(DcmDataset& dataset) {
    long count = 1;
    if (dataset.tagExists(DCM_NumberOfFrames) &&
        dataset.findAndGetLongInt(DCM_NumberOfFrames, count).bad()) return 0;
    return count > 0 && count <= INT_MAX ? int(count) : 0;
}

bool keepPerFrameValues(DcmDataset& dataset, int count, int index) {
    DcmSequenceOfItems* groups = nullptr;
    if (dataset.findAndGetSequence(DCM_PerFrameFunctionalGroupsSequence, groups).good() && groups) {
        if (groups->card() != static_cast<unsigned long>(count)) return false;
        auto frame = std::unique_ptr<DcmItem>(groups->remove(static_cast<unsigned long>(index)));
        if (!frame || groups->clear().bad() || groups->append(frame.get()).bad()) return false;
        frame.release();
    }
    DcmElement* pointer = nullptr;
    if (dataset.findAndGetElement(DCM_FrameIncrementPointer, pointer).good()) {
        auto* tags = dynamic_cast<DcmAttributeTag*>(pointer);
        if (!tags) return false;
        for (unsigned long position = 0; position < tags->getVM(); ++position) {
            DcmTagKey tag;
            DcmElement* vector = nullptr;
            if (tags->getTagVal(tag, position).good() &&
                dataset.findAndGetElement(tag, vector).good() &&
                vector->getVM() == static_cast<unsigned long>(count) &&
                vector->ident() != EVR_SQ) {
                OFString selected;
                if (tag == DCM_FrameTimeVector) selected = "0";
                else if (vector->getOFString(selected, static_cast<unsigned long>(index)).bad()) return false;
                if (vector->putString(selected.c_str()).bad()) return false;
            }
        }
    }
    return true;
}

} // namespace

bool isDicomFrameFormat(const QString& format) {
    return format == QStringLiteral("dcm") || format == QStringLiteral("dicom");
}

SequenceImage readDicomFrame(const DecodeRequest& request, const QString& format) {
    const SequenceImage invalid{{}, 1, format, QCoreApplication::translate("ImageDecoder", "Could not decode the requested DICOM frame")};
    DcmFileFormat file;
    if (!readDicom(file, request.path)) return invalid;
    auto& dataset = *file.getDataset();
    const int index = request.frameIndex.value_or(0);
    const int count = frameCount(dataset);
    Uint16 columns = 0, rows = 0;
    if (index >= count || dataset.findAndGetUint16(DCM_Columns, columns).bad() ||
        dataset.findAndGetUint16(DCM_Rows, rows).bad() || !columns || !rows ||
        !request.prepareAllocation(estimatedPixelBytes(QSize(columns, rows), 32))) return invalid;

    DicomImage frame(&file, EXS_Unknown, CIF_UsePartialAccessToPixelData,
                     static_cast<unsigned long>(index), 1);
    if (frame.getStatus() != EIS_Normal || request.isCancelled() ||
        frame.getWidth() != columns || frame.getHeight() != rows) return invalid;
    const bool monochrome = frame.isMonochrome();
    if (monochrome && (!frame.getWindowCount() || !frame.setWindow(0))) frame.setMinMaxWindow();
    const auto* bytes = static_cast<const uchar*>(frame.getOutputData(monochrome ? 16 : 8));
    if (!bytes) return invalid;
    QImage image(columns, rows, monochrome ? QImage::Format_Grayscale16 : QImage::Format_RGB888);
    if (image.isNull()) return invalid;
    const std::size_t rowBytes = std::size_t(columns) * (monochrome ? 2 : 3);
    for (int row = 0; row < rows; ++row) {
        if (request.isCancelled()) return invalid;
        std::memcpy(image.scanLine(row), bytes + std::size_t(row) * rowBytes, rowBytes);
    }
    return {std::move(image), count, format, {}};
}

QString copyDicomFrame(QIODevice& output, const QString& source, int index) {
    const auto error = QCoreApplication::translate("ImageDecoder", "Could not extract the original DICOM frame");
    DcmFileFormat file;
    if (!readDicom(file, source)) return error;
    auto& dataset = *file.getDataset();
    const int count = frameCount(dataset);
    DcmElement* pixelData = nullptr;
    Uint16 bitsAllocated = 0;
    if (index < 0 || index >= count ||
        dataset.findAndGetUint16(DCM_BitsAllocated, bitsAllocated).bad() ||
        (bitsAllocated != 8 && bitsAllocated != 16 && bitsAllocated != 32) ||
        dataset.findAndGetElement(DCM_PixelData, pixelData).bad()) return error;
    const DcmXfer sourceTransfer(dataset.getOriginalXfer());
    const bool compressed = sourceTransfer.isPixelDataCompressed();
    Uint32 frameBytes = 0;
    if (pixelData->getUncompressedFrameSize(&dataset, frameBytes, !compressed).bad() ||
        !frameBytes || frameBytes > 512u * 1024 * 1024) return error;
    const Uint32 padded = frameBytes + (frameBytes & 1u);
    std::vector<Uint16> samples(padded / 2);
    Uint32 fragment = 0;
    OFString colorModel;
    auto status = pixelData->getUncompressedFrame(&dataset, Uint32(index), fragment, samples.data(), padded, colorModel);
    if (status.bad() && sourceTransfer.usesEncapsulatedFormat() && index > 0) {
        // An encapsulated sequence with an empty offset table may require traversal from frame zero.
        fragment = 0;
        for (int current = 0; current <= index; ++current) {
            status = pixelData->getUncompressedFrame(&dataset, Uint32(current), fragment, samples.data(), padded, colorModel);
            if (status.bad()) return error;
        }
    }
    if (status.bad() || !keepPerFrameValues(dataset, count, index)) return error;
    if (frameBytes & 1u) reinterpret_cast<Uint8*>(samples.data())[frameBytes] = 0;
    const DcmTag pixelTag(DCM_PixelData, bitsAllocated == 8 ? EVR_OB : EVR_OW);
    status = bitsAllocated == 8
        ? dataset.putAndInsertUint8Array(pixelTag, reinterpret_cast<const Uint8*>(samples.data()), padded)
        : dataset.putAndInsertUint16Array(pixelTag, samples.data(), padded / 2);
    if (status.bad() || dataset.putAndInsertString(DCM_NumberOfFrames, "1").bad()) return error;
    if (compressed && !colorModel.empty() &&
        dataset.putAndInsertString(DCM_PhotometricInterpretation, colorModel.c_str()).bad()) return error;
    // JPEG and JPEG-LS are registered to return color-by-pixel. RLE retains the original layout.
    Uint16 components = 0;
    if (compressed && dataset.getOriginalXfer() != EXS_RLELossless &&
        dataset.findAndGetUint16(DCM_SamplesPerPixel, components).good() && components > 1 &&
        dataset.putAndInsertUint16(DCM_PlanarConfiguration, 0).bad()) return error;

    for (const auto& tag : {DCM_ConcatenationUID, DCM_InConcatenationNumber, DCM_InConcatenationTotalNumber,
                            DCM_ConcatenationFrameOffsetNumber, DCM_SOPInstanceUIDOfConcatenationSource,
                            DCM_DigitalSignaturesSequence, DCM_MACParametersSequence, DCM_ExtendedOffsetTable,
                            DCM_ExtendedOffsetTableLengths, DCM_EncapsulatedPixelDataValueTotalLength}) {
        dataset.findAndDeleteElement(tag);
    }
    char uid[100];
    if (dataset.putAndInsertString(DCM_SOPInstanceUID, dcmGenerateUniqueIdentifier(uid, SITE_INSTANCE_UID_ROOT)).bad())
        return error;
    OutputStream stream(output);
    file.transferInit();
    status = file.write(stream, EXS_LittleEndianExplicit, EET_UndefinedLength, nullptr, EGL_recalcGL,
                        EPD_withoutPadding, 0, 0, 0, EWM_createNewMeta);
    file.transferEnd();
    stream.flush();
    return status.good() && stream.good() ? QString{} : error;
}

} // namespace mvpview
