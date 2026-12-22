#include "browser/thumbnail_filter_proxy_model.h"

#include "browser/thumbnail_model.h"

#include <QSet>
#include <algorithm>

namespace mvpview {

ThumbnailFilterProxyModel::ThumbnailFilterProxyModel(QObject* parent)
    : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setFilterRole(Qt::DisplayRole);
    collator_.setNumericMode(true);
    collator_.setCaseSensitivity(Qt::CaseInsensitive);
    sort(0, Qt::AscendingOrder);
}

QModelIndexList ThumbnailFilterProxyModel::sortedDirectories() const {
    QModelIndexList directories;
    if (!sourceModel()) return directories;
    for (int row = 0; row < sourceModel()->rowCount(); ++row) {
        const auto index = sourceModel()->index(row, 0);
        if (index.data(ThumbnailModel::DirectoryRole).toBool()) directories.append(index);
    }
    const bool ascending = sortOrder() == Qt::AscendingOrder;
    std::stable_sort(directories.begin(), directories.end(), [this, ascending](const auto& left, const auto& right) {
        return ascending ? lessThan(left, right) : lessThan(right, left);
    });
    return directories;
}

void ThumbnailFilterProxyModel::setSorting(BrowserSortMode mode, Qt::SortOrder order) {
    const bool modeChanged = sortMode_ != mode;
    sortMode_ = mode;
    if (thumbnailSource_ && mode == BrowserSortMode::Type) {
        thumbnailSource_->ensureSortKeys();
    }
    if (sortOrder() != order) {
        sort(0, order);
    } else if (modeChanged) {
        invalidate();
    }
}

void ThumbnailFilterProxyModel::setSourceModel(QAbstractItemModel* model) {
    thumbnailSource_ = qobject_cast<ThumbnailModel*>(model);
    QSortFilterProxyModel::setSourceModel(model);
}

void ThumbnailFilterProxyModel::setFormatFilter(const QString& filter) {
    const QString normalized = filter.trimmed().toLower();
    if (formatFilter_ == normalized) return;
    beginFilterChange();
    formatFilter_ = normalized;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateRowsFilter();
#endif
}

void ThumbnailFilterProxyModel::setDirectoriesHidden(bool hidden) {
    if (directoriesHidden_ == hidden) return;
    beginFilterChange();
    directoriesHidden_ = hidden;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateRowsFilter();
#endif
}

bool ThumbnailFilterProxyModel::filterAcceptsRow(int sourceRow,
                                                 const QModelIndex& sourceParent) const {
    if (!sourceModel() || !QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent)) return false;
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    const bool isDirectory = idx.data(ThumbnailModel::DirectoryRole).toBool();
    if (isDirectory) {
        if (directoriesHidden_) return false;
        if (!formatFilter_.isEmpty() && formatFilter_ != QStringLiteral("all")) return false;
        return true;
    }
    if (formatFilter_.isEmpty() || formatFilter_ == QStringLiteral("all")) return true;
    const QString type = idx.data(ThumbnailModel::TypeRole).toString().toUpper();
    static const QSet<QString> rawTypes = {
        QStringLiteral("RAW"), QStringLiteral("RKRAW"), QStringLiteral("DNG"), QStringLiteral("CR2"), QStringLiteral("CR3"),
        QStringLiteral("NEF"), QStringLiteral("NRW"), QStringLiteral("ARW"), QStringLiteral("SR2"),
        QStringLiteral("SRF"), QStringLiteral("RAF"), QStringLiteral("ORF"), QStringLiteral("ORW"),
        QStringLiteral("RW2"), QStringLiteral("PEF"), QStringLiteral("IIQ"), QStringLiteral("3FR"),
        QStringLiteral("ERF"), QStringLiteral("MEF"), QStringLiteral("MOS"), QStringLiteral("MRW"),
        QStringLiteral("X3F")
    };
    const auto isHdrType = [](const QString& t) {
        return t == QStringLiteral("EXR") || t == QStringLiteral("JXL") || t == QStringLiteral("HDR");
    };
    if (formatFilter_ == QStringLiteral("raw")) {
        return rawTypes.contains(type);
    }
    if (formatFilter_ == QStringLiteral("yuv")) {
        return type == QStringLiteral("YUV");
    }
    if (formatFilter_ == QStringLiteral("hdr")) {
        return isHdrType(type);
    }
    if (formatFilter_ == QStringLiteral("pano")) {
        return idx.data(ThumbnailModel::PanoramaCandidateRole).toBool();
    }
    if (formatFilter_ == QStringLiteral("std")) {
        return !rawTypes.contains(type) && type != QStringLiteral("YUV") && !isHdrType(type);
    }
    return true;
}

