#include "diagnostics/diagnostics.h"
#include "diagnostics/crash_capture.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSysInfo>
#include <QThread>
#include <QTimeZone>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <cstring>
#include <utility>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <thread>

namespace mvpview::diagnostics {
Q_LOGGING_CATEGORY(startup, "isp.startup")
Q_LOGGING_CATEGORY(browse, "isp.browse")
Q_LOGGING_CATEGORY(decode, "isp.decode")
Q_LOGGING_CATEGORY(render, "isp.render")
Q_LOGGING_CATEGORY(files, "isp.files")
Q_LOGGING_CATEGORY(settings, "isp.settings")
Q_LOGGING_CATEGORY(updates, "isp.updates")
namespace {
std::shared_mutex globalMutex;
Service* current = nullptr;
std::atomic<QtMessageHandler> oldHandler{nullptr};
thread_local bool handling = false;
constexpr int slotSize = 2048, slotCount = 128;
QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
QByteArray json(const QJsonObject& obj) { return QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n'; }
bool save(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
bool saveSnapshot(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
        return false;
    file.close();
    return file.error() == QFileDevice::NoError;
}
QJsonObject readObject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
QStringList regularFiles(const QString& dir) {
    QStringList result;
    QDirIterator it(dir, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto path = it.next();
        // Do not follow directory symlinks, nor export arbitrary files.
        result.append(path);
    }
    return result;
}
bool validDump(const QString& path) {
    if (!path.endsWith(QStringLiteral(".dmp"))) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 32) return false;
    const QByteArray header = file.read(32);
    if (header.size() != 32 || !header.startsWith("MDMP")) return false;
    const quint32 count = qFromLittleEndian<quint32>(header.constData() + 8);
    const quint32 directory = qFromLittleEndian<quint32>(header.constData() + 12);
    if (count == 0 || count > 1024 || quint64(directory) + quint64(count) * 12 > quint64(file.size())) return false;
    if (!file.seek(directory)) return false;
    bool exception = false, modules = false;
    for (quint32 i = 0; i < count; ++i) {
        const QByteArray entry = file.read(12);
        if (entry.size() != 12) return false;
        const quint32 type = qFromLittleEndian<quint32>(entry.constData());
        const quint32 size = qFromLittleEndian<quint32>(entry.constData() + 4);
        const quint32 rva = qFromLittleEndian<quint32>(entry.constData() + 8);
        if (quint64(rva) + size > quint64(file.size())) return false;
        exception |= type == 6 && size >= 168; modules |= type == 4 && size >= 4;
    }
    return exception && modules;
}
bool hasDump(const QString& dir) {
    for (const auto& path : regularFiles(dir)) if (validDump(path)) return true;
    return false;
}
QJsonObject dumpSummaryFromFiles(const QStringList& paths, QSet<QString>* validDumpPaths = nullptr) {
    QJsonObject firstSummary;
    for (const auto& path : paths) {
        if (!validDump(path)) continue;
        if (validDumpPaths) validDumpPaths->insert(path);
        if (!firstSummary.isEmpty()) continue;
        QFile file(path); if (!file.open(QIODevice::ReadOnly)) continue;
        const auto header = file.read(32);
        if (header.size() != 32) continue;
        QJsonObject result{{"captured", QDateTime::fromSecsSinceEpoch(qFromLittleEndian<quint32>(header.constData() + 20), QTimeZone::UTC).toString(Qt::ISODateWithMs)}};
        const quint32 count = qFromLittleEndian<quint32>(header.constData() + 8);
        const quint32 directory = qFromLittleEndian<quint32>(header.constData() + 12);
        bool ok = true;
        for (quint32 i = 0; i < count; ++i) {
            if (!file.seek(qint64(directory) + qint64(i) * 12)) { ok = false; break; }
            const auto entry = file.read(12);
            if (entry.size() != 12) { ok = false; break; }
            if (qFromLittleEndian<quint32>(entry.constData()) != 6) continue;
            if (!file.seek(qFromLittleEndian<quint32>(entry.constData() + 8))) { ok = false; break; }
            const auto exception = file.read(32);
            if (exception.size() != 32) { ok = false; break; }
            result.insert(QStringLiteral("thread"), qint64(qFromLittleEndian<quint32>(exception.constData())));
            result.insert(QStringLiteral("exceptionCode"), QString::number(qFromLittleEndian<quint32>(exception.constData() + 8), 16));
        }
        if (ok) firstSummary = std::move(result);
        if (!validDumpPaths && !firstSummary.isEmpty()) break;
    }
    return firstSummary;
}
QJsonObject dumpSummary(const QString& dir) {
    return dumpSummaryFromFiles(regularFiles(dir));
}
qint64 sizeOf(const QString& dir) {
    qint64 total = 0;
    for (const auto& path : regularFiles(dir)) total += QFileInfo(path).size();
    return total;
}
bool sessionName(const QString& name) {
    static const QRegularExpression re(QStringLiteral("^[0-9]{8}T[0-9]{9}-[a-f0-9-]{36}$"));
    return re.match(name).hasMatch();
}
void messageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& message) {
    if (handling) return;
    handling = true;
    Level level = Level::Info;
    switch (type) {
    case QtDebugMsg: level = Level::Debug; break;
    case QtWarningMsg: level = Level::Warning; break;
    case QtCriticalMsg: level = Level::Error; break;
    case QtFatalMsg: level = Level::Fatal; break;
    case QtInfoMsg: break;
    }
    {
        std::shared_lock lock(globalMutex);
        if (current) {
            current->record(level, ctx.category ? ctx.category : "qt", QStringLiteral("qt.message"),
                            {{QStringLiteral("message"), redact(message)}}, level >= Level::Warning);
            if (type == QtFatalMsg) current->flush(500);
        }
    }
    // Preserve debugger/console output; the previous handler is never invoked under our locks.
    if (const auto previous = oldHandler.load(std::memory_order_acquire))
        previous(type, ctx, message);
    handling = false;
    if (type == QtFatalMsg) captureFatalMessage();
}
}
QString levelName(Level level) {
    return QString::fromLatin1(std::array{"Debug", "Info", "Warning", "Error", "Fatal"}[static_cast<size_t>(level)]);
}
Level parseLevel(const QString& name) {
    for (int i = 0; i < 5; ++i) if (levelName(static_cast<Level>(i)) == name) return static_cast<Level>(i);
    return Level::Info;
}
QString operationId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString redact(QString text) {
    // Most structured values are UUIDs, file hashes and enum labels. Avoid the regex engine
    // on these hot-path values while retaining identical filtering for paths/URLs/emails/secrets.
    if (!text.contains(QLatin1Char('/')) && !text.contains(QLatin1Char('\\'))
        && !text.contains(QLatin1Char(':')) && !text.contains(QLatin1Char('='))
        && !text.contains(QLatin1Char('@')) && !text.contains(QLatin1Char(' '))
        && !text.contains(QLatin1Char('\t'))) return text.left(4096);
    // Unstructured external diagnostics are best-effort sanitized; structured events never use paths.
    static const QRegularExpression url(QStringLiteral(R"(\b[a-zA-Z][a-zA-Z0-9+.-]*://[^\s<>"']+)"));
    static const QRegularExpression email(QStringLiteral(R"(\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b)"));
    static const QRegularExpression bearer(QStringLiteral(R"((?i)\bbearer\s+[A-Za-z0-9._~+/=-]+)"));
    static const QRegularExpression secret(QStringLiteral(R"((?i)\b(token|authorization|password|passwd|secret|api[_-]?key|access[_-]?key|cookie)\s*[:=]\s*\S+)"));
    static const QRegularExpression quotedWinPath(QStringLiteral(R"((?<=["'])(?:[a-zA-Z]:[\\/]|\\\\)[^"'<>\r\n]+(?=["']))"));
    static const QRegularExpression quotedUnixPath(QStringLiteral(R"((?<=["'])/(?:[^"'<>\r\n]+)(?=["']))"));
    static const QRegularExpression winPath(QStringLiteral(
        R"((?:[a-zA-Z]:[\\/]|\\\\)(?:(?:[^\s"'<>:;/\\]++(?:[ \t]+(?![/\\])[^\s"'<>:;/\\]++)*+)[/\\])*+(?:(?:[^\s"'<>:;/\\]+(?:[ \t]+(?![/\\])[^\s"'<>:;/\\]+){0,6}?)\.[A-Za-z0-9]{1,8}(?=$|[\s:,;)\]])|[^\s"'<>:;,()\[\]/\\]++))"));
    static const QRegularExpression unixPath(QStringLiteral(
        R"((?<!\w)/(?:(?:[^\s"'<>:;/\\]++(?:[ \t]+(?![/\\])[^\s"'<>:;/\\]++)*+)/)*+(?:(?:[^\s"'<>:;/\\]+(?:[ \t]+(?![/\\])[^\s"'<>:;/\\]+){0,6}?)\.[A-Za-z0-9]{1,8}(?=$|[\s:,;)\]])|[^\s"'<>:;,()\[\]/\\]++))"));
    text.replace(url, QStringLiteral("<url>"));
    text.replace(email, QStringLiteral("<email>"));
    text.replace(bearer, QStringLiteral("<secret>"));
    text.replace(secret, QStringLiteral("<secret>"));
    text.replace(quotedWinPath, QStringLiteral("<path>"));
    text.replace(quotedUnixPath, QStringLiteral("<path>"));
    text.replace(winPath, QStringLiteral("<path>"));
    text.replace(unixPath, QStringLiteral("<path>"));
    return text.left(4096);
}
// Structured contexts must not leak paths, URLs, credentials or image data, even when a caller
// nests them inside an array or object; trusting every caller to use fileId() was not enough.
// Only the first levels are retained: support diagnostics never need deep or unbounded values.
constexpr int kMaximumContextDepth = 3;
constexpr qsizetype kMaximumContextItems = 32;
QJsonValue sanitized(const QJsonValue& value, int depth) {
    if (value.isString()) {
        return QJsonValue(redact(value.toString()));
    }
    if (value.isArray()) {
        if (depth >= kMaximumContextDepth) {
            return QJsonValue(QStringLiteral("<truncated>"));
        }
        const QJsonArray source = value.toArray();
        QJsonArray result;
        for (qsizetype index = 0; index < source.size() && index < kMaximumContextItems; ++index) {
            result.append(sanitized(source.at(index), depth + 1));
        }
        if (source.size() > kMaximumContextItems) {
            result.append(QStringLiteral("<%1 more>").arg(source.size() - kMaximumContextItems));
        }
        return result;
    }
    if (value.isObject()) {
        if (depth >= kMaximumContextDepth) {
            return QJsonValue(QStringLiteral("<truncated>"));
        }
        const QJsonObject source = value.toObject();
        QJsonObject result;
        for (auto it = source.constBegin(); it != source.constEnd(); ++it) {
            result.insert(it.key(), sanitized(it.value(), depth + 1));
        }
        return result;
    }
    return value;
}
struct Service::Impl {
    Options options;
    QString id, dir, previous, error, crashStatus = QStringLiteral("disabled");
    QStringList skipped; // sessions the last snapshot could not read, guarded by statusMutex
    std::unique_ptr<QLockFile> sessionLock;
    CrashCapture crash;
    std::atomic<bool> enabled;
    std::atomic<Level> level;
    std::mutex queueMutex, ioMutex, statusMutex, crumbMutex, crashMutex;
    std::condition_variable wake, drained;
    struct Entry { Level level; QByteArray bytes; };
    std::deque<Entry> queue;
    bool stopping = false, urgent = false, storageInitialized = false;
    quint64 accepted = 0, completed = 0, dropped = 0;
    std::thread worker, crashStartWorker;
    QFile log, crumbs;
    QByteArray memoryCrumbs;
    uchar* mapped = nullptr;
    int slot = 0, part = 0;
    quint64 crumbSequence = 0;
    QHash<QString, QPair<qint64, quint64>> repeated;
    explicit Impl(Options o) : options(std::move(o)), enabled(options.loggingEnabled), level(options.level) {}
    void fail(const QString& message) { std::lock_guard guard(statusMutex); error = message; }
    // Must be called with ioMutex held. Defers all filesystem I/O (directory creation,
    // lock file, session metadata, and 256 KiB breadcrumb mmap) off the startup critical path.
    void ensureStorageInitialized(bool forceSession = false) {
        if (storageInitialized) return;
        const bool needSession = forceSession || enabled.load() || options.crashEnabled;
        if (!needSession) return;
        if (!QDir().mkpath(dir)) fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot create diagnostics directory")));
        QFile::setPermissions(options.root, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        sessionLock = std::make_unique<QLockFile>(dir + QStringLiteral("/active.lock"));
        sessionLock->setStaleLockTime(0);
        if (!sessionLock->tryLock()) fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot lock diagnostics session")));
        const QString sessionPath = dir + QStringLiteral("/session.json");
        if (!save(sessionPath, json({{"session", id}, {"started", now()},
                  {"version", MVPVIEW_PROJECT_VERSION}, {"build", MVPVIEW_BUILD_ID},
                  {"os", QSysInfo::prettyProductName()}, {"architecture", QSysInfo::currentCpuArchitecture()},
                  {"qt", QT_VERSION_STR}}))) {
            fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot save diagnostic session")));
        }
        QFile::setPermissions(sessionPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (options.crashEnabled && !mapped) {
            crumbs.setFileName(dir + QStringLiteral("/breadcrumbs.bin"));
            if (crumbs.open(QIODevice::ReadWrite) && crumbs.resize(slotSize * slotCount)) {
                uchar* newMap = crumbs.map(0, slotSize * slotCount);
                if (newMap) {
                    std::lock_guard crumbLock(crumbMutex);
                    if (memoryCrumbs.size() == slotSize * slotCount) {
                        std::memcpy(newMap, memoryCrumbs.constData(), static_cast<size_t>(memoryCrumbs.size()));
                    } else {
                        std::memset(newMap, 0, static_cast<size_t>(slotSize * slotCount));
                    }
                    mapped = newMap;
                    memoryCrumbs.clear();
                    memoryCrumbs.squeeze();
                }
            }
            if (!mapped) fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot initialize crash breadcrumbs")));
        }
        storageInitialized = true;
    }
    bool openLog() {
        ensureStorageInitialized(true);
        log.setFileName(dir + QStringLiteral("/log-%1.jsonl").arg(part++, 4, 10, QLatin1Char('0')));
        if (!log.open(QIODevice::WriteOnly | QIODevice::Append)) { fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot write diagnostic log"))); return false; }
        QFile::setPermissions(log.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        return true;
    }
    void write(const QByteArray& bytes) {
        if (!log.isOpen() && !openLog()) return;
        if (log.size() > 0 && log.size() + bytes.size() > options.rotationBytes) {
            log.close();
            if (!openLog()) return;
            // Active sessions must also be bounded, without removing their open file.
            auto parts = QDir(dir).entryInfoList({QStringLiteral("log-*.jsonl")}, QDir::Files, QDir::Name);
            qint64 total = 0;
            for (const auto& p : parts) total += p.size();
            for (const auto& p : parts) {
                if (total <= limits::sessionLogBytes || p.absoluteFilePath() == log.fileName()) break;
                if (QFile::remove(p.absoluteFilePath())) total -= p.size();
            }
        }
        if (log.write(bytes) != bytes.size()) fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Diagnostic log write failed (disk full or unavailable)")));
    }
    void run() {
        bool firstWait = true;
        for (;;) {
            std::deque<Entry> batch;
            quint64 watermark = 0, lost = 0;
            {
                std::unique_lock lock(queueMutex);
                const auto waitMs = firstWait ? std::chrono::milliseconds(500) : std::chrono::milliseconds(250);
                firstWait = false;
                wake.wait_for(lock, waitMs, [&] { return stopping || urgent; });
                batch.swap(queue); watermark = accepted; lost = std::exchange(dropped, 0); urgent = false;
                if (stopping && batch.empty() && lost == 0) break;
            }
            {
                std::lock_guard lock(ioMutex);
                if (!batch.empty() || lost || options.crashEnabled || enabled.load()) {
                    ensureStorageInitialized();
                }
                for (const auto& entry : batch) write(entry.bytes);
                if (lost) write(json({{"timestamp", now()}, {"level", "Warning"}, {"category", "isp.startup"},
                                     {"session", id}, {"event", "log.dropped"}, {"count", static_cast<double>(lost)}}));
                if (log.isOpen() && !log.flush()) fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Diagnostic log flush failed")));
            }
            { std::lock_guard lock(queueMutex); completed = watermark; }
            drained.notify_all();
        }
        { std::lock_guard lock(ioMutex); if (log.isOpen()) { log.flush(); log.close(); } }
        drained.notify_all();
    }
};
Service::Service(Options options) : impl_(std::make_unique<Impl>(std::move(options))) {
    auto& d = *impl_;
    d.id = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz")) + QLatin1Char('-') + operationId();
    d.dir = QDir(d.options.root).absoluteFilePath(d.id);
    // Keep startup disk-free: buffer crash breadcrumbs in memory until the background worker
    // materializes the session directory and mmap (~500 ms after launch or on first flush).
    if (d.options.crashEnabled) {
        d.memoryCrumbs.fill('\0', slotSize * slotCount);
    }
    d.worker = std::thread([&d] { d.run(); });
    // DiagnosticsController schedules maintenance on its owned background worker.
    std::unique_lock lock(globalMutex);
    current = this;
    oldHandler.store(qInstallMessageHandler(messageHandler), std::memory_order_release);
}
Service::~Service() {
    {
        std::unique_lock lock(globalMutex);
        qInstallMessageHandler(oldHandler.load(std::memory_order_acquire));
        current = nullptr;
    }
    auto& d = *impl_;
    if (d.crashStartWorker.joinable()) d.crashStartWorker.join();
    { std::lock_guard lock(d.queueMutex); d.stopping = true; }
    d.wake.notify_one();
    d.worker.join();
    if (d.mapped) d.crumbs.unmap(d.mapped);
}
void Service::configure(bool enabled, Level level) {
    auto& d = *impl_;
    d.level.store(level); d.enabled.store(enabled);
    if (enabled) {
        std::lock_guard lock(d.ioMutex);
        d.ensureStorageInitialized(true);
    }
}
void Service::record(Level level, const char* category, const QString& name, const QJsonObject& context, bool breadcrumb) {
    auto& d = *impl_;
    const bool persist = d.enabled.load() && level >= d.level.load();
    if (!persist && !(breadcrumb && d.options.crashEnabled)) return;
    QJsonObject safe;
    for (auto it = context.constBegin(); it != context.constEnd(); ++it)
        safe.insert(it.key(), sanitized(it.value(), 0));
    QJsonObject obj{{"timestamp", now()}, {"level", levelName(level)}, {"category", QString::fromLatin1(category)},
                    {"session", d.id}, {"pid", QCoreApplication::applicationPid()},
                    {"thread", QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()), 16)},
                    {"event", name}, {"context", safe}};
    if (breadcrumb && d.options.crashEnabled) {
        std::lock_guard lock(d.crumbMutex);
        uchar* ringBase = d.mapped ? d.mapped
            : (d.memoryCrumbs.size() == slotSize * slotCount
                ? reinterpret_cast<uchar*>(d.memoryCrumbs.data()) : nullptr);
        if (ringBase) {
            obj.insert(QStringLiteral("sequence"), static_cast<double>(++d.crumbSequence));
            QByteArray bytes = json(obj);
            if (bytes.size() >= slotSize) {
                obj.insert(QStringLiteral("context"), QJsonObject{{"truncated", true}}); bytes = json(obj);
            }
            auto* slot = ringBase + (d.slot++ % slotCount) * slotSize;
            memset(slot, 0, slotSize);
            memcpy(slot, bytes.constData(), static_cast<size_t>(qMin(bytes.size(), qsizetype(slotSize - 1))));
        }
    }
    if (!persist) return;
    std::lock_guard lock(d.queueMutex);
    // Bound both the dedup table and queue. Dedup uses event/category, not sensitive message text.
    if (level >= Level::Warning && level != Level::Fatal) {
        const QByteArray detail = json({{"message", safe.value("message")}, {"reason", safe.value("reason")}, {"resource", safe.value("resource")}});
        const QString key = QString::fromLatin1(category) + QLatin1Char(':') + name + levelName(level)
                            + QString::fromLatin1(QCryptographicHash::hash(detail, QCryptographicHash::Sha256).toHex());
        const qint64 time = QDateTime::currentMSecsSinceEpoch();
        auto it = d.repeated.find(key);
        if (it != d.repeated.end() && time - it->first < 1000) { ++it->second; ++d.dropped; return; }
        if (it != d.repeated.end()) obj.insert(QStringLiteral("suppressed"), static_cast<double>(it->second));
        if (d.repeated.size() >= 128) d.repeated.clear();
        d.repeated.insert(key, {time, 0});
    }
    if (d.queue.size() >= d.options.queueCapacity) {
        auto low = std::find_if(d.queue.begin(), d.queue.end(), [level](const auto& e) { return e.level < level; });
        ++d.dropped;
        if (low == d.queue.end()) return;
        d.queue.erase(low);
    }
    QByteArray bytes = json(obj);
    if (bytes.size() > 16384) { obj.insert(QStringLiteral("context"), QJsonObject{{"truncated", true}}); bytes = json(obj); }
    d.queue.push_back({level, bytes}); ++d.accepted;
    if (level >= Level::Error) { d.urgent = true; d.wake.notify_one(); }
}
bool Service::flush(int timeoutMs) {
    auto& d = *impl_;
    std::unique_lock lock(d.queueMutex);
    const quint64 target = d.accepted;
    d.urgent = true; d.wake.notify_one();
    return d.drained.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return d.completed >= target; });
}
void Service::markCleanExit() {
    record(Level::Info, "isp.startup", QStringLiteral("application.exit"), {}, true);
    flush();
    std::lock_guard lock(impl_->ioMutex);
    if (impl_->sessionLock && !save(impl_->dir + QStringLiteral("/closed.json"), json({{"ended", now()}})))
        impl_->fail(QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot save clean shutdown marker")));
}
void Service::startCrashCapture(const QString& executableDirectory) {
    auto& d = *impl_;
    if (!d.options.crashEnabled) return;
    {
        std::lock_guard lock(d.ioMutex);
        d.ensureStorageInitialized(true);
    }
    QString result;
    {
        std::lock_guard lock(d.crashMutex);
        result = d.crash.start(d.dir, executableDirectory, d.id);
    }
    {
        std::lock_guard lock(d.statusMutex);
        d.crashStatus = result.isEmpty() ? QStringLiteral("active") : QStringLiteral("unavailable");
    }
    if (!result.isEmpty()) d.fail(result);
}
void Service::startCrashCaptureAsync(const QString& executableDirectory, std::function<void()> onFinished) {
    auto& d = *impl_;
    if (!d.options.crashEnabled) {
        if (onFinished) onFinished();
        return;
    }
    if (d.crashStartWorker.joinable()) d.crashStartWorker.join();
    d.crashStartWorker = std::thread([this, executableDirectory, onFinished = std::move(onFinished)]() mutable {
        startCrashCapture(executableDirectory);
        if (onFinished) onFinished();
    });
}
QString Service::root() const { return impl_->options.root; }
QString Service::sessionDirectory() const { return impl_->dir; }
QString Service::error() const { std::lock_guard lock(impl_->statusMutex); return impl_->error; }
QString Service::crashStatus() const {
    auto& d = *impl_;
    std::lock_guard crashLock(d.crashMutex);
    std::lock_guard lock(d.statusMutex);
    // A helper that exited after startup must not keep reporting an active crash capture.
    if (d.crashStatus == QStringLiteral("active") && !d.crash.alive()) {
        d.crashStatus = QStringLiteral("unavailable");
        d.error = QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Crash helper stopped; restart the application"));
    }
    return d.crashStatus;
}
bool Service::crashCaptureAlive() const { return crashStatus() == QStringLiteral("active"); }
QString Service::previousExit() const {
    std::lock_guard lock(impl_->statusMutex);
    return impl_->previous;
}
bool Service::crashEnabled() const { return impl_->options.crashEnabled; }
qint64 Service::diskUsage() const { return sizeOf(root()); }
QVariantList Service::recentReports() const {
    QVariantList result;
    const auto sessions = QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::Reversed);
    for (const auto& info : sessions) {
        if (!sessionName(info.fileName())) continue;
        auto summary = dumpSummary(info.absoluteFilePath());
        if (summary.isEmpty()) continue;
        summary.insert(QStringLiteral("session"), info.fileName()); result.append(summary.toVariantMap());
        if (result.size() == 10) break;
    }
    return result;
}
QString Service::fileId(const QString& path) const {
    return QString::fromLatin1(QCryptographicHash::hash((impl_->id + path).toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}
QString Service::maintain(bool clearHistory) {
    auto& d = *impl_;
    if (!QDir(root()).exists()) return {};
    QLockFile rootLock(root() + QStringLiteral("/maintenance.lock")); rootLock.setStaleLockTime(0);
    if (!rootLock.tryLock()) return clearHistory ? QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Diagnostic files are in use; try again")) : QString{};
    auto sessions = QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::Reversed);
    qint64 normalBytes = sizeOf(d.dir), crashBytes = 0; int crashes = 0; bool failed = false;
    // maintain() may run on a worker thread; the notice decision is computed locally and only
    // published under the status lock.
    QString pendingPrevious;
    {
        std::lock_guard lock(d.statusMutex);
        pendingPrevious = d.previous;
    }
    bool checkedPrevious = !pendingPrevious.isEmpty() || clearHistory;
    for (const auto& info : sessions) {
        if (!sessionName(info.fileName()) || info.absoluteFilePath() == d.dir) continue;
        QLockFile session(info.absoluteFilePath() + QStringLiteral("/active.lock")); session.setStaleLockTime(0);
        if (!session.tryLock()) {
            if (clearHistory && session.error() != QLockFile::LockFailedError) failed = true;
            continue;
        }
        const bool crash = hasDump(info.absoluteFilePath());
        const auto meta = readObject(info.absoluteFilePath() + QStringLiteral("/session.json"));
        const auto started = QDateTime::fromString(meta.value(QStringLiteral("started")).toString(), Qt::ISODateWithMs);
        const qint64 age = started.isValid() ? started.daysTo(QDateTime::currentDateTimeUtc()) : 31;
        if (!checkedPrevious) {
            // Only the newest ended session can explain a previous-exit notice.
            checkedPrevious = true;
            if (!QFileInfo::exists(info.absoluteFilePath() + QStringLiteral("/noticed.json")) &&
                (crash || !QFileInfo::exists(info.absoluteFilePath() + QStringLiteral("/closed.json")))) {
                pendingPrevious = crash ? QStringLiteral("crash") : QStringLiteral("unclean");
                save(info.absoluteFilePath() + QStringLiteral("/noticed.json"), json({{"noticed", now()}}));
            }
        }
        const qint64 bytes = sizeOf(info.absoluteFilePath());
        bool remove = clearHistory;
        if (crash) {
            ++crashes;
            crashBytes += bytes;
            remove |= age > limits::crashRetentionDays || crashes > limits::maximumCrashSessions ||
                      crashBytes > limits::crashSessionBytes;
        } else {
            normalBytes += bytes;
            remove |= age > limits::normalRetentionDays || normalBytes > limits::sessionLogBytes;
        }
        // Unlock before deletion (Windows cannot delete the open lock), root lock prevents races with exporters.
        session.unlock();
        if (remove && !QDir(info.absoluteFilePath()).removeRecursively()) failed = true;
    }
    if (!pendingPrevious.isEmpty()) {
        std::lock_guard lock(d.statusMutex);
        if (d.previous.isEmpty()) d.previous = pendingPrevious;
    }
    return failed ? QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Some diagnostic files could not be removed")) : QString{};
}
QString Service::snapshot(const QString& destination, int days, bool includeDumps,
                          const std::function<bool()>& isCancelled) {
    auto& d = *impl_;
    const auto cancelled = [&isCancelled] { return isCancelled && isCancelled(); };
    {
        std::lock_guard lock(d.statusMutex);
        d.skipped.clear();
    }
    if (d.enabled.load() || d.options.crashEnabled) {
        std::lock_guard lock(d.ioMutex);
        d.ensureStorageInitialized();
    }
    if (!QDir(root()).exists()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "No diagnostic records are available"));
    if (!flush()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Timed out flushing diagnostics"));
    QLockFile rootLock(root() + QStringLiteral("/maintenance.lock")); rootLock.setStaleLockTime(0);
    if (!rootLock.tryLock(5000)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Diagnostics are in use; try again"));
    // Log files are copied without holding ioMutex, so the writer keeps draining during an
    // export; only the breadcrumb mapping needs its own lock and is read in one short section.
    const auto sessions = QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name);
    for (const auto& info : sessions) {
        if (cancelled()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Export cancelled"));
        if (!sessionName(info.fileName())) continue;
        const bool currentSession = info.absoluteFilePath() == d.dir;
        std::unique_ptr<QLockFile> lock;
        if (!currentSession) {
            lock = std::make_unique<QLockFile>(info.absoluteFilePath() + QStringLiteral("/active.lock"));
            lock->setStaleLockTime(0);
            if (!lock->tryLock()) {
                // Tell the exporter which sessions were left out instead of dropping them silently.
                std::lock_guard guard(d.statusMutex);
                d.skipped.append(info.fileName());
                continue;
            }
        }
        const auto cutoff = days > 0 ? QDateTime::currentDateTimeUtc().addDays(-days) : QDateTime{};
        auto paths = regularFiles(info.absoluteFilePath());
        QSet<QString> validDumpPaths;
        const auto captured = dumpSummaryFromFiles(paths, &validDumpPaths);
        const auto capturedAt = QDateTime::fromString(captured.value(QStringLiteral("captured")).toString(), Qt::ISODateWithMs);
        const bool dumpInRange = !cutoff.isValid() || (capturedAt.isValid() && capturedAt >= cutoff);
        QDateTime latest;
        for (const auto& path : paths) {
            const auto file = QFileInfo(path);
            if (file.fileName() != QStringLiteral("active.lock") && file.fileName() != QStringLiteral("noticed.json"))
                latest = qMax(latest, file.lastModified().toUTC());
        }
        if (!currentSession && cutoff.isValid() && latest < cutoff
            && !(capturedAt.isValid() && capturedAt >= cutoff)) continue;
        int partialRecords = 0;
        const QString dest = destination + QLatin1Char('/') + info.fileName();
        if (!QDir().mkpath(dest)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot create export snapshot"));
        const QDir sessionDir(info.absoluteFilePath());
        for (const auto& path : paths) {
            if (cancelled()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Export cancelled"));
            const QString name = QFileInfo(path).fileName();
            const bool dump = validDumpPaths.contains(path);
            if (name == QStringLiteral("breadcrumbs.bin")) {
                QByteArray bytes;
                if (currentSession && d.mapped) {
                    // Snapshot the live memory-mapped ring quickly, then release crumbMutex
                    // before JSON parsing, sorting, or disk I/O so logging never stalls.
                    bytes.resize(slotSize * slotCount);
                    std::lock_guard crumbLock(d.crumbMutex);
                    std::memcpy(bytes.data(), d.mapped, static_cast<size_t>(bytes.size()));
                } else {
                    QFile file(path);
                    if (!file.open(QIODevice::ReadOnly)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot read breadcrumbs"));
                    bytes = file.readAll();
                }
                QList<QJsonObject> records;
                for (int i = 0; i + slotSize <= bytes.size(); i += slotSize) {
                    QByteArray slot = bytes.mid(i, slotSize); const auto nul = slot.indexOf('\0'); if (nul >= 0) slot.truncate(nul);
                    const auto obj = QJsonDocument::fromJson(slot).object();
                    const auto time = QDateTime::fromString(obj.value(QStringLiteral("timestamp")).toString(), Qt::ISODateWithMs);
                    if (!obj.isEmpty() && (!cutoff.isValid() || time >= cutoff)) records.append(obj);
                }
                std::sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return a.value("sequence").toDouble() < b.value("sequence").toDouble(); });
                QByteArray lines; for (const auto& record : records) lines += json(record);
                if (!saveSnapshot(dest + QStringLiteral("/breadcrumbs.jsonl"), lines)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot save breadcrumbs snapshot"));
            } else if (name.startsWith(QStringLiteral("log-")) && name.endsWith(QStringLiteral(".jsonl"))) {
                QFile input(path); QFile output(dest + QLatin1Char('/') + name);
                // Rotation can remove an older part between listing and reading it.
                if (!input.open(QIODevice::ReadOnly)) continue;
                if (!output.open(QIODevice::WriteOnly)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot snapshot diagnostic log"));
                while (!input.atEnd()) {
                    const QByteArray line = input.readLine();
                    const auto object = QJsonDocument::fromJson(line).object();
                    if (object.isEmpty()) { ++partialRecords; continue; }
                    const auto time = QDateTime::fromString(object.value(QStringLiteral("timestamp")).toString(), Qt::ISODateWithMs);
                    if ((!cutoff.isValid() || time >= cutoff) && output.write(line) != line.size()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot write log snapshot"));
                }
                if (input.error() != QFileDevice::NoError || !output.flush()) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot complete log snapshot"));
                output.close();
                if (output.error() != QFileDevice::NoError) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot complete log snapshot"));
            } else if (name == QStringLiteral("session.json") || name == QStringLiteral("closed.json") || (includeDumps && dump && dumpInRange)) {
                const QString relative = sessionDir.relativeFilePath(path);
                const QString targetPath = dest + QLatin1Char('/') + relative;
                if (!QDir().mkpath(QFileInfo(targetPath).absolutePath()) ||
                    !QFile::copy(path, targetPath)) return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot copy diagnostic snapshot"));
            }
        }
        const bool crashDumpAvailable = !validDumpPaths.isEmpty();
        const auto metadata = readObject(info.absoluteFilePath() + QStringLiteral("/session.json"));
        const bool cleanExit = QFileInfo::exists(info.absoluteFilePath() + QStringLiteral("/closed.json"));
        const QByteArray summaryBytes = json({{"session", info.fileName()},
                  {"version", metadata.value(QStringLiteral("version"))},
                  {"build", metadata.value(QStringLiteral("build"))},
                  {"crashDumpAvailable", crashDumpAvailable}, {"crash", captured}, {"dumpIncluded", includeDumps && dumpInRange && !captured.isEmpty()}, {"partialLogRecordsSkipped", partialRecords},
                  {"active", currentSession && !cleanExit}, {"cleanExit", cleanExit}});
        // The snapshot is private until export finishes, so these files need no
        // atomic rename or temporary sibling for every retained session.
        if (!saveSnapshot(dest + QStringLiteral("/summary.json"), summaryBytes))
            return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot save diagnostic summary"));
    }
    return {};
}
QStringList Service::skippedSessions() const {
    std::lock_guard lock(impl_->statusMutex);
    return impl_->skipped;
}
void event(Level level, const QLoggingCategory& category, const QString& name, const QJsonObject& context, bool breadcrumb) {
    std::shared_lock lock(globalMutex);
    if (current) current->record(level, category.categoryName(), name, context, breadcrumb);
}
qint64 startupElapsedMs() {
    // main() performs the first call before any startup work, anchoring the shared timeline.
    static const QElapsedTimer clock = [] { QElapsedTimer started; started.start(); return started; }();
    return clock.elapsed();
}
QJsonObject startupContext(QJsonObject context) {
    context.insert(QStringLiteral("elapsedMs"), startupElapsedMs());
    return context;
}
QString fileId(const QString& path) {
    std::shared_lock lock(globalMutex); return current ? current->fileId(path) : QStringLiteral("untracked");
}
} // namespace mvpview::diagnostics
