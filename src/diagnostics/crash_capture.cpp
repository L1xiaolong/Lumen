#include "diagnostics/crash_capture.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <atomic>
#include <exception>
#include <map>
#include <csignal>
#ifndef MVPVIEW_HAS_CRASHPAD
#define MVPVIEW_HAS_CRASHPAD 0
#endif

#ifdef Q_OS_WIN
#include "core/platform_path.h"
#include "diagnostics/crash_shared_win.h"
#elif defined(Q_OS_MACOS) && MVPVIEW_HAS_CRASHPAD
#include <client/crashpad_client.h>
#include <client/crash_report_database.h>
#include <client/settings.h>
#include <base/files/file_path.h>
#include <mach-o/dyld.h>
#endif
namespace mvpview::diagnostics {
#ifdef Q_OS_WIN
namespace {
std::atomic<CrashShared*> shared{nullptr};
std::atomic<HANDLE> requestEvent{nullptr};
std::atomic<HANDLE> doneEvent{nullptr};
volatile LONG crashingThreadId = 0;
LONG WINAPI capture(EXCEPTION_POINTERS* exception) {
    CrashShared* current = shared.load(std::memory_order_acquire);
    if (!current || !exception || !exception->ExceptionRecord || !exception->ContextRecord)
        return EXCEPTION_CONTINUE_SEARCH;
    const DWORD tid = GetCurrentThreadId();
    const DWORD owner = static_cast<DWORD>(
        InterlockedCompareExchange(&crashingThreadId, static_cast<LONG>(tid), 0));
    HANDLE doneHandle = doneEvent.load(std::memory_order_acquire);
    if (owner != 0) {
        if (owner == tid) return EXCEPTION_CONTINUE_SEARCH;
        // Another thread is writing the minidump; wait for completion instead of
        // letting the OS terminate the process mid-capture.
        if (doneHandle) WaitForSingleObject(doneHandle, 10000);
        return EXCEPTION_EXECUTE_HANDLER;
    }
    current->threadId = tid;
    current->exception = *exception->ExceptionRecord;
    current->exception.ExceptionRecord = nullptr;
    current->context = *exception->ContextRecord;
    MemoryBarrier();
    if (HANDLE reqHandle = requestEvent.load(std::memory_order_acquire)) SetEvent(reqHandle);
    if (doneHandle) WaitForSingleObject(doneHandle, 10000);
    return EXCEPTION_EXECUTE_HANDLER;
}
void fatalSignal(int signal) {
    CONTEXT context{}; RtlCaptureContext(&context);
    EXCEPTION_RECORD record{};
    record.ExceptionCode = signal == SIGABRT ? 0xE0000001 : 0xC0000005;
#if defined(_M_ARM64) || defined(__aarch64__)
    record.ExceptionAddress = reinterpret_cast<void*>(context.Pc);
#elif defined(_M_X64) || defined(__x86_64__)
    record.ExceptionAddress = reinterpret_cast<void*>(context.Rip);
#elif defined(_M_IX86) || defined(__i386__)
    record.ExceptionAddress = reinterpret_cast<void*>(context.Eip);
#else
    record.ExceptionAddress = nullptr;
#endif
    EXCEPTION_POINTERS exception{&record, &context}; capture(&exception);
    TerminateProcess(GetCurrentProcess(), record.ExceptionCode);
}
void terminateHandler() { fatalSignal(SIGABRT); }
}
struct CrashCapture::Impl {
    HANDLE mapping = nullptr, request = nullptr, done = nullptr, ready = nullptr, process = nullptr;
    CrashShared* data = nullptr;
    LPTOP_LEVEL_EXCEPTION_FILTER previous = nullptr;
    std::terminate_handler terminate = nullptr;
    using SignalHandler = void (*)(int);
    SignalHandler abortHandler = SIG_DFL;
    bool installed = false;
    void reset(bool terminateHelper = false) {
        if (installed) {
            SetUnhandledExceptionFilter(previous);
            std::set_terminate(terminate);
            std::signal(SIGABRT, abortHandler);
            installed = false;
        }
        if (shared.load(std::memory_order_acquire) == data) {
            shared.store(nullptr, std::memory_order_release);
            requestEvent.store(nullptr, std::memory_order_release);
            doneEvent.store(nullptr, std::memory_order_release);
        }
        if (data) {
            data->shutdown = 1;
            if (request) SetEvent(request);
        }
        if (process) {
            if (WaitForSingleObject(process, terminateHelper ? 500 : 2000) == WAIT_TIMEOUT && terminateHelper) {
                TerminateProcess(process, 1);
                WaitForSingleObject(process, 1000);
            }
            CloseHandle(process);
            process = nullptr;
        }
        if (data) {
            UnmapViewOfFile(data);
            data = nullptr;
        }
        for (HANDLE* h : {&mapping, &request, &done, &ready}) {
            if (*h) {
                CloseHandle(*h);
                *h = nullptr;
            }
        }
    }
    ~Impl() { reset(false); }
};
#elif defined(Q_OS_MACOS) && MVPVIEW_HAS_CRASHPAD
struct CrashCapture::Impl {
    crashpad::CrashpadClient client;
    std::atomic<bool> started{false};
};
#else
struct CrashCapture::Impl {};
#endif
void captureFatalMessage() {
#ifdef Q_OS_WIN
    // Qt may use fast-fail after returning from its message handler, bypassing SEH/SIGABRT.
    if (shared.load(std::memory_order_acquire)) fatalSignal(SIGABRT);
#endif
}
CrashCapture::CrashCapture() : impl_(std::make_unique<Impl>()) {}
CrashCapture::~CrashCapture() = default;
QString CrashCapture::start(const QString& directory, const QString& executableDirectory, const QString& session) {
#ifdef Q_OS_WIN
    Q_UNUSED(session);
    auto& d = *impl_;
    QString bin = executableDirectory;
    if (bin.isEmpty()) {
        wchar_t path[32768]{}; const DWORD count = GetModuleFileNameW(nullptr, path, 32768);
        bin = QFileInfo(QString::fromWCharArray(path, static_cast<int>(count))).absolutePath();
    }
    const auto executable = QDir::toNativeSeparators(bin + QStringLiteral("/mvpview_crash_handler.exe"));
    d.reset(true);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    d.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(CrashShared), nullptr);
    d.request = CreateEventW(&sa, FALSE, FALSE, nullptr);
    d.done = CreateEventW(&sa, TRUE, FALSE, nullptr);
    d.ready = CreateEventW(&sa, TRUE, FALSE, nullptr);
    HANDLE parentProcess = nullptr;
    const bool duplicated = DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(),
        &parentProcess, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, TRUE, 0) != FALSE;
    if (!d.mapping || !d.request || !d.done || !d.ready || !duplicated || !parentProcess) {
        if (parentProcess) CloseHandle(parentProcess);
        d.reset(false);
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot allocate crash handler IPC"));
    }
    d.data = static_cast<CrashShared*>(MapViewOfFile(d.mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CrashShared)));
    if (!d.data) {
        CloseHandle(parentProcess);
        d.reset(false);
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot map crash handler IPC"));
    }
    *d.data = {}; d.data->processId = GetCurrentProcessId();
    QString command = QStringLiteral("\"%1\" %2 %3 %4 %5 %6 \"%7\"").arg(executable)
        .arg(reinterpret_cast<quintptr>(d.mapping)).arg(reinterpret_cast<quintptr>(d.request))
        .arg(reinterpret_cast<quintptr>(d.done)).arg(reinterpret_cast<quintptr>(d.ready))
        .arg(reinterpret_cast<quintptr>(parentProcess))
        .arg(PlatformPath::toWin32LongPath(directory + QStringLiteral("/crash.dmp")));
    auto wide = command.toStdWString();
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup); PROCESS_INFORMATION pi{};
    SIZE_T attributeBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
    QByteArray attributes(static_cast<qsizetype>(attributeBytes), '\0');
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes)) {
        CloseHandle(parentProcess);
        d.reset(false);
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot initialize crash helper handle list"));
    }
    HANDLE inherited[]{d.mapping, d.request, d.done, d.ready, parentProcess};
    const bool attributesReady = UpdateProcThreadAttribute(startup.lpAttributeList, 0,
        PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) != FALSE;
    const bool created = attributesReady && CreateProcessW(reinterpret_cast<LPCWSTR>(executable.utf16()),
        wide.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
        nullptr, nullptr, &startup.StartupInfo, &pi);
    const DWORD startError = GetLastError();
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    // Immediately strip HANDLE_FLAG_INHERIT so unrelated child processes never inherit crash IPC handles.
    for (HANDLE h : {d.mapping, d.request, d.done, d.ready}) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    CloseHandle(parentProcess);
    if (!created) {
        d.reset(false);
        return QCoreApplication::translate("mvpview::DiagnosticsController", "Crash helper could not start (error %1)").arg(startError);
    }
    d.process = pi.hProcess; CloseHandle(pi.hThread);
    if (WaitForSingleObject(d.ready, 5000) != WAIT_OBJECT_0 || d.data->result != ERROR_SUCCESS) {
        d.reset(true);
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Crash helper failed to initialize"));
    }
    shared.store(d.data, std::memory_order_release);
    requestEvent.store(d.request, std::memory_order_release);
    doneEvent.store(d.done, std::memory_order_release);
    crashingThreadId = 0;
    d.previous = SetUnhandledExceptionFilter(capture);
    d.terminate = std::set_terminate(terminateHandler);
    d.abortHandler = std::signal(SIGABRT, fatalSignal);
    d.installed = true;
    return {};
