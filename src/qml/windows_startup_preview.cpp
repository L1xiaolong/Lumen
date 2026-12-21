#include "qml/windows_startup_preview.h"

#include "io/panorama_source.h"
#include "io/png_preview_decoder.h"
#include "io/sequence_image_codec.h"
#include "platform/platform_services.h"

#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSettings>
#include <QScopeGuard>
#include <QWindow>
#include <qt_windows.h>
#include <dwmapi.h>

namespace mvpview {
namespace {

constexpr UINT kStopPreviewMessage = WM_APP + 1;

struct Surface {
    QImage pixels;
    COLORREF background;
    std::atomic_bool& dismissed;
    std::atomic_int& navigation;

    void paint(HWND window) const {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        RECT bounds{};
        GetClientRect(window, &bounds);
        const QSize size = pixels.size().scaled(int(bounds.right), int(bounds.bottom), Qt::KeepAspectRatio);
        const int x = int(bounds.right - size.width()) / 2;
        const int y = int(bounds.bottom - size.height()) / 2;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = pixels.width();
        info.bmiHeader.biHeight = -pixels.height();
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        StretchDIBits(dc, x, y, size.width(), size.height(), 0, 0, pixels.width(), pixels.height(),
                      pixels.constBits(), &info, DIB_RGB_COLORS, SRCCOPY);
        ExcludeClipRect(dc, x, y, x + size.width(), y + size.height());
        SetDCBrushColor(dc, background);
        FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        EndPaint(window, &ps);
    }

    static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM key, LPARAM data) {
        if (message == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(data);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Surface*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self) {
            if (message == WM_PAINT) { self->paint(window); return 0; }
            if (message == WM_ERASEBKGND) return 1;
            if (message == WM_KEYDOWN && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                if (key == VK_LEFT || key == VK_PRIOR) { --self->navigation; return 0; }
                if (key == VK_RIGHT || key == VK_NEXT || key == VK_SPACE) { ++self->navigation; return 0; }
            }
            if (message == kStopPreviewMessage) {
                ShowWindow(window, SW_HIDE);
                return 0;
            }
            if (message == WM_CLOSE || message == WM_LBUTTONDBLCLK ||
                (message == WM_KEYDOWN && key == VK_ESCAPE)) {
                self->dismissed = true;
                ShowWindow(window, SW_HIDE);
                return 0;
            }
        }
        return DefWindowProcW(window, message, key, data);
    }
};

COLORREF canvasColor(const QString& mode) {
    if (mode == QStringLiteral("black")) return RGB(0, 0, 0);
    if (mode == QStringLiteral("white")) return RGB(255, 255, 255);
    if (mode == QStringLiteral("dark")) return RGB(14, 14, 17);
    return RGB(122, 122, 126);
}

// QPainter and Qt's plugin readers may consult the platform integration.
// Its global pointer can already be set while QGuiApplication is constructing.
bool waitForGui(const std::atomic_bool& ready, std::stop_token stop) {
    while (!ready.load() && !stop.stop_requested()) Sleep(1);
    return !stop.stop_requested();
}

QImage decode(const QString& path, const QString& suffix, bool orient, std::stop_token stop,
              const std::atomic_bool& ready, std::vector<QByteArray>& retireAfterPaint) {
    if (isPanoramaJpeg(path))
        return quickJpegPreview(path, orient, [&] { return stop.stop_requested(); });
    const bool png = suffix == QStringLiteral("png");
    if (png || suffix == QStringLiteral("tif") || suffix == QStringLiteral("tiff")) {
        DecodeRequest request(path, DecodePurpose::Preview, {768, 768});
        request.reserveWorkingMemory = [png](qsizetype bytes) {
            return bytes <= (png ? (1536LL << 20) : (96LL << 20));
        };
        request.activeConsumers = std::make_shared<std::atomic_int>(1);
        std::stop_callback cancel(stop, [&] { request.activeConsumers->store(0); });
        if (!png) {
            if (!waitForGui(ready, stop)) return {};
            const auto result = readSequenceImage(request);
            return result ? result->pixels : QImage{};
        }
        auto image = quickPngPreview(request, &retireAfterPaint);
        if (!image.isNull() || stop.stop_requested()) return image;
    }
    if (!waitForGui(ready, stop)) return {};
    QImageReader reader(path, suffix.toLatin1());
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(orient);
    const auto size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > 12000000) return {};
    return reader.read();
}

} // namespace

