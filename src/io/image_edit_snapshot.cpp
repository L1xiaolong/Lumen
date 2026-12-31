#include "io/image_edit_snapshot.h"

#include "io/disk_cache_manager.h"
#include "io/image_transformer.h"
#include "io/raw_preset_store.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>

#include <mutex>
#include <vector>

namespace mvpview {
namespace {

// An empty digest means the file was absent. A null optional means the state
// could not be verified, so undo must not replace the file.
std::optional<QByteArray> digest(const QString& path) {
    const QFileInfo info(path);
    if (info.isSymLink()) return std::nullopt;
    if (!info.exists()) return QByteArray{};
    if (!info.isFile()) return std::nullopt;
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return std::nullopt;
    return hash.result();
}

QString snapshotError() {
    return QCoreApplication::translate("FileOperations", "Could not save the image state for undo.");
}

QString undoError() {
    return QCoreApplication::translate("FileOperations", "Could not restore the previous image state.");
}

bool copyContents(QFile& source, QSaveFile& destination) {
    if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) return false;
    while (!source.atEnd()) {
        const QByteArray chunk = source.read(1024 * 1024);
        if (chunk.isEmpty() || destination.write(chunk) != chunk.size()) return false;
    }
    return destination.setPermissions(source.permissions());
}

void sweepOrphanUndoSnapshots() {
    static std::once_flag swept;
    std::call_once(swept, [] {
        const QDir root(DiskCacheManager::undoSnapshotsDirectory());
        if (!root.exists()) return;
        const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-3600);
        for (const auto& info : root.entryInfoList({QStringLiteral("lumen-undo-*")},
                                                   QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot)) {
            if (info.lastModified().toUTC() > cutoff) continue;
            QLockFile lock(info.absoluteFilePath() + QStringLiteral(".lock"));
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0)) continue;
            QDir(info.absoluteFilePath()).removeRecursively();
            lock.unlock();
        }
    });
}

} // namespace

ImageEditSnapshot::ImageEditSnapshot(const QString& path)
    : path_(path),
      directory_([] {
          sweepOrphanUndoSnapshots();
          return QDir(DiskCacheManager::undoSnapshotsDirectory())
              .filePath(QStringLiteral("lumen-undo-XXXXXX"));
      }()) {}

std::shared_ptr<ImageEditSnapshot> ImageEditSnapshot::capture(const QString& path, bool restoringOriginal,
                                                              QString& error) {
    if (!ImageTransformer::supportsEditing(path)) {
        error = QCoreApplication::translate("FileOperations", "This image format is read-only.");
        return {};
    }
    if (!QFileInfo(path).isFile()) {
        error = QCoreApplication::translate("FileOperations", "The selected image no longer exists.");
        return {};
    }
    auto snapshot = std::shared_ptr<ImageEditSnapshot>(new ImageEditSnapshot(path));
    if (!snapshot->directory_.isValid()) {
        error = snapshotError();
        return {};
    }

    const QString original = ImageTransformer::backupPath(path);
    const QStringList originalFiles{original, ImageTransformer::backupManifestPath(path),
                                    RawPresetStore::sidecarPath(original)};
    QStringList paths{RawPresetStore::sidecarPath(path)};
    for (const QString& originalFile : originalFiles) {
        if (restoringOriginal || !QFileInfo::exists(originalFile)) paths.append(originalFile);
    }
    paths.append(path); // Commit the image last, after its companion files are ready.

    for (const QString& savedPath : paths) {
        const QFileInfo info(savedPath);
        QString copy;
        if (info.exists()) copy = snapshot->directory_.filePath(QString::number(snapshot->files_.size()));
        if (info.isSymLink() || (!copy.isEmpty() && (!info.isFile() || !QFile::copy(savedPath, copy)))) {
            error = snapshotError();
            return {};
        }
        snapshot->files_.append({savedPath, copy, std::nullopt});
    }
    if (RawPresetStore::isHeaderlessImage(path)) snapshot->storedRaw_ = RawPresetStore::storedForFile(path);
    return snapshot;
}

bool ImageEditSnapshot::recordEditedState(bool operationSucceeded) {
    bool changed = operationSucceeded;
    for (SavedFile& file : files_) {
        file.editedDigest = digest(file.path);
        if (!changed) {
            const auto previous = file.copy.isEmpty() ? std::optional{QByteArray{}} : digest(file.copy);
            changed = file.editedDigest != previous || !previous;
        }
    }
    return changed;
}

QString ImageEditSnapshot::undo() {
    for (const SavedFile& file : files_) {
        if (!file.editedDigest || digest(file.path) != file.editedDigest)
            return QCoreApplication::translate("FileOperations", "The image or its companion files changed after the edit.");
    }

    std::vector<std::unique_ptr<QSaveFile>> replacements(static_cast<size_t>(files_.size()));
    for (qsizetype i = 0; i < files_.size(); ++i) {
        const SavedFile& file = files_.at(i);
        if (file.restored || file.copy.isEmpty()) continue;
        auto& replacement = replacements.at(static_cast<size_t>(i));
        replacement = std::make_unique<QSaveFile>(file.path);
        QFile source(file.copy);
        if (!copyContents(source, *replacement)) return undoError();
    }

    for (qsizetype i = 0; i < files_.size(); ++i) {
        SavedFile& file = files_[i];
        if (file.restored) continue;
        if (auto& replacement = replacements.at(static_cast<size_t>(i))) {
            if (!replacement->commit()) return undoError();
        } else if (!file.editedDigest->isEmpty() && !QFile::remove(file.path)) {
            return undoError();
        }
        file.restored = true;
        file.editedDigest = digest(file.path);
    }
    if (RawPresetStore::isHeaderlessImage(path_)) RawPresetStore::saveForFile(path_, storedRaw_);
    return {};
}

} // namespace mvpview
