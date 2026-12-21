#include "io/directory_scanner.h"

#include "io/supported_image_formats.h"

#include <QCollator>
#include <QElapsedTimer>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QMutexLocker>

#include <algorithm>
#include <utility>

namespace mvpview {
namespace {

constexpr int kScanBatchSize = 192;

void prepareSortKeys(ImageFileRecord& record, QCollator& collator,
                     QHash<QString, QCollatorSortKey>& typeKeys) {
    record.nameSortKey = collator.sortKey(record.fileName);
    auto type = typeKeys.constFind(record.fileType);
    if (type == typeKeys.cend()) {
        typeKeys.insert(record.fileType, collator.sortKey(record.fileType));
        type = typeKeys.constFind(record.fileType);
    }
    // Extensions repeat throughout large folders. Share their immutable strings
    // and collator keys rather than preparing an identical key for every entry.
    record.fileType = type.key();
    record.typeSortKey = type.value();
}

} // namespace

DirectoryScanner::DirectoryScanner(QObject* parent)
    : QObject(parent), dispatchGuard_(std::make_shared<DispatchGuard>()) {
    dispatchGuard_->target = this;
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(10'000);
}

DirectoryScanner::~DirectoryScanner() {
    {
        const QMutexLocker lock(&dispatchGuard_->mutex);
        dispatchGuard_->target = nullptr;
    }
    cancel();
    pool_.waitForDone();
}

void DirectoryScanner::cancel() {
    if (currentCancel_) currentCancel_->store(true, std::memory_order_relaxed);
    if (batchCredits_) batchCredits_->release(8);
    pool_.clear(); // Superseded scans must not accumulate behind a slow filesystem call.
}

void DirectoryScanner::acknowledgeBatch(quint64 generation) {
    if (generation == generation_ && batchCredits_) batchCredits_->release();
}

quint64 DirectoryScanner::scanAsync(const QString& directory, Contents contents) {
    cancel();
    const quint64 generation = ++generation_;
    const CancelFlag cancelled = std::make_shared<std::atomic_bool>(false);
    currentCancel_ = cancelled;
    const auto credits = batchBackpressure_ ? std::make_shared<QSemaphore>(8) : nullptr;
    batchCredits_ = credits;
    const auto guard = dispatchGuard_;
    pool_.start(
        [guard, directory, contents, generation, cancelled, credits] {
            std::function<void(QVector<ImageFileRecord>)> publishBatch;
            if (contents == Contents::WorkspaceEntries) {
                publishBatch = [guard, directory, generation, cancelled, credits](QVector<ImageFileRecord> batch) {
                    if (cancelled->load(std::memory_order_relaxed)) return;
                    if (credits) {
                        while (!credits->tryAcquire(1, 25))
                            if (cancelled->load(std::memory_order_relaxed)) return;
                        if (cancelled->load(std::memory_order_relaxed)) return;
                    }
                    const QMutexLocker lock(&guard->mutex);
                    if (!guard->target || cancelled->load(std::memory_order_relaxed)) return;
                    QMetaObject::invokeMethod(
                        guard->target,
                        [guard, directory, generation, batch = std::move(batch), cancelled] {
                            DirectoryScanner* target = nullptr;
                            {
                                const QMutexLocker invokeLock(&guard->mutex);
                                target = guard->target;
                            }
                            if (target && !cancelled->load(std::memory_order_relaxed)) {
                                emit target->scanBatchReady(directory, batch, generation);
                            }
                        },
                        Qt::QueuedConnection);
                };
            }
            auto files = scanBatched(directory, contents, cancelled, publishBatch);
            if (cancelled->load(std::memory_order_relaxed)) return;
            const QMutexLocker lock(&guard->mutex);
            if (!guard->target || cancelled->load(std::memory_order_relaxed)) return;
            QMetaObject::invokeMethod(
                guard->target,
                [guard, directory, files = std::move(files), generation, cancelled] {
                    DirectoryScanner* target = nullptr;
                    {
                        const QMutexLocker invokeLock(&guard->mutex);
                        target = guard->target;
                    }
                    if (target && !cancelled->load(std::memory_order_relaxed)) {
                        emit target->scanFinished(directory, files, generation);
                    }
                },
                Qt::QueuedConnection);
        },
        0);
    return generation;
}

QVector<ImageFileRecord> DirectoryScanner::scan(const QString& directory) {
    return scanBatched(directory, Contents::WorkspaceEntries, {}, {});
}

QVector<ImageFileRecord> DirectoryScanner::scanBatched(
    const QString& directory, Contents contents, const CancelFlag& cancelled,
    const std::function<void(QVector<ImageFileRecord>)>& publishBatch) {
    QVector<ImageFileRecord> result;
    QVector<ImageFileRecord> batch;
    batch.reserve(kScanBatchSize);
    QElapsedTimer firstBatchTimer;
    firstBatchTimer.start();
    bool firstBatch = true;
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    QHash<QString, QCollatorSortKey> typeKeys;
    const auto entries = contents == Contents::ImagesOnly ? QDir::Files : QDir::AllEntries;
    QDirIterator iterator(directory,
                          entries | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                          QDirIterator::NoIteratorFlags);
    while (iterator.hasNext()) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) return {};
        const QFileInfo info = iterator.nextFileInfo();
        if (!isBrowsableEntry(info)) continue;
        if (!info.isDir() && (!info.isFile() || !hasSupportedImageSuffix(info.fileName()))) {
            continue;
        }
        ImageFileRecord record{};
        record.path = info.absoluteFilePath();
        record.fileName = info.fileName();
        if (contents == Contents::WorkspaceEntries) {
            record.isDirectory = info.isDir();
            record.fileSize = record.isDirectory ? 0 : info.size();
            record.modifiedAt = info.lastModified();
            record.fileType = record.isDirectory ? QStringLiteral("folder")
                                                 : info.suffix().toCaseFolded();
            prepareSortKeys(record, collator, typeKeys);
        } else {
            record.nameSortKey = collator.sortKey(record.fileName);
        }
        result.push_back(record);
        if (publishBatch) {
            batch.push_back(std::move(record));
            // A time-only threshold can degenerate into one queued UI update per entry on a slow
            // disk. Keep a hard lower bound so the producer cannot overwhelm the GUI event loop.
            if (batch.size() >= kScanBatchSize ||
                (firstBatch && (batch.size() >= 32 || firstBatchTimer.elapsed() >= 50))) {
                firstBatch = false;
                publishBatch(std::exchange(batch, {}));
                batch.reserve(kScanBatchSize);
            }
        }
    }
    if (publishBatch && !batch.isEmpty()) publishBatch(std::move(batch));

    std::sort(result.begin(), result.end(), [&collator](const auto& left, const auto& right) {
        if (left.isDirectory != right.isDirectory) {
            return left.isDirectory;
        }
        return left.nameSortKey && right.nameSortKey
            ? left.nameSortKey->compare(*right.nameSortKey) < 0
            : collator.compare(left.fileName, right.fileName) < 0;
    });
    return result;
}

bool DirectoryScanner::isSupportedImageFile(const QString& path) {
    const QFileInfo info(path);
    if (!isBrowsableEntry(info) || !info.isFile()) {
        return false;
    }
    return hasSupportedImageSuffix(info.fileName());
}

bool DirectoryScanner::isBrowsableEntry(const QFileInfo& info) {
    const QString name = info.fileName();
    return info.exists() && name != QStringLiteral(".") && name != QStringLiteral("..") &&
           !name.startsWith(QLatin1Char('.')) && !info.isHidden() && !info.isSymLink() &&
           info.isReadable();
}

} // namespace mvpview
