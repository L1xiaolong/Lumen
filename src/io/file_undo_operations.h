#pragma once

#include <QDateTime>
#include <QFileInfo>
#include <QStringList>
#include <QVector>

#include <optional>

namespace mvpview {

struct TrashedFile {
    QString originalPath;
    QFileInfo trashEntry;
#if defined(Q_OS_WIN)
    QFileInfo recycleMetadata;
#elif defined(Q_OS_LINUX)
    QFileInfo trashInfo;
#endif
};

// The paths returned by the system Trash are exact, even when it renames an item
// to avoid collisions. Keep them alongside their original paths for restoration.
[[nodiscard]] QVector<TrashedFile> trashItem(const QString& path, QStringList& errors);
[[nodiscard]] QString restoreTrashedItem(const QVector<TrashedFile>& paths);
struct FileUndoEntry {
    QString relativePath;
    QDateTime created;
    QDateTime modified;
    qint64 size = 0;
    QString linkTarget;
    enum class Kind { Missing, File, Directory, Link } kind = Kind::Missing;
    bool operator==(const FileUndoEntry&) const = default;
};

using FileUndoState = std::optional<QVector<FileUndoEntry>>;
[[nodiscard]] FileUndoState captureFileUndoState(const QString& path, bool includeChildren = false);

} // namespace mvpview
