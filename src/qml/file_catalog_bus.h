#pragma once

#include <QObject>
#include <QString>

namespace mvpview {

// Process-wide GUI-thread event bus broadcasting filesystem mutations (move/rename,
// trash/removal, in-place image edit, and undo/redo path changes) so Browse, Compare,
// FullScreen, and StandaloneViewer stay synchronized without ad-hoc pairwise wiring.
class FileCatalogBus final : public QObject {
    Q_OBJECT

  public:
    static FileCatalogBus& instance() {
        static FileCatalogBus bus;
        return bus;
    }

    void publishMoved(const QString& source, const QString& destination) {
        if (source.isEmpty() || source == destination) return;
        emit fileMoved(source, destination);
    }

    void publishRemoved(const QString& path) {
        if (path.isEmpty()) return;
        emit fileRemoved(path);
    }

    void publishEdited(const QString& path) {
        if (path.isEmpty()) return;
        emit fileEdited(path);
    }

    void publishUndone(const QString& previousPath, const QString& restoredPath) {
        if (previousPath.isEmpty() && restoredPath.isEmpty()) return;
        emit fileUndone(previousPath, restoredPath);
    }

  signals:
    void fileMoved(const QString& source, const QString& destination);
    void fileRemoved(const QString& path);
    void fileEdited(const QString& path);
    void fileUndone(const QString& previousPath, const QString& restoredPath);

  private:
    FileCatalogBus() = default;
};

} // namespace mvpview