#elif defined(Q_OS_MACOS) && MVPVIEW_HAS_CRASHPAD
    QString bin = executableDirectory;
    if (bin.isEmpty()) {
        uint32_t size = 0; _NSGetExecutablePath(nullptr, &size);
        QByteArray path(static_cast<qsizetype>(size), '\0');
        if (_NSGetExecutablePath(path.data(), &size) != 0)
            return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot resolve crash handler path"));
        bin = QFileInfo(QString::fromUtf8(path.constData())).absolutePath();
    }
    const base::FilePath database(directory.toStdString() + "/crashpad");
    auto db = crashpad::CrashReportDatabase::Initialize(database);
    if (!db || !db->GetSettings()->SetUploadsEnabled(false))
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Cannot initialize local crash database"));
    const base::FilePath handler((bin + QStringLiteral("/../Helpers/crashpad_handler")).toStdString());
    std::map<std::string, std::string> annotations{{"session", session.toStdString()},
        {"version", MVPVIEW_PROJECT_VERSION}, {"build", MVPVIEW_BUILD_ID}};
    if (!impl_->client.StartHandler(handler, database, database, "", annotations,
                                   {"--no-rate-limit"}, true, false))
        return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Crashpad helper failed to initialize"));
    impl_->started.store(true, std::memory_order_release);
    return {};
#else
    Q_UNUSED(directory); Q_UNUSED(executableDirectory); Q_UNUSED(session);
    return QStringLiteral(QT_TRANSLATE_NOOP("mvpview::DiagnosticsController", "Crash capture is unavailable in this platform or build"));
#endif
}
bool CrashCapture::alive() const {
#if defined(Q_OS_WIN)
    auto& d = *impl_;
    return d.installed && d.process != nullptr && WaitForSingleObject(d.process, 0) == WAIT_TIMEOUT;
#elif defined(Q_OS_MACOS) && MVPVIEW_HAS_CRASHPAD
    return impl_->started.load(std::memory_order_acquire);
#else
    return false;
#endif
}
}
