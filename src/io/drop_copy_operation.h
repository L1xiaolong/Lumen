#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace mvpview {

struct FileTransferPaths {
    QString source;
    QString destination;
};

struct FileTransferResult {
    QStringList destinationPaths;
    QStringList errors;
    QVector<FileTransferPaths> completed;
};

enum class FileTransferMode { Copy, Move };

// Shared filesystem transfer used by drag/drop and clipboard paste. The operation is synchronous
// and UI-free so callers can run it on a worker thread. Existing destinations are never
// overwritten; conflicts receive a deterministic "copy" suffix.
class FileTransferOperation final {
  public:
    [[nodiscard]] static FileTransferResult execute(const QStringList& sourcePaths,
                                                    const QString& targetDirectory,
                                                    FileTransferMode mode);
    [[nodiscard]] static QString moveExact(const QString& source, const QString& destination);
};

} // namespace mvpview
