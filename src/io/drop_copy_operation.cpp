#include "io/drop_copy_operation.h"
#include "io/image_transformer.h"

#include <algorithm>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace mvpview {
namespace {

QString copyName(const QFileInfo& source, int copyNumber) {
    if (copyNumber == 0) {
        return source.fileName();
    }
    const QString marker = copyNumber == 1 ? QStringLiteral(" copy")
                                           : QStringLiteral(" copy %1").arg(copyNumber);
    if (source.isDir()) {
        return source.fileName() + marker;
    }
    const QString name = source.fileName();
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? name.left(dot) + marker + name.mid(dot) : name + marker;
}

bool occupied(const QString& path) {
    const QFileInfo info(path);
    if (info.exists() || info.isSymLink()) return true;
    for (const auto& companion : ImageTransformer::companionPaths(path))
        if (QFileInfo::exists(companion) || QFileInfo(companion).isSymLink()) return true;
    return false;
}

QString uniqueDestination(const QFileInfo& source, const QDir& target) {
    for (int copyNumber = 0;; ++copyNumber) {
        const QString candidate = target.filePath(copyName(source, copyNumber));
        if (!occupied(candidate)) {
            return candidate;
        }
    }
}

bool isInside(const QString& candidate, const QString& directory) {
    const auto normalized = [](const QString& path) {
        return QDir::fromNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath()))
            .toCaseFolded();
    };
    const QString child = normalized(candidate);
    const QString parent = normalized(directory);
    if (child.compare(parent, Qt::CaseInsensitive) == 0) {
        return true;
    }
    return child.startsWith(parent + QLatin1Char('/'));
}

bool copyEntry(const QFileInfo& source, const QString& destination, QStringList* errors,
               const std::atomic_bool* cancel) {
    if (cancel && cancel->load()) return false;
    if (source.isSymLink() || source.isJunction()) {
        errors->append(QCoreApplication::translate("FileOperations", "Symbolic links are not copied: %1").arg(source.fileName()));
        return false;
    }
    if (source.isFile()) {
        if (!QFile::copy(source.absoluteFilePath(), destination)) {
            errors->append(QCoreApplication::translate("FileOperations", "Could not copy file: %1. Choose another destination and try again.").arg(source.fileName()));
            return false;
        }
        QFile::setPermissions(destination, source.permissions());
        return true;
    }
    if (!source.isDir()) {
        errors->append(QCoreApplication::translate("FileOperations", "Unsupported filesystem item: %1").arg(source.fileName()));
        return false;
    }

    // Check every recursive step as well as the public entry point. On Windows, a directory
    // destination can be represented with a different separator/casing after Qt resolves it;
    // without this guard a recursive copy may start walking the destination it is creating.
    if (isInside(destination, source.absoluteFilePath())) {
        errors->append(QCoreApplication::translate("FileOperations", "Cannot copy or move a folder inside itself: %1")
                           .arg(source.fileName()));
        return false;
    }

    if (!QDir().mkpath(destination)) {
        errors->append(QCoreApplication::translate("FileOperations", "Could not create folder: %1. Choose another destination and try again.").arg(source.fileName()));
        return false;
    }

    bool complete = true;
    const QFileInfoList children =
        QDir(source.absoluteFilePath())
            .entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                           QDir::NoSort);
    for (const QFileInfo& child : children) {
        if (cancel && cancel->load()) return false;
        complete = copyEntry(child, QDir(destination).filePath(child.fileName()), errors, cancel) && complete;
    }
    QFile::setPermissions(destination, source.permissions());
    return complete;
}

bool renameEntry(const QFileInfo& source, const QString& destination) {
    const QFileInfo target(destination);
    if (target.exists() || target.isSymLink()) return false;
    return source.isDir() ? QDir().rename(source.absoluteFilePath(), destination)
                          : QFile::rename(source.absoluteFilePath(), destination);
}

