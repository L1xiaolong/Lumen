#include "browser/thumbnail_model.h"

#include "core/format_registry.h"
#include "core/format_utils.h"
#include "io/directory_snapshot_store.h"
#include "io/image_loader.h"
#include "io/panorama_source.h"
#include "io/raw_preset_store.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QIcon>
#include <QLocale>
#include <QMimeData>
#include <QPainter>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace mvpview {
namespace {
QString formattedFileSize(qint64 bytes) {
    return formatFileSizeDecimal(bytes);
}

QString platformFolderIconName() {
#ifdef Q_OS_MACOS
    return QStringLiteral("macos-folder.svg");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows-folder.svg");
#else
    return QStringLiteral("folder.svg");
#endif
}

QPixmap textPlaceholder(const QString& text) {
    QPixmap result(160, 120);
    result.fill(QColor(48, 51, 57));
    QPainter painter(&result);
    painter.setPen(QColor(150, 154, 162));
    painter.drawText(result.rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
                     text);
    return result;
}

QPixmap folderPlaceholder() {
    const QIcon icon = QIcon::fromTheme(QStringLiteral("folder"));
    if (!icon.isNull()) return icon.pixmap(120, 96);
    const QPixmap bundled(QStringLiteral(":/icons/ui/%1").arg(platformFolderIconName()));
    return bundled.isNull()
        ? textPlaceholder(QCoreApplication::translate("ThumbnailTile", "Folder"))
        : bundled;
}

QString normalizedSuffixLower(const ImageFileRecord& file) {
    if (!file.fileType.isEmpty()) return file.fileType.toLower();
    const qsizetype dot = file.fileName.lastIndexOf(QLatin1Char('.'));
    return dot >= 0 && dot + 1 < file.fileName.size() ? file.fileName.mid(dot + 1).toLower() : QString{};
}

void incrementFormatCount(ThumbnailModel::FormatCounts& counts, ThumbnailModel::FormatCategory category, int delta) {
    switch (category) {
    case ThumbnailModel::FormatCategory::Folder:
        return;
    case ThumbnailModel::FormatCategory::Standard:
        counts.totalImages += delta;
        counts.stdCount += delta;
        return;
    case ThumbnailModel::FormatCategory::Raw:
        counts.totalImages += delta;
        counts.rawCount += delta;
        return;
    case ThumbnailModel::FormatCategory::Yuv:
        counts.totalImages += delta;
        counts.yuvCount += delta;
        return;
    case ThumbnailModel::FormatCategory::Hdr:
        counts.totalImages += delta;
        counts.hdrCount += delta;
        return;
    }
}
} // namespace

ThumbnailModel::FormatCategory ThumbnailModel::classifyRecord(const ImageFileRecord& record) {
    if (record.isDirectory) return FormatCategory::Folder;
    switch (FormatRegistry::classifySuffix(normalizedSuffixLower(record))) {
    case ImageFormatCategory::Folder: return FormatCategory::Folder;
    case ImageFormatCategory::Raw: return FormatCategory::Raw;
    case ImageFormatCategory::Yuv: return FormatCategory::Yuv;
    case ImageFormatCategory::Hdr: return FormatCategory::Hdr;
    case ImageFormatCategory::Standard: return FormatCategory::Standard;
    }
    return FormatCategory::Standard;
}

