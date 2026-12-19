#pragma once

#include "qml/launch_intent.h"

#include <QLocalServer>

#include <functional>

namespace mvpview {

class WindowsLaunchBridge final : public QLocalServer {
    Q_OBJECT

public:
    enum class Result { Primary, Forwarded, Unavailable, Unconfirmed };

    explicit WindowsLaunchBridge(QObject* parent = nullptr);
    Result start(const LaunchIntent& intent);
    void setAccepting(bool accepting) { accepting_ = accepting; }

signals:
    void launchRequested(const mvpview::LaunchIntent& intent);

private:
    bool accepting_ = true;
};

} // namespace mvpview