void WindowsStartupPreview::start(const QString& path) {
    // Never wait in a launch handler for a previous decoder or its HWND.
    if (!complete_) return;
    if (worker_.joinable()) worker_.join();
    owner_ = 0;
    dismissed_ = false;
    navigation_ = 0;
    if (PlatformServices::isRemoteNetworkPath(path)) return;
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (!isPanoramaJpeg(path) && suffix != QStringLiteral("png") && suffix != QStringLiteral("bmp") &&
        suffix != QStringLiteral("tif") && suffix != QStringLiteral("tiff")) return;
    const QSettings settings;
    const auto color = canvasColor(settings.value(QStringLiteral("display/canvasBackground")).toString());
    const bool orient = settings.value(QStringLiteral("display/honorExifOrientation"), true).toBool();
    complete_ = false;
    auto render = [this, path, suffix, color, orient](std::stop_token stop) {
        const auto done = qScopeGuard([&] { complete_ = true; });
        // Qt establishes the process DPI policy independently on the GUI thread.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        POINT cursor{};
        GetCursorPos(&cursor);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const RECT rect = monitor.rcMonitor;
        Surface surface{{}, color, dismissed_, navigation_};
        WNDCLASSW type{};
        type.lpfnWndProc = Surface::handle;
        type.style = CS_DBLCLKS;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        type.lpszClassName = L"LumenStartupPreview";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        const auto title = QFileInfo(path).fileName().toStdWString();
        // Keep the preview as an independent unowned topmost window. Linking a cross-thread
        // GWLP_HWNDPARENT attaches thread input queues and deadlocks DestroyWindow() against
        // worker_.join() on the GUI thread.
        const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, type.lpszClassName,
            title.c_str(), WS_POPUP, rect.left, rect.top, rect.right - rect.left,
            rect.bottom - rect.top, nullptr, nullptr, type.hInstance, &surface);
        if (!window) return;
        {
            std::lock_guard lock(windowMutex_);
            window_ = reinterpret_cast<std::uintptr_t>(window);
        }
        const auto cleanup = qScopeGuard([&] {
            {
                std::lock_guard lock(windowMutex_);
                window_ = 0;
            }
            DestroyWindow(window);
        });
        QImage image;
        std::vector<QByteArray> retireAfterPaint;
        try {
            image = decode(path, suffix, orient, stop, guiReady_, retireAfterPaint);
        } catch (const std::exception&) {
            // Let the regular loader surface errors and memory limits.
            return;
        }
        if (image.isNull() || stop.stop_requested()) return;
        if (image.hasAlphaChannel()) {
            if (!waitForGui(guiReady_, stop)) return;
            surface.pixels = QImage(image.size(), QImage::Format_RGB32);
            if (surface.pixels.isNull()) return;
            surface.pixels.fill(QColor(GetRValue(color), GetGValue(color), GetBValue(color)));
            QPainter painter(&surface.pixels);
            painter.drawImage(0, 0, image);
        } else {
            surface.pixels = std::move(image).convertToFormat(QImage::Format_RGB32);
        }
        if (surface.pixels.isNull() || stop.stop_requested()) return;
        const BOOL disable = TRUE;
        DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        UpdateWindow(window);
        GdiFlush();
        if (!owner_.load()) SetForegroundWindow(window);
        retireAfterPaint.clear();
        while (!stop.stop_requested() && !dismissed_) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        ShowWindow(window, SW_HIDE);
        if (!dismissed_) DwmFlush();
    };
    try {
        worker_ = std::jthread(std::move(render));
    } catch (const std::system_error&) {
        // Exhausted thread resources must not prevent the regular viewer opening.
        complete_ = true;
    }
}

void WindowsStartupPreview::attach(QWindow* window) {
    if (window && running()) owner_ = quintptr(window->winId());
}

void WindowsStartupPreview::finish() {
    worker_.request_stop();
    std::lock_guard lock(windowMutex_);
    if (window_ != 0) {
        PostMessageW(reinterpret_cast<HWND>(window_), kStopPreviewMessage, 0, 0);
    }
}

void WindowsStartupPreview::shutdown() {
    finish();
    if (worker_.joinable()) worker_.join();
}

} // namespace mvpview
