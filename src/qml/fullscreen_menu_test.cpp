#include "qml/fullscreen_menu_test.h"
#include "qml/app_settings.h"
#include "qml/browse_controller.h"
#include "qml/full_screen_controller.h"

#include <OpenEXR/ImfChannelList.h>
#include <OpenEXR/ImfFrameBuffer.h>
#include <OpenEXR/ImfHeader.h>
#include <OpenEXR/ImfOutputFile.h>

#include <QCursor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSemaphore>
#include <QtTest/QTest>

#include <array>
#include <atomic>
#include <exception>

#if defined(Q_OS_MACOS)
#include <CoreGraphics/CoreGraphics.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace mvpview {
namespace {

const auto nextImageName = QStringLiteral("viewed-last.png");

template <typename Predicate>
QQuickItem* findVisibleItem(QQuickItem* parent, const Predicate& predicate) {
    if (!parent->isVisible()) return nullptr;
    if (predicate(parent)) return parent;
    for (QQuickItem* item : parent->childItems()) {
        if (auto* found = findVisibleItem(item, predicate)) return found;
    }
    return nullptr;
}

int failure(const char* message) {
    qCritical("Full-screen menu test: %s", message);
    return 1;
}

QPoint center(const QQuickItem& item) {
    return item.mapToScene(item.boundingRect().center()).toPoint();
}

#ifdef Q_OS_WIN
int testBrowserCaption(QQuickWindow& window) {
    if (QGuiApplication::platformName() != QStringLiteral("windows")) return 0;
    const auto flags = window.flags();
    if (!flags.testFlag(Qt::FramelessWindowHint) || flags.testFlag(Qt::ExpandedClientAreaHint))
        return failure("browser can display a second caption over the QML buttons");

    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const auto checkButton = [&](const QString& name, int expectedHit) {
        auto* button = findVisibleItem(window.contentItem(), [&](const QQuickItem* item) {
            return item->objectName() == name;
        });
        if (!button) return false;
        const QPoint point = center(*button) * window.devicePixelRatio();
        POINT screen{point.x(), point.y()};
        return ClientToScreen(hwnd, &screen) &&
               SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y)) == expectedHit;
    };
    if (!checkButton(QStringLiteral("windowMinimizeButton"), HTMINBUTTON) ||
        !checkButton(QStringLiteral("windowMaximizeButton"), HTMAXBUTTON) ||
        !checkButton(QStringLiteral("windowCloseButton"), HTCLOSE))
        return failure("browser caption buttons are missing or misaligned with native hit targets");
    return 0;
}
#endif

enum class MouseAction { Move, Press, Release };

bool sendNativeMouse(QQuickWindow& window, const QPoint& position, MouseAction action,
                     Qt::MouseButton button = Qt::NoButton, int clickCount = 1) {
    if (action != MouseAction::Release && !window.isActive()) return false;
    const QPoint global = window.mapToGlobal(position);
#if defined(Q_OS_MACOS)
    const bool right = button == Qt::RightButton;
    const auto down = right ? kCGEventRightMouseDown : kCGEventLeftMouseDown;
    const auto up = right ? kCGEventRightMouseUp : kCGEventLeftMouseUp;
    const auto type = action == MouseAction::Move ? kCGEventMouseMoved
        : action == MouseAction::Press ? down : up;
    auto* event = CGEventCreateMouseEvent(nullptr, type,
        CGPoint{qreal(global.x()), qreal(global.y())}, right ? kCGMouseButtonRight : kCGMouseButtonLeft);
    if (!event) return false;
    CGEventSetIntegerValueField(event, kCGMouseEventClickState, clickCount);
    CGEventPost(kCGHIDEventTap, event);
    CFRelease(event);
    return true;
#elif defined(Q_OS_WIN)
    Q_UNUSED(clickCount);
    // Let Qt convert its desktop position to Win32 screen coordinates, including DPI scaling.
    if (action == MouseAction::Move) {
        QCursor::setPos(global);
        return QCursor::pos() == global;
    }
    if (action == MouseAction::Press) {
        POINT current{};
        if (!GetCursorPos(&current) || QCursor::pos() != global ||
            GetAncestor(WindowFromPoint(current), GA_ROOT) != reinterpret_cast<HWND>(window.winId()))
            return false;
    }
    INPUT input{};
    input.type = INPUT_MOUSE;
    const bool right = button == Qt::RightButton;
    const DWORD down = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    const DWORD up = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    input.mi.dwFlags = action == MouseAction::Press ? down : up;
    return SendInput(1, &input, sizeof(input)) == 1;
#else
    Q_UNUSED(global);
    Q_UNUSED(button);
    Q_UNUSED(clickCount);
    return false;
#endif
}

