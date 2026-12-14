#include "qml/workspace_file_test.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"

#include <QDir>
#include <QImage>
#include <QMimeData>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QTest>

namespace mvpview {

int testWorkspaceFiles(BrowseWorkspaceController& workspace) {
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    const QDir root(temp.path());
    auto* pane = workspace.activeBrowsePane();
    const QString source = root.filePath("a #1.png");
    const QString target = root.filePath("New folder");
    const QString destination = QDir(target).filePath("a #1.png");
    const QList<QUrl> urls{QUrl::fromLocalFile(source)};
    QImage image(4, 4, QImage::Format_RGB32);
    image.fill(Qt::blue);
    if (!image.save(source) || pane->createFolderIn({}, "invalid").isEmpty())
        return 1;
    if (!pane->createFolderIn(root.path(), "New folder").isEmpty() ||
        pane->suggestedFolderName(root.path(), "New folder") != "New folder 2") {
        qCritical("Folder creation or unique name failed");
        return 1;
    }
    pane->selectPath(source);
    if (pane->fileDropAction(urls, target, false) != Qt::CopyAction) return 1;
    pane->setDraggingFiles(true);
    if (pane->fileDropAction(urls, root.path(), false) != Qt::IgnoreAction ||
        pane->fileDropAction(urls, target, false) != Qt::MoveAction ||
        pane->fileDropAction(urls, target, true) != Qt::CopyAction) {
        qCritical("Unexpected drop action");
        return 1;
    }
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/MvpViewQml/Mvp/FileDropArea.qml")));
    QQuickWindow window;
    window.resize(200, 120);
    std::unique_ptr<QObject> receiver(component.createWithInitialProperties({
        {"controller", QVariant::fromValue(pane)}, {"directory", target}
    }));
    auto* area = qobject_cast<QQuickItem*>(receiver.get());
    if (!area) {
        qCritical() << component.errors();
        return 1;
    }
    area->setParentItem(window.contentItem());
    area->setSize(window.size());
    QMimeData mime;
    mime.setUrls(urls);
    for (bool copy : {true, false}) {
        const Qt::DropActions actions = copy ? Qt::CopyAction : Qt::MoveAction | Qt::CopyAction;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        const QPointF pos(50, 50);
#else
        const QPoint pos(50, 50);
#endif
        QDragEnterEvent enter(pos, actions, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &enter);
        QDropEvent drop(pos, actions, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &drop);
        if (!drop.isAccepted() || drop.dropAction() != (copy ? Qt::CopyAction : Qt::MoveAction)) {
            qCritical("FileDropArea rejected the expected action");
            return 1;
        }
        if (!QTest::qWaitFor([] { return !BrowseController::hasPendingFileOperations(); }) ||
            !QFileInfo::exists(destination) || QFileInfo::exists(source) != copy) {
            qCritical("Transfer failed");
            return 1;
        }
        QSignalSpy undone(pane, &BrowseController::undoOperationFinished);
        pane->undoOperation();
        if (!undone.wait(5000) || !QFileInfo::exists(source) || QFileInfo::exists(destination)) {
            qCritical("Undo transfer failed");
            return 1;
        }
    }
    pane->setDraggingFiles(false);
    workspace.watchExpandedFolders({target});
    QSignalSpy changes(&workspace, &BrowseWorkspaceController::projectChildrenLoaded);
    if (!QDir(target).mkdir("nested") || !changes.wait(5000) ||
        changes.first().first().toString() != target || changes.first().at(1).toList().size() != 1) {
        qCritical("Expanded folder did not refresh");
        return 1;
    }
    if (!pane->renameFolder(QDir(target).filePath("nested"), "renamed").isEmpty() ||
        !QDir(target).exists("renamed")) return 1;

    workspace.watchExpandedFolders({});
    return 0;
}

} // namespace mvpview
