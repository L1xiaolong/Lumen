#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstdint>

namespace mvpview {

enum class ImageFormatCategory : std::uint8_t {
    Folder = 0,
    Standard = 1,
    Raw = 2,
    Yuv = 3,
    Hdr = 4,
};

enum ImageFormatCapability : std::uint32_t {
    FormatCapNone = 0,
    FormatCapEditable = 1u << 0,
    FormatCapCameraRaw = 1u << 1,
    FormatCapRawBuffer = 1u << 2,
    FormatCapMultiFrame = 1u << 3,
    FormatCapHdr = 1u << 4,
    FormatCapJxlExr = 1u << 5,
    FormatCapRawBadge = 1u << 6,
};

struct ImageFormatDescriptor {
    QString suffix;
    QByteArray canonicalQtFormat;
    ImageFormatCategory category = ImageFormatCategory::Standard;
    std::uint32_t capabilities = FormatCapNone;
};

// Single source of truth for image format extensions, capabilities, badge
// classification, and editability across core, io, browser, platform, and QML.
class FormatRegistry final {
  public:
    [[nodiscard]] static const QStringList& cameraRawSuffixes();
    [[nodiscard]] static const QStringList& jxlExrSuffixes();
    [[nodiscard]] static const QStringList& rawBufferSuffixes();
    [[nodiscard]] static const QStringList& editableSuffixes();

    [[nodiscard]] static QString suffixFromPath(QStringView path);
    [[nodiscard]] static QString normalizedSuffix(QStringView suffixOrPath);

    [[nodiscard]] static bool isCameraRawSuffix(QStringView suffix);
    [[nodiscard]] static bool isJxlExrSuffix(QStringView suffix);
    [[nodiscard]] static bool isRawBufferSuffix(QStringView suffix);
    [[nodiscard]] static bool isRawBadgeSuffix(QStringView suffix);
    [[nodiscard]] static bool isHdrSuffix(QStringView suffix);
    [[nodiscard]] static bool isEditableSuffix(QStringView suffix);
    [[nodiscard]] static bool isMultiFrameSuffix(QStringView suffix);

    [[nodiscard]] static QByteArray canonicalQtFormat(QStringView suffix);
    [[nodiscard]] static ImageFormatCategory classifySuffix(QStringView suffix);
    [[nodiscard]] static std::uint32_t capabilitiesForSuffix(QStringView suffix);
    [[nodiscard]] static QString detectMagicSuffix(QByteArrayView header);
};

} // namespace mvpview
