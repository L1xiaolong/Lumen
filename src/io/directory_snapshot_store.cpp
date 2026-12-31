#include "io/directory_snapshot_store.h"

#include "core/platform_path.h"
#include "diagnostics/diagnostics.h"
#include "io/disk_cache_manager.h"
#include "io/supported_image_formats.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QReadLocker>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QWriteLocker>

#include <algorithm>

namespace mvpview {
namespace {

constexpr quint32 kMagic = 0x4D56534E; // "MVSN"
// Version 2 guarantees entries are persisted in canonical default Name-ascending order
// (folders first) so load() can skip eager QCollator::sortKey() computation on startup.
constexpr quint32 kVersion = 2;
constexpr int kMaximumSnapshots = 12;

QString defaultRootDirectory() {
    // Store ephemeral directory snapshots under CacheLocation (not AppLocalDataLocation)
    // so OS backup tools (Time Machine, cloud sync) do not back up transient cache files.
    return DiskCacheManager::directorySnapshotsDirectory();
}

QByteArray hashForDirectory(const QString& directory) {
    const QString key = PlatformPath::canonicalKey(directory);
    return QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex();
}

QCollator scannerCollator() {
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

bool defaultNameLessThan(const ImageFileRecord& left, const ImageFileRecord& right,
                         const QCollator& collator) {
    if (left.isDirectory != right.isDirectory) return left.isDirectory;
    if (left.nameSortKey && right.nameSortKey) {
        return left.nameSortKey->compare(*right.nameSortKey) < 0;
    }
    return collator.compare(left.fileName, right.fileName) < 0;
}

void prepareSortKeys(ImageFileRecord& record, QCollator& collator,
                     QHash<QString, QCollatorSortKey>& typeKeys) {
    if (!record.nameSortKey) {
        record.nameSortKey = collator.sortKey(record.fileName);
    }
    if (!record.typeSortKey) {
        auto type = typeKeys.constFind(record.fileType);
        if (type == typeKeys.cend()) {
            typeKeys.insert(record.fileType, collator.sortKey(record.fileType));
            type = typeKeys.constFind(record.fileType);
        }
        record.fileType = type.key();
        record.typeSortKey = type.value();
    }
}

const QSet<QString>& supportedSuffixSet() {
    static const QSet<QString> suffixes = [] {
        QSet<QString> set;
        const QStringList list = supportedImageSuffixes();
        set.reserve(list.size());
        for (const QString& suffix : list) set.insert(suffix.toLower());
        return set;
    }();
    return suffixes;
}

bool hasSupportedSnapshotSuffix(const QString& fileName) {
    const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
    if (dot < 0 || dot + 1 >= fileName.size()) return false;
    return supportedSuffixSet().contains(fileName.mid(dot + 1).toLower());
}

} // namespace

void DirectorySnapshotStore::ensureSortKeys(QVector<ImageFileRecord>& files) {
    const bool anyMissing = std::any_of(files.cbegin(), files.cend(), [](const ImageFileRecord& record) {
        return !record.nameSortKey.has_value() || !record.typeSortKey.has_value();
    });
    if (!anyMissing) return;
    QCollator collator = scannerCollator();
    QHash<QString, QCollatorSortKey> typeKeys;
    for (ImageFileRecord& record : files) {
        prepareSortKeys(record, collator, typeKeys);
    }
}

DirectorySnapshotStore::DirectorySnapshotStore(QString rootDirectory)
    : rootDirectory_(rootDirectory.isEmpty() ? defaultRootDirectory()
                                             : QDir::cleanPath(rootDirectory)) {
    writePool_.setMaxThreadCount(1);
    writePool_.setExpiryTimeout(10'000);
}

DirectorySnapshotStore::~DirectorySnapshotStore() {
    writePool_.clear();
    writePool_.waitForDone();
}

std::optional<QVector<ImageFileRecord>> DirectorySnapshotStore::load(
    const QString& directory) const {
    const QReadLocker lock(&ioLock_);
    QFile file(pathForDirectory(directory));
    constexpr qint64 kMaxSnapshotBytes = 32LL * 1024 * 1024;
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > kMaxSnapshotBytes)
        return std::nullopt;
    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_6_5);
    quint32 magic = 0;
    quint32 version = 0;
    stream >> magic >> version;
    if (magic != kMagic || version != kVersion || stream.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    QString storedDirectory;
    qint64 savedAtMs = 0;
    qint32 count = 0;
    stream >> storedDirectory >> savedAtMs >> count;
    if (count < 0 || count > maximumEntries || stream.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    const QDir base(directory);
    if (!PlatformPath::samePath(storedDirectory, directory)) return std::nullopt;
    QString prefix = base.absolutePath();
    if (!prefix.endsWith(QLatin1Char('/'))) prefix.append(QLatin1Char('/'));
    QVector<ImageFileRecord> records;
    records.reserve(count);
    QSet<QString> internedTypes;
    for (qint32 index = 0; index < count; ++index) {
        QString fileName;
        qint64 fileSize = 0;
        qint64 modifiedMs = 0;
        bool isDirectory = false;
        QString fileType;
        stream >> fileName >> fileSize >> modifiedMs >> isDirectory >> fileType;
        if (stream.status() != QDataStream::Ok) return std::nullopt;
        // Names with separators can never come from a single-directory scan and would corrupt
        // the reconciled model, so reject the whole snapshot instead of trusting such entries.
        if (fileName.isEmpty() || fileName.contains(QLatin1Char('/')) ||
            fileName.contains(QLatin1Char('\\'))) {
            return std::nullopt;
        }
        if (!isDirectory && !hasSupportedSnapshotSuffix(fileName)) {
            continue;
        }
        ImageFileRecord record;
        record.path = prefix + fileName;
        record.fileName = std::move(fileName);
        record.fileSize = fileSize;
        record.modifiedAt = QDateTime::fromMSecsSinceEpoch(modifiedMs);
        record.isDirectory = isDirectory;
        auto it = internedTypes.constFind(fileType);
        if (it == internedTypes.cend()) it = internedTypes.insert(fileType);
        record.fileType = *it;
        records.push_back(std::move(record));
    }
    // Guard against truncated files that still decode within the declared count.
    if (!stream.atEnd()) return std::nullopt;
    return records;
}

void DirectorySnapshotStore::saveAsync(const QString& directory,
                                       const QVector<ImageFileRecord>& files) const {
    if (directory.isEmpty() || files.size() > maximumEntries) return;
    const QString target = pathForDirectory(directory);
    const QString storedDirectory = PlatformPath::normalizePath(directory);
    writePool_.start([this, target, storedDirectory, files] {
        // Persist in canonical default Name-ascending order (folders first) so load() can
        // stream entries directly to the model without recomputing QCollator sort keys.
        QVector<ImageFileRecord> ordered = files;
        const QCollator collator = scannerCollator();
        const auto less = [&collator](const ImageFileRecord& a, const ImageFileRecord& b) {
            return defaultNameLessThan(a, b, collator);
        };
        if (!std::is_sorted(ordered.cbegin(), ordered.cend(), less)) {
            std::sort(ordered.begin(), ordered.end(), less);
        }
        const QWriteLocker lock(&ioLock_);
        QDir().mkpath(rootDirectory_);
        QSaveFile output(target);
        if (!output.open(QIODevice::WriteOnly)) {
            diagnostics::event(diagnostics::Level::Warning, diagnostics::files(),
                QStringLiteral("directory.snapshot_write_failed"), {{"reason", output.errorString()}});
        } else {
            QDataStream stream(&output);
            stream.setVersion(QDataStream::Qt_6_5);
            stream << kMagic << kVersion << storedDirectory
                   << QDateTime::currentMSecsSinceEpoch() << static_cast<qint32>(ordered.size());
            for (const ImageFileRecord& file : std::as_const(ordered)) {
                stream << file.fileName << file.fileSize
                       << file.modifiedAt.toMSecsSinceEpoch() << file.isDirectory
                       << (file.isDirectory ? QStringLiteral("folder") : file.fileType);
            }
            if (!output.commit()) {
                diagnostics::event(diagnostics::Level::Warning, diagnostics::files(),
                    QStringLiteral("directory.snapshot_write_failed"),
                    {{"reason", output.errorString()}});
            }
        }
        trimToRecentCount();
    });
}

QString DirectorySnapshotStore::pathForDirectory(const QString& directory) const {
    return rootDirectory_ + QLatin1Char('/') + QString::fromLatin1(hashForDirectory(directory)) +
        QStringLiteral(".snap");
}

void DirectorySnapshotStore::trimToRecentCount() const {
    const QDir root(rootDirectory_);
    const auto snapshots = root.entryInfoList({QStringLiteral("*.snap")}, QDir::Files,
                                              QDir::Time);
    for (qsizetype index = kMaximumSnapshots; index < snapshots.size(); ++index) {
        QFile::remove(snapshots.at(index).absoluteFilePath());
    }
}

} // namespace mvpview
