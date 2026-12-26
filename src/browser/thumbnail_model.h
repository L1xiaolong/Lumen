#pragma once

#include "io/directory_scanner.h"

#include <QAbstractListModel>
#include <QHash>
#include <QMimeData>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QVector>

namespace mvpview {

class ImageLoader;

// Presentation-neutral model shared by the production QML browser panes.
class ThumbnailModel final : public QAbstractListModel {
    Q_OBJECT

  public:
    enum class FormatCategory : quint8 { Folder, Standard, Raw, Yuv, Hdr };

    struct FormatCounts {
        int totalImages = 0;
        int stdCount = 0;
        int rawCount = 0;
        int yuvCount = 0;
        int hdrCount = 0;
        int panoCount = 0;
    };

    enum Role {
        PathRole = Qt::UserRole + 1,
        SizeRole,
        ModifiedRole,
        DirectoryRole,
        TypeRole,
        DimensionsRole,
        BitDepthRole,
        FileSizeTextRole,
        ThumbnailUrlRole,
        FileNameRole,
        TechnicalLabelRole,
        SelectedRole,
        SelectionOrdinalRole,
        PanoramaCandidateRole,
        RawParametersRequiredRole,
        FormatBadgeRole,
        IsRawFileRole
    };

    explicit ThumbnailModel(ImageLoader* loader, QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    [[nodiscard]] Qt::DropActions supportedDragActions() const override;

    void setFiles(QVector<ImageFileRecord> files, bool preSortedByDefaultName = false);
    void appendFiles(const QVector<ImageFileRecord>& files);
    void updateFiles(const QVector<ImageFileRecord>& files);
    void ensureSortKeys();
    void invalidateThumbnail(const QString& path);
    void retranslate();
    void setSelectedPaths(const QStringList& paths);
    [[nodiscard]] QString pathAt(int row) const;
    [[nodiscard]] int rowForPath(const QString& path) const { return pathToRow_.value(path, -1); }
    [[nodiscard]] const QVector<ImageFileRecord>& files() const { return files_; }
    [[nodiscard]] const ImageFileRecord& recordAt(int row) const { return files_.at(row); }
    [[nodiscard]] FormatCategory categoryAt(int row) const { return categories_.at(row); }
    [[nodiscard]] bool isPanoramaCandidateAt(int row) const {
        return panoramaCandidates_.contains(files_.at(row).path);
    }
    [[nodiscard]] QSize dimensionsForPath(const QString& path) const {
        return dimensions_.value(path);
    }
    [[nodiscard]] bool isPathSelected(const QString& path) const {
        return selectedOrdinals_.contains(path);
    }
    [[nodiscard]] const FormatCounts& formatCounts() const { return formatCounts_; }
    [[nodiscard]] int imageCount() const { return formatCounts_.totalImages; }
    [[nodiscard]] const QVector<int>& directoryRows() const { return directoryRows_; }
    [[nodiscard]] bool isPreSortedByDefaultName() const { return preSortedByDefaultName_; }
    [[nodiscard]] static FormatCategory classifyRecord(const ImageFileRecord& record);

  private:
    void rebuildPathIndex();
    void rebuildDerivedState();
    void enqueueMetadataChanged(int row);
    void flushPendingMetadataChanges();

    ImageLoader* loader_;
    QVector<ImageFileRecord> files_;
    QVector<FormatCategory> categories_;
    QVector<int> directoryRows_;
    FormatCounts formatCounts_;
    QSet<QString> panoramaCandidates_;
    QHash<QString, int> pathToRow_;
    mutable QHash<QString, QSize> dimensions_;
    mutable QHash<QString, int> bitDepths_;
    QSet<QString> rawParametersRequired_;
    QStringList selectedPaths_;
    QHash<QString, int> selectedOrdinals_;
    QVector<int> pendingMetadataRows_;
    QTimer metadataFlushTimer_;
    // QML uses ThumbnailUrlRole; legacy decoration artwork is created only when requested.
    mutable QPixmap placeholder_;
    mutable QPixmap folderPlaceholder_;
    bool preSortedByDefaultName_ = false;
};

} // namespace mvpview
