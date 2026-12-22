#include "core/format_registry.h"

#include <QHash>

#include <algorithm>

namespace mvpview {
namespace {

struct RegistryTables {
    QStringList cameraRaw;
    QStringList jxlExr;
    QStringList rawBuffers;
    QStringList editable;
    QSet<QString> cameraRawSet;
    QSet<QString> rawBadgeSet;
    QSet<QString> hdrSet;
    QSet<QString> editableSet;
    QSet<QString> multiFrameSet;

    RegistryTables() {
        cameraRaw = {
            QStringLiteral("dng"), QStringLiteral("cr2"), QStringLiteral("cr3"),
            QStringLiteral("crw"), QStringLiteral("nef"), QStringLiteral("nrw"),
            QStringLiteral("arw"), QStringLiteral("sr2"), QStringLiteral("srf"),
            QStringLiteral("raf"), QStringLiteral("rw2"), QStringLiteral("orf"),
            QStringLiteral("pef"), QStringLiteral("srw"), QStringLiteral("x3f"),
            QStringLiteral("rwl"),
        };
        jxlExr = {QStringLiteral("jxl"), QStringLiteral("exr")};
        rawBuffers = {QStringLiteral("raw"), QStringLiteral("yuv"), QStringLiteral("rkraw")};
        editable = {
            QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
            QStringLiteral("bmp"), QStringLiteral("dib"),  QStringLiteral("raw"),
            QStringLiteral("yuv"), QStringLiteral("rkraw"),
        };

        for (const QString& s : cameraRaw) cameraRawSet.insert(s);

        rawBadgeSet = cameraRawSet;
        for (const QString& extra : {
                 QStringLiteral("raw"), QStringLiteral("rkraw"), QStringLiteral("orw"),
                 QStringLiteral("iiq"), QStringLiteral("3fr"),   QStringLiteral("erf"),
                 QStringLiteral("mef"), QStringLiteral("mos"),   QStringLiteral("mrw"),
             }) {
            rawBadgeSet.insert(extra);
        }

        hdrSet = {QStringLiteral("exr"), QStringLiteral("jxl"), QStringLiteral("hdr")};
        for (const QString& s : editable) editableSet.insert(s);
        multiFrameSet = {
            QStringLiteral("gif"), QStringLiteral("webp"), QStringLiteral("tif"),
            QStringLiteral("tiff"), QStringLiteral("mpo"), QStringLiteral("apng"),
            QStringLiteral("dcm"), QStringLiteral("dicom"),
        };
    }
};

const RegistryTables& tables() {
    static const RegistryTables t;
    return t;
}

QString toLowerSuffix(QStringView suffix) {
    QString s = suffix.toString().trimmed().toLower();
    if (s.startsWith(QLatin1Char('.'))) s.remove(0, 1);
    return s;
}

} // namespace

const QStringList& FormatRegistry::cameraRawSuffixes() { return tables().cameraRaw; }
const QStringList& FormatRegistry::jxlExrSuffixes() { return tables().jxlExr; }
const QStringList& FormatRegistry::rawBufferSuffixes() { return tables().rawBuffers; }
const QStringList& FormatRegistry::editableSuffixes() { return tables().editable; }

QString FormatRegistry::suffixFromPath(QStringView path) {
    qsizetype lastSlash = -1;
    qsizetype lastDot = -1;
    for (qsizetype i = path.size() - 1; i >= 0; --i) {
        const char16_t ch = path[i].unicode();
        if (ch == '/' || ch == '\\') {
            lastSlash = i;
            break;
        }
        if (ch == '.' && lastDot < 0) {
            lastDot = i;
        }
    }
    if (lastDot <= lastSlash + 1 || lastDot + 1 >= path.size()) return {};
    return path.mid(lastDot + 1).toString().toLower();
}

QString FormatRegistry::normalizedSuffix(QStringView suffixOrPath) {
    if (suffixOrPath.contains(QLatin1Char('/')) || suffixOrPath.contains(QLatin1Char('\\'))) {
        return suffixFromPath(suffixOrPath);
    }
    const qsizetype dot = suffixOrPath.lastIndexOf(QLatin1Char('.'));
    if (dot > 0 && dot + 1 < suffixOrPath.size()) {
        return suffixOrPath.mid(dot + 1).toString().toLower();
    }
    return toLowerSuffix(suffixOrPath);
}

bool FormatRegistry::isCameraRawSuffix(QStringView suffix) {
    return tables().cameraRawSet.contains(toLowerSuffix(suffix));
}

bool FormatRegistry::isJxlExrSuffix(QStringView suffix) {
    const QString lower = toLowerSuffix(suffix);
    return lower == QStringLiteral("jxl") || lower == QStringLiteral("exr");
}

bool FormatRegistry::isRawBufferSuffix(QStringView suffix) {
    const QString lower = toLowerSuffix(suffix);
    return lower == QStringLiteral("raw") || lower == QStringLiteral("yuv") ||
           lower == QStringLiteral("rkraw");
}

bool FormatRegistry::isRawBadgeSuffix(QStringView suffix) {
    return tables().rawBadgeSet.contains(toLowerSuffix(suffix));
}

bool FormatRegistry::isHdrSuffix(QStringView suffix) {
    return tables().hdrSet.contains(toLowerSuffix(suffix));
}

bool FormatRegistry::isEditableSuffix(QStringView suffix) {
    return tables().editableSet.contains(toLowerSuffix(suffix));
}

bool FormatRegistry::isMultiFrameSuffix(QStringView suffix) {
    return tables().multiFrameSet.contains(toLowerSuffix(suffix));
}

QByteArray FormatRegistry::canonicalQtFormat(QStringView suffix) {
    const QString lower = toLowerSuffix(suffix);
    if (lower == QStringLiteral("dib")) return QByteArrayLiteral("bmp");
    if (lower == QStringLiteral("jpg")) return QByteArrayLiteral("jpeg");
    if (lower == QStringLiteral("tif")) return QByteArrayLiteral("tiff");
    return lower.toLatin1();
}

ImageFormatCategory FormatRegistry::classifySuffix(QStringView suffix) {
    const QString lower = toLowerSuffix(suffix);
    if (lower.isEmpty()) return ImageFormatCategory::Standard;
    if (tables().rawBadgeSet.contains(lower)) return ImageFormatCategory::Raw;
    if (lower == QStringLiteral("yuv")) return ImageFormatCategory::Yuv;
    if (tables().hdrSet.contains(lower)) return ImageFormatCategory::Hdr;
    return ImageFormatCategory::Standard;
}

std::uint32_t FormatRegistry::capabilitiesForSuffix(QStringView suffix) {
    const QString lower = toLowerSuffix(suffix);
    std::uint32_t caps = FormatCapNone;
    if (tables().editableSet.contains(lower)) caps |= FormatCapEditable;
    if (tables().cameraRawSet.contains(lower)) caps |= FormatCapCameraRaw;
    if (isRawBufferSuffix(lower)) caps |= FormatCapRawBuffer;
    if (tables().multiFrameSet.contains(lower)) caps |= FormatCapMultiFrame;
    if (tables().hdrSet.contains(lower)) caps |= FormatCapHdr;
    if (isJxlExrSuffix(lower)) caps |= FormatCapJxlExr;
    if (tables().rawBadgeSet.contains(lower)) caps |= FormatCapRawBadge;
    return caps;
}

QString FormatRegistry::detectMagicSuffix(QByteArrayView header) {
    const auto bytes = header;
    if (bytes.size() >= 8 &&
        static_cast<unsigned char>(bytes[0]) == 0x89 && bytes[1] == 'P' &&
        bytes[2] == 'N' && bytes[3] == 'G') {
        return QStringLiteral("png");
    }
    if (bytes.size() >= 3 &&
        static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xD8 &&
        static_cast<unsigned char>(bytes[2]) == 0xFF) {
        return QStringLiteral("jpg");
    }
    if (bytes.size() >= 6 && (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a"))) {
        return QStringLiteral("gif");
    }
    if (bytes.size() >= 12 && bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP") {
        return QStringLiteral("webp");
    }
    if (bytes.size() >= 4 &&
        static_cast<unsigned char>(bytes[0]) == 0x76 &&
        static_cast<unsigned char>(bytes[1]) == 0x2F &&
        static_cast<unsigned char>(bytes[2]) == 0x31 &&
        static_cast<unsigned char>(bytes[3]) == 0x01) {
        return QStringLiteral("exr");
    }
    if ((bytes.size() >= 2 &&
         static_cast<unsigned char>(bytes[0]) == 0xFF &&
         static_cast<unsigned char>(bytes[1]) == 0x0A) ||
        (bytes.size() >= 12 &&
         static_cast<unsigned char>(bytes[4]) == 'J' &&
         static_cast<unsigned char>(bytes[5]) == 'X' &&
         static_cast<unsigned char>(bytes[6]) == 'L' &&
         static_cast<unsigned char>(bytes[7]) == ' ')) {
        return QStringLiteral("jxl");
    }
    if (bytes.size() >= 4 &&
        ((bytes[0] == 'I' && bytes[1] == 'I' &&
          static_cast<unsigned char>(bytes[2]) == 0x2A && bytes[3] == 0x00) ||
         (bytes[0] == 'M' && bytes[1] == 'M' &&
          bytes[2] == 0x00 && static_cast<unsigned char>(bytes[3]) == 0x2A))) {
        return QStringLiteral("tiff");
    }
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        return QStringLiteral("bmp");
    }
    if (bytes.size() >= 132 && bytes.mid(128, 4) == "DICM") {
        return QStringLiteral("dcm");
    }
    return {};
}

} // namespace mvpview
