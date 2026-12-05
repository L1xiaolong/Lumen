#pragma once

#include <QByteArray>
#include <QFileInfo>
#include <QStringList>
#include <QVector>

#include <optional>

namespace mvpview {

struct TrashedFile {
    QString originalPath;
    QFileInfo trashEntry;
#ifdef Q_OS_WIN
    QFileInfo recycleMetadata;
#endif
};

// The paths returned by the system Trash are exact, even when it renames an item
// to avoid collisions. Keep them alongside their original paths for restoration.
[[nodiscard]] QVector<TrashedFile> trashItem(const QString& path, QStringList& errors);
[[nodiscard]] QString restoreTrashedItem(const QVector<TrashedFile>& paths);
[[nodiscard]] std::optional<QByteArray> copiedItemDigest(const QString& path);
[[nodiscard]] QString undoCopy(const QString& path, const std::optional<QByteArray>& digest);
[[nodiscard]] QString undoMove(const QString& path, const QString& originalPath,
                               const std::optional<QByteArray>& digest);

} // namespace mvpview