bool transferEntry(const QFileInfo& source, const QString& destination, bool move, QStringList* errors,
                   const std::atomic_bool* cancel = nullptr) {
    if (source.isSymLink() || source.isJunction()) {
        errors->append(QCoreApplication::translate("FileOperations", "Symbolic links are not transferred: %1").arg(source.fileName()));
        return false;
    }
    const QFileInfo target(destination);
    if (move && renameEntry(source, destination)) return true;

    // Publish only complete copies. On a cross-volume move, keep the original intact
    // until the destination has been fully staged and can be published as one item.
    QTemporaryDir stagedCopy(QDir(target.absolutePath()).filePath(QStringLiteral(".lumen-transfer-XXXXXX")));
    if (!stagedCopy.isValid()) {
        errors->append(QCoreApplication::translate("FileOperations", "Could not prepare the destination: %1").arg(destination));
        return false;
    }
    const QString copy = stagedCopy.filePath(source.fileName());
    if (!copyEntry(source, copy, errors, cancel) || (cancel && cancel->load())) return false;

    if (!move && source.isFile()) {
        const auto originals = ImageTransformer::companionPaths(source.absoluteFilePath());
        const auto staged = ImageTransformer::companionPaths(copy);
        for (qsizetype i = 0; i < originals.size(); ++i) {
            const QFileInfo companion(originals[i]);
            if (companion.exists() && !copyEntry(companion, staged[i], errors, cancel)) return false;
        }
        if (cancel && cancel->load()) return false;
        const auto failure = FileTransferOperation::moveExact(copy, destination);
        if (!failure.isEmpty()) errors->append(failure);
        return failure.isEmpty();
    }
    if (move) {
        QTemporaryDir stagedSource(source.dir().filePath(QStringLiteral(".lumen-transfer-XXXXXX")));
        if (!stagedSource.isValid() || !renameEntry(source, stagedSource.filePath(source.fileName()))) {
            errors->append(QCoreApplication::translate("FileOperations", "Could not move the source: %1").arg(source.fileName()));
            return false;
        }
        const QString saved = stagedSource.filePath(source.fileName());
        if (renameEntry(QFileInfo(copy), destination)) return true;
        if (!renameEntry(QFileInfo(saved), source.absoluteFilePath())) {
            stagedSource.setAutoRemove(false);
            errors->append(QCoreApplication::translate("FileOperations", "The original item is still at %1.").arg(saved));
            return false;
        }
    } else if (renameEntry(QFileInfo(copy), destination)) {
        return true;
    }
    errors->append(QCoreApplication::translate("FileOperations", "Could not place the item at %1.").arg(destination));
    return false;
}

} // namespace

QString FileTransferOperation::moveExact(const QString& sourcePath, const QString& destination,
                                         const std::atomic_bool* cancel) {
    const QFileInfo source(sourcePath);
    if (!source.exists() || source.isSymLink() || source.isJunction())
        return QCoreApplication::translate("FileOperations", "Source no longer exists or has changed: %1").arg(source.fileName());
    if (!QFileInfo(QFileInfo(destination).absolutePath()).isDir())
        return QCoreApplication::translate("FileOperations", "The destination folder is unavailable.");

    QVector<FileTransferPaths> paths;
    if (source.isFile()) {
        const auto companions = ImageTransformer::companionPaths(sourcePath);
        const auto targets = ImageTransformer::companionPaths(destination);
        for (qsizetype i = 0; i < companions.size(); ++i) {
            if (QFileInfo::exists(companions.at(i))) paths.append({companions.at(i), targets.at(i)});
        }
    }
    paths.append({sourcePath, destination});
    for (const auto& path : paths) {
        const QFileInfo target(path.destination);
        if (target.exists() || target.isSymLink())
            return QCoreApplication::translate("FileOperations", "An item already exists at %1.").arg(path.destination);
    }
    if (source.isDir() && isInside(destination, sourcePath))
        return QCoreApplication::translate("FileOperations", "Cannot copy or move a folder inside itself: %1").arg(source.fileName());

    QStringList errors;
    qsizetype moved = 0;
    while (moved < paths.size() && transferEntry(QFileInfo(paths.at(moved).source), paths.at(moved).destination, true, &errors, cancel))
        ++moved;
    if (moved == paths.size()) return {};
    while (moved > 0) {
        const auto& path = paths.at(--moved);
        (void)transferEntry(QFileInfo(path.destination), path.source, true, &errors);
    }
    if (errors.isEmpty()) return QCoreApplication::translate("FileOperations", "Transfer cancelled.");
    return errors.join(QLatin1Char('\n'));
}

