// M1 G03: the guest's Steam achievements and stats guard (steam_stats.hpp; the slots' proof: steam_stats_rules.hpp).
#include "steam_stats.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "config.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "steam_stats_rules.hpp"

namespace st::steamstats {
namespace {
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ds.exe's own use of ISteamUserStats012 (steam_stats_rules.hpp). Checked once, for the log only: the guard hooks
// steamclient's 012 methods whatever ds.exe is; a mismatch says this game build may ask for another interface version
// (then the hooks may never see its calls: "[stats] ... byte check FAILED" in the log tells the measurement apart).
constexpr std::uintptr_t kVersionString = 0x143BA7220;  // "STEAMUSERSTATS_INTERFACE_VERSION012"
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {0x141A1F7B0, "40 53 48 83 EC 20 48 8B D9 FF 15 ?? ?? ?? ?? 8B C8 48 8D 15 ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 89 03", "the interface's init (GetHSteamUser, FindOrCreateUserInterface)"},
    {0x141A1F930, "40 53 48 83 EC 20 48 8B D9 48 8D 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 8B D3 48 8B 08 48 8B 01 48 83 C4 20 5B 48 FF 60 38", "SetAchievement thunk (vt+0x38)"},
    {0x141A1F960, "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 8B DA 48 8D 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 44 8B C3 48 8B D7 48 8B 08 48 8B 01 48 8B 5C 24 30 48 83 C4 20 5F 48 FF 60 20", "SetStat(int32) thunk (vt+0x20)"},
    {0x141A1F9A0, "40 53 48 83 EC 30 48 8B D9 C5 F8 29 74 24 20 48 8D 0D ?? ?? ?? ?? C5 F8 28 F1 FF 15 ?? ?? ?? ?? C5 F8 28 D6 48 8B D3 48 8B 08 48 8B 01 C5 F8 28 74 24 20 48 83 C4 30 5B 48 FF 60 18", "SetStat(float) thunk (vt+0x18)"},
    {0x141A1F9F0, "48 83 EC 28 48 8D 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ?? 48 8B 08 48 8B 01 48 83 C4 28 48 FF 60 50", "StoreStats thunk (vt+0x50)"},
};
// clang-format on

using GetHSteamUserFn = std::int32_t (*)();
using FindOrCreateUserInterfaceFn = void* (*)(std::int32_t user, const char* version);

// the steamclient methods (this in rcx; bool in al)
using FnSetAchievement = bool (*)(void* self, const char* name);
using FnSetStatInt = bool (*)(void* self, const char* name, std::int32_t value);
using FnSetStatFloat = bool (*)(void* self, const char* name, float value);
using FnProgress = bool (*)(void* self, const char* name, std::uint32_t cur, std::uint32_t max);
using FnStore = bool (*)(void* self);
FnSetAchievement o_ach = nullptr;
FnSetStatInt o_stat_i = nullptr;
FnSetStatFloat o_stat_f = nullptr;
FnProgress o_progress = nullptr;
FnStore o_store = nullptr;

enum State : int { kOff = 0, kWaiting = 1, kInstalled = 2, kFailed = 3 };
std::atomic<int> g_state{kOff};
bool g_block = false;  // set at Install, before any hook goes in; never changed after
const char* g_why = "";
unsigned g_ticks = 0;
ULONGLONG g_first_ms = 0;
ULONGLONG g_last_counts_ms = 0;
std::uint32_t g_last_counts_sum = 0;
GetHSteamUserFn g_get_user = nullptr;
FindOrCreateUserInterfaceFn g_find = nullptr;

std::atomic<std::uint32_t> c_ach{0}, c_stat{0}, c_progress{0}, c_store{0}, c_blocked{0};
// GitHub issue #2 r5 stage 3: the resync window (SetResyncWindow): until this tick (GetTickCount64; 0 none), and its own count
std::atomic<unsigned long long> g_win_until{0};
std::atomic<std::uint32_t> c_win{0};
std::uint32_t g_win_base = 0;   // c_win when the window opened (game thread)
bool InWindow() noexcept {
    const unsigned long long u = g_win_until.load(std::memory_order_relaxed);
    return u != 0 && GetTickCount64() < u;
}
// The block of one call: the install-time switch, or the resync window (counted)
bool BlockNow() noexcept {
    const bool win = InWindow();
    if (win) c_win.fetch_add(1, std::memory_order_relaxed);
    return g_block || win;
}
// SetStat: the first call of each stat name is logged, the rest counted (the game re-sends its stats every pass)
SRWLOCK g_names_lock = SRWLOCK_INIT;
NameOnce<96, 64> g_stat_names;
constexpr std::uint32_t kAchLinesMax = 256;   // a blocked achievement stays unachieved: the game may ask again
constexpr std::uint32_t kProgressLinesMax = 64;

// The caller's name (a C string in the game's memory): read without ever faulting (ReadProcessMemory), byte by byte
// when the whole buffer crosses into an unreadable page.
void ReadName(const char* p, char* out, std::size_t cap) noexcept {
    char raw[64] = {};
    std::size_t n = 0;
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(p);
    if (a) {
        if (mem::Read(a, raw, sizeof(raw) - 1)) {
            n = sizeof(raw) - 1;
        } else {
            for (; n < sizeof(raw) - 1; ++n)
                if (!mem::Read(a + n, &raw[n], 1) || !raw[n]) break;
        }
    }
    SanitizeName(raw, n, out, cap);
}

void Count(std::atomic<std::uint32_t>& c, bool blocked) noexcept {
    c.fetch_add(1, std::memory_order_relaxed);
    if (blocked) c_blocked.fetch_add(1, std::memory_order_relaxed);
}

// ---------------------------------------------------------------- the detours (any thread)
bool H_SetAchievement(void* self, const char* name) {
    const bool block = BlockNow();
    const std::uint32_t nth = c_ach.fetch_add(1, std::memory_order_relaxed) + 1;
    if (block) c_blocked.fetch_add(1, std::memory_order_relaxed);
    if (nth <= kAchLinesMax) {
        char nm[64];
        char line[160];
        ReadName(name, nm, sizeof(nm));
        AchievementLine(line, sizeof(line), nm, block);
        Log("%s%s", line, nth == kAchLinesMax ? " (later ones counted)" : "");
    }
    if (block) return true;
    return o_ach(self, name);
}

bool NoteStatName(const char* name, char* nm, std::size_t cap) noexcept {
    ReadName(name, nm, cap);
    AcquireSRWLockExclusive(&g_names_lock);
    const int first = g_stat_names.Note(nm);
    ReleaseSRWLockExclusive(&g_names_lock);
    return first == 1;
}
bool H_SetStatInt(void* self, const char* name, std::int32_t value) {
    const bool block = BlockNow();
    Count(c_stat, block);
    char nm[64];
    if (NoteStatName(name, nm, sizeof(nm))) {
        char line[192];
        StatIntLine(line, sizeof(line), nm, value, block);
        Log("%s", line);
    }
    if (block) return true;
    return o_stat_i(self, name, value);
}
bool H_SetStatFloat(void* self, const char* name, float value) {
    const bool block = BlockNow();
    Count(c_stat, block);
    char nm[64];
    if (NoteStatName(name, nm, sizeof(nm))) {
        char line[192];
        StatFloatLine(line, sizeof(line), nm, value, block);
        Log("%s", line);
    }
    if (block) return true;
    return o_stat_f(self, name, value);
}
bool H_Progress(void* self, const char* name, std::uint32_t cur, std::uint32_t max) {
    const bool block = BlockNow();
    const std::uint32_t nth = c_progress.fetch_add(1, std::memory_order_relaxed) + 1;
    if (block) c_blocked.fetch_add(1, std::memory_order_relaxed);
    if (nth <= kProgressLinesMax) {
        char nm[64];
        char line[160];
        ReadName(name, nm, sizeof(nm));
        ProgressLine(line, sizeof(line), nm, cur, max, block);
        Log("%s", line);
    }
    if (block) return true;
    return o_progress(self, name, cur, max);
}
bool H_Store(void* self) {
    const bool block = BlockNow();
    const std::uint32_t nth = c_store.fetch_add(1, std::memory_order_relaxed) + 1;
    if (block) c_blocked.fetch_add(1, std::memory_order_relaxed);
    if (nth <= kStoreLogged) {
        char line[96];
        StoreLine(line, sizeof(line), nth, block);
        Log("%s", line);
    }
    if (block) return true;
    return o_store(self);
}

// ---------------------------------------------------------------- set-up (game thread)
// SEH thunks (no C++ objects with destructors in these frames; seh_guard leaves a fault under them to the __except).
bool TryGetUser(std::int32_t& out) noexcept {
    __try {
        out = g_get_user();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool TryFind(std::int32_t user, void*& out) noexcept {
    __try {
        out = g_find(user, kInterfaceVersion);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void Fail(const char* reason) noexcept {
    g_state.store(kFailed, std::memory_order_release);
    Log("[stats] guard OFF: %s (the game's achievements and stats reach Steam unwatched)", reason);
}

// The module a code address lies in ("steamclient64.dll" expected), or false when it lies in none.
bool ModuleOf(std::uintptr_t a, char* out, std::size_t cap) noexcept {
    HMODULE h = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(a), &h) ||
        !h)
        return false;
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(h, path, MAX_PATH);
    const wchar_t* base = path;
    for (DWORD i = 0; i < n; ++i)
        if (path[i] == L'\\' || path[i] == L'/') base = path + i + 1;
    std::size_t k = 0;
    for (; base[k] && k + 1 < cap; ++k) out[k] = (base[k] < 0x80) ? static_cast<char>(base[k]) : '?';
    out[k] = 0;
    return true;
}

struct HookSpec {
    Method m;
    void* detour;
    void** original;
};

void HookAll(void* iface) noexcept {
    const std::uintptr_t vt = mem::Q(reinterpret_cast<std::uintptr_t>(iface));
    if (!vt) return Fail("the ISteamUserStats012 object's vtable is unreadable");
    const HookSpec specs[kMethods] = {
        {Method::set_achievement, reinterpret_cast<void*>(&H_SetAchievement), reinterpret_cast<void**>(&o_ach)},
        {Method::set_stat_int, reinterpret_cast<void*>(&H_SetStatInt), reinterpret_cast<void**>(&o_stat_i)},
        {Method::set_stat_float, reinterpret_cast<void*>(&H_SetStatFloat), reinterpret_cast<void**>(&o_stat_f)},
        {Method::progress, reinterpret_cast<void*>(&H_Progress), reinterpret_cast<void**>(&o_progress)},
        {Method::store, reinterpret_cast<void*>(&H_Store), reinterpret_cast<void**>(&o_store)},
    };
    std::uintptr_t targets[kMethods] = {};
    char module[64] = "?";
    // all five read and checked before any hook goes in
    for (unsigned i = 0; i < kMethods; ++i) {
        const unsigned slot = MethodSlot(specs[i].m);
        const std::uintptr_t t = mem::Q(vt + SlotOffset(slot));
        char mod_i[64] = {};
        if (!t || !ModuleOf(t, mod_i, sizeof(mod_i))) {
            char why[160];
            std::snprintf(why, sizeof(why), "vtable 0x%llX slot %u (%s) is not code in a loaded module",
                          static_cast<unsigned long long>(vt), slot, MethodName(specs[i].m));
            return Fail(why);
        }
        for (unsigned j = 0; j < i; ++j)
            if (targets[j] == t) {
                char why[160];
                std::snprintf(why, sizeof(why), "slots %u and %u share one function 0x%llX: not the 012 layout this guard knows",
                              MethodSlot(specs[j].m), slot, static_cast<unsigned long long>(t));
                return Fail(why);
            }
        targets[i] = t;
        if (i == 0) std::snprintf(module, sizeof(module), "%s", mod_i);
        else if (_stricmp(module, mod_i) != 0) Log("[stats] note: %s 0x%llX lies in %s (not %s)", MethodName(specs[i].m), static_cast<unsigned long long>(t), mod_i, module);
    }
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) return Fail("MinHook init failed");
    unsigned hooked = 0;
    for (unsigned i = 0; i < kMethods; ++i) {
        void* target = reinterpret_cast<void*>(targets[i]);
        MH_STATUS st = MH_CreateHook(target, specs[i].detour, specs[i].original);
        if (st == MH_OK) st = MH_EnableHook(target);
        if (st == MH_OK) {
            ++hooked;
        } else {
            Log("[stats] %s (vt+0x%X, 0x%llX) hook FAILED: %s", MethodName(specs[i].m), SlotOffset(MethodSlot(specs[i].m)),
                static_cast<unsigned long long>(targets[i]), MH_StatusToString(st));
        }
    }
    if (!hooked) return Fail("no ISteamUserStats012 method could be hooked");
    g_state.store(kInstalled, std::memory_order_release);
    Log("[stats] guard ON: ISteamUserStats012 %p (vtable 0x%llX) hooked (%u of %u: SetAchievement, SetStat int/float, "
        "IndicateAchievementProgress, StoreStats) in %s: %s",
        iface, static_cast<unsigned long long>(vt), hooked, kMethods, module, g_why);
}

void CheckGame() noexcept {
    char ver[sizeof(kInterfaceVersion)] = {};
    const bool ver_ok = mem::Read(A(kVersionString), ver, sizeof(ver)) && std::memcmp(ver, kInterfaceVersion, sizeof(ver)) == 0;
    if (!ver_ok)
        Log("[stats] byte check FAILED: ds.exe's \"%s\" at 0x%llX: this game build may use another ISteamUserStats version "
            "(the guard still hooks 012; it may see none of the game's calls)",
            kInterfaceVersion, static_cast<unsigned long long>(kVersionString));
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig))
            Log("[stats] byte check FAILED: %s at 0x%llX (this game build differs; the guard still hooks steamclient's 012 methods)", s.name,
                static_cast<unsigned long long>(s.va));
}

}  // namespace

