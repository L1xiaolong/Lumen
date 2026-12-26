#include "qml/standalone_viewer_test.h"

#include "qml/app_runtime.h"
#include "qml/app_settings.h"
#include "qml/browse_controller.h"
#include "qml/browse_workspace_controller.h"
#include "qml/launch_intent.h"
#include "qml/preferences_store.h"
#include "render/qml_image_canvas.h"
#include "qml/standalone_viewer.h"

#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QtTest/qtestwheel.h>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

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

int testWindowedZoomRange(QQuickWindow* window, const QSize& imageSize) {
    auto* canvas = qobject_cast<QmlImageCanvas*>(window->property("imageCanvas").value<QObject*>());
    if (!canvas || canvas->logicalImageSize(0) != imageSize)
        return fail("unexpected image for the windowed zoom test");
    const double fit = ViewTransform::fitScale(imageSize, canvas->size().toSize());
    const auto atFit = [&] {
        const auto view = canvas->effectiveViewState(0);
        return view.fitMode == FitMode::Fit && view.normalizedCenter == QPointF(0.5, 0.5) &&
               qFuzzyCompare(view.pixelsPerImagePixel, fit);
    };
    if (!atFit()) return fail("windowed image did not fit the current window");
    canvas->zoomBy(2.0);
    canvas->zoomBy(0.75);
    if (!qFuzzyCompare(canvas->effectiveViewState(0).pixelsPerImagePixel, fit * 1.5))
        return fail("windowed image could not zoom partway back to fit");
    canvas->zoomBy(0.5);
    if (!atFit()) return fail("windowed zoom did not stop at the current fit scale");
    auto* toggle = window->findChild<QQuickItem*>(QStringLiteral("viewerZoomToggleButton"));
    if (!toggle || toggle->isEnabled() != (fit <= 1.0))
        return fail("1:1 availability did not match the windowed zoom limit");
    canvas->actualPixelsAll();
    if (fit >= 1.0 ? !atFit() : canvas->effectiveViewState(0).pixelsPerImagePixel != 1.0)
        return fail("1:1 did not respect the windowed zoom limit");
    canvas->fitAll();
    return 0;
}

