#pragma once

#include "core/raw_image_parameters.h"

#include <QStringList>
#include <QVector>

#include <atomic>
#include <functional>
#include <optional>

namespace mvpview {

struct ImageExportSource {
    QString path;
    std::optional<RawImageParameters> raw;
};

struct ImageExportResult {
    QStringList savedPaths;
    QStringList errors;
    bool cancelled = false;
};

[[nodiscard]] QStringList writableExportFormats();
[[nodiscard]] QStringList imageExportFormats(const QStringList& paths);
[[nodiscard]] QStringList frameExportFormats(const QString& sourceFormat);
[[nodiscard]] ImageExportResult splitImageFrames(const ImageExportSource& source, int count,
                                                const QString& destination, const QString& format,
                                                const std::function<void(qsizetype)>& progress = {},
                                                const std::atomic<bool>* cancel = nullptr);
[[nodiscard]] QString imageExportDestinationError(const QString& source, const QString& destination,
                                                  const QString& format);
[[nodiscard]] ImageExportResult exportImages(const QVector<ImageExportSource>& sources,
                                             const QString& destination, const QString& format,
                                             bool batch, bool overwrite,
                                             const std::function<void(qsizetype)>& progress = {},
                                             const std::atomic<bool>* cancel = nullptr);

} // namespace mvpview
