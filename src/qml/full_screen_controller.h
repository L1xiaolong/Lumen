#pragma once

#include "core/image_types.h"
#include "io/image_loader.h"
#include "io/panorama_source.h"

#include <QCache>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <memory>
#include <optional>

namespace mvpview {

class QmlImageCanvas;
class PanoramaCanvas;
struct ViewState;

// Owns a full-screen viewing session while the QML page owns every visual and interaction
// surface. The controller deliberately exposes file operations as small commands rather than
// creating dialogs, menus, or windows.
class FullScreenController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(QStringList paths READ paths NOTIFY stateChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY stateChanged)
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY stateChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY stateChanged)
    Q_PROPERTY(QString fileType READ fileType NOTIFY stateChanged)
    Q_PROPERTY(QString fileSizeText READ fileSizeText NOTIFY stateChanged)
    Q_PROPERTY(QSize imageSize READ imageSize NOTIFY stateChanged)
    Q_PROPERTY(QString positionText READ positionText NOTIFY stateChanged)
    Q_PROPERTY(bool canGoPrevious READ canGoPrevious NOTIFY stateChanged)
    Q_PROPERTY(bool canGoNext READ canGoNext NOTIFY stateChanged)
    Q_PROPERTY(int frameIndex READ frameIndex NOTIFY stateChanged)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY stateChanged)
    Q_PROPERTY(bool rawParametersRequired READ rawParametersRequired NOTIFY stateChanged)
    Q_PROPERTY(bool rawFile READ rawFile NOTIFY stateChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY stateChanged)
    Q_PROPERTY(bool panoramaAvailable READ panoramaAvailable NOTIFY stateChanged)
    Q_PROPERTY(bool panoramaEnabled READ panoramaEnabled NOTIFY stateChanged)

  public:
    explicit FullScreenController(ImageLoader* loader, QObject* parent = nullptr);
    ~FullScreenController() override;

    [[nodiscard]] QStringList paths() const { return paths_; }
    [[nodiscard]] int currentIndex() const { return currentIndex_; }
    [[nodiscard]] QString currentPath() const;
    [[nodiscard]] QString fileName() const;
    [[nodiscard]] QString fileType() const;
    [[nodiscard]] QString fileSizeText() const;
    [[nodiscard]] QSize imageSize() const;
    [[nodiscard]] QString positionText() const;
    [[nodiscard]] bool canGoPrevious() const { return currentIndex_ > 0; }
    [[nodiscard]] bool canGoNext() const {
        return currentIndex_ >= 0 && currentIndex_ + 1 < paths_.size();
    }
    [[nodiscard]] bool loading() const { return loading_; }
    [[nodiscard]] int frameIndex() const { return frameIndex_.value_or(0); }
    [[nodiscard]] int frameCount() const { return frameCount_; }
    [[nodiscard]] bool rawParametersRequired() const { return rawParametersRequired_; }
    [[nodiscard]] bool rawFile() const;
    [[nodiscard]] QString errorText() const { return errorText_; }
    [[nodiscard]] bool panoramaAvailable() const { return panoramaInfo_.canPreview; }
    [[nodiscard]] bool panoramaEnabled() const { return panoramaEnabled_; }

    Q_INVOKABLE void open(const QStringList& paths, int initialIndex);
    void open(const QStringList& paths, int initialIndex, const QFileInfo& firstFile);
    void replacePathsKeepingCurrent(QStringList paths);
    Q_INVOKABLE void closeSession();
    Q_INVOKABLE void attachCanvas(QObject* canvas);
    Q_INVOKABLE void attachPanorama(QObject* canvas);
    Q_INVOKABLE void setPanoramaEnabled(bool enabled);
    Q_INVOKABLE void showPrevious();
    Q_INVOKABLE void showNext();
    Q_INVOKABLE void showFrame(int index);
    Q_INVOKABLE void openFrameExportPicker(QWindow* parentWindow);
    Q_INVOKABLE QString startFrameExport(const QString& path, const QUrl& destination, const QString& format);
    Q_INVOKABLE void cancelImageExport();
    Q_INVOKABLE void fitImage();
    Q_INVOKABLE void actualPixels();
    Q_INVOKABLE void reload();
    void retranslate();
    Q_INVOKABLE void copyCurrent(bool cut = false);
    Q_INVOKABLE QString renameCurrentTo(const QString& requestedName);
    Q_INVOKABLE QString moveCurrentToTrash();
    Q_INVOKABLE QString revealCurrent();
    void applyFileMove(const QString& source, const QString& destination);
    void applyFileUndo(const QString& previousPath, const QString& restoredPath);

  signals:
    void stateChanged();
    void filesystemChanged();
    void closeRequested();
    void imageExportPickerFinished(const QUrl& destination, const QString& format, bool overwrite, const QString& error);
    void imageExportProgress(int completed);
    void imageExportFinished(const QString& summary, const QStringList& errors);

  private:
    void showIndex(int index, const QFileInfo& firstFile = {});
    void removeIndex(int index);
    void clearSequence();
    void discoverSequence(const ImageFrame& frame);
    void loadFlatFrame(std::optional<int> index);
    void applyPanoramaProbe(const QString& path, const PanoramaInfo& info, const QFileInfo& firstFile = {});
    void startFlatPreview(const QString& path, quint64 generation, const QFileInfo& firstFile = {});
    void cancelImageRequests();
    void requestPreview(const QString& path, quint64 generation, QSize size, bool quick,
                        const QFileInfo& firstFile = {});
    void scheduleFullFrame(const QString& path, quint64 generation);
    void updateZoomDetail(const ViewState& state, bool force = false);
    void requestDetailRegion(const QRect& region);
    [[nodiscard]] QRect visibleSourceRegion(const ViewState& state) const;
    void requestFullFrame(const QString& path, quint64 generation);
    void refreshCanvas(bool resetView);

    struct DispatchGuard {
        QMutex mutex;
        FullScreenController* target = nullptr;
    };

    ImageLoader* loader_ = nullptr;
    std::shared_ptr<DispatchGuard> dispatchGuard_;
    QThreadPool backgroundPool_;
    QPointer<QmlImageCanvas> canvas_;
    QPointer<PanoramaCanvas> panorama_;
    QCache<QString, PanoramaInfo> panoramaProbes_{96};
    QCache<QString, bool> panoramaOverrides_{96};
    PanoramaInfo panoramaInfo_;
    QString panoramaKey_;
    bool panoramaEnabled_ = false;
    QStringList paths_;
    QHash<QString, int> trashedIndices_;
    int currentIndex_ = -1;
    std::optional<RawImageParameters> rawFrameParameters_;
    std::optional<int> frameIndex_;
    QString frameFileFormat_;
    int frameCount_ = 0;
    bool rawParametersRequired_ = false;
    bool exportBusy_ = false;
    std::shared_ptr<std::atomic<bool>> exportCancel_;
    quint64 generation_ = 0;
    bool loading_ = false;
    bool fullRequested_ = false;
    bool exactResolutionRequested_ = false;
    QString errorText_;
    ImageFramePtr frame_;
    ImageFramePtr detailFrame_;
    QRect requestedDetailRegion_;
    LoadHandle previewHandle_;
    LoadHandle detailHandle_;
    LoadHandle fullHandle_;
    QTimer fullLoadTimer_;
};

} // namespace mvpview
