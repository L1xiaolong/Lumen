#pragma once

#include "core/image_types.h"
#include "io/image_loader.h"
#include "render/raster_viewport.h"
#include <QObject>
#include <QStringList>
#include <QVector>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <array>

namespace mvpview {

class QmlImageCanvas;

// Presentation-independent comparison session. It owns exactly the same
// asynchronous preview/full-frame lifecycle used by CompareWindow.
class CompareController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(QStringList paths READ paths NOTIFY pathsChanged)
    Q_PROPERTY(int presentationMode READ presentationMode WRITE setPresentationMode NOTIFY presentationModeChanged)
    Q_PROPERTY(qreal splitAmount READ splitAmount WRITE setSplitAmount NOTIFY splitAmountChanged)
    Q_PROPERTY(bool synchronized READ synchronized WRITE setSynchronized NOTIFY synchronizedChanged)
    Q_PROPERTY(bool holdCandidate READ holdCandidate WRITE setHoldCandidate NOTIFY holdCandidateChanged)
    Q_PROPERTY(bool fileInformationVisible READ fileInformationVisible WRITE setFileInformationVisible
                   NOTIFY fileInformationVisibleChanged)
    Q_PROPERTY(bool exifVisible READ exifVisible WRITE setExifVisible NOTIFY exifVisibleChanged)
    Q_PROPERTY(bool histogramVisible READ histogramVisible WRITE setHistogramVisible
                   NOTIFY histogramVisibleChanged)
    Q_PROPERTY(bool pixelValueVisible READ pixelValueVisible WRITE setPixelValueVisible
                   NOTIFY pixelValueVisibleChanged)
    Q_PROPERTY(bool thumbnailVisible READ thumbnailVisible WRITE setThumbnailVisible
                   NOTIFY thumbnailVisibleChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(int histogramRevision READ histogramRevision NOTIFY histogramRevisionChanged)

  public:
    explicit CompareController(ImageLoader* loader, QObject* parent = nullptr);
    QStringList paths() const { return paths_; }
    int presentationMode() const { return presentationMode_; }
    qreal splitAmount() const { return splitAmount_; }
    bool synchronized() const { return synchronized_; }
    bool holdCandidate() const { return holdCandidate_; }
    bool fileInformationVisible() const { return fileInformationVisible_; }
    bool exifVisible() const { return exifVisible_; }
    bool histogramVisible() const { return histogramVisible_; }
    bool pixelValueVisible() const { return pixelValueVisible_; }
    bool thumbnailVisible() const { return thumbnailVisible_; }
    ImageFramePtr frame(int slot) const;
    int revision() const { return revision_; }
    int histogramRevision() const { return histogramRevision_; }
    Q_INVOKABLE QString fileText(int slot) const;
    Q_INVOKABLE QString cameraText(int slot) const;
    Q_INVOKABLE QString slotError(int slot) const;
    Q_INVOKABLE bool slotLoading(int slot) const;
    Q_INVOKABLE bool canRotateSlot(int slot) const;

    Q_INVOKABLE void setPaths(const QStringList& paths);
    Q_INVOKABLE void closeSession();
    Q_INVOKABLE void reload();
    void retranslate();
    void reloadImage(const QString& path);
    void applyFileMove(const QString& source, const QString& destination);
    void applyFileUndo(const QString& previousPath, const QString& restoredPath);
    Q_INVOKABLE void setPresentationMode(int mode);
    Q_INVOKABLE void setSplitAmount(qreal amount);
    Q_INVOKABLE void setSynchronized(bool enabled);
    Q_INVOKABLE void setHoldCandidate(bool active);
    Q_INVOKABLE void setFileInformationVisible(bool visible);
    Q_INVOKABLE void setExifVisible(bool visible);
    Q_INVOKABLE void setHistogramVisible(bool visible);
    Q_INVOKABLE void setPixelValueVisible(bool visible);
    Q_INVOKABLE void setThumbnailVisible(bool visible);
    Q_INVOKABLE void attachCanvas(QObject* canvas);
    Q_INVOKABLE void fitAll();
    Q_INVOKABLE void actualPixelsAll();
    Q_INVOKABLE QString rotateClockwise(int slot);
    Q_INVOKABLE QString rotateCounterClockwise(int slot);
    Q_INVOKABLE QVariantList pixelTexts(int sourceSlot, int x, int y);
    Q_INVOKABLE void clearPixelTexts();
    Q_INVOKABLE void requestHistogram(int slot);
    Q_INVOKABLE QVariantMap histogram(int slot) const;

  signals:
    void pathsChanged();
    void presentationModeChanged();
    void splitAmountChanged();
    void synchronizedChanged();
    void holdCandidateChanged();
    void fileInformationVisibleChanged();
    void exifVisibleChanged();
    void histogramVisibleChanged();
    void pixelValueVisibleChanged();
    void pixelTextsChanged(int sourceSlot, QPoint pixel);
    void thumbnailVisibleChanged();
    void frameChanged(int slot, bool fullResolution);
    void loadFailed(int slot, const QString& error);
    void revisionChanged();
    void histogramRevisionChanged();
    void histogramChanged(int slot);
    void imageTransformed(const QString& path);
    void rotationFinished(int slot, const QString& path, const QString& error);

  private:
    void requestFrame(int slot, const QString& path);
    void requestPreview(int slot, const QString& path, quint64 generation, QSize size,
                        std::optional<RawImageParameters> raw, bool quick);
    void requestFullFrame(int slot, LoadCategory category);
    void requestMetadata(int slot);
    void requestAutomaticFullFrames();
    void ensureFullFrames();
    void refreshCanvas(int changedSlot = -1, bool resetChangedView = false);
    void clearHistograms(int slot);
    void completeHistogram(int slot, quint64 generation, QVariantMap value);
    QString rotateSlot(int slot, bool clockwise);
    ImageLoader* loader_;
    QStringList paths_;
    QVector<ImageFramePtr> frames_;
    QStringList errors_;
    QVector<quint64> generations_;
    quint64 nextGeneration_ = 0;
    QPointer<QmlImageCanvas> canvas_;
    QMetaObject::Connection canvasProbeConnection_;
    std::array<RasterPixelProbe, 4> pixelProbes_;
    int pixelSourceSlot_ = -1;
    QPoint pixelSourcePoint_;
    int presentationMode_ = 0;
    qreal splitAmount_ = 0.5;
    bool synchronized_ = true;
    bool holdCandidate_ = false;
    bool fileInformationVisible_ = true;
    bool exifVisible_ = false;
    bool histogramVisible_ = false;
    bool pixelValueVisible_ = false;
    bool thumbnailVisible_ = true;
    int revision_ = 0;
    int histogramRevision_ = 0;
    QVector<quint64> histogramGenerations_;
    quint64 nextHistogramGeneration_ = 0;
    QVector<bool> histogramRequested_;
    QVector<QVariantMap> displayHistograms_;
    QVector<LoadHandle> histogramHandles_;
    QVector<LoadHandle> metadataHandles_;
    QVector<ImageMetadata> metadata_;
    QVector<LoadHandle> previewHandles_;
    QVector<LoadHandle> fullHandles_;
    QVector<bool> fullRequested_;
    QVector<bool> fullResolution_;
    QSet<QString> rotatingPaths_;
    QTimer automaticFullLoadTimer_;
};

} // namespace mvpview
