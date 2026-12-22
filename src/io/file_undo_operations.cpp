#include "io/file_undo_operations.h"

#include "io/image_transformer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace mvpview {
namespace {

bool collectUndoEntries(const QFileInfo& info, const QString& relative, bool includeChildren,
                        QVector<FileUndoEntry>& state) {
    if (info.isSymLink() || info.isJunction()) {
        const auto target = info.symLinkTarget();
        if (target.isEmpty()) return false;
        state.append({relative, {}, {}, 0, target, FileUndoEntry::Kind::Link});
        return true;
    }
    if (info.isFile()) {
        state.append({relative, info.birthTime(), info.lastModified(), info.size(), {}, FileUndoEntry::Kind::File});
        return true;
    }
    if (!info.isDir() || (includeChildren && !info.isReadable())) return false;
    state.append({relative, info.birthTime(), info.lastModified(), 0, {}, FileUndoEntry::Kind::Directory});
    if (!includeChildren) return true;
    const auto children = QDir(info.absoluteFilePath()).entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    for (const auto& child : children)
        if (!collectUndoEntries(child, relative + '/' + child.fileName(), true, state)) return false;
    return true;
}

bool moveWithoutReplacing(const QString& path, const QString& target) {
    const QFileInfo destination(target);
    if (destination.exists() || destination.isSymLink()) return false;
    const QFileInfo source(path);
    return source.isDir() ? QDir().rename(path, target) : QFile::rename(path, target);
}

bool stillMatches(const QFileInfo& saved, const QFileInfo& current) {
    return current.exists() && !current.isSymLink() && current.isDir() == saved.isDir() &&
        current.birthTime() == saved.birthTime() && current.lastModified() == saved.lastModified() &&
        (!current.isFile() || current.size() == saved.size());
}

#if defined(Q_OS_WIN)
QFileInfo recycleBinMetadata(const QFileInfo& item) {
    // Removing a recovered $R entry by its physical path leaves the Shell's $I
    // record behind. Remember only the record paired with the path Qt gave us.
    const QString name = item.fileName();
    QDir bin = item.dir();
    if (!name.startsWith(QStringLiteral("$R"), Qt::CaseInsensitive) || !bin.cdUp() ||
        bin.dirName().compare(QStringLiteral("$Recycle.Bin"), Qt::CaseInsensitive) != 0) return {};
    QFileInfo metadata(item.dir().filePath(QStringLiteral("$I") + name.mid(2)));
    metadata.stat();
    return metadata.isFile() && !metadata.isSymLink() ? metadata : QFileInfo{};
}
#elif defined(Q_OS_LINUX)
QFileInfo freedesktopTrashInfo(const QFileInfo& item) {
    // FreeDesktop Trash spec stores metadata at <trashRoot>/info/<name>.trashinfo
    // alongside <trashRoot>/files/<name>. Remove it once the item is restored.
    QDir filesDir = item.dir();
    if (filesDir.dirName() != QStringLiteral("files") || !filesDir.cdUp()) return {};
    QFileInfo info(filesDir.filePath(QStringLiteral("info/") + item.fileName() +
                                     QStringLiteral(".trashinfo")));
    info.stat();
    return info.isFile() && !info.isSymLink() ? info : QFileInfo{};
}
#endif

} // namespace

QVector<TrashedFile> trashItem(const QString& path, QStringList& errors) {
    QStringList paths{path};
    if (QFileInfo(path).isFile()) {
        for (const QString& companion : ImageTransformer::companionPaths(path)) {
            if (QFileInfo::exists(companion)) paths.append(companion);
        }
    }
    QVector<TrashedFile> trashed;
    for (const QString& source : paths) {
        QString destination;
        if (QFile::moveToTrash(source, &destination)) {
            QFileInfo info(destination);
            info.stat();
#if defined(Q_OS_WIN)
            trashed.append({source, info, recycleBinMetadata(info)});
#elif defined(Q_OS_LINUX)
            trashed.append({source, info, freedesktopTrashInfo(info)});
#else
            trashed.append({source, info});
#endif
        } else {
            errors.append(QCoreApplication::translate("FileOperations", "Could not move %1 to Trash.").arg(QFileInfo(source).fileName()));
            if (trashed.isEmpty()) break;
        }
    }
    return trashed;
}

QString restoreTrashedItem(const QVector<TrashedFile>& paths) {
    for (const auto& item : paths) {
        const auto& original = item.originalPath;
        const auto& trashed = item.trashEntry;
        const QFileInfo target(original);
        if (target.exists() || target.isSymLink())
            return QCoreApplication::translate("FileOperations", "An item already exists at %1.").arg(original);
        if (!QFileInfo(target.absolutePath()).isDir())
            return QCoreApplication::translate("FileOperations", "The destination folder is unavailable.");
        const QFileInfo current(trashed.filePath());
        if (!current.exists())
            return QCoreApplication::translate("FileOperations", "The item is no longer available in the system Trash.");
        if (!stillMatches(trashed, current))
            return QCoreApplication::translate("FileOperations", "The item in the system Trash has changed.");
    }

    // Restore companions before the main item. Leave the system Trash entries
    // intact if any rename fails, so a subsequent attempt can still find them.
    qsizetype index = paths.size();
    while (index > 0) {
        const auto& item = paths.at(index - 1);
        if (!moveWithoutReplacing(item.trashEntry.filePath(), item.originalPath)) break;
        --index;
    }
    if (index == 0) {
#if defined(Q_OS_WIN)
        for (const auto& item : paths) {
            const auto& metadata = item.recycleMetadata;
            if (!metadata.filePath().isEmpty() && stillMatches(metadata, QFileInfo(metadata.filePath())))
                (void)QFile::remove(metadata.filePath());
        }
#elif defined(Q_OS_LINUX)
        for (const auto& item : paths) {
            const auto& info = item.trashInfo;
            if (!info.filePath().isEmpty() && stillMatches(info, QFileInfo(info.filePath())))
                (void)QFile::remove(info.filePath());
        }
#endif
        return {};
    }
    QStringList rollbackFailures;
    for (qsizetype i = index; i < paths.size(); ++i) {
        const auto& item = paths.at(i);
        if (!moveWithoutReplacing(item.originalPath, item.trashEntry.filePath())) rollbackFailures.append(item.originalPath);
    }
    if (!rollbackFailures.isEmpty())
        return QCoreApplication::translate("FileOperations", "Some companion files were restored to %1.").arg(rollbackFailures.join(QLatin1Char('\n')));
    return QCoreApplication::translate("FileOperations", "Could not restore the item from the system Trash.");
}

FileUndoState captureFileUndoState(const QString& path, bool includeChildren) {
    QVector<FileUndoEntry> state;
    const QFileInfo info(path);
    if (info.isSymLink() || info.isJunction() || !collectUndoEntries(info, {}, includeChildren, state))
        return std::nullopt;
    if (info.isFile()) {
        for (const auto& companion : ImageTransformer::companionPaths(path)) {
            const QFileInfo entry(companion);
            if (!entry.exists() && !entry.isSymLink()) state.append(FileUndoEntry{});
            else if (!collectUndoEntries(entry, {}, includeChildren, state)) return std::nullopt;
        }
    }
    return state;
}

} // namespace mvpview
