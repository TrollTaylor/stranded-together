// M1 G03 (docs/coop-session.md section 1 "Unverified", D1-8): the guest's Steam achievements and stats. The guest's game
// plays the host's story on a copy of the host's save, signed in to Steam with HER account: its trophy system would unlock
// the host's achievements and write the host's stats on her account. This guard hooks the game's ISteamUserStats012
// (steamclient's methods, MinHook on the vtable targets) and logs every SetAchievement, SetStat (both overloads),
// IndicateAchievementProgress and StoreStats; with guest_stats=0 it blocks them (returns true without calling Steam).
//
//   Who: a host-held save guest (role=guest, host_save=1): guest_stats=1 (default until the user decides): log and pass;
//        guest_stats=0: block. Every hidden run (automation=1, both games): always blocked (the shared test account).
//        A host, a solo game, a host_save=0 guest: nothing is installed (steam_stats_rules.hpp Decide).
//   How: Install(cfg) at start-up decides; Tick() (game thread, once a frame) waits for the game's steam_api64.dll
//        (GetHSteamUser != 0), asks it for "STEAMUSERSTATS_INTERFACE_VERSION012" exactly as ds.exe does (0x141A1F7B0) and
//        hooks slots 3, 4, 7, 10 and 13 (proof of the slots: steam_stats_rules.hpp). Its own readiness, not steam_owner's:
//        steam_owner's Pump only runs on the Steam transport with a link, and hidden runs use udp.
//   Never faults: the vtable and the caller's names are read with ReadProcessMemory (partner::mem::Read); the Steam calls
//        of Tick run under __try (seh_guard leaves those faults to us); a fault stops the guard's set-up for good.
//
// Logs (thread-safe: the trophy worker 0x142615DC0 calls SetAchievement off the game thread):
//   [stats] guard ON: ISteamUserStats012 0x... hooked (5 of 5) in steamclient64.dll: <why>
//   [stats] SetAchievement 012 (blocked|passed)
//   [stats] SetStat <name> int|float <value> (blocked|passed) (first of this name; its later calls are counted)
//   [stats] IndicateAchievementProgress <name> cur/max (blocked|passed)
//   [stats] StoreStats #n (blocked|passed)
//   [stats] counts (<when>): SetAchievement n, SetStat n (names n), progress n, StoreStats n; blocked n
#pragma once
#include <cstdint>

namespace st {
struct Config;
}

namespace st::steamstats {

// Bootstrap thread, after MH_Initialize. Decides only (no Steam call: steam_api64.dll may not be loaded yet).
void Install(const Config& config) noexcept;
// Game thread, once a frame until Installed() (a no-op after, and when Install decided against it).
void Tick() noexcept;
bool Installed() noexcept;
bool Blocking() noexcept;

struct Counts {
    std::uint32_t set_achievement = 0;  // calls seen (blocked or passed)
    std::uint32_t set_stat = 0;         // both overloads
    std::uint32_t progress = 0;         // IndicateAchievementProgress
    std::uint32_t store = 0;            // StoreStats
    std::uint32_t blocked = 0;          // of all of the above, returned true without calling Steam
};
Counts GetCounts() noexcept;
// "[stats] counts (<when>): ..." (any thread).
void LogCounts(const char* when) noexcept;

// GitHub issue #2 r5 stage 3 (critic C10; docs/coop-session.md "Containment and resync"): the resync window. g_block is set once
// at Install; this is a window of its own, opened by cut_diff.cpp while a followed cutscene's diverged copy (and its resync)
// runs: until `until_tick` (GetTickCount64; 0 ends it) every SetAchievement / SetStat / IndicateAchievementProgress / StoreStats
// is blocked whatever guest_stats says (blocked, not deferred: her diverged world must not unlock the host's achievements on
// her account). Counted on its own (a hidden run blocks every stat already: its line is the check). One line when it opens and
// one when it ends ("[stats] resync window on (<why>) ..." / "[stats] resync window over (<how>): N call(s) blocked in it").
// Any thread; a guard that is not installed (a host, a solo game) logs it as not available and blocks nothing.
void SetResyncWindow(unsigned long long until_tick, const char* why) noexcept;
bool ResyncWindowOn() noexcept;
std::uint32_t ResyncWindowBlocked() noexcept;   // calls blocked by the window, all windows so far

}  // namespace st::steamstats
