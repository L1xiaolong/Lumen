#pragma once

#include <QObject>
#include <QFileSystemWatcher>
#include <QMutex>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <memory>
#include <optional>

namespace mvpview {

class BrowseController;
class ImageLoader;

// Owns the embedded 1-4 file-manager workspace. Each pane keeps an independent
// browsing session while decoding and thumbnail caches remain shared.
class BrowseWorkspaceController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(QVariantList panes READ panes NOTIFY panesChanged)
    Q_PROPERTY(int paneCount READ paneCount NOTIFY panesChanged)
    Q_PROPERTY(QObject* activePane READ activePane NOTIFY activePaneChanged)
    Q_PROPERTY(bool hasActivePane READ hasActivePane NOTIFY activePaneChanged)
    Q_PROPERTY(int activePaneIndex READ activePaneIndex NOTIFY activePaneChanged)
    Q_PROPERTY(bool canAddPane READ canAddPane NOTIFY panesChanged)
    Q_PROPERTY(QStringList workspaceSelectedPaths READ workspaceSelectedPaths
                   NOTIFY workspaceSelectionChanged)
    Q_PROPERTY(int workspaceSelectionCount READ workspaceSelectionCount
                   NOTIFY workspaceSelectionChanged)
    Q_PROPERTY(bool canCompare READ canCompare NOTIFY workspaceSelectionChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QVariantList paneDirectories READ paneDirectories NOTIFY paneDirectoriesChanged)
    Q_PROPERTY(QVariantList projects READ projects NOTIFY projectsChanged)
    Q_PROPERTY(QString lastRemovedProjectName READ lastRemovedProjectName NOTIFY lastRemovedProjectChanged)
    Q_PROPERTY(int thumbnailRevision READ thumbnailRevision NOTIFY thumbnailRevisionChanged)

  public:
    BrowseWorkspaceController(ImageLoader* loader,
                              const QString& initialDirectory = {},
                              bool deferInitialDirectory = false, QObject* parent = nullptr);
    ~BrowseWorkspaceController() override;

    [[nodiscard]] QVariantList panes() const;
    [[nodiscard]] int paneCount() const { return static_cast<int>(panes_.size()); }
    [[nodiscard]] QObject* activePane() const;
    [[nodiscard]] bool hasActivePane() const { return activeBrowsePane() != nullptr; }
    [[nodiscard]] BrowseController* activeBrowsePane() const;
    [[nodiscard]] int activePaneIndex() const { return activePaneIndex_; }
    [[nodiscard]] bool canAddPane() const { return panes_.size() < 4; }
    [[nodiscard]] QStringList workspaceSelectedPaths() const { return selectedImagePaths_; }
    [[nodiscard]] int workspaceSelectionCount() const {
        return static_cast<int>(selectedImagePaths_.size());
    }
    [[nodiscard]] bool canCompare() const;
    [[nodiscard]] QString statusText() const;
    [[nodiscard]] QVariantList paneDirectories() const;
    [[nodiscard]] QVariantList projects() const;
    [[nodiscard]] QString lastRemovedProjectName() const;
    [[nodiscard]] int thumbnailRevision() const { return thumbnailRevision_; }
    Q_INVOKABLE QString thumbnailUrlForPath(const QString& path) const;
    void retranslate();
    [[nodiscard]] ImageLoader* loader() const { return loader_; }

