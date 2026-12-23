#include "qml/windows_launch_bridge.h"

#include "core/platform_path.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>

#include <qt_windows.h>
#include <sddl.h>
#include <shellapi.h>

namespace mvpview {
namespace {

constexpr int maxMessageBytes = 1024 * 1024;
constexpr int peerTimeoutMs = 5000;
constexpr int maxRetryAttempts = 5;
constexpr unsigned long retryDelayMs = 50;

HANDLE& earlyClaimMutexHandle() {
    static HANDLE handle = nullptr;
    return handle;
}

QString claimMutexName(const QString& endpoint) {
    return QStringLiteral("Local\\") + endpoint + QStringLiteral("-claim");
}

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
    QStringList normalized;
    normalized.reserve(intent.paths.size());
    for (const QString& path : intent.paths) {
        normalized.append(PlatformPath::normalizePath(path));
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("mode"), static_cast<int>(intent.mode)},
        {QStringLiteral("paths"), QJsonArray::fromStringList(normalized)},
        {QStringLiteral("requestedAtMs"), WindowsLaunchBridge::processStartMs()},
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
    QDeadlineTimer deadline(peerTimeoutMs);
    while (!socket.canReadLine() && !deadline.hasExpired()) {
        if (socket.bytesAvailable() >= maxMessageBytes ||
            !socket.waitForReadyRead(static_cast<int>(deadline.remainingTime()))) return false;
    }
    return socket.canReadLine();
}

} // namespace