void Install(const Config& config) noexcept {
    const int role = config.role == Role::host    ? 1
                     : config.role == Role::guest ? 2
                     : config.role == Role::echo  ? 3
                     : config.role == Role::solo  ? 4
                                                  : 0;
    const Decision d = Decide(role, config.host_save, automation::Enabled(), config.guest_stats);
    g_why = d.why;
    if (!d.install) {
        Log("[stats] guard not installed: %s", d.why);
        return;
    }
    g_block = d.block;
    CheckGame();
    g_state.store(kWaiting, std::memory_order_release);
    Log("[stats] guard armed (%s): hooks go in once the game's steam_api64.dll is ready", d.block ? "block" : "log and pass");
}

void Tick() noexcept {
    const int state = g_state.load(std::memory_order_acquire);
    if (state == kInstalled) {
        // the counts, when they moved, at most once a minute (the measurement; SetStat names after the first are only counted)
        const ULONGLONG now = GetTickCount64();
        if (now - g_last_counts_ms < 60000) return;
        g_last_counts_ms = now;
        const Counts c = GetCounts();
        const std::uint32_t sum = c.set_achievement + c.set_stat + c.progress + c.store;
        if (sum != g_last_counts_sum) {
            g_last_counts_sum = sum;
            LogCounts("periodic");
        }
        return;
    }
    if (state != kWaiting) return;
    // ~4 tries a second at 60 Hz
    if ((g_ticks++ & 15) != 0) return;
    HMODULE mod = GetModuleHandleW(L"steam_api64.dll");
    if (!mod) return;  // ds.exe loads it on first use
    const ULONGLONG now = GetTickCount64();
    if (!g_first_ms) g_first_ms = now;
    if (now - g_first_ms > 180000) return Fail("steam_api never gave ISteamUserStats012 within 3 minutes (is Steam running?)");
    if (!g_get_user) {
        g_get_user = reinterpret_cast<GetHSteamUserFn>(GetProcAddress(mod, "SteamAPI_GetHSteamUser"));
        g_find = reinterpret_cast<FindOrCreateUserInterfaceFn>(GetProcAddress(mod, "SteamInternal_FindOrCreateUserInterface"));
        if (!g_get_user || !g_find) return Fail("steam_api64.dll lacks SteamAPI_GetHSteamUser / SteamInternal_FindOrCreateUserInterface");
    }
    std::int32_t user = 0;
    if (!TryGetUser(user)) return Fail("SteamAPI_GetHSteamUser faulted");
    if (user == 0) return;  // SteamAPI_Init has not run yet
    void* iface = nullptr;
    if (!TryFind(user, iface)) return Fail("SteamInternal_FindOrCreateUserInterface faulted");
    if (!iface) return;  // not yet (asked again on the next try)
    HookAll(iface);
}

