// The Fun modes that have no file of their own (fun.hpp): BIG HEADS, BONK, OVERCAFFEINATED / MOLASSES and SHARED PAIN.
// Here now: their two levers on the game, tried with the debug action (fun 3, fun 4). The levers cost nothing until one is used.
#include "fun.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>

#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "real_body.hpp"

namespace st::fun::modes {
namespace mem = partner::mem;

namespace {

// ---------------------------------------------------------------- the pace of our own player
// The player system's time scale list (0x1426C6E80 works it out each update): one entry is a scale for the world, the player and the
// camera with an end of its own. Ours changes the player alone. The entry with the lowest priority number wins, so ours gives way to
// nothing of the game's but takes the place of its slow motion (0x80) while it lasts; a cutscene takes it out of the list.
// Entries run out by themselves: the mod dead or stopped, his pace is his own again within kHoldS.
constexpr std::uintptr_t kPlayerSystem = 0x147BE7980, kAdd = 0x1426B4F10, kAddTo = 0x1426874E0, kRemove = 0x14268C060;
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
double g_renew_at = 0, g_until = 0;

std::uintptr_t A(std::uintptr_t va) noexcept { return va - 0x140000000ull + mem::Base(); }
bool Checked() noexcept {
    if (g_checked == 0) {
        const bool ok = mem::CodeMatches(A(kAdd), "48 81 C1 F8 06 02 00 E9") && mem::RipTarget(A(kAdd) + 7, 1, 5) == A(kAddTo) &&
                        mem::CodeMatches(A(kRemove), "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8D 99 90 07 02 00");
        g_checked = ok ? 1 : -1;
        if (!ok) Log("[fun] no change of pace: the game's time scale code differs");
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
// Our player's own time runs `scale` times as fast until `until_ms`. Called again it changes the scale; Tick renews the entry.
bool Pace(float scale, double until_ms, double now) noexcept {
    if (!Checked() || !(scale >= 0.2f && scale <= 3.0f)) return false;
    const std::uintptr_t sys = mem::Q(A(kPlayerSystem));
    if (!sys) return false;
    ScaleReq r{};
    r.world = r.camera = 1.0f;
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
    g_renew_at = now + kRenewMs;
    g_until = until_ms;
    return h >= 0;
}

}  // namespace

void Install(const Config&) noexcept {}

void Tick(const TickIn& in) noexcept {
    if (g_until <= 0) return;
    if (in.now_ms >= g_until || !in.sam_ok) PaceOff();
    else if (in.now_ms >= g_renew_at && !Pace(g_scale, g_until, in.now_ms)) PaceOff();
}

void OnEvent(unsigned, const StfEvent&, const TickIn&) noexcept {}

void Stop() noexcept {
    PaceOff();
    realbody::SetOwnHeadScale(1.0f);
    for (unsigned slot : {0u, 2u}) realbody::SetHeadScale(slot, 1.0f);
}

bool TestPace(double percent, double seconds, char* msg, std::size_t cap) noexcept {
    const double now = link::NowMsPrecise();
    if (percent == 100 || seconds <= 0) {
        PaceOff();
        return std::snprintf(msg, cap, "fun: his own pace"), true;
    }
    const bool ok = Pace(static_cast<float>(percent / 100.0), now + std::min(seconds, 600.0) * 1000.0, now);
    Log("[fun] pace %.0f%% for %.0f s: %s (entry %d)", percent, seconds, ok ? "ok" : "refused", g_handle);
    return std::snprintf(msg, cap, "fun: pace %.0f%% %s", percent, ok ? "on" : "refused"), ok;
}

bool TestHeads(double percent, int who, char* msg, std::size_t cap) noexcept {
    const float s = static_cast<float>(percent / 100.0);
    if (who == 0 || who == 1) realbody::SetOwnHeadScale(s);
    if (who == 0 || who == 2) realbody::SetHeadScale(0, s), realbody::SetHeadScale(2, s);
    std::uint32_t bodies = 0, own = 0;
    realbody::HeadCounters(&bodies, &own);
    Log("[fun] heads %.0f%% (%s); poses written so far: bodies %u, our own %u", percent, who == 1 ? "ours" : who == 2 ? "the partners'" : "all", bodies, own);
    return std::snprintf(msg, cap, "fun: heads %.0f%%", percent), true;
}

}  // namespace st::fun::modes