qint64 WindowsLaunchBridge::processStartMs() {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        return QDateTime::currentMSecsSinceEpoch();
    const auto ticks = (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    return qint64(ticks / 10000) - 11644473600000LL;
}

QString WindowsLaunchBridge::singleShellImage() {
    // Only take the fast path for Explorer's single absolute file invocation.
    if (qEnvironmentVariableIsSet("LUMEN_VIEWER_TEST_DIRECTORY") ||
        qEnvironmentVariableIsSet("LUMEN_WORKSPACE_TEST_DIRECTORY") ||
        qEnvironmentVariableIsSet("LUMEN_FULLSCREEN_TEST_DIRECTORY")) return {};
    int count = 0;
    auto** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return {};
    QString file;
    if (count == 2 || (count == 3 && wcscmp(args[1], L"--viewer") == 0))
        file = QString::fromWCharArray(args[count - 1]);
    LocalFree(args);
    const bool isDrivePath =
        file.size() >= 3 && file.at(1) == u':' && (file.at(2) == u'/' || file.at(2) == u'\\');
    const bool isUncPath =
        file.size() >= 5 &&
        ((file.at(0) == u'\\' && file.at(1) == u'\\') ||
         (file.at(0) == u'/' && file.at(1) == u'/'));
    if (!isDrivePath && !isUncPath) return {};
    const QFileInfo info(file);
    if (!info.isFile()) return {};
    return PlatformPath::normalizePath(info.absoluteFilePath());
}

void WindowsLaunchBridge::releaseEarlyClaim() {
    HANDLE& handle = earlyClaimMutexHandle();
    if (handle) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

WindowsLaunchBridge::Result WindowsLaunchBridge::tryForward(int& argc, char** argv, const QString& path) {
    const auto name = endpointName();
    if (name.isEmpty()) return Result::Unavailable;
    const auto pipe = QStringLiteral("\\\\.\\pipe\\") + name;

    // Fast path: if an existing primary pipe is already listening, forward immediately.
    bool pipeReady = WaitNamedPipeW(reinterpret_cast<LPCWSTR>(pipe.utf16()), 1) != FALSE;
    if (!pipeReady) {
        // When Explorer spawns multiple Lumen processes concurrently (multi-select open),
        // race on a lightweight named mutex before QGuiApplication and diagnostics startup:
        // the winner immediately boots as primary, while secondary processes wait briefly
        // for the winner's pipe instead of initializing duplicate GUIs and diagnostic sessions.
        const auto claimName = claimMutexName(name);
        HANDLE claim = CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>(claimName.utf16()));
        if (!claim) return Result::Unavailable;
        if (GetLastError() != ERROR_ALREADY_EXISTS) {
            earlyClaimMutexHandle() = claim;
            return Result::Unavailable;
        }
        CloseHandle(claim);
        QDeadlineTimer waitDeadline(peerTimeoutMs);
        while (!waitDeadline.hasExpired()) {
            const DWORD slice = static_cast<DWORD>(qBound(qint64{10}, waitDeadline.remainingTime(), qint64{100}));
            if (WaitNamedPipeW(reinterpret_cast<LPCWSTR>(pipe.utf16()), slice)) {
                pipeReady = true;
                break;
            }
            // If the early claimant exited without creating a pipe, stop waiting and take over.
            HANDLE probe = OpenMutexW(SYNCHRONIZE, FALSE, reinterpret_cast<LPCWSTR>(claimName.utf16()));
            if (!probe) break;
            CloseHandle(probe);
            Sleep(15);
        }
        if (!pipeReady) return Result::Unavailable;
    }
    // QLocalSocket needs an event dispatcher, but forwarding needs no GUI,
    // settings migration, diagnostics, QML or GPU initialization.
    QCoreApplication client(argc, argv);
    // Avoid scanning the entire Qt plugin directory in the short-lived
    // sender for built-in formats. The primary validates every file again.
    const auto suffix = QFileInfo(path).suffix().toLower();
    const bool builtin = suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg") ||
                         suffix == QStringLiteral("png") || suffix == QStringLiteral("bmp");
    const auto intent = builtin ? LaunchIntent{LaunchMode::Viewer, {path}} :
                                  launchIntent(client.arguments().mid(1));
    if (!intent.valid || intent.paths != QStringList{path}) return Result::Unconfirmed;
    WindowsLaunchBridge bridge;
    return bridge.start(intent, true);
}

WindowsLaunchBridge::~WindowsLaunchBridge() {
    releaseEarlyClaim();
}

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

WindowsLaunchBridge::Result WindowsLaunchBridge::start(const LaunchIntent& intent, bool clientOnly) {
    const auto name = endpointName();
    if (name.isEmpty()) return Result::Unavailable;

    const auto message = encode(intent);
    if (message.size() > maxMessageBytes) return Result::Unavailable;

    // Windows permits multiple named-pipe listeners with the same name. Serialize
    // connection and listener creation so two shell launches cannot both become primary.
    // Retry briefly when the existing primary is shutting down ("busy" or dropped pipe)
    // so this process can cleanly take over as primary instead of dropping the open request.
    const auto mutexName = QStringLiteral("Local\\") + name;
    for (int attempt = 0; attempt < maxRetryAttempts; ++attempt) {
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
        const bool primary = !connected && !clientOnly && listen(name);
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        if (primary) {
            releaseEarlyClaim();
            return Result::Primary;
        }
        if (!connected) return Result::Unavailable;

        if (!waitForLine(socket)) {
            QThread::msleep(retryDelayMs);
            continue;
        }
        bool validPid = false;
        const auto pid = socket.readLine().trimmed().toULong(&validPid);
        if (!validPid || pid == 0) {
            QThread::msleep(retryDelayMs);
            continue;
        }
        AllowSetForegroundWindow(pid);
        if (socket.write(message) != message.size()) {
            QThread::msleep(retryDelayMs);
            continue;
        }
        socket.flush();
        if (!waitForLine(socket)) {
            QThread::msleep(retryDelayMs);
            continue;
        }
        const QByteArray reply = socket.readLine();
        if (reply == "ok\n") return Result::Forwarded;
        if (reply == "busy\n") {
            QThread::msleep(retryDelayMs);
            continue;
        }
        return Result::Unconfirmed;
    }
    return Result::Unconfirmed;
}

} // namespace mvpview
