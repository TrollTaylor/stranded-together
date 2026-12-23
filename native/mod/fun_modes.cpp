// The Fun modes that have no file of their own (fun.hpp): BONK, OVERCAFFEINATED / MOLASSES and SHARED PAIN.
//
// * BONK: friendly_fire's query lane sees our own punch land on a partner's body (OnOwnPunch), the event tells his game, and that
//   game strikes its own Sam with the vehicle's tackle (OnEvent). Nobody loses health: ride_together's window is open meanwhile.
// * OVERCAFFEINATED / MOLASSES: one entry in the game's own time scale list, for the world, the players and the camera alike.
// * SHARED PAIN: each game watches its own Sam's health and tells what he lost; the others take their share off theirs.
//
// Nothing here runs, reads or logs while its mode is off.
//
// There is no BIG HEADS: the scale of the head joint (Sam's joint 31) is not one: the face and the hair follow the facial rig's
// own pose, so nobody's head grows, and on our own Sam it tears his suit's mesh for the rest of the game (docs/coop-session.md).
#include "fun.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "config.hpp"
#include "extra_bodies.hpp"
#include "friendly_fire.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "ride_together.hpp"
#include "tether.hpp"

namespace st::fun::modes {
namespace mem = partner::mem;

namespace {

// ---------------------------------------------------------------- the pace
// The player system's time scale list (0x1426C6E80 works it out each update): one entry is a scale for the world, the player and the
// camera with an end of its own. The list is kept from the highest priority number down (0x1426874E0) and its first entry counts, so
// the game's own slow motion (0x80) wins over ours (0x10) and ours comes back after it; a cutscene takes ours out of the list.
// Entries run out by themselves: the mod dead or stopped, the pace is the game's again within kHoldS.
constexpr std::uintptr_t kPlayerSystem = 0x147BE7980, kAdd = 0x1426B4F10, kAddTo = 0x1426874E0, kRemove = 0x14268C060, kGameModule = 0x147BE6318;
constexpr float kHoldS = 5.0f;
constexpr double kRenewMs = 4000.0;
#pragma pack(push, 1)
struct ScaleReq {
    float world;       // +0
    float player;      // +4
    float camera;      // +8
    float seconds;     // +0xC
    float blend_in;    // +0x10
    float end[3];      // +0x14: the three scales to end at
    float zero0[2];    // +0x20
    float blend_out;   // +0x28
    std::uint8_t in_cutscene, pad[3];  // +0x2C: 0: a cutscene takes it out
    std::uint64_t curve[3];            // +0x30
    std::uint64_t zero1;               // +0x48
    std::int64_t owner;                // +0x50: -1 nobody
    std::uint32_t priority;            // +0x58
    std::uint32_t pad2;
};
#pragma pack(pop)
static_assert(sizeof(ScaleReq) == 0x60, "the time scale request");

int g_checked = 0;  // 0 not yet, 1 ok, -1 differs or faulted
int g_handle = -1;
float g_scale = 1.0f;
bool g_world = false;  // the entry is for the world and the camera too, not only for our player
double g_renew_at = 0, g_until = 0;

std::uintptr_t A(std::uintptr_t va) noexcept { return va - 0x140000000ull + mem::Base(); }
bool Checked() noexcept {
    if (g_checked == 0) {
        const bool ok = mem::CodeMatches(A(kAdd), "48 81 C1 F8 06 02 00 E9") && mem::RipTarget(A(kAdd) + 7, 1, 5) == A(kAddTo) &&
                        mem::CodeMatches(A(kRemove), "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8D 99 90 07 02 00");
        g_checked = ok ? 1 : -1;
        if (!ok) Log("[fun] no change of pace in this game: the game's time scale code differs");
    }
    return g_checked == 1;
}
// SEH thunks (no C++ object with a destructor in these frames; seh_guard leaves a fault under them to the __except).
bool TryAdd(std::uintptr_t fn, std::uintptr_t sys, const ScaleReq* r, int* handle) noexcept {
    __try {
        *handle = reinterpret_cast<int (*)(std::uintptr_t, const ScaleReq*)>(fn)(sys, r);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool TryRemove(std::uintptr_t fn, std::uintptr_t sys, int handle) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, int)>(fn)(sys, handle);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void PaceOff() noexcept {
    if (g_handle >= 0 && g_checked == 1) {
        const std::uintptr_t sys = mem::Q(A(kPlayerSystem));
        if (sys && !TryRemove(A(kRemove), sys, g_handle)) g_checked = -1, Log("[fun] the change of pace faulted at its end: no more of them this run");
    }
    g_handle = -1;
    g_scale = 1.0f;
    g_until = 0;
}
// Time runs `scale` times as fast until `until_ms`, for everything (`world`) or for our own player alone. Called again it changes the
// scale; Tick renews the entry.
bool Pace(float scale, bool world, double until_ms, double now) noexcept {
    if (!Checked() || !(scale >= 0.2f && scale <= 3.0f)) return false;
    const std::uintptr_t sys = mem::Q(A(kPlayerSystem));
    if (!sys) return false;
    ScaleReq r{};
    r.world = r.camera = world ? scale : 1.0f;
    r.player = scale;
    r.seconds = kHoldS;
    r.blend_in = g_handle >= 0 ? 0.0f : 0.3f;
    r.end[0] = r.end[1] = r.end[2] = 1.0f;
    r.blend_out = 0.3f;
    r.owner = -1;
    r.priority = 0x10;
    int h = -1;
    if (!TryAdd(A(kAdd), sys, &r, &h)) {
        g_checked = -1;
        Log("[fun] the change of pace faulted: no more of them this run");
        return false;
    }
    const int old = g_handle;
    g_handle = h;
    if (old >= 0 && old != h) TryRemove(A(kRemove), sys, old);  // the new one first, so there is no gap
    g_scale = scale;
    g_world = world;
    g_renew_at = now + kRenewMs;
    g_until = until_ms;
    return h >= 0;
}

// The mode: the entry follows the rule, tick by tick.
bool g_speed_on = false;
double g_speed_look = 0;  // when to read the game's clock back, once per change
void SpeedTick(double now) noexcept {
    if (g_speed_look > 0 && now >= g_speed_look) {
        g_speed_look = 0;
        float clock = 0;  // GameModule +0x184: what the game divides its own time step by to get real time (0x1426C6E80)
        const std::uintptr_t gm = mem::Q(A(kGameModule));
        if (gm && mem::Rd(gm + 0x184, clock)) Log("[fun] speed: the game's clock runs at %.0f %%", static_cast<double>(clock) * 100.0);
    }
    const int pct = Active(kBitSpeed) ? R().pace_pct : 100;
    if (pct == 100) {
        if (g_speed_on) {
            g_speed_on = false;
            PaceOff();
            g_speed_look = now + 1500.0;
            Log("[fun] speed: the game's own pace again");
        }
        return;
    }
    const float scale = static_cast<float>(pct) / 100.0f;
    if (g_speed_on && g_world && g_scale == scale && now < g_renew_at) return;
    if (g_checked < 0) return;  // said once, by Checked or at the fault
    const bool fresh = !g_speed_on || g_scale != scale;
    if (!Pace(scale, true, now + 2 * kRenewMs, now)) {
        g_speed_on = false;
        return;
    }
    g_speed_on = true;
    if (fresh) g_speed_look = now + 1500.0, Log("[fun] speed: everything runs at %d %% (entry %d)", pct, g_handle);
}

// ---------------------------------------------------------------- his health, for BONK's report and SHARED PAIN
// The player component's health object: +0xC0 the health, +0xC4 the full bar.
constexpr std::uintptr_t kSetHealth = 0x1427400F0, kSetHealthCall = 0x14273898E;
struct Health {
    std::uintptr_t obj = 0;
    float now = -1, full = 0;
};
Health ReadHealth(const void* sam) noexcept {
    Health h;
    const std::uintptr_t pc = sam ? mem::Q(reinterpret_cast<std::uintptr_t>(sam) + 0x54C0) : 0;
    h.obj = pc ? mem::Q(pc + 0x2E0) : 0;
    if (!h.obj || !mem::Rd(h.obj + 0xC0, h.now) || !mem::Rd(h.obj + 0xC4, h.full) || !std::isfinite(h.now) || !std::isfinite(h.full) || !(h.full > 1.0f) || h.now < 0) return {};
    return h;
}
bool TrySetHealth(std::uintptr_t fn, std::uintptr_t obj, float v) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, float, int, int)>(fn)(obj, v, 0, 1);  // 1: not in the game's damage statistics
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- BONK
BonkLimit g_bonk_out;
bool g_guard_asked = false;  // the health window's hook was asked for
struct Bonked {
    bool on = false;
    unsigned no = 0, from = 0;
    double at_ms = -1e18;
    double pos[3] = {};
    double way[2] = {};  // from the puncher to him
    float health = -1;
    unsigned kept = 0;   // the window's counter then
    double went = 0, up = 0;
} g_bonk;

void BonkTick(const TickIn& in) noexcept {
    if (R().On(kBitBonk) && !g_guard_asked && !in.sam) {
        // Riding together brings the window's hook; without it the hook goes in here, at the title screen at the latest.
        game::Entity* e = nullptr;
        if (!game::TryGetLocalPlayer(&e)) g_guard_asked = true, ride::InstallFallGuard();
    }
    if (!g_bonk.on) return;
    if (in.sam && in.sam_ok) {
        ride::FallGuard(reinterpret_cast<std::uintptr_t>(in.sam), 0);  // its log lines, and its end
        const double dx = in.pos[0] - g_bonk.pos[0], dy = in.pos[1] - g_bonk.pos[1];
        g_bonk.went = std::max(g_bonk.went, std::hypot(dx, dy));
        g_bonk.up = std::max(g_bonk.up, in.pos[2] - g_bonk.pos[2]);
    }
    if (in.now_ms - g_bonk.at_ms < kBonkGuardMs + 100.0) return;
    g_bonk.on = false;
    const Health h = ReadHealth(in.sam_ok ? in.sam : nullptr);
    const double dx = in.pos[0] - g_bonk.pos[0], dy = in.pos[1] - g_bonk.pos[1];
    Log("[fun] bonk #%u from p%u is over: he went %.2f m (%.2f m away from the puncher), up %.2f m; health %.1f -> %.1f, the game's writes to it dropped %u", g_bonk.no, g_bonk.from,
        g_bonk.went, dx * g_bonk.way[0] + dy * g_bonk.way[1], g_bonk.up, static_cast<double>(g_bonk.health), static_cast<double>(h.now), ride::FallGuardBlocked() - g_bonk.kept);
}

void Bonk(unsigned from, const StfEvent& e, const TickIn& in) noexcept {
    Peer p;
    const bool there = GetPeer(from, &p) && p.placed;
    BonkIn b;
    b.since_ms = in.now_ms - g_bonk.at_ms;
    b.on_rope = tether::OnRope();
    b.carried = ride::Carried();
    if (there) b.dist_m = std::sqrt((p.pos[0] - in.pos[0]) * (p.pos[0] - in.pos[0]) + (p.pos[1] - in.pos[1]) * (p.pos[1] - in.pos[1]) + (p.pos[2] - in.pos[2]) * (p.pos[2] - in.pos[2]));
    const char* why = BonkBlock(b);
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(in.sam);
    const Health h = ReadHealth(in.sam);
    const unsigned kept = ride::FallGuardBlocked();
    // No health lost is the mode's promise: without the window there is no knock-down either.
    if (!why && ride::FallGuard(sam, kBonkGuardMs) != 1) why = "his health cannot be kept (the health window's hook is not in)";
    const double n = std::hypot(static_cast<double>(e.a[0]), static_cast<double>(e.a[1]));
    const double way[2] = {n > 1 ? e.a[0] / n : 0, n > 1 ? e.a[1] / n : 0};
    if (!why && !ff::StrikeSam(kBonkAttack, p.entity, way, &why) && !why) why = "the strike did not land";
    if (why) {
        Log("[fun] bonk from p%u: nothing happens: %s", from, why);
        return;
    }
    const unsigned no = g_bonk.no + 1;
    g_bonk = Bonked{};
    g_bonk.on = true, g_bonk.no = no, g_bonk.from = from, g_bonk.at_ms = in.now_ms, g_bonk.health = h.now, g_bonk.kept = kept;
    std::copy(in.pos, in.pos + 3, g_bonk.pos);
    std::copy(way, way + 2, g_bonk.way);
    Log("[fun] bonk #%u from p%u: our Sam is knocked down (%.1f m apart, health %.1f)", no, from, b.dist_m, static_cast<double>(h.now));
}

// ---------------------------------------------------------------- SHARED PAIN
PainWatch g_pain;
bool g_pain_on = false;
int g_pain_code = 0;  // 0 not looked at, 1 ok, -1 off
unsigned g_pain_out = 0, g_pain_in = 0;
bool PainChecked() noexcept {
    if (g_pain_code == 0) {
        // the first bytes may be another module's detour of the same function (ride_together)
        const bool ok = mem::CodeMatches(A(kSetHealth), "?? ?? ?? ?? ?? 30 48 8B 81 98 00 00 00 48 8B D9 8B 88 C8 05 00 00 0F BA E1 19") && mem::RipTarget(A(kSetHealthCall), 1, 5) == A(kSetHealth);
        g_pain_code = ok ? 1 : -1;
        if (!ok) Log("[fun] shared pain: our Sam takes no share in this game: the health setter's code differs");
    }
    return g_pain_code == 1;
}
void PainTick(const TickIn& in) noexcept {
    if (!Active(kBitPain)) {
        if (g_pain_on) g_pain_on = false, g_pain.Reset();
        return;
    }
    g_pain_on = true;
    const Health h = ReadHealth(in.sam_ok ? in.sam : nullptr);
    const double lost = g_pain.Step(h.obj ? static_cast<double>(h.now / h.full) : -1.0, in.now_ms);
    if (!(lost > 0)) return;
    const std::int16_t a[4] = {};
    const bool ok = PostEvent(EvKind::pain, kEveryone, a, PainArg(lost));
    if (++g_pain_out <= 40 || g_pain_out % 50 == 0)
        Log("[fun] pain #%u: our Sam lost %.1f %% of his health (now %.1f of %.1f): %s", g_pain_out, lost * 100.0, static_cast<double>(h.now), static_cast<double>(h.full), ok ? "told" : "not told (too many events on their way)");
}
void Pain(unsigned from, const StfEvent& e, const TickIn& in) noexcept {
    if (!PainChecked()) return;
    const Health h = ReadHealth(in.sam);
    if (!h.obj) return;
    const double have = static_cast<double>(h.now / h.full), take = PainTake(have, e.arg, R().pain_pct);
    if (take > 0 && !TrySetHealth(A(kSetHealth), h.obj, static_cast<float>((have - take) * h.full))) {
        g_pain_code = -1;
        Log("[fun] shared pain faulted: our Sam takes no more shares this run");
        return;
    }
    // what really came off: a passenger's shield, a bonk's window or the game's own god mode may have kept his health
    const Health after = ReadHealth(in.sam);
    if (after.obj && after.now < h.now) g_pain.Applied(static_cast<double>((h.now - after.now) / h.full), in.now_ms);
    if (++g_pain_in <= 40 || g_pain_in % 50 == 0)
        Log("[fun] pain from p%u: %.1f %% of the bar, our share %d %%: health %.1f -> %.1f", from, e.arg / 100.0, static_cast<int>(R().pain_pct), static_cast<double>(h.now), static_cast<double>(after.now));
}

}  // namespace

// Hooks go in while the game starts: MinHook stops every thread for it.
void Install(const Config& cfg) noexcept {
    const auto it = cfg.fun.find("fun_bonk");
    if (cfg.role == Role::host ? it != cfg.fun.end() && it->second != 0 : cfg.role == Role::guest && (cfg.fun_expected & static_cast<int>(Mask(kBitBonk))) != 0)
        g_guard_asked = true, ride::InstallFallGuard();
}

void Tick(const TickIn& in) noexcept {
    SpeedTick(in.now_ms);
    PainTick(in);
    BonkTick(in);
    if (g_speed_on || g_until <= 0) return;  // what follows is the debug action's pace
    if (in.now_ms >= g_until || !in.sam_ok) PaceOff();
    else if (in.now_ms >= g_renew_at && !Pace(g_scale, g_world, g_until, in.now_ms)) PaceOff();
}

void OnEvent(unsigned from, const StfEvent& e, const TickIn& in) noexcept {
    if (e.kind == EvKind::bonk) Bonk(from, e, in);
    else if (e.kind == EvKind::pain) Pain(from, e, in);
}

std::uintptr_t PunchTarget(std::uintptr_t first, const double (&sam)[3], unsigned* p) noexcept {
    const auto far2 = [&](std::uintptr_t e) {
        double f[3] = {};
        if (!e || !mem::Read(e + game::entity_off::kPosition, f, sizeof(f)) || !std::isfinite(f[0] + f[1] + f[2])) return 1e18;
        return (f[0] - sam[0]) * (f[0] - sam[0]) + (f[1] - sam[1]) * (f[1] - sam[1]) + (f[2] - sam[2]) * (f[2] - sam[2]);
    };
    const unsigned me = Me(), one = me == 0 ? 1u : 0u;  // the first partner: the host's first guest, a guest's host
    std::uintptr_t best = first;
    double near2 = far2(first);
    *p = one;
    for (unsigned i = 0; i < kMaxPlayers; ++i) {
        if (i == me || i == one) continue;
        const std::uintptr_t e = reinterpret_cast<std::uintptr_t>(extras::Body(i));
        const double d2 = far2(e);
        if (d2 < near2) near2 = d2, best = e, *p = i;
    }
    return best;
}

void OnOwnPunch(unsigned p, const double (&sam)[3]) noexcept {
    const double now = link::NowMsPrecise();
    Peer o;
    if (!GetPeer(p, &o) || !o.fresh || !o.placed || !g_bonk_out.Allow(p, now)) return;
    std::int16_t a[4] = {};
    BonkWay(o.pos[0] - sam[0], o.pos[1] - sam[1], a);  // (0, 0): his game takes our body's place
    const bool ok = PostEvent(EvKind::bonk, static_cast<std::uint8_t>(p), a, 0);
    Log("[fun] bonk: our punch landed on p%u: %s", p, ok ? "told" : "not told");
}

void Stop() noexcept {
    PaceOff();
    g_speed_on = false;
    g_bonk.on = false;
}

bool TestPace(double percent, double seconds, char* msg, std::size_t cap) noexcept {
    const double now = link::NowMsPrecise();
    if (g_speed_on) return std::snprintf(msg, cap, "fun: the speed mode has the pace"), false;
    if (percent == 100 || seconds <= 0) {
        PaceOff();
        return std::snprintf(msg, cap, "fun: his own pace"), true;
    }
    const bool ok = Pace(static_cast<float>(percent / 100.0), false, now + std::min(seconds, 600.0) * 1000.0, now);
    Log("[fun] pace %.0f%% for %.0f s: %s (entry %d)", percent, seconds, ok ? "ok" : "refused", g_handle);
    return std::snprintf(msg, cap, "fun: pace %.0f%% %s", percent, ok ? "on" : "refused"), ok;
}

}  // namespace st::fun::modes