bool moveNativeMouse(QQuickWindow& window, const QPoint& position) {
    if (!sendNativeMouse(window, position, MouseAction::Move)) return false;
    return QTest::qWaitFor([&] { return QCursor::pos() == window.mapToGlobal(position); }, 1000);
}

bool openNativeThumbnail(QQuickWindow& window, const QPoint& position) {
    // A delegate can exist before the desktop has presented its first frame.
    bool framePresented = false;
    QObject frameObserver;
    QObject::connect(&window, &QQuickWindow::frameSwapped, &frameObserver,
                     [&] { framePresented = true; }, Qt::QueuedConnection);
    window.update();
    if (!QTest::qWaitFor([&] { return framePresented; }, 1000)) return false;
    if (!moveNativeMouse(window, position)) return false;
    for (int clickCount = 1; clickCount <= 2; ++clickCount) {
        if (!sendNativeMouse(window, position, MouseAction::Press, Qt::LeftButton, clickCount)) return false;
        QTest::qWait(20);
        if (!sendNativeMouse(window, position, MouseAction::Release, Qt::LeftButton, clickCount)) return false;
        QTest::qWait(20);
    }
    return true;
}

class RightPressObserver final : public QObject {
  public:
    bool seen = false;

  protected:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::MouseButtonPress &&
            static_cast<QMouseEvent*>(event)->button() == Qt::RightButton)
            seen = true;
        return false;
    }
};

class DelayedUpdateProxy final : public QNetworkProxyFactory {
  public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery&) override {
        const bool onGuiThread = QThread::isMainThread();
        queriedOnGuiThread = onGuiThread;
        queryStarted.release();
        if (!onGuiThread)
            finishQuery.tryAcquire(1, 5000);
        // An HTTPS update request cannot use this proxy, so no server is contacted.
        return {QNetworkProxy(QNetworkProxy::FtpCachingProxy)};
    }

    QSemaphore queryStarted;
    QSemaphore finishQuery;
    std::atomic_bool queriedOnGuiThread{false};
};

int testViewerScreenSwitch(QQuickWindow& browser, const QString& path) {
    auto* firstScreen = browser.screen();
    auto* secondScreen = firstScreen;
#ifdef Q_OS_WIN
    for (auto* screen : firstScreen->virtualSiblings()) {
        if (screen == firstScreen) continue;
        secondScreen = screen;
        if (screen->devicePixelRatio() != firstScreen->devicePixelRatio()) break;
    }
#endif
    for (auto* screen : {firstScreen, secondScreen, firstScreen, secondScreen}) {
        if (browser.screen() != screen) {
            const QPoint offset(browser.width() / 2, browser.height() / 2);
            browser.setPosition(screen->geometry().center() - offset);
            if (!QTest::qWaitFor([&] { return browser.screen() == screen; }, 5000))
                return failure("could not move the browser to the other screen");
        }
        if (!QMetaObject::invokeMethod(&browser, "openFullScreen",
                Q_ARG(QVariant, QVariant(QStringList{path})), Q_ARG(QVariant, 0),
                Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(nullptr)))))
            return failure("could not request full screen on the selected monitor");

        QPointer<QQuickWindow> viewer;
        if (!QTest::qWaitFor([&] {
                viewer = browser.property("presentationWindow").value<QQuickWindow*>();
                return viewer && viewer != &browser && viewer->isExposed() &&
                       !browser.property("fullScreenTransitioning").toBool();
            }, 12000))
            return failure("the viewer did not render on the selected monitor");
        if (browser.isVisible() || viewer->screen() != screen ||
            !viewer->geometry().contains(screen->geometry()))
            return failure("the viewer did not cover the selected monitor");
        qInfo() << "Viewer rendered at device pixel ratio" << viewer->effectiveDevicePixelRatio();

        if (!QMetaObject::invokeMethod(&browser, "closeFullScreen") ||
            !QTest::qWaitFor([&] {
                return viewer.isNull() && browser.isExposed() && browser.screen() == screen;
            }, 5000))
            return failure("the viewer survived exit or the browser did not return to its monitor");
    }
    return 0;
}

} // namespace