    Q_INVOKABLE void addFileManagerPane();
    Q_INVOKABLE void openDirectoryInNewPane(const QString& path);
    Q_INVOKABLE bool openDroppedUrls(const QList<QUrl>& urls, int targetPaneIndex = -1);
    Q_INVOKABLE void transferToOtherPane(bool move);
    Q_INVOKABLE void activatePane(int index);
    Q_INVOKABLE void closePane(int index);
    Q_INVOKABLE void selectPath(int paneIndex, const QString& path, bool extend = false,
                                bool toggle = false);
    Q_INVOKABLE void removeFromSelection(const QString& path);
    Q_INVOKABLE void swapSelectionOrder(int firstIndex, int secondIndex);
    Q_INVOKABLE QVariantMap findCrossPaneMatch() const;
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void setActiveDisplayMode(int mode);
    Q_INVOKABLE void setWorkspaceSortMode(int mode);
    Q_INVOKABLE void setWorkspaceSortOrder(int mode, bool descending);
    Q_INVOKABLE void compareSelected();
    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void startDeferredInitialDirectory();
    Q_INVOKABLE void addProject(const QString& path, bool pin = false);
    Q_INVOKABLE void removeProject(const QString& path);
    Q_INVOKABLE void undoRemoveProject();
    Q_INVOKABLE void clearUndoProjectBanner();
    Q_INVOKABLE void setProjectPinned(const QString& path, bool pinned);
    Q_INVOKABLE void watchExpandedFolders(const QStringList& paths);
    Q_INVOKABLE void loadProjectChildren(const QString& path);
    Q_INVOKABLE void refreshProjectsAvailability();
    Q_INVOKABLE void revealProjectInFileManager(const QString& path);

  signals:
    void panesChanged();
    void activePaneChanged();
    void workspaceSelectionChanged();
    void statusTextChanged();
    void imageTransformed(const QString& path);
    void fileMoved(const QString& source, const QString& destination);
    void filePathUndone(const QString& previousPath, const QString& restoredPath);
    void undoOperationFinished(const QString& message, bool failed);
    void paneDirectoriesChanged();
    void projectsChanged();
    void lastRemovedProjectChanged();
    void thumbnailRevisionChanged();
    void projectChildrenLoaded(const QString& path, const QVariantList& children, bool available);
    void compareRequested(const QStringList& paths);
    void directoryOpenFailed(const QString& path, const QString& message);
    void directoryAccessDenied(const QString& path);
    void recentDirectoryMissing(const QString& path);

  private:
    struct ProjectEntry {
        QString path;
        bool pinned = false;
        bool isRemoteOrRemovable = false;
        bool available = true;
        bool hasSubfolders = false;
    };

    BrowseController* createPane(const QString& initialDirectory, bool startEmpty);
    void recomputeSelection();
    void connectPane(BrowseController* pane);
    void synchronizeRecentFolders(BrowseController* source);
    void synchronizeRecentLocations(BrowseController* source);
    void synchronizeSortOrder(BrowseController* source);
    void synchronizeGridCellWidth(BrowseController* source);
    void normalizeDisplayModes();
    [[nodiscard]] int projectIndex(const QString& path) const;
    void loadSavedProjects();
    void saveProjects() const;
    void rebuildProjectWatcher();
    void scheduleProjectAvailabilityCheck();
    void probeSingleProjectSubfolders(const QString& path);
    void sortProjectsByPinned();

    struct DispatchGuard {
        QMutex mutex;
        BrowseWorkspaceController* target = nullptr;
    };

    ImageLoader* loader_ = nullptr;
    std::shared_ptr<DispatchGuard> dispatchGuard_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    QThreadPool probePool_;
    void followFolderChange(const QString& before, const QString& after);
    QFileSystemWatcher* expandedWatcher_ = nullptr;
    QSet<QString> dirtyFolders_;
    QFileSystemWatcher* projectWatcher_ = nullptr;
    QTimer* projectWatchTimer_ = nullptr;
    QTimer* undoRemoveTimer_ = nullptr;
    QVector<BrowseController*> panes_;
    QStringList selectedImagePaths_;
    QStringList preferredSelectionOrder_;
    QSet<QString> loadingProjectChildren_;
    QVector<ProjectEntry> projects_;
    std::optional<QPair<ProjectEntry, int>> lastRemovedProject_;
    QVector<QPair<QPointer<BrowseController>, QString>> lastRemovedPaneDirectories_;
    bool projectProbeRunning_ = false;
    bool projectWatcherInitialized_ = false;
    QString deferredInitialDirectory_;
    bool deferredInitialDirectoryPending_ = false;
    int activePaneIndex_ = -1;
    bool synchronizingRecentFolders_ = false;
    bool synchronizingRecentLocations_ = false;
    bool synchronizingSortOrder_ = false;
    bool synchronizingGridWidth_ = false;
    int thumbnailRevision_ = 0;
};

} // namespace mvpview
