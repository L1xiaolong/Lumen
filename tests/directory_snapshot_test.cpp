#include "io/directory_snapshot_store.h"

#include "core/platform_path.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimer>

#include <iostream>
#include <stdexcept>

using namespace mvpview;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

QVector<ImageFileRecord> sampleListing(const QString& directory) {
    return {
        ImageFileRecord{directory + QStringLiteral("/beach.jpg"), QStringLiteral("beach.jpg"), 2048,
                        QDateTime::fromMSecsSinceEpoch(1'700'000'000'000), false,
                        QStringLiteral("jpg")},
        ImageFileRecord{directory + QStringLiteral("/city.cr3"), QStringLiteral("city.cr3"), 98'304,
                        QDateTime::fromMSecsSinceEpoch(1'700'000'001'234), false,
                        QStringLiteral("cr3")},
        ImageFileRecord{directory + QStringLiteral("/trip"), QStringLiteral("trip"), 0,
                        QDateTime::fromMSecsSinceEpoch(1'699'999'999'999), true,
                        QStringLiteral("folder")},
    };
}

void run(const QString& root) {
    DirectorySnapshotStore store(root);

    // No snapshot exists yet.
    require(!store.load(QStringLiteral("/does/not/exist")).has_value(),
            "missing snapshot must not load");

    // Round trip: save an unsorted listing, wait for the single-writer pool, reload.
    // Snapshots persist entries in canonical default Name-ascending order (folders first)
    // and skip eager QCollatorSortKey computation on load.
    const QString directory = QStringLiteral("/Users/fixtures/pictures");
    const QVector<ImageFileRecord> saved = sampleListing(directory);
    store.saveAsync(directory, saved);
    {
        QEventLoop loop;
        QTimer::singleShot(200, &loop, &QEventLoop::quit);
        loop.exec();
    }
    auto restored = store.load(directory);
    require(restored.has_value(), "saved snapshot must load");
    require(restored->size() == saved.size(), "entry count must round trip");
    const QVector<ImageFileRecord> expectedOrder = {saved.at(2), saved.at(0), saved.at(1)};
    for (qsizetype index = 0; index < expectedOrder.size(); ++index) {
        const ImageFileRecord& expected = expectedOrder.at(index);
        const ImageFileRecord& actual = restored->at(index);
        require(actual.path == expected.path, "path must round trip in canonical order");
        require(actual.fileName == expected.fileName, "file name must round trip");
        require(actual.fileSize == expected.fileSize, "file size must round trip");
        require(actual.modifiedAt == expected.modifiedAt, "modification time must round trip");
        require(actual.isDirectory == expected.isDirectory, "directory flag must round trip");
        require(actual.fileType == expected.fileType, "file type must round trip");
        require(!actual.nameSortKey.has_value(), "load must defer name sort key computation");
        require(!actual.typeSortKey.has_value(), "load must defer type sort key computation");
    }
    DirectorySnapshotStore::ensureSortKeys(*restored);
    for (const ImageFileRecord& actual : *restored) {
        require(actual.nameSortKey.has_value(), "lazy ensureSortKeys must populate nameSortKey");
        require(actual.typeSortKey.has_value(), "lazy ensureSortKeys must populate typeSortKey");
    }
    require(!store.load(QStringLiteral("/Users/fixtures/pictures/../pictures")).has_value() ||
                store.load(QStringLiteral("/Users/fixtures/pictures"))->size() == saved.size(),
            "case-folded lookup must not corrupt the listing");

    // A snapshot stored for a different directory must never be returned for another path.
    require(!store.load(QStringLiteral("/Users/other")).has_value(),
            "snapshots are keyed by directory");

    // Truncated or foreign snapshots are rejected instead of partially trusted.
    const QString snapshotFile =
        store.rootDirectory() + QStringLiteral("/") +
        QString::fromLatin1(QCryptographicHash::hash(
                                PlatformPath::canonicalKey(directory).toUtf8(),
                                QCryptographicHash::Sha256).toHex()) +
        QStringLiteral(".snap");
    require(QFileInfo::exists(snapshotFile), "snapshot file should exist");
    {
        QFile file(snapshotFile);
        require(file.open(QIODevice::WriteOnly), "snapshot file must be writable");
        file.write("garbage that is definitely not a snapshot");
    }
    require(!store.load(directory).has_value(), "corrupt snapshot must be rejected");
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication application(argc, argv);
    QTemporaryDir scratch;
    if (!scratch.isValid()) {
        std::cerr << "could not create temporary directory\n";
        return 2;
    }
    try {
        run(scratch.path());
    } catch (const std::exception& error) {
        std::cerr << "directory_snapshot_test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "directory_snapshot_test passed\n";
    return 0;
}
