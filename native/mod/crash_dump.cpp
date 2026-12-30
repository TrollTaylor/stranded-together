// Round 49 (M15 G132 + M2 G13): the mod's minidump on a real crash (see crash_dump.hpp).
#include "crash_dump.hpp"

#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "log.hpp"
#include "log_rules.hpp"

#ifdef ST_BUILD_ID
#define ST_BUILD_ID_TEXT ST_BUILD_ID
#else
#define ST_BUILD_ID_TEXT "(test build)"
#endif

namespace st::crash {
namespace {

using DumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
                             PMINIDUMP_CALLBACK_INFORMATION);

DumpFn g_dump = nullptr;
std::wstring g_dir;                       // <mod>\crash (or <mod>\automation\out\crash in a hidden run)
HANDLE g_req = nullptr, g_done = nullptr;  // auto-reset events: a request for the writer, its answer
HANDLE g_thread = nullptr;                 // the writer (kept: a request checks it still runs)
std::atomic<unsigned> g_exit_faults{0};    // faults the game reported during the process exit: no dump (see OnFatal)
std::atomic<bool> g_on{false};
std::atomic<bool> g_fired{false};          // the real crash's dump: once per process
std::atomic<long> g_busy{0};               // one request at a time
std::atomic<unsigned> g_written{0}, g_tests{0};
std::atomic<bool> g_arm{false};
volatile int* volatile g_null = nullptr;
std::atomic<void (*)(const void*)> g_after{nullptr};  // SetAfterDump

// The request (filled before g_req is set, read by the writer).
EXCEPTION_POINTERS* g_ep = nullptr;
DWORD g_tid = 0;
bool g_test = false;
// The answer.
bool g_ok = false;
char g_result[400] = {};

void Prune() noexcept {
    std::vector<std::string> names;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_dir + L"\\crash-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string n;
        for (const wchar_t* p = fd.cFileName; *p; ++p) n.push_back(*p < 128 ? static_cast<char>(*p) : '?');
        names.push_back(n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const std::string& n : names)  // a dump cut off by the process end (never renamed)
        if (n.size() > 8 && n.compare(n.size() - 8, 8, ".partial") == 0) DeleteFileW((g_dir + L"\\" + std::wstring(n.begin(), n.end())).c_str());
    // keep kKeepDumps - 1 old ones when a new one is about to be written (the writer calls this first): at most kKeepDumps after it
    for (const std::string& n : logrules::DumpsToDelete(names, logrules::kKeepDumps - 1)) {
        const std::wstring base = g_dir + L"\\" + std::wstring(n.begin(), n.end());
        DeleteFileW(base.c_str());
        // its text file: crash-...-<pid>[-test].txt
        DeleteFileW((base.substr(0, base.size() - 4) + L".txt").c_str());
    }
}

// The module of `addr` and the offset in it: "ds.exe+0x1A19B30", "winhttp.dll+0x123", or the raw address.
void Where(const void* addr, char* out, std::size_t cap) noexcept {
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCWSTR>(addr), &m) &&
        m && GetModuleFileNameW(m, path, MAX_PATH)) {
        const wchar_t* leaf = std::wcsrchr(path, L'\\');
        leaf = leaf ? leaf + 1 : path;
        char narrow[64] = {};
        for (int i = 0; i < 63 && leaf[i]; ++i) narrow[i] = leaf[i] < 128 ? static_cast<char>(leaf[i]) : '?';
        std::snprintf(out, cap, "%s+0x%llX", narrow,
                      static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(addr) - reinterpret_cast<std::uintptr_t>(m)));
        return;
    }
    std::snprintf(out, cap, "0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(addr)));
}