#ifdef Q_OS_WIN
int testWindowsViewerChrome(StandaloneViewer& viewer) {
    auto* window = viewer.window();
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
        return fail("could not determine the viewer monitor");

    // Qt's logical geometry can cover the monitor even when the native client is inset.
    const auto clientRect = [&] {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&rect), 2);
        return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    };
    const auto screenRect = [](const RECT& r) {
        return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    };
    const QRect original = clientRect();
    // The corner preference is available on Windows 11 and newer.
    const auto hasCorners = [hwnd](DWM_WINDOW_CORNER_PREFERENCE expected) {
        DWM_WINDOW_CORNER_PREFERENCE actual = DWMWCP_DEFAULT;
        const auto hr = DwmGetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &actual, sizeof(actual));
        return hr == E_INVALIDARG || (SUCCEEDED(hr) && actual == expected);
    };
    if (!hasCorners(DWMWCP_ROUND)) return fail("windowed viewer did not request rounded corners");
    const auto maximized = [&] {
        return !viewer.fullScreen() && IsZoomed(hwnd) && window->visibility() == QWindow::Maximized &&
               clientRect() == screenRect(monitor.rcWork) && hasCorners(DWMWCP_DONOTROUND);
    };
    const auto clickCaption = [&](int fromRight, int expectedHit) {
        const QRect client = clientRect();
        const qreal scale = window->devicePixelRatio();
        const QPoint point(client.width() - qRound(fromRight * scale), qRound(20 * scale));
        const QPoint screen = client.topLeft() + point;
        const LPARAM pos = MAKELPARAM(screen.x(), screen.y());
        if (SendMessageW(hwnd, WM_NCHITTEST, 0, pos) != expectedHit) return false;
        SendMessageW(hwnd, WM_NCMOUSEMOVE, expectedHit, pos);
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, expectedHit, pos);
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(point.x(), point.y()));
        return true;
    };

    const auto isNormalFitView = [](QmlImageCanvas* canvas) {
        if (!canvas) return false;
        const auto view = canvas->effectiveViewState(0);
        return view.fitMode == FitMode::Fit &&
               std::abs(view.normalizedCenter.x() - 0.5) < 1e-6 &&
               std::abs(view.normalizedCenter.y() - 0.5) < 1e-6;
    };
    const auto zoomAndPanCanvas = [](QQuickWindow* targetWindow, QmlImageCanvas* canvas) {
        if (!targetWindow || !canvas) return false;
        canvas->zoomBy(8.0, 0);
        const QPoint start = canvas->mapToScene(canvas->boundingRect().center()).toPoint();
        const QPoint end = start + QPoint(qRound(canvas->width() * 0.1), qRound(canvas->height() * 0.1));
        QTest::mousePress(targetWindow, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(targetWindow, end);
        QTest::mouseRelease(targetWindow, Qt::LeftButton, Qt::NoModifier, end);
        const auto view = canvas->effectiveViewState(0);
        return view.fitMode == FitMode::Manual &&
               (view.normalizedCenter - QPointF(0.5, 0.5)).manhattanLength() > 0.01;
    };

    if (!clickCaption(69, HTMAXBUTTON) || !QTest::qWaitFor(maximized, 3000))
        return fail("maximize did not fill the native work area");
    auto* canvas = qobject_cast<QmlImageCanvas*>(window->property("imageCanvas").value<QObject*>());
    if (!canvas) return fail("maximized viewer lost the canvas");
    canvas->fitAll();
    canvas->zoomBy(0.8);
    if (canvas->effectiveViewState(0).fitMode != FitMode::Fit)
        return fail("maximized viewer allowed zoom below fit");
    if (!zoomAndPanCanvas(window, canvas))
        return fail("could not zoom and pan canvas before maximized full-screen");
    auto* full = window->findChild<QQuickItem*>(QStringLiteral("viewerFullScreenButton"));
    if (!full || !QTest::qWaitFor([&] { return full->isVisible() && full->isEnabled(); }, 1500))
        return fail("full-screen button was unavailable after maximizing");
    const QPoint center = full->mapToScene(full->boundingRect().center()).toPoint();
    const QPoint screen = clientRect().topLeft() + center * window->devicePixelRatio();
    if (SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(screen.x(), screen.y())) != HTCLIENT)
        return fail("full-screen button was claimed by the native caption");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center);
    if (!QTest::qWaitFor([&] {
            return viewer.fullScreen() && window->visibility() == QWindow::FullScreen &&
                   !IsZoomed(hwnd) && clientRect().contains(screenRect(monitor.rcMonitor)) &&
                   hasCorners(DWMWCP_DONOTROUND);
        }, 3000))
        return fail("full-screen from maximized did not cover the native monitor");
    if (!isNormalFitView(canvas))
        return fail("entering full-screen from maximized did not reset zoom and pan");
    if (!zoomAndPanCanvas(window, canvas))
        return fail("could not zoom and pan canvas in Windows full-screen");
    QTest::keyClick(window, Qt::Key_Escape);
    if (!QTest::qWaitFor(maximized, 3000))
        return fail("Escape did not return to the native maximized state");
    if (!isNormalFitView(canvas))
        return fail("exiting full-screen to maximized did not reset zoom and pan");
    if (!clickCaption(115, HTMINBUTTON) || !QTest::qWaitFor([&] { return IsIconic(hwnd); }, 3000))
        return fail("minimize did not minimize the maximized viewer");
    SendMessageW(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
    if (!QTest::qWaitFor(maximized, 3000))
        return fail("restore from minimized lost the maximized state");
    if (!clickCaption(69, HTMAXBUTTON) || !QTest::qWaitFor([&] {
            return !viewer.fullScreen() && window->visibility() == QWindow::Windowed &&
                   !IsZoomed(hwnd) && clientRect() == original && hasCorners(DWMWCP_ROUND);
        }, 3000))
        return fail("restore lost the original window placement");
    return 0;
}
#endif

} // namespace

