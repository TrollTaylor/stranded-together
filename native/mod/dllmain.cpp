// Stranded Together — winhttp.dll proxy entry.
//
// ds.exe imports winhttp.dll statically; this DLL sits next to ds.exe, forwards
// every winhttp export to System32 (winhttp_forwards.inc) and bootstraps the
// mod on its own thread (never under the loader lock).
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "audio_probe.hpp"
#include "automation.hpp"
#include "bt_sync.hpp"
#include "config.hpp"
#include "coop_session.hpp"
#include "crash_dump.hpp"
#include "steam_selftest.hpp"
#include "steam_lobby.hpp"
#include "visit.hpp"
#include "log_rules.hpp"
#include "quickstart.hpp"
#include "partner_tackle.hpp"
#include "enemy_combat.hpp"
#include "enemy_l1_probe.hpp"
#include "enemy_target.hpp"
#include "enemy_phit.hpp"
#include "extra_gear.hpp"
#include "friendly_fire.hpp"
#include "fun.hpp"
#include "player_roster.hpp"
#include "split_audio.hpp"
#include "split_pads.hpp"
#include "overlay/split_window.hpp"
#include "truck_v3.hpp"
#include "enemy_sync.hpp"
#include "shot_sync.hpp"
#include "suit_colour.hpp"
#include "ride_together.hpp"
#include "save_guard.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "world_share.hpp"
#include "debug_actions.hpp"
#include "dev_tools.hpp"
#include "story_jump.hpp"
#include "story_lock.hpp"
#include "cargo_strip.hpp"
#include "guest_cosmetics.hpp"
#include "guest_state.hpp"
#include "guest_kit.hpp"
#include "res_ledger.hpp"
#include "bb_state.hpp"
#include "partner_map.hpp"
#include "ping_relay.hpp"
#include "hey_relay.hpp"
#include "like_relay.hpp"
#include "partner_look.hpp"
#include "settings_match.hpp"
#include "steam_invite.hpp"
#include "throw_sync.hpp"
#include "war_gimmicks.hpp"
#include "section_content.hpp"
#include "world_cargo.hpp"
#include "handover.hpp"
#include "delivery.hpp"
#include "vehicle_cargo.hpp"
#include "store_guard.hpp"
#include "mule_theft.hpp"
#include "bot_share.hpp"
#include "carrier_share.hpp"
#include "vehicle_battery.hpp"
#include "garage_share.hpp"
#include "far_apart.hpp"
#include "mission_watch.hpp"
#include "native_ui.hpp"
#include "odradek_sync.hpp"
#include "self_voice.hpp"
#include "partner_sound.hpp"
#include "partner_voice.hpp"

#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "MinHook.h"
#include "real_body.hpp"
#include "overlay/overlay.hpp"
#include "partner_collision.hpp"
#include "partner_gear.hpp"
#include "overlay/overlay_input.hpp"
#include "player_sync.hpp"
#include "sandbox.hpp"
#include "order_relay.hpp"
#include "sub_relay.hpp"
#include "order_timers.hpp"
#include "scene_sync.hpp"
#include "cut_follow.hpp"
#include "move_fade.hpp"
#include "movie_follow.hpp"
#include "boss_probe.hpp"
#include "boss_puppet.hpp"
#include "boss_share.hpp"
#include "boss_sync.hpp"
#include "boss_watch.hpp"
#include "gpu_report.hpp"
#include "seh_guard.hpp"
#include "seq_null_clip.hpp"
#include "steam_owner.hpp"
#include "steam_stats.hpp"
#include "vehicle_sync.hpp"
#include "winhttp_forwards.inc"

#ifndef ST_BUILD_ID
#define ST_BUILD_ID "dev"
#endif

