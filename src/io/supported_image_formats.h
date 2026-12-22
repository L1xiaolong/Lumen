#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <string_view>

namespace mvpview {

// Central product-facing suffix list used by scanners and tools. Availability-sensitive formats
// such as camera RAW are included only when their adapter is usable in the current build.
[[nodiscard]] const QStringList& supportedImageSuffixes();
[[nodiscard]] const QSet<QString>& supportedImageSuffixSet();
[[nodiscard]] bool hasSupportedImageSuffix(const QString& path);
[[nodiscard]] bool hasSupportedImageSuffix(QStringView path);
[[nodiscard]] bool hasSupportedImageSuffixUtf8(std::string_view fileName,
                                               QString* matchedLowerSuffix = nullptr);

} // namespace mvpview
