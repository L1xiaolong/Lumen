#include "io/supported_image_formats.h"

#include "io/camera_raw_decoder.h"
#include "io/jxl_exr_decoder.h"
#include "io/qt_image_decoder.h"

#include <QHash>

#include <array>
#include <string>
#include <unordered_map>

namespace mvpview {
namespace {

struct SuffixTables {
    QStringList list;
    QSet<QString> lowerSet;
    // Lowercase ASCII byte lookup -> shared interned lowercase QString (zero heap alloc on hit).
    std::unordered_map<std::string, QString> asciiLowerMap;

    SuffixTables() {
        list = QtImageDecoder::supportedSuffixes();
        list.append(JxlExrDecoder::supportedSuffixes());
        list.append({QStringLiteral("raw"), QStringLiteral("yuv"), QStringLiteral("rkraw")});
        list.append(CameraRawDecoder::supportedSuffixes());
        list.removeDuplicates();
        lowerSet.reserve(list.size());
        asciiLowerMap.reserve(static_cast<std::size_t>(list.size()) * 2);
        for (const QString& suffix : std::as_const(list)) {
            const QString lower = suffix.toLower();
            lowerSet.insert(lower);
            asciiLowerMap.emplace(lower.toStdString(), lower);
        }
    }
};

const SuffixTables& suffixTables() {
    static const SuffixTables tables;
    return tables;
}

inline char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

} // namespace

const QStringList& supportedImageSuffixes() {
    return suffixTables().list;
}

const QSet<QString>& supportedImageSuffixSet() {
    return suffixTables().lowerSet;
}

bool hasSupportedImageSuffix(QStringView path) {
    qsizetype lastSlash = -1;
    qsizetype lastDot = -1;
    const QChar* data = path.data();
    const qsizetype len = path.size();
    for (qsizetype i = len - 1; i >= 0; --i) {
        const char16_t ch = data[i].unicode();
        if (ch == '/' || ch == '\\') {
            lastSlash = i;
            break;
        }
        if (ch == '.' && lastDot < 0) {
            lastDot = i;
        }
    }
    if (lastDot <= lastSlash + 1 || lastDot + 1 >= len) {
        return false;
    }
    const qsizetype extLen = len - (lastDot + 1);
    if (extLen > 16) return false;
    std::array<char, 16> asciiBuf{};
    bool pureAscii = true;
    for (qsizetype i = 0; i < extLen; ++i) {
        const char16_t ch = data[lastDot + 1 + i].unicode();
        if (ch >= 128) {
            pureAscii = false;
            break;
        }
        asciiBuf[static_cast<std::size_t>(i)] = asciiLower(static_cast<char>(ch));
    }
    const auto& tables = suffixTables();
    if (pureAscii) {
        // Construct key only on stack via string::assign? Use temporary small-string (SSO <= 16).
        const std::string key(asciiBuf.data(), static_cast<std::size_t>(extLen));
        return tables.asciiLowerMap.find(key) != tables.asciiLowerMap.end();
    }
    return tables.lowerSet.contains(path.mid(lastDot + 1).toString().toLower());
}

bool hasSupportedImageSuffix(const QString& path) {
    return hasSupportedImageSuffix(QStringView(path));
}

bool hasSupportedImageSuffixUtf8(std::string_view fileName, QString* matchedLowerSuffix) {
    const std::size_t dot = fileName.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= fileName.size()) {
        return false;
    }
    const std::size_t extLen = fileName.size() - (dot + 1);
    if (extLen > 16) return false;
    std::array<char, 16> buf{};
    for (std::size_t i = 0; i < extLen; ++i) {
        const unsigned char c = static_cast<unsigned char>(fileName[dot + 1 + i]);
        if (c >= 128) return false;
        buf[i] = asciiLower(static_cast<char>(c));
    }
    const std::string key(buf.data(), extLen);
    const auto& map = suffixTables().asciiLowerMap;
    const auto it = map.find(key);
    if (it == map.end()) return false;
    if (matchedLowerSuffix) *matchedLowerSuffix = it->second;
    return true;
}

} // namespace mvpview