bool ThumbnailFilterProxyModel::naturalNameLessThan(const QModelIndex& left,
                                                    const QModelIndex& right) const {
    return collator_.compare(left.data(Qt::DisplayRole).toString(),
                             right.data(Qt::DisplayRole).toString()) < 0;
}

bool ThumbnailFilterProxyModel::lessThan(const QModelIndex& left, const QModelIndex& right) const {
    // Qt swaps the comparator arguments for descending order. Keep folders first in both orders.
    const bool ascending = sortOrder() == Qt::AscendingOrder;
    if (const auto* model = thumbnailSource_.data()) {
        const auto& a = model->files().at(left.row());
        const auto& b = model->files().at(right.row());
        if (a.isDirectory != b.isDirectory) return ascending ? a.isDirectory : b.isDirectory;
        switch (sortMode_) {
        case BrowserSortMode::ModifiedTime:
            if (a.modifiedAt != b.modifiedAt) return a.modifiedAt < b.modifiedAt;
            break;
        case BrowserSortMode::Size:
            if (a.fileSize != b.fileSize) return a.fileSize < b.fileSize;
            break;
        case BrowserSortMode::Type: {
            int comparison = 0;
            if (a.typeSortKey && b.typeSortKey) comparison = a.typeSortKey->compare(*b.typeSortKey);
            else {
                const QString typeA = a.fileType.isEmpty() || a.isDirectory
                    ? left.data(ThumbnailModel::TypeRole).toString() : a.fileType;
                const QString typeB = b.fileType.isEmpty() || b.isDirectory
                    ? right.data(ThumbnailModel::TypeRole).toString() : b.fileType;
                comparison = collator_.compare(typeA, typeB);
            }
            if (comparison) return comparison < 0;
            break;
        }
        case BrowserSortMode::Name: break;
        }
        if (model->isPreSortedByDefaultName()) {
            return left.row() < right.row();
        }
        return a.nameSortKey && b.nameSortKey
            ? a.nameSortKey->compare(*b.nameSortKey) < 0 : collator_.compare(a.fileName, b.fileName) < 0;
    }
    const bool leftDirectory = left.data(ThumbnailModel::DirectoryRole).toBool();
    const bool rightDirectory = right.data(ThumbnailModel::DirectoryRole).toBool();
    if (leftDirectory != rightDirectory) {
        return ascending ? leftDirectory : rightDirectory;
    }
    switch (sortMode_) {
    case BrowserSortMode::ModifiedTime: {
        const QDateTime leftTime = left.data(ThumbnailModel::ModifiedRole).toDateTime();
        const QDateTime rightTime = right.data(ThumbnailModel::ModifiedRole).toDateTime();
        if (leftTime != rightTime) {
            return leftTime < rightTime;
        }
        break;
    }
    case BrowserSortMode::Size: {
        const qint64 leftSize = left.data(ThumbnailModel::SizeRole).toLongLong();
        const qint64 rightSize = right.data(ThumbnailModel::SizeRole).toLongLong();
        if (leftSize != rightSize) {
            return leftSize < rightSize;
        }
        break;
    }
    case BrowserSortMode::Type: {
        const int typeComparison =
            collator_.compare(left.data(ThumbnailModel::TypeRole).toString(),
                              right.data(ThumbnailModel::TypeRole).toString());
        if (typeComparison != 0) {
            return typeComparison < 0;
        }
        break;
    }
    case BrowserSortMode::Name:
        break;
    }
    return naturalNameLessThan(left, right);
}

} // namespace mvpview
