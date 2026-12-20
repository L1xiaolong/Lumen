#pragma once

#include "core/png_raster.h"
#include <QFileInfo>
#include <QFile>
#include <vector>

namespace mvpview {
struct DecodeRequest;
QString pngCacheKey(const QFileInfo& source);
QImage streamPngOverview(const DecodeRequest& request, QFile& file, QSize source, QSize output,
                         int channels, std::vector<QByteArray>* retireAfterPaint);

enum class IndexedPngResult { Ready, Unavailable, Failed };

// Called after libpng has validated the header, palette and color metadata.
IndexedPngResult decodeIndexedPng(const DecodeRequest& request, QFile& file, const QString& key,
                                  QSize source, QSize output, QImage& overview, PngRaster& pixels);
} // namespace mvpview