ThumbnailModel::ThumbnailModel(ImageLoader* loader, QObject* parent)
    : QAbstractListModel(parent), loader_(loader) {
    metadataFlushTimer_.setSingleShot(true);
    metadataFlushTimer_.setInterval(16);
    connect(&metadataFlushTimer_, &QTimer::timeout, this, &ThumbnailModel::flushPendingMetadataChanges);
    connect(loader_, &ImageLoader::rawParametersChanged, this,
            [this](const QString& path) { invalidateThumbnail(path); });
    connect(loader_, &ImageLoader::displayRevisionChanged, this, [this] {
        if (!files_.isEmpty())
            emit dataChanged(index(0), index(rowCount() - 1), {ThumbnailUrlRole});
    });
    connect(loader_, &ImageLoader::rawParametersRequired, this, [this](const QString& path) {
        const int row = pathToRow_.value(path, -1);
        if (row < 0 || rawParametersRequired_.contains(path)) return;
        rawParametersRequired_.insert(path);
        dimensions_.remove(path);
        bitDepths_.remove(path);
        if (panoramaCandidates_.remove(path)) --formatCounts_.panoCount;
        emit dataChanged(index(row), index(row),
                         {DimensionsRole, BitDepthRole, TechnicalLabelRole, RawParametersRequiredRole});
    });
    connect(loader_, &ImageLoader::rawPresetsChanged, this, [this] {
        rawParametersRequired_.clear();
        for (const auto& file : files_) {
            if (!file.isDirectory && RawPresetStore::isHeaderlessImage(file.path) &&
                !loader_->rawParameters(file.path)) {
                dimensions_.remove(file.path);
                bitDepths_.remove(file.path);
                if (panoramaCandidates_.remove(file.path)) --formatCounts_.panoCount;
            }
        }
        if (!files_.isEmpty())
            emit dataChanged(index(0), index(rowCount() - 1),
                             {DimensionsRole, BitDepthRole, TechnicalLabelRole,
                              RawParametersRequiredRole, ThumbnailUrlRole});
    });
    connect(loader_, &ImageLoader::thumbnailMetadataReady, this,
            [this](const QString& path, const QSize& sourceSize, int validBits) {
                const int row = pathToRow_.value(path, -1);
                if (row < 0) return;
                const bool clearedHint = rawParametersRequired_.remove(path);
                if (!clearedHint && dimensions_.value(path) == sourceSize &&
                    bitDepths_.value(path) == validBits) {
                    return;
                }
                dimensions_.insert(path, sourceSize);
                bitDepths_.insert(path, validBits);
                const bool isPano = !files_.at(row).isDirectory &&
                                    hasPanoramaDimensions(sourceSize) &&
                                    isPanoramaJpeg(path);
                const bool wasPano = panoramaCandidates_.contains(path);
                if (isPano && !wasPano) {
                    panoramaCandidates_.insert(path);
                    ++formatCounts_.panoCount;
                } else if (!isPano && wasPano) {
                    panoramaCandidates_.remove(path);
                    --formatCounts_.panoCount;
                }
                enqueueMetadataChanged(row);
            });
}

int ThumbnailModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(files_.size());
}