QString createFullScreenMenuFixture(const QString& directory) {
    namespace Exr = OPENEXR_IMF_NAMESPACE;
    const QString photos = QDir(directory).filePath(QStringLiteral("photos"));
    if (!QDir().mkpath(photos)) return {};
    QImage nextImage(32, 32, QImage::Format_RGB32);
    nextImage.fill(Qt::blue);
    if (!nextImage.save(QDir(photos).filePath(nextImageName))) return {};
    const auto path = QDir(photos).filePath(QStringLiteral("test.exr"));
    constexpr int width = 4032;
    constexpr int height = 3024;
    try {
        Exr::Header header(width, height);
        Exr::FrameBuffer buffer;
        std::array<float, width * 3> row{};
        for (std::size_t x = 0; x < width; ++x) {
            row[3 * x] = float(x) / width;
            row[3 * x + 1] = 0.5f;
            row[3 * x + 2] = 0.25f;
        }
        constexpr std::array names{"R", "G", "B"};
        for (std::size_t channel = 0; channel < names.size(); ++channel) {
            header.channels().insert(names[channel], Exr::Channel(Exr::FLOAT));
            // A zero row stride reuses the same scanline for each row of the large image.
            buffer.insert(names[channel], Exr::Slice(Exr::FLOAT,
                reinterpret_cast<char*>(row.data() + channel), 3 * sizeof(float), 0));
        }
        Exr::OutputFile file(QFile::encodeName(path).constData(), header);
        file.setFrameBuffer(buffer);
        file.writePixels(height);
    } catch (const std::exception& error) {
        qCritical("Could not create full-screen menu fixture: %s", error.what());
        return {};
    }
    return path;
}