QStringList createStandaloneViewerFixtures(const QString& directory) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    PreferencesStore::remove(PreferencesStore::Keys::kViewerWindowGeometry);
#endif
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
    if (!QTest::qWaitFor([&] {
            auto* w = viewer.window();
            return w && !viewer.fullScreen() && w->visibility() == QWindow::Windowed &&
                   w->width() >= 540 && w->height() >= 420;
        }, 2500))
        return fail("viewer did not open in windowed mode with a valid size");
    auto* topOverlay = viewer.window()->findChild<QQuickItem*>(QStringLiteral("standaloneViewerTopOverlay"));
    auto* bottomPill = viewer.window()->findChild<QQuickItem*>(QStringLiteral("standaloneViewerBottomPill"));
    if (!topOverlay || !bottomPill)
        return fail("standalone viewer floating chrome items are missing");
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
        const auto initialView = canvas->effectiveViewState(0);
        if (initialView.fitMode != FitMode::Fit || initialView.pixelsPerImagePixel != 1.0)
            return fail("small image did not start at its original size");
        const QPointF anchor = canvas->mapToScene(canvas->boundingRect().center() + QPointF(70, 40));
        QTest::wheelEvent(viewer.window(), anchor, {0, -120});
        if (canvas->effectiveViewState(0) != initialView)
            return fail("wheel shrank the windowed image below its initial size");
        QTest::wheelEvent(viewer.window(), anchor, {0, 120});
        if (canvas->effectiveViewState(0).pixelsPerImagePixel <= 1.0)
            return fail("windowed wheel zoom in did not work");
        QTest::wheelEvent(viewer.window(), anchor, {0, -240});
        if (canvas->effectiveViewState(0) != initialView)
            return fail("wheel overshoot did not restore the centered initial view");
        if (!QTest::qWaitFor([&] { return viewer.window()->property("controlsItem").value<QObject*>(); }))
            return fail("standalone viewer controls did not load");
        QTest::keyClick(viewer.window(), Qt::Key_Equal);
        if (canvas->effectiveViewState(0).pixelsPerImagePixel <= 1.0)
            return fail("windowed keyboard zoom in did not work");
        QTest::keyClick(viewer.window(), Qt::Key_Minus);
        if (canvas->effectiveViewState(0) != initialView)
            return fail("returning to the initial scale did not restore fit mode");
        QTest::keyClick(viewer.window(), Qt::Key_Minus);
        if (canvas->effectiveViewState(0) != initialView)
            return fail("keyboard zoom did not stop at the initial view");
        controller->actualPixels();
        if (canvas->effectiveViewState(0) != initialView)
            return fail("1:1 left fit mode for a small image at its original size");
        canvas->zoomBy(1.25);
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
        if (!QTest::qWaitFor([&] {
                return controller->currentPath() == initial && QFileInfo::exists(initial) &&
                       !controller->loading() && controller->imageSize() == QSize(320, 200);
            }, 4000))
            return fail("standalone undo did not restore renamed image");

        // Verify windowed <-> full-screen transitions and Escape exiting full-screen back to windowed.
        const auto isNormalFitView = [&] {
            const auto currentView = canvas->effectiveViewState(0);
            return currentView.fitMode == FitMode::Fit &&
                   std::abs(currentView.normalizedCenter.x() - 0.5) < 1e-6 &&
                   std::abs(currentView.normalizedCenter.y() - 0.5) < 1e-6;
        };
        const auto zoomAndPanCanvas = [&] {
            canvas->zoomBy(8.0, 0);
            const QPoint start = canvas->mapToScene(canvas->boundingRect().center()).toPoint();
            const QPoint end = start + QPoint(qRound(canvas->width() * 0.1), qRound(canvas->height() * 0.1));
            QTest::mousePress(viewer.window(), Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(viewer.window(), end);
            QTest::mouseRelease(viewer.window(), Qt::LeftButton, Qt::NoModifier, end);
            const auto currentView = canvas->effectiveViewState(0);
            return currentView.fitMode == FitMode::Manual &&
                   (currentView.normalizedCenter - QPointF(0.5, 0.5)).manhattanLength() > 0.01;
        };
        const QRect windowedBeforeFullScreen = viewer.window()->geometry();
        if (viewer.window()->title() != QFileInfo(initial).fileName())
            return fail("viewer window title was not minimal filename");
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
            const auto flags = viewer.window()->flags();
            if (!flags.testFlag(Qt::ExpandedClientAreaHint) || !flags.testFlag(Qt::NoTitleBarBackgroundHint))
                return fail("macOS viewer window is missing immersive titlebar window hints");
            if (!viewer.hasImmersiveTitlebar())
                return fail("macOS viewer window did not apply immersive titlebar configuration");
            if (!viewer.window()->frameMargins().isNull())
                return fail("macOS full-bleed viewer window has non-zero frame margins");
            if (!viewer.window()->contentItem() ||
                std::abs(viewer.window()->contentItem()->y()) > 0.5 ||
                std::abs(viewer.window()->contentItem()->height() - viewer.window()->height()) > 0.5)
                return fail("macOS viewer content item does not span the full window height");
        }