namespace {

using RunCallbacksWrapperFn = void (*)();
RunCallbacksWrapperFn g_original = nullptr;
std::atomic<bool> g_sync_enabled{false};
std::atomic<bool> g_faulted{false};

std::wstring ExeDir() {
    wchar_t path[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    std::wstring p(path, n);
    const auto slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

bool HostIsDeathStranding() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    return _wcsicmp(name, L"ds.exe") == 0;
}

// SEH boundary around all mod work done on the game thread: a bug in the mod
// must cost the co-op session, not the player's game.
bool GuardedTick() noexcept {
    __try {
        // Round 49 (M15 G132 + M2 G13): the Crash test op's fault in the tick (a guarded null write: the emergency stop below runs)
        if (st::crash::TakeTickFault()) {
            st::Log("[crash] test: the per-frame tick faults now (a null write inside the tick's guard)");
            *st::crash::FaultTarget() = 1;
        }
        st::sync::Tick();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// After a fault the tick never runs again: nothing it maintains may stay half done (the self
// view's hide reason on Sam, the bodies published to the animate detour).
// Each stop on its own: one that faults must not keep the others from running. The capsule first
// (a frozen capsule would be an invisible wall for the rest of the session).
bool GuardedStop(void (*stop)() noexcept) noexcept {
    __try {
        stop();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The host-held save session (its gate, the guest's waiting screen and input block live on only through the tick).
void CoopStopAfterFault() noexcept { st::coop::EmergencyStop("the mod's per-frame tick faulted (see the log); restart both games to play co-op"); }
bool GuardedEmergencyStop() noexcept {
    // the save guard first: no tick will refresh the ride's state it holds captures on (its detours pass everything through)
    const bool l1 = GuardedStop(&st::l1probe::EmergencyStop);  // round 27 M1: her probe stimulus loses its agent; the counting detours pass through
    const bool tgt = GuardedStop(&st::etarget::EmergencyStop);  // round 27 M2 / M3: the partner stimulus loses its agent; pick and redirects pass through
    const bool phit = GuardedStop(&st::ephit::EmergencyStop);  // round 28 P1: the attack probe's detours pass through
    const bool trk = GuardedStop(&st::truckv3::EmergencyStop);  // round 28 P2: the watch off, the get-off detour passes through
    const bool odr = GuardedStop(&st::odra::EmergencyStop);     // round 28 P4: the scan-machine detour passes through, requests dropped
    const bool bts = GuardedStop(&st::bt::EmergencyStop);       // round 28 B1: the voidout detour passes through, no more BTS1 / RESET
    const bool save = GuardedStop(&st::saveguard::EmergencyStop);
    const bool coll = GuardedStop(&st::collision::EmergencyStop);
    const bool body = GuardedStop(&st::realbody::EmergencyStop);
    const bool gear = GuardedStop(&st::gear::EmergencyStop);
    const bool veh = GuardedStop(&st::vsync::EmergencyStop);
    const bool share = GuardedStop(&st::vshare::EmergencyStop);  // its detours pass everything through
    const bool drive = GuardedStop(&st::vdrive::EmergencyStop);  // the follower inputs stop
    const bool ride = GuardedStop(&st::ride::EmergencyStop);      // the carried passenger's input block and pose override go
    const bool hit = GuardedStop(&st::vhit::EmergencyStop);       // no more vehicle-hit calls
    const bool world = GuardedStop(&st::wshare::EmergencyStop);   // shared structures: the detours pass everything through
    const bool suit = GuardedStop(&st::suitcol::PutBack);        // her Sam's suit colour byte: the world's own back (section 40)
    const bool coop = GuardedStop(&CoopStopAfterFault);
    const bool boss = GuardedStop(&st::bossshare::EmergencyStop);  // round 35 S1: her Cliff copy given back, no more SBS1 / BHT1 or boss applies
    const bool pup = GuardedStop(&st::bpuppet::EmergencyStop);  // round 35 puppet Build 1: off; torn down by AfterStop unless it faulted itself
    const bool fun = GuardedStop(&st::fun::EmergencyStop);        // the Fun modes: the rope lets go, every effect ends
    const bool xgear = GuardedStop(&st::extragear::EmergencyStop);  // the further players' gear
    const bool inv = GuardedStop(&st::invite::EmergencyStop);  // round 48 M14 review: the host's Join Game (DST1 code) and status come down
    return l1 && tgt && phit && trk && odr && bts && save && coll && body && gear && veh && share && drive && ride && hit && world && suit && coop && boss && pup && inv && fun && xgear;
}

// frame_cap=<fps> (session.ini; the launcher's local two-instance test and hidden two-game
// runs): the game thread waits here once per presented frame, so two games on one PC do not
// each render as fast as the GPU allows (a hidden game's Present is never vsynced).
std::atomic<unsigned> g_frame_cap{0};

void FrameCap() noexcept {
    const unsigned cap = g_frame_cap.load(std::memory_order_relaxed);
    if (!cap) return;
    static unsigned long last_presents = ~0ul;
    static LONGLONG next = 0, freq = 0;
    static HANDLE timer = nullptr;
    static bool timer_tried = false;
    // once per frame: the frame pump may run more than once per presented frame
    const unsigned long presents = st::overlay::Installed() ? st::overlay::GetStats().presents : 0;
    if (presents != 0 && presents == last_presents) return;
    last_presents = presents;
    if (!freq) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    if (!timer_tried) {
        timer_tried = true;
        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    const LONGLONG period = freq / cap;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (next == 0 || now.QuadPart - next > period * 4) next = now.QuadPart;  // start / after a long frame
    if (now.QuadPart < next) {
        const LONGLONG wait_100ns = (next - now.QuadPart) * 10000000 / freq;
        LARGE_INTEGER due;
        due.QuadPart = -wait_100ns;
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 1000);
        else Sleep(static_cast<DWORD>(wait_100ns / 10000));
    }
    next += period;
}

}  // namespace

void st::SetRuntimeFrameCap(unsigned fps) noexcept { g_frame_cap.store(fps == 0 ? 0u : fps < 15 ? 15u : fps > 240 ? 240u : fps); }
unsigned st::RuntimeFrameCap() noexcept { return g_frame_cap.load(std::memory_order_relaxed); }

// Round 49 (M15 G132 + M2 G13): the Crash test op (crash_dump.hpp). Writes nothing in the world, but ends co-op for the run (1)
// or stops the game for a dump (2): hidden runs, or dev tools on a sandboxed save only (lesson 6: never on a real save).
bool st::crash::Command(int op, char* msg, std::size_t cap) noexcept {
    if (op == 0) return st::crash::Status(msg, cap), true;
    if (op != 1 && op != 2) return std::snprintf(msg, cap, "crash test: 0 status, 1 a fault in the next tick, 2 a test minidump"), false;
    const bool gate = st::automation::Enabled() || (st::dev::Enabled() && st::dev::RealSaveRefusal() == nullptr);
    if (!gate) return std::snprintf(msg, cap, "crash test %d: hidden runs, or dev tools on a sandboxed save only", op), false;
    if (op == 2) return st::crash::WriteTestDump(msg, cap);
    if (!g_sync_enabled.load()) return std::snprintf(msg, cap, "crash test 1: the per-frame sync is already off"), false;
    st::crash::ArmTickFault();
    return std::snprintf(msg, cap, "crash test 1: the next per-frame tick faults (the emergency stop follows; the game goes on)"), true;
}

namespace {

void HookedRunCallbacks() {
    g_original();
    FrameCap();
    st::sehguard::LogIfChanged();
    st::seqnull::LogIfChanged();
    st::steamstats::Tick();  // M1 G03: installs the stats guard once steam_api is ready; then only its counts once a minute
    if (!g_sync_enabled.load(std::memory_order_acquire)) {
        // after a whole-mod stop: the real vehicles' followers let go on the game thread, once (guarded; no-op otherwise)
        if (g_faulted.load()) {
            st::vdrive::AfterStop();
            st::ride::AfterStop();  // a carried passenger: capsule back on, put beside the vehicle (once)
            GuardedStop(&st::l1probe::AfterStop);  // round 27 M1: her parked probe stimulus removed
            GuardedStop(&st::etarget::AfterStop);  // round 27 M2: the parked partner stimulus removed
            GuardedStop(&st::bossshare::AfterStop);  // round 35 S1: her Cliff copy's pending Occupied{0} (a stop in a cutscene)
            GuardedStop(&st::bpuppet::AfterStop);    // round 35 puppet Build 1 review: the puppet a fault elsewhere left, torn down once
        }
        return;
    }
    if (!GuardedTick()) {
        g_sync_enabled.store(false);
        if (!g_faulted.exchange(true)) {
            st::Log("[mod] EXCEPTION in the per-frame sync: co-op disabled for this run (the game keeps running)");
            if (!GuardedEmergencyStop()) st::Log("[mod] the emergency stop faulted too");
        }
    }
}

// Round 49 (M15 G132): the session header at the top of the log: the mod, the session (session.ini's keys, masked: log_rules.hpp
// MaskIniValue), Windows, the GPU, memory. The partner's build and caps follow as "[session] peer ..." lines once known.
void LogSessionHeader(const st::Config& cfg, const std::wstring& mod_dir, bool instance) {
    st::Log("[session] ---- session header (round 49, M15 G132) ----");
    st::Log("[session] mod Stranded Together %s, pid %lu, %s, log rotations at start %u (the last run's log: %s)", ST_BUILD_ID,
            GetCurrentProcessId(), instance ? "an instance folder" : "the game's mod folder", st::LogRotations(),
            st::LogRotations() ? st::logrules::LogName(1).c_str() : "none");
    if (!cfg.present) {
        st::Log("[session] no session.ini: role none");
    } else {
        st::Log("[session] role %s, host_save %d, transport %s, one_shot %d, %zu session.ini key(s)", st::RoleName(cfg.role), cfg.host_save ? 1 : 0,
                cfg.transport == st::Transport::steam ? "steam" : "udp", cfg.one_shot ? 1 : 0, cfg.ini_keys.size());
        const std::vector<std::string> lines = st::logrules::PackIniLines(cfg.ini_keys, 1500);
        for (std::size_t i = 0; i < lines.size(); ++i) st::Log("[session] session.ini (%zu/%zu): %s", i + 1, lines.size(), lines[i].c_str());
    }
    // Windows: RtlGetVersion (GetVersionEx lies without a manifest)
    RTL_OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    using RtlGetVersionFn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    const auto rgv = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    if (rgv) rgv(&os);
    // GPU: the primary display adapter's name (no D3D call)
    char gpu[128] = "unknown";
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
            WideCharToMultiByte(CP_UTF8, 0, dd.DeviceString, -1, gpu, sizeof(gpu), nullptr, nullptr);
            break;
        }
        dd.cb = sizeof(dd);
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    st::Log("[session] Windows %lu.%lu build %lu, GPU %s, RAM %llu MB, %lu logical CPUs", os.dwMajorVersion, os.dwMinorVersion,
            os.dwBuildNumber, gpu, static_cast<unsigned long long>(mem.ullTotalPhys >> 20), si.dwNumberOfProcessors);
    (void)mod_dir;
    st::Log("[session] ---- end of the session header (the partner's build and caps: '[session] peer ...' lines once linked) ----");
}

std::wstring EnvW(const wchar_t* name) {
    wchar_t buf[512] = {};
    const DWORD n = GetEnvironmentVariableW(name, buf, ARRAYSIZE(buf));
    return n > 0 && n < ARRAYSIZE(buf) ? std::wstring(buf, n) : std::wstring();
}

DWORD WINAPI Bootstrap(LPVOID) {
    const std::wstring game_dir = ExeDir();
    // A second game on this PC (launcher local test, hidden two-instance runs) has its own mod
    // folder below stranded_together (ST_INSTANCE_DIR, sandbox.hpp): the one DllMain used too.
    bool instance = false;
    const std::wstring instance_env = EnvW(st::sandbox::kInstanceEnv);
    const std::wstring mod_dir = st::sandbox::ModDirFor(game_dir, instance_env, &instance);
    if (instance) CreateDirectoryW(mod_dir.c_str(), nullptr);
    st::LogInit(mod_dir);
    st::Log("[mod] Stranded Together %s loaded into ds.exe (pid %lu)", ST_BUILD_ID, GetCurrentProcessId());
    if (instance) st::Log("[mod] instance folder %ls (ST_INSTANCE_DIR)", instance_env.c_str());
    else if (!instance_env.empty()) st::Log("[mod] ST_INSTANCE_DIR '%ls' is not a valid folder name: ignored", instance_env.c_str());
    // Round 48 (M14 G25): Steam's Join Game started this game with "+stranded_join <code>" (steam_invite.hpp): the code goes
    // to the launcher's Join tab and this game closes at once (no session.ini read, no save opened, nothing hooked yet): a
    // co-op guest needs the launcher's set-up first.
    if (st::invite::RelayCommandLineJoin(game_dir)) {
        st::LogShutdown();
        TerminateProcess(GetCurrentProcess(), 0);
        return 0;
    }

    // Hidden test runs (tools/testenv): automation=1 is read before LoadConfig
    // consumes a one-shot session.ini.
    st::automation::Init(mod_dir);
    const st::Config cfg = st::LoadConfig(mod_dir);
    // Round 48 (M14 G24): the raw log never shows a SteamID, a public IP or a code (redact_rules.hpp) unless log_redact=0.
    if (!cfg.log_redact) {
        st::Log("[mod] log_redact=0: SteamIDs and peer addresses are written to this log as they are (developer setting)");
        st::LogSetRedact(false);
    } else {
        // Valve's documentation example id and a documentation-range address: the line shows what the redaction writes.
        st::Log("[mod] log redaction on (log_redact=1): a SteamID 76561197960287930 and a public address 203.0.113.7 read here as written");
    }
    LogSessionHeader(cfg, mod_dir, instance);  // round 49 (M15 G132)
    if (!cfg.present || cfg.role == st::Role::none) {
        st::Log("[mod] no co-op session requested: the game runs unmodified");
        return 0;
    }
    st::debug::SetRoleLabel(st::RoleName(cfg.role));
    // round 42 G66: the Player tab's Heal and time rows (player_tab_rules.hpp): off on the host's real save / under weather sync
    st::debug::SetPlayerTabSession(cfg.role == st::Role::host ? 1 : cfg.role == st::Role::guest ? 2 : 0, cfg.host_save, cfg.bt_weather, cfg.bt_sync,
                                     cfg.time_sync);  // round 48 (M14 G115)
    // The game's first vectored handler reports every access violation, even one a mod __try/__except would catch:
    // faults inside the mod's own guards go to those guards (seh_guard.hpp). First, before any other hook.
    // Round 49 (M15 G132 + M2 G13): the minidump writer, before the detour that calls it (crash_dump.hpp). A hidden run's dumps
    // go to its automation\out folder (collected with the run; the real mod folder stays as it was).
    // (automation::Start makes that folder later, at the same path: OutDir() is still empty here, the writer creates the folders.)
    st::crash::Init(st::automation::Enabled() ? mod_dir + L"\\automation\\out" : mod_dir);
    st::crash::SetAfterDump(&st::gpureport::OnCrash);  // a lost graphics device: what the GPU was doing (gpu_report.hpp)
    st::sehguard::Install();
    // The host-held save session (host_save=1, docs/coop-session.md): its byte checks and hooks go in now, before the
    // overlay waits for the game's d3d12 below, so the guest's title menu is gated before it can ever be shown.
    st::coop::Install(cfg);
    st::steamtest::Install(cfg);   // round 49 (M15 G131): the Steam selftest op's send config
    st::lobby::Install(cfg);       // friendly visits: the Steam lobbies' build id (nothing runs until a visit or the selftest wants them)
    // Hidden runs' quickstart (automation_quickstart=, docs/hidden-testing.md "start"): the title page watch and the boot-logo skip
    // go in now too, before the splash's first update.
    st::quickstart::Install(cfg);

    // Local two-instance test: which input this game takes and that it keeps running unfocused
    // (overlay_input.hpp "local test"). The overlay installs these hooks, so it is always on then.
    const st::sandbox::LocalInput local = st::sandbox::ParseLocalInput(cfg.local_input);
    if (local != st::sandbox::LocalInput::off) {
        st::overlay::input::SetLocalMode(local == st::sandbox::LocalInput::guest      ? st::overlay::input::LocalMode::guest
                                         : local == st::sandbox::LocalInput::host_pad ? st::overlay::input::LocalMode::host_pad
                                                                                      : st::overlay::input::LocalMode::host);
        st::Log("[mod] local two-instance test: input %s", st::sandbox::LocalInputName(local));
    }

    // Split screen (split_rules.hpp; the launcher's Split screen writes the keys): the window's place, the controller, the volume.
    // The keyboard player's game takes keyboard and mouse only, the other one a controller only, as in the Local test.
    if (cfg.split.player) {
        st::overlay::splitwin::Parts parts;
        parts.assign = &st::splitpads::Assign;
        parts.volume = &st::splitaudio::SetVolume;
        parts.report = [](st::split::SplitReport* r) {
            st::splitpads::FillReport(r);
            st::splitaudio::FillReport(r);
        };
        parts.app_active = &st::splitpads::AppActive;
        parts.scene = &st::scene::SplitWord;
        parts.cover = &st::splitaudio::SetCovered;
        st::overlay::splitwin::Configure(cfg.split, parts);
        st::splitpads::Install(cfg.split);
        st::splitaudio::Install(cfg.split);
        st::overlay::input::SetLocalMode(cfg.split.input == st::split::Input::pad ? st::overlay::input::LocalMode::guest : st::overlay::input::LocalMode::host);
    }

    if (!cfg.local_window.empty()) {
        st::overlay::input::SetWindowSlot(cfg.local_window == "left" ? st::overlay::input::WindowSlot::left : st::overlay::input::WindowSlot::right);
        st::Log("[mod] local test: the game window goes to the %s half of the monitor", cfg.local_window.c_str());
    }
    // The mouse lock (mouse_lock=1, the launcher's Local test): the cursor stays in the game window that is in front
    // (overlay/mouse_lock.hpp). Applied by the overlay, so only with it.
    if (cfg.mouse_lock) st::overlay::input::SetMouseLock(true);

    // In-game debug menu (Direct3D 12 overlay). Installed before anything that
    // can fail below, so the menu's Status tab can show why co-op is off. Name tags draw through
    // it too (docs/real-partner-body.md section 10): with debug_menu=0 it is installed for them
    // alone, without the menu (no toggle key, no window hooks).
    // The host-held save session's screens (the guest's waiting screen, the notices) need the overlay with its input
    // hooks: on for that session even with debug_menu=0.
    const bool coop_screens = st::coop::Active();
    const bool menu = cfg.debug_menu || local != st::sandbox::LocalInput::off || !cfg.local_window.empty() || coop_screens || cfg.split.player;  // the window work
    if (coop_screens && !cfg.debug_menu) st::Log("[mod] host_save: the overlay is on for the co-op screens (debug_menu=0 asked for none)");
    const bool tags = cfg.name_tags && (cfg.role == st::Role::host || cfg.role == st::Role::guest || cfg.role == st::Role::echo);
    // host_save=0 for a host / guest: the amber "Co-op features OFF" notice needs the overlay (no menu without debug_menu);
    // round 40: only as the developer's banner box (overlay_banners=1), the player's notices are info-log lines.
    const bool notice = st::coop::PlainNoticeWanted() && cfg.overlay_banners;
    if (menu || tags || notice) {
        st::overlay::Options ov;
        ov.menu = menu;
        ov.game_font = cfg.name_tag_game_font;
        // round 40 (native UI): the "F9: debug menu" toast only with startup_hint=1 or in the Local test (two windows, one PC)
        ov.startup_hint = menu && (cfg.startup_hint || local != st::sandbox::LocalInput::off || !cfg.local_window.empty());
        ov.banners = cfg.overlay_banners;  // round 40: the co-op banner box, a developer view
        ov.draw_over_layers = cfg.overlay_layers;  // GitHub issue #4
        ov.device_lost = &st::gpureport::OnDeviceLost;
        ov.toggle_vk = cfg.debug_menu_vk;
        ov.mod_dir = mod_dir;
        ov.build = ST_BUILD_ID;
        ov.automation = st::automation::Enabled() && st::automation::IsolateRequested();
        // ds.exe exits(0) when d3d12.dll is already loaded before its own device
        // creation (check at 0x1419A6CE9), and the overlay loads d3d12.dll. So the
        // overlay always waits until the game has loaded it itself (every mode, not
        // only hidden runs: v0.2.0 quit on normal launches because of this).
        const bool overlay_ok = st::automation::WaitForGameD3D12(
            120000, local != st::sandbox::LocalInput::off || !cfg.local_window.empty() || st::automation::Enabled());
        if (!overlay_ok || !st::overlay::Install(ov)) st::Log("[mod] debug menu unavailable this run (see [overlay] above)");
        else if (!menu) st::Log("[mod] overlay installed for the %s only (debug_menu=0)", tags ? "name tags" : "co-op features notice");
    } else {
        st::Log("[mod] debug menu off (debug_menu=0)");
    }
    st::automation::Start(mod_dir, ST_BUILD_ID);  // no-op unless automation=1
    if (st::sandbox::MutexRenameInstalled())
        st::Log("[mod] second instance: mutex=renamed (%lu call(s) of ds.exe's single-instance check went to %s%s)",
                st::sandbox::MutexRenames(), st::sandbox::kAppMutex, st::sandbox::MutexSuffix(st::sandbox::MutexInstance()));

    // From here on an early return means the per-frame tick never runs: the co-op save session (installed above) is
    // stopped too, or the guest would sit behind a waiting screen and a gate nothing ever lifts.
    if (!st::game::Resolve()) {
        st::Log("[mod] this ds.exe build is not supported (functions not found): co-op disabled");
        st::debug::SetModState("ds.exe build not supported: game functions not found");
        st::coop::EmergencyStop("this game build is not supported (game functions not found)");
        return 0;
    }

    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        st::Log("[mod] MinHook init failed (%s)", MH_StatusToString(init));
        st::debug::SetModState("MinHook init failed");
        st::coop::EmergencyStop("MinHook init failed");
        return 0;
    }
    st::seqnull::Install(cfg.seq_null_guard);  // a sequence animation without its clip (seq_null_clip.hpp)
    // The real shared vehicles (vehicle_sync=5 with host_save=1; docs/real-partner-body.md section 23): their byte checks and
    // the pool detours (the guest's spawn gate, the eviction refusal) go in at start-up, before any world loads.
    st::vshare::Install(cfg);
    st::vdrive::Install(cfg);  // remote driving, ownership and state on the shared vehicles (section 23.11)
    // Shared structures (world_sync=1 with host_save=1; docs/world-sync.md): the online gate (also in every hidden run: nothing the
    // tests build may reach the game server), the byte checks and the build / dismantle detours, before any world loads.
    st::bossshare::PreHookChecks();  // the gauge post's bytes, before world_share hooks it (round 39 G49)
    st::wshare::Install(cfg);
    st::ride::Install(cfg);    // riding together on them (section 24)
    // the save guard: no save captures a carried passenger (section 24.12; the save processor's detour goes in now)
    if (st::ride::Active() || st::automation::Enabled()) st::saveguard::Install(cfg);
    // round 33: the guest never has a save: on a host-held save guest the game's own saves are refused by its no-save rule
    st::saveguard::InstallGuestRefuse(cfg);
    st::steamstats::Install(cfg);  // M1 G03: the guest's achievements / stats guard (hooks go in from the frame pump once steam_api is ready)
    st::vhit::Install(cfg);    // vehicle hits: the partner's vehicle knocks our Sam down (section 25; its damage-handler detour goes in now)
    st::shots::Install(cfg);   // the players' shots (docs/enemy-sync.md P3a): the bullet Enqueue detour, the replay damage filters
    st::esync::Install(cfg);   // enemy sync P1a (docs/enemy-sync.md 8): byte checks, the mirrors' Sam / NPC damage filters (after the shots')
    st::ecombat::Install(cfg); // enemy sync P2 (docs/enemy-sync.md 9): her hits on the host's enemies: the OnHit and MULE handler detours
    st::etarget::Install(cfg); // round 27 M2 / M3 (docs/enemy-sync.md 16): the partner stimulus / target pick keys (all off by default)
    st::ephit::Install(cfg);   // round 28 P1 / E2 (docs/enemy-sync.md 17 / 20): the attack probe; with enemy_partner_melee its detours go in now (after vhit's checks)
    st::roster::Install(cfg.role != st::Role::guest);  // who is player 0..7 (player_roster.hpp); two players need no message
    st::extragear::Install(cfg);  // more than two players: the further players' gear
    st::ff::Install(cfg);      // friendly fire (friendly_fire.hpp): the host's rule over CAPS3; FHIT rides enemy_combat's OnHit detour
    st::fun::Install(cfg);     // the Fun modes (fun.hpp): the host's fun_ keys; the rope's detour goes in now when it is wanted
    // round 28 P2 (truck_v3.hpp): the truck controller probe, read-only (key default 0); round 29 T2: STO1's handler and the capsule's
    // byte checks for the seated mirrors (vehicle_mule_v3 and vehicle_mule_seat)
    st::truckv3::Install(cfg.vehicle_truck_probe, cfg.vehicle_mule_v3 && cfg.vehicle_mule_seat);
    st::dev::Install(cfg);     // dev tools (dev_tools=1 / hidden runs): no hooks; byte checks on the first tick
    st::storyjump::Install(cfg);  // story jump tools: no hooks; byte checks on the first use (story_lab for the lab tier)
    st::storylock::Install(cfg);  // round 32 D (story_guest_lock=1, guest, host_save=1): the main order start / success refused
    st::nativeui::Install(cfg);   // round 40 (native_notices): the game's own info log for the mod's notices (byte checks; nothing hooked)
    st::missionwatch::Install(cfg);  // round 39 G45 (mission_watch, host_save=1): the mission graph's handler run hooked (logged, NODE, the guest's hold)
    st::bt::Install(cfg);      // the BT census (bt_probe) and the BT sync (round 28 B1, bt_sync=1|2: the voidout detour goes in now, byte-checked)
    st::odra::Install(cfg);    // round 28 P4 / O3 (odradek_probe=1 or odradek_scan_sync=1): byte checks, the scan state machine detour (FUN_14282B530)
    st::scene::Install(cfg);   // round 32 B (cutscene_sync): byte checks; the pause / skip / seek logging detours in hidden runs or with dev_tools
    st::orders::Install(cfg);  // round 39 G40 (order_relay, cutscene_sync): the host's orders on the guest's screen (read only, nothing hooked)
    st::cargostrip::Install(cfg);  // round 40 G50 (strip_order_cargo, guest, host_save=1): her copy of the order cargo after each load (byte-checked, nothing hooked)
    st::bbstate::Install(cfg);     // round 42 G64 (bb_state): this game's BB to the partner (BBS1), the partner's on its pod only (read only, byte-checked)
    st::ledger::Install(cfg);      // round 42 G63 (resource_ledger, host_save=1): the host pays for what the guest spends (byte-checked, world_share's detours)
    st::guestkit::Install(cfg);    // round 42 G62 (guest_kit, guest, host_save=1): her own kit across loads of the host's save (byte-checked, nothing hooked)
    st::guestcos::Install(cfg, mod_dir);  // GitHub issue #29 (guest_cosmetics, guest, host_save=1): her own cosmetics across loads (byte-checked, nothing hooked)
    st::gstate::Install(cfg, mod_dir);    // round 50 (r14, guest_state, host_save=1, both): the guest's saved state on the host's machine
    st::ping::Install(cfg);  // round 41 G60 (ping_relay): a new map marker pings the partner (her native marker 15 s / his info log)
    st::throws::Install(cfg);  // round 46 (throw_sync): throwables streamed and drawn as props (one byte-checked detour)
    st::war::Install(cfg);     // round 47 (M13 G111, war_gimmicks): the war sections' launchers frozen on her side, the census (one byte-checked detour)
    st::content::Install(cfg);  // round 47 (M13 G112 + G113, section_content): the story content / rematch watch, the post-game return (no hook)
    st::hey::Install(cfg);   // round 42 (hey_relay): the 'Hey' call played from the partner body (two byte-checked, return-address-filtered detours)
    st::likes::Install(cfg);  // round 48 (M14 G123, like_relay): the guest's likes shown on the host (byte checks only, no detour)
    st::plook::Install(cfg);  // round 48 (M14 G120 / G128, partner_look): the skeleton light and paint to the partner (byte checks only)
    st::setmatch::Install(cfg);  // round 48 (M14 G126, settings_match): the difficulty compared with the partner's (byte checks only)
    st::wcargo::Install(cfg);  // round 43 (M9 G68): cargo on the ground drawn in the partner's world, the host's cargo table
    st::handover::Install(cfg);  // round 43 (M9 G69): the host's pieces carried by the guest as proxies (after wcargo::Install)
    st::delivery::Install(cfg);  // round 43 (M9 G67): her delivery of his piece completed in his world (after handover::Install)
    st::vcargo::Install(cfg);    // round 43 (M9 G71): the host's cargo in shared vehicles (after wcargo / handover::Install)
    st::storeguard::Install(cfg);  // round 43 (M9 G70 + G72): her lockers, posts, MULE posts and recycling refused in her sandbox
    st::mtheft::Install(cfg);      // round 43 (M9 G73): a MULE's grab steals her proxy into his MULE post; the guest's MULE guard (after handover::Install)
    st::botshare::Install(cfg);    // round 44 (M10 G75): her copies of the host's bots held / mirrored, her bot dispatch refused
    st::carshare::Install(cfg);    // round 44 (M10 G76): the floating carriers shared (CAR1 type 53; after vshare::Install)
    st::vbattery::Install(cfg);    // round 44 (M10 G83): the VOWN owner's battery (VBT1 type 54; after vshare / vdrive::Install)
    st::garage::Install(cfg);      // round 44 (M10 G82): the parking census (PARK type 55) and her store guard (after vshare::Install)
    st::pmap::Install(cfg);  // round 41 G59 (partner_map_marker, guest, host_save=1): the host on her map as a native user marker (never on the host)
    st::farapart::Install(cfg);  // round 41 G61 (far_notice, guest, host_save=1): the host far away / back in range as info-log lines (farapart::)
    st::ordertimers::Install(cfg);  // round 39 G46 (order_relay, cutscene_sync): the order timers in ORD1; the guest's timer hold (its update hooked) and sync
    st::cutfollow::Install(cfg);  // round 33 S3 (cut_follow, host_save=1): the host's network start detours (story_jump's checks first)
    st::moviefollow::Install(cfg);  // GitHub issue #2 extra D3 (cut_movie_follow): the host's private-room flashbacks in her own room (nothing hooked)
    st::movefade::Install(cfg);     // GitHub issue #27 (move_fade): the game's own screen fade over an automatic move (nothing hooked)
    st::bosssync::Install(cfg);   // round 34 F / G (boss_sync=1, host or guest or a hidden run): the boss buff's byte checks and applier detours
    st::bossshare::Install(cfg);  // round 35 S1 (boss_share=1, host or guest): the shared Cliff's byte checks (nothing hooked)
    st::bossprobe::Install(cfg);  // round 34 P0a (boss_probe=1 with dev tools): the read-only amount / stun detours, byte-checked
    st::bpuppet::Install(cfg);    // round 35 puppet Higgs, probe 1 and Build 1 (boss_puppet 0 / 1 / 3 / 4): the role and the tools gate (nothing hooked)
    st::bosswatch::Install(cfg);  // round 34 H (boss_watch=1): the watchdog's keys (no game address, nothing hooked)
    // Real partner body (docs/real-partner-body.md): the pose hook goes in at start-up, never
    // mid-game (enabling a hook suspends every thread while job threads may be inside it).
    if (cfg.partner_body == st::PartnerBody::real || cfg.pose_hook) st::realbody::InstallHook();
    // Audio probe (docs/audio-research.md section 9, Phase 0): logging only, at start-up like the pose hook.
    if (cfg.audio_probe) st::audioprobe::Install();
    // Self voice (docs/audio-research.md section 9, Phase 1): Sam's voice muted for a player who is not Sam. After the
    // probe (which then owns the talk-handler hook and asks self_voice first); nothing is hooked for self_voice=sam.
    // Partner voice (section 15, Phase 2; voice_sync=1): the same talk hook copies the local player's talks, and the
    // subtitle hook drops the partner's subtitles (voice_subtitles=0).
    st::selfvoice::Install(cfg.self_voice, cfg.my_character, cfg.voice_sync);
    st::pvoice::Install(cfg);
    // Round 39 (M5 G48, sub_relay=1, cutscene_sync=1): the host's subtitle lines in the guest's own subtitles: the byte checks, the
    // subtitle hook if pvoice did not install it (its observer), the host's removal hook. At start-up like the other hooks.
    st::subrelay::Install(cfg);
    // Partner sounds (section 16, Phase 3; sound_sync=1): the Wwise event mirror, after the probe (which then owns the
    // Wwise and play-path hooks and forwards to it); nothing is hooked for sound_sync=0.
    st::psound::Install(cfg);
    // A muted talk runs and only its voice post is silenced when a PostEvent detour calls selfvoice::PrePost (partner_sound
    // installs one for it even with sound_sync=0); otherwise the talk is dropped (docs/audio-research.md section 17).
    st::selfvoice::PostHookReady(st::psound::PostHooked());

    void* target = reinterpret_cast<void*>(st::game::Get().SteamRunCallbacksWrapper);
    MH_STATUS s = MH_CreateHook(target, reinterpret_cast<void*>(&HookedRunCallbacks), reinterpret_cast<void**>(&g_original));
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        st::Log("[mod] could not hook the frame pump (%s): co-op disabled", MH_StatusToString(s));
        st::debug::SetModState("frame pump hook failed: no tick, actions never run");
        st::coop::EmergencyStop("the frame pump could not be hooked (no per-frame tick)");
        // the real shared vehicles' detours went in above: they pass everything through from now on (no tick ever runs)
        st::vshare::EmergencyStop();
        st::wshare::EmergencyStop();
        st::vdrive::EmergencyStop();
        st::ride::EmergencyStop();
        st::vhit::EmergencyStop();
        return 0;
    }
    st::Log("[mod] frame pump hooked");
    if (cfg.frame_cap) {
        g_frame_cap.store(cfg.frame_cap);
        st::Log("[mod] frame_cap=%u: the game thread waits so this game shows at most %u frames per second", cfg.frame_cap, cfg.frame_cap);
    }

    const bool net = cfg.role == st::Role::host || cfg.role == st::Role::guest;
    if (net) {
        st::steam::WantSessionRequests(cfg.role == st::Role::host && cfg.transport == st::Transport::steam);
        st::steam::SetShutdownHandler([] {
            st::link::Shutdown();
            Sleep(100);  // the transport sends CLOSE, closes the session and parks
        });
        st::link::AllowTestImpairment(st::automation::Enabled());
        st::invite::Init(cfg, game_dir);  // round 48 (M14 G25): rich presence and join requests (before Pump registers 337)
        if (!st::link::Start(cfg)) st::Log("[mod] link did not start; see the reason above");
        st::visit::Install(cfg);  // friendly visits (visits=1 / visit=1 only; docs/coop-session.md "Friendly visits")
    }
    st::sync::Init(cfg, mod_dir);
    g_sync_enabled.store(true, std::memory_order_release);
    st::debug::SetModState("ready");
    st::Log("[mod] ready (%s). Hotkeys in game: F6 = log positions, F7 = respawn partner%s", st::RoleName(cfg.role),
            cfg.debug_menu && st::overlay::Installed() ? ", debug menu key (default F9)" : "");
    return 0;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        // Only ds.exe gets the mod; anything else that happens to load this
        // winhttp.dll (it forwards everything) just gets plain WinHTTP.
        if (HostIsDeathStranding()) {
            // Hidden test runs (session.ini automation=1): the user's saves are redirected
            // to a scratch copy before ds.exe's own code runs; when that cannot be done the
            // process ends here (st::automation::EarlyInit). No-op otherwise.
            st::automation::EarlyInit();
            HANDLE t = CreateThread(nullptr, 0, &Bootstrap, nullptr, 0, nullptr);
            if (t) CloseHandle(t);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        st::overlay::input::ReleaseMouseLockAtExit();  // the mouse lock's clip never outlives the game (no-op without it)
    }
    return TRUE;
}