int testFullScreenMenu(QQuickWindow& window, QWindow::Visibility initialVisibility,
                       const QString& fixturePath, AppSettings& settings) {
    const QByteArray inputMode = qgetenv("LUMEN_FULLSCREEN_TEST_NATIVE_INPUT");
    const bool nativeThumbnail = inputMode == "1";
    const bool nativeMouse = nativeThumbnail || inputMode == "viewer";
#ifdef Q_OS_MACOS
    if (nativeMouse && !CGPreflightPostEventAccess())
        return failure("macOS did not grant this test process permission to post mouse events");
#endif
    window.raise();
    window.requestActivate();
    if (!QTest::qWaitFor([&] {
            return window.isExposed() && window.visibility() == initialVisibility &&
                   (!nativeThumbnail || window.isActive());
        }, 5000)) {
        qCritical() << "Expected window state" << initialVisibility << "got" << window.visibility()
                    << "active" << window.isActive() << "exposed" << window.isExposed();
        return failure("initial window state was not reached");
    }
#ifdef Q_OS_WIN
    if (testBrowserCaption(window)) return 1;
#endif
    if (qgetenv("LUMEN_FULLSCREEN_TEST_MODE") == "screen-switch")
        return testViewerScreenSwitch(window, fixturePath);

    const QRect initialGeometry = window.geometry();
    const QPoint originalCursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([originalCursor] { QCursor::setPos(originalCursor); });

    // Enter as soon as the delegate exists, while its thumbnail may still be decoding.
    QQuickItem* tile = nullptr;
    if (!QTest::qWaitFor([&] {
            tile = findVisibleItem(window.contentItem(), [&](const QQuickItem* item) {
                if (item->objectName() != QStringLiteral("thumbnailMouseArea") || !item->parentItem())
                    return false;
                const QString tilePath = item->parentItem()->property("path").toString();
                return QFileInfo(tilePath) == QFileInfo(fixturePath);
            });
            return tile;
        }, 5000)) return failure("EXR thumbnail delegate did not appear");
    const QPoint tileCenter = center(*tile);
    QElapsedTimer openTime;
    openTime.start();
    if (nativeThumbnail) {
        if (!openNativeThumbnail(window, tileCenter)) return failure("could not double-click the EXR thumbnail");
    } else {
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, tileCenter);
        QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, tileCenter);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, tileCenter);
    }
    if (!QTest::qWaitFor([&] { return window.property("showingFullScreen").toBool(); }, 3000))
        return failure("double-click did not open the EXR viewer");
    auto* presentationWindow = window.property("presentationWindow").value<QQuickWindow*>();
    if (!presentationWindow || presentationWindow == &window || !presentationWindow->isVisible())
        return failure("the image viewer did not open in its own Qt window");
    auto& viewer = *presentationWindow;
    const QPointer<QQuickWindow> firstViewer(&viewer);
    if (!QTest::qWaitFor([&] { return viewer.isExposed(); }, 3000))
        return failure("the image viewer was not exposed");
    qInfo() << "Full-screen viewer exposed after" << openTime.elapsed() << "ms";
    // The browser is hidden to stop background rendering. A hidden window's native
    // geometry can change until it is shown again, so check placement after exit.
    // The Windows viewer can overhang the monitor by one pixel to stay composited.
    const auto viewerCoversScreen = [&viewer] { return viewer.geometry().contains(viewer.screen()->geometry()); };
    if (window.isVisible() || !viewerCoversScreen()) {
        qCritical() << "Browser" << initialVisibility << initialGeometry << "now" << window.visibility()
                    << window.geometry() << "viewer" << viewer.geometry() << "screen" << viewer.screen()->geometry();
        return failure("the browser remained visible or the viewer did not cover its screen");
    }
    if (!QTest::qWaitFor([&] { return !window.property("fullScreenTransitioning").toBool(); }, 12000))
        return failure("full-screen EXR did not render");
    qInfo() << "Full-screen EXR first frame after" << openTime.elapsed() << "ms";
    if (window.isVisible() || !viewerCoversScreen())
        return failure("the browser became visible or the viewer stopped covering its screen while rendering the EXR");

    auto* page = findVisibleItem(viewer.contentItem(), [](const QQuickItem* item) {
        return item->objectName() == QStringLiteral("fullScreenPage");
    });
    auto* menu = page ? page->findChild<QObject*>(QStringLiteral("fullScreenContextMenu")) : nullptr;
    if (!menu) return failure("no full-screen context menu");
    const QPointer<QObject> firstMenu(menu);
    const auto* fileInfo = page->findChild<QQuickItem*>(QStringLiteral("fullScreenImageInfo"));
    const auto* thumbnail = page->findChild<QQuickItem*>(QStringLiteral("fullScreenNavigationOverlay"));
    const auto* pixelInfo = page->findChild<QQuickItem*>(QStringLiteral("fullScreenPixelInfo"));
    if (!fileInfo || !thumbnail || !pixelInfo)
        return failure("an optional full-screen overlay was missing");
    if (!fileInfo->isVisible() || thumbnail->isVisible() || pixelInfo->isVisible())
        return failure("full-screen overlay visibility did not match the defaults");
    const QPoint where(viewer.width() / 2, viewer.height() / 3);
    RightPressObserver press;
    viewer.installEventFilter(&press);
    if (nativeMouse) {
        if (!QTest::qWaitFor([&] {
                return QGuiApplication::applicationState() == Qt::ApplicationActive &&
                       QGuiApplication::focusWindow() == &viewer;
            }, 3000)) return failure("the viewer did not receive desktop focus");
        if (!moveNativeMouse(viewer, where) || !sendNativeMouse(viewer, where, MouseAction::Press, Qt::RightButton))
            return failure("could not send the native right press to the viewer");
    } else {
        QTest::mousePress(&viewer, Qt::RightButton, Qt::NoModifier, where);
    }
    const bool receivedPress = QTest::qWaitFor([&] { return press.seen; }, 1000);
    const bool interruptedPress = menu->property("visible").toBool() || viewer.mouseGrabberItem();
    if (nativeMouse) {
        if (!sendNativeMouse(viewer, where, MouseAction::Release, Qt::RightButton))
            return failure("could not send the native right release");
    } else {
        QTest::mouseRelease(&viewer, Qt::RightButton, Qt::NoModifier, where);
    }
    if (!receivedPress) return failure("the viewer did not receive the right press");
    if (interruptedPress) return failure("the right press opened the menu or grabbed the mouse");
    if (!QTest::qWaitFor([&] { return menu->property("opened").toBool(); }, 3000))
        return failure("right-click did not open the menu");

    auto* proxy = new DelayedUpdateProxy;
    QNetworkProxyFactory::setApplicationProxyFactory(proxy);
    auto releaseProxy = qScopeGuard([proxy] { proxy->finishQuery.release(); });
    settings.checkForUpdates();
    if (!QTest::qWaitFor([&] { return proxy->queryStarted.available() > 0; }, 3000))
        return failure("the update check did not query the proxy");
    if (proxy->queriedOnGuiThread)
        return failure("the update check queried the proxy on the UI thread");

    constexpr int expectedRows = 3;
    const int itemCount = menu->property("count").toInt();
    int hoveredRows = 0;
    for (int index = 0; index < itemCount && hoveredRows < expectedRows; ++index) {
        QQuickItem* row = nullptr;
        if (!QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index)) ||
            !row)
            return failure("could not find a full-screen menu item");
        // Menu indexes include conditional actions and separators.
        if (!row->isVisible() || !row->isEnabled() || !row->property("highlighted").isValid()) continue;
        if (row->window() != &viewer)
            return failure("menu row was not displayed in the viewer window");
        const QPoint rowCenter = center(*row);
        if (nativeMouse) {
            if (!sendNativeMouse(viewer, rowCenter, MouseAction::Move))
                return failure("could not move the desktop cursor to the menu row");
        } else {
            // Align the desktop cursor in case a native event follows the injected one.
            QCursor::setPos(viewer.mapToGlobal(rowCenter));
            QTest::mouseMove(&viewer, rowCenter);
        }
        if (!QTest::qWaitFor([&] { return row->property("highlighted").toBool(); }, 1000)) {
            qCritical() << "Menu row" << index << "position" << rowCenter << "cursor" << QCursor::pos()
                        << "hovered" << row->property("hovered") << "active" << viewer.isActive();
            return failure("menu row did not highlight on hover");
        }
        ++hoveredRows;
    }
    if (hoveredRows != expectedRows) return failure("the menu did not display enough interactive items");
    if (settings.updateState() != QStringLiteral("checking"))
        return failure("the update request finished before the hover test");
    releaseProxy.dismiss();
    proxy->finishQuery.release();
    if (!QTest::qWaitFor([&] { return settings.updateState() == QStringLiteral("error"); }, 3000))
        return failure("the update result did not return to the UI thread");

    auto* displayMenu = page->findChild<QObject*>(QStringLiteral("fullScreenDisplayMenu"));
    QQuickItem* displayRow = nullptr;
    for (int index = 0; index < itemCount && !displayRow; ++index) {
        QQuickItem* row = nullptr;
        if (QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index)) &&
            row && row->property("subMenu").value<QObject*>() == displayMenu)
            displayRow = row;
    }
    if (!displayMenu || !displayRow) return failure("no Display submenu");
    const auto openContextMenu = [&] {
        QTest::mouseClick(&viewer, Qt::RightButton, Qt::NoModifier, where);
        return QTest::qWaitFor([&] { return menu->property("opened").toBool(); }, 3000);
    };
    const auto toggleDisplayAction = [&](const QString& name) {
        auto* action = displayMenu->findChild<QQuickItem*>(name);
        if (!action) return false;
        // Qt Quick menus open a submenu when its parent row is hovered, which is also how the
        // pointer reaches it here; clicking the row would only dismiss the parent menu.
        QTest::mouseMove(&viewer, center(*displayRow));
        if (!QTest::qWaitFor([&] { return displayMenu->property("opened").toBool() && action->isVisible(); }, 3000)) {
            // Synthetic hover is not always delivered to an already-visible popup.
            QMetaObject::invokeMethod(displayMenu, "open");
            if (!QTest::qWaitFor([&] { return displayMenu->property("opened").toBool() && action->isVisible(); }, 3000)) {
                qCritical() << "Display submenu did not open for" << name;
                return false;
            }
        }
        QTest::mouseClick(&viewer, Qt::LeftButton, Qt::NoModifier, center(*action));
        if (!QTest::qWaitFor([&] { return !menu->property("visible").toBool(); }, 3000)) {
            qCritical() << "The full-screen menu did not close after" << name;
            return false;
        }
        return true;
    };
    if (!toggleDisplayAction(QStringLiteral("toggleFullScreenFileInformationAction")) || fileInfo->isVisible())
        return failure("the Display menu did not hide file information");
    const auto thumbnailAction = QStringLiteral("toggleFullScreenThumbnailAction");
    if (!openContextMenu() || !toggleDisplayAction(thumbnailAction) || !thumbnail->isVisible() ||
        !openContextMenu() || !toggleDisplayAction(thumbnailAction) || thumbnail->isVisible() ||
        !openContextMenu() || !toggleDisplayAction(thumbnailAction) || !thumbnail->isVisible())
        return failure("the Display menu did not toggle the thumbnail on and off");
    if (!openContextMenu() || !toggleDisplayAction(QStringLiteral("toggleFullScreenPixelValueAction")) ||
        !page->property("pixelValueVisible").toBool())
        return failure("the Display menu did not enable pixel values");
    const QPoint imageCenter(viewer.width() / 2, viewer.height() / 2);
    QTest::mouseMove(&viewer, imageCenter);
    if (!QTest::qWaitFor([&] { return pixelInfo->isVisible(); }, 3000))
        return failure("the enabled pixel readout did not appear over the image");
    if (!openContextMenu()) return failure("could not re-open the full-screen menu");

    {
        const bool previousConfirmTrash = settings.confirmTrash();
        settings.setConfirmTrash(true);
        const auto restoreSetting = qScopeGuard([&] { settings.setConfirmTrash(previousConfirmTrash); });
        auto* confirmation = page->findChild<QObject*>(QStringLiteral("fullScreenTrashConfirmationDialog"));
        if (!confirmation) return failure("no Trash confirmation dialog");
        const auto pressTrashShortcut = [&] {
#ifdef Q_OS_MACOS
            QTest::keyClick(&viewer, Qt::Key_Backspace, Qt::ControlModifier);
#else
            QTest::keyClick(&viewer, Qt::Key_Delete);
#endif
        };
#ifdef Q_OS_MACOS
        QTest::keyClick(&viewer, Qt::Key_Backspace);
        if (confirmation->property("visible").toBool())
            return failure("Backspace alone triggered Trash");
#endif
        pressTrashShortcut();
        if (!QTest::qWaitFor([&] {
                return confirmation->property("opened").toBool() && !menu->property("visible").toBool();
            }, 3000))
            return failure("the Trash shortcut did not work with the context menu open");
        QTest::keyClick(&viewer, Qt::Key_Escape);
        if (!QTest::qWaitFor([&] { return !confirmation->property("visible").toBool(); }, 1000))
            return failure("could not cancel Trash");
        pressTrashShortcut();
        if (!QTest::qWaitFor([&] { return confirmation->property("opened").toBool(); }, 3000))
            return failure("the Trash shortcut did not work on the image");
        QTest::keyClick(&viewer, Qt::Key_Escape);
        if (!QTest::qWaitFor([&] { return !confirmation->property("visible").toBool(); }, 1000) || !openContextMenu())
            return failure("could not return to the context menu after canceling Trash");
    }

    QTest::keyClick(&viewer, Qt::Key_Escape);
    if (!QTest::qWaitFor([&] { return !menu->property("visible").toBool(); }, 1000) ||
        !window.property("showingFullScreen").toBool())
        return failure("Escape did not dismiss the menu while leaving the viewer open");

    const auto* browser = window.property("browsePage").value<QObject*>();
    auto* browsePane = browser ? qobject_cast<BrowseController*>(browser->property("controller").value<QObject*>()) : nullptr;
    const QString lastViewedPath = QFileInfo(fixturePath).dir().filePath(nextImageName);
    const bool usingGeneratedFixture = qEnvironmentVariableIsEmpty("LUMEN_FULLSCREEN_TEST_EXR");
    if (usingGeneratedFixture) {
        auto* fullScreen = qobject_cast<FullScreenController*>(page->property("controller").value<QObject*>());
        if (!browsePane || !fullScreen || !fullScreen->paths().contains(lastViewedPath) ||
            browsePane->selectedPaths() != QStringList{fixturePath})
            return failure("the browser and viewer did not start on the first image");
        if (nativeMouse)
            QTest::keyClick(&viewer, Qt::Key_Right);
        else if (fullScreen->paths().indexOf(lastViewedPath) > fullScreen->currentIndex())
            fullScreen->showNext();
        else
            fullScreen->showPrevious();
        if (!QTest::qWaitFor([&] { return fullScreen->currentPath() == lastViewedPath; }, 1000))
            return failure("could not switch to the next full-screen image");
    }

    if (nativeMouse) {
        QTest::keyClick(&viewer, Qt::Key_Escape);
    } else {
        // Exercise the same exit path on runners that grant exposure without desktop focus.
        if (!QMetaObject::invokeMethod(&window, "closeFullScreen"))
            return failure("could not request full-screen exit");
    }
    if (!QTest::qWaitFor([&] {
            return window.visibility() == initialVisibility && window.geometry() == initialGeometry &&
                   firstViewer.isNull() &&
                   !window.property("showingFullScreen").toBool() &&
                   !window.property("fullScreenTransitioning").toBool() &&
                   (!firstMenu || !firstMenu->property("visible").toBool());
        }, 5000)) {
        qCritical() << "Expected browser" << initialVisibility << initialGeometry << "got" << window.visibility()
                    << window.geometry() << "viewer destroyed" << firstViewer.isNull();
        return failure("the browser and its window placement were not restored");
    }