QVariant ThumbnailModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= files_.size()) {
        return {};
    }
    const auto& file = files_.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return file.fileName;
    case Qt::DecorationRole:
        if (file.isDirectory) {
            if (folderPlaceholder_.isNull()) folderPlaceholder_ = folderPlaceholder();
            return folderPlaceholder_;
        }
        if (placeholder_.isNull()) {
            placeholder_ = textPlaceholder(QCoreApplication::translate("ThumbnailTile", "Loading…"));
        }
        return placeholder_;
    case Qt::ToolTipRole:
        return file.isDirectory
                   ? QCoreApplication::translate("ThumbnailTile", "%1\nFolder").arg(file.path)
                   : QCoreApplication::translate("ThumbnailTile", "%1\n%2\nModified %3")
                         .arg(file.path, formattedFileSize(file.fileSize),
                              file.modifiedAt.toString(Qt::ISODate));
    case PathRole:
        return file.path;
    case SizeRole:
        return file.fileSize;
    case ModifiedRole:
        return file.modifiedAt;
    case DirectoryRole:
        return file.isDirectory;
    case TypeRole:
        return file.isDirectory
                   ? QStringLiteral("Folder")
                   : file.fileType.isEmpty()
                         ? QFileInfo(file.fileName).suffix().toCaseFolded()
                         : file.fileType;
    case DimensionsRole:
        return dimensions_.value(file.path);
    case PanoramaCandidateRole:
        return panoramaCandidates_.contains(file.path);
    case FormatBadgeRole: {
        if (file.isDirectory) return QString{};
        const auto cat = categories_.at(index.row());
        if (cat == FormatCategory::Raw || cat == FormatCategory::Yuv || cat == FormatCategory::Hdr) {
            return normalizedSuffixLower(file).toUpper();
        }
        return QString{};
    }
    case IsRawFileRole: {
        if (file.isDirectory) return false;
        const auto cat = categories_.at(index.row());
        return cat == FormatCategory::Raw || cat == FormatCategory::Yuv;
    }
    case BitDepthRole:
        return bitDepths_.value(file.path);
    case RawParametersRequiredRole:
        return rawParametersRequired_.contains(file.path);
    case FileSizeTextRole:
        return file.isDirectory ? QString{} : formattedFileSize(file.fileSize);
    case ThumbnailUrlRole: {
        if (file.isDirectory) {
            return QStringLiteral("qrc:/icons/ui/%1").arg(platformFolderIconName());
        }
        QString revision = QStringLiteral("%1-%2")
                               .arg(file.fileSize)
                               .arg(file.modifiedAt.toMSecsSinceEpoch());
        const QString processingRevision = loader_->rawParametersRevision(file.path);
        if (!processingRevision.isEmpty()) revision += QLatin1Char('-') + processingRevision;
        if (RawPresetStore::isHeaderlessImage(file.path) && processingRevision.isEmpty())
            revision += QStringLiteral("-raw%1").arg(loader_->rawPresetRevision());
        revision += QLatin1Char('-') + loader_->displayRevision();
        return QStringLiteral("image://thumbnail/%1?v=%2")
            .arg(QString::fromLatin1(QUrl::toPercentEncoding(file.path)),
                 QString::fromLatin1(QUrl::toPercentEncoding(revision)));
    }
    case FileNameRole:
        return file.fileName;
    case TechnicalLabelRole: {
        if (file.isDirectory) {
            return QCoreApplication::translate("ThumbnailTile", "Folder");
        }
        if (rawParametersRequired_.contains(file.path))
            return QCoreApplication::translate("RawParameters", "Set image parameters");
        const QSize dimensions = dimensions_.value(file.path);
        const QString dimensionText =
            dimensions.isValid()
                ? QStringLiteral("%1×%2").arg(dimensions.width()).arg(dimensions.height())
                : QCoreApplication::translate("ThumbnailTile", "Reading size…");
        const QString type = (file.fileType.isEmpty() ? QFileInfo(file.fileName).suffix()
                                                       : file.fileType)
                                 .toUpper();
        const int bitDepth = bitDepths_.value(file.path);
        const QString bitDepthText =
            bitDepth > 0
                ? QCoreApplication::translate("ThumbnailTile", "%1 bit").arg(bitDepth)
                : QCoreApplication::translate("ThumbnailTile", "Reading…");
        return QStringLiteral("%1 | %2 | %3 | %4")
            .arg(type, dimensionText, bitDepthText, formattedFileSize(file.fileSize));
    }
    case SelectedRole:
        return selectedOrdinals_.contains(file.path);
    case SelectionOrdinalRole:
        return selectedOrdinals_.value(file.path, 0);
    default:
        return {};
    }
}

QHash<int, QByteArray> ThumbnailModel::roleNames() const {
    auto roles = QAbstractListModel::roleNames();
    roles.insert(PathRole, "path");
    roles.insert(SizeRole, "fileSize");
    roles.insert(ModifiedRole, "modifiedAt");
    roles.insert(DirectoryRole, "isDirectory");
    roles.insert(TypeRole, "fileType");
    roles.insert(DimensionsRole, "dimensions");
    roles.insert(BitDepthRole, "bitDepth");
    roles.insert(FileSizeTextRole, "fileSizeText");
    roles.insert(ThumbnailUrlRole, "thumbnailUrl");
    roles.insert(FileNameRole, "fileName");
    roles.insert(TechnicalLabelRole, "technicalLabel");
    roles.insert(RawParametersRequiredRole, "rawParametersRequired");
    roles.insert(SelectedRole, "isSelected");
    roles.insert(SelectionOrdinalRole, "selectionOrdinal");
    roles.insert(PanoramaCandidateRole, "panoramaCandidate");
    roles.insert(FormatBadgeRole, "formatBadge");
    roles.insert(IsRawFileRole, "isRawFile");
    return roles;
}

void ThumbnailModel::retranslate() {
    placeholder_ = QPixmap{};
    folderPlaceholder_ = QPixmap{};
    if (!files_.isEmpty()) {
        emit dataChanged(index(0), index(rowCount() - 1),
                         {TechnicalLabelRole, Qt::ToolTipRole});
    }
}

