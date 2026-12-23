#pragma once

#include <QSize>
#include <algorithm>
#include <limits>
#include <initializer_list>

namespace mvpview {

inline qsizetype nominalGpuBytes(const QSize& size, int bytesPerPixel, int samples = 1) {
    if (size.isEmpty() || bytesPerPixel <= 0 || samples <= 0) return 0;
    qsizetype bytes = 1;
    for (const qsizetype factor : {qsizetype(size.width()), qsizetype(size.height()),
                                  qsizetype(bytesPerPixel), qsizetype(samples)}) {
        if (bytes > std::numeric_limits<qsizetype>::max() / factor)
            return std::numeric_limits<qsizetype>::max();
        bytes *= factor;
    }
    return bytes;
}

inline qsizetype nominalTextureBytes(QSize size, int bytesPerPixel, int samples, bool mipmapped) {
    if (size.isEmpty()) return 0;
    qsizetype total = 0;
    for (;;) {
        const auto level = nominalGpuBytes(size, bytesPerPixel, samples);
        if (level > std::numeric_limits<qsizetype>::max() - total)
            return std::numeric_limits<qsizetype>::max();
        total += level;
        if (!mipmapped || size == QSize(1, 1)) return total;
        size = QSize(std::max(1, size.width() / 2), std::max(1, size.height() / 2));
    }
}

} // namespace mvpview
