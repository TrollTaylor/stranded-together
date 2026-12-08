// Round 39 (M5 G47): the guest's diff around a followed cutscene. See cut_diff.hpp and docs/coop-session.md "After a followed
// cutscene".
#include "cut_diff.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "coop_session.hpp"
#include "log.hpp"
#include "order_relay.hpp"
#include "partner_source.hpp"
#include "scene_rules.hpp"
#include "steam_stats.hpp"
#include "story_lock.hpp"
#include "story_rules.hpp"
#include "story_state.hpp"

namespace st::cutdiff {
namespace {
namespace mem = partner::mem;
namespace sr = storyrules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// DSPlayerSystem_sExportedAddChiralCrystalCount(int) 0x1426E6530: mov rbx, [0x147BE7980] (the player system); the count at
// +0x1B7C, clamped to the cap at +0x1B80 (dev_tools.cpp's give reads the same field).
constexpr std::uintptr_t kAddChiral = 0x1426E6530, kAddChiralLoad = 0x1426E653A, kPlayerSystem = 0x147BE7980;
constexpr std::uintptr_t kCrystals = 0x1B7C;
constexpr char kAddChiralSig[] =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 1D ?? ?? ?? ?? 8B F9 E8 ?? ?? ?? ?? 4C 8B C0 48 85 C0 74 2D 8B 93 7C 1B 00 00 03 D7 79 04 33 D2 EB 0B "
    "8B 83 80 1B 00 00 3B D0 0F 4F D0 89 93 7C 1B 00 00";

struct Cfg {
    bool on = false;
    int lock_s = sr::kSceneLockDefaultS;
    bool crystals_ok = false;
    int resync_lock_s = sr::kResyncLockDefaultS;  // issue #2 r5 stage 3: cut_resync_lock_s (set whatever cut_diff says)
} g_cfg;
bool g_installed = false;

enum class Phase : std::uint8_t { idle, playing, ended, window };
struct State {
    Phase phase = Phase::idle;
    std::uint32_t cut_no = 0;     // the host's cut number of the followed cutscene
    std::uint32_t snap_cut = 0;   // the cut the before snapshot is for (BeforeStart, once per cut)
    bool snapped = false;
    sr::SceneSnap before, end;
    char scene[64] = {};
    double start_ms = 0, end_ms = 0, diff_at = 0;
    double window_until = 0;      // the tick clock (now_ms) end of the wide window
    bool wide = false, extended = false;
    unsigned wide_all0 = 0, wide_only0 = 0;
    unsigned scenes = 0;
} g_st;

// GitHub issue #2 r5 stage 3: the containment of a diverged copy (game thread) and its relay hold (any thread: GetTickCount64, 0
// none, kHeldOpen while the copy runs), the resync window (game thread)
constexpr unsigned long long kHeldOpen = ~0ull;
std::atomic<unsigned long long> g_relay_until{0};
struct Containment {
    bool on = false;
    std::uint32_t cut_no = 0;
    bool ended = false;
    unsigned long long stats_until = 0;   // the stats block's end without a resync (its copy's end + 10 s)
    const char* why = "";
    std::uint32_t world = 0;              // review fix: coop::LocalWorldSerial at its start (sr::ContainStale)
    double since_ms = 0;
} g_ct;
sr::ResyncWindow g_rw;
bool g_rw_wide = false;   // the wide lock is on for the resync window (not suspended by a followed cutscene)
unsigned g_rw_all0 = 0, g_rw_only0 = 0;

unsigned long long TickNow() noexcept { return GetTickCount64(); }
// The resync window's end on story_lock's / steam_stats' clock (GetTickCount64) from the tick clock's `now`.
unsigned long long RwUntilTick(double now) noexcept {
    const double left = sr::ResyncWindowUntil(g_rw) - now;
    return TickNow() + static_cast<unsigned long long>(left > 0 ? left : 0);
}
// The wide lock for the resync window (until its cap; the load ends it first)
void RwWideOn(double now, const char* how) noexcept {
    if (!g_rw.on || g_rw_wide) return;
    if (!storylock::Active()) {
        Log("[story] cut resync: the wide lock is not available (the guest lock is off): her orders are not held until the host's save loads");
        g_rw_wide = true;   // said once
        return;
    }
    storylock::SetWide(RwUntilTick(now), "until the host's save loads here (cut resync)");
    if (!g_st.wide) {
        g_st.wide_all0 = storylock::WideRefusedCount();
        g_st.wide_only0 = storylock::WideOnlyCount();
    }
    g_st.wide = true;
    g_st.window_until = sr::ResyncWindowUntil(g_rw);
    g_rw_wide = true;
    Log("[story] cut resync: the wide lock stays on until the host's save loads here (host cut #%u; %s; at most %.0f s more)", g_rw.cut_no, how,
        (sr::ResyncWindowUntil(g_rw) - now) / 1000.0);
}
void RelayHold(unsigned long long until, const char* how) noexcept {
    const unsigned long long was = g_relay_until.load();
    g_relay_until.store(until);
    if (until == kHeldOpen && was != kHeldOpen) Log("[story] cut resync: her delivery / GBUILD / hand-over relays held (%s)", how);
}

sr::SceneSnap Snap() noexcept {
    sr::SceneSnap s;
    s.world = coop::LocalWorldSerial();
    sr::Summary sum;
    if (story::ReadNow(&sum)) sr::SnapStory(s, sum);
    s.held_read = orders::SamHeld(&s.held, &s.order_pieces, &s.held_crc);
    if (g_cfg.crystals_ok) {
        const std::uintptr_t ps = mem::Q(A(kPlayerSystem));
        std::int32_t c = 0;
        if (ps && mem::Rd(ps + kCrystals, c)) {
            s.crystals_read = true;
            s.crystals = c;
        }
    }
    return s;
}

// The wide lock until now + lock_s (both clocks: story_lock's GetTickCount64, our tick's now_ms).
const char* OpenWindow(double now) noexcept {
    if (g_rw.on) {   // issue #2 r5 stage 3: a cut resync waits: the wide lock until the host's save loads (its cap)
        if (!storylock::Active()) return "not available (the guest lock's detours are not in: story_guest_lock=0 or its byte checks failed)";
        g_rw_wide = false;
        RwWideOn(now, "re-opened at the end of a followed cutscene");
        return nullptr;
    }
    if (g_cfg.lock_s <= 0) return "off (cut_diff_lock_s=0)";
    if (!storylock::Active()) return "not available (the guest lock's detours are not in: story_guest_lock=0 or its byte checks failed)";
    storylock::SetWide(GetTickCount64() + 1000ull * static_cast<unsigned>(g_cfg.lock_s), "after a followed cutscene");
    g_st.window_until = sr::SceneLockUntil(now, g_cfg.lock_s);
    if (!g_st.wide) {
        g_st.wide_all0 = storylock::WideRefusedCount();
        g_st.wide_only0 = storylock::WideOnlyCount();
    }
    g_st.wide = true;
    return nullptr;
}

void CloseWindow(const char* how) noexcept {
    if (!g_st.wide) return;
    storylock::SetWide(0, nullptr);
    g_st.wide = false;
    g_rw_wide = false;
    Log("[story] cut diff: the wide lock is over (host cut #%u; %s): %u order call(s) refused in it, %u of them by it alone", g_st.cut_no, how,
        storylock::WideRefusedCount() - g_st.wide_all0, storylock::WideOnlyCount() - g_st.wide_only0);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    g_cfg.resync_lock_s = sr::ClampResyncLockS(cfg.cut_resync_lock_s);
    if (!cfg.cut_diff) {
        Log("[story] cut diff off (cut_diff=0)");
        return;
    }
    g_cfg.on = true;
    g_cfg.lock_s = cfg.cut_diff_lock_s;
    g_cfg.crystals_ok = mem::CodeMatches(A(kAddChiral), kAddChiralSig) && mem::RipTarget(A(kAddChiralLoad), 3, 7) == A(kPlayerSystem);
    if (!g_cfg.crystals_ok) Log("[story] cut diff: byte check FAILED: AddChiralCrystalCount 0x1426E6530 / its player system global: the crystals are not read");
    char lock[160];
    if (g_cfg.lock_s <= 0) std::snprintf(lock, sizeof(lock), "off (cut_diff_lock_s=0)");
    else if (!storylock::Active()) std::snprintf(lock, sizeof(lock), "not available (the guest lock is off)");
    else std::snprintf(lock, sizeof(lock), "%d s after its end: every order's start and success refused", g_cfg.lock_s);
    Log("[story] cut diff on (guest: her story, Sam's baggage and chiral crystals before each followed cutscene, at its end and %.0f s after; "
        "the wide lock %s; crystals %s)",
        sr::kSceneDiffAfterMs / 1000.0, lock, g_cfg.crystals_ok ? "read" : "NOT read");
}

void BeforeStart(double now_ms, std::uint32_t cut_no) noexcept {
    (void)now_ms;
    if (!g_cfg.on || (g_st.snapped && g_st.snap_cut == cut_no)) return;
    g_st.before = Snap();
    g_st.snap_cut = cut_no;
    g_st.snapped = true;
}

void Started(double now_ms, std::uint32_t cut_no, const char* scene) noexcept {
    if (!g_cfg.on) return;
    if (g_st.phase == Phase::playing)
        Log("[story] cut diff: the end of the followed cutscene host cut #%u was not seen here (its plan was replaced): no diff of it", g_st.cut_no);
    if (g_st.phase == Phase::ended)
        Log("[story] cut diff: the next followed cutscene starts: the %.0f s diff of host cut #%u is not taken", sr::kSceneDiffAfterMs / 1000.0, g_st.cut_no);
    if (g_rw.on && g_st.wide) {   // issue #2 r5 stage 3 (critic C9): suspended while it plays; its end re-opens it
        storylock::SetWide(0, nullptr);
        g_st.wide = false;
        g_rw_wide = false;
        Log("[story] cut resync: the wide lock is suspended while the next followed cutscene plays (host cut #%u); the cut resync for host cut #%u "
            "still waits for the host's save",
            cut_no, g_rw.cut_no);
    } else {
        CloseWindow("the next followed cutscene starts");
    }
    if (!g_st.snapped || g_st.snap_cut != cut_no) BeforeStart(now_ms, cut_no);
    g_st.phase = Phase::playing;
    g_st.cut_no = cut_no;
    g_st.start_ms = now_ms;
    g_st.extended = false;
    std::snprintf(g_st.scene, sizeof(g_st.scene), "%s", scene && *scene ? scene : "?");
    ++g_st.scenes;
    char t[700];
    sr::FormatSceneSnap(g_st.before, t, sizeof(t));
    Log("[story] cut diff: before the followed cutscene (host cut #%u, %s; #%u here): %s", cut_no, g_st.scene, g_st.scenes, t);
}

// GitHub issue #2 extra D2: the order mirror's starts in her world (the host's state) neither extend the wide lock nor ask a resync.
void Discount(sr::SceneDiff& d, const sr::SceneSnap& a, const sr::SceneSnap& b, const char* when) noexcept {
    std::uint64_t ids[16] = {};
    const int n = storylock::MirroredIds(ids, 16);
    const unsigned moved0 = d.moved;
    const int k = sr::MirrorDiscount(d, a, b, ids, n);
    if (k > 0)
        Log("[story] cut diff: %s: %d order start(s) the order mirror made from the host's not counted (moved 0x%X -> 0x%X)", when, k, moved0, d.moved);
}

bool Ended(double now_ms, std::uint32_t cut_no) noexcept {
    EndContain(now_ms, cut_no);   // issue #2 r5 stage 3: its containment's 10 s tail
    if (!g_cfg.on || g_st.phase != Phase::playing || cut_no != g_st.cut_no) return false;
    g_st.snapped = false;
    g_st.end = Snap();
    g_st.end_ms = now_ms;
    g_st.diff_at = now_ms + sr::kSceneDiffAfterMs;
    g_st.phase = Phase::ended;
    sr::SceneDiff d = sr::DiffScenes(g_st.before, g_st.end);
    Discount(d, g_st.before, g_st.end, "at its end");
    char t[700];
    sr::FormatSceneDiff(d, g_st.before, g_st.end, t, sizeof(t));
    const char* off = OpenWindow(now_ms);
    char lock[200];
    if (off) std::snprintf(lock, sizeof(lock), "the wide lock %s", off);
    else if (g_rw.on) std::snprintf(lock, sizeof(lock), "the wide lock: every order's start and success refused until the host's save loads (cut resync)");
    else std::snprintf(lock, sizeof(lock), "the wide lock: every order's start and success refused for %d s", g_cfg.lock_s);
    Log("[story] cut diff: the followed cutscene is over (host cut #%u, %s; %.1f s): at its end: %s; %s", g_st.cut_no, g_st.scene,
        (now_ms - g_st.start_ms) / 1000.0, t, lock);
    return d.compared && d.moved != 0;
}

void Contain(double now_ms, std::uint32_t cut_no, const char* why) noexcept {
    const bool again = g_ct.on && !g_ct.ended && g_ct.cut_no == cut_no;
    g_ct.on = true;
    g_ct.cut_no = cut_no;
    g_ct.ended = false;
    g_ct.stats_until = 0;
    g_ct.why = why ? why : "?";
    if (!again) {
        g_ct.world = coop::LocalWorldSerial();
        g_ct.since_ms = now_ms;
    }
    RelayHold(kHeldOpen, g_ct.why);
    // the stats block while it runs (a followed cutscene never outlasts the 10 min watch) and the window after it
    steamstats::SetResyncWindow(TickNow() + 600000ull + 1000ull * static_cast<unsigned>(g_cfg.resync_lock_s), g_ct.why);
    if (!again)
        Log("[story] cut resync: containment on (host cut #%u: %s): her delivery / GBUILD / hand-over relays held and Steam stats blocked until its end "
            "+ %.0f s",
            cut_no, g_ct.why, sr::kResyncRelayTailMs / 1000.0);
}

void EndContain(double now_ms, std::uint32_t cut_no) noexcept {
    (void)now_ms;
    if (!g_ct.on || g_ct.ended || g_ct.cut_no != cut_no) return;
    g_ct.ended = true;
    const unsigned long long tail = TickNow() + static_cast<unsigned long long>(sr::kResyncRelayTailMs);
    RelayHold(tail, "");
    g_ct.stats_until = tail;
    if (!g_rw.on) steamstats::SetResyncWindow(tail, g_ct.why);
    Log("[story] cut resync: containment (host cut #%u): her copy is over: relays held and stats blocked %.0f s more%s", cut_no,
        sr::kResyncRelayTailMs / 1000.0, g_rw.on ? " (the stats block stays until the host's save loads: a cut resync waits)" : "");
}

void ResyncAsked(double now_ms, std::uint32_t cut_no, const char* why) noexcept {
    const bool again = g_rw.on;
    sr::ResyncWindowOpen(g_rw, now_ms, cut_no, coop::LocalWorldSerial(), g_cfg.resync_lock_s);
    if (!again) {
        g_rw_all0 = storylock::WideRefusedCount();
        g_rw_only0 = storylock::WideOnlyCount();
    }
    // her relays: a containment of this cut holds them already; else (the end diff's reason) its 10 s tail from now
    if (g_relay_until.load() == 0) RelayHold(TickNow() + static_cast<unsigned long long>(sr::kResyncRelayTailMs), "");
    steamstats::SetResyncWindow(RwUntilTick(now_ms), why);
    Log("[story] cut resync: the resync window opens (host cut #%u: %s): her wide lock and the Steam stats block stay on until the host's save loads "
        "here (world #%u now; at most %d s)",
        cut_no, why ? why : "?", g_rw.world, g_rw.lock_s);
    if (g_st.phase == Phase::playing) return;   // a followed cutscene plays: its end opens the wide lock (Ended)
    g_rw_wide = false;
    RwWideOn(now_ms, "after the ask");
}

void HostCutEnded(double end_ms, std::uint32_t cut_no) noexcept {
    if (!g_rw.on || g_rw.cut_no != cut_no) return;
    const double was = g_rw.from_ms;
    sr::ResyncWindowHostEnd(g_rw, end_ms);
    if (g_rw.from_ms != was && g_rw_wide && g_st.wide && storylock::Active()) storylock::SetWide(RwUntilTick(end_ms), "until the host's save loads here (cut resync)");
}

bool RelaysHeld() noexcept {
    const unsigned long long u = g_relay_until.load();
    return u != 0 && (u == kHeldOpen || GetTickCount64() < u);
}

bool ResyncPending() noexcept { return g_rw.on; }

// issue #2 r5 stage 3: the containment's tail, the resync window's end (the load or its cap)
void ResyncTick(double now_ms) noexcept {
    // review fix (r5 finding 1): a containment its copy's end never reached ends when her world was replaced, or at its cap
    if (st::scenerules::ContainStale(g_ct.on, g_ct.ended, g_ct.world, coop::LocalWorldSerial(), g_ct.since_ms, now_ms)) {
        Log("[story] cut resync: containment (host cut #%u): its copy's end was never seen (%s): ended now", g_ct.cut_no,
            g_ct.world != coop::LocalWorldSerial() ? "her world was replaced" : "its cap is up");
        EndContain(now_ms, g_ct.cut_no);
    }
    const unsigned long long ru = g_relay_until.load();
    if (ru != 0 && ru != kHeldOpen && TickNow() >= ru) {
        g_relay_until.store(0);
        Log("[story] cut resync: her relays go again (host cut #%u's containment is over)", g_ct.cut_no);
    }
    if (g_ct.on && g_ct.ended && !g_rw.on && g_ct.stats_until && TickNow() >= g_ct.stats_until) {
        g_ct.stats_until = 0;
        g_ct.on = false;
        steamstats::SetResyncWindow(0, "its copy is over + 10 s, no cut resync asked");
    }
    if (!g_rw.on) return;
    const std::uint32_t world = coop::LocalWorldSerial();
    const sr::ResyncWindowEnd e = sr::ResyncWindowTick(g_rw, now_ms, world);
    if (e == sr::ResyncWindowEnd::none) {
        if (!g_rw_wide && g_st.phase != Phase::playing) RwWideOn(now_ms, "re-opened");
        return;
    }
    char how[160];
    if (e == sr::ResyncWindowEnd::loaded)
        std::snprintf(how, sizeof(how), "the host's save loaded here (world #%u -> #%u)", g_rw.world, world);
    else
        std::snprintf(how, sizeof(how), "its cap is up (%d s; no load of the host's save came: his follow save gives up at 300 s)", g_rw.lock_s);
    const std::uint32_t cut_no = g_rw.cut_no;
    g_rw = sr::ResyncWindow{};
    Log("[story] cut resync: the resync window is over (host cut #%u): %s: %u order call(s) refused in it, %u of them by the wide lock alone", cut_no, how,
        storylock::WideRefusedCount() - g_rw_all0, storylock::WideOnlyCount() - g_rw_only0);
    CloseWindow(e == sr::ResyncWindowEnd::loaded ? "the host's save loaded" : "the cut resync's cap");
    g_rw_wide = false;
    if (e == sr::ResyncWindowEnd::loaded) {   // her world is the host's again: nothing of the diverged copy is left
        if (g_relay_until.load() != 0) {
            g_relay_until.store(0);
            Log("[story] cut resync: her relays go again (the host's save loaded)");
        }
        g_ct = Containment{};
        steamstats::SetResyncWindow(0, how);
    } else if (g_ct.on && g_ct.ended && g_ct.stats_until && TickNow() < g_ct.stats_until) {
        steamstats::SetResyncWindow(g_ct.stats_until, g_ct.why);
    } else {
        if (!(g_ct.on && !g_ct.ended)) g_ct = Containment{};
        if (!g_ct.on) steamstats::SetResyncWindow(0, how);
    }
}

void Tick(double now_ms) noexcept {
    ResyncTick(now_ms);
    if (!g_cfg.on) return;
    if (g_st.phase == Phase::ended && now_ms >= g_st.diff_at) {
        const sr::SceneSnap after = Snap();
        sr::SceneDiff d = sr::DiffScenes(g_st.before, after);
        Discount(d, g_st.before, after, "30 s after it");
        char t[700], a[700];
        sr::FormatSceneDiff(d, g_st.before, after, t, sizeof(t));
        sr::FormatSceneSnap(after, a, sizeof(a));
        Log("[story] cut diff: %.0f s after the followed cutscene (host cut #%u, %s): %s; now: %s", sr::kSceneDiffAfterMs / 1000.0, g_st.cut_no,
            g_st.scene, t, a);
        g_st.phase = Phase::window;
        if (sr::SceneLockExtends(d, g_st.extended) && !g_rw.on) {
            g_st.extended = true;
            const char* off = OpenWindow(now_ms);
            if (off) Log("[story] cut diff: her game moved after the followed cutscene (host cut #%u): the wide lock %s", g_st.cut_no, off);
            else Log("[story] cut diff: her game moved after the followed cutscene (host cut #%u): the wide lock goes on %d s more", g_st.cut_no, g_cfg.lock_s);
        }
    }
    if (g_st.phase == Phase::window || g_st.phase == Phase::ended) {
        if (g_st.wide && !g_rw.on && now_ms >= g_st.window_until && (g_st.phase == Phase::window || g_st.window_until < g_st.diff_at))
            CloseWindow("its time is up");
        if (g_st.phase == Phase::window && !g_st.wide) g_st.phase = Phase::idle;
    }
}

}  // namespace st::cutdiff