FileTransferResult FileTransferOperation::execute(const QStringList& sourcePaths,
                                                  const QString& targetDirectory,
                                                  FileTransferMode mode, const TransferOptions& options) {
    FileTransferResult result;
    const QFileInfo targetInfo(targetDirectory);
    if (!targetInfo.isDir() || !targetInfo.isWritable()) {
        result.errors.append(QCoreApplication::translate("FileOperations", "The current folder is not writable. Choose another destination."));
        return result;
    }

    const QDir target(targetInfo.absoluteFilePath());
    // Ask before changing any files. If a new conflict appears after this
    // pass, keep both rather than overwriting an unreviewed destination.
    if (options.policy == ConflictPolicy::Ask) {
        for (const auto& path : sourcePaths) {
            if (options.cancel && options.cancel->load()) { result.cancelled = true; return result; }
            const QFileInfo source(path);
            if (source.dir() != target && occupied(target.filePath(source.fileName()))) {
                result.conflict = source.fileName();
                return result;
            }
        }
    }
    int index = 0;
    for (const QString& sourcePath : sourcePaths) {
        if (options.cancel && options.cancel->load()) { result.cancelled = true; break; }
        const QFileInfo source(sourcePath);
        if (options.progress) options.progress(index, source.fileName());
        if (options.cancel && options.cancel->load()) { result.cancelled = true; break; }
        ++index;
        if (!source.exists()) {
            result.errors.append(QCoreApplication::translate("FileOperations", "Source no longer exists: %1").arg(source.fileName()));
            continue;
        }
        if (source.isSymLink() || source.isJunction()) {
            result.errors.append(QCoreApplication::translate("FileOperations", "Symbolic links are not transferred: %1").arg(source.fileName()));
            continue;
        }
        if (source.isDir() && (isInside(target.absolutePath(), source.absoluteFilePath()) ||
                               isInside(target.canonicalPath(), source.canonicalFilePath()))) {
            result.errors.append(QCoreApplication::translate("FileOperations", "Cannot copy or move a folder inside itself: %1")
                                     .arg(source.fileName()));
            continue;
        }

        if (mode == FileTransferMode::Move &&
            QDir::cleanPath(source.absolutePath()) == QDir::cleanPath(target.absolutePath())) {
            // Cutting and pasting into the same directory is a successful no-op, matching system
            // file managers and avoiding a surprising rename.
            result.destinationPaths.append(source.absoluteFilePath());
            continue;
        }

        QString destination = target.filePath(source.fileName());
        QVector<TrashedFile> replaced;
        if (occupied(destination)) {
            if (options.policy == ConflictPolicy::Skip) {
                ++result.skipped;
                continue;
            }
            if (options.policy == ConflictPolicy::Replace && source.dir() != target) {
                const QFileInfo existing(destination);
                // Never replace an ancestor of a source, a link or an earlier batch result.
                if (!existing.exists() || existing.isSymLink() || existing.isJunction() ||
                    existing.isDir() != source.isDir() || result.destinationPaths.contains(destination) ||
                    std::any_of(sourcePaths.cbegin(), sourcePaths.cend(), [&](const QString& path) {
                        return isInside(QFileInfo(path).canonicalFilePath(), existing.canonicalFilePath());
                    })) {
                    result.errors.append(QCoreApplication::translate("FileOperations", "Cannot safely replace %1.").arg(destination));
                    continue;
                }
                QStringList errors;
                replaced = trashItem(destination, errors);
                if (!errors.isEmpty() || replaced.isEmpty()) {
                    result.errors.append(errors);
                    if (!replaced.isEmpty()) {
                        const auto failure = restoreTrashedItem(replaced);
                        if (!failure.isEmpty()) result.errors.append(failure);
                    }
                    continue;
                }
            } else {
                destination = uniqueDestination(source, target);
            }
        }
        bool success = false;
        if (mode == FileTransferMode::Copy) {
            success = transferEntry(source, destination, false, &result.errors, options.cancel);
        } else {
            const auto error = moveExact(source.absoluteFilePath(), destination, options.cancel);
            success = error.isEmpty();
            if (!success) result.errors.append(error);
        }
        if (!success) {
            if (!replaced.isEmpty()) {
                const auto failure = restoreTrashedItem(replaced);
                if (!failure.isEmpty()) result.errors.append(failure);
            }
            if (options.cancel && options.cancel->load()) { result.cancelled = true; break; }
            continue;
        }
        if (!replaced.isEmpty()) result.replaced.insert(destination, replaced);
        result.destinationPaths.append(destination);
        result.completed.append({source.absoluteFilePath(), destination});
        if (options.completed) options.completed(result.completed.last(), replaced);
    }
    return result;
}

} // namespace mvpview