#endif
        if (!zoomAndPanCanvas())
            return fail("could not zoom and pan canvas before entering full-screen");
        viewer.toggleFullScreen();
        if (!QTest::qWaitFor([&] {
                auto* w = viewer.window();
                const bool coversScreen = w && w->screen() && w->geometry().contains(w->screen()->geometry());
                return viewer.fullScreen() && coversScreen && !topOverlay->isVisible() && !bottomPill->isVisible();
            }, 5000))
            return fail("standalone viewer did not enter full-screen mode");
        if (!isNormalFitView())
            return fail("entering full-screen did not reset zoom and pan");
        canvas->zoomBy(0.01);
        if (canvas->effectiveViewState(0).pixelsPerImagePixel >= 1.0)
            return fail("windowed zoom limit leaked into full screen");
        canvas->fitAll();
        if (!zoomAndPanCanvas())
            return fail("could not zoom and pan canvas in full-screen");
        QTest::keyClick(viewer.window(), Qt::Key_Escape);
        if (!QTest::qWaitFor([&] {
                return !viewer.fullScreen() && viewer.window()->isVisible() &&
                       viewer.window()->visibility() == QWindow::Windowed &&
                       viewer.window()->size() == windowedBeforeFullScreen.size();
            }, 5000)) {
            qCritical() << "Expected restored size" << windowedBeforeFullScreen.size()
                        << "got" << viewer.window()->size();
            return fail("Escape in full-screen did not restore windowed mode and size");
        }
        if (!isNormalFitView() || canvas->effectiveViewState(0) != initialView)
            return fail("exiting full-screen did not reset zoom and pan");
        canvas->zoomBy(0.8);
        if (canvas->effectiveViewState(0) != initialView)
            return fail("leaving full screen did not restore the windowed zoom limit");
#ifdef Q_OS_MACOS
        if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
            // Verify macOS native Space full-screen (green traffic-light button / system full-screen)
            // exits cleanly on Escape without mutating NSWindowStyleMaskFullScreen directly.
            if (!zoomAndPanCanvas())
                return fail("could not zoom and pan canvas before macOS native Space full-screen");
            viewer.window()->raise();
            viewer.window()->requestActivate();
            viewer.window()->showFullScreen();
            const bool settledNativeSpace = QTest::qWaitFor([&] {
                auto* w = viewer.window();
                const bool coversScreen = w && w->screen() && w->geometry().contains(w->screen()->geometry());
                return viewer.fullScreen() && w->visibility() == QWindow::FullScreen &&
                       !viewer.inNativeFullScreenTransition() && coversScreen &&
                       !topOverlay->isVisible() && !bottomPill->isVisible();
            }, 4000);
            if (settledNativeSpace) {
                if (!viewer.hasImmersiveTitlebar())
                    return fail("macOS native Space full-screen lost immersive titlebar attributes");
                if (!isNormalFitView())
                    return fail("entering macOS native Space full-screen did not reset zoom and pan");
                if (!zoomAndPanCanvas())
                    return fail("could not zoom and pan canvas in macOS native Space full-screen");
            }
            if (settledNativeSpace || viewer.fullScreen()) {
                QTest::keyClick(viewer.window(), Qt::Key_Escape);
            }
            if (!QTest::qWaitFor([&] {
                    return !viewer.fullScreen() && !viewer.inNativeFullScreenTransition() &&
                           viewer.window()->isVisible() &&
                           viewer.window()->visibility() == QWindow::Windowed &&
                           viewer.window()->geometry() == windowedBeforeFullScreen;
                }, 8000)) {
                qCritical() << "Expected restored placement after native Space full-screen"
                            << windowedBeforeFullScreen
                            << "got" << viewer.window()->geometry()
                            << "visibility" << viewer.window()->visibility()
                            << "fullScreen" << viewer.fullScreen()
                            << "settledNativeSpace" << settledNativeSpace;
                return fail("Escape in macOS native Space full-screen did not restore windowed mode");
            }
            if (!isNormalFitView())
                return fail("exiting macOS native Space full-screen did not reset zoom and pan");
            if (!viewer.hasImmersiveTitlebar() || !viewer.window()->frameMargins().isNull())
                return fail("macOS native Space full-screen roundtrip restored a non-zero native titlebar frame");
            // Verify borderless full-screen still works cleanly after a native Space full-screen roundtrip.
            viewer.toggleFullScreen();
            if (!QTest::qWaitFor([&] {
                    auto* w = viewer.window();
                    const bool coversScreen = w && w->screen() && w->geometry().contains(w->screen()->geometry());
                    return viewer.fullScreen() && coversScreen && !topOverlay->isVisible() && !bottomPill->isVisible();
                }, 5000)) {
                return fail("standalone viewer did not re-enter borderless full-screen after native full-screen");
            }
            QTest::keyClick(viewer.window(), Qt::Key_Escape);
            if (!QTest::qWaitFor([&] {
                    return !viewer.fullScreen() && viewer.window()->isVisible() &&
                           viewer.window()->visibility() == QWindow::Windowed &&
                           viewer.window()->geometry() == windowedBeforeFullScreen;
                }, 5000)) {
                return fail("Escape in borderless full-screen after native roundtrip did not restore windowed mode");
            }
        }
