#pragma once

#include "io/file_undo_operations.h"
#include <atomic>
#include <functional>
#include <QHash>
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
    QHash<QString, QVector<TrashedFile>> replaced;
    QString conflict;
    int skipped = 0;
    bool cancelled = false;
};

enum class FileTransferMode { Copy, Move };

enum class ConflictPolicy { Ask, KeepBoth, Skip, Replace };

struct TransferOptions {
    ConflictPolicy policy = ConflictPolicy::KeepBoth;
    const std::atomic_bool* cancel = nullptr;
    std::function<void(int, const QString&)> progress;
    std::function<void(const FileTransferPaths&, const QVector<TrashedFile>&)> completed = {};
};

class FileTransferOperation final {
  public:
    [[nodiscard]] static FileTransferResult execute(const QStringList& sourcePaths,
                                                    const QString& targetDirectory,
                                                    FileTransferMode mode,
                                                    const TransferOptions& options = {});
    [[nodiscard]] static QString moveExact(const QString& source, const QString& destination,
                                           const std::atomic_bool* cancel = nullptr);
};

} // namespace mvpview
