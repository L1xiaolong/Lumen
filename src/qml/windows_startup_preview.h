#pragma once

#include <QString>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>

class QWindow;

namespace mvpview {

// Short-lived, CPU-rendered first image while Qt initializes its graphics device.
// All HWND and bitmap ownership stays on the worker thread.
class WindowsStartupPreview {
public:
    void start(const QString& path);
    void guiReady() { guiReady_.store(true); }
    void attach(QWindow* window);
    void finish();
    void shutdown();
    bool dismissed() const { return dismissed_.load(); }
    int takeNavigation() { return navigation_.exchange(0); }
    bool running() const {
        return worker_.joinable() && !worker_.get_stop_token().stop_requested() &&
               (!complete_ || dismissed_);
    }

private:
    std::atomic_bool guiReady_{false};
    std::atomic_bool complete_{true};
    std::atomic_int navigation_{0};
    std::atomic_uintptr_t owner_{0};
    std::atomic_bool dismissed_{false};
    std::mutex windowMutex_;
    std::uintptr_t window_{0};
    std::jthread worker_;
};

} // namespace mvpview