#elif defined(Q_OS_WIN)
        if (viewer.windowChrome()->supported() && testWindowsViewerChrome(viewer)) return 1;
#endif
    }
    const QSize sizeBeforeNext = viewer.window()->size();
    controller->showNext();
    if (controller->currentPath() != (multiple ? fixtures.first() : fixtures.last()))
        return fail("next image was incorrect");
    if (viewer.window()->size() != sizeBeforeNext)
        return fail("switching sibling images unexpectedly changed window size");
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
        auto* browser = AppRuntime::instance()->browseController();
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
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const QRect work = window->screen()->availableGeometry();
    const QRect initial = window->geometry();
    if ((initial.center() - work.center()).manhattanLength() > 2 ||
        std::abs(initial.width() - initial.height() * 4.0 / 3.0) > 1 ||
        std::abs(initial.height() - std::min(work.width() * 0.75, std::max(420.0, work.height() * 0.70))) > 1) {
        qCritical() << "Initial geometry" << initial << "work" << work;
        return fail("the initial small image did not open in a centered 4:3 viewer at 70% work height");
    }
#endif
    const QString sizedImage = QFileInfo(fixtures.last()).dir().filePath(QStringLiteral("sized_640x480.png"));
    {
        QImage medium(640, 480, QImage::Format_RGB32);
        medium.fill(QColor(80, 140, 200));
        if (!medium.save(sizedImage))
            return fail("could not create sized fixture");
    }

    QTest::keyClick(window, Qt::Key_Escape);
    if (!QTest::qWaitFor([&] {
            return loader.viewerStandby() && !viewer.isActive() && !viewer.window() &&
                   viewer.currentPath().isEmpty();
        }, 3000) || workspaceWindow() || loader.cachedBytes() > 32LL * 1024 * 1024)
        return fail("closing the last viewer did not enter bounded standby");

    QSignalSpy reopened(&viewer, &StandaloneViewer::sessionImageDrawn);
    sendFileOpen(sizedImage);
    if (!QTest::qWaitFor([&] {
            return !loader.viewerStandby() && viewer.isActive() && viewer.window() &&
                   viewer.window()->isExposed() && !reopened.isEmpty();
        }, 5000) || viewer.currentPath() != sizedImage || workspaceWindow())
        return fail("a second system open did not reopen the viewer in process");
    if (testWindowedZoomRange(viewer.window(), QSize(640, 480))) return 1;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (viewer.window()->geometry() != initial ||
        PreferencesStore::value(PreferencesStore::Keys::kViewerWindowGeometry).isValid()) {
        qCritical() << "Reopened geometry" << viewer.window()->geometry()
                    << "expected initial" << initial
                    << "persisted" << PreferencesStore::value(PreferencesStore::Keys::kViewerWindowGeometry);
        return fail("opening a larger image changed or persisted the default placement");
    }
    const QRect custom(work.topLeft() + QPoint(12, 16), QSize(680, 450).boundedTo(work.size() - QSize(12, 16)));
    viewer.window()->setGeometry(custom);
    if (!QTest::qWaitFor([&] { return viewer.window()->geometry() == custom; }, 1500))
        return fail("could not move and resize the viewer");
    if (testWindowedZoomRange(viewer.window(), QSize(640, 480))) return 1;
