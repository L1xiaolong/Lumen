#include "crash_shared_win.h"
#include <dbghelp.h>
#include <shellapi.h>
#include <cstdlib>
#include <cstdint>
#include <initializer_list>
using mvpview::diagnostics::CrashShared;
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0; auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc != 7) {
        if (argv) LocalFree(argv);
        return 1;
    }
    const auto handle = [&](int i) { return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(_wcstoui64(argv[i], nullptr, 10))); };
    HANDLE mapping = handle(1), request = handle(2), done = handle(3), ready = handle(4), process = handle(5);
    const auto cleanup = [&](CrashShared* view) {
        if (view) UnmapViewOfFile(view);
        for (HANDLE h : {process, ready, done, request, mapping}) {
            if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
        LocalFree(argv);
    };
    auto* shared = static_cast<CrashShared*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CrashShared)));
    if (!shared) {
        cleanup(nullptr);
        return 2;
    }
    const bool processValid = process != nullptr && process != INVALID_HANDLE_VALUE;
    shared->result = processValid ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
    SetEvent(ready);
    if (!processValid) {
        cleanup(shared);
        return 3;
    }
    HANDLE waits[]{request, process};
    if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 && !shared->shutdown) {
        HANDLE file = CreateFileW(argv[6], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            EXCEPTION_POINTERS pointers{&shared->exception, &shared->context};
            MINIDUMP_EXCEPTION_INFORMATION exception{shared->threadId, &pointers, FALSE};
            const bool ok = MiniDumpWriteDump(process, shared->processId, file,
                static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
                &exception, nullptr, nullptr) != FALSE;
            shared->result = ok ? ERROR_SUCCESS : GetLastError();
            FlushFileBuffers(file); CloseHandle(file);
            if (!ok) DeleteFileW(argv[6]);
        } else shared->result = GetLastError();
        SetEvent(done);
    }
    cleanup(shared);
    return 0;
}
