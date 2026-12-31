#include "qml/workspace_file_test.h"
#include "browser/thumbnail_model.h"
#include "core/result_buffer_budget.h"
#include "core/view_state.h"
#include "io/directory_scanner.h"
#include "io/image_transformer.h"
#include "io/raw_preset_store.h"
#include "qml/icon_image_provider.h"
#include "qml/thumbnail_image_provider.h"
#include "qml/full_screen_controller.h"
#include "io/drop_copy_operation.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"

#include "io/batch_rename.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QDir>
#include <QDrag>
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
namespace {

int testFileDrag(BrowseController& pane, const QString& path) {
    const QList<QUrl> expected{QUrl::fromLocalFile(path)};
    pane.selectPath(path);
    QWindow window;
    window.resize(200, 120);
    window.show();
    if (!QTest::qWaitForWindowExposed(&window)) return 1;
    const QPoint point(40, 40);
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, point);

    // The file delegate can disappear before the native drag starts.
    auto* delegate = new QQuickItem;
    QMetaObject::invokeMethod(delegate, [&] {
        pane.startFileDrag(path, {}, {});
    }, Qt::DirectConnection);
    delete delegate;

    bool checked = false;
    bool sourceIsStable = false;
    QMetaObject::invokeMethod(&window, [&] {
        auto* app = QCoreApplication::instance();
        const auto* drag = app->findChild<QDrag*>(Qt::FindDirectChildrenOnly);
        sourceIsStable = drag && drag->source() == app && drag->mimeData() &&
                         drag->mimeData()->urls() == expected;
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, point);
        checked = true;
    }, Qt::QueuedConnection);

    if (!QTest::qWaitFor([&] { return checked; }) || !sourceIsStable) {
        qCritical("File drag did not retain an application-owned source and its URL data");
        return 1;
    }
    if (pane.isInternalFileDrag(expected)) {
        qCritical("File drag did not clear its internal selection after finishing");
        return 1;
    }
    return 0;
}

} // namespace

int testWorkspaceFiles(BrowseWorkspaceController& workspace) {
    const auto failed = [](int line) {
        qCritical() << "Workspace regression at line" << line;
        return 1;
    };
    QTemporaryDir temp;
    if (!temp.isValid()) return failed(__LINE__);
    const QDir root(temp.path());
    auto* pane = workspace.activeBrowsePane();
    const QString source = root.filePath("a #1.png");
    const QString target = root.filePath("New folder");
    const QString destination = QDir(target).filePath("a #1.png");
    const QList<QUrl> urls{QUrl::fromLocalFile(source)};
    QImage image(4, 4, QImage::Format_RGB32);
    image.fill(Qt::blue);
    if (qEnvironmentVariable("LUMEN_WORKSPACE_TEST_MODE") == QStringLiteral("file_drag")) {
        if (!image.save(source)) return failed(__LINE__);
        return testFileDrag(*pane, source);
    }
    if (!image.save(source) || pane->createFolderIn({}, "invalid").isEmpty())
        return failed(__LINE__);
    if (!pane->createFolderIn(root.path(), "New folder").isEmpty() ||
        pane->suggestedFolderName(root.path(), "New folder") != "New folder 2") {
        qCritical("Folder creation or unique name failed");
        return failed(__LINE__);
    }
    pane->selectPath(source);
    if (pane->fileDropAction(urls, target, false) != Qt::CopyAction) return failed(__LINE__);
    pane->setDraggingFiles(true);
    if (pane->fileDropAction(urls, root.path(), false) != Qt::IgnoreAction ||
        pane->fileDropAction(urls, target, false) != Qt::MoveAction ||
        pane->fileDropAction(urls, target, true) != Qt::CopyAction) {
        qCritical("Unexpected drop action");
        return failed(__LINE__);
    }
    QQmlEngine engine;
    engine.addImageProvider("thumbnail", new ThumbnailImageProvider(workspace.loader()));
    engine.addImageProvider("icons", new IconImageProvider());
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/MvpViewQml/Mvp/FileDropArea.qml")));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QQuickWindow window;
    window.resize(200, 120);
    std::unique_ptr<QObject> receiver(component.createWithInitialProperties({
        {"controller", QVariant::fromValue(pane)}, {"directory", target}
    }));
    auto* area = qobject_cast<QQuickItem*>(receiver.get());
    if (!area) {
        qCritical() << component.errors();
        return failed(__LINE__);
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
            return failed(__LINE__);
        }
        if (!QTest::qWaitFor([] { return !BrowseController::hasPendingFileOperations(); }) ||
            !QFileInfo::exists(destination) || QFileInfo::exists(source) != copy) {
            qCritical("Transfer failed");
            return failed(__LINE__);
        }
        QSignalSpy undone(pane, &BrowseController::undoOperationFinished);
        pane->undoOperation();
        if (!undone.wait(5000) || !QFileInfo::exists(source) || QFileInfo::exists(destination)) {
            qCritical("Undo transfer failed");
            return failed(__LINE__);
        }
    }
    pane->setDraggingFiles(false);
    const QList<QUrl> folderUrls{QUrl::fromLocalFile(target)};
    if (!QDir(target).mkdir("descendant") ||
        pane->fileDropAction(folderUrls, target, false) != Qt::IgnoreAction ||
        pane->fileDropAction(folderUrls, QDir(target).filePath("descendant"), true) != Qt::IgnoreAction ||
        !QDir(target).rmdir("descendant"))
        return failed(__LINE__);
