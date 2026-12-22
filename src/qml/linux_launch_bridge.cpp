#include "qml/linux_launch_bridge.h"

#include "core/platform_path.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <unistd.h>

namespace mvpview {
namespace {

constexpr int kMaxMessageBytes = 1024 * 1024;
constexpr int kPeerTimeoutMs = 5000;
constexpr int kMaxRetryAttempts = 5;
constexpr unsigned long kRetryDelayMs = 50;

QString socketDirectory() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty()) {
        dir = QDir::tempPath();
    }
    return dir;
}

QString endpointName() {
    return QDir(socketDirectory())
        .filePath(QStringLiteral("lumen-launch-v1-%1").arg(static_cast<qulonglong>(::getuid())));
}

QString lockFilePath() {
    return endpointName() + QStringLiteral(".lock");
}

QByteArray encode(const LaunchIntent& intent) {
    QStringList normalized;
    normalized.reserve(intent.paths.size());
    for (const QString& path : intent.paths) {
        normalized.append(PlatformPath::normalizePath(path));
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("mode"), static_cast<int>(intent.mode)},
        {QStringLiteral("paths"), QJsonArray::fromStringList(normalized)},
        {QStringLiteral("requestedAtMs"),
         intent.requestedAtMs > 0 ? intent.requestedAtMs : QDateTime::currentMSecsSinceEpoch()},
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
        paths.append(PlatformPath::normalizePath(entry.toString()));
    }
    switch (static_cast<LaunchMode>(mode)) {
    case LaunchMode::Viewer:
        if (!paths.isEmpty()) {
            LaunchIntent intent{LaunchMode::Viewer, paths};
            intent.requestedAtMs = object.value(QStringLiteral("requestedAtMs")).toInteger();
            return intent;
        }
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
    QDeadlineTimer deadline(kPeerTimeoutMs);
    while (!socket.canReadLine() && !deadline.hasExpired()) {
        if (socket.bytesAvailable() >= kMaxMessageBytes ||
            !socket.waitForReadyRead(static_cast<int>(deadline.remainingTime()))) {
            return false;
        }
    }
    return socket.canReadLine();
}

} // namespace

LinuxLaunchBridge::LinuxLaunchBridge(QObject* parent) : QLocalServer(parent) {
    setSocketOptions(QLocalServer::UserAccessOption);
    connect(this, &QLocalServer::newConnection, this, [this] {
        while (auto* peer = nextPendingConnection()) {
            peer->setReadBufferSize(kMaxMessageBytes);
            peer->write(QByteArray::number(QCoreApplication::applicationPid()) + '\n');
            connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            QTimer::singleShot(kPeerTimeoutMs, peer, [peer] { peer->abort(); });
            connect(peer, &QLocalSocket::readyRead, peer, [this, peer] {
                if (!peer->canReadLine()) {
                    if (peer->bytesAvailable() >= kMaxMessageBytes) peer->abort();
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

LinuxLaunchBridge::Result LinuxLaunchBridge::start(const LaunchIntent& intent, bool clientOnly) {
    const QString name = endpointName();
    if (name.isEmpty()) return Result::Unavailable;

    const QByteArray message = encode(intent);
    if (message.size() > kMaxMessageBytes) return Result::Unavailable;

    for (int attempt = 0; attempt < kMaxRetryAttempts; ++attempt) {
        QLockFile lock(lockFilePath());
        lock.setStaleLockTime(kPeerTimeoutMs);
        if (!lock.tryLock(kPeerTimeoutMs)) return Result::Unavailable;

        QLocalSocket socket;
        socket.setReadBufferSize(kMaxMessageBytes);
        socket.connectToServer(name);
        const bool connected = socket.state() == QLocalSocket::ConnectedState ||
                               socket.waitForConnected(1000);
        if (!connected) {
            if (clientOnly) {
                lock.unlock();
                return Result::Unavailable;
            }
            QLocalServer::removeServer(name);
            const bool primary = listen(name);
            lock.unlock();
            return primary ? Result::Primary : Result::Unavailable;
        }
        lock.unlock();

        if (!waitForLine(socket)) {
            QThread::msleep(kRetryDelayMs);
            continue;
        }
        bool validPid = false;
        const auto pid = socket.readLine().trimmed().toULongLong(&validPid);
        if (!validPid || pid == 0) {
            QThread::msleep(kRetryDelayMs);
            continue;
        }
        if (socket.write(message) != message.size()) {
            QThread::msleep(kRetryDelayMs);
            continue;
        }
        socket.flush();
        if (!waitForLine(socket)) {
            QThread::msleep(kRetryDelayMs);
            continue;
        }
        const QByteArray reply = socket.readLine();
        if (reply == "ok\n") return Result::Forwarded;
        if (reply == "busy\n") {
            QThread::msleep(kRetryDelayMs);
            continue;
        }
        return Result::Unconfirmed;
    }
    return Result::Unconfirmed;
}

} // namespace mvpview