bool Installed() noexcept { return g_state.load(std::memory_order_acquire) == kInstalled; }
bool Blocking() noexcept { return Installed() && g_block; }

Counts GetCounts() noexcept {
    Counts c;
    c.set_achievement = c_ach.load(std::memory_order_relaxed);
    c.set_stat = c_stat.load(std::memory_order_relaxed);
    c.progress = c_progress.load(std::memory_order_relaxed);
    c.store = c_store.load(std::memory_order_relaxed);
    c.blocked = c_blocked.load(std::memory_order_relaxed);
    return c;
}

void SetResyncWindow(unsigned long long until_tick, const char* why) noexcept {
    const bool was = g_win_until.load(std::memory_order_relaxed) != 0;
    const int state = g_state.load(std::memory_order_acquire);
    if (until_tick == 0) {
        if (!was) return;
        g_win_until.store(0, std::memory_order_relaxed);
        const std::uint32_t n = c_win.load(std::memory_order_relaxed) - g_win_base;
        Log("[stats] resync window over (%s): %u call(s) blocked in it", why ? why : "?", n);
        return;
    }
    if (state == kOff || state == kFailed) {
        if (!was) Log("[stats] resync window (%s): not available (the stats guard is not installed here): nothing blocked", why ? why : "?");
        return;
    }
    if (!was) g_win_base = c_win.load(std::memory_order_relaxed);
    g_win_until.store(until_tick, std::memory_order_relaxed);
    const unsigned long long now = GetTickCount64();
    if (!was)
        Log("[stats] resync window on (%s): every achievement and stat call blocked for at most %.0f s (until the host's save loads here)%s", why ? why : "?",
            until_tick > now ? (until_tick - now) / 1000.0 : 0.0, g_block ? "; the guard blocks every call anyway (guest_stats=0 or a hidden run)" : "");
}
bool ResyncWindowOn() noexcept { return InWindow(); }
std::uint32_t ResyncWindowBlocked() noexcept { return c_win.load(std::memory_order_relaxed); }

void LogCounts(const char* when) noexcept {
    if (g_state.load(std::memory_order_acquire) == kOff) return;
    const Counts c = GetCounts();
    AcquireSRWLockShared(&g_names_lock);
    const unsigned names = g_stat_names.n, overflow = g_stat_names.overflow;
    ReleaseSRWLockShared(&g_names_lock);
    Log("[stats] counts (%s): SetAchievement %u, SetStat %u (names %u%s), progress %u, StoreStats %u; blocked %u (%s)", when ? when : "?",
        c.set_achievement, c.set_stat, names, overflow ? ", more not kept" : "", c.progress, c.store, c.blocked,
        g_block ? "block" : "log and pass");
}

}  // namespace st::steamstats