void ThumbnailModel::setSelectedPaths(const QStringList& paths) {
    if (selectedPaths_ == paths) {
        return;
    }
    const QStringList previous = std::exchange(selectedPaths_, paths);
    selectedOrdinals_.clear();
    selectedOrdinals_.reserve(selectedPaths_.size());
    for (int ordinal = 0; ordinal < selectedPaths_.size(); ++ordinal) {
        selectedOrdinals_.insert(selectedPaths_.at(ordinal), ordinal + 1);
    }
    QSet<int> rows;
    for (const QString& path : previous) {
        const int row = pathToRow_.value(path, -1);
        if (row >= 0) {
            rows.insert(row);
        }
    }
    for (const QString& path : selectedPaths_) {
        const int row = pathToRow_.value(path, -1);
        if (row >= 0) {
            rows.insert(row);
        }
    }
    QList<int> orderedRows = rows.values();
    std::sort(orderedRows.begin(), orderedRows.end());
    for (int offset = 0; offset < orderedRows.size();) {
        const int first = orderedRows.at(offset);
        int last = first;
        while (++offset < orderedRows.size() && orderedRows.at(offset) == last + 1) {
            last = orderedRows.at(offset);
        }
        emit dataChanged(index(first), index(last), {SelectedRole, SelectionOrdinalRole});
    }
}

Qt::ItemFlags ThumbnailModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags result = QAbstractListModel::flags(index);
    if (index.isValid()) {
        result |= Qt::ItemIsDragEnabled;
    }
    return result;
}

QStringList ThumbnailModel::mimeTypes() const { return {QStringLiteral("text/uri-list")}; }

QMimeData* ThumbnailModel::mimeData(const QModelIndexList& indexes) const {
    QList<QUrl> urls;
    QSet<QString> paths;
    for (const QModelIndex& index : indexes) {
        if (!index.isValid()) {
            continue;
        }
        const QString path = index.data(PathRole).toString();
        if (!path.isEmpty() && !paths.contains(path)) {
            paths.insert(path);
            urls.append(QUrl::fromLocalFile(path));
        }
    }
    auto* result = new QMimeData;
    result->setUrls(urls);
    return result;
}

Qt::DropActions ThumbnailModel::supportedDragActions() const { return Qt::CopyAction; }

void ThumbnailModel::setFiles(QVector<ImageFileRecord> files, bool preSortedByDefaultName) {
    metadataFlushTimer_.stop();
    pendingMetadataRows_.clear();
    beginResetModel();
    files_ = std::move(files);
    preSortedByDefaultName_ = preSortedByDefaultName;
    dimensions_.clear();
    bitDepths_.clear();
    rawParametersRequired_.clear();
    panoramaCandidates_.clear();
    rebuildPathIndex();
    rebuildDerivedState();
    endResetModel();
}

void ThumbnailModel::ensureSortKeys() {
    DirectorySnapshotStore::ensureSortKeys(files_);
}

void ThumbnailModel::appendFiles(const QVector<ImageFileRecord>& files) {
    if (files.isEmpty()) return;
    preSortedByDefaultName_ = false;
    const int first = static_cast<int>(files_.size());
    const int last = first + static_cast<int>(files.size()) - 1;
    beginInsertRows({}, first, last);
    // Grow geometrically: reserving the exact next batch repeatedly copies the entire
    // directory and becomes quadratic for 100,000 entries.
    if (files_.capacity() < files_.size() + files.size()) {
        const qsizetype targetCapacity = std::max<qsizetype>(
            files_.size() + files.size(), std::max<qsizetype>(256, files_.capacity() * 2));
        files_.reserve(targetCapacity);
        categories_.reserve(targetCapacity);
    }
    for (const ImageFileRecord& file : files) {
        const int row = static_cast<int>(files_.size());
        pathToRow_.insert(file.path, row);
        const FormatCategory cat = classifyRecord(file);
        categories_.push_back(cat);
        if (file.isDirectory) directoryRows_.push_back(row);
        else incrementFormatCount(formatCounts_, cat, 1);
        files_.push_back(file);
    }
    endInsertRows();
}