#ifdef Q_OS_WIN
    if (testBrowserCaption(window)) return 1;
#endif
    if (usingGeneratedFixture) {
        const auto* grid = browser->findChild<QQuickItem*>(QStringLiteral("paneContactSheet-0"));
        if (browsePane->selectedPaths() != QStringList{lastViewedPath} || !grid ||
            grid->property("currentIndex").toInt() != browsePane->thumbnailIndexForPath(lastViewedPath))
            return failure("the browser did not select and focus the last image viewed in full screen");
    }

    // Re-enter and leave with a double-click on the image canvas.
    if (!QMetaObject::invokeMethod(&window, "openFullScreen",
            Q_ARG(QVariant, QVariant(QStringList{fixturePath})), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(nullptr)))))
        return failure("could not re-open the full-screen viewer");
    QPointer<QQuickWindow> reopenedViewer;
    if (!QTest::qWaitFor([&] {
            reopenedViewer = window.property("presentationWindow").value<QQuickWindow*>();
            return window.property("showingFullScreen").toBool() && reopenedViewer && reopenedViewer != &window &&
                   reopenedViewer->isExposed() && !window.property("fullScreenTransitioning").toBool();
        }, 12000))
        return failure("the full-screen viewer did not re-open and render");
    auto* reopenedPage = findVisibleItem(reopenedViewer->contentItem(), [](const QQuickItem* item) {
        return item->objectName() == QStringLiteral("fullScreenPage");
    });
    const auto* reopenedInfo = reopenedPage
        ? reopenedPage->findChild<QQuickItem*>(QStringLiteral("fullScreenImageInfo")) : nullptr;
    if (!reopenedInfo || !reopenedInfo->isVisible() || reopenedPage->property("thumbnailVisible").toBool() ||
        reopenedPage->property("pixelValueVisible").toBool())
        return failure("the display options did not reset after re-entering full screen");
    QTest::mouseDClick(reopenedViewer, Qt::LeftButton, Qt::NoModifier,
                       QPoint(reopenedViewer->width() / 2, reopenedViewer->height() / 2));
    if (!QTest::qWaitFor([&] {
            return window.visibility() == initialVisibility && window.geometry() == initialGeometry &&
                   reopenedViewer.isNull() && !window.property("showingFullScreen").toBool() &&
                   !window.property("fullScreenTransitioning").toBool();
        }, 5000)) {
        qCritical() << "Double-click left browser" << window.visibility() << window.geometry()
                    << "viewer destroyed" << reopenedViewer.isNull();
        return failure("double-click did not exit the full-screen viewer");
    }
    return 0;
}

} // namespace mvpview
