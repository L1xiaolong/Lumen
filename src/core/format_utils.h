#pragma once

#include <QLocale>
#include <QSize>
#include <QString>

#include <algorithm>

namespace mvpview {

// Formats byte counts using decimal (SI / base-1000) units with uppercase suffixes
// (B, KB, MB, GB, TB) so file sizes match macOS Finder and stay consistent across
// Grid, List, Gallery, Compare, FullScreen, Properties, and Diagnostics views.
[[nodiscard]] inline QString formatFileSizeDecimal(qint64 bytes) {
    const qint64 safeBytes = std::max<qint64>(0, bytes);
    if (safeBytes < 1000LL) {
        return QStringLiteral("%1 B").arg(safeBytes);
    }
    constexpr double kKB = 1'000.0;
    constexpr double kMB = 1'000'000.0;
    constexpr double kGB = 1'000'000'000.0;
    constexpr double kTB = 1'000'000'000'000.0;
    const auto value = static_cast<double>(safeBytes);
    if (value < kMB) {
        const double kb = value / kKB;
        const int precision = kb < 100.0 ? 1 : 0;
        return QStringLiteral("%1 KB").arg(QString::number(kb, 'f', precision));
    }
    if (value < kGB) {
        return QStringLiteral("%1 MB").arg(QString::number(value / kMB, 'f', 1));
    }
    if (value < kTB) {
        return QStringLiteral("%1 GB").arg(QString::number(value / kGB, 'f', 2));
    }
    return QStringLiteral("%1 TB").arg(QString::number(value / kTB, 'f', 2));
}

[[nodiscard]] inline QString formatDimensions(const QSize& size) {
    if (size.isValid() && size.width() > 0 && size.height() > 0) {
        return QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
    }
    return QStringLiteral("— × —");
}

} // namespace mvpview