void ThumbnailModel::updateFiles(const QVector<ImageFileRecord>& files) {
    QHash<QString, ImageFileRecord> incomingByPath;
    incomingByPath.reserve(files.size());
    for (const auto& file : files) incomingByPath.insert(file.path, file);

    int changedCount = 0;
    for (const auto& existing : std::as_const(files_)) {
        const auto incoming = incomingByPath.constFind(existing.path);
        if (incoming == incomingByPath.cend() || existing.fileSize != incoming->fileSize ||
            existing.modifiedAt != incoming->modifiedAt || existing.fileName != incoming->fileName) {
            ++changedCount;
        }
    }
    for (const auto& incoming : files) {
        if (!pathToRow_.contains(incoming.path)) ++changedCount;
    }
    const int referenceCount = std::max(1, std::max(static_cast<int>(files_.size()),
                                                    static_cast<int>(files.size())));
    QVector<QPair<int, int>> removals;
    qint64 shiftedRecords = 0;
    qint64 survivingSuffix = 0;
    for (int row = static_cast<int>(files_.size()) - 1; row >= 0;) {
        if (incomingByPath.contains(files_.at(row).path)) {
            ++survivingSuffix;
            --row;
            continue;
        }
        const int last = row--;
        while (row >= 0 && !incomingByPath.contains(files_.at(row).path)) --row;
        removals.append({row + 1, last});
        shiftedRecords += survivingSuffix;
    }
    // A small percentage of scattered deletions can still move the entire
    // directory thousands of times. Bound both movement and model notifications.
    if (qint64(changedCount) * 5 > referenceCount || removals.size() > 128 ||
        shiftedRecords > qint64(referenceCount) * 4) {
        QHash<QString, QSize> retainedDimensions;
        QHash<QString, int> retainedBitDepths;
        QSet<QString> retainedParameterHints;
        for (const auto& incoming : files) {
            const int oldRow = pathToRow_.value(incoming.path, -1);
            if (oldRow < 0) continue;
            const auto& old = files_.at(oldRow);
            if (old.fileSize == incoming.fileSize && old.modifiedAt == incoming.modifiedAt) {
                if (dimensions_.contains(incoming.path)) {
                    retainedDimensions.insert(incoming.path, dimensions_.value(incoming.path));
                    retainedBitDepths.insert(incoming.path, bitDepths_.value(incoming.path));
                }
                if (rawParametersRequired_.contains(incoming.path))
                    retainedParameterHints.insert(incoming.path);
            }
        }
        metadataFlushTimer_.stop();
        pendingMetadataRows_.clear();
        beginResetModel();
        files_ = files;
        preSortedByDefaultName_ = false;
        dimensions_ = std::move(retainedDimensions);
        bitDepths_ = std::move(retainedBitDepths);
        rawParametersRequired_ = std::move(retainedParameterHints);
        rebuildPathIndex();
        rebuildDerivedState();
        endResetModel();
        return;
    }

    // Remove backwards so every existing persistent index before the removed row stays valid.
    QSet<QString> pendingMetadataPaths;
    if (!removals.isEmpty()) {
        metadataFlushTimer_.stop();
        const QVector<int> staleRows = std::exchange(pendingMetadataRows_, {});
        for (const int row : staleRows) {
            if (row >= 0 && row < files_.size())
                pendingMetadataPaths.insert(files_.at(row).path);
        }
    }
    for (const auto& range : removals) {
        const int removeCount = range.second - range.first + 1;
        beginRemoveRows({}, range.first, range.second);
        for (int row = range.first; row <= range.second; ++row) {
            const QString& path = files_.at(row).path;
            dimensions_.remove(path);
            bitDepths_.remove(path);
            rawParametersRequired_.remove(path);
            panoramaCandidates_.remove(path);
            pendingMetadataPaths.remove(path);
        }
        files_.remove(range.first, removeCount);
        categories_.remove(range.first, removeCount);
        // Keep lookup tables and derived indices consistent BEFORE endRemoveRows() so
        // proxy/QML slots handling rowsRemoved never read stale or out-of-bounds indices.
        rebuildPathIndex();
        rebuildDerivedState();
        endRemoveRows();
    }
    for (const QString& path : std::as_const(pendingMetadataPaths)) {
        const int row = pathToRow_.value(path, -1);
        if (row >= 0) enqueueMetadataChanged(row);
    }

    for (int row = 0; row < files_.size(); ++row) {
        ImageFileRecord& existing = files_[row];
        const ImageFileRecord& incoming = incomingByPath.value(existing.path);
        const bool contentChanged =
            existing.fileSize != incoming.fileSize || existing.modifiedAt != incoming.modifiedAt;
        if (existing.fileName != incoming.fileName || contentChanged) {
            if (existing.fileName != incoming.fileName) preSortedByDefaultName_ = false;
            const FormatCategory oldCat = categories_.at(row);
            existing = incoming;
            const FormatCategory newCat = classifyRecord(existing);
            if (oldCat != newCat) {
                incrementFormatCount(formatCounts_, oldCat, -1);
                incrementFormatCount(formatCounts_, newCat, 1);
                categories_[row] = newCat;
            }
            if (contentChanged) {
                dimensions_.remove(incoming.path);
                bitDepths_.remove(incoming.path);
                rawParametersRequired_.remove(incoming.path);
                if (panoramaCandidates_.remove(incoming.path)) --formatCounts_.panoCount;
            }
            const QModelIndex changed = index(row);
            emit dataChanged(changed, changed);
        } else {
            // Inherit collator keys computed by the background reconcile scan for free.
            if (!existing.nameSortKey && incoming.nameSortKey) existing.nameSortKey = incoming.nameSortKey;
            if (!existing.typeSortKey && incoming.typeSortKey) existing.typeSortKey = incoming.typeSortKey;
        }
    }

    QVector<ImageFileRecord> additions;
    additions.reserve(changedCount);
    for (const auto& incoming : files) {
        if (!pathToRow_.contains(incoming.path)) additions.push_back(incoming);
    }
    appendFiles(additions);
}

