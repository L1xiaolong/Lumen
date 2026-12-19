#include "qml/windows_launch_bridge.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>

#include <qt_windows.h>
#include <sddl.h>

namespace mvpview {
namespace {

constexpr int maxMessageBytes = 1024 * 1024;
constexpr int peerTimeoutMs = 5000;

QString endpointName() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD bytes = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    QByteArray data(bytes, Qt::Uninitialized);
    const bool haveUser = bytes && GetTokenInformation(token, TokenUser, data.data(), bytes, &bytes);
    CloseHandle(token);
    if (!haveUser) return {};

    LPWSTR sid = nullptr;
    const auto* user = reinterpret_cast<const TOKEN_USER*>(data.constData());
    if (!ConvertSidToStringSidW(user->User.Sid, &sid)) return {};
    const auto userId = QString::fromWCharArray(sid);
    LocalFree(sid);
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return {};
    return QStringLiteral("Lumen-launch-v1-%1-%2").arg(userId).arg(session);
}

QByteArray encode(const LaunchIntent& intent) {
    return QJsonDocument(QJsonObject{
        {QStringLiteral("mode"), static_cast<int>(intent.mode)},
        {QStringLiteral("paths"), QJsonArray::fromStringList(intent.paths)},
    }).toJson(QJsonDocument::Compact) + '\n';
}

LaunchIntent decode(const QByteArray& data) {
    const auto object = QJsonDocument::fromJson(data).object();
    const int mode = object.value(QStringLiteral("mode")).toInt(-1);
    const auto list = object.value(QStringLiteral("paths"));
    LaunchIntent invalid;
    invalid.valid = false;
    if (!list.isArray()) return invalid;
    QStringList paths;
    for (const auto& entry : list.toArray()) {
        if (!entry.isString() || entry.toString().isEmpty()) return invalid;
        paths.append(entry.toString());
    }
    switch (static_cast<LaunchMode>(mode)) {
    case LaunchMode::Viewer:
        if (!paths.isEmpty()) return {LaunchMode::Viewer, paths};
        break;
    case LaunchMode::Workspace:
        if (paths.size() <= 1) return {LaunchMode::Workspace, paths};
        break;
    case LaunchMode::Compare:
        if (paths.size() >= 2 && paths.size() <= 4) return {LaunchMode::Compare, paths};
        break;
    }
    return invalid;
}

bool waitForLine(QLocalSocket& socket) {
    QDeadlineTimer deadline(peerTimeoutMs);
    while (!socket.canReadLine() && !deadline.hasExpired()) {
        if (socket.bytesAvailable() >= maxMessageBytes ||
            !socket.waitForReadyRead(static_cast<int>(deadline.remainingTime()))) return false;
    }
    return socket.canReadLine();
}

} // namespace

WindowsLaunchBridge::WindowsLaunchBridge(QObject* parent) : QLocalServer(parent) {
    setSocketOptions(QLocalServer::UserAccessOption);
    connect(this, &QLocalServer::newConnection, this, [this] {
        while (auto* peer = nextPendingConnection()) {
            peer->setReadBufferSize(maxMessageBytes);
            peer->write(QByteArray::number(QCoreApplication::applicationPid()) + '\n');
            connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            QTimer::singleShot(peerTimeoutMs, peer, [peer] { peer->abort(); });
            connect(peer, &QLocalSocket::readyRead, peer, [this, peer] {
                if (!peer->canReadLine()) {
                    if (peer->bytesAvailable() >= maxMessageBytes) peer->abort();
                    return;
                }
                const auto intent = decode(peer->readLine());
                const bool accepted = accepting_ && intent.valid;
                peer->write(!accepting_ ? "busy\n" : accepted ? "ok\n" : "invalid\n");
                peer->flush();
                peer->disconnectFromServer();
                if (accepted) emit launchRequested(intent);
            });
        }
    });
}

WindowsLaunchBridge::Result WindowsLaunchBridge::start(const LaunchIntent& intent) {
    const auto name = endpointName();
    if (name.isEmpty()) return Result::Unavailable;

    // Windows permits multiple named-pipe listeners with the same name. Serialize
    // connection and listener creation so two shell launches cannot both become primary.
    const auto mutexName = QStringLiteral("Local\\") + name;
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>(mutexName.utf16()));
    if (!mutex) return Result::Unavailable;
    const auto lock = WaitForSingleObject(mutex, peerTimeoutMs);
    if (lock != WAIT_OBJECT_0 && lock != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return Result::Unavailable;
    }
    QLocalSocket socket;
    socket.setReadBufferSize(maxMessageBytes);
    socket.connectToServer(name);
    const bool connected = socket.state() == QLocalSocket::ConnectedState || socket.waitForConnected(1000);
    const bool primary = !connected && listen(name);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    if (primary) return Result::Primary;
    if (!connected) return Result::Unavailable;

    const auto message = encode(intent);
    if (message.size() > maxMessageBytes || !waitForLine(socket)) return Result::Unavailable;
    bool validPid = false;
    const auto pid = socket.readLine().trimmed().toULong(&validPid);
    if (!validPid || pid == 0) return Result::Unavailable;
    AllowSetForegroundWindow(pid);
    if (socket.write(message) != message.size()) return Result::Unconfirmed;
    socket.flush();
    if (!waitForLine(socket)) return Result::Unconfirmed;
    return socket.readLine() == "ok\n" ? Result::Forwarded : Result::Unconfirmed;
}

} // namespace mvpview
