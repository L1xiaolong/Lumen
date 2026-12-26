#pragma once

#include "io/directory_scanner.h"
#include "platform/full_screen_presentation_controller.h"
#include "qml/full_screen_controller.h"
#include "qml/image_clipboard.h"
#include "qml/image_properties_controller.h"
#include "qml/raw_parameters_controller.h"
#include "qml/window_chrome_controller.h"

#include <QFileSystemWatcher>
#include <QPointer>
#include <QQuickWindow>
#include <QRect>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlApplicationEngine;
class QQmlComponent;
class QScreen;

namespace mvpview {

class AppSettings;

class StandaloneViewer final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(bool includeSiblings READ includeSiblings NOTIFY includeSiblingsChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(bool fullScreen READ fullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(mvpview::WindowChromeController* windowChrome READ windowChrome CONSTANT)
    Q_PROPERTY(bool canUndoOperation READ canUndoOperation NOTIFY undoStateChanged)
    Q_PROPERTY(bool canRedoOperation READ canRedoOperation NOTIFY undoStateChanged)

public:
    StandaloneViewer(QQmlApplicationEngine& engine, ImageLoader* loader, AppSettings& settings);
    ~StandaloneViewer() override;

    bool open(const QStringList& paths, const QFileInfo& firstFile);
    void preloadWindow();
    void extendSystemSelection(QStringList& selection, const QStringList& additionalPaths);
    void queueInitialNavigation(int steps);
    bool includeSiblings() const { return includeSiblings_; }
    bool hasDrawnImage() const { return firstImageDrawn_; }
    bool isActive() const;
    bool fullScreen() const { return fullScreen_; }
    bool inNativeFullScreenTransition() const;
    bool hasImmersiveTitlebar() const;
    WindowChromeController* windowChrome() { return &windowChrome_; }
    QString currentPath() const { return controller_.currentPath(); }
    bool canUndoOperation() const;
    bool canRedoOperation() const;
    QQuickWindow* window() const { return window_.get(); }
    void setPresentationActive(bool active);
    Q_INVOKABLE void setFullScreen(bool fullScreen);
    Q_INVOKABLE void toggleFullScreen();
    Q_INVOKABLE void exitFullScreen();
    Q_INVOKABLE void setHudVisible(bool visible);
    Q_INVOKABLE void close();
    void releaseForStandby();
    void reloadIfCurrent(const QString& path);
    void applyFileMove(const QString& source, const QString& destination);
    void applyFileUndo(const QString& previousPath, const QString& restoredPath);
    Q_INVOKABLE void undoOperation();
    Q_INVOKABLE void redoOperation();
    Q_INVOKABLE void openFiles(const QList<QUrl>& urls);
    Q_INVOKABLE QStringList imageFilters() const;
    Q_INVOKABLE void openInWorkspace();
    Q_INVOKABLE void openCompare();
    Q_INVOKABLE void reportImageDrawn();

signals:
    void includeSiblingsChanged();
    void activeChanged();
    void fullScreenChanged();
    void undoStateChanged();
    void undoOperationFinished(const QString& message, bool failed);
    void windowPreparing(QQuickWindow* window);
    void startupPreviewCancelled();
    void firstImageDrawn();
    void sessionImageDrawn();
    void closed();
    void workspaceRequested(const QString& path);
    void compareRequested(const QStringList& paths);

private:
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    QRect defaultWindowGeometry(QScreen* screen) const;
    QRect fittedWindowGeometry(const QSize& imageSize, QScreen* screen) const;
    void applyAdaptiveGeometry(const QSize& imageSize);
#endif
    void recordWindowGeometry();
    void setFullScreenState(bool fullScreen);
    void scanSiblings();
    void scheduleSiblingScan();
    void updateSiblingWatch();
    void startSiblingDiscovery();
    void applyHistory(bool redo);
    [[nodiscard]] bool isRelevantPath(const QString& path) const;

    QQmlApplicationEngine& engine_;
    ImageLoader* loader_ = nullptr;
    AppSettings& settings_;
    FullScreenController controller_;
    ImagePropertiesController properties_;
    RawParametersController rawParameters_;
    ImageClipboard clipboard_;
    DirectoryScanner scanner_;
    QFileSystemWatcher siblingWatcher_;
    QTimer siblingRefreshTimer_;
    FullScreenPresentationController presentation_;
    WindowChromeController windowChrome_;
    std::unique_ptr<QQmlComponent> windowComponent_;
    std::unique_ptr<QQuickWindow> window_;
#ifdef Q_OS_MACOS
    QPointer<QScreen> resolvedSurfaceScreen_;
#endif
    QRect normalGeometry_;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QRect openingGeometry_;
#else
    bool pendingAutoFitToImage_ = false;
#endif
    QString scannedDirectory_;
#ifdef Q_OS_WIN
    struct WatchedDirectory;
    std::unique_ptr<WatchedDirectory> watchedDirectory_;
#endif
    quint64 scanGeneration_ = 0;
    int initialNavigation_ = 0;
    bool includeSiblings_ = false;
    bool fullScreen_ = false;
    bool hudVisible_ = false;
    bool windowMaximized_ = false;
    bool maximizedBeforeFullScreen_ = false;
    bool restoringFromFullScreen_ = false;
    bool restoringGeometry_ = false;
    bool firstImageDrawn_ = false;
    bool firstPreviewReady_ = false;
    bool sessionImageDrawn_ = false;
    bool initialImagePending_ = false;
};

} // namespace mvpview