QString ThumbnailModel::pathAt(int row) const {
    return row >= 0 && row < files_.size() ? files_.at(row).path : QString{};
}

void ThumbnailModel::invalidateThumbnail(const QString& path) {
    rawParametersRequired_.remove(path);
    // RAW parameter changes invalidate pixels, but their dimensions and bit depth are already
    // known synchronously. Keeping these roles populated also covers a thumbnail request that
    // immediately hits an earlier demosaic configuration in the memory cache.
    if (const auto parameters = loader_->rawParameters(path)) {
        dimensions_.insert(path, orientedImageSize(parameters->size, parameters->orientation));
        bitDepths_.insert(path, parameters->validBits());
    } else {
        dimensions_.remove(path);
        bitDepths_.remove(path);
    }
    const int row = pathToRow_.value(path, -1);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed,
                         {Qt::DecorationRole, DimensionsRole, BitDepthRole, ThumbnailUrlRole,
                          TechnicalLabelRole, RawParametersRequiredRole});
    }
}

void ThumbnailModel::rebuildPathIndex() {
    pathToRow_.clear();
    pathToRow_.reserve(files_.size());
    for (int row = 0; row < files_.size(); ++row) {
        pathToRow_.insert(files_.at(row).path, row);
    }
}

void ThumbnailModel::rebuildDerivedState() {
    categories_.clear();
    categories_.reserve(files_.size());
    directoryRows_.clear();
    formatCounts_ = {};
    panoramaCandidates_.clear();
    for (int row = 0; row < files_.size(); ++row) {
        const auto& file = files_.at(row);
        const FormatCategory cat = classifyRecord(file);
        categories_.push_back(cat);
        if (file.isDirectory) {
            directoryRows_.push_back(row);
        } else {
            incrementFormatCount(formatCounts_, cat, 1);
            if (hasPanoramaDimensions(dimensions_.value(file.path)) && isPanoramaJpeg(file.path)) {
                panoramaCandidates_.insert(file.path);
                ++formatCounts_.panoCount;
            }
        }
    }
}

void ThumbnailModel::enqueueMetadataChanged(int row) {
    pendingMetadataRows_.push_back(row);
    if (!metadataFlushTimer_.isActive()) {
        metadataFlushTimer_.start();
    }
}

void ThumbnailModel::flushPendingMetadataChanges() {
    if (pendingMetadataRows_.isEmpty()) return;
    QVector<int> rows = std::exchange(pendingMetadataRows_, {});
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    const int limit = static_cast<int>(files_.size());
    static const QList<int> kRoles = {
        DimensionsRole, BitDepthRole, TechnicalLabelRole,
        PanoramaCandidateRole, RawParametersRequiredRole
    };
    for (qsizetype i = 0; i < rows.size();) {
        const int first = rows.at(i);
        if (first < 0 || first >= limit) {
            ++i;
            continue;
        }
        int last = first;
        while (++i < rows.size() && rows.at(i) == last + 1 && rows.at(i) < limit) {
            last = rows.at(i);
        }
        emit dataChanged(index(first), index(last), kRoles);
    }
}
} // namespace mvpview
