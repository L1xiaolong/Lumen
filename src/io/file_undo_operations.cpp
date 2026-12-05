#include "io/file_undo_operations.h"

#include "io/drop_copy_operation.h"
#include "io/image_transformer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace mvpview {
namespace {

bool addItemToDigest(const QFileInfo& info, QCryptographicHash& digest) {
    if (info.isSymLink() || info.isJunction()) {
        const QString target = info.symLinkTarget();
        if (target.isEmpty()) return false;
        digest.addData(QByteArrayView("L"));
        digest.addData(target.toUtf8());
        digest.addData(QByteArrayView("\0", 1));
        return true;
    }
    if (info.isFile()) {
        QFile file(info.absoluteFilePath());
        QCryptographicHash contents(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !contents.addData(&file)) return false;
        digest.addData(QByteArrayView("F"));
        digest.addData(contents.resultView());
        return true;
    }
    if (!info.isDir() || !info.isReadable()) return false;
    digest.addData(QByteArrayView("D"));
    const auto children = QDir(info.absoluteFilePath()).entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo& child : children) {
        digest.addData(child.fileName().toUtf8());
        digest.addData(QByteArrayView("\0", 1));
        if (!addItemToDigest(child, digest)) return false;
    }
    digest.addData(QByteArrayView("E"));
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

#ifdef Q_OS_WIN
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
#ifdef Q_OS_WIN
            trashed.append({source, info, recycleBinMetadata(info)});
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
#ifdef Q_OS_WIN
        for (const auto& item : paths) {
            const auto& metadata = item.recycleMetadata;
            if (!metadata.filePath().isEmpty() && stillMatches(metadata, QFileInfo(metadata.filePath())))
                (void)QFile::remove(metadata.filePath());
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

std::optional<QByteArray> copiedItemDigest(const QString& path) {
    QCryptographicHash digest(QCryptographicHash::Sha256);
    const QFileInfo info(path);
    if (!addItemToDigest(info, digest)) return std::nullopt;
    if (info.isFile()) {
        for (const QString& companion : ImageTransformer::companionPaths(path)) {
            const QFileInfo companionInfo(companion);
            if (!companionInfo.exists() && !companionInfo.isSymLink()) digest.addData(QByteArrayView("-"));
            else if (!addItemToDigest(companionInfo, digest)) return std::nullopt;
        }
    }
    return digest.result();
}

QString undoCopy(const QString& path, const std::optional<QByteArray>& digest) {
    if (!digest || copiedItemDigest(path) != digest)
        return QCoreApplication::translate("FileOperations", "The copy has changed or is no longer available.");
    if (!QFile::moveToTrash(path))
        return QCoreApplication::translate("FileOperations", "Could not move %1 to Trash.").arg(QFileInfo(path).fileName());
    return {};
}

QString undoMove(const QString& path, const QString& originalPath, const std::optional<QByteArray>& digest) {
    if (!digest || copiedItemDigest(path) != digest)
        return QCoreApplication::translate("FileOperations", "The moved item has changed or is no longer available.");
    return FileTransferOperation::moveExact(path, originalPath);
}

} // namespace mvpview
