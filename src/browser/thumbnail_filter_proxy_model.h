#pragma once

#include <QCollator>
#include <QSortFilterProxyModel>
#include <QPointer>

namespace mvpview {

enum class BrowserSortMode { Name, ModifiedTime, Size, Type };
class ThumbnailModel;

// Sorting/filtering policy for browser data, independent of its QML presentation.
class ThumbnailFilterProxyModel final : public QSortFilterProxyModel {
    Q_OBJECT

  public:
    explicit ThumbnailFilterProxyModel(QObject* parent = nullptr);
    void setSourceModel(QAbstractItemModel* model) override;

    [[nodiscard]] QModelIndexList sortedDirectories() const;
    void setSorting(BrowserSortMode mode, Qt::SortOrder order);
    [[nodiscard]] BrowserSortMode sortMode() const { return sortMode_; }

    void setFormatFilter(const QString& filter);
    [[nodiscard]] QString formatFilter() const { return formatFilter_; }
    void setSearchFilter(const QString& text);
    [[nodiscard]] QString searchFilter() const { return searchFilter_; }

    void setDirectoriesHidden(bool hidden);
    [[nodiscard]] bool directoriesHidden() const { return directoriesHidden_; }

  protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
    [[nodiscard]] bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

  private:
    enum class FormatFilterKind : quint8 { All, Raw, Yuv, Hdr, Pano, Std };
    [[nodiscard]] bool naturalNameLessThan(const QModelIndex& left, const QModelIndex& right) const;

    BrowserSortMode sortMode_ = BrowserSortMode::Name;
    QString formatFilter_;
    FormatFilterKind formatFilterKind_ = FormatFilterKind::All;
    QString searchFilter_;
    bool hasSearchFilter_ = false;
    bool directoriesHidden_ = false;
    QCollator collator_;
    QPointer<ThumbnailModel> thumbnailSource_;
};

} // namespace mvpview