#ifndef Q_OS_WIN
    const QString alias = root.filePath("alias");
    if (!QFile::link(root.path(), alias)) return failed(__LINE__);
    pane->selectPath(source);
    pane->setDraggingFiles(true);
    if (!pane->isInternalFileDrag({QUrl::fromLocalFile(QDir(alias).filePath("a #1.png"))}))
        return failed(__LINE__);
    pane->setDraggingFiles(false);
    if (!QFile::remove(alias)) return failed(__LINE__);
#endif
    workspace.watchExpandedFolders({target});
    QSignalSpy changes(&workspace, &BrowseWorkspaceController::projectChildrenLoaded);
    if (!QDir(target).mkdir("nested") || !changes.wait(5000) ||
        changes.first().first().toString() != target || changes.first().at(1).toList().size() != 1) {
        qCritical("Expanded folder did not refresh");
        return failed(__LINE__);
    }
    if (!pane->renameFolder(QDir(target).filePath("nested"), "renamed").isEmpty() ||
        !QDir(target).exists("renamed")) return failed(__LINE__);

    workspace.watchExpandedFolders({});
    const auto idle = [] {
        return QTest::qWaitFor([] { return !BrowseController::hasPendingFileOperations(); });
    };
    const auto undo = [&] {
        QSignalSpy finished(pane, &BrowseController::undoOperationFinished);
        pane->undoOperation();
        return finished.wait(5000) && !finished.first().at(1).toBool();
    };
    const auto redo = [&] {
        QSignalSpy finished(pane, &BrowseController::undoOperationFinished);
        pane->redoOperation();
        return finished.wait(5000) && !finished.first().at(1).toBool();
    };
    const QString upper = root.filePath("A #1.PNG");
    QFile sidecar(source + ".mvpview.json");
    if (!sidecar.open(QIODevice::WriteOnly) || sidecar.write("{}") != 2) return failed(__LINE__);
    sidecar.close();
    QString renameError;
    if (!BrowseController::renameFileWithUndo(source, upper, renameError) ||
        !QDir(root.path()).entryList().contains("A #1.PNG") || !QDir(root.path()).entryList().contains("A #1.PNG.mvpview.json") ||
        !undo() || !QDir(root.path()).entryList().contains("a #1.png") || !QDir(root.path()).entryList().contains("a #1.png.mvpview.json")) {
        qCritical() << "Case-only rename or undo failed" << renameError << QDir(root.path()).entryList() << pane->statusText();
        return failed(__LINE__);
    }
    const auto other = root.filePath("second.png");
    if (!image.save(other)) return failed(__LINE__);
    if (!pane->organize({source, other}, root.path(), true, "Album").isEmpty() || !idle() ||
        !root.exists("Album/second.png") || !root.exists("Album/a #1.png.mvpview.json") ||
        !undo() || !redo() || !root.exists("Album/second.png") || !undo() || root.exists("Album") || !root.exists(other) || !root.exists(source)) {
        qCritical("Group or compound undo failed");
        return failed(__LINE__);
    }
    {
        FullScreenController viewer(workspace.loader());
        QObject::connect(&workspace, &BrowseWorkspaceController::fileMoved, &viewer, &FullScreenController::applyFileMove);
        QObject::connect(&workspace, &BrowseWorkspaceController::filePathUndone, &viewer, &FullScreenController::applyFileUndo);
        viewer.open({source, other}, 0);
        if (!pane->organize({source}, target, true).isEmpty() || !idle() ||
            viewer.currentPath() != other || !undo() || viewer.currentPath() != source) {
            qCritical("Full-screen move or undo failed");
            return failed(__LINE__);
        }
        viewer.closeSession();
    }
    if (!pane->organize({source}, root.path(), true, "Occupied").isEmpty() || !idle() || !undo() ||
        !root.mkdir("Occupied")) return failed(__LINE__);
    QSignalSpy rejected(pane, &BrowseController::undoOperationFinished);
    pane->redoOperation();
    if (!rejected.wait(5000) || !rejected.first().at(1).toBool() || !root.exists(source) ||
        !root.rmdir("Occupied") || !redo() || !undo()) {
        qCritical("Grouped redo must stop if a new directory occupies the target");
        return failed(__LINE__);
    }
    const auto folder = QDir(target).filePath("renamed");
    if (!pane->organize({folder}, root.path(), true).isEmpty() || !idle() ||
        !root.exists("renamed") || !undo() || !root.exists(folder)) {
        qCritical("Folder move or undo failed");
        return failed(__LINE__);
    }
    image.fill(Qt::red);
    if (!image.save(destination)) return failed(__LINE__);
    for (const auto& choice : QStringList{"cancel", "skip", "keep", "replace"}) {
        if (!pane->organize({source}, target, false).isEmpty() ||
            !QTest::qWaitFor([&] { return pane->transferState().contains("conflict"); }) ||
            !BrowseController::hasPendingFileOperations() || pane->canUndoOperation()) {
            qCritical("Missing conflict prompt");
            return failed(__LINE__);
        }
        QString blockedRename;
        if (BrowseController::renameFileWithUndo(source, root.filePath("blocked.png"), blockedRename) ||
            blockedRename.isEmpty() || !root.exists(source)) return failed(__LINE__);
        pane->resolveTransfer(choice);
        if (!idle() || !pane->transferState().isEmpty()) return failed(__LINE__);
        if (choice == "keep" && (!QDir(target).exists("a #1 copy.png") || !undo())) return failed(__LINE__);
        if (choice == "replace" && (QImage(destination).pixelColor(0, 0) != Qt::blue || !undo() || !redo() || !undo())) {
            qCritical() << "Replacement or undo failed" << pane->statusText();
            return failed(__LINE__);
        }
        if (QImage(destination).pixelColor(0, 0) != Qt::red || !root.exists(source)) return failed(__LINE__);
    }
    std::atomic_bool cancel{false};
    TransferOptions options{ConflictPolicy::KeepBoth, &cancel, [&](int, const QString&) { cancel.store(true); }};
    const auto stopped = FileTransferOperation::execute({other, source}, target, FileTransferMode::Copy, options);
    if (!stopped.cancelled || !stopped.completed.isEmpty() || QDir(target).exists("second.png")) return failed(__LINE__);

    cancel.store(false);
    options.progress = [&](int index, const QString&) { if (index == 1) cancel.store(true); };
    const auto partial = FileTransferOperation::execute({other, source}, target, FileTransferMode::Copy, options);
    if (!partial.cancelled || partial.completed.size() != 1 || !QDir(target).exists("second.png") ||
        QDir(target).exists("a #1 copy.png")) return failed(__LINE__);

    pane->openDirectory(root.path());
    pane->setDisplayMode(0);
    if (!QTest::qWaitFor([&] { return pane->thumbnails()->rowCount() == 2 && !pane->scanning(); })) return failed(__LINE__);
    pane->copyNames({source, other}, false);
    if (QGuiApplication::clipboard()->text() != "a #1.png\nsecond.png") return failed(__LINE__);
    pane->copyNames({source}, true);
    if (QGuiApplication::clipboard()->text() != QDir::toNativeSeparators(source)) return failed(__LINE__);
    pane->copyImage(source);
    if (!QTest::qWaitFor([] { return !QGuiApplication::clipboard()->image().isNull(); }) ||
        QGuiApplication::clipboard()->image().pixelColor(0, 0) != Qt::blue) {
        qCritical("Copy pixels failed");
        return failed(__LINE__);
    }
    pane->selectPath(source);
    pane->duplicateSelected();
    if (!idle() || !root.exists("a #1 copy.png.mvpview.json") || !undo() || root.exists("a #1 copy.png") ||
        !redo() || !root.exists("a #1 copy.png") || !undo()) {
        qCritical() << "Duplicate or redo failed" << pane->statusText();
        return failed(__LINE__);
    }
    const QVariantMap renameOptions{{"prefix", "day_"}, {"suffix", "_"}, {"find", "second"}, {"replace", "shot"},
                              {"number", true}, {"start", 4}, {"digits", 2}};
    QSignalSpy renamed(pane, &BrowseController::batchRenameFinished);
    pane->batchRename({source, other}, renameOptions);
    if (!renamed.wait(5000) || !renamed.first().first().toString().isEmpty() ||
        !root.exists("day_a #1_04.png.mvpview.json") || !root.exists("day_shot_05.png") ||
        !undo() || !root.exists(source) || !redo() || !root.exists("day_shot_05.png") || !undo()) {
        qCritical() << "Batch rename failed" << pane->statusText() << renamed;
        return failed(__LINE__);
    }
    const auto blockingSidecar = root.filePath("trip_a #1.png.mvpview.json");
    if (!QFile::copy(source + ".mvpview.json", blockingSidecar)) return failed(__LINE__);
    const auto companionCollision = pane->previewRename({source}, {{"prefix", "trip_"}});
    if (companionCollision.value("error").toString().isEmpty() || !QFile::remove(blockingSidecar))
        return failed(__LINE__);
    const RenamePlan collision{{source}, {other}, {}};
    if (collision.execute().isEmpty() || !root.exists(source) || !root.exists(other)) return failed(__LINE__);
    const RenamePlan swap{{source, other}, {other, source}, {}};
    if (!swap.execute().isEmpty() || !root.exists("second.png.mvpview.json") || !swap.execute().isEmpty()) {
        qCritical("Cyclic rename failed");
        return failed(__LINE__);
    }
    QStringList failures;
    if (BrowseController::trashFilesWithUndo({source}, failures) != 1 || !undo() || !redo() ||
        root.exists(source) || !undo() || !root.exists(source)) {
        qCritical() << "Trash history failed" << pane->statusText();
        return failed(__LINE__);
    }
    const auto editError = BrowseController::applyImageEdit(other, {}, [&] {
        return image.save(other) ? QString{} : QStringLiteral("write failed");
    });
    if (!editError.isEmpty() || !undo() || QImage(other).pixelColor(0, 0) != Qt::blue ||
        !redo() || QImage(other).pixelColor(0, 0) != Qt::red || !undo()) {
        qCritical() << "Image edit history failed" << editError << pane->statusText();
        return failed(__LINE__);
    }
    if (!pane->createFolderIn(root.path(), "Target").isEmpty() || pane->canRedoOperation()) return failed(__LINE__);
    workspace.openDirectoryInNewPane(root.filePath("Target"));
    if (!QTest::qWaitFor([&] { return workspace.paneCount() == 2 && workspace.activeBrowsePane()->currentDirectory() == root.filePath("Target"); })) {
        qCritical("Could not open second pane");
        return failed(__LINE__);
    }
    workspace.activatePane(0);
    pane->selectPath(source);
    workspace.transferToOtherPane(false);
    if (!idle() || !root.exists("Target/a #1.png") || !root.exists(source) || !undo()) return failed(__LINE__);
    pane->selectPath(source);
    workspace.transferToOtherPane(true);
    if (!idle() || !root.exists("Target/a #1.png") || root.exists(source) || !undo()) return failed(__LINE__);
    workspace.closePane(1);
    if (!undo() || root.exists("Target") || !redo() || !root.exists("Target") || !undo()) return failed(__LINE__);
    if (!QTest::qWaitFor([&] { return pane->thumbnails()->rowCount() == 2 && !pane->scanning(); })) return failed(__LINE__);
    pane->setDisplayMode(1);
    if (!QTest::qWaitFor([&] { return pane->thumbnails()->rowCount() == 3; })) return failed(__LINE__);
    pane->selectRectangle(2, 0, 1, 0, 0, {});
    if (pane->selectionCount() != 2 || !pane->selectedPaths().contains(target)) return failed(__LINE__);
    pane->selectRectangle(2, 0, 0, 1, 1, pane->selectedPaths());
    if (pane->selectionCount() != 3) return failed(__LINE__);
    for (int mode : {2, 0}) {
        pane->setDisplayMode(mode);
        if (pane->thumbnails()->rowCount() != 2 || pane->thumbnailIndexForPath(target) >= 0)
            return failed(__LINE__);
    }
    // Exercise pointer routing and the dialog against the real sorted grid.
    area->setParentItem(nullptr);
    window.resize(840, 520);
    QQmlComponent view(&engine, QUrl(QStringLiteral("qrc:/MvpViewQml/Mvp/BrowserPane.qml")));
    std::unique_ptr<QObject> browser(view.createWithInitialProperties({
        {"controller", QVariant::fromValue(pane)}, {"workspaceController", QVariant::fromValue(&workspace)},
        {"paneIndex", 0}
    }));
    auto* item = qobject_cast<QQuickItem*>(browser.get());
    if (!item) {
        qCritical() << view.errors();
        return failed(__LINE__);
    }
    item->setParentItem(window.contentItem());
    item->setSize(window.size());
    window.show();
    auto* grid = item->findChild<QQuickItem*>("paneContactSheet-0");
    auto* strip = item->findChild<QQuickItem*>("paneSubfolderStrip-0");
    if (!grid || !strip || !QTest::qWaitFor([&] {
            return strip->isVisible() && grid->width() > 500 && grid->property("count").toInt() == 2;
        })) return failed(__LINE__);
    pane->clearSelection();
    const auto start = grid->mapToScene(QPointF(2, 5)).toPoint();
    const auto end = start + QPoint(grid->property("cellWidth").toInt() + 60, 80);
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(&window, end, 20);
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, end);
    if (pane->selectionCount() != 2 || !pane->selectedPaths().contains(source) || !pane->selectedPaths().contains(other)) {
        qCritical() << "Pointer marquee failed" << pane->selectedPaths();
        return failed(__LINE__);
    }
    QSignalSpy opened(pane, &BrowseController::fullScreenRequested);
    const auto thumbnail = grid->mapToScene(QPointF(36, 32)).toPoint();
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, thumbnail);
    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, thumbnail);
    if (opened.isEmpty()) {
        qCritical("Double-click did not reach the thumbnail");
        return failed(__LINE__);
    }
    QQmlComponent dialog(&engine, QUrl(QStringLiteral("qrc:/MvpViewQml/Mvp/OrganizeDialog.qml")));
    std::unique_ptr<QObject> organizer(dialog.createWithInitialProperties({
        {"workspace", QVariant::fromValue(&workspace)}, {"parent", QVariant::fromValue(item)}
    }));
    if (!organizer || !QMetaObject::invokeMethod(organizer.get(), "begin",
        Q_ARG(QVariant, QVariant::fromValue(pane)), Q_ARG(QVariant, QVariant::fromValue(QStringList{source})),
        Q_ARG(QVariant, true), Q_ARG(QVariant, false)) || !organizer->property("visible").toBool() ||
        organizer->property("directory").toString() != root.path()) {
        qCritical() << "Organize dialog failed" << dialog.errors();
        return failed(__LINE__);
    }
    window.hide();
    organizer.reset();
    browser.reset();
    QQmlComponent pageComponent(&engine, QUrl("qrc:/MvpViewQml/Pages/BrowsePage.qml"));
    std::unique_ptr<QObject> page(pageComponent.createWithInitialProperties({
        {"controller", QVariant::fromValue(pane)}, {"workspaceController", QVariant::fromValue(&workspace)}
    }));
    auto* pageItem = qobject_cast<QQuickItem*>(page.get());
    if (!pageItem) {
        qCritical() << pageComponent.errors();
        return failed(__LINE__);
    }
    pageItem->setParentItem(window.contentItem());
    pageItem->setSize(window.size());
    window.show();
    pane->selectPath(source);
    if (!QTest::qWaitFor([&] {
            QVariant result;
            QMetaObject::invokeMethod(pageItem, "renameLabel", Q_RETURN_ARG(QVariant, result),
                Q_ARG(QVariant, QVariant::fromValue(pageItem)), Q_ARG(QVariant, source));
            return result.value<QObject*>() != nullptr;
        }, 2000)) {
        qCritical() << "Missing inline rename label" << pane->selectedPaths() << pane->thumbnails()->rowCount() << pane->displayMode() << workspace.activePaneIndex();
        return failed(__LINE__);
    }
    pane->renameSelected();
    if (!QTest::qWaitFor([&] { return window.activeFocusItem() &&
        window.activeFocusItem()->objectName() == "inlineRenameField"; }, 1500)) {
        qCritical("Inline field did not receive focus");
        return failed(__LINE__);
    }
    if (window.activeFocusItem()->property("selectedText").toString() != "a #1") return failed(__LINE__);
    window.activeFocusItem()->setProperty("text", "changed.png");
    QTest::keyClick(&window, Qt::Key_Return);
    if (!QTest::qWaitFor([&] { return root.exists("changed.png"); }) || !undo()) return failed(__LINE__);
    pane->selectPath(source);
    pane->selectPath(other, false, true);
    pane->renameSelected();
    auto* batch = pageItem->findChild<QObject*>("batchRenameDialog");
    if (!batch || !batch->property("visible").toBool()) {
        qCritical("Missing batch rename dialog");
        return failed(__LINE__);
    }
    auto* prefix = batch->findChild<QObject*>("batchPrefix");
    if (!prefix) return failed(__LINE__);
    prefix->setProperty("text", "trip_");
    if (!QTest::qWaitFor([&] { return batch->property("preview").toMap().value("changed").toInt() == 2; }, 1500)) {
        qCritical("No live batch rename preview");
        return failed(__LINE__);
    }
    QTest::keyClick(&window, Qt::Key_Return);
    if (!QTest::qWaitFor([&] { return root.exists("trip_a #1.png") && !batch->property("visible").toBool(); }) ||
        !undo()) return failed(__LINE__);

    pane->selectPath(source);
    pane->copySelected();
    pane->pasteItemsInto(target);
    if (!QTest::qWaitFor([&] {
            return pane->transferState().contains("conflict") && pageItem->property("hasBlockingModal").toBool();
        })) return failed(__LINE__);
    QTest::keyClick(&window, Qt::Key_Escape);
    if (!idle() || pageItem->property("hasBlockingModal").toBool() ||
        QImage(destination).pixelColor(0, 0) != Qt::red) return failed(__LINE__);

    window.hide();
    const auto paneFolder = root.filePath("Pane folder");
    if (!pane->createFolderIn(root.path(), "Pane folder").isEmpty()) return failed(__LINE__);
    workspace.openDirectoryInNewPane(paneFolder);
    if (!QTest::qWaitFor([&] { return workspace.activeBrowsePane()->currentDirectory() == paneFolder; }))
        return failed(__LINE__);
    auto* secondary = workspace.activeBrowsePane();
    if (secondary == pane || !undo() ||
        !QTest::qWaitFor([&] { return secondary->currentDirectory() == root.path(); })) return failed(__LINE__);
    if (!redo()) return failed(__LINE__);
    secondary->navigateToDirectory(paneFolder);
    if (!QTest::qWaitFor([&] { return secondary->currentDirectory() == paneFolder; })) return failed(__LINE__);
    workspace.activatePane(0);
    pane->selectPath(paneFolder);
    if (!pane->moveSelectedToTrashConfirmed().isEmpty() ||
        !QTest::qWaitFor([&] { return secondary->currentDirectory() == root.path(); }) || !undo())
        return failed(__LINE__);
    secondary->navigateToDirectory(paneFolder);
    if (!QTest::qWaitFor([&] { return secondary->currentDirectory() == paneFolder; }) || !redo() ||
        !QTest::qWaitFor([&] { return secondary->currentDirectory() == root.path(); }) || !undo())
        return failed(__LINE__);

    // Regression P0-11: ThumbnailModel must keep categories_, pathToRow_, and directoryRows_
    // coherent BEFORE endRemoveRows() fires rowsRemoved.
    {
        ThumbnailModel model(workspace.loader());
        const auto makeRec = [&](const QString& name, bool isDir) {
            ImageFileRecord rec;
            rec.path = root.filePath(name);
            rec.fileName = name;
            rec.isDirectory = isDir;
            rec.fileType = isDir ? QString{} : QFileInfo(name).suffix().toLower();
            return rec;
        };
        const QVector<ImageFileRecord> initial{
            makeRec(QStringLiteral("alpha.raw"), false),
            makeRec(QStringLiteral("beta.png"), false),
            makeRec(QStringLiteral("gamma.yuv"), false),
            makeRec(QStringLiteral("delta.png"), false),
            makeRec(QStringLiteral("epsilon.png"), false),
            makeRec(QStringLiteral("sub_last"), true),
        };
        model.setFiles(initial);
        bool rowsRemovedChecked = false;
        bool invariantsOk = true;
        QObject::connect(&model, &QAbstractItemModel::rowsRemoved, &model, [&] {
            rowsRemovedChecked = true;
            if (model.rowCount() != 5) { invariantsOk = false; return; }
            if (model.rowForPath(initial[1].path) != 0 ||
                model.categoryAt(0) != ThumbnailModel::FormatCategory::Standard ||
                model.directoryRows() != QVector<int>{4}) {
                invariantsOk = false;
            }
        });
        QVector<ImageFileRecord> after = initial;
        after.remove(0);
        model.updateFiles(after);
        if (!rowsRemovedChecked || !invariantsOk) {
            qCritical("ThumbnailModel::updateFiles violated invariants during rowsRemoved");
            return failed(__LINE__);
        }
    }

    // Regression P0-13: ImageTransformer::rotate must NOT delete the original backup if
    // sidecar persistence fails after the transformed RAW file was already committed.
    {
        const QString rawPath = root.filePath(QStringLiteral("p0_13_test.raw"));
        const QByteArray originalBytes(16 * 16 * 2, '\x2A');
        {
            QFile rawFile(rawPath);
            if (!rawFile.open(QIODevice::WriteOnly) || rawFile.write(originalBytes) != originalBytes.size())
                return failed(__LINE__);
        }
        // Create a directory at the sidecar path so RawPresetStore::saveSidecar() fails after commit.
        const QString blockedSidecar = RawPresetStore::sidecarPath(rawPath);
        if (!QDir().mkpath(blockedSidecar)) return failed(__LINE__);
        RawImageParameters params;
        params.format = RawPixelFormat::Raw16;
        params.size = QSize(16, 16);
        params.validBitsOverride = 12;
        const QString rotateError = ImageTransformer::rotate(rawPath, QuarterTurn::Clockwise, params);
        if (rotateError.isEmpty() || !ImageTransformer::canRestore(rawPath)) {
            qCritical() << "ImageTransformer dropped RAW backup after sidecar failure:" << rotateError
                        << "canRestore=" << ImageTransformer::canRestore(rawPath);
            return failed(__LINE__);
        }
        QDir(blockedSidecar).removeRecursively();
        const QString restoreError = ImageTransformer::restore(rawPath);
        QFile restoredFile(rawPath);
        if (!restoreError.isEmpty() || !restoredFile.open(QIODevice::ReadOnly) ||
            restoredFile.readAll() != originalBytes) {
            qCritical() << "Restoring preserved RAW backup failed:" << restoreError;
            return failed(__LINE__);
        }
    }

    // Regression Phase 3 PERF-07: fastNaturalCompare leading-zero tie-breaking matches QCollator.
    {
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        const std::pair<QString, QString> pairs[]{
            {QStringLiteral("01a.png"), QStringLiteral("1b.png")},
            {QStringLiteral("01_2.png"), QStringLiteral("1_1.png")},
            {QStringLiteral("001.png"), QStringLiteral("01.png")},
            {QStringLiteral("img10.png"), QStringLiteral("img2.png")},
        };
        for (const auto& [a, b] : pairs) {
            const int expected = collator.compare(a, b);
            const int actual = DirectoryScanner::fastNaturalCompare(a, b, collator);
            const int signExp = (expected > 0) - (expected < 0);
            const int signAct = (actual > 0) - (actual < 0);
            if (signExp != signAct) {
                qCritical() << "fastNaturalCompare mismatch for" << a << b
                            << "expected=" << expected << "actual=" << actual;
                return failed(__LINE__);
            }
        }
    }

    // Regression Phase 3 IO-03: ResultBufferBudget removes stack waiter if priority callback throws.
    {
        auto budget = std::make_shared<ResultBufferBudget>(1024);
        bool caught = false;
        try {
            (void)budget->reserve(64, [] { return false; },
                                  []() -> int { throw std::runtime_error("boom"); });
        } catch (const std::runtime_error&) {
            caught = true;
        }
        auto next = budget->reserve(64, [] { return false; }, [] { return 1; });
        if (!caught || !next) {
            qCritical("ResultBufferBudget failed exception-safety regression");
            return failed(__LINE__);
        }
    }

    // Regression Phase 3 IO-05: RawPresetStore preserves channelBlackOffsets in sidecar round-trip.
    {
        const QString cboRaw = root.filePath(QStringLiteral("cbo_test.raw"));
        QFile f(cboRaw);
        if (!f.open(QIODevice::WriteOnly) || f.write(QByteArray(16 * 16 * 2, '\0')) != 512)
            return failed(__LINE__);
        RawImageParameters params;
        params.format = RawPixelFormat::Raw16;
        params.size = QSize(16, 16);
        params.blackLevel = 64;
        params.channelBlackOffsets = {1, 2, 3, 4};
        if (!RawPresetStore::saveSidecar(cboRaw, params)) return failed(__LINE__);
        const auto loaded = RawPresetStore::loadForFile(cboRaw);
        if (!loaded || loaded->channelBlackOffsets != params.channelBlackOffsets) {
            qCritical("RawPresetStore dropped channelBlackOffsets on sidecar round-trip");
            return failed(__LINE__);
        }
    }

    // Regression Phase 3 PERF-06: fractional QSizeF fitScale and zoomAt above kMaximumZoom.
    {
        const double scale = ViewTransform::fitScale(QSize(100, 100), QSizeF(100.5, 200.0));
        if (std::abs(scale - 1.005) > 1e-6) {
            qCritical() << "ViewTransform::fitScale lost fractional precision:" << scale;
            return failed(__LINE__);
        }
        ViewState highFit;
        highFit.fitMode = FitMode::Fit;
        highFit.pixelsPerImagePixel = 100.0;
        const ViewState zoomed = ViewTransform::zoomAt(highFit, 95.0, {50, 50}, {100, 100}, {1, 1});
        if (std::abs(zoomed.pixelsPerImagePixel - 95.0) > 1e-6) {
            qCritical() << "ViewTransform::zoomAt snapped high fitScale down:" << zoomed.pixelsPerImagePixel;
            return failed(__LINE__);
        }
    }
    return 0;
}

} // namespace mvpview