void WriteOne() noexcept {
    g_ok = false;
    g_result[0] = 0;
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string name = logrules::DumpName(t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId(), g_test);
    const std::wstring wname(name.begin(), name.end());
    CreateDirectoryW(g_dir.c_str(), nullptr);
    Prune();
    const std::wstring path = g_dir + L"\\" + wname;
    // written as <name>.partial and renamed when complete: a writer cut off half way (the process ended) leaves no .dmp that the
    // launcher would take for a crash
    const std::wstring partial = path + L".partial";
    HANDLE f = CreateFileW(partial.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        std::snprintf(g_result, sizeof(g_result), "the file %s could not be created (error %lu)", name.c_str(), GetLastError());
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId = g_tid;
    mei.ExceptionPointers = g_ep;
    mei.ClientPointers = FALSE;
    const MINIDUMP_TYPE type = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
    const BOOL ok = g_dump(GetCurrentProcess(), GetCurrentProcessId(), f, type, g_ep ? &mei : nullptr, nullptr, nullptr);
    const DWORD err = ok ? 0 : GetLastError();
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(partial.c_str());
        std::snprintf(g_result, sizeof(g_result), "MiniDumpWriteDump failed (error 0x%08lX)", err);
        return;
    }
    if (!MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        const DWORD merr = GetLastError();
        DeleteFileW(partial.c_str());
        std::snprintf(g_result, sizeof(g_result), "the finished dump could not be renamed to %s (error %lu)", name.c_str(), merr);
        return;
    }
    // the text file next to it: what and where
    char what[200] = "no exception (a test dump)";
    if (g_ep && g_ep->ExceptionRecord) {
        const EXCEPTION_RECORD* r = g_ep->ExceptionRecord;
        char at[96];
        Where(r->ExceptionAddress, at, sizeof(at));
        std::snprintf(what, sizeof(what), "code 0x%08lX (%s) at %s, thread %lu", static_cast<unsigned long>(r->ExceptionCode),
                      logrules::CodeName(r->ExceptionCode), at, g_tid);
        if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
            std::snprintf(what + std::strlen(what), sizeof(what) - std::strlen(what), ", %s 0x%llX",
                          r->ExceptionInformation[0] == 0 ? "read" : r->ExceptionInformation[0] == 1 ? "write" : "execute",
                          static_cast<unsigned long long>(r->ExceptionInformation[1]));
    }
    const std::wstring txt = path.substr(0, path.size() - 4) + L".txt";
    HANDLE tf = CreateFileW(txt.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (tf != INVALID_HANDLE_VALUE) {
        char body[512];
        const int n = std::snprintf(body, sizeof(body),
                                    "Stranded Together %s: minidump %s\r\n%04u-%02u-%02u %02u:%02u:%02u local, pid %lu\r\n%s\r\n", ST_BUILD_ID_TEXT,
                                    name.c_str(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId(), what);
        DWORD wrote = 0;
        if (n > 0) WriteFile(tf, body, static_cast<DWORD>(n), &wrote, nullptr);
        CloseHandle(tf);
    }
    g_written.fetch_add(1);
    g_ok = true;
    std::snprintf(g_result, sizeof(g_result), "%s (%llu KB): %s", name.c_str(), static_cast<unsigned long long>(size.QuadPart >> 10), what);
}

DWORD WINAPI Writer(LPVOID) {
    for (;;) {
        if (WaitForSingleObject(g_req, INFINITE) != WAIT_OBJECT_0) return 0;
        WriteOne();
        // logged here (a healthy stack): the faulting thread may be out of stack
        if (g_ok) Log("[crash] minidump written: crash\\%s", g_result);
        else Log("[crash] minidump NOT written: %s", g_result);
        if (auto* after = g_after.load(); after && !g_test && g_ep && g_ep->ExceptionRecord) after(g_ep->ExceptionRecord->ExceptionAddress);
        SetEvent(g_done);
    }
}

// One request through the writer; false when busy or it did not answer within `wait_ms`.
bool Request(EXCEPTION_POINTERS* ep, bool test, DWORD wait_ms) noexcept {
    if (!g_on.load()) return false;
    if (!g_thread || WaitForSingleObject(g_thread, 0) != WAIT_TIMEOUT) return false;  // the writer no longer runs
    long expected = 0;
    if (!g_busy.compare_exchange_strong(expected, 1)) return false;
    g_ep = ep;
    g_tid = GetCurrentThreadId();
    g_test = test;
    ResetEvent(g_done);
    SetEvent(g_req);
    const bool answered = WaitForSingleObject(g_done, wait_ms) == WAIT_OBJECT_0;
    g_busy.store(0);
    return answered;
}

}  // namespace

void Init(const std::wstring& base_dir) noexcept {
    if (g_on.load()) return;
    g_dir = base_dir + L"\\" + std::wstring(logrules::kCrashDir, logrules::kCrashDir + sizeof(logrules::kCrashDir) - 1);
    HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_dump = dbghelp ? reinterpret_cast<DumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump")) : nullptr;
    if (!g_dump) {
        Log("[crash] minidumps OFF: dbghelp.dll's MiniDumpWriteDump was not found in System32 (error %lu)", GetLastError());
        return;
    }
    g_req = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE th = g_req && g_done ? CreateThread(nullptr, 256 * 1024, &Writer, nullptr, 0, nullptr) : nullptr;
    if (!th) {
        Log("[crash] minidumps OFF: the writer thread could not start (error %lu)", GetLastError());
        return;
    }
    g_thread = th;
    g_on.store(true);
    Log("[crash] minidumps on: a crash the game reports writes %ls\\crash-<time>-<pid>.dmp (once per run, the newest %d kept)", g_dir.c_str(),
        logrules::kKeepDumps);
}

bool On() noexcept { return g_on.load(); }

void SetAfterDump(void (*fn)(const void* address)) noexcept { g_after.store(fn); }

// RtlDllShutdownInProgress (ntdll): TRUE once ExitProcess has ended the other threads and runs the DLL detach.
using ShutdownFn = BOOLEAN(NTAPI*)();

static bool ProcessExiting() noexcept {
    static ShutdownFn fn = reinterpret_cast<ShutdownFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDllShutdownInProgress"));
    return fn && fn() != FALSE;
}

void OnFatal(_EXCEPTION_POINTERS* ep) noexcept {
    if (!g_on.load()) return;
    // Round 49 hidden proof: ds.exe reports a first-chance fault during its own exit (after WM_CLOSE, in the DLL detach; the
    // process still ends with 0). The writer thread is gone by then and the log's lock may be held by a thread that was ended:
    // no dump, no log line, only a count (Status).
    if (ProcessExiting()) {
        g_exit_faults.fetch_add(1);
        return;
    }
    if (g_fired.exchange(true)) return;
    Request(ep, false, 20000);
}

bool WriteTestDump(char* msg, std::size_t cap) noexcept {
    if (!g_on.load()) return std::snprintf(msg, cap, "minidumps are off (see the [crash] line at start)"), false;
    if (g_tests.load() >= 3) return std::snprintf(msg, cap, "3 test dumps this run already"), false;
    g_tests.fetch_add(1);
    if (!Request(nullptr, true, 60000)) return std::snprintf(msg, cap, "the writer is busy or did not answer within 60 s"), false;
    std::snprintf(msg, cap, "%s%s", g_ok ? "test minidump written: crash\\" : "test minidump NOT written: ", g_result);
    return g_ok;
}

void ArmTickFault() noexcept { g_arm.store(true); }
bool TakeTickFault() noexcept { return g_arm.load(std::memory_order_relaxed) && g_arm.exchange(false); }
volatile int* FaultTarget() noexcept { return g_null; }

std::size_t Status(char* out, std::size_t cap) noexcept {
    unsigned files = 0;
    if (!g_dir.empty()) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((g_dir + L"\\crash-*.dmp").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do ++files;
            while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    const int n = std::snprintf(out, cap, "minidumps %s, folder %ls, written this run %u (test %u), dumps in the folder %u, real crash dump %s, faults at the exit %u",
                                g_on.load() ? "on" : "OFF", g_dir.empty() ? L"-" : g_dir.c_str(), g_written.load(), g_tests.load(), files,
                                g_fired.load() ? "used" : "unused", g_exit_faults.load());
    return n < 0 ? 0 : static_cast<std::size_t>(n) < cap ? static_cast<std::size_t>(n) : cap - 1;
}

}  // namespace st::crash
