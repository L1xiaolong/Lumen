#pragma once

#include "qml/launch_intent.h"

#include <QLocalServer>

namespace mvpview {

// Single-instance IPC launch bridge for Linux desktop sessions.
// Uses a per-user Unix domain socket serialized via QLockFile, with automatic
// stale-socket recovery and bounded retries during primary shutdown.
class LinuxLaunchBridge final : public QLocalServer {
    Q_OBJECT

  public:
    enum class Result { Primary, Forwarded, Unavailable, Unconfirmed };

    explicit LinuxLaunchBridge(QObject* parent = nullptr);
    Result start(const LaunchIntent& intent, bool clientOnly = false);
    void setAccepting(bool accepting) { accepting_ = accepting; }

  signals:
    void launchRequested(const mvpview::LaunchIntent& intent);

  private:
    bool accepting_ = true;
};

} // namespace mvpview
