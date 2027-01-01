// Stranded Together -- runtime System32 WinHTTP resolver.
//
// Avoids PE \\.\GLOBALROOT forwarders (unsupported by Wine/Proton ntdll) by lazily
// loading System32's real winhttp.dll via GetSystemDirectoryW() on the first call
// outside DllMain and caching all function pointers for the MASM fast-path stubs.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstddef>
#include <cstring>

namespace {

constexpr const char* kExportNames[] = {
#define ST_WINHTTP_EXPORT(idx, ord, name) #name,
#include "winhttp_exports.inc"
#undef ST_WINHTTP_EXPORT
};

constexpr std::size_t kExportCount = sizeof(kExportNames) / sizeof(kExportNames[0]);

INIT_ONCE g_winhttp_once = INIT_ONCE_STATIC_INIT;
HMODULE g_real_winhttp = nullptr;

HMODULE OwnModule() noexcept {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&OwnModule), &self)) {
        return nullptr;
    }
    return self;
}

BOOL CALLBACK InitRealWinHttp(PINIT_ONCE, PVOID, PVOID*) noexcept;

}  // namespace

// Binary markers checked by LooksLikeOurDllBytes / Test-OurDll alongside "stranded_together".
// The legacy GLOBALROOT string sits in .rdata only (never as a PE export forwarder, so Wine/Proton
// ntdll never resolves it) so already-shipped v1.0-v1.5.3 launchers' auto-updater (VerifyUpdateZip)
// and Uninstall.ps1 still recognize new runtime-proxy winhttp.dll builds.
// Kept alive via volatile pointers referenced in InitRealWinHttp so /OPT:REF cannot strip them.
extern "C" {
extern const char kStWinHttpProxyMarker[] = "StrandedTogether.WinHttpProxy.v1";
extern const char kStWinHttpLegacyUpdaterCompat[] = "\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.";
const char* volatile g_st_winhttp_marker_keep = kStWinHttpProxyMarker;
const char* volatile g_st_winhttp_legacy_compat_keep = kStWinHttpLegacyUpdaterCompat;
void* g_st_winhttp_procs[kExportCount] = {};

void* st_winhttp_resolve(unsigned index) noexcept {
    if (index >= kExportCount) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return nullptr;
    }
    const DWORD saved_error = GetLastError();
    if (!InitOnceExecuteOnce(&g_winhttp_once, &InitRealWinHttp, nullptr, nullptr)) {
        SetLastError(ERROR_MOD_NOT_FOUND);
        return nullptr;
    }
    void* fn = g_st_winhttp_procs[index];
    if (!fn) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return nullptr;
    }
    SetLastError(saved_error);
    return fn;
}
}

namespace {

BOOL CALLBACK InitRealWinHttp(PINIT_ONCE, PVOID, PVOID*) noexcept {
    if (!g_st_winhttp_marker_keep || !*g_st_winhttp_marker_keep || !g_st_winhttp_legacy_compat_keep ||
        !*g_st_winhttp_legacy_compat_keep) {
        return FALSE;
    }

    constexpr UINT kSysCap = MAX_PATH;
    wchar_t path[kSysCap + 32] = {};
    const UINT sys_len = GetSystemDirectoryW(path, kSysCap);
    if (sys_len == 0 || sys_len >= kSysCap) return FALSE;

    std::size_t idx = static_cast<std::size_t>(sys_len);
    if (path[idx - 1] != L'\\') path[idx++] = L'\\';
    constexpr wchar_t kDllName[] = L"winhttp.dll";  // includes null terminator
    if (idx + (sizeof(kDllName) / sizeof(kDllName[0])) > (sizeof(path) / sizeof(path[0]))) return FALSE;
    std::memcpy(path + idx, kDllName, sizeof(kDllName));

    HMODULE real = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!real) real = LoadLibraryW(path);
    if (!real) return FALSE;

    // Never recurse into our own proxy DLL in the game directory.
    const HMODULE self = OwnModule();
    if (self && real == self) {
        FreeLibrary(real);
        return FALSE;
    }

    g_real_winhttp = real;
    for (std::size_t i = 0; i < kExportCount; ++i) {
        FARPROC fn = GetProcAddress(real, kExportNames[i]);
        if (fn) InterlockedExchangePointer(&g_st_winhttp_procs[i], reinterpret_cast<void*>(fn));
    }
    return TRUE;
}

}  // namespace