#ifdef Q_OS_WIN
    if (viewer.windowChrome()->supported()) {
        SendMessageW(reinterpret_cast<HWND>(viewer.window()->winId()), WM_SYSCOMMAND, SC_MAXIMIZE, 0);
        if (!QTest::qWaitFor([&] { return viewer.window()->visibility() == QWindow::Maximized; }, 1500))
            return fail("could not maximize before closing the viewer");
    }
#endif
#else
    const QScreen* screen = viewer.window()->screen() ? viewer.window()->screen() : QGuiApplication::primaryScreen();
    const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1440, 900);
    const int minW = std::min(540, available.width());
    const int minH = std::min(420, available.height());
    const int targetW = std::max(minW, qRound(available.width() * 0.92));
    const int targetH = std::max(minH, qRound(available.height() * 0.92));
    const QSize fitted = QSize(640, 480).scaled(targetW, targetH, Qt::KeepAspectRatio);
    const int expectedWidth = std::clamp(fitted.width(), minW, available.width());
    const int expectedHeight = std::clamp(fitted.height(), minH, available.height());
    if (!QTest::qWaitFor([&] {
            return viewer.window() && !viewer.fullScreen() &&
                   viewer.window()->visibility() == QWindow::Windowed &&
                   viewer.window()->width() == expectedWidth && viewer.window()->height() == expectedHeight;
        }, 2500))
        return fail("reopened standby viewer did not adapt window size to 92% screen aspect ratio");
#endif

    const QString portraitImage = QFileInfo(fixtures.last()).dir().filePath(QStringLiteral("portrait_600x900.png"));
    {
        QImage portrait(600, 900, QImage::Format_RGB32);
        portrait.fill(QColor(120, 90, 180));
        if (!portrait.save(portraitImage))
            return fail("could not create portrait fixture");
    }
    QTest::keyClick(viewer.window(), Qt::Key_Escape);
    if (!QTest::qWaitFor([&] { return loader.viewerStandby() && !viewer.isActive(); }, 3000))
        return fail("viewer did not re-enter standby before portrait check");
    QSignalSpy portraitOpened(&viewer, &StandaloneViewer::sessionImageDrawn);
    sendFileOpen(portraitImage);
    if (!QTest::qWaitFor([&] {
            return viewer.isActive() && viewer.window() && viewer.window()->isExposed() && !portraitOpened.isEmpty();
        }, 5000))
        return fail("portrait viewer did not reopen from standby");
    if (testWindowedZoomRange(viewer.window(), QSize(600, 900))) return 1;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (viewer.window()->visibility() != QWindow::Windowed || viewer.window()->geometry() != custom ||
        PreferencesStore::value(PreferencesStore::Keys::kViewerWindowGeometry).toRect() != custom)
        return fail("the portrait image did not restore the last normal window size and position");
    viewer.toggleFullScreen();
    if (!QTest::qWaitFor([&] {
            return viewer.fullScreen() && viewer.window()->geometry().contains(viewer.window()->screen()->geometry());
        }, 5000))
        return fail("could not enter full screen from a restored viewer");
    viewer.close();
    if (!QTest::qWaitFor([&] { return loader.viewerStandby() && !viewer.window(); }, 3000) ||
        PreferencesStore::value(PreferencesStore::Keys::kViewerWindowGeometry).toRect() != custom)
        return fail("closing in full screen overwrote the last normal placement");
#else
    const int portraitTargetH = std::max(minH, qRound(available.height() * 0.96));
    const QSize fittedPortrait = QSize(600, 900).scaled(targetW, portraitTargetH, Qt::KeepAspectRatio);
    const int expectedPortraitW = std::clamp(fittedPortrait.width(), minW, available.width());
    const int expectedPortraitH = std::clamp(fittedPortrait.height(), minH, available.height());
    if (!QTest::qWaitFor([&] {
            return viewer.window() && viewer.window()->width() == expectedPortraitW &&
                   viewer.window()->height() == expectedPortraitH;
        }, 2500))
        return fail("portrait viewer did not adapt to 96% vertical real estate");
#endif
    QFile::remove(portraitImage);
    QFile::remove(sizedImage);

    settings.setKeepViewerRunning(false);
    return QSettings().value(QStringLiteral("viewer/keepRunning")).toBool()
        ? fail("disabling standby did not persist") : 0;
}

} // namespace mvpview
