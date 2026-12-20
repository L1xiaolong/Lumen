#include "qml/standalone_viewer_test.h"

#include "qml/app_settings.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"
#include "qml/launch_intent.h"
#include "qml/qml_image_canvas.h"
#include "qml/standalone_viewer.h"

#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>

namespace mvpview {
namespace {

int fail(const char* message) {
    qCritical("Standalone viewer test: %s", message);
    return 1;
}

void sendFileOpen(const QString& path) {
    QFileOpenEvent event(QUrl::fromLocalFile(path));
    QCoreApplication::sendEvent(QCoreApplication::instance(), &event);
}

QQuickWindow* workspaceWindow() {
    for (auto* window : QGuiApplication::allWindows()) {
        if (window->objectName() == QStringLiteral("qmlMainWindow"))
            return qobject_cast<QQuickWindow*>(window);
    }
    return nullptr;
}

} // namespace

QStringList createStandaloneViewerFixtures(const QString& directory) {
    const QString images = QDir(directory).filePath(QStringLiteral("images"));
    if (!QDir().mkpath(images)) return {};
    const QDir fixtureDirectory(QFileInfo(images).canonicalFilePath());
    QStringList paths;
    for (const int n : {1, 2, 10}) {
        QImage image(320, 200, QImage::Format_RGB32);
        image.fill(QColor::fromHsv(n * 30, 180, 220));
        const QString path = fixtureDirectory.absoluteFilePath(QStringLiteral("图片 %1.png").arg(n));
        if (!image.save(path)) return {};
        paths.append(path);
    }
    return paths;
}

int testStandaloneViewer(StandaloneViewer& viewer, const QStringList& fixtures, const QString& mode) {
    if (fixtures.size() != 3) return fail("could not create fixtures");
    const QString initial = fixtures.at(1);
    const auto single = launchIntent({QUrl::fromLocalFile(initial).toString(QUrl::FullyEncoded)});
    const auto folder = launchIntent({QFileInfo(initial).absolutePath()});
    const auto compare = launchIntent({QStringLiteral("--compare"), fixtures.last(), initial});
    const QString nonImage = QDir(QFileInfo(initial).absolutePath()).filePath(QStringLiteral("notes.txt"));
    {
        QFile file(nonImage);
        if (!file.open(QIODevice::WriteOnly)) return fail("could not create non-image fixture");
        file.write("hello");
    }
    if (single.mode != LaunchMode::Viewer || single.paths != QStringList{initial} ||
        folder.mode != LaunchMode::Workspace || !folder.valid ||
        compare.mode != LaunchMode::Compare || compare.paths != QStringList{fixtures.last(), initial} ||
        launchIntent({QStringLiteral("--compare"), initial}).valid ||
        launchIntent({QStringLiteral("--compare"), initial, initial}).valid ||
        launchIntent({QStringLiteral("--workspace"), nonImage + QStringLiteral(".missing")}).valid ||
        launchIntent({nonImage}).valid ||
        !launchIntent({QStringLiteral("--viewer"), nonImage}).valid ||
        !launchIntent({nonImage}, true).valid) return fail("launch routing");
#ifdef Q_OS_MACOS
    const QString nfdInitial = initial.normalized(QString::NormalizationForm_D);
    if (launchIntent({initial, nfdInitial}).paths.size() != 1)
        return fail("macOS NFD/NFC deduplication failed");
#elif defined(Q_OS_WIN)
    if (launchIntent({initial, initial.toUpper()}).paths.size() != 1)
        return fail("Windows case-insensitive deduplication failed");
#endif

    const bool hot = mode == QStringLiteral("hot-open");
    auto* workspace = workspaceWindow();
    if (hot) {
        if (!workspace || !QTest::qWaitFor([&] { return workspace->property("browseReadyForRestore").toBool(); }, 4000))
            return fail("workspace did not open for the hot-launch test");
        const auto contentIsSettled = [&] {
            // lastDirectory is written before the asynchronous scan discovers images.
            const QSettings settings;
            const auto directory = QFileInfo(initial).absolutePath();
            return settings.value(QStringLiteral("browser/lastDirectory")).toString() == directory &&
                   settings.value(QStringLiteral("browser/recentFolders")).toStringList().value(0) == directory;
        };
        if (!QTest::qWaitFor(contentIsSettled, 3000)) return fail("workspace directory did not restore");
    } else if (workspace) {
        return fail("workspace was constructed during a cold viewer launch");
    }
    const auto lastDirectory = QSettings().value(QStringLiteral("browser/lastDirectory"));
    const auto projects = QSettings().value(QStringLiteral("browser/projects"));
    const auto recent = QSettings().value(QStringLiteral("browser/recentFolders"));

    const bool multiple = mode == QStringLiteral("file-open") || hot;
    if (multiple) {
        sendFileOpen(initial);
        if (!viewer.isActive() || viewer.currentPath() != initial)
            return fail("the first system open waited for the rest of the selection");
        sendFileOpen(fixtures.first());
    }
    if (!QTest::qWaitFor([&] { return viewer.window() && viewer.window()->isExposed(); }, 5000))
        return fail("viewer window was not exposed");
    if (!QTest::qWaitFor([&] { return viewer.window()->geometry().contains(viewer.window()->screen()->geometry()); }, 2500))
        return fail("viewer did not cover its screen");
    auto* controller = qobject_cast<FullScreenController*>(
        viewer.window()->property("viewerController").value<QObject*>());
    if (!controller) return fail("viewer controller is missing");
    const auto expected = multiple ? QStringList{initial, fixtures.first()} : fixtures;
    if (!QTest::qWaitFor([&] {
            return controller->paths() == expected && !controller->loading() && viewer.hasDrawnImage() &&
                   controller->imageSize() == QSize(320, 200);
        }, 5000)) {
        qCritical() << "Expected" << expected << "but found" << controller->paths()
                    << controller->imageSize() << controller->errorText();
        return fail("first image or navigation queue was not loaded");
    }
    if (controller->currentPath() != initial || (!hot && workspaceWindow()))
        return fail("initial image changed or workspace was created");
    if (!multiple) {
        auto* canvas = qobject_cast<QmlImageCanvas*>(
            viewer.window()->property("imageCanvas").value<QObject*>());
        if (!canvas || !canvas->frameAt(0)) return fail("image canvas has no first frame");
        controller->actualPixels();
        const auto frame = canvas->frameAt(0);
        const auto view = canvas->effectiveViewState(0);
        controller->replacePathsKeepingCurrent({fixtures.last(), initial, fixtures.first()});
        if (controller->currentPath() != initial || canvas->frameAt(0) != frame ||
            canvas->effectiveViewState(0) != view || controller->loading())
            return fail("replacing the sibling list disturbed the current image or zoom");
#ifdef Q_OS_MACOS
        const QString nfdInitial = initial.normalized(QString::NormalizationForm_D);
        controller->replacePathsKeepingCurrent({fixtures.first(), nfdInitial, fixtures.last()});
        if (controller->paths().size() != 3 || controller->currentIndex() != 1)
            return fail("macOS NFD/NFC sibling replacement duplicated the current image");
#elif defined(Q_OS_WIN)
        controller->replacePathsKeepingCurrent({fixtures.first(), initial.toUpper(), fixtures.last()});
        if (controller->paths().size() != 3 || controller->currentIndex() != 1)
            return fail("Windows case-insensitive sibling replacement duplicated the current image");
#endif
        controller->replacePathsKeepingCurrent({fixtures.first(), fixtures.last()});
        if (controller->paths().size() != 3 || controller->currentPath() != initial)
            return fail("filtered-out current image was not retained");
        controller->replacePathsKeepingCurrent(fixtures);
#ifdef Q_OS_WIN
        const QString external = QFileInfo(initial).dir().filePath(QStringLiteral("图片 11.png"));
        if (!QFile::rename(initial, external)) return fail("external rename failed");
        const bool followed = QTest::qWaitFor([&] {
            return controller->currentPath() == external && controller->currentIndex() == 2 &&
                   !controller->paths().contains(initial);
        }, 3000);
        if (!QFile::rename(external, initial) || !followed || !QTest::qWaitFor([&] {
                return controller->currentPath() == initial && controller->paths() == fixtures;
            }, 3000)) return fail("directory refresh did not follow an external rename");
#endif
        const QString dotted = QFileInfo(initial).dir().filePath(QStringLiteral(".explicit.png"));
        if (!QFile::copy(initial, dotted)) return fail("could not make dot-prefixed fixture");
        viewer.openFiles({QUrl::fromLocalFile(dotted)});
        const bool loaded = QTest::qWaitFor([&] {
            return controller->currentPath() == dotted && !controller->loading() &&
                   controller->errorText().isEmpty() && controller->imageSize() == QSize(320, 200);
        }, 3000);
        viewer.openFiles({QUrl::fromLocalFile(initial)});
        if (!QFile::remove(dotted) || !loaded || !QTest::qWaitFor([&] {
                return controller->currentPath() == initial && controller->paths() == fixtures;
            }, 3000)) return fail("explicit dot-prefixed image or sibling restoration failed");
        const QString renamed = QDir(QFileInfo(initial).absolutePath()).filePath(QStringLiteral("图片 2_renamed.png"));
        if (!controller->renameCurrentTo(QFileInfo(renamed).fileName()).isEmpty() ||
            controller->currentPath() != renamed || !viewer.canUndoOperation())
            return fail("rename or standalone undo availability failed");
        viewer.undoOperation();
        if (!QTest::qWaitFor([&] { return controller->currentPath() == initial && QFileInfo::exists(initial); }, 4000))
            return fail("standalone undo did not restore renamed image");
    }
    controller->showNext();
    if (controller->currentPath() != (multiple ? fixtures.first() : fixtures.last()))
        return fail("next image was incorrect");
    if (QSettings().value(QStringLiteral("browser/lastDirectory")) != lastDirectory ||
        QSettings().value(QStringLiteral("browser/projects")) != projects ||
        QSettings().value(QStringLiteral("browser/recentFolders")) != recent)
        return fail("viewer changed workspace settings");

    if (hot) {
        QTest::keyClick(viewer.window(), Qt::Key_Escape);
        if (!QTest::qWaitFor([&] { return !viewer.window()->isVisible() && workspace->isVisible(); }, 2500))
            return fail("Escape did not close only the viewer");
    } else {
        viewer.openInWorkspace();
        if (!QTest::qWaitFor([&] { return workspaceWindow() && !viewer.window()->isVisible(); }, 4000))
            return fail("handoff did not open the workspace and close the viewer");
        auto* context = QQmlEngine::contextForObject(workspaceWindow());
        auto* browser = context ? qobject_cast<BrowseWorkspaceController*>(
            context->contextProperty(QStringLiteral("browseController")).value<QObject*>()) : nullptr;
        const QString selected = multiple ? fixtures.first() : fixtures.last();
        if (!browser || !QTest::qWaitFor([&] {
                const auto* pane = browser->activeBrowsePane();
                return pane && pane->selectedImagePaths() == QStringList{selected};
            }, 4000)) return fail("handoff did not select the current image");
    }
    qInfo("Standalone viewer test passed (%s).", qPrintable(mode));
    return 0;
}

int testStandaloneViewerStandby(StandaloneViewer& viewer, ImageLoader& loader, AppSettings& settings,
                                const QStringList& fixtures) {
    settings.setKeepViewerRunning(true);
    QSettings persisted;
    persisted.sync();
    const QSettings saved(persisted.fileName(), persisted.format());
    if (!saved.value(QStringLiteral("viewer/keepRunning")).toBool())
        return fail("standby setting did not persist");
    auto* window = viewer.window();
    if (!window || !QTest::qWaitFor([&] { return viewer.hasDrawnImage() && window->isExposed(); }, 5000))
        return fail("the initial viewer was not shown");

    QTest::keyClick(window, Qt::Key_Escape);
    if (!QTest::qWaitFor([&] {
            return loader.viewerStandby() && !viewer.isActive() && !viewer.window() &&
                   viewer.currentPath().isEmpty();
        }, 3000) || workspaceWindow() || loader.cachedBytes() > 32LL * 1024 * 1024)
        return fail("closing the last viewer did not enter bounded standby");

    QSignalSpy reopened(&viewer, &StandaloneViewer::sessionImageDrawn);
    sendFileOpen(fixtures.last());
    if (!QTest::qWaitFor([&] {
            return !loader.viewerStandby() && viewer.isActive() && viewer.window() &&
                   viewer.window()->isExposed() && !reopened.isEmpty();
        }, 5000) || viewer.currentPath() != fixtures.last() || workspaceWindow())
        return fail("a second system open did not reopen the viewer in process");
    if (!QTest::qWaitFor([&] {
            return viewer.window() && viewer.window()->screen() &&
                   viewer.window()->geometry().contains(viewer.window()->screen()->geometry());
        }, 2500))
        return fail("reopened standby viewer did not cover its screen");

    settings.setKeepViewerRunning(false);
    return QSettings().value(QStringLiteral("viewer/keepRunning")).toBool()
        ? fail("disabling standby did not persist") : 0;
}

} // namespace mvpview
