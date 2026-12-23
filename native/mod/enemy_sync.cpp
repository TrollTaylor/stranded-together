// Enemy sync: P1a the mirrors and P1-0 the freeze probe (enemy_sync.hpp; docs/enemy-sync.md 8 and 7.2).
#include "enemy_sync.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <vector>

#include "actor_index.hpp"
#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "enemy_rules.hpp"
#include "enemy_wire.hpp"
#include "link.hpp"
#include "npc_damage.hpp"
#include "enemy_census.hpp"
#include "enemy_combat.hpp"
#include "enemy_probe_rules.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "real_body.hpp"
#include "rescue_rules.hpp"
#include "sam_damage.hpp"
#include "save_guard.hpp"
#include "scene_sync.hpp"
#include "shot_sync.hpp"
#include "enemy_l1_probe.hpp"
#include "enemy_target.hpp"
#include "enemy_phit.hpp"
#include "truck_v3.hpp"
#include "vehicle_share.hpp"
#include "vehicle_truck_rules.hpp"

namespace st::esync {
namespace {
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut; r-enemy research)
constexpr std::uintptr_t kRegGlobal = 0x147BBB8C0;      // the game actor registry
constexpr std::uintptr_t kRegLookup = 0x1422FA980;      // its lookup (the group layout the walk reads)
constexpr std::uintptr_t kPostToActor = 0x1422FB870;    // PostToActor(reg, id, msg, immediate): immediate = handled at once
constexpr std::uintptr_t kOccupiedCtor = 0x1422FD130;   // MsgGameActorSequenceOccupied's constructor: vtable, +8 = 0, +0x10 = 0
constexpr std::uintptr_t kOccupiedVt = 0x143CFC0B8;
constexpr std::uintptr_t kRequiredVt = 0x143CFC0A0;     // MsgGameActorSequenceRequired (the same layout)
constexpr std::uintptr_t kRequiredHandler = 0x142AE7600;  // the MULE's: +0xEA4 bit 13 = msg +0x10
constexpr std::uintptr_t kOccupiedHandler = 0x142AC3090;  // the MULE's Occupied handler
constexpr std::uintptr_t kMuleVt = 0x143DB7078;         // DSMuleGameActor
constexpr std::uintptr_t kVtSet = 0x142ACFEB0;          // vt+0x10: the actor's transform (+0x28, +0xEB0)
constexpr std::uintptr_t kVtPlace = 0x142AD20A0;        // vt+0x40: place on the ground (not used on a realized MULE)
constexpr std::uintptr_t kVtHidden = 0x142AB1090;       // vt+0x48 SetHidden
constexpr std::uintptr_t kVtSleep = 0x1422F7FE0;        // vt+0x50 SetSleeping
constexpr std::uintptr_t kVtIsHidden = 0x1422F7D30;     // vt+0x58
constexpr std::uintptr_t kVtIsSleeping = 0x1422F7D40;   // vt+0x60
constexpr std::uintptr_t kActorTeleport = 0x1422F8D90;  // vt+0x10, then (realized) the entity teleport 0x14235A010
constexpr std::uintptr_t kEntitySetXf = 0x142361EA0;    // Entity_ExportedSetWorldTransform
constexpr std::uintptr_t kNpcWeaponUpdate = 0x142BB5C70;  // returns at once while weapon +0x268 is set
constexpr std::uintptr_t kMuleWeaponOcc = 0x142B07FB0;  // the MULE weapon component's Occupied
// round 23 B (enemy_mirror_vehicle's second test; re-vehicles 1.3): the MULE ride action FUN_142B51E70 sets rbx = actor + 0x3C0 (the
// seat) behind the +0xEA0 == 1 gate, then [rbx + 0xA60] = actor +0xE20 = the vehicle actor id (& 0x1FFFFF); the actor's
// constructor sets +0xE20 from 0x144AF1150 (0x1FFFFF: none) and +0x3C0 = -1.
constexpr std::uintptr_t kRideSeatSite = 0x142B51F62;
constexpr std::uintptr_t kRideIdSite = 0x142B52067;
constexpr std::uintptr_t kActorVehNoneSite = 0x142A9824C;
constexpr std::uintptr_t kVehIdNoneGlobal = 0x144AF1150;
constexpr std::uintptr_t kActVehId = 0xE20, kActSeat = 0x3C0;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kRegLookup,       "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20 3B 15 B8 67 7F 02 8B DA 0F 84 86 00 00 00", "the actor registry lookup"},
    {kPostToActor,     "40 55 57 48 83 EC 48 48 8B 05 B2 57 C6 02 48 33 C4 48 89 44 24 38 8B FA", "PostToActor"},
    {kOccupiedCtor,    "48 85 D2 74 12 48 8D 05 7C EF 9F 01 C6 42 08 00 48 89 02 C6 42 10 00 C3", "MsgGameActorSequenceOccupied ctor (+8, +0x10)"},
    {kRequiredHandler, "44 8B 81 A4 0E 00 00 41 8B C0 0F BA E8 0D 41 0F BA F0 0D 80 7A 10 00", "the MULE's Required handler (+0xEA4 bit 13)"},
    {kOccupiedHandler, "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 48 8B EC 48 83 EC 60 48", "the MULE's Occupied handler"},
    {kVtSet,           "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 4C 8D 42 18", "actor vt+0x10 (transform +0x28)"},
    {kVtPlace,         "48 89 5C 24 20 57 48 81 EC A0 00 00 00 48 8B 05 7C EF 48 02 48 33 C4 48", "actor vt+0x40"},
    {kVtHidden,        "48 89 5C 24 18 55 56 57 48 83 EC 40 48 8B 05 8D FF 4A 02 48 33 C4 48 89", "actor vt+0x48 SetHidden"},
    {kVtSleep,         "44 8B 81 88 00 00 00 41 8B C0 D1 E8 24 01 3A C2 74 45", "actor vt+0x50 SetSleeping"},
    {kVtIsHidden,      "0F B6 81 88 00 00 00 24 01 C3", "actor vt+0x58 IsHidden"},
    {kVtIsSleeping,    "8B 81 88 00 00 00 D1 E8 24 01 C3", "actor vt+0x60 IsSleeping"},
    {kActorTeleport,   "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 50 10 83 7B 24 02 75 3A 48 8B 43", "the actor teleport"},
    {kEntitySetXf,     "48 85 C9 74 1C 53 48 83 EC 20 48 8B D9 E8 CE E0 F7 FF 33 D2 48 8B CB E8", "Entity_ExportedSetWorldTransform"},
    {kNpcWeaponUpdate, "40 53 48 83 EC 20 80 B9 68 02 00 00 00 48 8B D9 0F 85 D6 00 00 00", "the NPC weapon update (+0x268)"},
    {kMuleWeaponOcc,   "48 89 5C 24 08 57 48 83 EC 20 48 8B DA 48 8B F9 E8 2B E1 0A 00 48 8B 8F", "the MULE weapon's Occupied"},
};
// clang-format on

using FnPost = void (*)(std::uintptr_t reg, std::uint32_t id, void* msg, std::uint8_t immediate);
using FnActorXf = void (*)(std::uintptr_t actor, const WorldTransform* xf);
using FnActorBool = void (*)(std::uintptr_t actor, std::uint8_t on);
using FnEntityXf = void (*)(std::uintptr_t entity, const WorldTransform* xf);

constexpr std::uintptr_t kActId = 0x08, kActInUse = 0x20, kActState = 0x24, kActEntRef = 0x68, kActFlags88 = 0x88, kMule124 = 0x124, kMuleSeq = 0xEA4;

bool g_checked = false, g_ok = false;
unsigned g_n = 0, g_pass = 0;

// the probe's MULE
struct Pick {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0, sm = 0;
};
Pick g_pick;
std::atomic<std::uintptr_t> g_watch_entity{0};
std::atomic<unsigned> g_hits_by{0};
bool g_observing = false;
// enemy_probe 5 (hidden runs): the shield, every damage message on our Sam dropped while it is on. The camp knocked him out
// despite dev_god 2 (health and the stun still applied) in runs 20261123-204901, 20261123-215644 and 20261124-081850 (after
// the decision lever's release: `snap refused: game state: Faint`), which ended each probe early. A filter after the shots'
// own (the observer above counts the MULE's hits first, so the probe's hits are unchanged).
std::atomic<bool> g_shield{false};
std::atomic<unsigned> g_shield_drops{0};
bool g_shield_reg = false;
samdmg::Verdict ShieldFilter(const samdmg::View& /*v*/) {
    if (!g_shield.load(std::memory_order_relaxed)) return samdmg::Verdict::keep;
    g_shield_drops.fetch_add(1, std::memory_order_relaxed);
    return samdmg::Verdict::drop;
}

// the running test
struct Test {
    bool on = false;
    int lever = 0, mode = 0, path = 0;
    double secs = 8;
    double t0 = 0, t_end = 0, watch_end = 0;
    int phase = 0;  // 1 frozen and driven, 2 released and watched
    WorldTransform start{}, rel{};
    WorldTransform last_cmd{};  // the place the last placement (Drive) commanded: the next sample's reference
    bool have_cmd = false;
    double heading[3] = {};
    std::vector<double> err;
    double self_moved = 0, moved_after = 0, turned_after = 0;
    double next_sample = 0, next_teleport = 0;
    unsigned shots0 = 0, hits0 = 0, shots = 0, hits = 0;
    bool posted_occ = false, posted_req = false, slept = false;
    std::uint32_t ea4_frozen = 0, ea4_released = 0;
    std::uint32_t anim_calls = 0;
    double anim_secs = 0;
    unsigned set_calls = 0, teleports = 0, faults = 0;
};
Test g_t;
double g_secs = 8;
int g_path = 0;
unsigned g_control_shots = 0, g_control_hits = 0;
bool g_have_control = false;
// the pose test (enemy_probe 2)
bool g_pose_on = false;
double g_pose_end = 0, g_pose_t0 = 0;
double g_now = 0;

// ---------------------------------------------------------------- reads
bool ReadXf(std::uintptr_t e, WorldTransform& out) noexcept {
    std::uint8_t b[0x3C];
    if (!e || !mem::Read(e + 0xC8, b, sizeof(b))) return false;
    std::memcpy(&out.pos, b, 0x18);
    std::memcpy(&out.rot, b + 0x18, 0x24);
    return std::isfinite(out.pos.x) && std::isfinite(out.pos.y) && std::isfinite(out.pos.z);
}
double Dist(const WorldTransform& a, const WorldTransform& b) noexcept {
    const double dx = a.pos.x - b.pos.x, dy = a.pos.y - b.pos.y, dz = a.pos.z - b.pos.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
double YawDeg(const WorldTransform& t) noexcept { return std::atan2(t.rot.m[1][1], t.rot.m[1][0]) * 180.0 / 3.14159265358979323846; }
std::uint32_t U32(std::uintptr_t a) noexcept {
    std::uint32_t v = 0;
    mem::Rd(a, v);
    return v;
}
std::uint64_t U64(std::uintptr_t a) noexcept {
    std::uint64_t v = 0;
    mem::Rd(a, v);
    return v;
}
bool StillOurs() noexcept {
    if (!g_pick.actor) return false;
    std::uint8_t in_use = 0;
    std::uint32_t id = 0;
    return mem::Q(g_pick.actor) == A(kMuleVt) && mem::Rd(g_pick.actor + kActInUse, in_use) && in_use && mem::Rd(g_pick.actor + kActId, id) && id == g_pick.id;
}
std::uint8_t WeaponFlag(std::uintptr_t entity) noexcept {
    const std::uintptr_t c = partner::FindComponentByName(reinterpret_cast<game::Entity*>(entity), "DSNpcWeaponComponent");
    std::uint8_t b = 0xFF;
    if (c) mem::Rd(c + 0x268, b);
    return b;
}

// ---------------------------------------------------------------- the calls (SEH, POD only)
bool Post(std::uint32_t id, std::uintptr_t vt, std::uint8_t value) noexcept {
    alignas(16) std::uint8_t msg[0x40] = {};
    *reinterpret_cast<std::uintptr_t*>(msg) = A(vt);
    msg[0x10] = value;
    const std::uintptr_t reg = mem::Q(A(kRegGlobal));
    if (!reg) return false;
    __try {
        reinterpret_cast<FnPost>(A(kPostToActor))(reg, id, msg, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool ActorBool(std::uintptr_t actor, std::uintptr_t fn, std::uint8_t on) noexcept {
    __try {
        reinterpret_cast<FnActorBool>(A(fn))(actor, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool ActorXf(std::uintptr_t actor, std::uintptr_t fn, const WorldTransform& xf) noexcept {
    __try {
        reinterpret_cast<FnActorXf>(A(fn))(actor, &xf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool EntityXf(std::uintptr_t e, const WorldTransform& xf) noexcept {
    __try {
        reinterpret_cast<FnEntityXf>(A(kEntitySetXf))(e, &xf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- the observer (Sam's damage handler, worker threads)
void HitObserver(std::uintptr_t sam, std::uintptr_t msg) {
    const std::uintptr_t w = g_watch_entity.load(std::memory_order_relaxed);
    if (!w) return;
    const samdmg::View v = samdmg::Read(sam, msg);
    if (v.attacker == w) g_hits_by.fetch_add(1, std::memory_order_relaxed);
}

bool Check(char* msg, std::size_t cap) {
    if (g_checked) return g_ok;
    g_checked = true;
    unsigned n = 0, ok = 0;
    for (const Site& s : kSites) {
        ++n;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[enemy] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    // the Occupied vtable from the checked constructor; the Required vtable in the image, its first entry in .text
    ++n;
    if (mem::RipTarget(A(kOccupiedCtor + 5), 3, 7) == A(kOccupiedVt)) ++ok;
    else Log("[enemy] byte check FAILED: the Occupied vtable");
    ++n;
    if (mem::InImage(A(kRequiredVt)) && mem::InText(mem::Q(A(kRequiredVt)))) ++ok;
    else Log("[enemy] byte check FAILED: the Required vtable");
    // DSMuleGameActor's vtable entries the probe calls
    const struct {
        std::uintptr_t off, fn;
    } kVt[] = {{0x10, kVtSet}, {0x40, kVtPlace}, {0x48, kVtHidden}, {0x50, kVtSleep}, {0x58, kVtIsHidden}, {0x60, kVtIsSleeping}};
    for (const auto& e : kVt) {
        ++n;
        if (mem::Q(A(kMuleVt) + e.off) == A(e.fn)) ++ok;
        else Log("[enemy] byte check FAILED: DSMuleGameActor vt+0x%llX", static_cast<unsigned long long>(e.off));
    }
    g_n = n, g_pass = ok;
    g_ok = ok == n;
    Log("[enemy] probe byte checks: %u/%u ok%s", ok, n, g_ok ? "" : " (the probe is off)");
    if (!g_ok) std::snprintf(msg, cap, "byte checks %u/%u", ok, n);
    if (g_ok && !g_observing) g_observing = samdmg::Observe(&HitObserver);
    return g_ok;
}

// Round 35 P (below): a boss lever or its after-release watch runs. Both probes arm the shots observer's owner table, which clears
// every count: never two at once.
bool BossLeverBusy() noexcept;

bool PickNearest(double radius, char* msg, std::size_t cap) {
    if (BossLeverBusy()) return std::snprintf(msg, cap, "a boss lever runs (enemy_probe 20 0 releases it)"), false;
    game::Entity* le = nullptr;
    WorldTransform sx{};
    if (!game::TryGetLocalPlayer(&le) || !le || !game::TryGetTransform(le, &sx)) return std::snprintf(msg, cap, "no local Sam"), false;
    const std::uintptr_t reg = mem::Q(A(kRegGlobal));
    std::int32_t ngroups = 0;
    if (!reg || !mem::Rd(reg + 0x440, ngroups) || ngroups <= 0 || ngroups > 512) return std::snprintf(msg, cap, "no actor registry"), false;
    const std::uintptr_t garr = mem::Q(reg + 0x448);
    Pick best;
    double bd = radius > 0 ? radius : 120.0;
    unsigned seen = 0, realized = 0;
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = mem::Q(garr + 8ull * static_cast<unsigned>(gi));
        std::int32_t count = 0;
        if (!g || !mem::Rd(g + 0x40, count) || count <= 0 || count > 8192) continue;
        const std::uintptr_t arr = mem::Q(g + 0x48);
        if (!arr) continue;
        for (std::int32_t s = 0; s < count; ++s) {
            const std::uintptr_t o = mem::Q(arr + 8ull * static_cast<unsigned>(s));
            std::uint8_t in_use = 0;
            std::uint32_t id = 0, state = 0;
            if (!o || !mem::Rd(o + kActInUse, in_use) || !in_use || !mem::Rd(o + kActId, id) || !enemy::IsHumanEnemyId(id)) continue;
            ++seen;
            if (mem::Q(o) != A(kMuleVt) || !mem::Rd(o + kActState, state) || state != 2) continue;
            const std::uintptr_t ref = mem::Q(o + kActEntRef);
            const std::uintptr_t e = ref ? ref - 0x20 : 0;
            std::uint64_t ef = 0;
            if (!e || !mem::Rd(e + 0x88, ef) || (ef & 0x80)) continue;  // dead
            if ((U32(o + kMule124) >> 12) & 1u) continue;                 // sequence-only
            if ((U32(o + kMuleSeq) >> 14) & 1u) continue;                 // a sequence holds it
            const std::uint32_t ms = U32(o + 0xEA0);                     // P2: the MULE state (3 / 5 dead, 4 down): a calm one only
            if (ms == 3 || ms == 4 || ms == 5) continue;
            ++realized;
            WorldTransform xf{};
            if (!ReadXf(e, xf)) continue;
            const double d = Dist(xf, sx);
            if (d < bd) bd = d, best = Pick{id, o, e, mem::Q(e + 0xB8)};
        }
    }
    if (!best.actor) return std::snprintf(msg, cap, "no realized MULE within %.0f m (%u enemies, %u realized and free)", radius, seen, realized), false;
    g_pick = best;
    g_watch_entity.store(best.entity);
    shots::ArmOwnerCounts(true);
    Log("[enemy] probe pick id=%05X dist=%.1f m ea4=0x%X a88=0x%X e88=0x%llX weapon268=%d sm=%p (%u enemies, %u realized and free within reach)", best.id, bd,
        U32(best.actor + kMuleSeq), U32(best.actor + kActFlags88), static_cast<unsigned long long>(U64(best.entity + 0x88)),
        static_cast<int>(WeaponFlag(best.entity)), reinterpret_cast<void*>(best.sm), seen, realized);
    std::snprintf(msg, cap, "picked %05X at %.1f m", best.id, bd);
    return true;
}

void Release(const char* why) {
    if (!g_pick.actor || !StillOurs()) return;
    if (g_t.posted_occ) Post(g_pick.id, kOccupiedVt, 0), g_t.posted_occ = false;
    if (g_t.posted_req || g_t.lever == 1 || g_t.lever == 2 || g_t.lever == 4) Post(g_pick.id, kRequiredVt, 0), g_t.posted_req = false;  // Occupied{0} keeps bit 13
    if (g_t.slept) ActorBool(g_pick.actor, kVtSleep, 0), g_t.slept = false;
    if (U32(g_pick.actor + kActFlags88) & 1u) ActorBool(g_pick.actor, kVtHidden, 0);
    Log("[enemy] probe release (%s): ea4=0x%X a88=0x%X", why, U32(g_pick.actor + kMuleSeq), U32(g_pick.actor + kActFlags88));
}

WorldTransform Commanded(double t) {
    WorldTransform c = g_t.start;
    if (g_t.path == 1) {
        c.pos.x += g_t.heading[0] * t, c.pos.y += g_t.heading[1] * t, c.pos.z += g_t.heading[2] * t;
    }
    return c;
}

double Pct(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const std::size_t i = static_cast<std::size_t>(std::floor(p * static_cast<double>(v.size() - 1) + 0.5));
    return v[i < v.size() ? i : v.size() - 1];
}

void Finish() {
    const double p50 = Pct(g_t.err, 0.5), p95 = Pct(g_t.err, 0.95), mx = g_t.err.empty() ? 0 : *std::max_element(g_t.err.begin(), g_t.err.end());
    const bool hold = g_t.mode == 0 ? false : (p95 < 0.3 && (g_t.path == 1 || mx < 0.5));
    const char* silent = "INCONCLUSIVE";
    if (g_t.lever == 0) {
        g_control_shots = g_t.shots, g_control_hits = g_t.hits, g_have_control = true;
        silent = g_t.shots || g_t.hits ? "CONTROL-ACTIVE" : "CONTROL-SILENT";
    } else if (g_t.shots || g_t.hits) {
        silent = "FAIL";
    } else if (g_have_control && (g_control_shots || g_control_hits)) {
        silent = "PASS";
    }
    const bool release = !((g_t.ea4_released >> 13) & 1u) && !((g_t.ea4_released >> 14) & 1u) && (g_t.moved_after >= 1.0 || g_t.turned_after >= 20.0);
    const double anim = g_t.anim_secs > 0 ? g_t.anim_calls / g_t.anim_secs : 0;
    Log("[enemy] probe lever=%d mode=%d path=%d done: err p50 %.2f p95 %.2f max %.2f m; self-moved %.2f m; shots %u hits %u (control: shots %u, hits %u); "
        "animate %.1f/s; set calls %u teleports %u faults %u; frozen ea4 0x%X; release: ea4 0x%X->0x%X, moved %.2f m / turned %.1f deg in 15 s => hold=%s "
        "silent=%s release=%s",
        g_t.lever, g_t.mode, g_t.path, p50, p95, mx, g_t.self_moved, g_t.shots, g_t.hits, g_control_shots, g_control_hits, anim, g_t.set_calls, g_t.teleports,
        g_t.faults, g_t.ea4_frozen, g_t.ea4_frozen, g_t.ea4_released, g_t.moved_after, g_t.turned_after, g_t.mode == 0 ? "n/a" : hold ? "PASS" : "FAIL", silent,
        release ? "PASS" : "FAIL");
    g_t.on = false;
    g_t.phase = 0;
}

bool Start(int lever, int mode, char* msg, std::size_t cap) {
    if (g_t.on) return std::snprintf(msg, cap, "a test runs"), false;
    if (BossLeverBusy()) return std::snprintf(msg, cap, "a boss lever runs (enemy_probe 20 0 releases it)"), false;
    if (!StillOurs()) return std::snprintf(msg, cap, "no picked MULE (enemy_probe 0)"), false;
    std::uint32_t state = 0;
    if (!mem::Rd(g_pick.actor + kActState, state) || state != 2) return std::snprintf(msg, cap, "the MULE left the world"), false;
    const std::uintptr_t ref = mem::Q(g_pick.actor + kActEntRef);
    g_pick.entity = ref ? ref - 0x20 : 0;
    g_pick.sm = g_pick.entity ? mem::Q(g_pick.entity + 0xB8) : 0;
    g_watch_entity.store(g_pick.entity);
    Test t;
    t.on = true;
    t.lever = lever, t.mode = mode, t.path = g_path, t.secs = g_secs;
    if (!ReadXf(g_pick.entity, t.start)) return std::snprintf(msg, cap, "unreadable"), false;
    t.heading[0] = t.start.rot.m[1][0], t.heading[1] = t.start.rot.m[1][1], t.heading[2] = 0;
    const double hl = std::sqrt(t.heading[0] * t.heading[0] + t.heading[1] * t.heading[1]);
    if (hl > 1e-6) t.heading[0] /= hl, t.heading[1] /= hl;
    t.t0 = g_now;
    t.t_end = g_now + t.secs * 1000.0;
    t.phase = 1;
    t.shots0 = shots::ShotsBy(g_pick.entity);
    t.hits0 = g_hits_by.load();
    t.next_sample = g_now + 500;
    g_t = t;
    bool ok = true;
    if (lever == 1 || lever == 2 || lever == 4) ok &= Post(g_pick.id, kOccupiedVt, 1), g_t.posted_occ = true;
    if (lever == 2) ok &= Post(g_pick.id, kRequiredVt, 1), g_t.posted_req = true;
    if (lever == 3 || lever == 4) ok &= ActorBool(g_pick.actor, kVtSleep, 1), g_t.slept = true;
    if (!ok) {
        ++g_t.faults;
        Log("[enemy] FAULT in the freeze lever %d: released", lever);
        Release("fault");
        g_t.on = false;
        return std::snprintf(msg, cap, "fault"), false;
    }
    g_t.ea4_frozen = U32(g_pick.actor + kMuleSeq);
    if (g_pick.sm) realbody::SetEnemyPoseSlot(g_pick.sm, 1);
    realbody::GetEnemySlotStats(true);
    Log("[enemy] probe lever=%d mode=%d path=%d: frozen for %.0f s (ea4 0x%X a88 0x%X weapon268 %d)", lever, mode, g_path, g_secs, g_t.ea4_frozen,
        U32(g_pick.actor + kActFlags88), static_cast<int>(WeaponFlag(g_pick.entity)));
    return std::snprintf(msg, cap, "lever %d mode %d for %.0f s", lever, mode, g_secs), true;
}

void Drive() {
    const double t = (g_now - g_t.t0) / 1000.0;
    const WorldTransform c = Commanded(t);
    bool ok = true;
    if (g_t.mode == 1 || (g_t.mode == 3 && g_now < g_t.next_teleport)) {
        ok = ActorXf(g_pick.actor, kVtSet, c) && EntityXf(g_pick.entity, c);
        ++g_t.set_calls;
    } else if (g_t.mode == 2 || g_t.mode == 3) {
        ok = ActorXf(g_pick.actor, kActorTeleport, c);
        ++g_t.teleports;
        g_t.next_teleport = g_now + 500;
    }
    if (ok) g_t.last_cmd = c, g_t.have_cmd = true;
    if (!ok) {
        ++g_t.faults;
        Log("[enemy] FAULT in the placement (mode %d): released", g_t.mode);
        Release("fault");
        g_t.phase = 2;
        g_t.watch_end = g_now;
    }
}

// The picked MULE is gone: nothing of it stays in the pose hook (its slot cleared, the watch dropped, a running pose test ended
// without re-arming the slot) and the pick is forgotten.
void ForgetPick() {
    g_t.on = false;
    g_pose_on = false;
    g_watch_entity.store(0);
    realbody::SetEnemyPoseSlot(0, 0);
    g_pick.entity = 0, g_pick.sm = 0;
}

void TickBody(double now) {
    g_now = now;
    if (g_pose_on && now >= g_pose_end) {
        g_pose_on = false;
        const realbody::EnemySlotStats s = realbody::GetEnemySlotStats(false);
        const double secs = (now - g_pose_t0) / 1000.0;
        if (g_pick.sm) realbody::SetEnemyPoseSlot(g_pick.sm, 1);
        Log("[enemy] probe pose: animate %.1f/s, max joint error %.2f deg (writes %u, rejects %u, faults %u over %.1f s)", secs > 0 ? s.calls / secs : 0.0,
            static_cast<double>(s.max_err_deg), s.writes, s.rejects, s.faults, secs);
    }
    if (!g_t.on) return;
    if (!StillOurs()) {
        Log("[enemy] probe lever=%d mode=%d path=%d done: ABANDONED: the MULE is gone (unloaded)", g_t.lever, g_t.mode, g_t.path);
        ForgetPick();
        return;
    }
    {
        // still realized, with the same entity (a MULE taken out of the world leaves a stale entity: never written)
        std::uint32_t state = 0;
        const std::uintptr_t ref = mem::Q(g_pick.actor + kActEntRef);
        if (!mem::Rd(g_pick.actor + kActState, state) || state != 2 || !ref || ref - 0x20 != g_pick.entity) {
            Log("[enemy] probe lever=%d mode=%d path=%d done: ABANDONED: the MULE left the world (state %u, entity %p -> %p)", g_t.lever, g_t.mode, g_t.path, state,
                reinterpret_cast<void*>(g_pick.entity), reinterpret_cast<void*>(ref ? ref - 0x20 : 0));
            ForgetPick();
            return;
        }
    }
    if (g_t.phase == 1) {
        // round 35 P review: sampled BEFORE this tick's placement (read right after it, entity +0xC8 is the value just written and
        // the error is always 0): the error is the mover's motion against the last commanded place since the previous tick
        if (now >= g_t.next_sample) {
            g_t.next_sample = now + 500;
            WorldTransform cur{};
            if (ReadXf(g_pick.entity, cur)) {
                const WorldTransform c = g_t.have_cmd ? g_t.last_cmd : Commanded((now - g_t.t0) / 1000.0);
                g_t.err.push_back(Dist(cur, c));
                const double sm = Dist(cur, g_t.start);
                if (sm > g_t.self_moved) g_t.self_moved = sm;
            }
        }
        if (g_t.mode) Drive();
        if (g_t.phase == 1 && now >= g_t.t_end) {
            const realbody::EnemySlotStats s = realbody::GetEnemySlotStats(false);
            g_t.anim_calls = s.calls;
            g_t.anim_secs = (now - g_t.t0) / 1000.0;
            g_t.shots = shots::ShotsBy(g_pick.entity) - g_t.shots0;
            g_t.hits = g_hits_by.load() - g_t.hits0;
            Release("the test's end");
            g_t.ea4_released = U32(g_pick.actor + kMuleSeq);
            ReadXf(g_pick.entity, g_t.rel);
            g_t.phase = 2;
            g_t.watch_end = now + 15000;
        }
    } else if (g_t.phase == 2) {
        WorldTransform cur{};
        if (ReadXf(g_pick.entity, cur)) {
            const double d = Dist(cur, g_t.rel);
            if (d > g_t.moved_after) g_t.moved_after = d;
            double dy = std::fabs(YawDeg(cur) - YawDeg(g_t.rel));
            if (dy > 180) dy = 360 - dy;
            if (dy > g_t.turned_after) g_t.turned_after = dy;
        }
        if (now >= g_t.watch_end) Finish();
    }
}
bool TickGuarded(double now) noexcept {
    __try {
        TickBody(now);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- round 35 P: the boss lever (enemy_probe 20 <lever> [s])
// On the nearest realized Cliff (enemy::NearestBoss), hidden runs only, docs/enemy-sync.md 30. Lever 1: MsgGameActorSequenceOccupied
// {1} posted once (PostToActor, immediate; his handler 0x142FF2660 sets +0x1F8 bit 14 from msg +0x10). Lever 2: 1 + every tick his
// start transform (Cliff's own vt+0x10 0x142FE3550: the same prologue as the MULE's kVtSet but another function, so the vtable slot
// is what is checked; then Entity_ExportedSetWorldTransform). Lever 3: 2 + +0x1F8 bit 12 (the applier's no-damage bit) for the
// duration. Lever 4: the control (nothing posted or written; the same lines). At the end Occupied{0} and the lever's own bits back,
// then 15 s watched (read only). A cutscene, the world unloading or an area change ends a lever before any call on him
// (eprobe::BossLeverStopFor); +0x88 bits the release itself set (his vt+0x138 0x142DCA0F0 hides and sleeps him in a cutscene) are
// undone once no cutscene runs, through his own vt+0x48 / vt+0x50. Byte-checked (BossLeverCheck).
constexpr std::uintptr_t kCliffVt = 0x143E2C958;          // DSCliffGameActor
constexpr std::uintptr_t kCliffVtSet = 0x142FE3550;       // its vt+0x10
constexpr std::uintptr_t kCliffOccHandler = 0x142FF2660;  // its Occupied handler
constexpr std::uintptr_t kCliffVtHidden = 0x142FC58B0;    // its vt+0x48 SetHidden: 0x1422F7CB0 (+0x88 bit 0), then 0x142FF6610(!hidden)
// its vt+0x50 is the actors' common SetSleeping kVtSleep 0x1422F7FE0 (+0x88 bit 1)
constexpr const char* kCliffVtSetSig = "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 4C 8D 42 18 4C 8D 49 40 C5 FB 11 49 38 4D 3B C8 74 12";
constexpr const char* kCliffOccSig = "48 89 5C 24 10 57 48 83 EC 40 48 8B 05 BF E9 F6 01 48 33 C4 48 89 44 24 38 80 7A 10 00 48 8B FA";
constexpr const char* kCliffHiddenSig = "40 53 48 83 EC 20 0F B6 DA E8 F2 23 33 FF 80 F3 01 0F B6 CB 48 83 C4 20 5B E9 42 0D 03 00";
constexpr const char* kSleepSig = "44 8B 81 88 00 00 00 41 8B C0 D1 E8 24 01 3A C2 74 45";
constexpr std::uintptr_t kCliffLife = 0x160, kCliffState = 0x1F4, kCliffFlags = 0x1F8, kCliffPhase = 0x1FC;
constexpr std::uint32_t kCliffBit12 = 1u << 12, kCliffBitOcc = 1u << 14;
// Round 35 S2 (boss_share's Higgs profile; Ghidra :8089, docs/enemy-sync.md section 32): DSHiggsGameActor. Its vtable's +0x10 is
// the actors' generic transform copy 0x1422F8AA0 (no override), +0x40 the actor teleport, +0x48 his SetHidden override
// 0x142FC58E0 (0x1422F7CB0: +0x88 bit 0), +0x50 his SetSleeping override 0x142FDD890 (0x1422F7FE0, then a message 0x1F7B879A).
// Occupied reaches the thunk 0x142FF2A40 -> 0x142FD57F0: {1} sets +0x150 |= 0x20 and wakes / shows him; {0} clears it and, in
// phases 0 / 1 (u8 +0x154 < 2), runs vt+0x48(0) then vt+0x48(1): he ends hidden (X7). Life +0x158; no state field. Never his
// SetPhase 0x142FE3320, never +0x174.
constexpr std::uintptr_t kHiggsVt = 0x143E2B738, kHiggsVtSet = 0x1422F8AA0, kHiggsVtHidden = 0x142FC58E0, kHiggsVtSleep = 0x142FDD890;
constexpr std::uintptr_t kHiggsOccThunk = 0x142FF2A40, kHiggsOccBody = 0x142FD57F0;
// Review fix: DSHiggsGameActor's message-handler table entry that routes Occupied to that thunk (map-re-others: {RTTI
// MsgGameActorSequenceOccupied 0x144AF1C60, 0x142FF2A40} at 0x144CAC710; read from ds.exe's data, Ghidra :8089).
constexpr std::uintptr_t kHiggsOccEntry = 0x144CAC710, kOccupiedRtti = 0x144AF1C60;
constexpr const char* kHiggsVtSetSig = "C5 F8 10 02 C5 F8 11 41 28 C5 FB 10 4A 10 C5 FB 11 49 38 48 83 C1 40 48 83 C2 18 48 3B CA 74 0E";
constexpr const char* kHiggsHiddenSig = "40 57 48 83 EC 20 48 8B F9 E8 C2 23 33 FF 48 8B 57 68 33 C9 48 85 D2 48 8D 42 E0 48 0F 44 C1 48";
constexpr const char* kHiggsSleepSig = "48 89 5C 24 18 57 48 83 EC 50 48 8B 05 8F 37 F8 01 48 33 C4 48 89 44 24 48 0F B6 DA 48 8B F9 E8";
constexpr const char* kHiggsOccThunkSig = "E9 AB 2D FE FF";
constexpr const char* kHiggsOccBodySig = "4C 8B DC 55 48 83 EC 60 48 8B 05 31 B8 F8 01 48 33 C4 48 89 44 24 40 80 7A 10 00 48 8B EA 8B 81";
constexpr std::uintptr_t kHiggsLife = 0x158, kHiggsFlags = 0x150, kHiggsPhase = 0x154;
// One boss class's actor as the share reads and moves it (cls 1 Cliff, 2 Higgs).
struct BossDesc {
    std::uintptr_t vt, vt_set, vt_hidden, vt_sleep;
    std::uintptr_t life, flags, phase;
    bool phase_u8;
    std::intptr_t state;  // -1: none (Higgs)
};
constexpr BossDesc kCliffDesc{kCliffVt, kCliffVtSet, kCliffVtHidden, kVtSleep, kCliffLife, kCliffFlags, kCliffPhase, false, kCliffState};
constexpr BossDesc kHiggsDesc{kHiggsVt, kHiggsVtSet, kHiggsVtHidden, kHiggsVtSleep, kHiggsLife, kHiggsFlags, kHiggsPhase, true, -1};
const BossDesc* DescOf(int cls) noexcept { return cls == 1 ? &kCliffDesc : cls == 2 ? &kHiggsDesc : nullptr; }
constexpr std::uint64_t kEntRemoving = 1ull << 31;  // entity +0x88: World::RemoveEntityNow's mark, before the destroy list (entity_remove_hook.hpp)
constexpr double kBossLeverDefaultS = 30.0, kBossWatchMs = 15000.0, kBossRestoreGiveUpMs = 180000.0;
constexpr int kBossControl = 4;

bool g_bl_checked = false, g_bl_ok = false;
bool BossLeverCheck() {
    if (g_bl_checked) return g_bl_ok;
    g_bl_checked = true;
    unsigned n = 0, ok = 0;
    const struct {
        bool good;
        const char* what;
        std::uintptr_t va;
    } kChecks[] = {
        {mem::CodeMatches(A(kCliffVtSet), kCliffVtSetSig), "DSCliffGameActor vt+0x10 (the same prologue as the MULE's kVtSet)", kCliffVtSet},
        {mem::Q(A(kCliffVt) + 0x10) == A(kCliffVtSet), "DSCliffGameActor vtable +0x10", kCliffVt + 0x10},
        {mem::CodeMatches(A(kCliffOccHandler), kCliffOccSig), "Cliff's Occupied handler", kCliffOccHandler},
        {mem::CodeMatches(A(kCliffVtHidden), kCliffHiddenSig), "DSCliffGameActor vt+0x48 SetHidden", kCliffVtHidden},
        {mem::Q(A(kCliffVt) + 0x48) == A(kCliffVtHidden), "DSCliffGameActor vtable +0x48", kCliffVt + 0x48},
        {mem::CodeMatches(A(kVtSleep), kSleepSig), "actor vt+0x50 SetSleeping", kVtSleep},
        {mem::Q(A(kCliffVt) + 0x50) == A(kVtSleep), "DSCliffGameActor vtable +0x50", kCliffVt + 0x50},
    };
    for (const auto& c : kChecks) {
        ++n;
        if (c.good) ++ok;
        else Log("[boss] lever byte check FAILED: %s at 0x%llX", c.what, static_cast<unsigned long long>(c.va));
    }
    g_bl_ok = ok == n;
    Log("[boss] lever byte checks: %u/%u ok%s", ok, n, g_bl_ok ? "" : " (the boss lever is off)");
    return g_bl_ok;
}

// +0x1F8's bits (an aligned u32 of the actor): set or cleared atomically, SEH.
bool FlagBits(std::uintptr_t at, std::uint32_t bits, bool set) noexcept {
    if (at & 3) return false;
    __try {
        auto* p = reinterpret_cast<volatile LONG*>(at);
        if (set) InterlockedOr(p, static_cast<LONG>(bits));
        else InterlockedAnd(p, static_cast<LONG>(~bits));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct BossLever {
    bool on = false;
    int lever = 0;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0;
    WorldTransform start{};
    double t0 = 0, t_end = 0, next_line = 0, last_tick = 0;
    bool posted_occ = false, set_bit12 = false, bit12_logged = false, bit12_game = false, occ_lost_logged = false;
    bool area_ok = false;
    std::uint16_t area = 0;
    std::uint32_t flags0 = 0, a88_0 = 0;
    double max_drift = 0, drift = 0, pushed = 0, occ_s = 0;
    unsigned shots0 = 0, missed0 = 0, sets = 0;
};
BossLever g_bl;
// the 15 s after a release (read only): does he move and fire again
struct BossWatch {
    bool on = false;
    int lever = 0;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0;
    WorldTransform rel{};
    double t0 = 0, t_end = 0, moved = 0;
    unsigned shots0 = 0;
};
BossWatch g_bw;
// a restore left for later: Occupied{0} once he is realized again (an abandoned lever), the +0x88 bits once no cutscene runs
struct BossPending {
    bool on = false;
    int lever = 0;
    std::uint32_t id = 0;
    std::uintptr_t actor = 0;
    bool occ0 = false;
    std::uint32_t bits = 0;
    double give_up = 0;
};
BossPending g_bp;

bool BossLeverBusy() noexcept { return g_bl.on || g_bw.on; }

float BossLife(std::uintptr_t actor) noexcept {
    float f = -1.0f;
    return mem::Rd(actor + kCliffLife, f) && std::isfinite(f) ? f : -1.0f;
}
std::int32_t I32(std::uintptr_t a) noexcept {
    std::int32_t v = -1;
    mem::Rd(a, v);
    return v;
}
// The same Cliff actor (his vtable, in use, the same id): its memory is still his. (cls: round 35 S2, the class's vtable)
bool BossSameActor(std::uintptr_t actor, std::uint32_t want, int cls = 1) noexcept {
    const BossDesc* d = DescOf(cls);
    std::uint8_t in_use = 0;
    std::uint32_t id = 0;
    return d && actor && mem::Q(actor) == A(d->vt) && mem::Rd(actor + kActInUse, in_use) && in_use && mem::Rd(actor + kActId, id) && id == want;
}
// ... and still realized, with the same entity.
bool BossRealized(std::uintptr_t actor, std::uint32_t id, std::uintptr_t entity, int cls = 1) noexcept {
    std::uint32_t state = 0;
    const std::uintptr_t ref = mem::Q(actor + kActEntRef);
    return BossSameActor(actor, id, cls) && mem::Rd(actor + kActState, state) && state == 2 && ref && ref - 0x20 == entity;
}
bool EntityRemoving(std::uintptr_t e) noexcept { return e && (U64(e + 0x88) & kEntRemoving); }
// The stop rule now (area0_ok false: the area is not compared).
eprobe::BossStop BossStopNow(bool area0_ok, std::uint16_t area0) noexcept {
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);  // false: both 0
    std::uint16_t a = 0;
    const bool a_ok = game::ReadArea(&a);
    return eprobe::BossLeverStopFor(cur, req, area0_ok, area0, a_ok, a);
}
const char* DriftWhat(int lever) noexcept { return lever == 2 || lever == 3 ? "since the last set" : "from his start"; }

void BossLeverRelease(const char* why) noexcept {
    if (!g_bl.on) return;
    g_bl.on = false;
    const std::uintptr_t ac = g_bl.actor;
    const unsigned id = g_bl.id & 0x1FFFFFu;
    const std::uint32_t before = U32(ac + kCliffFlags), a88_before = U32(ac + kActFlags88);
    bool ok = true;
    if (g_bl.posted_occ) ok &= Post(g_bl.id, kOccupiedVt, 0);
    bool kept12 = false;
    if (g_bl.set_bit12) {
        if (eprobe::BossBit12Clear(true, g_bl.bit12_game, I32(ac + kCliffState), U32(ac + kCliffFlags))) ok &= FlagBits(ac + kCliffFlags, kCliffBit12, false);
        else kept12 = true;
    }
    const std::uint32_t after = U32(ac + kCliffFlags), a88_after = U32(ac + kActFlags88);
    const unsigned rounds = g_bl.entity ? shots::ShotsBy(g_bl.entity) - g_bl.shots0 : 0, missed = shots::OwnerRoundsMissed() - g_bl.missed0;
    char own[112] = "owner unverified";
    if (missed) std::snprintf(own, sizeof(own), "owner unverified; %u rounds of other owners uncounted: the owner table full", missed);
    Log("[boss] lever %d id %05X released: max drift %.2f m (%s), pushed %.1f m, sets %u, his entity's rounds %u (%s), +0x1F8 0x%08X -> 0x%08X "
        "(occupied %d; held %.0f of %.0f s), a88 0x%X -> 0x%X, phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f, %.0f s (%s%s)",
        g_bl.lever, id, g_bl.max_drift, DriftWhat(g_bl.lever), g_bl.pushed, g_bl.sets, rounds, own, before, after, (after & kCliffBitOcc) ? 1 : 0, g_bl.occ_s,
        (g_now - g_bl.t0) / 1000.0, a88_before, a88_after, I32(ac + kCliffPhase), I32(ac + kCliffState), static_cast<double>(BossLife(ac)),
        (g_now - g_bl.t0) / 1000.0, why, ok ? "" : "; a release call FAULTED");
    if (kept12)
        Log("[boss] lever %d id %05X: +0x1F8 bit 12 kept: the game holds it too (state(+0x1F4) %d, +0x1F8 0x%08X%s)", g_bl.lever, id, I32(ac + kCliffState), after,
            g_bl.bit12_game ? "; seen during the lever" : "");
    const std::uint32_t bits = eprobe::BossRestoreBits(a88_before, a88_after);
    if (bits) {
        Log("[boss] lever %d id %05X: the release %s him (a88 0x%X -> 0x%X): undone once no cutscene runs", g_bl.lever, id,
            bits == 3u ? "hid and slept" : bits == 1u ? "hid" : "slept", a88_before, a88_after);
        g_bp = BossPending{};
        g_bp.on = true, g_bp.lever = g_bl.lever, g_bp.id = g_bl.id, g_bp.actor = ac, g_bp.bits = bits, g_bp.give_up = g_now + kBossRestoreGiveUpMs;
    }
    if (g_bl.lever != kBossControl && BossRealized(ac, g_bl.id, g_bl.entity)) {
        BossWatch w;
        w.lever = g_bl.lever, w.id = g_bl.id, w.actor = ac, w.entity = g_bl.entity;
        w.on = ReadXf(g_bl.entity, w.rel);
        w.t0 = g_now, w.t_end = g_now + kBossWatchMs;
        w.shots0 = shots::ShotsBy(g_bl.entity);
        g_bw = w;
    }
}

// Cliff is no longer realized with the lever's entity: nothing is called on the entity. While the actor is still his, the lever's
// own bit 12 is cleared and Occupied{0} left pending until he is realized again; a freed or reused actor is left alone.
void BossLeverAbandon(const char* why) noexcept {
    const BossLever l = g_bl;
    g_bl = BossLever{};
    const unsigned id = l.id & 0x1FFFFFu;
    if (!BossSameActor(l.actor, l.id)) {
        Log("[boss] lever %d id %05X ABANDONED: %s; the actor was freed or reused (nothing restored)", l.lever, id, why);
        return;
    }
    const char* b12 = "not the lever's";
    if (l.set_bit12) {
        if (eprobe::BossBit12Clear(true, l.bit12_game, I32(l.actor + kCliffState), U32(l.actor + kCliffFlags)))
            b12 = FlagBits(l.actor + kCliffFlags, kCliffBit12, false) ? "cleared" : "FAULTED";
        else b12 = "kept (the game holds it too)";
    }
    const bool occ = l.posted_occ && (U32(l.actor + kCliffFlags) & kCliffBitOcc);
    Log("[boss] lever %d id %05X ABANDONED: %s (bit 12 %s, Occupied{0} %s)", l.lever, id, why, b12, occ ? "pending until he is realized again" : "not needed");
    if (occ) {
        g_bp = BossPending{};
        g_bp.on = true, g_bp.lever = l.lever, g_bp.id = l.id, g_bp.actor = l.actor, g_bp.occ0 = true, g_bp.give_up = g_now + kBossRestoreGiveUpMs;
    }
}

void BossLeverTick(double now) {
    const double dt = g_bl.last_tick > 0 && now > g_bl.last_tick ? (now - g_bl.last_tick) / 1000.0 : 0.0;
    g_bl.last_tick = now;
    const unsigned id = g_bl.id & 0x1FFFFFu;
    if (!BossRealized(g_bl.actor, g_bl.id, g_bl.entity)) return BossLeverAbandon("Cliff left the world");
    if (EntityRemoving(g_bl.entity)) return BossLeverAbandon("the game removes his entity");
    // nothing on him in a cutscene, while the world unloads or after an area change
    const eprobe::BossStop stop = BossStopNow(g_bl.area_ok, g_bl.area);
    if (stop != eprobe::BossStop::none) {
        Log("[boss] lever %d id %05X released early: %s", g_bl.lever, id, eprobe::BossStopText(stop));
        BossLeverRelease(eprobe::BossStopText(stop));
        return;
    }
    // his place BEFORE this tick's set (read after it, entity +0xC8 is the value just written): under levers 2 and 3 the mover's
    // motion since the previous tick's set, under 1 and 4 his distance from where the lever started
    WorldTransform cur{};
    if (ReadXf(g_bl.entity, cur)) {
        g_bl.drift = Dist(cur, g_bl.start);
        if (g_bl.drift > g_bl.max_drift) g_bl.max_drift = g_bl.drift;
        if (g_bl.lever == 2 || g_bl.lever == 3) g_bl.pushed += g_bl.drift;
    }
    if (g_bl.lever == 2 || g_bl.lever == 3) {
        if (!(ActorXf(g_bl.actor, kCliffVtSet, g_bl.start) && EntityXf(g_bl.entity, g_bl.start))) {
            Log("[boss] FAULT in the boss lever's placement: released");
            BossLeverRelease("fault");
            return;
        }
        ++g_bl.sets;
    }
    const std::uint32_t fl = U32(g_bl.actor + kCliffFlags);
    const std::int32_t st = I32(g_bl.actor + kCliffState);
    if (fl & kCliffBitOcc) {
        g_bl.occ_s += dt;
    } else if (g_bl.posted_occ && !g_bl.occ_lost_logged) {
        g_bl.occ_lost_logged = true;
        Log("[boss] lever %d id %05X: +0x1F8 bit 14 was cleared by the game (+0x1F8 0x%08X, state(+0x1F4) %d, %.1f s in)", g_bl.lever, id, fl, st,
            (now - g_bl.t0) / 1000.0);
    }
    if (g_bl.set_bit12) {
        if (st == 1 || (fl & 0x2u)) g_bl.bit12_game = true;  // 0x142FC78B0's companions: the game holds bit 12 too
        if (!(fl & kCliffBit12)) {
            if (!g_bl.bit12_logged) g_bl.bit12_logged = true, Log("[boss] lever %d id %05X: +0x1F8 bit 12 was cleared by the game: set again", g_bl.lever, id);
            FlagBits(g_bl.actor + kCliffFlags, kCliffBit12, true);
        }
    }
    if (now >= g_bl.next_line) {
        g_bl.next_line = now + 1000;
        Log("[boss] lever %d id %05X: drift %.2f m (%s), +0x1F8 0x%08X (occupied %d), phase(+0x1FC) %d, state(+0x1F4) %d, life %.0f", g_bl.lever, id, g_bl.drift,
            DriftWhat(g_bl.lever), fl, (fl & kCliffBitOcc) ? 1 : 0, I32(g_bl.actor + kCliffPhase), st, static_cast<double>(BossLife(g_bl.actor)));
    }
    if (now >= g_bl.t_end) BossLeverRelease("the end");
}

void BossWatchTick(double now) {
    if (!g_bw.on) return;
    const unsigned id = g_bw.id & 0x1FFFFFu;
    if (!BossRealized(g_bw.actor, g_bw.id, g_bw.entity) || EntityRemoving(g_bw.entity)) {
        Log("[boss] lever %d id %05X after release: Cliff left the world after %.0f s (moved %.2f m so far)", g_bw.lever, id, (now - g_bw.t0) / 1000.0, g_bw.moved);
        g_bw = BossWatch{};
        return;
    }
    WorldTransform cur{};
    if (ReadXf(g_bw.entity, cur)) {
        const double d = Dist(cur, g_bw.rel);
        if (d > g_bw.moved) g_bw.moved = d;
    }
    if (now < g_bw.t_end) return;
    const std::uintptr_t ac = g_bw.actor;
    const std::uint32_t fl = U32(ac + kCliffFlags);
    Log("[boss] lever %d id %05X after release: moved %.2f m in %.0f s, his entity's rounds %u, +0x1F8 0x%08X (occupied %d), phase(+0x1FC) %d, "
        "state(+0x1F4) %d, life %.0f, a88 0x%X",
        g_bw.lever, id, g_bw.moved, (now - g_bw.t0) / 1000.0, shots::ShotsBy(g_bw.entity) - g_bw.shots0, fl, (fl & kCliffBitOcc) ? 1 : 0, I32(ac + kCliffPhase),
        I32(ac + kCliffState), static_cast<double>(BossLife(ac)), U32(ac + kActFlags88));
    g_bw = BossWatch{};
}

void BossPendingTick(double now) {
    if (!g_bp.on) return;
    const unsigned id = g_bp.id & 0x1FFFFFu;
    const std::uintptr_t ac = g_bp.actor;
    if (!BossSameActor(ac, g_bp.id)) {
        Log("[boss] lever %d id %05X: the pending restore dropped: the actor was freed or reused (nothing restored)", g_bp.lever, id);
        g_bp = BossPending{};
        return;
    }
    if (now >= g_bp.give_up) {
        Log("[boss] lever %d id %05X: the pending restore given up after %.0f s (+0x1F8 0x%08X, a88 0x%X)", g_bp.lever, id, kBossRestoreGiveUpMs / 1000.0,
            U32(ac + kCliffFlags), U32(ac + kActFlags88));
        g_bp = BossPending{};
        return;
    }
    std::uint32_t state = 0;
    const std::uintptr_t ref = mem::Q(ac + kActEntRef);
    if (!mem::Rd(ac + kActState, state) || state != 2 || !ref || EntityRemoving(ref - 0x20)) return;  // not realized: later
    if (BossStopNow(false, 0) != eprobe::BossStop::none) return;                                     // a cutscene or an unload: later
    const std::uint32_t f0 = U32(ac + kCliffFlags), a0 = U32(ac + kActFlags88);
    bool ok = true;
    if (g_bp.occ0 && (f0 & kCliffBitOcc)) ok &= Post(g_bp.id, kOccupiedVt, 0);
    if ((g_bp.bits & 1u) && (U32(ac + kActFlags88) & 1u)) ok &= ActorBool(ac, kCliffVtHidden, 0);
    if ((g_bp.bits & 2u) && (U32(ac + kActFlags88) & 2u)) ok &= ActorBool(ac, kVtSleep, 0);
    Log("[boss] lever %d id %05X restored %s: +0x1F8 0x%08X -> 0x%08X, a88 0x%X -> 0x%X%s", g_bp.lever, id,
        g_bp.occ0 ? "on his return (Occupied{0})" : "after the cutscene (shown and woken)", f0, U32(ac + kCliffFlags), a0, U32(ac + kActFlags88),
        ok ? "" : " (a call FAULTED)");
    g_bp = BossPending{};
}

void BossTick(double now) {
    if (g_bl.on) BossLeverTick(now);
    BossWatchTick(now);
    BossPendingTick(now);
}
bool BossTickGuarded(double now) noexcept {
    __try {
        BossTick(now);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool BossLeverStart(int lever, double secs, char* msg, std::size_t cap) {
    if (lever == 0) {
        if (!g_bl.on) return std::snprintf(msg, cap, "no boss lever runs"), true;
        BossLeverRelease("enemy_probe 20 0");
        return std::snprintf(msg, cap, "released"), true;
    }
    if (lever < 1 || lever > kBossControl)
        return std::snprintf(msg, cap,
                             "enemy_probe 20 <lever: 1 Occupied, 2 + held at his place, 3 + +0x1F8 bit 12, 4 the control (nothing written); 0 releases> "
                             "[s, default 30]"),
               false;
    if (g_bl.on) return std::snprintf(msg, cap, "a boss lever runs (enemy_probe 20 0 releases it)"), false;
    if (g_bw.on) return std::snprintf(msg, cap, "lever %d's after-release watch runs (15 s)", g_bw.lever), false;
    if (g_bp.on) return std::snprintf(msg, cap, "a restore of lever %d is pending", g_bp.lever), false;
    if (g_t.on) return std::snprintf(msg, cap, "a MULE probe test runs (its shot counts would be cleared)"), false;
    if (!BossLeverCheck()) return std::snprintf(msg, cap, "the boss lever is off: its byte checks"), false;
    const eprobe::BossStop stop = BossStopNow(false, 0);
    if (stop != eprobe::BossStop::none) {
        Log("[boss] lever %d refused: %s", lever, eprobe::BossStopText(stop));
        return std::snprintf(msg, cap, "refused: %s", eprobe::BossStopText(stop)), false;
    }
    game::Entity* le = nullptr;
    WorldTransform sx{};
    double at[3] = {};
    if (game::TryGetLocalPlayer(&le) && le && game::TryGetTransform(le, &sx)) at[0] = sx.pos.x, at[1] = sx.pos.y, at[2] = sx.pos.z;
    enemy::BossActor b;
    double d = 0;
    if (!enemy::NearestBoss(at, 1, &b, &d)) {
        Log("[boss] lever %d: no Cliff known (the boss census has none): refused", lever);
        return std::snprintf(msg, cap, "no Cliff known"), false;
    }
    BossLever l;
    l.lever = lever, l.actor = b.obj, l.entity = b.entity;
    mem::Rd(b.obj + kActId, l.id);
    if (!BossRealized(l.actor, l.id, l.entity) || !ReadXf(l.entity, l.start)) {
        Log("[boss] lever %d: the Cliff %05X is not realized (or unreadable): refused", lever, b.actor & 0x1FFFFFu);
        return std::snprintf(msg, cap, "Cliff not realized"), false;
    }
    const unsigned id = l.id & 0x1FFFFFu;
    l.flags0 = U32(l.actor + kCliffFlags);
    l.a88_0 = U32(l.actor + kActFlags88);
    if (l.flags0 & kCliffBitOcc) {
        Log("[boss] lever %d id %05X refused: +0x1F8 0x%08X already has Occupied (bit 14)", lever, id, l.flags0);
        return std::snprintf(msg, cap, "already occupied"), false;
    }
    if (l.a88_0 & 3u) {  // Occupied{1} shows and wakes him (0x142FF2698..0x142FF26C0), and nothing would hide him again
        Log("[boss] lever %d id %05X refused: he is hidden or asleep (a88 0x%X)", lever, id, l.a88_0);
        return std::snprintf(msg, cap, "hidden or asleep"), false;
    }
    l.area_ok = game::ReadArea(&l.area);
    const double s = secs > 0 && secs <= 600 ? secs : kBossLeverDefaultS;
    l.t0 = g_now, l.t_end = g_now + s * 1000.0, l.next_line = g_now + 1000, l.last_tick = g_now;
    shots::ArmOwnerCounts(true);
    shots::ReserveOwner(l.entity);  // his slot first: 16 other shooters cannot starve his count
    l.shots0 = shots::ShotsBy(l.entity);
    l.missed0 = shots::OwnerRoundsMissed();
    l.on = true;
    g_bl = l;
    bool ok = true;
    if (lever != kBossControl) {
        ok = Post(l.id, kOccupiedVt, 1);
        g_bl.posted_occ = ok;
    }
    if (ok && lever == 3 && !(l.flags0 & kCliffBit12)) ok = g_bl.set_bit12 = FlagBits(l.actor + kCliffFlags, kCliffBit12, true);
    if (!ok) {
        Log("[boss] FAULT in the boss lever %d: released", lever);
        BossLeverRelease("fault");
        return std::snprintf(msg, cap, "fault"), false;
    }
    const std::uint32_t fl = U32(l.actor + kCliffFlags);
    Log("[boss] lever %d id %05X on for %.0f s at (%.2f, %.2f, %.2f), %.1f m: +0x1F8 0x%08X -> 0x%08X (occupied %d), a88 0x%X, phase(+0x1FC) %d, "
        "state(+0x1F4) %d, life %.0f%s",
        lever, id, s, l.start.pos.x, l.start.pos.y, l.start.pos.z, d, l.flags0, fl, (fl & kCliffBitOcc) ? 1 : 0, U32(l.actor + kActFlags88),
        I32(l.actor + kCliffPhase), I32(l.actor + kCliffState), static_cast<double>(BossLife(l.actor)),
        lever == kBossControl ? " (the control: nothing posted or written)" : "");
    return std::snprintf(msg, cap, "boss lever %d on %05X for %.0f s", lever, id, s), true;
}

// enemy_look -13 <m> [aim height m] (round 35): our Sam m from the nearest boss, on the line from where he stands, at a ground z
// (eprobe::BossLookPoint; dev_goto's placement and tracker, never the topmost-ground snap), facing it; the steered aim follows its
// entity.
bool LookBoss(double m, double up, char* msg, std::size_t cap) {
    game::Entity* le = nullptr;
    WorldTransform sx{};
    if (!game::TryGetLocalPlayer(&le) || !le || !game::TryGetTransform(le, &sx)) return std::snprintf(msg, cap, "no local Sam"), false;
    const double sp[3] = {sx.pos.x, sx.pos.y, sx.pos.z};
    enemy::BossActor b;
    double d = 0;
    if (!enemy::NearestBoss(sp, 0, &b, &d)) {
        Log("[enemy] look boss: no boss known (the boss census has none): refused");
        return std::snprintf(msg, cap, "no boss known"), false;
    }
    const double dist = m > 0 && m <= 200 ? m : 18.0, aim_up = up > 0 && up < 5 ? up : 1.4;
    const double bp[3] = {b.pos[0], b.pos[1], b.pos[2]};
    const eprobe::BossLook p = eprobe::BossLookPoint(sp, bp, dist);
    // Round 35 S0 (run 20261129-110523: the guest's spot 25 m off had no ground at the boss's z): the ground under the spot
    // (dev::GroundUnder, the static layer, 20 m above to 200 m below), else the old height (dev_goto's ground check then decides).
    // Review fix: first from just above the spot (2 m: the ground there, not an overhang, a roof or a canopy above it); the ray
    // from 20 m only when that one finds nothing (the slope's z under the surface).
    double gz = 0;
    int gr = dev::GroundUnder(p.x, p.y, p.z + rescue::rules::kStartNearUpM, p.z - rescue::rules::kStartDownM, &gz);
    if (gr == 0) gr = dev::GroundUnder(p.x, p.y, p.z + rescue::rules::kStartUpM, p.z - rescue::rules::kStartDownM, &gz);
    const bool ground = rescue::rules::StartGround(gr, gz, p.z);
    const double tz = ground ? (gz == 0 ? 0.001 : gz) : p.z;  // z 0 would mean dev_goto's topmost-ground snap
    char gnote[64];
    if (ground) std::snprintf(gnote, sizeof(gnote), "the ground there");
    else if (gr < 0) std::snprintf(gnote, sizeof(gnote), "the ground unchecked (ray %d): the slope's z", gr);
    else std::snprintf(gnote, sizeof(gnote), "no ground found there: the slope's z");
    char why[200] = {};
    const bool ok = dev::GotoFacing(p.x, p.y, tz, p.fx, p.fy, "look boss", why, sizeof(why));
    if (ok) shots::SetAimEntity(b.entity, aim_up, 180000.0);  // 3 min: the goto, a census and three bursts
    Log("[enemy] look boss id=%05X class %s at %.1f m (life %.0f/%.0f; it stands at %.2f, %.2f, %.2f; Sam to %.2f, %.2f, %.2f, %s): %s", b.actor & 0x1FFFFFu,
        b.cls == 1 ? "cliff" : "higgs", dist, b.m_ok[0] ? static_cast<double>(b.m[0]) : -1.0, static_cast<double>(b.life_max), b.pos[0], b.pos[1], b.pos[2], p.x,
        p.y, tz, gnote, why);
    return std::snprintf(msg, cap, "boss %05X: %s", b.actor & 0x1FFFFFu, why), ok;
}

}  // namespace

bool Probe(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
    if (!Check(msg, cap)) return false;
    switch (op) {
        case 0: return PickNearest(v[1], msg, cap);
        case 1: return Start(static_cast<int>(v[1]), static_cast<int>(v[2]), msg, cap);
        case 2: {
            if (!g_pick.sm) return std::snprintf(msg, cap, "no SkinnedModel"), false;
            if (!realbody::SetEnemyPoseSlot(g_pick.sm, 3)) return std::snprintf(msg, cap, "the pose slot refused it (no pose hook, or not the 77-joint layout)"), false;
            realbody::GetEnemySlotStats(true);
            g_pose_on = true;
            g_pose_t0 = g_now;
            g_pose_end = g_now + (v[1] > 0 ? v[1] : 4) * 1000.0;
            Log("[enemy] probe pose: our Sam's pose onto the MULE for %.0f s", v[1] > 0 ? v[1] : 4.0);
            return std::snprintf(msg, cap, "pose test"), true;
        }
        case 3:
            g_secs = v[1] > 0 ? v[1] : 8;
            g_path = static_cast<int>(v[2]);
            return std::snprintf(msg, cap, "tests: %.0f s, path %d", g_secs, g_path), true;
        case 4: {
            // our Sam v[1] m (default 10) from the picked MULE, facing it (the stills frame it)
            if (!StillOurs()) return std::snprintf(msg, cap, "no picked MULE"), false;
            WorldTransform mx{};
            game::Entity* le = nullptr;
            WorldTransform sx{};
            if (!ReadXf(g_pick.entity, mx) || !game::TryGetLocalPlayer(&le) || !le || !game::TryGetTransform(le, &sx)) return std::snprintf(msg, cap, "unreadable"), false;
            double dx = sx.pos.x - mx.pos.x, dy = sx.pos.y - mx.pos.y;
            const double l = std::sqrt(dx * dx + dy * dy);
            if (l < 0.5) dx = 1, dy = 0;
            else dx /= l, dy /= l;
            const double d = v[1] > 0 ? v[1] : 10.0;
            char why[160] = {};
            const bool ok = game::TeleportLocalPlayerFacing(mx.pos.x + dx * d, mx.pos.y + dy * d, game::kSnapRayCentreZ, -dx, -dy, game::TeleportMode::snap_to_ground, why, sizeof(why));
            Log("[enemy] probe: our Sam %.1f m from %05X, facing it: %s", d, g_pick.id, why);
            return std::snprintf(msg, cap, "%s", why), ok;
        }
        case 5: {
            // the shield (above): 1 on, 0 off
            if (!g_shield_reg) g_shield_reg = samdmg::Register(&ShieldFilter, "enemy probe shield (hidden runs: every hit on our Sam)");
            if (!g_shield_reg) return std::snprintf(msg, cap, "no shield: the Sam damage detour is not in or full (%s)", samdmg::OffReason()), false;
            g_shield.store(v[1] != 0);
            Log("[enemy] probe shield %s: every damage message on our Sam dropped while on (%u dropped so far)", v[1] != 0 ? "on" : "off", g_shield_drops.load());
            return std::snprintf(msg, cap, "shield %s (%u dropped)", v[1] != 0 ? "on" : "off", g_shield_drops.load()), true;
        }
        case 20: return BossLeverStart(static_cast<int>(v[1]), v[2], msg, cap);  // round 35: the boss lever
        case 9:
            BossLeverRelease("enemy_probe 9");
            Release("enemy_probe 9");
            if (g_pick.sm) realbody::SetEnemyPoseSlot(0, 0);
            g_t.on = false;
            g_pose_on = false;
            return std::snprintf(msg, cap, "released"), true;
        default: return std::snprintf(msg, cap, "unknown op %d", op), false;
    }
}

static void ProbeTick(game::Entity* /*local*/, bool /*local_ok*/, double now) noexcept {
    if (g_bl.on || g_bw.on || g_bp.on) {
        g_now = now;
        if (!BossTickGuarded(now)) {
            Log("[boss] FAULT in the boss lever tick: released");
            BossLeverRelease("fault");
            g_bl = BossLever{};
            g_bw = BossWatch{};
            g_bp = BossPending{};
        }
    }
    if (!g_t.on && !g_pose_on) {
        g_now = now;
        return;
    }
    if (!TickGuarded(now)) {
        Log("[enemy] FAULT in the probe tick: released");
        g_t.on = false;
        g_pose_on = false;
        Release("fault");
    }
}

std::uintptr_t PickedEntity() noexcept {
    std::uint32_t state = 0;
    if (!StillOurs() || !mem::Rd(g_pick.actor + kActState, state) || state != 2) return 0;
    const std::uintptr_t ref = mem::Q(g_pick.actor + kActEntRef);
    return ref ? ref - 0x20 : 0;
}

// ====================================================================================================================================
// P1a: mirrors, the host owning every enemy (docs/enemy-sync.md 8)
// ====================================================================================================================================
namespace {

constexpr std::uintptr_t kVtCutsceneRel = 0x142DCA0F0;  // DSMuleGameActor vt+0x138: hide + sleep in a cutscene (Occupied{0}'s call)
constexpr std::uintptr_t kRePath = 0x142AE5000;         // the patrol re-path after a placement (when +0x1088), variant B only
constexpr std::uintptr_t kPlaceRealized = 0x142AD21E0;  // the realized placement (checked only: P1a never calls it)
constexpr std::uintptr_t kActXf = 0x28, kActSave = 0xD0, kActRePathFlag = 0x1089;
constexpr std::size_t kActSaveSize = 0x3C;  // +0xD0..+0x10C, restored after vt+0x40 (as 0x142B5BAE0 does)
constexpr unsigned kMaxMirrors = 64;
constexpr double kFarRadiusM = 1000.0;

using FnPlace3 = void (*)(std::uintptr_t actor, const WorldTransform* xf, std::uint8_t one);
using FnActor = void (*)(std::uintptr_t actor);

Config g_ecfg;
bool g_want = false;          // enemy_sync=1
double g_hostp[3] = {};       // the guest: the host's Sam (the partner body here) this tick (M0's quick path)
bool g_have_hostp = false;
bool g_p1_ok = false;         // byte checks passed
bool g_varb_ok = false;       // variant B's re-path checked
bool g_ride_ok = false;       // round 23 B: the ride fields' byte checks (+0xE20 / +0x3C0: enemy_mirror_vehicle's second test)
bool g_sam_filter = false, g_npc_filter = false, g_observer = false;
bool g_switch = true;         // enemy_sync 1 / 2
bool g_stopped = false;       // a fault: off for the session
int g_place_variant = 0;      // enemy_sync 6: 0 A, 1 B
int g_tp_cadence = 0;         // enemy_sync 7: 3 = a teleport every 500 ms between the sets
std::atomic<bool> g_guard{true};
erules::KeySet g_mset;        // the frozen mirrors: entity -> actor id (any thread)
erules::KeySet g_oset;        // P1b, the guest: the enemies she owns (entity -> actor id; the observer)
std::atomic<unsigned> g_owned_hits_logged{0}, g_owned_hits{0};
// Round 24 (the M2 probe P2): the owned hits on our Sam per attacker id (the observer's worker threads: a slot claimed by a CAS of
// its id; at most 16 ids a session, the rest counted in the total only)
struct HitsById {
    std::atomic<std::uint32_t> id{0};
    std::atomic<unsigned> n{0};
};
HitsById g_owned_by_id[16];
void CountOwnedHit(std::uint32_t id) noexcept {
    if (!id) return;
    for (HitsById& s : g_owned_by_id) {
        std::uint32_t cur = s.id.load(std::memory_order_relaxed);
        if (cur == 0 && s.id.compare_exchange_strong(cur, id, std::memory_order_relaxed)) cur = id;
        if (cur == id) {
            s.n.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}
std::atomic<bool> g_any_frozen{false};
double g_tnow = 0;
game::Entity* g_body = nullptr;  // the partner body (the tick's)
std::uint32_t g_look_id = 0;      // the newest enemy_look's enemy (enemy_shot_test 0 takes it while it is a live mirror)
std::uint32_t g_outcome_id = 0;   // P1c: the newest outcome set here (enemy_camp 3, the guest) or carried here (the host): enemy_look -9
// P1b (docs/enemy-sync.md 10): the host's combat generation (the host bumps it on every reset; the guest keeps the newest seen)
std::uint32_t g_own_gen = 1;

// the world and the gate
std::uint32_t g_world = 0, g_gen = 0xFFFFFFFFu;
bool g_ready = false, g_private = false;
double g_ready_ms = 0;
bool g_fp_done = false;
std::uint16_t g_count = 0;
std::uint32_t g_ids = 0, g_guids = 0;
std::atomic<bool> g_mirroring{false};  // also read by the damage observer (worker threads)
std::atomic<int> g_role{0};
// ---- round 34 E / H: sections (docs/enemy-sync.md "Sections (round 34)"; game thread)
std::uint16_t g_area = 0xFFFF;              // game::ReadArea's last valid read (kept while an area change runs)
std::uint32_t g_area_changes = 0;
bool g_in_section = false;
char g_sec_tag[48] = "";                    // " (section WW1)" while in one
bool g_sec_logged = false;                  // the "section: in" line stands (an "out of" line once we leave)
std::uint16_t g_sec_logged_area = 0xFFFF;
int g_sec_logged_state = -1;
bool g_section_off = false;                 // F3 (the watchdog): the gate reads off until SectionRestore
std::set<std::uint32_t> g_sec_local;        // F2: ids never entered again until SectionRestore
std::set<std::uint32_t> g_far_entry_ids;    // logged once per id ("mirror entry far in section")
unsigned g_far_entries = 0;
std::map<std::uint32_t, double> g_dead_due;  // the host's OUTCOME dead (ms): released 3 s later in a section
unsigned g_dead_section_released = 0;
double g_stall_until = 0;                   // enemy_stall_test: the host sends no SEN1, the guest holds the silence release
bool g_stall_logged_end = true;
// enemy_look -12 (hidden runs, the guest): fire at the nearest mirror until the host's OUTCOME dead or the timeout
struct FireLoop {
    bool on = false;
    double t0 = 0, until = 0, next = 0;
    int attack = 0;  // 0 her own rifle (enemy_look + shots 4 2 2), else test HITs of that attack (enemy_hit_send)
    std::uint32_t id = 0;
    unsigned bursts = 0;
    std::set<std::uint32_t> fired;
} g_fire;
erules::FpGate g_last_gate = erules::FpGate::not_ours;
bool g_differ_logged = false, g_gate_logged = false;
double g_next_fp_try = 0, g_fp_retry = 0;

// ---- round 17 (R2, enemy_menu_keep; docs/enemy-sync.md 43; erules MenuKeepNow / MenuHoldsGuestPlace / GuestMenuKeep /
// MenuSilenceFrom / MenuBackstopKeeps): knocked-down MULEs kept lying on the guest while either player is in a menu (a terminal,
// postbox, MULE post, locker, the cargo menu, the pause menu or the cuff map: that player's Sam asleep). Game thread.
bool g_mk_want = false;    // enemy_menu_keep=1 with enemy sync installed
double g_mk_cap_ms = 0;    // erules::MenuKeepCapMs(enemy_pause_keep_s): 0 = off (a terminal / cargo menu / unnamed screen run's cap)
double g_mk_pause_keep_s = 0;  // enemy_pause_keep_s (round 17 review: a pause menu / map run's cap is erules::MenuRunCapMs(.., false))
// One side's menu run: on (ours: our Sam asleep while our activity is a menu; the partner's: its shown activity a menu), since
// when, when the last run ended (0: none since the reset), and its activity.
struct MenuRun {
    bool on = false;
    double since = 0, end = 0;
    wire::Activity act = wire::Activity::none;
    void Step(bool m, wire::Activity a, double now) {
        if (m && !on) since = now;
        if (!m && on) end = now;
        on = m;
        if (m) act = a;
    }
    double RunMs(double now) const { return on ? now - since : -1.0; }
    double SinceEndMs(double now) const { return end > 0 ? now - end : -1.0; }
    // round 17 review (finding 3): this run's cap by its kind (a terminal, the cargo menu or an unnamed screen: up to 600 s; the
    // pause menu or the map: enemy_pause_keep_s)
    bool Ui() const { return wire::UiActivity(act) || act == wire::Activity::none; }
    double CapMs() const { return g_mk_want ? erules::MenuRunCapMs(g_mk_pause_keep_s, Ui()) : 0.0; }
};
// a run's activity in the log (none: a screen whose game state the activity code does not name, Sam asleep in it)
const char* MenuRunName(wire::Activity a) { return a == wire::Activity::none ? "screen (no menu state named; Sam asleep)" : wire::ActivityName(a); }
MenuRun g_mk_ours, g_mk_peer;
// the host: her place held (the keep on), the place used now (her body missing), since when, why it was last used, the counts
bool g_mk_host_on = false, g_mk_host_used = false;
double g_mk_host_since = 0;
unsigned g_mk_host_runs = 0, g_mk_host_ticks = 0;
bool g_menu_keep_her = false;  // the host: her menu keeps her camps hers (as the pause keep; CampKeep)
unsigned g_mk_her_camp_runs = 0;
// the guest: her menu keep on, since when, its end (MenuSilenceFrom: 0 none), the counts
bool g_mk_guest_on = false;
double g_mk_guest_since = 0, g_mk_guest_end = 0;
unsigned g_mk_guest_runs = 0, g_mk_guest_kept = 0, g_mk_guest_down = 0, g_mk_tail_held = 0;
std::set<std::uint32_t> g_mk_tail_logged;  // a down mirror's silence release deferred by the tail (logged once per keep end)
// the guest's backstop: mirrors kept this host menu run (logged once each), the total
std::set<std::uint32_t> g_mk_bs_logged;
unsigned g_mk_bs_kept = 0;
// her body's last place on the host (CampHostTick held it kGuestPlaceHoldMs; round 17: written in HostTick whenever her body is
// here, so the menu keep and the camps hold the same place; review rv-gameplay 14)
double g_guest_last[3] = {}, g_guest_last_t = -1e18;

// ---- round 45 (M11 G87, docs/enemy-sync.md "Round 45: the per-GUID id table"): the open world's per-GUID id table. Both games
// say kCap2EnemyIdtab (enemy_idtab=1): the host sends its {actor id, GUID} pairs (IDMP); the guest binds a host id only when her
// actor of the same id carries the same GUID, and adopts the host's print (her beacon and her SCB1 headers say the host's), so a
// host-only enemy no longer turns all enemy sync off. Sections keep the equal-print gate (round 34) unchanged.
erules::Idtab g_idt;                    // the guest: the host's pairs (its newest complete table) and hers
bool g_idt_want = false;                // enemy_idtab=1 with enemy sync installed
ewire::IdmpCollect g_idt_collect;       // the guest: the host's IDMP packets
bool g_idt_complete = false;            // the guest: a complete host table is in g_idt
std::uint32_t g_idt_t_guids = 0, g_idt_t_ids = 0;  // ... its print (the host's key)
std::uint16_t g_idt_t_count = 0, g_idt_t_seq = 0;
bool g_idt_adopted = false;             // the guest: the host's print adopted (the table decides each binding)
// Round 45 review (G87 fix): the guest's pin. The host print she adopted in her current world (0 none), his beacon's world counter
// then (0 an older host), her world counter then; host_moved latched when his world moved on without hers (erules::IdtabHostMoved):
// no adoption until her own world changes (her follow load). Kept over a link drop (a host that reloaded meanwhile is still caught).
std::uint32_t g_idt_pin_guids = 0, g_idt_pin_host_world = 0, g_idt_pin_world = 0;
bool g_idt_host_moved = false;
bool g_idt_fake_moved = false;          // enemy_sync 10 3 1 (hidden runs, the guest): the host's beacon world counter read as moved on
unsigned g_idt_moved_count = 0, g_idt_share_refused = 0;
// round 45 review 2: his beacon's world counter and hers differ (erules::IdtabWorldsDiffer): adoption refused; spells counted
bool g_idt_worlds_differ = false;
unsigned g_idt_differ_count = 0;
bool g_idt_share_logged = false;
double g_idt_next = 0;                  // both: the next census of our pairs
std::vector<enemy::IdGuid> g_idt_ours;  // both: our newest pairs
std::uint32_t g_idt_ours_hash = 0;
bool g_idt_have_ours = false;
std::uint32_t g_idt_walk_hash = 0;      // both: the enemy ids of the newest walk (a change brings the census forward)
std::uint16_t g_idt_seq = 0;            // the host: its map generation
double g_idt_sent_ms = -1e18;
std::uint32_t g_idt_sent_gen = 0xFFFFFFFFu;
bool g_idt_dirty = true;
std::vector<std::vector<std::uint8_t>> g_idt_out;  // the host: IDMP packets not yet taken by channel 6
unsigned g_idt_tx = 0, g_idt_maps = 0, g_idt_rx = 0, g_idt_rx_bad = 0, g_idt_censuses = 0;
std::uint32_t g_idt_fake = 0;           // the guest, enemy_sync 10 1 <id> (hidden runs): her GUID for this id differs
std::set<std::uint32_t> g_idt_refused_ids, g_idt_collide_ids;  // the guest: host ids refused (any verdict) / refused as collide
unsigned g_idt_logged = 0, g_idt_released = 0, g_idt_binds = 0;
erules::IdtabStats g_idt_last;          // the last stats logged
bool g_idt_old_logged = false;
double g_gen_ms = 0;                    // this link generation's start (an old peer's missing CAPS: 15 s)
int g_idt_peer_last = -2;
// The host of more than two players: which guests mirror this world, and the sum of the links' resync epochs (it moves when one of
// them needs everything again: a new game, or one that fell behind).
bool g_guest_on[link::kMaxGuests] = {};
std::uint32_t g_star_epoch = 0;
bool StarHost(int role) noexcept { return role == 1 && link::Slots() > 1; }
// The partner's table capability: 1 it takes it, 0 it does not (an old build, or enemy_idtab=0 there), -1 not known yet (its CAPS
// not here: at most 15 s into a link session).
int IdtPeer(double now) {
    if (!g_idt_want) return 0;
    if (scene::PeerTakesEnemyIdtab()) return 1;
    if (StarHost(g_role)) {
        if (scene::AnyGuestTakesEnemyIdtab()) return 1;
        if (!link::AnyUp()) return -1;
    }
    if (scene::PeerCapsKnown() || now - g_gen_ms > 15000) return 0;
    return -1;
}
// The table decides each binding: the guest, her table adopted, in the open world.
bool IdtOn() { return g_role == 2 && g_idt_adopted && !g_in_section; }
// The world key every SCB1 header and our beacon carry: the host's print once the guest adopted it, else our own.
std::uint32_t KeyGuids() { return g_role == 2 && g_idt_adopted ? g_idt_t_guids : g_fp_done ? g_guids : 0; }
std::uint32_t KeyIds() { return g_role == 2 && g_idt_adopted ? g_idt_t_ids : g_fp_done ? g_ids : 0; }
std::uint16_t KeyCount() { return g_role == 2 && g_idt_adopted ? g_idt_t_count : g_fp_done ? g_count : std::uint16_t{0}; }
void IdtGuestRx(const std::vector<std::uint8_t>& m, double now);  // (below)
void GuidHex(const std::uint8_t (&g)[16], char (&out)[33]) {
    static const char* const kHex = "0123456789ABCDEF";
    for (int k = 0; k < 16; ++k) out[2 * k] = kHex[g[k] >> 4], out[2 * k + 1] = kHex[g[k] & 15];
    out[32] = 0;
}

// guards' counters (worker threads)
std::atomic<unsigned> g_att_drop{0}, g_att_seen{0}, g_att_logged{0}, g_att_obs_logged{0}, g_host_hits_logged{0};
std::atomic<unsigned> g_tgt_drop{0}, g_tgt_ours{0}, g_tgt_replays{0}, g_tgt_others{0}, g_tgt_rcx{0}, g_tgt_rcx20{0}, g_tgt_rcx38{0};
std::atomic<std::uintptr_t> g_our_sam{0};

// ---------------------------------------------------------------- shared reads
struct LocalEnemy {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0;
};
WorldTransform XfFromYaw(const WorldTransform& cur, const double (&pos)[3], float yaw) {
    // the current rotation turned about the up axis to the wanted yaw (keeps the game's own row convention and any tilt)
    WorldTransform x = cur;
    x.pos.x = pos[0], x.pos.y = pos[1], x.pos.z = pos[2];
    const double now = std::atan2(cur.rot.m[1][1], cur.rot.m[1][0]);
    const double d = static_cast<double>(yaw) - now, c = std::cos(d), s = std::sin(d);
    for (int r = 0; r < 3; ++r) {
        const double rx = cur.rot.m[r][0], ry = cur.rot.m[r][1];
        x.rot.m[r][0] = static_cast<float>(rx * c - ry * s);
        x.rot.m[r][1] = static_cast<float>(rx * s + ry * c);
    }
    return x;
}
float YawOfXf(const WorldTransform& t) { return static_cast<float>(std::atan2(t.rot.m[1][1], t.rot.m[1][0])); }
double Dist3(const double (&a)[3], const double (&b)[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}
bool LocalPlace(game::Entity* e, double (&p)[3]) {
    WorldTransform x{};
    if (!e || !ReadXf(reinterpret_cast<std::uintptr_t>(e), x)) return false;
    p[0] = x.pos.x, p[1] = x.pos.y, p[2] = x.pos.z;
    return true;
}
// The registry's enemy actors in use (the census's walk; ids and actors only). Round 17 (R3, actor_index=1): from the shared actor
// index while a pass at most CallMaxAgeMs old is in (every user reads the actor again through ReadActor: vtable, in use, id, its
// entity, before acting on it); else the walk of its own.
void WalkEnemies(std::vector<LocalEnemy>& out) {
    out.clear();
    if (actidx::Take(actidx::Use::esync, actidx::CallMaxAgeMs(), "[enemy] sync:")) {
        for (const actidx::Entry& e : actidx::Current())
            if (e.in_use && enemy::IsHumanEnemyId(e.id)) out.push_back(LocalEnemy{e.id, e.o});
        return;
    }
    const std::uintptr_t reg = mem::Q(A(kRegGlobal));
    std::int32_t ngroups = 0;
    if (!reg || !mem::Rd(reg + 0x440, ngroups) || ngroups <= 0 || ngroups > 512) return;
    const std::uintptr_t garr = mem::Q(reg + 0x448);
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = mem::Q(garr + 8ull * static_cast<unsigned>(gi));
        std::int32_t count = 0;
        if (!g || !mem::Rd(g + 0x40, count) || count <= 0 || count > 8192) continue;
        const std::uintptr_t arr = mem::Q(g + 0x48);
        if (!arr) continue;
        static std::vector<std::uintptr_t> objs;
        objs.resize(static_cast<std::size_t>(count));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (const std::uintptr_t o : objs) {
            if (!o) continue;
            std::uint8_t head[0x28] = {};
            if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) continue;
            std::uint32_t id = 0;
            std::memcpy(&id, head + kActId, 4);
            if (enemy::IsHumanEnemyId(id)) out.push_back(LocalEnemy{id, o});
        }
    }
}
// Round 45 (G87): a walk's enemy ids changed (a spawn, a despawn, a resurrect): our pairs' census comes forward (300 ms).
void IdtWalk(const std::vector<LocalEnemy>& v, double now) {
    if (!g_idt_want) return;
    std::uint32_t h = enemy::kFnvSeed, x = 0;
    for (const LocalEnemy& e : v) x ^= e.id * 2654435761u, h += e.id;  // order-free
    h ^= x * 16777619u;
    if (h == g_idt_walk_hash) return;
    g_idt_walk_hash = h;
    if (g_idt_next > now + 300) g_idt_next = now + 300;
}
// One enemy actor's state now (false: not the same in-use MULE actor any more).
struct ActorNow {
    std::uint32_t state = 0;
    std::uintptr_t entity = 0;
    bool realized = false, dead = false, hidden_or_asleep = false, seq_only = false, held = false;
    std::uint32_t a88 = 0, ea4 = 0;
    bool have_xf = false;
    WorldTransform xf{};
    double pos[3] = {};
};
bool ReadActor(std::uintptr_t actor, std::uint32_t id, ActorNow& a) {
    std::uint8_t in_use = 0;
    std::uint32_t aid = 0;
    if (!actor || mem::Q(actor) != A(kMuleVt) || !mem::Rd(actor + kActInUse, in_use) || !in_use || !mem::Rd(actor + kActId, aid) || aid != id) return false;
    mem::Rd(actor + kActState, a.state);
    const std::uintptr_t ref = mem::Q(actor + kActEntRef);
    a.entity = ref ? ref - 0x20 : 0;
    a.realized = a.state == 2 && a.entity;
    a.a88 = U32(actor + kActFlags88);
    a.ea4 = U32(actor + kMuleSeq);
    a.hidden_or_asleep = (a.a88 & 3u) != 0;
    a.seq_only = ((U32(actor + kMule124) >> 12) & 1u) != 0;
    a.held = ((a.ea4 >> 14) & 1u) != 0;
    if (a.realized) {
        std::uint64_t ef = 0;
        a.dead = mem::Rd(a.entity + 0x88, ef) && (ef & 0x80);
        a.have_xf = ReadXf(a.entity, a.xf);
    }
    if (!a.have_xf) {
        double p[3] = {};
        float rot[9] = {};
        if (mem::Read(actor + kActXf, p, sizeof(p)) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::fabs(p[0]) < 1e7 &&
            mem::Read(actor + kActXf + 0x18, rot, sizeof(rot))) {
            a.xf.pos.x = p[0], a.xf.pos.y = p[1], a.xf.pos.z = p[2];
            std::memcpy(&a.xf.rot, rot, sizeof(rot));
            a.have_xf = true;
        }
    }
    if (a.have_xf) a.pos[0] = a.xf.pos.x, a.pos[1] = a.xf.pos.y, a.pos[2] = a.xf.pos.z;
    return true;
}
bool InCutscene() {
    std::uint64_t flags = 0;
    std::uint32_t mask = 0;
    if (!game::ReadStopGates(&flags, &mask)) return false;
    return (flags & game::kGameStateCutscene) != 0;
}
bool InPrivateRoom() {
    std::uint64_t flags = 0;
    std::uint32_t mask = 0;
    if (!game::ReadStopGates(&flags, &mask)) return false;
    return (flags & game::kGameStatePrivateRoom) != 0;
}
bool ActorPlaceFar(std::uintptr_t actor, const WorldTransform& xf, bool variant_b) noexcept {
    std::uint8_t save[kActSaveSize];
    if (!mem::Read(actor + kActSave, save, sizeof(save))) return false;
    __try {
        reinterpret_cast<FnPlace3>(A(kVtPlace))(actor, &xf, 1);
        std::memcpy(reinterpret_cast<void*>(actor + kActSave), save, sizeof(save));
        if (variant_b) {
            *reinterpret_cast<volatile std::uint8_t*>(actor + kActRePathFlag) = 1;
            reinterpret_cast<FnActor>(A(kRePath))(actor);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- the guards (worker threads)
void LogDi(const char* head, const samdmg::View& v) {
    std::uintptr_t w[16] = {};
    mem::Read(v.di, w, sizeof(w));
    const char* rn = v.attacker ? mem::RttiName(mem::RttiOf(v.attacker)) : nullptr;
    std::uint32_t id = 0;
    g_mset.Find(v.attacker, &id);
    LogLater("%s (attacker %p %s = mirror %05X, amount %.1f; DamageInfo +0..+0x78: %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX)", head,
        reinterpret_cast<void*>(v.attacker), rn ? rn : "?", id, static_cast<double>(v.amount), static_cast<unsigned long long>(w[0]),
        static_cast<unsigned long long>(w[1]), static_cast<unsigned long long>(w[2]), static_cast<unsigned long long>(w[3]), static_cast<unsigned long long>(w[4]),
        static_cast<unsigned long long>(w[5]), static_cast<unsigned long long>(w[6]), static_cast<unsigned long long>(w[7]), static_cast<unsigned long long>(w[8]),
        static_cast<unsigned long long>(w[9]), static_cast<unsigned long long>(w[10]), static_cast<unsigned long long>(w[11]), static_cast<unsigned long long>(w[12]),
        static_cast<unsigned long long>(w[13]), static_cast<unsigned long long>(w[14]), static_cast<unsigned long long>(w[15]));
}
// round 35 S2 (X9): a frozen mirror soldier (g_mset) or her frozen boss copy (ecombat::BossMirrorEntity, 0 when none)
bool MirrorKey(std::uintptr_t key, std::uintptr_t boss) { return key && (g_mset.Find(key) || (boss && key == boss)); }
bool MirrorAttacker(std::uintptr_t attacker) {
    if (!attacker) return false;
    const std::uintptr_t boss = ecombat::BossMirrorEntity();
    if (MirrorKey(attacker, boss)) return true;
    const std::uintptr_t owner = mem::Q(attacker + 0x300);  // a weapon instance of a mirror [I]
    if (MirrorKey(owner, boss)) return true;
    // a weapon entity (DSWeaponEntity: the host's MULE hits name it, run 20261124-102043): its instance (+0x338), whose +0x300 is
    // the holder (the Enqueue's own test for our Sam)
    const std::uintptr_t inst = mem::Q(attacker + 0x338);
    const std::uintptr_t holder = inst ? mem::Q(inst + 0x300) : 0;
    return MirrorKey(holder, boss);
}
samdmg::Verdict MirrorAttackerFilter(const samdmg::View& v) {
    if (ephit::IsOwnApply(v.ctx)) return samdmg::Verdict::keep;  // round 28 E2: this game's own PHIT apply (the MULE's mirror as its attacker)
    const bool any = g_any_frozen.load(std::memory_order_relaxed) || ecombat::BossMirrorEntity() != 0;
    if (!any || !MirrorAttacker(v.attacker)) return samdmg::Verdict::keep;
    g_att_seen.fetch_add(1, std::memory_order_relaxed);
    erules::DamageIn d;
    d.mirror_attacker = true;
    d.guard = g_guard.load(std::memory_order_relaxed);
    const bool drop = erules::SamPolicy(d) == erules::Dmg::drop;
    if (drop) g_att_drop.fetch_add(1, std::memory_order_relaxed);
    if (g_att_logged.fetch_add(1, std::memory_order_relaxed) < 12) LogDi(drop ? "[enemy] mirror hit on our Sam: dropped" : "[enemy] mirror hit on our Sam: counted only (guard off)", v);
    return drop ? samdmg::Verdict::drop : samdmg::Verdict::keep;
}
// Observer (before the filters): the first 16 hits on our Sam while a mirror is frozen (guest), the first 8 on the host.
void MirrorHitObserver(std::uintptr_t sam, std::uintptr_t msg) {
    if (g_role == 1) {
        if (g_host_hits_logged.load(std::memory_order_relaxed) >= 8 || !g_mirroring) return;
        const samdmg::View v = samdmg::Read(sam, msg);
        const char* rn = v.attacker ? mem::RttiName(mem::RttiOf(v.attacker)) : nullptr;
        if (g_host_hits_logged.fetch_add(1, std::memory_order_relaxed) < 8)
            LogLater("[enemy] host: a hit on our Sam: attacker %p %s, amount %.1f (the reference for the guest's kept enemy rounds)", reinterpret_cast<void*>(v.attacker),
                rn ? rn : "?", static_cast<double>(v.amount));
        return;
    }
    if (g_oset.Size()) {
        // P1b: an enemy she owns hit her Sam (its own AI: before the filters, so the shield's drops count too)
        const samdmg::View v = samdmg::Read(sam, msg);
        std::uint32_t id = 0;
        bool owned = v.attacker && g_oset.Find(v.attacker, &id);
        if (!owned && v.attacker) {
            const std::uintptr_t holder = mem::Q(v.attacker + 0x300);
            const std::uintptr_t inst = mem::Q(v.attacker + 0x338);
            owned = (holder && g_oset.Find(holder, &id)) || (inst && mem::Q(inst + 0x300) && g_oset.Find(mem::Q(inst + 0x300), &id));
        }
        if (owned) {
            g_owned_hits.fetch_add(1, std::memory_order_relaxed);
            CountOwnedHit(id);
            if (g_owned_hits_logged.fetch_add(1, std::memory_order_relaxed) < 8) {
                const char* rn = mem::RttiName(mem::RttiOf(v.attacker));
                LogLater("[enemy] an owned enemy hit our Sam: attacker %p %s id %05X, amount %.1f (the shield %s)", reinterpret_cast<void*>(v.attacker), rn ? rn : "?", id,
                         static_cast<double>(v.amount), g_shield.load(std::memory_order_relaxed) ? "drops it" : "off");
            }
            return;
        }
    }
    if (!g_any_frozen.load(std::memory_order_relaxed) || g_att_obs_logged.load(std::memory_order_relaxed) >= 16) return;
    const samdmg::View v = samdmg::Read(sam, msg);
    if (g_att_obs_logged.fetch_add(1, std::memory_order_relaxed) >= 16) return;
    const char* rn = v.attacker ? mem::RttiName(mem::RttiOf(v.attacker)) : nullptr;
    LogLater("[enemy] a hit on our Sam while mirrors are frozen: attacker %p %s, a mirror: %s, amount %.1f, ref %p", reinterpret_cast<void*>(v.attacker), rn ? rn : "?",
        MirrorAttacker(v.attacker) ? "yes" : "no", static_cast<double>(v.amount), reinterpret_cast<void*>(v.ref));
}
npcdmg::Verdict MirrorTargetFilter(std::uintptr_t receiver, std::uintptr_t /*msg*/, const samdmg::View& v) {
    if (!g_any_frozen.load(std::memory_order_relaxed) || !receiver) return npcdmg::Verdict::keep;
    std::uint32_t id = 0;
    bool hit = false;
    if (g_mset.Find(receiver, &id, false)) hit = true, g_tgt_rcx.fetch_add(1, std::memory_order_relaxed);
    else if (g_mset.Find(receiver, &id, true)) hit = true, g_tgt_rcx20.fetch_add(1, std::memory_order_relaxed);
    else if (g_mset.Find(receiver - 0x38, &id, false)) hit = true, g_tgt_rcx38.fetch_add(1, std::memory_order_relaxed);
    if (!hit) return npcdmg::Verdict::keep;
    const std::uintptr_t sam = g_our_sam.load(std::memory_order_relaxed);
    if (sam && erules::NearKey(v.attacker, sam)) g_tgt_ours.fetch_add(1, std::memory_order_relaxed);
    else if (shots::IsReplayHit(v)) g_tgt_replays.fetch_add(1, std::memory_order_relaxed);
    else g_tgt_others.fetch_add(1, std::memory_order_relaxed);
    if (!g_guard.load(std::memory_order_relaxed)) return npcdmg::Verdict::keep;
    g_tgt_drop.fetch_add(1, std::memory_order_relaxed);
    return npcdmg::Verdict::drop;
}

// ---------------------------------------------------------------- the host
struct HostEnemy {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0;
    ActorNow now;
    double dist = -1;
    double last_pos[3] = {};
    double last_t = -1e18;
    float vel[3] = {};
    erules::VehTest veh = erules::VehTest::none;  // round 23 B: in a vehicle (every 1 s; SEN1 kInVehicle)
    double veh_next = 0;
};
std::vector<HostEnemy> g_host;
double g_host_walk_next = 0;
erules::Schedule g_sched;
erules::PoseSlots g_pslots;      // the captured enemies (logical slots k: SEP1's slot byte)
std::uintptr_t g_pslot_sm[erules::kPoseSlots] = {};
int g_pslot_real[erules::kPoseSlots] = {-1, -1, -1, -1, -1, -1, -1, -1};  // k -> the realbody slot (g_palloc)
double g_pslot_next[erules::kPoseSlots] = {};
std::uint32_t g_pslot_seq[erules::kPoseSlots] = {};
// P1b: the 8 enemy pose slots are shared by apply (mirrors, either game) and capture (the enemies this game owns): one allocator,
// apply first
erules::PoseAlloc g_palloc;
std::uint32_t g_sen_seq = 0;
struct SenderStats {
    unsigned sen = 0, entries = 0, c10 = 0, c2 = 0, c02 = 0, sep = 0, bytes = 0, no_guest = 0;
} g_ss, g_ss_logged;
double g_ss_next = 0;
std::uint64_t g_shooter_keys[erules::KeySet::kCap];
std::uint32_t g_shooter_vals[erules::KeySet::kCap];

void CaptureSlotOff(unsigned k) {
    if (g_pslot_real[k] >= 0) {
        if (g_palloc.At(g_pslot_real[k]) == erules::PoseAlloc::kCapture) {
            realbody::SetEnemySlot(static_cast<unsigned>(g_pslot_real[k]), 0, realbody::EnemySlotMode::off);
            g_palloc.Free(g_pslot_real[k]);
        }
        g_pslot_real[k] = -1;
    }
    g_pslot_sm[k] = 0;
}
void HostResetPoses() {
    for (unsigned k = 0; k < erules::kPoseSlots; ++k) CaptureSlotOff(k);
    g_pslots.Reset();
}
// The capture slots for the chosen enemies (2 Hz): `sm_of(id)` the realized SkinnedModel of an enemy we own (0 none).
template <class SmOf>
void UpdateCaptureSlots(const erules::PoseCand* pc, unsigned n, SmOf sm_of) {
    g_pslots.Update(pc, n, static_cast<unsigned>(g_ecfg.enemy_pose_count));
    for (unsigned k = 0; k < erules::kPoseSlots; ++k) {
        const std::uint32_t id = g_pslots.Id(k);
        const std::uintptr_t sm = id ? sm_of(id) : 0;
        if (sm == g_pslot_sm[k] && (sm == 0 || g_pslot_real[k] >= 0)) continue;
        CaptureSlotOff(k);
        if (!sm) continue;
        const int real = g_palloc.Take(erules::PoseAlloc::kCapture, static_cast<unsigned>(g_ecfg.enemy_pose_count));
        if (real < 0) continue;  // the mirrors have them (apply first)
        if (realbody::SetEnemySlot(static_cast<unsigned>(real), sm, realbody::EnemySlotMode::capture)) g_pslot_real[k] = real, g_pslot_sm[k] = sm;
        else g_palloc.Free(real);
        g_pslot_seq[k] = 0;
    }
}
// SEP1: each capture slot at its period, a new capture only.
void SendCaptures(double now) {
    for (unsigned k = 0; k < erules::kPoseSlots; ++k) {
        if (!g_pslot_sm[k] || g_pslot_real[k] < 0 || now < g_pslot_next[k]) continue;
        g_pslot_next[k] = now + g_pslots.Period(k);
        static ewire::EnemyPose p;
        double cms = 0;
        if (!realbody::CaptureEnemyFrame(static_cast<unsigned>(g_pslot_real[k]), &p.joints, &cms) || p.joints.seq == g_pslot_seq[k]) continue;
        g_pslot_seq[k] = p.joints.seq;
        p.slot = static_cast<std::uint8_t>(k);
        p.actor_id = g_pslots.Id(k);
        p.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now) & 0xFFFFFFFFull);
        p.joints.sender_ms = p.sender_ms;
        std::uint8_t buf[ewire::kSepMaxSize];
        const std::size_t size = ewire::EncodeEnemyPose(p, buf, sizeof(buf));
        if (size && link::SendCombatFrame(buf, size)) ++g_ss.sep, g_ss.bytes += static_cast<unsigned>(size);
    }
}
void HostReset() {
    HostResetPoses();
    g_host.clear();
    g_sched.Reset();
    g_host_walk_next = 0;
    shots::SetEnemyShooters(nullptr, nullptr, 0);
}

// round 23 B (below): the in-vehicle test of one MULE (erules::VehicleTest; the ride fields only with their byte checks) and its
// change line (the first 24).
erules::VehTest VehicleOf(std::uint32_t id, std::uintptr_t actor, std::uintptr_t entity, std::uint32_t* e20, std::int32_t* seat);
void NoteVehicle(std::uint32_t id, const char* who, erules::VehTest was, erules::VehTest now_t, std::uint32_t e20, std::int32_t seat);
void HostWalk(const erules::GuestPlaces& guests, double now) {
    std::vector<LocalEnemy> all;
    WalkEnemies(all);
    IdtWalk(all, now);  // round 45 (G87)
    std::vector<HostEnemy> next;
    next.reserve(all.size());
    for (const LocalEnemy& le : all) {
        HostEnemy h;
        for (const HostEnemy& o : g_host)
            if (o.id == le.id) {
                h = o;
                break;
            }
        h.id = le.id, h.actor = le.actor;
        if (!ReadActor(le.actor, le.id, h.now)) continue;
        h.dist = h.now.have_xf ? guests.NearestM(h.now.pos) : -1;
        if (g_ecfg.enemy_mirror_vehicle && now >= h.veh_next) {
            // round 23 B: every 1 s for each enemy the host sends (not only at a mirror's entry)
            h.veh_next = now + erules::kVehicleCheckMs;
            std::uint32_t e20 = erules::kVehicleIdNone;
            std::int32_t seat = -1;
            const erules::VehTest was = h.veh;
            h.veh = h.now.realized ? VehicleOf(h.id, h.actor, h.now.entity, &e20, &seat) : erules::VehTest::none;
            if (h.veh != was) NoteVehicle(h.id, "the host's", was, h.veh, e20, seat);
        }
        next.push_back(h);
    }
    g_host.swap(next);
}
// P1b (below): the epoch byte SEN1 carries, the phase (+0x110, 0xFF unknown), whether the host skips an enemy (the guest owns
// it, or a hand-over is pending: its copy is frozen here), the ownership tick.
std::uint8_t OwnEpochByte(std::uint32_t id);
std::uint8_t PhaseOf(std::uintptr_t actor);
bool HostSkips(std::uint32_t id);
void OwnHostTick(const TickIn& in, double now, const double (&guest)[3], bool have_guest);
// A fresh read of one enemy for its SEN1 entry (place, state, velocity from the last two samples).
bool HostEntry(HostEnemy& h, double now, const erules::GuestPlaces& guests, ewire::Enemy& e) {
    if (!ReadActor(h.actor, h.id, h.now) || !h.now.have_xf) return false;
    if (guests.n) h.dist = guests.NearestM(h.now.pos);
    if (h.last_t > -1e17 && now - h.last_t > 20 && now - h.last_t < 3000) {
        const double dt = (now - h.last_t) / 1000.0;
        for (int k = 0; k < 3; ++k) h.vel[k] = static_cast<float>((h.now.pos[k] - h.last_pos[k]) / dt);
    } else if (now - h.last_t >= 3000) {
        h.vel[0] = h.vel[1] = h.vel[2] = 0;
    }
    std::memcpy(h.last_pos, h.now.pos, sizeof(h.last_pos));
    h.last_t = now;
    e.actor_id = h.id;
    e.owner_epoch = OwnEpochByte(h.id);
    e.phase = PhaseOf(h.actor);
    e.state = static_cast<std::uint8_t>((h.now.realized ? ewire::kRealized : 0) | (h.now.dead ? ewire::kDead : 0) | (h.now.hidden_or_asleep ? ewire::kHidden : 0) |
                                        (h.now.held ? ewire::kSeqHeld : 0) | (g_pslots.SlotOf(h.id) >= 0 ? ewire::kPosed : 0) |
                                        ewire::DefeatBits(ecombat::HostDefeat(h.id)));  // P2: the outcome (the OUTCOME's redundancy)
    const double sp = std::sqrt(static_cast<double>(h.vel[0]) * h.vel[0] + static_cast<double>(h.vel[1]) * h.vel[1]);
    e.flags = static_cast<std::uint8_t>((sp > 0.2 ? ewire::kMoving : 0) | (h.veh != erules::VehTest::none ? ewire::kInVehicle : 0));
    for (int k = 0; k < 3; ++k) e.pos[k] = h.now.pos[k], e.vel[k] = h.vel[k];
    e.yaw = YawOfXf(h.now.xf);
    return true;
}

// Round 17 (R2, enemy_menu_keep): the host's menu keep ends (its end line only when her held place was used in it).
void MenuHostEnd(double now, const char* why) {
    if (!g_mk_host_on) return;
    if (g_mk_host_used) Log("[enemy] menu keep (host) over after %.1f s: %s", (now - g_mk_host_since) / 1000.0, why);
    g_mk_host_on = false, g_mk_host_used = false;
}
// Round 17 (R2, enemy_menu_keep; erules::MenuHoldsGuestPlace): her place on the host while her body is missing because either
// game is in a menu (his menu: his game removes her body 1 s after his Sam falls asleep; hers: her hidden poses), or in the 6 s
// tail after one (her body comes back only after his Sam is up, her load and the next walk): her live pose place while it is
// fresh (she keeps walking during his menu; her poses still arrive), else her last body place. SEN1 / SEP1, the walk, the pose
// slots and the camps then go on from it, so her mirrors' leases never go silent for a menu. True: `guest` holds her place.
bool MenuHostPlace(const TickIn& in, double now, bool have_body, double (&guest)[3]) {
    if (!g_mk_want) return have_body;
    const bool menu = g_mk_ours.on || g_mk_peer.on;
    double p[3] = {};
    const bool live = sync::PartnerPosePlace(p, 1000.0);
    // round 17 review (findings 2 / 3): each side's run by its own cap; the tail up to 20 s while her live pose place is fresh
    const bool ours_keeps = erules::MenuSideKeeps(g_mk_ours.CapMs(), g_mk_ours.on, g_mk_ours.RunMs(now), g_mk_ours.SinceEndMs(now), live);
    const bool hers_keeps = erules::MenuSideKeeps(g_mk_peer.CapMs(), g_mk_peer.on, g_mk_peer.RunMs(now), g_mk_peer.SinceEndMs(now), live);
    const bool hold = erules::MenuHoldsGuestPlace(have_body ? 0.0 : now - g_guest_last_t, ours_keeps, hers_keeps, g_mk_host_on);
    if (g_mk_host_on && (!hold || (have_body && !menu)))
        MenuHostEnd(now, !hold ? (menu ? "the cap of the menu run (terminal / cargo menu: the larger of enemy_pause_keep_s and 600 s; pause menu / map: "
                                         "enemy_pause_keep_s)"
                                       : "the menu closed and its tail ended with no body here (6 s; 20 s while her poses arrive)")
                               : "her body is back here");
    if (hold && !g_mk_host_on && !(have_body && !menu)) g_mk_host_on = true, g_mk_host_since = now;
    if (!g_mk_host_on || have_body) return have_body;
    if (!live && g_guest_last_t <= -1e17) return false;
    std::memcpy(guest, live ? p : g_guest_last, sizeof(guest));
    ++g_mk_host_ticks;
    if (!g_mk_host_used) {
        g_mk_host_used = true, ++g_mk_host_runs;
        double hs[3] = {};
        const bool have_host = in.local && LocalPlace(in.local, hs);
        const bool ours = g_mk_ours.on || (!g_mk_peer.on && g_mk_ours.end >= g_mk_peer.end);
        Log("[enemy] menu keep (host): %s %s%s: SEN1 goes on from her %s (%.0f m away, up to %.0f s; SEP1 only while "
            "this game's world runs)", ours ? "our" : "her", MenuRunName(ours ? g_mk_ours.act : g_mk_peer.act), menu ? "" : " (its tail)", live ? "live pose place" : "last place",
            have_host ? Dist3(hs, guest) : -1.0, (ours ? g_mk_ours : g_mk_peer).CapMs() / 1000.0);
    }
    return true;
}
void HostCorpseTick(const TickIn& in, double now);  // round 45 (M11 G90): the host's corpses (below)
void HostTick(const TickIn& in, double now) {
    double guest[3] = {};
    const bool have_body = in.body && LocalPlace(in.body, guest);
    if (have_body) std::memcpy(g_guest_last, guest, sizeof(guest)), g_guest_last_t = now;  // round 17 (R2): moved here from CampHostTick
    // round 17 (R2, enemy_menu_keep): her place held through either game's menu and its tail (every callee below takes `guest`, none
    // reads in.body: PartnerPlace stays false while her body is gone, as the cargo and store code expects)
    const bool have_guest = MenuHostPlace(in, now, have_body, guest);
    OwnHostTick(in, now, guest, have_guest);  // P1b (the guest-owned ones are followed even with no partner body here)
    // every guest's place (more than two players: the others' by their newest poses): an enemy counts by the guest nearest to it
    erules::GuestPlaces guests;
    if (have_guest) guests.Add(guest);
    for (unsigned k = 1; k < link::Slots(); ++k)
        if (double at[3]; g_guest_on[k] && link::GuestPlace(k, at)) guests.Add(at);
    if (!guests.n) {
        ++g_ss.no_guest;
        return;  // the guest is in another region (no partner body here): nothing to mirror
    }
    if (now >= g_host_walk_next) {
        g_host_walk_next = now + 500;
        HostWalk(guests, now);
        HostCorpseTick(in, now);  // round 45 (M11 G90): its corpses' states (CORPSE to a guest that takes them)
        // the pose slots (2 Hz): the nearest realized within 120 m (P1b: not the guest's: they are her captures)
        std::vector<erules::PoseCand> pc;
        // P2: a dead or down one is still posed (it lies where the host's lies), in the 5 Hz half, never taking a live one's fast rank
        for (const HostEnemy& h : g_host) {
            const bool down = h.now.dead || ecombat::HostDefeat(h.id) != 0;
            pc.push_back(erules::PoseCand{h.id, h.dist, h.now.realized && !HostSkips(h.id), down, truckv3::SeatHostOccupant(h.id),
                                          erules::HitPoseBoost(true, ecombat::HerHitAt(h.id), now)});  // round 45 (M11 G97)
        }
        UpdateCaptureSlots(pc.data(), static_cast<unsigned>(pc.size()), [](std::uint32_t id) -> std::uintptr_t {
            for (const HostEnemy& h : g_host)
                if (h.id == id && h.now.realized) return mem::Q(h.now.entity + 0xB8);
            return 0;
        });
        // the shooters for the enemy shots: the 10 Hz class (entity -> actor id); P1b: not the guest's (frozen here)
        unsigned ns = 0;
        for (const HostEnemy& h : g_host)
            if (ns < erules::KeySet::kCap && h.now.realized && h.dist >= 0 && h.dist <= g_ecfg.enemy_mirror_radius && !HostSkips(h.id))
                g_shooter_keys[ns] = h.now.entity, g_shooter_vals[ns] = h.id, ++ns;
        shots::SetEnemyShooters(g_shooter_keys, g_shooter_vals, ns);
    }
    // SEN1: the schedule's picks, read fresh, at most 2 frames (P1b: the guest's and the pending ones skipped)
    std::vector<erules::Cand> cand;
    cand.reserve(g_host.size());
    std::vector<unsigned> cidx;
    cidx.reserve(g_host.size());
    for (unsigned i = 0; i < g_host.size(); ++i)
        if (!HostSkips(g_host[i].id)) cand.push_back(erules::Cand{g_host[i].id, g_host[i].dist}), cidx.push_back(i);
    unsigned pick[erules::Schedule::kPerTick];
    // round 34 H (enemy_stall_test, hidden runs): no SEN1 while the stall runs (the guest's mirrors go silent: the watchdog's B1)
    const unsigned np = now < g_stall_until ? 0u
                                            : g_sched.Pick(cand.data(), static_cast<unsigned>(cand.size()), now, g_ecfg.enemy_mirror_radius, pick, erules::Schedule::kPerTick);
    static ewire::EnemyFrame f;
    unsigned at = 0;
    while (at < np) {
        f.n = 0;
        f.flags = 0;
        f.seq = ++g_sen_seq;
        f.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now) & 0xFFFFFFFFull);
        f.gen_tag = g_own_gen;
        if (InCutscene()) f.flags |= ewire::kSenderCutscene;
        for (; at < np && f.n < ewire::kSenMax; ++at) {
            HostEnemy& h = g_host[cidx[pick[at]]];
            ewire::Enemy e;
            if (!HostEntry(h, now, guests, e)) continue;
            const erules::Class c = erules::ClassOf(h.dist, g_ecfg.enemy_mirror_radius);
            (c == erules::Class::near10 ? g_ss.c10 : c == erules::Class::mid2 ? g_ss.c2 : g_ss.c02)++;
            f.e[f.n++] = e;
        }
        if (!f.n) continue;
        std::uint8_t buf[ewire::kSenMaxSize];
        const std::size_t size = ewire::EncodeEnemies(f, buf, sizeof(buf));
        if (size && link::SendCombatFrame(buf, size)) ++g_ss.sen, g_ss.entries += f.n, g_ss.bytes += static_cast<unsigned>(size);
    }
    SendCaptures(now);  // SEP1
    if (now >= g_ss_next) {
        const double secs = g_ss_next > 0 ? 5.0 : 0;
        g_ss_next = now + 5000;
        if (secs > 0) {
            const SenderStats d{g_ss.sen - g_ss_logged.sen, g_ss.entries - g_ss_logged.entries, g_ss.c10 - g_ss_logged.c10, g_ss.c2 - g_ss_logged.c2,
                                g_ss.c02 - g_ss_logged.c02, g_ss.sep - g_ss_logged.sep, g_ss.bytes - g_ss_logged.bytes, g_ss.no_guest - g_ss_logged.no_guest};
            Log("[enemy] sender: SEN1 %.1f/s (entries %.1f/s: 10 Hz %u, 2 Hz %u, rest %u), SEP1 %.1f/s (slots %u), bytes %.0f/s; %zu enemies, shooters %u",
                d.sen / secs, d.entries / secs, d.c10, d.c2, d.c02, d.sep / secs, g_pslots.Used(), d.bytes / secs, g_host.size(), shots::EnemyShooterCount());
        }
        g_ss_logged = g_ss;
    }
}

// ---------------------------------------------------------------- the guest
struct PoseRx {
    wire::JointFrame a, b;
    double ta = -1e18, tb = -1e18;  // the sender's unwrapped ms
    double rx = -1e18;
    bool foreign_logged = false;
};
struct Mirror {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0, sm = 0;
    double t_frozen = 0, last_tp = -1e18, next_err = 0;
    int slot = -1;
    std::uint32_t ea4_entry = 0;
    bool bit13_pre = false;  // +0xEA4 bit 13 already set before our Occupied{1} (the game's: Required{0} never clears it)
    double err = 0;
    bool frozen = false;
    bool own = false;        // P1b, the host: its copy of an enemy the guest owns (no lease: the ownership rules give it back)
    const char* why = "";    // a release held by a cutscene: its reason
    // round 23 B (docs/enemy-sync.md 14.8): the diagnostics, the not-holding rule, the in-vehicle test
    erules::TeleportRing tp;  // the driver's newest teleports
    unsigned tp5 = 0;         // teleports in the 5 s window
    double err_max5 = 0;      // its largest error in the 5 s window
    double veh_next = 0;      // the next in-vehicle test (1 s)
    erules::VehTest veh = erules::VehTest::none;
    std::uint32_t veh_e20 = erules::kVehicleIdNone;
    std::int32_t veh_seat = -1;
    bool nothold_logged = false;  // a follower (the host) not holding: logged once
    bool posed_once = false;      // round 23 C: it has had the owner's pose here (a frame pushed) since its freeze
    // round 28 T1 (vehicle_mule_v3): since when its host copy is in a vehicle with no truck of hers near (0: not), the truck
    double v3_unseated_since = 0;
    std::uint32_t v3_truck = 0;
    // round 45 (M11 G99): since when its host copy is out of the vehicle while it is seated (hidden) here (0: not; SeatExitSince)
    double v3_exit_since = 0;
    bool v3_exit_logged = false, v3_lag_logged = false;
    // round 45 (M11 G99): its host copy got out although his ride fields still name the truck (erules::V3GotOut; sticky until his
    // test says out or a fresh occupant record names it again)
    double v3_out_since = 0;
    bool v3_got_out = false;
    bool seated_v = false;  // its newest lease verdict was `seated` (or it entered seated): the status line's "all seated" counts only these
};
std::map<std::uint32_t, erules::Track> g_tracks;
// Round 47 (M13 D1; the host): the enemies she owns whose copy her SEN1 said dead (erules::HerDeadSticky): her kill carried as dead at
// the return even when her newest frame no longer says so (her copy unloaded or freed there first). Ended by the return (consumed),
// a take, any own reset and a world change.
std::set<std::uint32_t> g_her_dead;
unsigned g_her_dead_seen = 0, g_her_dead_kept = 0;
std::map<std::uint32_t, PoseRx> g_prx;
std::vector<Mirror> g_mirrors;
std::vector<LocalEnemy> g_local;
double g_local_next = 0, g_far_next = 0;
erules::SenderClock g_clock;
// The cutscene hold, stepped once a tick by Tick (whatever the gate): 0 normal, 1 hold, 2 release now (erules::CutsceneHold).
// Occupied{0} calls vt+0x138 (0x142DCA0F0: hide and sleep the actor) during a cutscene, so no release posts while it holds:
// a mirror given back then (the link, the gate, the switch, a fault) stays frozen in g_pending (the guards still match it)
// until the hold ends (review rv-safety 2).
erules::CutsceneHold g_cut;
int g_cut_step = 0;
bool g_holding = false;
std::vector<Mirror> g_pending;
// The far placement's originals (the guest's own places of the copies it moved, by id): put back on off, stop and the switch
// (rv-safety 7; an actor realized since is the game's again: forgotten).
struct FarOrig {
    std::uintptr_t actor = 0;
    WorldTransform xf{};
};
std::map<std::uint32_t, FarOrig> g_far_orig;
struct GuestStats {
    unsigned rx_sen = 0, rx_bad = 0, rx_entries = 0, rx_sep = 0, sep_bad = 0, sep_refused = 0, sep_foreign = 0;
    unsigned on = 0, released = 0, refused = 0, taken = 0, sets = 0, teleports = 0, no_pose = 0, far_placed = 0, far_faults = 0, set_faults = 0;
    unsigned host_refused = 0, host_released = 0, host_hidden_now = 0;  // M0
} g_gs;
std::vector<double> g_err_win;
unsigned g_sets_win = 0, g_tp_win = 0;
double g_gs_next = 0, g_att_next = 0;
unsigned g_logged_refusals = 0;
std::map<std::uint32_t, int> g_refused_once;  // id -> refusal logged
std::set<std::uint32_t> g_her_corpse_logged;   // round 47 (M13 D1): her own corpse's refusal (id) / entry (id | 0x80000000) logged
struct FarCheck {
    std::uint32_t id;
    std::uintptr_t actor;
    double due;
};
std::vector<FarCheck> g_far_checks;
std::vector<double> g_drift;
// round 23 B: the 30 s error summary's samples, the ids logged once over 20 m, the counts for the summary
std::vector<double> g_err_30;
double g_sum_next = 0;
std::set<std::uint32_t> g_over20;
struct MirrorB {
    unsigned worst = 0, over20 = 0, nothold = 0, vehicle = 0, retries = 0;
} g_mb;

// The MULE weapon component's flag +0x268 (the weapon update returns at once while it is set): our Occupied{1} sets it (the
// weapon's Occupied handler 0x142B07FB0 -> 0x142BB60F0). Its value before our freeze, by id; put back after our release when
// the release left it set (an unfrozen MULE that cannot fire: run 20261124-151942, her owned MULEs alerted 50 s without a round).
std::map<std::uint32_t, std::uint8_t> g_w268_pre;
std::atomic<unsigned> g_w268_restored{0};
std::uintptr_t EntityOfActor(std::uintptr_t actor) {
    const std::uintptr_t ref = mem::Q(actor + kActEntRef);
    return ref ? ref - 0x20 : 0;
}
void NoteWeaponPre(std::uint32_t id, std::uintptr_t actor) {
    const std::uintptr_t e = EntityOfActor(actor);
    if (e) g_w268_pre[id] = WeaponFlag(e);
}
bool WriteByte(std::uintptr_t at, std::uint8_t v) noexcept {
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(at) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void RestoreWeapon(std::uint32_t id, std::uintptr_t actor) {
    const auto it = g_w268_pre.find(id);
    if (it == g_w268_pre.end()) return;
    const std::uint8_t pre = it->second;
    g_w268_pre.erase(it);
    const std::uintptr_t e = EntityOfActor(actor);
    const std::uintptr_t c = e ? partner::FindComponentByName(reinterpret_cast<game::Entity*>(e), "DSNpcWeaponComponent") : 0;
    std::uint8_t now = 0xFF;
    if (!c || !mem::Rd(c + 0x268, now) || pre != 0 || now != 1) return;
    // a MULE that is down, dead (+0xEA0 3 / 4 / 5) or hidden / asleep (a88 & 3) now: the game may have set the flag itself
    // (review rv-safety 13): never re-armed by us
    const std::uint32_t st = U32(actor + 0xEA0), a88 = U32(actor + kActFlags88);
    if (st == 3 || st == 4 || st == 5 || (a88 & 3u)) {
        if (g_w268_restored.fetch_add(1) < 12)
            Log("[enemy] weapon flag kept id=%05X (+0x268 1: the MULE is down, dead or hidden now: state %u a88 0x%X)", id, st, a88);
        return;
    }
    if (WriteByte(c + 0x268, 0) && g_w268_restored.fetch_add(1) < 12)
        Log("[enemy] weapon flag restored id=%05X (+0x268 1 -> 0 after our release; it was 0 before our freeze)", id);
}
void PublishMirrors() {
    std::uint64_t k[erules::KeySet::kCap];
    std::uint32_t v[erules::KeySet::kCap];
    unsigned n = 0;
    for (const Mirror& m : g_mirrors)
        if (m.frozen && m.entity && n < erules::KeySet::kCap) k[n] = m.entity, v[n] = m.id, ++n;
    for (const Mirror& m : g_pending)
        if (m.entity && n < erules::KeySet::kCap) k[n] = m.entity, v[n] = m.id, ++n;
    g_mset.Publish(k, v, n);
    g_any_frozen.store(n > 0, std::memory_order_relaxed);
}
// P2: the mirrors hidden and put to sleep here because the host's copy is dead (PostRelease). Restored (unhidden
// and woken, only while it is still the same in-use MULE with those a88 bits) when the host's is alive again (a revive, a new
// host epoch), and on link loss, the gate off, a reset or a fault (review rv-safety 7: what we write is restored).
// Round 34 review: the a88 bits this game set (set_bits), so UnhideDead clears only those (never a hide or sleep the game set itself).
struct DeadHid {
    std::uintptr_t actor = 0;
    std::uint32_t set_bits = 0;
};
std::map<std::uint32_t, DeadHid> g_dead_hidden;
// Round 34 E: checked first (still the same in-use MULE with that id: never a call on another actor), only the bits not already set
// are set, each call SEH-guarded (ActorBool), the a88 bits read back. One line: "[enemy] mirror dead: id %05X hidden (...)", or
// "NOT hidden" with the reason (a failed call says FAULTED: the scenarios' nolog FAULT catches it).
void HideDead(std::uint32_t id, std::uintptr_t actor, const char* why) {
    ActorNow a;
    if (!ReadActor(actor, id, a)) {
        Log("[enemy] mirror dead: id %05X NOT hidden (%s: the actor is no longer that in-use MULE: nothing called)", id, why);
        return;
    }
    const std::uint32_t before = a.a88;
    bool ok = true;
    if (!(before & 1u)) ok = ActorBool(actor, kVtHidden, 1) && ok;
    if (!(before & 2u)) ok = ActorBool(actor, kVtSleep, 1) && ok;
    const std::uint32_t after = U32(actor + kActFlags88);
    DeadHid& d = g_dead_hidden[id];
    if (d.actor != actor) d = DeadHid{actor, 0};
    d.set_bits |= ~before & 3u;
    const bool both = (after & 3u) == 3u;
    Log("[enemy] mirror dead: id %05X %s (%s; the host's is dead; a88 0x%X -> 0x%X%s%s)", id, both ? "hidden" : "NOT hidden", why, before, after,
        ok ? "" : ", a call FAULTED", both ? ", asleep" : ", the bits did not take");
}
void UnhideDead(bool all, const char* why) {
    for (auto it = g_dead_hidden.begin(); it != g_dead_hidden.end();) {
        if (!all && ecombat::GuestDefeat(it->first) == static_cast<std::uint8_t>(erules::Defeat::dead)) {
            ++it;
            continue;
        }
        ActorNow a;
        const std::uint32_t ours = it->second.set_bits & 3u;  // only the bits HideDead set (review: never the game's own hide or sleep)
        if (ours && ReadActor(it->second.actor, it->first, a) && (a.a88 & ours)) {
            bool ok = true;
            if (a.a88 & ours & 1u) ok = ActorBool(it->second.actor, kVtHidden, 0) && ok;
            if (a.a88 & ours & 2u) ok = ActorBool(it->second.actor, kVtSleep, 0) && ok;
            Log("[enemy] mirror id=%05X shown and woken again (%s; a88 0x%X -> 0x%X%s)", it->first, why, a.a88, U32(it->second.actor + kActFlags88), ok ? "" : ", a call FAULTED");
        }
        it = g_dead_hidden.erase(it);
    }
}
// ---------------------------------------------------------------- round 45 (M11 G90, P5): corpses
// The host decides every death (docs/enemy-sync.md "Round 45: corpses and lethal rounds"). The host tracks its dead enemies
// (HostCorpseTick: lying, carried by its Sam, hidden, unloaded, gone; erules::HostCorpseState) and sends them as CORPSE (SCB1 type
// 14) to a guest whose scene CAPS say kCap2EnemyCorpse: a change at once, the set within 500 m of her every 5 s. The guest keeps
// the newest record per id, keeps the newest SEP1 frame of a dead one (its lying pose) and, for a mirror whose host copy is dead
// (erules::CorpseLease): keeps it frozen and posed lying where his lies, hides it (kept frozen) while he carries it or until a lying
// frame is here, gives it back hidden and asleep once his is hidden, unloaded or gone, and mirrors it again lying when she comes
// back to it (erules::CorpseEntry: this game's own earlier hide and his SEN1 'asleep' do not refuse it). Open world only (a
// section keeps its 3 s dead release).
bool g_corpse_want = false;  // enemy_corpses=1 with enemy sync installed
bool LogNth(unsigned n) { return n <= 60 || n % 50 == 0; }  // the corpse lines: the first 60, then every 50th
struct HostCorpse {
    std::uint8_t state = 0, flags = 0;
    std::uint16_t ver = 0;
    double pos[3] = {};
    float yaw = 0;
    double dist = -1;
    double end_ms = 0;   // when it became alive again or gone (forgotten kCorpseForgetMs later)
    bool dirty = true;   // changed since the last send
};
std::map<std::uint32_t, HostCorpse> g_hcorpse;
std::map<std::uint32_t, std::uint8_t> g_corpse_fake;  // hidden runs (enemy_sync 11): the state the host reports for an id (a test)
std::uint16_t g_corpse_ver = 0;
std::uint8_t g_corpse_epoch = 1;
double g_corpse_full_next = 0;
int g_corpse_peer_last = -2;
std::uint32_t g_corpse_seq = 0;
std::vector<std::vector<std::uint8_t>> g_corpse_out;
unsigned g_hc_changes = 0, g_hc_entries = 0, g_hc_msgs = 0, g_hc_logged = 0, g_hc_carried = 0, g_hc_gone = 0;
std::uint32_t g_hc_newest = 0;  // the newest corpse (enemy_sync 11's id 0)
struct GuestCorpse {
    std::uint8_t state = 0, flags = 0, epoch = 0;
    std::uint16_t ver = 0;
    double pos[3] = {};
    float yaw = 0;
    double rx = -1e18;
};
std::map<std::uint32_t, GuestCorpse> g_gcorpse;
struct CorpseFrame {
    wire::JointFrame f;
    double rx = -1e18;
};
std::map<std::uint32_t, CorpseFrame> g_corpse_pose;  // the newest SEP1 frame of a dead one: its lying pose, kept
struct CorpseHid {
    std::uintptr_t actor = 0;
    bool ours = false;  // this game set its +0x88 bit 0 (only that is ever cleared)
};
std::map<std::uint32_t, CorpseHid> g_corpse_hid;    // corpse mirrors hidden here, kept frozen
// Round 45 (M11 G100; docs/enemy-sync.md 36): the carried down MULEs (a knocked-out, asleep or tied MULE his Sam carries): the host's
// records (kCorpseDown entries of CORPSE, their own version counter), the guest's records, the mirrors hidden for them, her pick-up
// guard.
bool g_carry_want = false;  // enemy_carry=1 (with enemy_corpses) and enemy sync installed
std::map<std::uint32_t, HostCorpse> g_hdown;
std::map<std::uint32_t, std::uint8_t> g_down_fake;  // hidden runs (enemy_sync 12): the state the host reports for a down id (a test)
std::uint16_t g_down_ver = 0;
int g_carry_peer_last = -2;
unsigned g_hd_changes = 0, g_hd_carried = 0, g_hd_entries = 0;
std::uint32_t g_hd_newest = 0;
std::map<std::uint32_t, GuestCorpse> g_gdown;
std::set<std::uint32_t> g_carry_hid;     // mirrors hidden here as carried by the host's Sam (their +0x88 bit through CorpseHide)
std::set<std::uint32_t> g_pickup_hid;    // her pick-ups of host-owned mirrors refused (hidden, kept frozen)
bool g_pickup_posted = false;            // the one native info-log line of a session
unsigned g_gd_rx = 0, g_gd_hides = 0, g_gd_shows = 0, g_pickups = 0;
std::map<std::uint32_t, std::uint8_t> g_corpse_did;  // the last corpse act logged per id
// round 45 review (G90): a corpse mirror's entry number (g_gc_entries), put on its first act line after that entry, so a test can
// tell the line of a re-entered corpse from the one before she left (the act lines are otherwise the same)
std::map<std::uint32_t, unsigned> g_corpse_entry_no;
unsigned g_gc_rx = 0, g_gc_bad = 0, g_gc_old = 0, g_gc_frames = 0, g_gc_kept = 0, g_gc_hides = 0, g_gc_released = 0, g_gc_entries = 0, g_gc_logged = 0;
bool CorpsesOn() { return g_corpse_want && g_role == 2 && !g_in_section && scene::PeerTakesEnemyCorpses(); }
const GuestCorpse* CorpseRec(std::uint32_t id, double now) {
    const auto it = g_gcorpse.find(id);
    return it != g_gcorpse.end() && erules::CorpseFresh(now - it->second.rx) ? &it->second : nullptr;
}
bool HostDeadHere(std::uint32_t id) { return ecombat::GuestDefeat(id) == static_cast<std::uint8_t>(erules::Defeat::dead); }
// Round 45 (M11 G100): the guest takes the host's carried down MULEs now; its fresh record of one.
bool CarryOn() { return g_carry_want && CorpsesOn() && scene::PeerTakesEnemyCarry(); }
const GuestCorpse* DownRec(std::uint32_t id, double now) {
    const auto it = g_gdown.find(id);
    return it != g_gdown.end() && erules::CorpseFresh(now - it->second.rx) ? &it->second : nullptr;
}
// The kept lying frame of a corpse (the host's copy dead here), else nullptr.
const wire::JointFrame* CorpseFrameOf(std::uint32_t id) {
    if (!CorpsesOn() || !HostDeadHere(id)) return nullptr;
    const auto it = g_corpse_pose.find(id);
    return it != g_corpse_pose.end() ? &it->second.f : nullptr;
}
// Hidden here, kept frozen (the +0x88 bit 0 only: never put to sleep while frozen). One line per spell.
void CorpseHide(const Mirror& m, const char* why) {
    if (g_corpse_hid.count(m.id)) return;
    ActorNow a;
    if (!ReadActor(m.actor, m.id, a)) return;
    CorpseHid h;
    h.actor = m.actor, h.ours = !(a.a88 & 1u);
    const bool ok = !h.ours || ActorBool(m.actor, kVtHidden, 1);
    g_corpse_hid[m.id] = h;
    ++g_gc_hides;
    if (LogNth(++g_gc_logged))
        Log("[enemy] corpse id=%05X hidden here, kept frozen (%s; a88 0x%X -> 0x%X%s)", m.id, why, a.a88, U32(m.actor + kActFlags88), ok ? "" : ", the call FAULTED");
}
// Shown again (only the bit this game set, only while it is still that in-use MULE): before any release, on a revive, a reset.
void CorpseShow(std::uint32_t id, const char* why) {
    const auto it = g_corpse_hid.find(id);
    if (it == g_corpse_hid.end()) return;
    ActorNow a;
    if (it->second.ours && ReadActor(it->second.actor, id, a) && (a.a88 & 1u)) {
        const bool ok = ActorBool(it->second.actor, kVtHidden, 0);
        if (LogNth(++g_gc_logged))
            Log("[enemy] corpse id=%05X shown here (%s; a88 0x%X -> 0x%X%s)", id, why, a.a88, U32(it->second.actor + kActFlags88), ok ? "" : ", the call FAULTED");
    }
    g_corpse_hid.erase(it);
}
void CorpseShowAll(const char* why) {
    while (!g_corpse_hid.empty()) CorpseShow(g_corpse_hid.begin()->first, why);
    g_carry_hid.clear(), g_pickup_hid.clear();  // round 45 (M11 G100): hidden through CorpseHide, shown above
}
// The guest's records and frames forgotten (a world, the link, the switch).
void CorpseGuestForget(const char* why) {
    if (!g_gcorpse.empty() || !g_corpse_pose.empty())
        Log("[enemy] corpses: %zu record(s) and %zu lying frame(s) of the host's forgotten (%s)", g_gcorpse.size(), g_corpse_pose.size(), why);
    if (!g_gdown.empty()) Log("[enemy] carried down MULEs: %zu record(s) of the host's forgotten (%s)", g_gdown.size(), why);
    g_gcorpse.clear(), g_corpse_pose.clear(), g_corpse_did.clear(), g_corpse_entry_no.clear(), g_gdown.clear();
}
// One CORPSE message (SCB1 type 14) from the host (OwnDrain, after the world check).
void CorpseGuestRx(const std::vector<std::uint8_t>& m, double now) {
    static ewire::Corpse c[ewire::kCorpseMax];
    ewire::ScbHeader h;
    if (g_role != 2 || !g_corpse_want || !ewire::DecodeCorpses(m.data(), m.size(), h, c)) {
        ++g_gc_bad;
        return;
    }
    ++g_gc_rx;
    for (unsigned i = 0; i < h.n; ++i) {
        const ewire::Corpse& x = c[i];
        if (x.flags & ewire::kCorpseDown) {  // round 45 (M11 G100): a carried down MULE (its own records and versions)
            ++g_gd_rx;
            if (!g_carry_want) continue;
            GuestCorpse& r = g_gdown[x.key];
            const bool have = r.rx > -1e17;
            if (!erules::CorpseNewer(have, r.epoch, r.ver, x.epoch, x.ver)) {
                r.rx = now;
                continue;
            }
            const bool changed = !have || r.state != x.state;
            r.state = x.state, r.flags = x.flags, r.epoch = x.epoch, r.ver = x.ver, r.yaw = x.yaw, r.rx = now;
            std::memcpy(r.pos, x.pos, sizeof(r.pos));
            if (changed && LogNth(++g_gc_logged))
                Log("[enemy] carried down MULE id=%05X: the host's is %s at (%.1f %.1f %.1f) (ver %u%s)", x.key,
                    x.state == static_cast<std::uint8_t>(erules::CorpseState::none) ? "up again" : erules::CorpseStateText(x.state), x.pos[0], x.pos[1], x.pos[2], x.ver,
                    (x.flags & ewire::kCorpseTest) ? "; a test state (enemy_sync 12)" : "");
            if (x.state == static_cast<std::uint8_t>(erules::CorpseState::none)) g_gdown.erase(x.key);
            continue;
        }
        GuestCorpse& r = g_gcorpse[x.key];
        const bool have = r.rx > -1e17;
        if (!erules::CorpseNewer(have, r.epoch, r.ver, x.epoch, x.ver)) {
            ++g_gc_old;
            r.rx = now;  // (a resend of what we have: still fresh)
            continue;
        }
        const bool changed = !have || r.state != x.state;
        r.state = x.state, r.flags = x.flags, r.epoch = x.epoch, r.ver = x.ver, r.yaw = x.yaw, r.rx = now;
        std::memcpy(r.pos, x.pos, sizeof(r.pos));
        if (changed && LogNth(++g_gc_logged))
            Log("[enemy] corpse id=%05X: the host's is %s at (%.1f %.1f %.1f) (ver %u, a88 hidden %d asleep %d, realized %d%s)", x.key, erules::CorpseStateText(x.state),
                x.pos[0], x.pos[1], x.pos[2], x.ver, (x.flags & ewire::kCorpseHidden) ? 1 : 0, (x.flags & ewire::kCorpseAsleep) ? 1 : 0,
                (x.flags & ewire::kCorpseRealized) ? 1 : 0, (x.flags & ewire::kCorpseTest) ? "; a test state (enemy_sync 11)" : "");
        if (x.state == static_cast<std::uint8_t>(erules::CorpseState::none)) {
            g_gcorpse.erase(x.key);
            g_corpse_pose.erase(x.key);
        }
    }
}
// A SEP1 frame (GuestDrain): kept as the lying pose while the host's copy is dead.
void CorpseNoteFrame(std::uint32_t id, const wire::JointFrame& f, double now) {
    if (!g_corpse_want || g_role != 2 || !HostDeadHere(id)) return;
    CorpseFrame& c = g_corpse_pose[id];
    const bool first = c.rx < -1e17;
    c.f = f, c.rx = now;
    ++g_gc_frames;
    if (first && LogNth(++g_gc_logged)) Log("[enemy] corpse id=%05X: its lying frame is kept here (the host's SEP1 of his dead copy)", id);
}
// The host's Sam carries it: its entity's parent chain (+0x70, up to 4 levels) reaches our Sam (fault-free reads).
bool CarriedBySam(std::uintptr_t entity, std::uintptr_t sam) {
    if (!entity || !sam) return false;
    std::uintptr_t p = entity;
    for (int d = 0; p && d < 4; ++d) {
        p = mem::Q(p + 0x70);
        if (p && erules::NearKey(p, sam)) return true;
    }
    return false;
}
void CorpseHostLine(std::uint32_t id, const HostCorpse& c, const char* was) {
    if (!LogNth(++g_hc_logged)) return;
    Log("[enemy] corpse id=%05X on the host: %s -> %s at (%.1f %.1f %.1f), %.0f m from her (ver %u, a88 hidden %d asleep %d, realized %d%s)", id, was,
        erules::CorpseStateText(c.state), c.pos[0], c.pos[1], c.pos[2], c.dist, c.ver, (c.flags & ewire::kCorpseHidden) ? 1 : 0, (c.flags & ewire::kCorpseAsleep) ? 1 : 0,
        (c.flags & ewire::kCorpseRealized) ? 1 : 0, (c.flags & ewire::kCorpseTest) ? "; a TEST state (enemy_sync 11)" : "");
}
void CorpseHostReset(const char* why) {
    if (!g_hcorpse.empty()) Log("[enemy] corpses: %zu host record(s) forgotten (%s)", g_hcorpse.size(), why);
    if (!g_hdown.empty()) Log("[enemy] carried down MULEs: %zu host record(s) forgotten (%s)", g_hdown.size(), why);
    g_hcorpse.clear(), g_corpse_out.clear(), g_hdown.clear();
    g_corpse_epoch = static_cast<std::uint8_t>(g_corpse_epoch >= 255 ? 1 : g_corpse_epoch + 1);
    g_corpse_full_next = 0;
}
// Round 45 (M11 G100): the host's down (not dead) enemies his Sam carries: a record from the first carry on (erules::HostDownTrack),
// carried / lying where he put it down / unloaded / gone / alive again (up: forgotten 10 s later). Its CORPSE entries carry
// kCorpseDown and go only to a guest that takes them (kCap2EnemyCarry).
void HostDownTick(std::uintptr_t sam, double now) {
    if (!g_carry_want) return;
    const int p = scene::PeerTakesEnemyCarry() ? 1 : scene::PeerCapsKnown() ? 0 : -1;
    if (p != g_carry_peer_last && p >= 0) {
        if (p == 1) Log("[enemy] carried down MULEs: the partner takes them (kCap2EnemyCarry): a knocked-out, asleep or tied MULE our Sam carries is sent (her mirror hidden while carried)");
        else Log("[enemy] carried down MULEs: the partner does not take them (an older build, or enemy_carry=0 there): nothing sent (her mirror stays where it was)");
        g_carry_peer_last = p;
    }
    std::set<std::uint32_t> seen;
    for (const HostEnemy& h : g_host) {
        auto it = g_hdown.find(h.id);
        const bool known = it != g_hdown.end() && it->second.state != static_cast<std::uint8_t>(erules::CorpseState::none);
        const erules::Defeat d = h.now.realized ? erules::OutcomeOf(U32(h.actor + 0xEA0), h.now.ea4) : static_cast<erules::Defeat>(ecombat::HostDefeat(h.id));
        const bool down = !h.now.dead && d != erules::Defeat::none && d != erules::Defeat::dead;
        const bool carried = down && h.now.realized && CarriedBySam(h.now.entity, sam);
        const auto f = g_down_fake.find(h.id);
        const bool fake = f != g_down_fake.end() && down;
        if (!fake && !erules::HostDownTrack(known, down, carried)) continue;
        seen.insert(h.id);
        erules::DownCarryHostIn ci;
        ci.listed = true, ci.down = down, ci.realized = h.now.realized, ci.carried = carried;
        std::uint8_t st = static_cast<std::uint8_t>(erules::HostDownCarryState(ci));
        std::uint8_t fl = static_cast<std::uint8_t>(((h.now.a88 & 1u) ? ewire::kCorpseHidden : 0) | ((h.now.a88 & 2u) ? ewire::kCorpseAsleep : 0) |
                                                    (h.now.realized ? ewire::kCorpseRealized : 0));
        if (fake) st = f->second, fl |= ewire::kCorpseTest;
        if (it == g_hdown.end()) it = g_hdown.emplace(h.id, HostCorpse{}).first, it->second.state = 0xFF;
        HostCorpse& c = it->second;
        if (h.now.have_xf) std::memcpy(c.pos, h.now.pos, sizeof(c.pos)), c.yaw = YawOfXf(h.now.xf);
        c.dist = h.dist;
        if (st != c.state || fl != c.flags) {
            const bool state_changed = st != c.state;
            const char* was = c.state == 0xFF ? "new" : erules::CorpseStateText(c.state);
            c.state = st, c.flags = fl, c.ver = ++g_down_ver, c.dirty = true;
            if (state_changed) {
                ++g_hd_changes;
                if (st == static_cast<std::uint8_t>(erules::CorpseState::carried)) ++g_hd_carried, g_hd_newest = h.id;
                if (LogNth(++g_hc_logged))
                    Log("[enemy] carried down MULE id=%05X on the host (%s): %s -> %s at (%.1f %.1f %.1f), %.0f m from her (ver %u%s)", h.id, erules::DefeatText(static_cast<std::uint8_t>(d)),
                        was, st == static_cast<std::uint8_t>(erules::CorpseState::none) ? (h.now.dead ? "dead (a corpse now)" : "up again") : erules::CorpseStateText(st), c.pos[0], c.pos[1], c.pos[2], c.dist, c.ver,
                        (fl & ewire::kCorpseTest) ? "; a TEST state (enemy_sync 12)" : "");
            }
            c.end_ms = st == static_cast<std::uint8_t>(erules::CorpseState::none) || st == static_cast<std::uint8_t>(erules::CorpseState::gone) ? now : 0;
        }
    }
    for (auto& kv : g_hdown) {
        if (seen.count(kv.first) || kv.second.state == static_cast<std::uint8_t>(erules::CorpseState::gone) ||
            kv.second.state == static_cast<std::uint8_t>(erules::CorpseState::none))
            continue;
        kv.second.state = static_cast<std::uint8_t>(erules::CorpseState::gone), kv.second.flags = 0, kv.second.ver = ++g_down_ver, kv.second.dirty = true;
        kv.second.end_ms = now;
        ++g_hd_changes;
        Log("[enemy] carried down MULE id=%05X on the host: gone from the walk (dead, removed or unloaded for good)", kv.first);
    }
}
// The host's step (HostTick's 2 Hz walk): its dead enemies' states, the messages queued.
void HostCorpseTick(const TickIn& in, double now) {
    if (!g_corpse_want || g_role != 1 || g_in_section) return;
    const int p = scene::AnyGuestTakesEnemyCorpses() ? 1 : scene::PeerCapsKnown() ? 0 : -1;
    if (p != g_corpse_peer_last && p >= 0) {
        if (p == 1) Log("[enemy] corpses: the partner takes them (kCap2EnemyCorpse): this game sends its corpses (lying, carried, hidden, unloaded, gone)");
        else Log("[enemy] corpses: the partner does not take them (an older build, or enemy_corpses=0 there): nothing sent (her dead mirror is hidden at its release)");
        g_corpse_peer_last = p;
    }
    if (p != 1) return;
    const std::uintptr_t sam = in.local_ok ? reinterpret_cast<std::uintptr_t>(in.local) : 0;
    std::set<std::uint32_t> seen;
    for (const HostEnemy& h : g_host) {
        auto it = g_hcorpse.find(h.id);
        const bool known = it != g_hcorpse.end() && it->second.state != static_cast<std::uint8_t>(erules::CorpseState::none);
        // dead by its entity, the outcome table, or (unloaded: no entity to read) a corpse already known
        const bool dead = h.now.dead || ecombat::HostDefeat(h.id) == static_cast<std::uint8_t>(erules::Defeat::dead) || (known && !h.now.realized);
        if (!dead && it == g_hcorpse.end()) continue;
        seen.insert(h.id);
        erules::CorpseHostIn ci;
        ci.dead = dead, ci.listed = true, ci.realized = h.now.realized, ci.hidden = (h.now.a88 & 1u) != 0;
        ci.carried = dead && h.now.realized && CarriedBySam(h.now.entity, sam);
        std::uint8_t st = static_cast<std::uint8_t>(erules::HostCorpseState(ci));
        std::uint8_t fl = static_cast<std::uint8_t>(((h.now.a88 & 1u) ? ewire::kCorpseHidden : 0) | ((h.now.a88 & 2u) ? ewire::kCorpseAsleep : 0) |
                                                    (h.now.realized ? ewire::kCorpseRealized : 0));
        if (const auto f = g_corpse_fake.find(h.id); f != g_corpse_fake.end() && dead) st = f->second, fl |= ewire::kCorpseTest;
        if (it == g_hcorpse.end()) it = g_hcorpse.emplace(h.id, HostCorpse{}).first, it->second.state = 0xFF;
        HostCorpse& c = it->second;
        if (h.now.have_xf) std::memcpy(c.pos, h.now.pos, sizeof(c.pos)), c.yaw = YawOfXf(h.now.xf);
        c.dist = h.dist;
        if (st != c.state || fl != c.flags) {
            const bool state_changed = st != c.state;
            const char* was = c.state == 0xFF ? "new" : erules::CorpseStateText(c.state);
            c.state = st, c.flags = fl, c.ver = ++g_corpse_ver, c.dirty = true;
            if (state_changed) {
                ++g_hc_changes;
                if (st == static_cast<std::uint8_t>(erules::CorpseState::carried)) ++g_hc_carried;
                if (st == static_cast<std::uint8_t>(erules::CorpseState::lying)) g_hc_newest = h.id;
                CorpseHostLine(h.id, c, was);
            }
            c.end_ms = st == static_cast<std::uint8_t>(erules::CorpseState::none) || st == static_cast<std::uint8_t>(erules::CorpseState::gone) ? now : 0;
        }
    }
    // no longer in the walk (the actor gone from this world: incinerated, voided, removed): gone, once
    for (auto& kv : g_hcorpse) {
        if (seen.count(kv.first) || kv.second.state == static_cast<std::uint8_t>(erules::CorpseState::gone) ||
            kv.second.state == static_cast<std::uint8_t>(erules::CorpseState::none))
            continue;
        const char* was = erules::CorpseStateText(kv.second.state);
        kv.second.state = static_cast<std::uint8_t>(erules::CorpseState::gone), kv.second.flags = 0, kv.second.ver = ++g_corpse_ver, kv.second.dirty = true;
        kv.second.end_ms = now;
        ++g_hc_changes, ++g_hc_gone;
        CorpseHostLine(kv.first, kv.second, was);
    }
    HostDownTick(sam, now);  // round 45 (M11 G100): the carried down MULEs
    // the messages: the changed ones at once (any distance), the whole set within 500 m every 5 s
    const bool full = now >= g_corpse_full_next;
    if (full) g_corpse_full_next = now + erules::kCorpseResendMs;
    ewire::Corpse batch[ewire::kCorpseMax];
    unsigned n = 0;
    auto flush = [&]() {
        if (!n) return;
        ewire::ScbHeader hh;
        hh.guids_fp = KeyGuids(), hh.seq = ++g_corpse_seq;
        std::vector<std::uint8_t> buf(ewire::kScbHeader + ewire::kCorpseMax * ewire::kCorpseSize);
        const std::size_t size = ewire::EncodeCorpses(hh, batch, n, buf.data(), buf.size());
        if (size && g_corpse_out.size() < 32) {
            buf.resize(size);
            g_corpse_out.push_back(std::move(buf));
            g_hc_entries += n;
        }
        n = 0;
    };
    for (auto& kv : g_hcorpse) {
        HostCorpse& c = kv.second;
        const bool close_by = c.dist >= 0 && c.dist <= erules::kCorpseSendM;
        if (!c.dirty && !(full && close_by)) continue;
        c.dirty = false;
        ewire::Corpse& x = batch[n++];
        x = ewire::Corpse{};
        x.key = kv.first, x.ver = c.ver, x.state = c.state, x.flags = c.flags, x.yaw = c.yaw, x.epoch = g_corpse_epoch;
        std::memcpy(x.pos, c.pos, sizeof(x.pos));
        if (n == ewire::kCorpseMax) flush();
    }
    // round 45 (M11 G100): the carried down MULEs, flagged kCorpseDown (only to a guest that takes them: kCap2EnemyCarry)
    if (scene::PeerTakesEnemyCarry()) {
        for (auto& kv : g_hdown) {
            HostCorpse& c = kv.second;
            const bool close_by = c.dist >= 0 && c.dist <= erules::kCorpseSendM;
            if (!c.dirty && !(full && close_by)) continue;
            c.dirty = false;
            ewire::Corpse& x = batch[n++];
            x = ewire::Corpse{};
            x.key = kv.first, x.ver = c.ver, x.state = c.state, x.flags = static_cast<std::uint8_t>(c.flags | ewire::kCorpseDown), x.yaw = c.yaw, x.epoch = g_corpse_epoch;
            std::memcpy(x.pos, c.pos, sizeof(x.pos));
            ++g_hd_entries;
            if (n == ewire::kCorpseMax) flush();
        }
    }
    flush();
    // forgotten 10 s after alive again or gone (sent by then)
    for (auto it = g_hcorpse.begin(); it != g_hcorpse.end();)
        if (it->second.end_ms > 0 && now - it->second.end_ms > erules::kCorpseForgetMs) it = g_hcorpse.erase(it);
        else ++it;
    for (auto it = g_hdown.begin(); it != g_hdown.end();)
        if (it->second.end_ms > 0 && now - it->second.end_ms > erules::kCorpseForgetMs) it = g_hdown.erase(it);
        else ++it;
}
// Every tick (P1Tick): the queued CORPSE messages out on the reliable channel 6.
void CorpseFlush() {
    while (!g_corpse_out.empty() && link::SendCombat(g_corpse_out.front().data(), g_corpse_out.front().size())) {
        g_corpse_out.erase(g_corpse_out.begin());
        ++g_hc_msgs;
    }
}
// enemy_sync 0 / 11: the corpses' state.
void CorpseStatus() {
    if (!g_corpse_want) {
        Log("[enemy] corpses: off (enemy_corpses=0)");
        return;
    }
    if (g_role == 1) {
        unsigned by[erules::kCorpseStates] = {};
        for (const auto& kv : g_hcorpse) ++by[kv.second.state < erules::kCorpseStates ? kv.second.state : 0];
        Log("[enemy] corpses (host): partner %s; %zu tracked (lying %u, carried %u, hidden %u, unloaded %u, gone %u); changes %u, carried %u, gone %u; sent %u "
            "entries in %u messages (epoch %u, ver %u); test states %zu",
            g_corpse_peer_last == 1 ? "takes them" : g_corpse_peer_last == 0 ? "does not take them" : "not known yet", g_hcorpse.size(), by[1], by[2], by[3], by[4],
            by[5], g_hc_changes, g_hc_carried, g_hc_gone, g_hc_entries, g_hc_msgs, g_corpse_epoch, g_corpse_ver, g_corpse_fake.size());
        for (const auto& kv : g_hcorpse)
            Log("[enemy] corpse id=%05X (host): %s at (%.1f %.1f %.1f), %.0f m from her, ver %u%s", kv.first, erules::CorpseStateText(kv.second.state),
                kv.second.pos[0], kv.second.pos[1], kv.second.pos[2], kv.second.dist, kv.second.ver, (kv.second.flags & ewire::kCorpseTest) ? " (a test state)" : "");
        return;
    }
    unsigned shown = 0, hidden = 0;
    for (const Mirror& m : g_mirrors)
        if (m.frozen && HostDeadHere(m.id)) ++(g_corpse_hid.count(m.id) ? hidden : shown);
    Log("[enemy] corpses (guest): %s; records %zu, lying frames %zu (frames %u); corpse mirrors shown lying %u, hidden here %u; rx %u (bad %u, old %u); kept %u, "
        "hides %u, released hidden %u, frozen again lying %u",
        CorpsesOn() ? "on" : g_in_section ? "a section (the 3 s dead release)" : "off (the host does not send them)", g_gcorpse.size(), g_corpse_pose.size(), g_gc_frames,
        shown, hidden, g_gc_rx, g_gc_bad, g_gc_old, g_gc_kept, g_gc_hides, g_gc_released, g_gc_entries);
}
// enemy_sync 12 (round 45, M11 G100): the carried down MULEs' state.
void CarryStatus() {
    if (!g_carry_want) {
        Log("[enemy] carried down MULEs: off (enemy_carry=0 or enemy_corpses=0)");
        return;
    }
    if (g_role == 1) {
        unsigned by[erules::kCorpseStates] = {};
        for (const auto& kv : g_hdown) ++by[kv.second.state < erules::kCorpseStates ? kv.second.state : 0];
        Log("[enemy] carried down MULEs (host): partner %s; %zu tracked (carried %u, lying %u, unloaded %u, gone %u, up %u); changes %u, carried %u; sent %u entries "
            "(ver %u); test states %zu",
            g_carry_peer_last == 1 ? "takes them" : g_carry_peer_last == 0 ? "does not take them" : "not known yet", g_hdown.size(), by[2], by[1], by[4], by[5], by[0],
            g_hd_changes, g_hd_carried, g_hd_entries, g_down_ver, g_down_fake.size());
        for (const auto& kv : g_hdown)
            Log("[enemy] carried down MULE id=%05X (host): %s at (%.1f %.1f %.1f), %.0f m from her, ver %u%s", kv.first, erules::CorpseStateText(kv.second.state),
                kv.second.pos[0], kv.second.pos[1], kv.second.pos[2], kv.second.dist, kv.second.ver, (kv.second.flags & ewire::kCorpseTest) ? " (a test state)" : "");
        return;
    }
    Log("[enemy] carried down MULEs (guest): %s; records %zu (rx %u); hidden now %zu (hides %u, shown again %u); her pick-ups refused %u (now %zu)",
        CarryOn() ? "on" : "off (the host does not send them, or a section)", g_gdown.size(), g_gd_rx, g_carry_hid.size(), g_gd_hides, g_gd_shows, g_pickups,
        g_pickup_hid.size());
}
// M0 (enemy_host_guard): the mirrors given back hidden and asleep here because the host's copy is hidden there (never a live MULE
// beside her that the host's world put away). Shown and woken again (only the a88 bits we set, only while it is still the same
// in-use MULE) once the host's newest frame says realized and not hidden, the frames stop, or on off / reset.
struct HostHid {
    std::uintptr_t actor = 0;
    std::uint32_t a88_pre = 0;
};
std::map<std::uint32_t, HostHid> g_host_hid;
void HideHostHidden(std::uint32_t id, std::uintptr_t actor) {
    ActorNow a;
    if (!ReadActor(actor, id, a)) return;
    HostHid h;
    h.actor = actor, h.a88_pre = a.a88 & 3u;
    bool ok = true;
    if (!(h.a88_pre & 1u)) ok = ActorBool(actor, kVtHidden, 1) && ok;
    if (!(h.a88_pre & 2u)) ok = ActorBool(actor, kVtSleep, 1) && ok;
    g_host_hid[id] = h;
    g_gs.host_hidden_now = static_cast<unsigned>(g_host_hid.size());
    Log("[enemy] mirror id=%05X released hidden: hidden and asleep here while the host's is hidden (a88 0x%X -> 0x%X%s)", id, a.a88, U32(actor + kActFlags88),
        ok ? "" : ", a call FAULTED");
}
void UnhideHostHidden(bool all, const char* why, double now) {
    for (auto it = g_host_hid.begin(); it != g_host_hid.end();) {
        if (!all) {
            const auto t = g_tracks.find(it->first);
            const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
            if (erules::KeepHostHidden(z != nullptr, z ? now - t->second.rx_ms : 1e18, z && (z->state & ewire::kRealized), z && (z->state & ewire::kHidden))) {
                ++it;
                continue;
            }
        }
        ActorNow a;
        if (ReadActor(it->second.actor, it->first, a)) {
            bool ok = true;
            if ((a.a88 & 1u) && !(it->second.a88_pre & 1u)) ok = ActorBool(it->second.actor, kVtHidden, 0) && ok;
            if ((a.a88 & 2u) && !(it->second.a88_pre & 2u)) ok = ActorBool(it->second.actor, kVtSleep, 0) && ok;
            Log("[enemy] mirror id=%05X shown and woken again (%s; a88 0x%X -> 0x%X%s)", it->first, all ? why : "the host's is shown again or silent", a.a88,
                U32(it->second.actor + kActFlags88), ok ? "" : ", a call FAULTED");
        }
        it = g_host_hid.erase(it);
    }
    g_gs.host_hidden_now = static_cast<unsigned>(g_host_hid.size());
}
// Round 23 B (enemy_mirror_hold_check; docs/enemy-sync.md 14.8): the mirrors given back hidden and asleep here because they did not
// hold the owner's place (erules::NotHolding). M0's hide (only the a88 bits we set, only while it is the same in-use MULE); shown
// and woken again after 5 s (then the entry may mirror it again), or on off / reset. Its shots are still replayed from the owner's
// place meanwhile (NotHoldingShooter).
struct NotHold {
    std::uintptr_t actor = 0;
    std::uint32_t a88_pre = 0;
    double t = 0;
};
std::map<std::uint32_t, NotHold> g_nothold;
std::map<std::uint32_t, unsigned> g_nothold_n;  // id -> times hidden (the first is logged with its reason; then the first 3 and every 10th)
void HideNotHolding(std::uint32_t id, std::uintptr_t actor, double now) {
    ActorNow a;
    if (!ReadActor(actor, id, a)) return;
    NotHold h;
    h.actor = actor, h.a88_pre = a.a88 & 3u, h.t = now;
    bool ok = true;
    if (!(h.a88_pre & 1u)) ok = ActorBool(actor, kVtHidden, 1) && ok;
    if (!(h.a88_pre & 2u)) ok = ActorBool(actor, kVtSleep, 1) && ok;
    g_nothold[id] = h;
    const unsigned n = ++g_nothold_n[id];
    if (n <= 3 || n % 10 == 0)
        Log("[enemy] mirror id=%05X not holding (#%u): hidden and asleep here for %.0f s, then tried again (a88 0x%X -> 0x%X%s); its shots are still replayed "
            "from the owner's place", id, n, erules::kNotHoldRetryMs / 1000.0, a.a88, U32(actor + kActFlags88), ok ? "" : ", a call FAULTED");
}
void UnhideNotHolding(bool all, const char* why, double now) {
    for (auto it = g_nothold.begin(); it != g_nothold.end();) {
        if (!all && !erules::NotHoldRetry(now - it->second.t)) {
            ++it;
            continue;
        }
        ActorNow a;
        if (ReadActor(it->second.actor, it->first, a)) {
            bool ok = true;
            if ((a.a88 & 1u) && !(it->second.a88_pre & 1u)) ok = ActorBool(it->second.actor, kVtHidden, 0) && ok;
            if ((a.a88 & 2u) && !(it->second.a88_pre & 2u)) ok = ActorBool(it->second.actor, kVtSleep, 0) && ok;
            const unsigned n = g_nothold_n[it->first];
            if (all || n <= 3 || n % 10 == 0)
                Log("[enemy] mirror id=%05X shown and woken again (%s; a88 0x%X -> 0x%X%s)", it->first, all ? why : "not holding: the 5 s retry", a.a88,
                    U32(it->second.actor + kActFlags88), ok ? "" : ", a call FAULTED");
        }
        if (!all) ++g_mb.retries;
        it = g_nothold.erase(it);
    }
}
// Round 23 C (enemy_down_hold; docs/enemy-sync.md 14.9): the other player is down (death or KnotSpace, from its SEH1 beacon or the
// enemy_sync 9 fake). The partner's code in force here and ours; the guest's mirrors hidden while the host's Sam is down (kept
// frozen; only the hidden bit we set, only while it is the same in-use MULE), shown again when he is back, on every release of that
// mirror, and on off / reset (a new world forgets them untouched). The host's hidden followers go through the follower guard's own
// table (g_fhid). g_down_held: the ids held frozen in their last pose now (both roles).
static_assert(erules::kPlayerDownMax == shotw::kBeaconDownMax, "the beacon's down byte carries erules::PlayerDown");
std::uint8_t g_peer_down = 0;   // the partner's player: erules::PlayerDown in force here (0 up)
std::uint8_t g_our_down = 0;    // ours, as the beacon is told (latched, or the fake)
bool g_our_faint = false, g_peer_faint = false;  // round 38 (G35): the faint code (5) we send / the partner's: a notice, never a hold
int g_peer_fake = -1, g_our_fake = -1;  // enemy_sync 9 (hidden runs): -1 none
erules::DownLatch g_our_latch;
double g_down_t0 = 0, g_down_own_next = 0;
struct DownHid {
    std::uintptr_t actor = 0;
    bool pre = false;  // already hidden before ours
};
std::map<std::uint32_t, DownHid> g_down_hid;   // the guest's
std::set<std::uint32_t> g_down_held;           // both roles: held now
std::set<std::uint32_t> g_down_fhid;           // the host: followers hidden by the down rule (in g_fhid)
struct DownStats {
    unsigned holds = 0, hides = 0, refused = 0, no_change = 0, resumed = 0, downs = 0;
} g_ds;
bool DownOn() { return g_ecfg.enemy_down_hold && g_peer_down != 0; }
unsigned DownResume(const char* why);  // (below: shows every copy the hold hid)
const char* DownWho(bool ours);        // (below: "host Sam" / "guest Fragile", the character from each player's pick)
bool DownFreeze() { return erules::DownFreezesOwnership(g_ecfg.enemy_down_hold, g_our_down != 0, g_peer_down != 0); }
void DownHideMirror(std::uint32_t id, std::uintptr_t actor, const char* why) {
    if (g_down_hid.count(id)) return;
    ActorNow a;
    if (!ReadActor(actor, id, a)) return;
    DownHid h;
    h.actor = actor, h.pre = (a.a88 & 1u) != 0;
    const bool ok = h.pre || ActorBool(actor, kVtHidden, 1);
    g_down_hid[id] = h;
    ++g_ds.hides;
    Log("[enemy] down hold id=%05X: hidden here, kept frozen (%s; a88 0x%X -> 0x%X%s)", id, why, a.a88, U32(actor + kActFlags88), ok ? "" : ", the call FAULTED");
}
// One down-hidden mirror shown again (before any release posts: a copy released while hidden here could never fire again).
bool DownUnhideMirror(std::uint32_t id, const char* why) {
    const auto it = g_down_hid.find(id);
    if (it == g_down_hid.end()) return false;
    ActorNow a;
    if (!it->second.pre && ReadActor(it->second.actor, id, a)) {
        const bool ok = !(a.a88 & 1u) || ActorBool(it->second.actor, kVtHidden, 0);
        Log("[enemy] down hold id=%05X: shown again (%s; a88 0x%X -> 0x%X%s)", id, why, a.a88, U32(it->second.actor + kActFlags88), ok ? "" : ", the call FAULTED");
    }
    g_down_hid.erase(it);
    return true;
}
void DownUnhideAll(const char* why) {
    while (!g_down_hid.empty()) DownUnhideMirror(g_down_hid.begin()->first, why);
    g_down_held.clear();
}
// Round 23 review (erules::DownKeepsOff): the guest's sync turned off, or her Sam is not there, while the host's Sam is down (his
// reload after a death resets his fingerprint, so her gate goes to "waiting"; or his beacons stop meanwhile). Every frozen copy is
// kept frozen as it is: the hidden ones stay hidden, the others are held (nothing written: no place, no pose, no posts). Never
// given back alive. When he is back, DownResume shows and resumes them and the usual off release follows on the next tick; a world
// change forgets them, a link change, the switch off or a fault releases them as before. One line per spell.
bool g_down_kept = false;          // the keep is in force (logged once)
bool g_down_nothold_logged = false;  // the deferred not-holding retry was logged for this spell
bool g_down_nobeacon_logged = false; // DownTick: the partner down and its beacon gone (logged once per spell)
void SeatHoldReHide(Mirror& m, const char* why);  // round 29 T2 (below)
void DownKeep(const char* why) {
    unsigned held = 0;
    for (Mirror& m : g_mirrors) {
        if (!m.frozen || g_down_hid.count(m.id)) continue;
        SeatHoldReHide(m, "the down hold (sync off)");  // round 29 T2 review: never left shown, unplaced, at a seat
        if (g_down_held.insert(m.id).second) ++g_ds.holds;
        ++held;
    }
    if (g_down_kept) return;
    g_down_kept = true;
    Log("[enemy] down hold: sync off (%s) while the host's Sam is down: %u mirrors kept frozen (held %u, hidden %zu), none given back alive; "
        "released when he is back or the world changes", why, held + static_cast<unsigned>(g_down_hid.size()), held, g_down_hid.size());
}
void FreeSlot(Mirror& m) {
    if (m.slot >= 0) {
        if (g_palloc.At(m.slot) == erules::PoseAlloc::kApply) {
            realbody::SetEnemySlot(static_cast<unsigned>(m.slot), 0, realbody::EnemySlotMode::off);
            g_palloc.Free(m.slot);
        }
        m.slot = -1;
    }
}
// Round 28 T1 (vehicle_mule_v3; docs/enemy-sync.md 14.21; erules::SeatedV3): the guest's mirrors whose host copy sits in a truck
// she follows (the host's MULE drives it, vehicle_drive's follower holds her copy): kept frozen, hidden and asleep here (no
// place, no pose, no posts; M0's pattern: only the a88 bits we set, only while it is the same in-use MULE), never given back alive
// to board her copy. Shown and woken again when its host copy is out of the vehicle (then driven to the host's place as usual),
// before any release posts, and on off / reset / a fault; a new world forgets them untouched (an address and id can repeat).
struct SeatHid {
    std::uintptr_t actor = 0;
    std::uint32_t a88_pre = 0;
    std::uint32_t truck = 0;
    double since = 0;
    // round 29 T2 (vehicle_mule_seat; docs/enemy-sync.md 14.22): shown at its seat in her truck (SeatShowTick)
    bool shown = false;
    bool placed = false, placed_first = false;  // placed at a tick (placed_tick); that was its first shown tick (the meter's rule)
    std::uint32_t placed_tick = 0;              // review: the GuestTick of that placement (g_gtick: the meter counts only the next one)
    double placed_ms = 0;
    double seat_prev[3] = {};                   // the seat's place at that placement (the meter's truck-move test)
    std::uintptr_t entity = 0, cap = 0;         // its capsule we took out of the world (Capsule::Disable), 0 none
    double cap_retry_ms = 0;                    // review: Capsule::Disable failed: tried again at this time (kept hidden meanwhile)
    bool cap_fail_logged = false;
    std::uintptr_t nocap_entity = 0;            // its entity had no CapsuleComponent at all (a MULE has none; rechecked every 1 s while seated)
    bool nocap_logged = false;
    truckv3::SeatBodies bodies;                 // while shown: its art-part bodies and ragdoll switched off (truckv3::SeatBodiesOff)
    double body_probe_ms = 0;                   // the next probe line (1 s apart, 12 a seat episode)
    unsigned body_probe_lines = 0;
    bool woke = false, mover_off = false;       // shown: woken by us (drawn), its mover switched off by us
    // review: where it was placed (it stays there until moved out: SeatMoveOut): her truck then, the seat in its frame, its host id
    bool at_seat = false;
    truckv3::Xf truck_xf;
    double lpos[3] = {};
    std::uint32_t place_truck = 0;
};
std::map<std::uint32_t, SeatHid> g_seat_hid;
unsigned g_seat_hides = 0, g_seat_shows = 0, g_seat_entries = 0;
std::uint32_t g_gtick = 0;  // round 29 T2 review: GuestTick's count (the seat meter's "placed at the previous tick")
// Round 29 T2: a seated mirror's capsule back in the world (Capsule::Enable, validated by truckv3::SeatCapsuleOn). Review: the
// mirror is first moved out of her truck (SeatMoveOut); while GuestTick runs, the capsule comes back once the mirror stands clear of
// her truck's box (truckv3::SeatClearOf: the truck now, else where it was at the move), at most 10 s later; at once on off / reset /
// a fault; a new world forgets them untouched.
constexpr double kCapBackMaxMs = 10000.0;
struct CapBack {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0, entity = 0, cap = 0;
    std::uint32_t truck = 0;  // her truck's host id (0: none known: back at the next tick)
    bool truck_ok = false;
    truckv3::Xf truck_xf;     // ... where it was when the mirror was moved out
    double since = 0;
};
std::vector<CapBack> g_cap_back;
unsigned g_cap_lines = 0, g_seat_t2_lines = 0;
void CapBackNow(const CapBack& c, const char* why) {
    const bool ok = truckv3::SeatCapsuleOn(c.entity, c.cap);
    if (g_cap_lines < 200) {
        ++g_cap_lines;
        Log("[enemy] mirror id=%05X: its capsule %p back in the world (%s)%s", c.id, reinterpret_cast<void*>(c.cap), why,
            ok ? "" : ": NOT restored (not the same component any more, or its counter is down already)");
    }
}
void SeatCapBack(std::uint32_t id, SeatHid& h, const char* why, bool defer) {
    if (!h.cap) return;
    CapBack c;
    c.id = id, c.actor = h.actor, c.entity = h.entity, c.cap = h.cap, c.since = g_tnow;
    c.truck = h.place_truck, c.truck_ok = h.place_truck != 0, c.truck_xf = h.truck_xf;
    h.cap = 0, h.entity = 0;
    if (defer) g_cap_back.push_back(c);
    else CapBackNow(c, why);
}
// Whether a given-back seated mirror stands clear of her truck (its capsule can come back): the truck now when her game has it,
// else where it was; an actor gone or without a place: true (SeatCapsuleOn validates the component anyway).
bool CapBackClear(const CapBack& c) {
    ActorNow a;
    if (!c.truck || !ReadActor(c.actor, c.id, a) || !a.have_xf) return true;
    truckv3::Xf t;
    if (truckv3::V3TruckXf(c.truck, t)) return truckv3::SeatClearOf(t, a.pos);
    return !c.truck_ok || truckv3::SeatClearOf(c.truck_xf, a.pos);
}
void CapBackTick(bool all, const char* why) {
    for (std::size_t i = 0; i < g_cap_back.size();) {
        const bool late = g_tnow - g_cap_back[i].since >= kCapBackMaxMs;
        if (!all && !late && !CapBackClear(g_cap_back[i])) {
            ++i;
            continue;
        }
        const CapBack c = g_cap_back[i];
        g_cap_back.erase(g_cap_back.begin() + static_cast<std::ptrdiff_t>(i));
        CapBackNow(c, all ? why : late ? "still within her truck's box after 10 s: back all the same" : "clear of her truck");
    }
}
void SeatHideMirror(Mirror& m, double now) {
    const auto it = g_seat_hid.find(m.id);
    if (it != g_seat_hid.end() && it->second.actor == m.actor) {
        it->second.truck = m.v3_truck ? m.v3_truck : it->second.truck;
        return;
    }
    if (it != g_seat_hid.end()) SeatCapBack(m.id, it->second, "another actor with its id", false);  // round 29 T2
    ActorNow a;
    if (!ReadActor(m.actor, m.id, a)) return;
    SeatHid h;
    h.actor = m.actor, h.a88_pre = a.a88 & 3u, h.truck = m.v3_truck, h.since = now;
    bool ok = true;
    if (!(h.a88_pre & 1u)) ok = ActorBool(m.actor, kVtHidden, 1) && ok;
    if (!(h.a88_pre & 2u)) ok = ActorBool(m.actor, kVtSleep, 1) && ok;
    g_seat_hid[m.id] = h;
    FreeSlot(m);  // no pose for a hidden copy
    ++g_seat_hides;
    Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: kept frozen, hidden and asleep here (#%u; a88 0x%X -> 0x%X%s)", m.id, h.truck, g_seat_hides, a.a88,
        U32(m.actor + kActFlags88), ok ? "" : ", a call FAULTED");
}
// Round 29 T2 review: a mirror placed at a seat in her truck stays there (hidden, asleep or shown) until this: before it is shown,
// woken or given back (any verdict end, a release, off, a reset), it is moved out of the truck, beside it at its seat's side
// (truckv3::SeatOutLocal), upright, heading as the truck; then its capsule comes back only once it stands clear (CapBackTick).
// The truck: hers now when the mirror is within its box, else where it was at the mirror's last placement.
void SeatMoveOut(std::uint32_t id, SeatHid& h) {
    if (!h.at_seat) return;
    h.at_seat = false;
    ActorNow a;
    if (!ReadActor(h.actor, id, a) || !a.realized || !a.have_xf) return;
    truckv3::Xf now_xf;
    const truckv3::Xf* t = nullptr;
    if (truckv3::V3TruckXf(h.place_truck, now_xf) && !truckv3::SeatClearOf(now_xf, a.pos)) t = &now_xf;
    else if (!truckv3::SeatClearOf(h.truck_xf, a.pos)) t = &h.truck_xf;
    if (!t) return;  // clear of it already (her truck drove on while it was hidden)
    if (t == &now_xf) h.truck_xf = now_xf;  // (the capsule's clear test, where her game has no truck any more)
    double out[3];
    truckv3::SeatOutLocal(h.lpos, out);
    const double id3[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const truckv3::Xf w = truckv3::SeatWorld(*t, out, id3);
    // upright: the truck's forward row flattened, up = +z, row 0 = row 1 x row 2 (the identity's handedness)
    double f0 = t->rot[1][0], f1 = t->rot[1][1];
    const double fl = std::sqrt(f0 * f0 + f1 * f1);
    if (!(fl > 1e-3)) f0 = 0, f1 = 1;
    else f0 /= fl, f1 /= fl;
    WorldTransform xf = a.xf;
    xf.pos.x = w.pos[0], xf.pos.y = w.pos[1], xf.pos.z = w.pos[2];
    const float r[3][3] = {{static_cast<float>(f1), static_cast<float>(-f0), 0.0f}, {static_cast<float>(f0), static_cast<float>(f1), 0.0f}, {0.0f, 0.0f, 1.0f}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) xf.rot.m[i][j] = r[i][j];
    const bool ok = ActorXf(h.actor, kActorTeleport, xf) && ActorXf(h.actor, kVtSet, xf) && EntityXf(a.entity, xf);
    if (ok) ++g_gs.teleports;
    else ++g_gs.set_faults;
    if (g_seat_t2_lines < 200) {
        ++g_seat_t2_lines;
        Log("[enemy] mirror id=%05X: moved out of her truck 0x%06X (%s), %.1f m to its %s side (%.2f %.2f %.2f)%s", id, h.place_truck,
            t == &now_xf ? "her truck now" : "where her truck was at its last placement", truckv3::kSeatOutSideM, out[0] > 0 ? "right" : "left", w.pos[0],
            w.pos[1], w.pos[2], ok ? "" : ", a call FAULTED");
    }
}
bool SeatShowMirror(std::uint32_t id, const char* why, double now, bool defer = true) {
    const auto it = g_seat_hid.find(id);
    if (it == g_seat_hid.end()) return false;
    SeatMoveOut(id, it->second);              // round 29 T2 review: out of her truck first (still hidden and asleep if T1 hid it)
    SeatCapBack(id, it->second, why, defer);  // round 29 T2: its collision back (once clear of her truck while GuestTick runs)
    truckv3::SeatEnd(id);
    ActorNow a;
    if (ReadActor(it->second.actor, id, a)) {
        bool ok = true;
        if ((a.a88 & 1u) && !(it->second.a88_pre & 1u)) ok = ActorBool(it->second.actor, kVtHidden, 0) && ok;
        if ((a.a88 & 2u) && !(it->second.a88_pre & 2u)) ok = ActorBool(it->second.actor, kVtSleep, 0) && ok;
        // round 29 T2: shown awake, its mover back on (asleep, not by us: the game's Wake turns it on)
        if (it->second.mover_off && !(U32(it->second.actor + kActFlags88) & 2u)) ok = truckv3::SeatMoverSet(a.entity, true) && ok;
        // round 29 T2: its body parts and ragdoll back on their own layers (moved out already), after the show above: SetHidden(0)
        // keeps ours off (its snapshot), so they are restored here; still hidden (not by us): the ragdoll only
        truckv3::SeatBodiesOn(a.entity, it->second.bodies, !(U32(it->second.actor + kActFlags88) & 1u));
        ++g_seat_shows;
        Log("[enemy] mirror id=%05X out of V3 truck 0x%06X: shown and woken again here (%s; seated %.1f s; a88 0x%X -> 0x%X%s)", id, it->second.truck, why,
            now > it->second.since ? (now - it->second.since) / 1000.0 : 0.0, a.a88, U32(it->second.actor + kActFlags88), ok ? "" : ", a call FAULTED");
    }
    g_seat_hid.erase(it);
    return true;
}
void SeatShowAll(const char* why, double now) {
    while (!g_seat_hid.empty()) SeatShowMirror(g_seat_hid.begin()->first, why, now, false);
    CapBackTick(true, why);  // round 29 T2: the deferred ones at once (GuestTick may not run again)
}
// Round 29 T2: a shown seated mirror hidden and asleep again (T1's state: only the bits we set), its pose slot freed.
void SeatReHide(Mirror& m, SeatHid& h, const char* why) {
    ActorNow a;
    bool ok = true;
    if (ReadActor(h.actor, m.id, a)) {
        // its body parts and ragdoll back first (SetHidden(1) snapshots the parts already off: ours would stay off when shown);
        // hidden already (not by us): the ragdoll only
        truckv3::SeatBodiesOn(a.entity, h.bodies, !(a.a88 & 1u));
        if (!(a.a88 & 1u) && !(h.a88_pre & 1u)) ok = ActorBool(h.actor, kVtHidden, 1) && ok;
        if (!(a.a88 & 2u) && !(h.a88_pre & 2u)) ok = ActorBool(h.actor, kVtSleep, 1) && ok;
    }
    h.bodies = truckv3::SeatBodies{};
    // asleep again (the game's Sleep turns the mover off; Wake at the give-back turns it on); not asleep (a fault): its mover back on
    if (h.mover_off && ReadActor(h.actor, m.id, a) && !(a.a88 & 2u)) truckv3::SeatMoverSet(a.entity, true);
    h.woke = false, h.mover_off = false;
    FreeSlot(m);
    h.shown = false, h.placed = false;
    if (g_seat_t2_lines < 200) {
        ++g_seat_t2_lines;
        Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: hidden and asleep again (%s)%s", m.id, h.truck, why, ok ? "" : ", a call FAULTED");
    }
}
// Round 29 T2 review: a shown seated mirror hidden and asleep again (the down hold never places it); not shown: nothing.
void SeatHoldReHide(Mirror& m, const char* why) {
    const auto it = g_seat_hid.find(m.id);
    if (it != g_seat_hid.end() && it->second.shown && it->second.actor == m.actor) SeatReHide(m, it->second, why);
}
bool ReleaseHeld() { return g_holding || InCutscene(); }
// The posts that give one mirror back: only while it is still the same in-use MULE actor AND still frozen by us (+0xEA4 bit 14:
// cleared means a game sequence took it: forgotten, nothing posted, as the lease's "taken"); Required{0} only when bit 13 was
// clear before our freeze (Occupied{0} keeps bit 13; a bit the game set is never cleared by us). True: the posts were made (and
// the weapon flag restored) now.
bool PostRelease(const Mirror& m, const char* why) {
    std::uint8_t in_use = 0;
    std::uint32_t id = 0;
    const bool same = mem::Q(m.actor) == A(kMuleVt) && mem::Rd(m.actor + kActInUse, in_use) && in_use && mem::Rd(m.actor + kActId, id) && id == m.id;
    const std::uint32_t before = same ? U32(m.actor + kMuleSeq) : 0;
    const bool ours = same && ((before >> 14) & 1u);
    if (ours) {
        Post(m.id, kOccupiedVt, 0);
        if (!m.bit13_pre) Post(m.id, kRequiredVt, 0);
        RestoreWeapon(m.id, m.actor);
    }
    // P2 (docs/enemy-sync.md 9): the host's copy is dead: hers is never given back alive (it would stand up in her world); hidden
    // and asleep here (Eligible then refuses it). Down: given back alive (it stands up until she returns; it is frozen lying again).
    const std::uint8_t defeat = same ? ecombat::GuestDefeat(m.id) : 0;
    if (same && erules::DeadRelease(defeat) == erules::ReleaseAs::hide_sleep) {
        HideDead(m.id, m.actor, "released dead");
    } else if (same && defeat) {
        Log("[enemy] mirror id=%05X released while %s on the host: given back alive here (frozen lying again when she returns)", m.id, erules::DefeatText(defeat));
    }
    ++g_gs.released;
    Log("[enemy] lease released id=%05X: %s (ea4 0x%X->0x%X)%s", m.id, why, before, same ? U32(m.actor + kMuleSeq) : 0,
        !same ? " (the actor is gone: forgotten)" : !ours ? " (bit 14 already clear: a game sequence took it; forgotten, nothing posted)" : "");
    return ours;
}
// Give one mirror back (only one we froze). During a cutscene hold: kept frozen in g_pending, released when the hold ends.
// True: posted now (not held, still ours).
bool ReleaseMirror(Mirror& m, const char* why) {
    if (!m.frozen) return false;
    DownUnhideMirror(m.id, "released");  // round 23 C: shown first (never released hidden)
    CorpseShow(m.id, "released");        // round 45 (M11 G90): likewise (PostRelease hides a dead one again with its own bits)
    g_carry_hid.erase(m.id), g_pickup_hid.erase(m.id);  // round 45 (M11 G100): (shown by CorpseShow above)
    SeatShowMirror(m.id, "released", 0, !g_stopped && g_switch);  // round 28 T1: likewise (round 29 T2: moved out of her truck, its capsule back once clear while ticking)
    g_down_held.erase(m.id);
    m.frozen = false;
    FreeSlot(m);
    if (ReleaseHeld()) {
        Mirror p = m;
        p.why = why;
        g_pending.push_back(p);
        PublishMirrors();  // still matched by the guards (it is still frozen)
        Log("[enemy] lease release id=%05X held: %s during a cutscene (posted when the hold ends)", m.id, why);
        return false;
    }
    PublishMirrors();  // the guards stop matching it at once
    return PostRelease(m, why);
}
void ReleaseAll(const char* why) {
    bool any = false;
    for (Mirror& m : g_mirrors) {
        if (m.frozen) ReleaseMirror(m, why), any = true;
        FreeSlot(m);
    }
    g_mirrors.clear();
    PublishMirrors();
    if (any) Log("[enemy] every mirror released (%s)%s", why, g_pending.empty() ? "" : "; the cutscene holds some");
}
// The held releases, once the cutscene hold ends (Tick).
void DrainPending() {
    if (g_pending.empty() || ReleaseHeld()) return;
    std::vector<Mirror> p;
    p.swap(g_pending);
    PublishMirrors();
    for (const Mirror& m : p) PostRelease(m, m.why);
    Log("[enemy] %zu held release(s) posted (the cutscene hold ended)", p.size());
}
// The far placement undone: every copy we moved and that is still unrealized here goes back to its own place.
void RestoreFar(const char* why) {
    if (g_far_orig.empty()) return;
    unsigned back = 0, gone = 0;
    for (const auto& kv : g_far_orig) {
        ActorNow a;
        if (!ReadActor(kv.second.actor, kv.first, a) || a.state != 0 || a.entity) {
            ++gone;
            continue;
        }
        if (ActorPlaceFar(kv.second.actor, kv.second.xf, false)) ++back;
        else ++gone, ++g_gs.far_faults;
    }
    Log("[enemy] far placement undone (%s): %u copies back at their own places, %u forgotten (realized or gone)", why, back, gone);
    g_far_orig.clear();
}
void GuestReset() {
    CorpseShowAll("reset");  // round 45 (M11 G90)
    UnhideDead(true, "reset");
    UnhideHostHidden(true, "reset", 0);
    UnhideNotHolding(true, "reset", 0);
    SeatShowAll("reset", 0);  // round 28 T1
    g_nothold_n.clear();
    g_over20.clear();
    g_far_entry_ids.clear(), g_dead_due.clear();  // round 34 E
    ReleaseAll("reset");
    RestoreFar("reset");
    g_tracks.clear();
    g_prx.clear();
    g_clock.Reset();
    g_local.clear();
    g_far_checks.clear();
    g_refused_once.clear();
    g_her_corpse_logged.clear();
}

// P1b (below): whether this game takes a peer's SEN1 entry (the host: only the guest's owned ones with their epoch; the guest:
// never one she owns), and the host's generation a guest frame names (the guest: a newer one resets her table).
bool AcceptPeerEntry(const ewire::EnemyFrame& f, const ewire::Enemy& e, double now);
bool AcceptPeerFrame(const ewire::EnemyFrame& f);
bool AcceptPeerPose(std::uint32_t id);
bool IsOwnedHere(std::uint32_t id);                 // the guest owns it (her copy runs its AI)
void OwnGuestTick(const TickIn& in, double now);  // the guest's owned enemies
// The peer's SEN1 / SEP1 (P1a: the guest; P1b: both, the host for the enemies the guest owns).
void GuestDrain(double now) {
    std::uint8_t buf[1100];
    std::size_t n = 0;
    std::uint32_t fgen = 0;
    static ewire::EnemyFrame f;
    while (link::PopCombatFrame(link::CombatFrame::enemies, buf, sizeof(buf), n, fgen)) {
        if (fgen != link::Generation()) continue;
        if (!ewire::DecodeEnemies(buf, n, f)) {
            ++g_gs.rx_bad;
            continue;
        }
        if (!AcceptPeerFrame(f)) continue;
        ++g_gs.rx_sen;
        const double sent = g_clock.Unwrap(f.sender_ms);
        g_clock.Note(sent, now);
        for (unsigned i = 0; i < f.n; ++i) {
            const ewire::Enemy& e = f.e[i];
            if (!AcceptPeerEntry(f, e, now)) continue;
            erules::Sample s;
            s.t = sent;
            std::memcpy(s.pos, e.pos, sizeof(s.pos));
            s.yaw = e.yaw;
            std::memcpy(s.vel, e.vel, sizeof(s.vel));
            s.state = e.state;
            s.phase = e.phase, s.flags = e.flags;  // round 23 B
            erules::Track& tr = g_tracks[e.actor_id];
            const std::uint8_t was = tr.Newest() ? ewire::SenDefeat(tr.Newest()->state) : 0;
            tr.Push(s, now);
            if (g_role == 1 && (f.flags & ewire::kFromGuest)) {
                // round 47 (M13 D1): her kill of one she owns, kept until its return
                const bool had = g_her_dead.count(e.actor_id) != 0;
                const bool dead = erules::HerDeadSticky(had, (e.state & ewire::kRealized) != 0, ewire::SenDefeat(e.state));
                if (dead && !had) {
                    g_her_dead.insert(e.actor_id), ++g_her_dead_seen;
                    Log("[enemy] OWN id=%05X dead on her side (her kill #%u of one she owns): carried as %s at its return", e.actor_id, g_her_dead_seen,
                        erules::LethalAllowed(g_ecfg.enemy_hits_lethal, g_ecfg.enemy_hits_lethal_section, g_in_section) ? "dead (k 3)" : "a faint (enemy_hits_lethal=0)");
                } else if (!dead && had) {
                    g_her_dead.erase(e.actor_id);
                    Log("[enemy] OWN id=%05X standing again on her side (realized, not down): her kill is not carried", e.actor_id);
                }
            }
            // round 23: the replay flush (its down outcome reached this game by the partner's SEN1)
            if (g_ecfg.enemy_replay_flush && erules::FlushOnDefeat(was, ewire::SenDefeat(e.state))) shots::FlushEnemyReplays(e.actor_id, "the partner's SEN1", true);
            if (ewire::DefeatOfState(e.state) && !(f.flags & ewire::kFromGuest)) ecombat::NoteSenDefeat(e.actor_id, ewire::DefeatOfState(e.state));
            ++g_gs.rx_entries;
        }
    }
    static ewire::EnemyPose p;
    while (link::PopCombatFrame(link::CombatFrame::poses, buf, sizeof(buf), n, fgen)) {
        if (fgen != link::Generation()) continue;
        if (!ewire::DecodeEnemyPose(buf, n, p)) {
            ++g_gs.sep_bad;
            continue;
        }
        ++g_gs.rx_sep;
        if (!AcceptPeerPose(p.actor_id)) continue;
        PoseRx& r = g_prx[p.actor_id];
        if (p.foreign_layout) {
            ++g_gs.sep_foreign;
            if (!r.foreign_logged) r.foreign_logged = true, Log("[enemy] pose refused id=%05X: layout %08X (not the shared human layout)", p.actor_id, p.joints.layout_hash);
            continue;
        }
        const double t = g_clock.Unwrap(p.sender_ms);
        if (t <= r.tb) continue;
        r.a = r.b, r.ta = r.tb;
        r.b = p.joints, r.tb = t;
        r.rx = now;
        CorpseNoteFrame(p.actor_id, p.joints, now);  // round 45 (M11 G90): a dead one's frame kept as its lying pose
    }
}

Mirror* FindMirror(std::uint32_t id) {
    for (Mirror& m : g_mirrors)
        if (m.id == id) return &m;
    return nullptr;
}
// Round 45 (G87): her actor for a host id; with the table on, only a bound one (the same id and GUID in both worlds): a host id
// whose actor here is another enemy, or none, is never taken, driven or mirrored.
std::uintptr_t LocalActor(std::uint32_t id) {
    if (IdtOn() && g_idt.Verdict(id) != erules::IdBind::bind) return 0;
    for (const LocalEnemy& l : g_local)
        if (l.id == id) return l.actor;
    return 0;
}

void RefuseOnce(std::uint32_t id, const char* why) {
    ++g_gs.refused;
    int& r = g_refused_once[id];
    if (r || g_logged_refusals >= 40) return;
    r = 1;
    ++g_logged_refusals;
    Log("[enemy] mirror refused id=%05X: %s", id, why);
}
// Round 45 (G87): a host id the table does not bind; each id logged once (at most 60 lines), with the GUIDs.
void IdtRefuse(std::uint32_t id, erules::IdBind b) {
    const bool first = g_idt_refused_ids.insert(id).second;
    const bool collide = g_idt.Collides(id);
    if (collide) g_idt_collide_ids.insert(id);
    if (!first || g_idt_logged >= 60) return;
    ++g_idt_logged;
    std::uint8_t hg[16] = {};
    char hs[33] = "-";
    if (g_idt.HostGuid(id, hg)) GuidHex(hg, hs);
    std::uint32_t her = 0;
    g_idt.Verdict(id, &her);
    char extra[64] = "";
    if (b == erules::IdBind::moved) std::snprintf(extra, sizeof(extra), "; her id for it %05X", her);
    Log("[enemy] idtab: id=%05X not bound: %s (host GUID %s%s%s)", id, erules::IdBindText(b), hs, extra,
        collide ? "; her actor of this id is ANOTHER GUID: the id alone would have bound the wrong enemy" : "");
}

// A MULE seated in a vehicle: its entity's parent chain (+0x70, up to 4 levels) names a vehicle class (untested: refused).
bool InVehicle(std::uintptr_t entity) {
    std::uintptr_t p = entity;
    for (int d = 0; p && d < 4; ++d) {
        p = mem::Q(p + 0x70);
        if (p && shotw::ClassifyHit(mem::RttiName(mem::RttiOf(p))) == shotw::HitClass::vehicle) return true;
    }
    return false;
}
// Round 23 B: the parent chain first; if it does not reach a vehicle, the actor's ride fields (+0xE20 the vehicle actor id, +0x3C0 the
// seat), only with their byte checks. The fault-free reader; a read that fails on a live actor turns that test off for the run.
// Round 23 D: then the shared vehicles' truck rules (a vehicle of this game whose driver seat names this id; vehicle_mule_hold).
erules::VehTest VehicleOf(std::uint32_t id, std::uintptr_t actor, std::uintptr_t entity, std::uint32_t* e20, std::int32_t* seat) {
    std::uint32_t v = erules::kVehicleIdNone;
    std::int32_t s = -1;
    const bool chain = entity && InVehicle(entity);
    bool ride = false;
    if (!chain && actor && g_ride_ok && g_ecfg.enemy_mirror_vehicle) {
        if (mem::Rd(actor + kActVehId, v) && mem::Rd(actor + kActSeat, s)) {
            ride = true;
        } else {
            g_ride_ok = false;
            Log("[enemy] vehicle test: the read of actor %p +0xE20 / +0x3C0 FAILED: the ride-field test is off for the run (the parent chain stays)",
                reinterpret_cast<void*>(actor));
        }
    }
    if (e20) *e20 = v;
    if (seat) *seat = s;
    const bool driver = !chain && !(ride && erules::SeatedByRide(v, s)) && id && vshare::TruckDriverOf(id);
    return erules::VehicleTest(chain, ride, v, s, driver);
}
unsigned g_veh_lines = 0;
void NoteVehicle(std::uint32_t id, const char* who, erules::VehTest was, erules::VehTest now_t, std::uint32_t e20, std::int32_t seat) {
    if (g_veh_lines >= 24) return;
    ++g_veh_lines;
    if (now_t != erules::VehTest::none)
        Log("[enemy] vehicle id=%05X: %s copy is in a vehicle (test: %s; +0xE20 0x%X seat %d)", id, who, erules::VehTestText(now_t), e20, seat);
    else
        Log("[enemy] vehicle id=%05X: %s copy is out of its vehicle (was: %s)", id, who, erules::VehTestText(was));
}

void TryEnter(std::uint32_t id, const erules::Track& tr, double now, const double (&sam)[3], bool cutscene) {
    const erules::Sample* z = tr.Newest();
    if (!z || g_mirrors.size() >= kMaxMirrors) return;
    if (Dist3(z->pos, sam) > g_ecfg.enemy_mirror_radius) return;
    if (g_sec_local.count(id)) return RefuseOnce(id, "section local AI (the boss watch's F2, until the next section edge)");
    // round 45 (G87): with the table, only a host id whose actor here has the same GUID
    if (IdtOn()) {
        const erules::IdBind b = g_idt.Verdict(id);
        if (b != erules::IdBind::bind) return IdtRefuse(id, b);
    }
    const std::uintptr_t actor = LocalActor(id);
    if (!actor) return;
    ActorNow a;
    if (!ReadActor(actor, id, a)) return;
    erules::EligibleIn e;
    e.fresh = now - tr.rx_ms <= erules::FreshMs(erules::Class::near10);
    e.realized = a.realized;
    // round 47 (M13 D1): her own corpse (the entity bit or the MULE state 3 / 5) only as the host's corpse (erules::HerCorpseRefused)
    const std::uint32_t her_st = U32(actor + 0xEA0);
    const bool her_dead_here = a.dead || (a.realized && (her_st == 3 || her_st == 5));
    e.dead = erules::HerCorpseRefused(her_dead_here, HostDeadHere(id));
    if (e.dead && !a.dead) {
        if (g_her_corpse_logged.insert(id).second && g_logged_refusals < 40)
            ++g_logged_refusals,
                Log("[enemy] mirror refused id=%05X: her own corpse here (MULE state %u) and the host's copy is not dead: never a mirror of a live one", id, her_st);
    } else if (her_dead_here && !e.dead && g_her_corpse_logged.insert(id | 0x80000000u).second) {
        Log("[enemy] mirror entry id=%05X: her own corpse here (MULE state %u, entity dead %d) and the host's is dead too: mirrored as his corpse", id, her_st,
            a.dead ? 1 : 0);
    }
    e.hidden_or_asleep = a.hidden_or_asleep;
    e.sequence_only = a.seq_only;
    e.held_here = a.held;
    e.held_on_host = (z->state & ewire::kSeqHeld) != 0;
    e.cutscene = cutscene;
    // round 23 B (enemy_mirror_vehicle): both tests here, and the owner's SEN1 bit (off: the parent chain only, as before)
    e.in_vehicle = a.realized && (g_ecfg.enemy_mirror_vehicle ? VehicleOf(id, actor, a.entity, nullptr, nullptr) != erules::VehTest::none : InVehicle(a.entity));
    e.host_in_vehicle = g_ecfg.enemy_mirror_vehicle && (z->flags & ewire::kInVehicle) != 0;
    // round 28 T1 (vehicle_mule_v3): a host copy seated in a truck she follows is taken hidden (never placed, never left free to
    // board her copy)
    std::uint32_t v3_truck = 0;
    if (e.host_in_vehicle && !e.in_vehicle && truckv3::V3Live()) e.v3_seat = truckv3::V3SeatNear(z->pos, trucks::kV3SeatNearM, &v3_truck);
    e.owner_down = DownOn();  // round 23 C: no new mirror while the host's Sam is down (counted, not logged per id)
    // M0 (enemy_host_guard): the host's copy unloaded or hidden there, or its place far from ours: never a statue
    double pos0[3] = {};
    float yaw0 = 0;
    const bool have_pos0 = tr.At(g_clock.Render(now), pos0, &yaw0);
    if (g_ecfg.enemy_host_guard) {
        e.host_realized = (z->state & ewire::kRealized) != 0;
        e.host_hidden = (z->state & ewire::kHidden) != 0;
        e.entry_err_m = have_pos0 && a.have_xf ? Dist3(pos0, a.pos) : -1;
        e.entry_err_max_m = g_ecfg.enemy_entry_err_max;
        e.host_dist_m = g_have_hostp ? Dist3(z->pos, g_hostp) : -1;
        e.host_far_m = g_ecfg.enemy_host_far;
    }
    // Round 45 (M11 G90): a corpse the host keeps lying (his record) is mirrored again: his SEN1 'asleep' (kHidden) and this game's
    // own earlier hide and sleep at its release (HideDead) do not refuse it; her own dead copy only once his is dead too (round 47)
    bool corpse_entry = false;
    std::uint32_t corpse_ours = 0;
    if (CorpsesOn() && HostDeadHere(id)) {
        const GuestCorpse* cr = CorpseRec(id, now);
        const auto dh = g_dead_hidden.find(id);
        corpse_ours = dh != g_dead_hidden.end() && dh->second.actor == actor ? dh->second.set_bits & 3u : 0u;
        erules::CorpseEntryIn ce;
        ce.on = true, ce.dead = true, ce.have_rec = cr != nullptr;
        ce.state = cr ? static_cast<erules::CorpseState>(cr->state) : erules::CorpseState::none;
        ce.a88 = a.a88 & 3u, ce.ours = corpse_ours, ce.her_dead = e.dead;  // (round 47: false here, his copy is dead)
        corpse_entry = erules::CorpseEntry(ce);
        if (corpse_entry) e.hidden_or_asleep = false, e.host_hidden = false;
    }
    const erules::Refusal r = erules::Eligible(e);
    if (r == erules::Refusal::owner_down) return void(++g_ds.refused);
    if (r != erules::Refusal::ok) {
        if (r == erules::Refusal::host_unrealized || r == erules::Refusal::host_hidden || r == erules::Refusal::entry_far || r == erules::Refusal::host_far) {
            ++g_gs.host_refused;
            if (r == erules::Refusal::entry_far) {  // logged once, with the distance (not again by RefuseOnce)
                ++g_gs.refused;
                int& once = g_refused_once[id];
                if (!once && g_logged_refusals < 40) {
                    once = 1, ++g_logged_refusals;
                    Log("[enemy] mirror refused id=%05X: the host's place is %.1f m from ours (enemy_entry_err_max %.0f)", id, e.entry_err_m, e.entry_err_max_m);
                }
                return;
            }
        }
        if (r != erules::Refusal::not_realized && r != erules::Refusal::stale && r != erules::Refusal::dead) RefuseOnce(id, erules::RefusalText(r));
        return;
    }
    if (!g_sam_filter) return RefuseOnce(id, "the Sam damage filter is not in (a frozen copy could hurt her)");
    // the guards and the enemy rounds (review rv-safety 6): a frozen copy takes no bullet here (the drop at the bullet), its own fire
    // is dropped (the Enqueue), and with enemy_shots the host's rounds can be replayed from it (else every frozen MULE near her
    // would be harmless to her)
    if (!shots::MirrorGuardReady()) return RefuseOnce(id, "the shots' hooks are not in (the Enqueue or the drop at the bullet): a frozen copy could be shot here");
    if (g_ecfg.enemy_shots && !shots::EnemyReplayReady()) return RefuseOnce(id, "the enemy rounds cannot be replayed here (enemy_shots=1)");
    // round 45 (M11 G90): a corpse this game put to sleep at its release is woken first (still hidden: shown once posed lying); put
    // back to sleep when the freeze does not take
    const bool corpse_woke = corpse_entry && (corpse_ours & 2u) && (a.a88 & 2u) && ActorBool(actor, kVtSleep, 0);
    // freeze, then read it back
    const std::uint32_t ea4_pre = U32(actor + kMuleSeq);
    NoteWeaponPre(id, actor);
    if (!Post(id, kOccupiedVt, 1)) {
        if (corpse_woke) ActorBool(actor, kVtSleep, 1);
        return RefuseOnce(id, "the post faulted");
    }
    const std::uint32_t ea4 = U32(actor + kMuleSeq);
    if (!((ea4 >> 14) & 1u)) {
        if (corpse_woke) ActorBool(actor, kVtSleep, 1);
        return RefuseOnce(id, "freeze did not take");
    }
    Mirror m;
    m.id = id, m.actor = actor, m.entity = a.entity, m.sm = mem::Q(a.entity + 0xB8);
    m.frozen = true, m.t_frozen = now, m.ea4_entry = ea4;
    m.bit13_pre = ((ea4_pre >> 13) & 1u) != 0;
    double pos[3];
    float yaw = 0;
    double err = -1;
    if (tr.At(g_clock.Render(now), pos, &yaw)) {
        err = Dist3(pos, a.pos);
        const WorldTransform xf = XfFromYaw(a.xf, pos, yaw);
        if (!e.v3_seat && ActorXf(actor, kActorTeleport, xf)) m.last_tp = now, ++g_gs.teleports;  // (round 28 T1: seated: not placed)
    }
    m.v3_truck = v3_truck;
    m.seated_v = e.v3_seat;
    g_mirrors.push_back(m);
    PublishMirrors();
    ++g_gs.on;
    // round 34 E: a wave soldier whose id differs between the worlds (placed at the host's: today's rule, kept)
    if (erules::SectionFarEntry(g_in_section, err) && g_far_entry_ids.insert(id).second) {
        ++g_far_entries;
        Log("[enemy] mirror entry far in section %s: id %05X err %.1f m (a wave soldier that differs between worlds: placed at the host's)",
            scene::SectionLabel(g_area), id, err);
    }
    if (e.v3_seat) ++g_seat_entries;
    if (IdtOn()) ++g_idt_binds;
    // round 45 (M11 G90): a corpse enters hidden (the GuestTick shows it once its lying frame is pushed: never a standing corpse);
    // the +0x88 bit 0 this game set at its release becomes the corpse hide's (cleared at its show), its g_dead_hidden entry dropped
    if (corpse_entry) {
        const Mirror& cm = g_mirrors.back();
        if (corpse_ours & 1u) {
            g_corpse_hid[id] = CorpseHid{actor, true};
            ++g_gc_hides;
        } else {
            CorpseHide(cm, "a corpse's entry (shown once posed lying)");
        }
        g_dead_hidden.erase(id);
        ++g_gc_entries;
        // (its act is logged again for this entry, tagged with the entry number)
        g_corpse_did.erase(id);
        g_corpse_entry_no[id] = g_gc_entries;
        if (LogNth(++g_gc_logged))
            Log("[enemy] corpse id=%05X frozen again lying: the host's corpse still lies there (her copy's a88 0x%X, this game's bits 0x%X%s) (corpse entry #%u)", id, a.a88,
                corpse_ours, corpse_woke ? ", woken" : "", g_gc_entries);
    }
    Log("[enemy] mirror on id=%05X (dist %.1f m, err at entry %.2f m, ea4 0x%X)%s%s", id, Dist3(z->pos, sam), err, ea4,
        e.v3_seat ? " (seated in a V3 truck on the host: not placed, hidden here)" : "", IdtOn() ? " (idtab: the same GUID in both worlds)" : "");
    if (e.v3_seat) SeatHideMirror(g_mirrors.back(), now);
}

// ---------------------------------------------------------------- round 23: the tie-up relay's pose hold (docs/enemy-sync.md 14)
struct HoldRec {
    bool on = false;
    double t0 = 0, until = 0, end = -1e18;
    int slot = -1;              // the slot switched to capture while held (-1 none)
    std::uintptr_t sm = 0;
    bool have_native = false;   // the copy's own pose captured while held (the blend's start)
    wire::JointFrame native;
};
std::map<std::uint32_t, HoldRec> g_hold;
// The copy's slot back to apply (its mode was capture while held): only while the mirror still has that slot for that model
// (a slot freed meanwhile, or given to another mirror, is never touched).
void HoldSlotBack(HoldRec& h, const Mirror& m) {
    if (h.slot >= 0) {
        if (m.slot == h.slot && m.sm == h.sm && h.sm && g_palloc.At(h.slot) == erules::PoseAlloc::kApply)
            realbody::SetEnemySlot(static_cast<unsigned>(h.slot), h.sm, realbody::EnemySlotMode::apply);
        h.slot = -1;
    }
}
// True: the copy is held now (no transform write, no pose push this tick).
bool HoldTick(Mirror& m, double now) {
    const auto it = g_hold.find(m.id);
    if (it == g_hold.end()) return false;
    HoldRec& h = it->second;
    if (h.on && now >= h.until) {
        h.on = false, h.end = now;
        HoldSlotBack(h, m);
        Log("[enemy] restrain hold id=%05X ended: timeout (%.1f s, no owner outcome): the copy re-posed with the owner's frames", m.id, (now - h.t0) / 1000.0);
    }
    if (!h.on) {
        HoldSlotBack(h, m);
        if (now - h.end >= erules::kRestrainBlendMs) g_hold.erase(it);
        return false;
    }
    // the copy's own animation plays: its slot captures it (the blend's start) instead of applying the owner's frames
    if (m.slot >= 0 && h.slot < 0 && g_palloc.At(m.slot) == erules::PoseAlloc::kApply &&
        realbody::SetEnemySlot(static_cast<unsigned>(m.slot), m.sm, realbody::EnemySlotMode::capture))
        h.slot = m.slot, h.sm = m.sm;
    double ms = 0;
    if (h.slot >= 0 && realbody::CaptureEnemyFrame(static_cast<unsigned>(h.slot), &h.native, &ms)) h.have_native = true;
    return true;
}
// The blend back: the owner's frame f mixed from the held native pose (250 ms), else f itself.
const wire::JointFrame& HoldBlend(std::uint32_t id, const wire::JointFrame& f) {
    const auto it = g_hold.find(id);
    if (it == g_hold.end() || it->second.on || !it->second.have_native) return f;
    static wire::JointFrame out;
    wire::BlendJoints(it->second.native, f, erules::BlendBack(g_tnow - it->second.end), out);
    return out;
}

// A pose slot for the mirror: held, or taken now (apply first; P1b: a capture of an enemy this game owns gives its slot up).
bool TakeSlot(Mirror& m) {
    if (m.slot >= 0) return true;
    bool stolen = false;
    const int k = m.sm ? g_palloc.Take(erules::PoseAlloc::kApply, static_cast<unsigned>(g_ecfg.enemy_pose_count), &stolen) : -1;
    if (k >= 0 && stolen)
        for (unsigned c = 0; c < erules::kPoseSlots; ++c)
            if (g_pslot_real[c] == k) g_pslot_real[c] = -1, g_pslot_sm[c] = 0;  // the slot is the apply's now (its mode set below)
    if (k >= 0 && realbody::SetEnemySlot(static_cast<unsigned>(k), m.sm, realbody::EnemySlotMode::apply)) m.slot = k;
    else if (k >= 0) g_palloc.Free(k);
    return m.slot >= 0;
}
// Round 45 (M11 G90): a corpse's kept lying frame pushed (its slot held while it lies). False: no frame or no slot.
bool CorpsePush(Mirror& m) {
    const wire::JointFrame* cf = CorpseFrameOf(m.id);
    if (!cf || (m.slot < 0 && !TakeSlot(m))) return false;
    m.posed_once = true;
    realbody::PushEnemyFrame(static_cast<unsigned>(m.slot), *cf);
    return true;
}
void GivePose(Mirror& m, const erules::Track& tr, double render, bool posed_on_host) {
    auto it = g_prx.find(m.id);
    const bool have = it != g_prx.end() && it->second.tb > -1e17 && posed_on_host;
    if (!have && CorpsePush(m)) return;  // round 45 (M11 G90): the host no longer poses his corpse: its lying frame, held
    if (!have) {
        if (m.slot >= 0 && g_tnow - (it != g_prx.end() ? it->second.rx : -1e18) > 1500) FreeSlot(m);
        ++g_gs.no_pose;
        return;
    }
    (void)tr;
    if (m.slot < 0 && !TakeSlot(m)) {
        ++g_gs.no_pose;
        return;
    }
    const PoseRx& r = it->second;
    static wire::JointFrame out;
    m.posed_once = true;  // round 23 C (DownIn.posed)
    if (r.ta > -1e17 && render > r.ta && render < r.tb) {
        wire::BlendJoints(r.a, r.b, static_cast<float>((render - r.ta) / (r.tb - r.ta)), out);
        realbody::PushEnemyFrame(static_cast<unsigned>(m.slot), HoldBlend(m.id, out));
    } else {
        realbody::PushEnemyFrame(static_cast<unsigned>(m.slot), HoldBlend(m.id, render <= r.ta && r.ta > -1e17 ? r.a : r.b));
    }
}

// Round 23 B (docs/enemy-sync.md 14.8): one mirror's full diagnostics line (log only): `head` "worst", "first over 20 m" or "not
// holding". The owner's side from its newest SEN1 sample (state, phase, entry flags, in vehicle, a sequence hold there, the frame's
// age), ours read now (realized, bit 14, the in-vehicle test, the entity's parent, the pose).
void MirrorDiag(const char* head, const Mirror& m, double err, double now) {
    const char* owner = g_role == 1 ? "guest" : "host";
    const auto t = g_tracks.find(m.id);
    const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
    const std::uint8_t st = z ? z->state : 0, ph = z ? z->phase : erules::kPhaseUnknown, fl = z ? z->flags : 0;
    ActorNow a;
    const bool same = ReadActor(m.actor, m.id, a);
    const std::uintptr_t parent = same && a.entity ? mem::Q(a.entity + 0x70) : 0;
    const char* pn = parent ? mem::RttiName(mem::RttiOf(parent)) : nullptr;
    char anim[96];
    const auto pr = g_prx.find(m.id);
    const double pose_age = pr != g_prx.end() && pr->second.rx > -1e17 ? now - pr->second.rx : -1;
    if (g_hold.count(m.id) && g_hold[m.id].on) std::snprintf(anim, sizeof(anim), "its own (a restrain hold)");
    else if (m.slot >= 0) std::snprintf(anim, sizeof(anim), "the %s's pose in slot %d (newest %.0f ms ago)", owner, m.slot, pose_age);
    else std::snprintf(anim, sizeof(anim), "its own idle (no pose slot; the %s poses it: %d)", owner, (st & ewire::kPosed) ? 1 : 0);
    Log("[enemy] mirror %s id=%05X err %.1f m (teleports %u in 5 s, held %.1f s): %s state 0x%02X (realized %d hidden %d dead %d defeat %u), phase %u (%s), bits "
        "0x%02X, %s in vehicle %d, %s seq %d (frame age %.0f ms); here realized %d, held %d, in vehicle %d (%s), parent %s, anim %s; ea4 0x%X a88 0x%X",
        head, m.id, err, m.tp5, (now - m.t_frozen) / 1000.0, owner, st, (st & ewire::kRealized) ? 1 : 0, (st & ewire::kHidden) ? 1 : 0, (st & ewire::kDead) ? 1 : 0,
        ewire::DefeatOfState(st), ph, erules::PhaseText(ph), fl, owner, (fl & ewire::kInVehicle) ? 1 : 0, owner, (st & ewire::kSeqHeld) ? 1 : 0,
        z ? now - t->second.rx_ms : -1.0, same && a.realized ? 1 : 0, same && a.held ? 1 : 0, m.veh != erules::VehTest::none ? 1 : 0, erules::VehTestText(m.veh),
        parent ? (pn ? pn : "?") : "none", anim, same ? a.ea4 : 0, same ? a.a88 : 0);
}
// ---------------------------------------------------------------- issue #30: her punches on a mirror (melee diagnostic, separation)
// (docs/enemy-sync.md "Issue #30: her punches on a mirror".) The diagnostic (enemy_sync 14, hidden runs, either game) reads, for
// the enemies near our Sam (the guest: her frozen mirrors; the host: his own, the reference), the actor's place, the drawn pelvis
// (joint 1) and any physics character mover (a CapsuleComponent's, or one hanging off the entity or its components: the getter
// vt+0x1C0's own reads, byte-checked below; mem::Read only), and our Sam's own attack queries (ephit's lane) against them. Its
// finding (runs 20261209-164802 / -165359): a MULE has no physics capsule at all (none of its 50 components holds a
// PhysicsCharacterMover), so the static-RE lead (the set band never moves a capsule: 0x142361EA0 writes +0xC8 and a dirty flag
// only) has nothing to act on; her Sam stood 0.27-0.4 m from a mirror's pelvis during her punches (inside its body), because her
// body's push 0x15E on a mirror is dropped (the host decides) and the mirror never yields. The separation (enemy_mirror_separate)
// keeps a mirror's driven place out of her Sam's body (erules::Separate) as a vanilla MULE's push would.
constexpr std::uintptr_t kCapVt = 0x143D1BD08;          // CapsuleComponent
constexpr std::uintptr_t kMoverRigidVt = 0x143BDBD00;   // PhysicsCharacterMoverRigidBody (type 0)
constexpr std::uintptr_t kMoverProxyVt = 0x143BDC020;   // PhysicsCharacterMoverProxy (type 1)
constexpr std::uintptr_t kMoverRigidPos = 0x141C1EB50;  // the rigid mover's vt+0x1C0: its origin (world)
constexpr std::uintptr_t kMoverProxyPos = 0x141C1EAD0;  // the proxy mover's vt+0x1C0 (a lock, then 0x141C1EDA0)
constexpr std::uintptr_t kMoverProxyRead = 0x141C1EDA0;
constexpr std::uintptr_t kPhysGlobal = 0x14578C140;     // [it]+0x20 -> +0x28 the body array (0xB0 each); [it]+0x190 the world offset
constexpr std::uintptr_t kEntCapsuleRef = 0x5A0;        // Humanoid: a weak reference to its capsule (+0x20)
// clang-format off
constexpr Site kMdSites[] = {
    {kMoverRigidPos + 0x5F,  "49 8B 87 00 01 00 00 8B 58 18", "the rigid mover's body id ([+0x100]+0x18)"},
    {kMoverRigidPos + 0xB9,  "48 8B 15 30 D5 B6 03 48 69 CE B0 00 00 00 48 8B 42 20 48 03 48 28 3B 59 70 75 4D C5 F8 10 92 90 01 00 00 C5 E0 57 DB "
                             "C4 E3 61 21 59 30 00 C4 E3 61 21 59 34 10 C4 E3 61 21 59 38 20", "the rigid mover's body place (array, id +0x70, +0x30, world +0x190)"},
    {kMoverRigidPos + 0x113, "C5 E2 5A C3 C5 7B 58 92 A0 01 00 00", "the world offset's z (+0x1A0)"},
    {kMoverRigidPos + 0x141, "C4 C1 78 10 AF D0 00 00 00 C4 C1 78 10 B7 E0 00 00 00 C4 C1 7A 10 87 C4 00 00 00 C5 FA 59 0D DC 92 F6 01",
                             "the mover's rotation +0xD0, offset +0xE0, height +0xC4 x 0.5"},
    {kMoverProxyRead,        "48 83 EC 78 C5 F8 10 A9 D0 00 00 00 48 8B 41 68 4C 8B C2 48 8B 91 00 01 00 00 C5 FA 10 81 C4 00 00 00 C5 FA 59 0D C6 91 F6 01 "
                             "C5 F2 58 15 82 D3 F7 01 C5 F8 29 74 24 60 C5 F8 10 B1 E0 00 00 00 C5 F8 29 7C 24 50 C5 78 29 44 24 40 C5 78 10 80 90 01 00 00",
                             "the proxy mover's place (+0x68 world, +0x100, height x 0.5 + 0.05)"},
    {kMoverProxyRead + 0x60, "C5 7B 10 90 A0 01 00 00 C4 41 30 57 C9 C4 63 31 21 8A 80 00 00 00 00 C4 63 31 21 8A 84 00 00 00 10 C4 63 31 21 8A 88 00 00 00 20",
                             "the proxy's +0x80 place"},
};
// clang-format on
bool g_md_ok = false;  // the physics mover reads checked (the diagnostic's capsule columns)
bool g_sep_key = false;
int g_sep_run = -1;    // enemy_sync 15 (hidden runs): this run's variant (0 off, 1 on), -1 the key
struct SepStats {
    unsigned ticks = 0, pushes = 0, skipped = 0;  // skipped: down, asleep, tied, dead or sequence-held (review fix)
    double max_m = 0;
} g_sep;
bool SepOn() noexcept { return g_sep_run >= 0 ? g_sep_run == 1 : g_sep_key; }

bool MdChecks() noexcept {
    unsigned n = 0, ok = 0;
    const char* bad = nullptr;
    for (const Site& s : kMdSites) {
        ++n;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else if (!bad) bad = s.name;
    }
    const struct {
        bool ok;
        const char* name;
    } kSlots[] = {
        {mem::Q(A(kMoverRigidVt) + 0x1C0) == A(kMoverRigidPos), "the rigid mover's vtable +0x1C0"},
        {mem::Q(A(kMoverProxyVt) + 0x1C0) == A(kMoverProxyPos), "the proxy mover's vtable +0x1C0"},
        {mem::InText(mem::Q(A(kCapVt))), "the CapsuleComponent vtable"},
    };
    for (const auto& s : kSlots) {
        ++n;
        if (s.ok) ++ok;
        else if (!bad) bad = s.name;
    }
    g_md_ok = ok == n;
    Log("[enemy] mirror capsule checks (issue #30): %u/%u ok%s%s", ok, n, bad ? "; first miss: " : "", bad ? bad : "");
    return g_md_ok;
}

// The entity's CapsuleComponent (the Humanoid's +0x5A0 reference, else its component list), checked (the exact vtable, its entity
// back-pointer) and with a mover; 0 otherwise. `why` (optional): 0 found, 1 none, 2 another vtable, 3 another entity's, 4 no mover.
std::uintptr_t MirrorCapsule(std::uintptr_t entity, int* why = nullptr) noexcept {
    int w = 1;
    std::uintptr_t found = 0;
    const std::uintptr_t ref = entity ? mem::Q(entity + kEntCapsuleRef) : 0;
    std::uintptr_t cands[2] = {ref ? ref - 0x20 : 0, 0};
    if (entity && (!cands[0] || mem::Q(cands[0]) != A(kCapVt)))
        cands[1] = partner::FindComponentByName(reinterpret_cast<game::Entity*>(entity), "CapsuleComponent");
    for (const std::uintptr_t cap : cands) {
        if (!cap) continue;
        const int cw = mem::Q(cap) != A(kCapVt) ? 2 : mem::Q(cap + 0x48) != entity ? 3 : !mem::Q(cap + 0x60) ? 4 : 0;
        if (w == 1 || cw < w) w = cw;
        if (!cw) {
            found = cap;
            break;
        }
    }
    if (why) *why = w;
    return found;
}
const char* CapWhyText(int w) noexcept {
    return w == 0 ? "found" : w == 1 ? "none" : w == 2 ? "another vtable" : w == 3 ? "another entity's" : w == 4 ? "no mover" : "?";
}

struct CapRead {
    int type = -1;  // 0 rigid body, 1 proxy
    bool via_mover = false;  // found through the entity mover (no CapsuleComponent)
    std::int32_t disable = 0;
    std::uint8_t in_world = 0;
    float height = 0;
    double origin[3] = {};  // what the mover's getter returns: its feet (the entity's place when in step)
};
// The capsule's mover where the physics world has it (the getter's reads: the body's float place plus the world offset, less the
// rotated offset and half the height). mem::Read only (DS's VEH reports even caught faults).
// A MULE has no CapsuleComponent (run 20261209-164802: none in its component list, +0x5A0 is no reference): its physics character
// mover hangs off its entity mover (entity +0xB0). The first PhysicsCharacterMover (rigid body or proxy vtable) among the entity
// mover's first 0x560 bytes; `off` its offset. mem reads only.
std::uintptr_t PhysMoverIn(std::uintptr_t obj, std::size_t bytes, std::uint32_t* off) noexcept {
    static std::uintptr_t q[0xA60 / 8];
    if (!obj || bytes > sizeof(q) || !mem::Read(obj, q, bytes)) return 0;
    const std::uintptr_t rv = A(kMoverRigidVt), pv = A(kMoverProxyVt);
    for (std::size_t i = 1; i < bytes / 8; ++i) {
        if (q[i] < 0x10000 || (q[i] & 7)) continue;
        const std::uintptr_t vt = mem::Q(q[i]);
        if (vt == rv || vt == pv) {
            if (off) *off = static_cast<std::uint32_t>(i * 8);
            return q[i];
        }
    }
    return 0;
}
std::uintptr_t PhysMoverOf(std::uintptr_t entity, std::uint32_t* off = nullptr) noexcept {
    const std::uintptr_t em = entity ? mem::Q(entity + 0xB0) : 0;
    return em ? PhysMoverIn(em, 0xA60, off) : 0;
}
// (the diagnostic, once per id) every component of the entity and the entity itself searched for a PhysicsCharacterMover
void PhysMoverSearch(std::uintptr_t entity, char* buf, std::size_t n) noexcept {
    int at = std::snprintf(buf, n, "physics movers:");
    std::uint32_t off = 0;
    if (const std::uintptr_t pm = PhysMoverIn(entity, 0x700, &off)) at += std::snprintf(buf + at, n - at, " entity+0x%X=%p", off, reinterpret_cast<void*>(pm));
    std::int32_t cnt = 0;
    const std::uintptr_t data = mem::Rd(entity + 0x90, cnt) && cnt > 0 && cnt <= 512 ? mem::Q(entity + 0x98) : 0;
    for (std::int32_t i = 0; data && i < cnt && at > 0 && static_cast<std::size_t>(at) + 96 < n; ++i) {
        const std::uintptr_t c = mem::Q(data + 8ull * static_cast<std::uintptr_t>(i));
        if (!c) continue;
        if (const std::uintptr_t pm = PhysMoverIn(c, 0x400, &off)) {
            const char* t = mem::RttiName(mem::RttiOf(c));
            const char* pt = mem::RttiName(mem::RttiOf(pm));
            at += std::snprintf(buf + at, n - at, " %s+0x%X=%p(%s)", t ? t : "?", off, reinterpret_cast<void*>(pm), pt ? pt : "?");
        }
    }
    std::snprintf(buf + at, n - at, "; %d components", cnt);
}
bool ReadCapsule(std::uintptr_t entity, CapRead& r) noexcept {
    if (!g_md_ok) return false;
    const std::uintptr_t cap = MirrorCapsule(entity);
    std::uintptr_t mover = 0;
    if (cap) {
        mem::Rd(cap + 0x58, r.disable), mem::Rd(cap + 0x5C, r.in_world);
        mover = mem::Q(cap + 0x60);
    } else {
        mover = PhysMoverOf(entity);
        r.in_world = 1, r.disable = 0;
        r.via_mover = true;
    }
    const std::uintptr_t mvt = mover ? mem::Q(mover) : 0;
    float q[4] = {}, e[3] = {}, p[3] = {};
    double base[3] = {};
    if (!mvt || !mem::Read(mover + 0xD0, q, sizeof(q)) || !mem::Read(mover + 0xE0, e, sizeof(e)) || !mem::Rd(mover + 0xC4, r.height)) return false;
    double half = r.height * 0.5;
    if (mvt == A(kMoverRigidVt)) {
        r.type = 0;
        const std::uintptr_t rb = mem::Q(mover + 0x100);
        std::uint32_t id = 0, chk = 0;
        if (!rb || !mem::Rd(rb + 0x18, id) || (id & 0xFFFFFFu) == 0xFFFFFFu) return false;
        const std::uintptr_t g = mem::Q(A(kPhysGlobal));
        const std::uintptr_t arr = g ? mem::Q(mem::Q(g + 0x20) + 0x28) : 0;
        if (!arr) return false;
        const std::uintptr_t body = arr + 0xB0ull * (id & 0xFFFFFFu);
        if (!mem::Rd(body + 0x70, chk) || chk != id || !mem::Read(body + 0x30, p, sizeof(p)) || !mem::Read(g + 0x190, base, sizeof(base))) return false;
    } else if (mvt == A(kMoverProxyVt)) {
        r.type = 1;
        half += 0.05;
        const std::uintptr_t px = mem::Q(mover + 0x100), w = mem::Q(mover + 0x68);
        if (!px || !w || !mem::Read(px + 0x80, p, sizeof(p)) || !mem::Read(w + 0x190, base, sizeof(base))) return false;
    } else {
        return false;
    }
    // rot(q, e) = e + 2 (w (q x e) + q x (q x e)), as the getter computes it
    const double qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    const double cx = qy * e[2] - qz * e[1], cy = qz * e[0] - qx * e[2], cz = qx * e[1] - qy * e[0];
    const double dx = qy * cz - qz * cy, dy = qz * cx - qx * cz, dz = qx * cy - qy * cx;
    const double off[3] = {e[0] + 2 * (qw * cx + dx), e[1] + 2 * (qw * cy + dy), e[2] + 2 * (qw * cz + dz) + half};
    for (int k = 0; k < 3; ++k) {
        r.origin[k] = base[k] + p[k] - off[k];
        if (!std::isfinite(r.origin[k]) || std::fabs(r.origin[k]) > 1e7) return false;
    }
    return true;
}

// The diagnostic (enemy_sync 14 [s]): the guest's frozen mirrors within 30 m (the capsule against the actor's place, split moving /
// still; the drawn pelvis against it), the nearest within 4 m once a second, and each of her attack queries against the nearest
// mirror within 5 m (its centre to the pelvis, the capsule's axis and the actor's place, horizontal; her Sam to the pelvis).
struct MeleeDiag {
    bool on = false, lane = false;
    double until = 0, next_near = 0, t0 = 0;
    std::vector<double> cap_move, cap_still, pel, q_pel, q_cap, q_act, sam_pel, sam_cap;
    struct Last {
        double t = 0;
        double p[3] = {};
        double speed = 0;
    };
    std::map<std::uint32_t, Last> last;
    unsigned near_lines = 0, q_lines = 0, queries = 0, q_far = 0, no_cap = 0, rigid = 0, proxy = 0, out_world = 0, samples = 0;
    std::set<std::uint32_t> why_logged;
    unsigned inside = 0;  // queries with our Sam under 0.5 m from the enemy's pelvis (horizontal): inside its body
    unsigned sep0 = 0;
} g_md;

double HDist(const double (&a)[3], const double (&b)[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }

void MeleeDiagSummary(const char* why) {
    std::uint32_t tested = 0, lost = 0;
    ephit::MdCounts(&tested, &lost);
    auto mx = [](const std::vector<double>& v) { return v.empty() ? 0.0 : *std::max_element(v.begin(), v.end()); };
    Log("[enemy] melee diag summary (%s; separation %s): %u samples (rigid %u proxy %u, out of the world %u, no capsule %u); capsule vs actor "
        "(horizontal) moving p50 %.2f p95 %.2f max %.2f m (n %zu), still p50 %.2f p95 %.2f max %.2f m (n %zu); drawn pelvis vs actor p50 %.2f p95 %.2f m; "
        "her queries %u (%u with no mirror within 5 m; lane %u, lost %u): centre to pelvis p50 %.2f p95 %.2f m, to capsule p50 %.2f p95 %.2f m, to actor p50 %.2f "
        "p95 %.2f m; her Sam to the pelvis p05 %.2f p50 %.2f p95 %.2f m (inside 0.5 m: %u), to the capsule p50 %.2f p95 %.2f m; separation pushes %u (largest "
        "%.2f m); %s",
        why, g_role != 2 ? "not on the host" : SepOn() ? "ON" : "off", g_md.samples, g_md.rigid, g_md.proxy, g_md.out_world, g_md.no_cap, Pct(g_md.cap_move, 0.5), Pct(g_md.cap_move, 0.95),
        mx(g_md.cap_move), g_md.cap_move.size(), Pct(g_md.cap_still, 0.5), Pct(g_md.cap_still, 0.95), mx(g_md.cap_still), g_md.cap_still.size(),
        Pct(g_md.pel, 0.5), Pct(g_md.pel, 0.95), g_md.queries, g_md.q_far, tested, lost, Pct(g_md.q_pel, 0.5), Pct(g_md.q_pel, 0.95), Pct(g_md.q_cap, 0.5),
        Pct(g_md.q_cap, 0.95), Pct(g_md.q_act, 0.5), Pct(g_md.q_act, 0.95), Pct(g_md.sam_pel, 0.05), Pct(g_md.sam_pel, 0.5), Pct(g_md.sam_pel, 0.95), g_md.inside,
        Pct(g_md.sam_cap, 0.5), Pct(g_md.sam_cap, 0.95), g_sep.pushes - g_md.sep0, g_sep.max_m,
        g_role == 1 ? "the host's own enemies (the vanilla reference)" : "her frozen mirrors");
}

void MeleeDiagStop(const char* why) {
    if (!g_md.on) return;
    MeleeDiagSummary(why);
    g_md.on = false;
    ephit::SetMdSam(false, 0);
}

// One mirror's three places now: the actor's (entity +0xC8), its capsule's, its drawn pelvis (joint 1).
struct MdPlaces {
    double act[3] = {}, cap[3] = {}, pel[3] = {};
    bool have_cap = false, have_pel = false;
    CapRead cr;
};
bool MdRead(const Mirror& m, MdPlaces& o) {
    ActorNow a;
    if (!ReadActor(m.actor, m.id, a) || !a.realized || !a.have_xf) return false;
    std::memcpy(o.act, a.pos, sizeof(o.act));
    o.have_cap = ReadCapsule(a.entity, o.cr);
    if (o.have_cap) std::memcpy(o.cap, o.cr.origin, sizeof(o.cap));
    o.have_pel = realbody::JointWorld(reinterpret_cast<game::Entity*>(a.entity), 1, o.pel);
    return true;
}

void MeleeDiagTick(const TickIn& in, const double (&sam)[3], double now, const std::vector<Mirror>& list) {
    if (!g_md.on) return;
    if (now >= g_md.until) {
        MeleeDiagStop("its time");
        return;
    }
    if (g_md.lane) ephit::SetMdSam(in.local_ok, reinterpret_cast<std::uintptr_t>(in.local));
    // the mirrors within 30 m
    const Mirror* nearest = nullptr;
    MdPlaces np;
    double nd = 1e9;
    for (const Mirror& m : list) {
        if (!m.frozen) continue;
        MdPlaces o;
        if (!MdRead(m, o) || Dist3(o.act, sam) > 30.0) continue;
        ++g_md.samples;
        MeleeDiag::Last& l = g_md.last[m.id];
        if (now - l.t >= 250) {
            if (l.t > 0 && now - l.t < 1000) l.speed = HDist(o.act, l.p) / ((now - l.t) / 1000.0);
            l.t = now, std::memcpy(l.p, o.act, sizeof(l.p));
        }
        if (o.have_cap) {
            (o.cr.type == 0 ? g_md.rigid : g_md.proxy) += 1;
            if (o.cr.disable > 0 || !o.cr.in_world) ++g_md.out_world;
            (l.speed > 0.3 ? g_md.cap_move : g_md.cap_still).push_back(HDist(o.cap, o.act));
        } else {
            ++g_md.no_cap;
        }
        if (o.have_pel) g_md.pel.push_back(HDist(o.pel, o.act));
        const double d = HDist(o.act, sam);
        if (d < nd) nd = d, nearest = &m, np = o;
    }
    if (nearest && nd <= 4.0 && now >= g_md.next_near && g_md.near_lines < 60) {
        g_md.next_near = now + 500;
        ++g_md.near_lines;
        const MeleeDiag::Last& l = g_md.last[nearest->id];
        if (g_md.why_logged.insert(nearest->id).second) {
            int w = 1;
            const std::uintptr_t cap = MirrorCapsule(nearest->entity, &w);
            const std::uintptr_t ref = mem::Q(nearest->entity + kEntCapsuleRef);
            const std::uintptr_t byname = partner::FindComponentByName(reinterpret_cast<game::Entity*>(nearest->entity), "CapsuleComponent");
            std::int32_t dis = 0;
            std::uint8_t inw = 0;
            if (byname) mem::Rd(byname + 0x58, dis), mem::Rd(byname + 0x5C, inw);
            char comps[1200] = {};
            PhysMoverSearch(nearest->entity, comps, sizeof(comps));
            const std::uintptr_t em = mem::Q(nearest->entity + 0xB0);
            const char* emn = em ? mem::RttiName(mem::RttiOf(em)) : nullptr;
            std::uint32_t poff = 0;
            const std::uintptr_t pm = PhysMoverOf(nearest->entity, &poff);
            const char* pmn = pm ? mem::RttiName(mem::RttiOf(pm)) : nullptr;
            Log("[enemy] melee diag capsule id=%05X: %s (%p); +0x5A0 ref %p; by name %p (disable %d, in world %u, mover %p); entity mover %p %s, its physics "
                "mover %p %s at +0x%X; %s",
                nearest->id, CapWhyText(w), reinterpret_cast<void*>(cap), reinterpret_cast<void*>(ref), reinterpret_cast<void*>(byname), dis, inw,
                byname ? reinterpret_cast<void*>(mem::Q(byname + 0x60)) : nullptr, reinterpret_cast<void*>(em), emn ? emn : "?", reinterpret_cast<void*>(pm),
                pmn ? pmn : "-", poff, comps);
        }
        Log("[enemy] melee diag near id=%05X at (%.2f %.2f %.2f), her Sam at (%.2f %.2f %.2f): %.2f m apart; capsule %s off the actor h %.2f dz %.2f (type %d, "
            "disable %d, in world %u, height %.2f); pelvis off h %.2f; her Sam to the pelvis %.2f, to the capsule %.2f m; speed %.1f m/s, err %.2f m, pose slot %d",
            nearest->id, np.act[0], np.act[1], np.act[2], sam[0], sam[1], sam[2], nd, np.have_cap ? "" : "(unread)", np.have_cap ? HDist(np.cap, np.act) : -1.0, np.have_cap ? np.cap[2] - np.act[2] : 0.0, np.cr.type,
            np.cr.disable, np.cr.in_world, static_cast<double>(np.cr.height), np.have_pel ? HDist(np.pel, np.act) : -1.0,
            np.have_pel ? HDist(sam, np.pel) : -1.0, np.have_cap ? HDist(sam, np.cap) : -1.0, l.speed, nearest->err, nearest->slot);
    }
    // her attack queries
    ephit::MdQuery q;
    for (int i = 0; i < 32 && ephit::PopMdQuery(&q); ++i) {
        ++g_md.queries;
        const double c[3] = {(q.a[0] + q.b[0]) / 2, (q.a[1] + q.b[1]) / 2, (q.a[2] + q.b[2]) / 2};
        const Mirror* best = nullptr;
        MdPlaces bp;
        double bd = 1e9;
        for (const Mirror& m : list) {
            MdPlaces o;
            if (!m.frozen || !MdRead(m, o)) continue;
            const double d = HDist(o.have_pel ? o.pel : o.act, c);
            if (d < bd) bd = d, best = &m, bp = o;
        }
        if (!best || bd > 5.0) {
            ++g_md.q_far;
            continue;
        }
        const double to_pel = bp.have_pel ? HDist(c, bp.pel) : -1, to_cap = bp.have_cap ? HDist(c, bp.cap) : -1, to_act = HDist(c, bp.act);
        const double s_pel = bp.have_pel ? HDist(sam, bp.pel) : -1, s_cap = bp.have_cap ? HDist(sam, bp.cap) : -1;
        if (to_pel >= 0) g_md.q_pel.push_back(to_pel), g_md.sam_pel.push_back(s_pel), g_md.inside += s_pel < 0.5 ? 1 : 0;
        if (to_cap >= 0) g_md.q_cap.push_back(to_cap), g_md.sam_cap.push_back(s_cap);
        g_md.q_act.push_back(to_act);
        if (g_md.q_lines < 48) {
            ++g_md.q_lines;
            Log("[enemy] melee diag query #%u: her attack 0x%X (%s r %.2f, %.0f ms ago) at (%.2f %.2f %.2f), her Sam at (%.2f %.2f %.2f): mirror id=%05X at (%.2f %.2f "
                "%.2f): centre to pelvis %.2f, to capsule %.2f, to actor %.2f m (h); capsule off the actor %.2f m; her Sam to the pelvis %.2f, to the capsule %.2f m; "
                "mirror err %.2f m",
                g_md.queries, q.attack, q.capsule ? "capsule" : "sphere", static_cast<double>(q.radius), q.age_ms, c[0], c[1], c[2], sam[0], sam[1], sam[2], best->id,
                bp.act[0], bp.act[1], bp.act[2], to_pel, to_cap, to_act,
                bp.have_cap ? HDist(bp.cap, bp.act) : -1.0, s_pel, s_cap, best->err);
        }
    }
}

bool MeleeDiagStart(double secs, char* msg, std::size_t cap) {
    if (g_role != 1 && g_role != 2) return std::snprintf(msg, cap, "a two-game session only"), false;
    if (!g_md_ok) return std::snprintf(msg, cap, "the capsule reads' byte checks failed (see the mirror capsule checks line)"), false;
    MeleeDiagStop("restarted");
    const double now = g_tnow;
    const unsigned keep = g_sep.pushes;
    g_md = MeleeDiag{};
    g_md.sep0 = keep;
    g_md.on = true;
    g_md.t0 = now;
    g_md.until = now + (secs > 0 ? (secs > 300 ? 300 : secs) : 60) * 1000.0;
    const char* why = nullptr;
    g_md.lane = ephit::MdInstall(&why);
    Log("[enemy] melee diag on for %.0f s (separation %s; our attack queries %s)", (g_md.until - now) / 1000.0, g_role != 2 ? "not on the host" : SepOn() ? "ON" : "off",
        g_md.lane ? "watched" : why ? why : "not watched");
    return std::snprintf(msg, cap, "melee diag on (%s)", g_md.lane ? "queries watched" : "no query lane"), true;
}

// One frozen mirror driven to its owner's place (either game: P1b's host follows the guest's). True: it does not hold that place
// (erules::NotHolding, enemy_mirror_hold_check; the error measured before this tick's writes): nothing written this tick.
bool DriveMirror(Mirror& m, const ActorNow& a, const double (&pos)[3], float yaw, double now) {
    const double err = Dist3(pos, a.pos);
    const double yerr = erules::YawDiffDeg(yaw, YawOfXf(a.xf));
    if (now >= m.next_err) m.next_err = now + 500, g_err_win.push_back(err), m.err = err;
    if (err > m.err_max5) m.err_max5 = err;
    // round 23 B: the first error over 20 m of each id (one full line), then the not-holding rule
    if (erules::MirrorFirstFull(err, g_over20.count(m.id) != 0)) {
        g_over20.insert(m.id);
        ++g_mb.over20;
        MirrorDiag("first over 20 m", m, err, now);
    }
    if (erules::NotHolding(g_ecfg.enemy_mirror_hold_check, err, m.tp.Within(now, erules::kNotHoldWindowMs))) {
        if (!m.own || !m.nothold_logged) MirrorDiag("not holding", m, err, now);
        if (m.own) m.nothold_logged = true;  // the host's follower: logged only (never given back here: its owner is her game)
        else return true;
    }
    erules::Drive d = erules::Band(err, yerr, now, m.last_tp);
    if (g_tp_cadence == 3 && now - m.last_tp >= 500) d = erules::Drive::teleport;
    const WorldTransform xf = XfFromYaw(a.xf, pos, yaw);
    if (d == erules::Drive::set) {
        if (ActorXf(m.actor, kVtSet, xf) && EntityXf(m.entity, xf)) ++g_gs.sets, ++g_sets_win;
        else ++g_gs.set_faults;
    } else if (d == erules::Drive::teleport) {
        if (ActorXf(m.actor, kActorTeleport, xf)) ++g_gs.teleports, ++g_tp_win, m.last_tp = now, m.tp.Note(now), ++m.tp5;
        else ++g_gs.set_faults;
    }
    return false;
}
// The 5 s mirrors line (either game).
void MirrorLine(double now) {
    if (now < g_gs_next) return;
    g_gs_next = now + 5000;
    unsigned frozen = 0, posed = 0;
    for (const Mirror& m : g_mirrors) frozen += m.frozen ? 1 : 0, posed += m.slot >= 0 ? 1 : 0;
    unsigned applies = 0, nof = 0;
    for (unsigned k = 0; k < erules::kPoseSlots; ++k) {
        const realbody::EnemySlotStats s = realbody::GetEnemySlotStats(k, true);
        if (g_palloc.At(static_cast<int>(k)) == erules::PoseAlloc::kApply) applies += s.applies, nof += s.no_frame;
    }
    if (!g_mirrors.empty() || !g_err_win.empty() || g_gs.far_placed) {
        Log("[enemy] mirrors: n=%zu frozen=%u err p50 %.2f p95 %.2f max %.2f m (%zu samples); set %.0f/s teleports %u; poses n=%u (%.1f applies/s each, no pose %u, "
            "no frame %u); far placed %u (back-drift p50 %.2f p95 %.2f m, %zu checked); tracks %zu%s",
            g_mirrors.size(), frozen, Pct(g_err_win, 0.5), Pct(g_err_win, 0.95), g_err_win.empty() ? 0.0 : *std::max_element(g_err_win.begin(), g_err_win.end()),
            g_err_win.size(), g_sets_win / 5.0, g_tp_win, posed, posed ? applies / 5.0 / posed : 0.0, g_gs.no_pose, nof, g_gs.far_placed, Pct(g_drift, 0.5),
            Pct(g_drift, 0.95), g_drift.size(), g_tracks.size(), [] {
                // round 34 E: in a section, the wave soldiers entered over 25 m from the host's place (ids that differ between the worlds)
                static char s[96];
                s[0] = 0;
                if (g_in_section) std::snprintf(s, sizeof(s), "; far entries %u, dead released %u", g_far_entries, g_dead_section_released);
                return static_cast<const char*>(s);
            }());
    }
    // round 23 B: the worst mirror while the window's p95 is above 5 m (log only)
    if (!g_err_win.empty() && erules::MirrorWorstDue(Pct(g_err_win, 0.95))) {
        const Mirror* w = nullptr;
        for (const Mirror& m : g_mirrors)
            if (m.frozen && (!w || m.err_max5 > w->err_max5)) w = &m;
        if (w) ++g_mb.worst, MirrorDiag("worst", *w, w->err_max5, now);
    }
    for (Mirror& m : g_mirrors) m.err_max5 = 0, m.tp5 = 0;
    g_err_30.insert(g_err_30.end(), g_err_win.begin(), g_err_win.end());
    if (now >= g_sum_next) {
        const bool first = g_sum_next == 0;
        g_sum_next = now + erules::kMirrorSummaryMs;
        if (!first && (!g_err_30.empty() || !g_nothold.empty() || g_mb.nothold || g_mb.vehicle))
            Log("[enemy] mirror error p50 %.2f p95 %.2f max %.2f m (n %zu samples in 30 s, %zu mirrors now; worst lines %u, first over 20 m %u; not holding: %zu hidden "
                "now, %u in all, %u retries; vehicle releases %u)",
                Pct(g_err_30, 0.5), Pct(g_err_30, 0.95), g_err_30.empty() ? 0.0 : *std::max_element(g_err_30.begin(), g_err_30.end()), g_err_30.size(),
                g_mirrors.size(), g_mb.worst, g_mb.over20, g_nothold.size(), g_mb.nothold, g_mb.retries, g_mb.vehicle);
        g_err_30.clear();
    }
    g_err_win.clear(), g_drift.clear();
    g_sets_win = g_tp_win = 0;
    g_gs.no_pose = 0;
}

// Round 29 T2 (vehicle_mule_seat; docs/enemy-sync.md 14.22; truckv3::SeatFindFor, truckv3::SeatDecide): a seated mirror (T1 has
// hidden it) that the host's STO1 names, in a truck her follower holds, with the host's pose here and a pose slot: shown at its seat
// in her truck (its follower's transform now times the seat's local transform, one tick ahead along its velocity), placed every tick,
// posed with the host's pose, its capsule out of the world. Anything else: hidden and asleep as T1 keeps it (and counted why). T2 off
// here (the key, V3, the partner's hello): T1 exactly.
void SeatShowTick(Mirror& m, const ActorNow& a, const erules::Track* tr, double render, double now) {
    const auto hit = g_seat_hid.find(m.id);
    if (hit == g_seat_hid.end() || hit->second.actor != m.actor) return;
    SeatHid& h = hit->second;
    truckv3::SeatFind f;
    truckv3::SeatFindFor(m.id, now, f);
    if (!f.in.on) {
        if (h.shown) SeatReHide(m, h, "seat sync off");
        return;
    }
    const bool posed_on_host = tr && tr->Newest() && (tr->Newest()->state & ewire::kPosed);
    const auto pr = g_prx.find(m.id);
    f.in.host_pose = posed_on_host && pr != g_prx.end() && pr->second.tb > -1e17;
    // the meter: its place now (last tick's placement after the frame's physics) against the seat on her truck now; review: only
    // after a placement at the previous GuestTick, with no follower correction since, the seat's move explained by the truck's speed
    double err = -1, sanity = -1;
    const bool live = a.realized && a.entity == m.entity && a.have_xf;
    if (f.in.followed && h.shown && live) {
        truckv3::SeatSample s;
        s.placed_prev_tick = h.placed && h.placed_tick + 1 == g_gtick;
        s.first_shown_tick = h.placed_first;
        s.placed_ms = h.placed_ms, s.now_ms = now, s.corr_ms = f.corr_ms, s.speed_mps = f.speed_mps;
        s.seat_moved_m = truckv3::PosDist(f.exact.pos, h.seat_prev);
        if (truckv3::SeatErrCounts(s)) err = truckv3::PosDist(a.pos, f.exact.pos);
    }
    if (f.in.followed && h.shown && tr) {
        double hp[3];
        float yaw = 0;
        if (tr->At(render, hp, &yaw)) sanity = truckv3::PosDist(hp, f.exact.pos);
    }
    // its capsule out of the world (once a seat episode; review: before the slot, and never shown without it: retried every 1 s,
    // kept hidden meanwhile)
    // (review run 20261127-103721: a MULE has no CapsuleComponent at all: its collision is its art-part bodies and ragdoll, switched
    // off below once shown (truckv3::SeatBodiesOff, group kGBody: without those checks it stays hidden); rechecked every 1 s, and a
    // capsule that turns up is taken out, or the mirror hidden again while that fails)
    if (h.nocap_entity && (!live || h.nocap_entity != a.entity)) h.nocap_entity = 0;
    if (f.in.record && f.in.followed && f.in.host_pose && live && !h.cap && now >= h.cap_retry_ms) {
        std::int32_t cnt = -1;
        std::uintptr_t cap = 0;
        if (truckv3::SeatNoCapsule(a.entity)) {
            h.nocap_entity = a.entity, h.cap_retry_ms = now + 1000;
            if (!h.nocap_logged && g_seat_t2_lines < 200) {
                h.nocap_logged = true;
                ++g_seat_t2_lines;
                Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: its entity %p has no CapsuleComponent (a MULE has none): its body parts and "
                    "ragdoll are switched off instead (rechecked every 1 s)",
                    m.id, f.truck, reinterpret_cast<void*>(a.entity));
            }
        } else if (truckv3::SeatCapsuleOff(a.entity, &cap, &cnt)) {
            h.nocap_entity = 0;
            h.cap = cap, h.entity = a.entity;
            if (g_seat_t2_lines < 200) {
                ++g_seat_t2_lines;
                Log("[enemy] mirror id=%05X: its capsule %p (the CapsuleComponent of entity %p) out of the world: disable count %d", m.id,
                    reinterpret_cast<void*>(h.cap), reinterpret_cast<void*>(h.entity), cnt);
            }
        } else {
            h.nocap_entity = 0;
            h.cap_retry_ms = now + 1000;
            if (!h.cap_fail_logged && g_seat_t2_lines < 200) {
                h.cap_fail_logged = true;
                ++g_seat_t2_lines;
                char why[1024];
                truckv3::SeatCapsuleWhy(a.entity, why, sizeof(why));
                Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: its capsule could not be taken out of the world (%s): kept hidden and "
                    "asleep (tried again every 1 s)",
                    m.id, f.truck, why);
            }
        }
    }
    f.in.capsule = h.cap != 0 || (h.nocap_entity != 0 && truckv3::SeatBodiesReady());
    f.in.slot = m.slot >= 0;
    if (f.in.record && f.in.followed && f.in.host_pose && f.in.capsule && live && !f.in.slot) f.in.slot = TakeSlot(m);
    truckv3::SeatWhy why = truckv3::SeatDecide(f.in);
    if (why == truckv3::SeatWhy::shown && !live) why = truckv3::SeatWhy::not_followed;  // (not realized as it was: never placed)
    truckv3::SeatNote(m.id, h.truck, f, why, err, sanity, now);
    if (why != truckv3::SeatWhy::shown) {
        if (h.shown) SeatReHide(m, h, truckv3::SeatWhyName(why));
        h.placed = false;
        return;
    }
    const bool first = !h.shown;
    if (first) {
        // its collision is off (above); shown and woken (only the bits T1 set), its mover switched off. A sleeper is never drawn
        // where it is moved (run 20261127-114906: the scheduler skips its model / animation update; her truck looked empty, the
        // riders stood where they fell asleep); awake with its mover on, run 20261127-113528's riders drifted 0.9 m between
        // placements. (Run 20261127-104042's shove as they pulled away: their bodies, now on layer 0x7F.)
        // (the flags now: run 20261127-115518's first rider was hidden by T1 in this same tick, after `a` was read, and stayed hidden)
        const std::uint32_t f88 = U32(m.actor + kActFlags88);
        bool ok = true;
        if ((f88 & 1u) && !(h.a88_pre & 1u)) ok = ActorBool(m.actor, kVtHidden, 0) && ok;
        if ((f88 & 2u) && !(h.a88_pre & 2u)) {
            const bool w = ActorBool(m.actor, kVtSleep, 0);
            ok = w && ok;
            h.woke = w;
        }
        // its mover off only when awake now (asleep, not by us: the game's Sleep already has it off, and its Wake turns it on)
        const char* mv = "asleep (not by us)";
        h.mover_off = !(U32(m.actor + kActFlags88) & 2u) && truckv3::SeatMoverSet(a.entity, false, &mv);
        h.shown = true;
        if (g_seat_t2_lines < 200) {
            ++g_seat_t2_lines;
            Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: shown at its seat in her truck (posed, pose slot %d; collision off: %s; a88 0x%X -> "
                "0x%X%s; its mover %s %s%s%s)",
                m.id, f.truck, m.slot, h.cap ? "its capsule out of the world" : "its body parts and ragdoll on layer 0x7F", f88, U32(m.actor + kActFlags88),
                ok ? "" : ", a call FAULTED", truckv3::SeatMoverClass(a.entity), h.mover_off ? "off" : "NOT off: ", h.mover_off ? "" : (mv ? mv : "?"),
                "");
        }
        h.body_probe_ms = 0, h.body_probe_lines = 0;
    }
    // round 29 T2: its art-part bodies and ragdoll off every tick while shown (after the SetHidden(0) above: it re-enables them)
    if (!(U32(m.actor + kActFlags88) & 1u)) truckv3::SeatBodiesOff(a.entity, h.bodies);  // (not while hidden: nothing to switch)
    if (now >= h.body_probe_ms && h.body_probe_lines < 12 && g_seat_t2_lines < 200) {
        h.body_probe_ms = now + 1000, ++h.body_probe_lines, ++g_seat_t2_lines;
        char t[512];
        truckv3::SeatBodiesProbe(a.entity, h.bodies, t, sizeof(t));
        Log("[enemy] mirror id=%05X seated in V3 truck 0x%06X: its physics: %s", m.id, f.truck, t);
    }
    WorldTransform xf{};
    xf.pos.x = f.led.pos[0], xf.pos.y = f.led.pos[1], xf.pos.z = f.led.pos[2];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) xf.rot.m[r][c] = f.led.rot[r][c];
    // a first placement or a jump (her truck teleported): the teleport, as DriveMirror's band; then the set every tick
    if (first || truckv3::PosDist(a.pos, f.led.pos) > truckv3::kSeatJumpM) {
        if (ActorXf(m.actor, kActorTeleport, xf)) ++g_gs.teleports, m.last_tp = now;
        else ++g_gs.set_faults;
    }
    if (ActorXf(m.actor, kVtSet, xf) && EntityXf(m.entity, xf)) ++g_gs.sets, ++g_sets_win;
    else ++g_gs.set_faults;
    h.placed = true, h.placed_first = first, h.placed_tick = g_gtick, h.placed_ms = now;
    for (int i = 0; i < 3; ++i) h.seat_prev[i] = f.exact.pos[i], h.lpos[i] = f.lpos[i];
    h.at_seat = true, h.truck_xf = f.truck_xf, h.place_truck = f.truck;  // review: moved out of the truck before it is given back
    GivePose(m, *tr, render, posed_on_host);
}

bool CampOwnedHere(std::uintptr_t actor);  // round 25 V1 (below)
std::set<std::uint32_t> g_v1_logged;
// ---- round 17 (R2, enemy_menu_keep; docs/enemy-sync.md 43): the guest's side
// A down (not dead) outcome on the host for this mirror (the corpse rules keep the dead ones).
bool HostDownHere(std::uint32_t id) {
    const std::uint8_t gd = ecombat::GuestDefeat(id);
    return erules::DownDefeat(gd) && gd != static_cast<std::uint8_t>(erules::Defeat::dead);
}
// Her menu keep ends. `released`: the old release follows now (no tail for the silence clock); else her game runs again and a
// down mirror's silence counts from kMenuTailMs after this (erules::MenuSilenceFrom).
void MenuGuestEnd(double now, const char* why, bool released) {
    if (!g_mk_guest_on) return;
    g_mk_guest_on = false;
    g_mk_guest_end = released ? 0.0 : now;
    g_mk_tail_logged.clear();
    Log("[enemy] menu keep (guest) over after %.1f s: %s%s", (now - g_mk_guest_since) / 1000.0, why,
        released ? " (the usual release follows)" : "; a down mirror's silence counts from 6 s after this unless a SEN1 entry for it comes first");
}
// Her Sam asleep in a menu: every frozen mirror held as it is (DownKeep's pattern, its own state: nothing placed, posed or posted;
// the apply slot keeps re-applying its last frame, so a down one stays lying; a shown seated one hidden again). Never given back.
void MenuGuestHold(double now, wire::Activity act) {
    unsigned n = 0, down = 0;
    for (Mirror& m : g_mirrors) {
        if (!m.frozen) continue;
        SeatHoldReHide(m, "the menu keep");
        ++n;
        if (HostDownHere(m.id)) ++down;
    }
    if (g_mk_guest_on) return;
    g_mk_guest_on = true, g_mk_guest_since = now, g_mk_guest_end = 0;
    ++g_mk_guest_runs, g_mk_guest_kept += n, g_mk_guest_down += down;
    Log("[enemy] menu keep (guest): her %s: %u mirrors kept frozen (down %u), none given back alive (up to %.0f s)",
        act == wire::Activity::none ? (g_mk_ours.on ? MenuRunName(act) : "sleep before a menu (its first frames)") : wire::ActivityName(act), n, down,
        (g_mk_ours.on ? g_mk_ours.CapMs() : g_mk_cap_ms) / 1000.0);
}
// The backstop (a v1.0.12 host stops SEN1 during his menu; or his MULEs hidden while he is in one): a down mirror's silence or
// host-hidden release waits while his menu is fresh or in its 6 s tail (no SEN1 entry for it since). True: kept as it is.
bool MenuBackstop(const Mirror& m, erules::LeaseVerdict v, double rx_ms, double now) {
    if (!g_mk_want || g_mk_cap_ms <= 0) return false;
    const std::uint8_t gd = ecombat::GuestDefeat(m.id);
    const bool sen_after = g_mk_peer.end > 0 && rx_ms > g_mk_peer.end;
    if (!erules::MenuBackstopKeeps(g_mk_peer.CapMs(), erules::DownDefeat(gd), gd == static_cast<std::uint8_t>(erules::Defeat::dead), v, g_mk_peer.on,
                                   g_mk_peer.RunMs(now), g_mk_peer.SinceEndMs(now), sen_after))
        return false;
    if (g_mk_bs_logged.insert(m.id).second) {
        ++g_mk_bs_kept;
        Log("[enemy] menu keep (backstop) id=%05X: %s on the host while his %s %s: its '%s' release waits (kept frozen lying, up to %.0f s)", m.id,
            erules::DefeatText(gd), wire::ActivityName(g_mk_peer.act), g_mk_peer.on ? "is open" : "closed under 6 s ago", erules::LeaseText(v), g_mk_peer.CapMs() / 1000.0);
    }
    return true;
}
void GuestTick(const TickIn& in, double now, bool off, const char* off_why) {
    ++g_gtick;  // round 29 T2 review: every GuestTick (the early returns too: the seat meter's previous-tick rule)
    GuestDrain(now);
    double sam[3] = {};
    const bool have_sam = in.local_ok && LocalPlace(in.local, sam);
    double sam_yaw = 0;  // issue #30: her facing (the separation's direction when a mirror stands exactly on her Sam)
    if (have_sam) {
        WorldTransform sx{};
        if (ReadXf(reinterpret_cast<std::uintptr_t>(in.local), sx)) sam_yaw = YawOfXf(sx);
    }
    g_have_hostp = in.body && LocalPlace(in.body, g_hostp);  // M0's quick path: the host's Sam
    const bool cutscene = InCutscene();
    const int cut = g_cut_step;  // stepped by Tick
    if (cut == 2) {
        MenuGuestEnd(now, "a cutscene", true);  // round 17 (R2)
        ReleaseAll("cutscene");
    }
    if (g_holding) return;  // nothing driven, posed or posted
    if (!g_dead_hidden.empty()) UnhideDead(off, off ? off_why : "the host's is alive again");
    if (!g_host_hid.empty()) UnhideHostHidden(off, off ? off_why : "", now);
    // round 23 B: the 5 s retry (and the off unhide); round 23 review: not while the host's Sam is down (shown then, the entry would
    // refuse it and leave a live MULE beside her)
    if (!g_nothold.empty()) {
        if (erules::NotHoldUnhideNow(false, DownOn())) {
            g_down_nothold_logged = false;
            UnhideNotHolding(off, off ? off_why : "", now);
        } else if (!g_down_nothold_logged) {
            g_down_nothold_logged = true;
            Log("[enemy] down hold: %zu not-holding copies stay hidden and asleep here until the host's Sam is back (no 5 s retry meanwhile)", g_nothold.size());
        }
    }
    if (!g_cap_back.empty()) CapBackTick(off, off ? off_why : "");  // round 29 T2: the seated mirrors' capsules, once clear of her truck
    if (off || !have_sam) {
        // round 23 review: sync off (the host's reload after his death turns the gate off) or no local Sam while the host's Sam is
        // down: every frozen copy kept frozen as it is (held, or hidden by the hold), never given back alive
        if (erules::DownKeepsOff(g_ecfg.enemy_down_hold, g_peer_down, true)) {
            MenuGuestEnd(now, "the host's Sam is down (the down hold keeps them)", false);  // round 17 (R2)
            DownKeep(off ? off_why : "no local Sam");
            return;
        }
        // round 17 (R2, enemy_menu_keep; erules::GuestMenuKeep): her Sam asleep in a menu (a terminal, postbox, MULE post, locker,
        // the cargo menu, the pause menu, the map; or the first second of a sleep before the game state names it): every frozen
        // mirror held as it is, none given back alive (a down one stood up in her world until her menu closed); a load, a cutscene,
        // her sync off or the cap: the old release
        if (g_mk_want) {
            const wire::Activity act = sync::LocalActivity(nullptr, nullptr);
            const bool asleep = !sync::LocalAwake();
            const double asleep_since = sync::LocalAsleepSinceMs();
            const bool menu = erules::MenuOrFirstFrames(g_mk_ours.on, act == wire::Activity::none, asleep && asleep_since > 0 ? now - asleep_since : -1.0);
            std::uint64_t st = 0;
            std::uint32_t mask = 0;
            const bool load = game::ReadStopGates(&st, &mask) && mask != 0;
            // round 17 review (finding 3): the run's own cap (a terminal / cargo menu / unnamed screen: up to 600 s; the pause
            // menu / map: enemy_pause_keep_s); the first frames before the run: the terminal cap
            const erules::MenuKeepAct ka = erules::GuestMenuKeep(g_mk_ours.on ? g_mk_ours.CapMs() : g_mk_cap_ms, off, false, cutscene, asleep, menu, load,
                                                                 g_mk_ours.on ? g_mk_ours.RunMs(now) : 0.0);
            if (ka == erules::MenuKeepAct::keep) {
                g_down_kept = false;
                MenuGuestHold(now, act);
                return;
            }
            if (g_mk_guest_on) {
                char why[96];
                if (ka == erules::MenuKeepAct::load) std::snprintf(why, sizeof(why), "a load (mask 0x%X)", mask);
                else if (ka == erules::MenuKeepAct::cap)
                    std::snprintf(why, sizeof(why), "the cap (%s)", g_mk_ours.Ui() ? "the larger of enemy_pause_keep_s and 600 s" : "enemy_pause_keep_s");
                else std::snprintf(why, sizeof(why), "%s", off ? "her enemy sync off" : cutscene ? "a cutscene" : "her Sam not there outside a menu");
                MenuGuestEnd(now, why, true);
            }
        }
        g_down_kept = false;
        if (!g_mirrors.empty()) ReleaseAll(off ? off_why : "no local Sam");
        if (off) RestoreFar(off_why);
        return;
    }
    if (g_mk_guest_on) MenuGuestEnd(now, "her game runs again", false);  // round 17 (R2)
    g_down_kept = false;
    if (now >= g_local_next) {
        g_local_next = now + 500;
        WalkEnemies(g_local);
        IdtWalk(g_local, now);  // round 45 (G87)
    }
    const double render = g_clock.Render(now);
    // lease and drive
    bool changed = false;
    for (Mirror& m : g_mirrors) {
        if (!m.frozen) continue;
        // round 34 E: in a section, the host's OUTCOME dead: the mirror lies dead with the host's frames for 3 s, then it is released
        // (PostRelease: hidden and asleep here, "[enemy] mirror dead: ...")
        if (const auto dd = g_dead_due.find(m.id); dd != g_dead_due.end()) {
            const bool dead = ecombat::GuestDefeat(m.id) == static_cast<std::uint8_t>(erules::Defeat::dead);
            if (!dead || !g_in_section) {
                g_dead_due.erase(dd);  // revived, or out of the section: the lease's own rules (as in the open world)
            } else if (erules::SectionDeadReleaseDue(g_in_section, dead, now - dd->second)) {
                g_dead_due.erase(dd);
                ++g_dead_section_released;
                ReleaseMirror(m, "dead in a section (3 s after the host's OUTCOME)");
                continue;
            }
        }
        const auto it = g_tracks.find(m.id);
        ActorNow a;
        const bool same = ReadActor(m.actor, m.id, a);
        erules::LeaseIn l;
        l.frozen_by_us = true;
        l.bit14_now = same && a.held;
        l.realized_here = same && a.realized && a.entity == m.entity;
        // M0 (enemy_host_guard): the newest SEN1 sample's host bits (P1b: an own back with no host frame yet keeps the defaults)
        if (g_ecfg.enemy_host_guard && it != g_tracks.end() && it->second.Newest() && !IsOwnedHere(m.id)) {
            const std::uint8_t st = it->second.Newest()->state;
            l.host_guard = true;
            l.host_realized = (st & ewire::kRealized) != 0;
            l.host_hidden = (st & ewire::kHidden) != 0;
            l.host_far_m = g_ecfg.enemy_host_far;
            if (g_have_hostp && it->second.Newest()) l.host_dist_m = Dist3(it->second.Newest()->pos, g_hostp);
        }
        // (P1b: a mirror frozen again on an OWN back has no host frame yet: its silence clock starts at the freeze)
        const double rx_ms = it != g_tracks.end() ? it->second.rx_ms : -1e18;
        l.frame_age_ms = now - (std::max)(rx_ms, m.t_frozen);
        // round 17 (R2, erules::MenuSilenceFrom): after her menu keep, a down mirror's silence counts from 6 s after it (the host
        // resends SEN1 only once her body is back on his side), the others' from its end; a SEN1 entry since then ends that
        const double raw_age = l.frame_age_ms;
        const bool mk_down = g_mk_guest_end > 0 && HostDownHere(m.id);
        if (g_mk_guest_end > 0) l.frame_age_ms = (std::max)(0.0, now - erules::MenuSilenceFrom(rx_ms, m.t_frozen, g_mk_guest_end, mk_down));
        // round 34 H (enemy_stall_test, hidden runs): the silence release held, so the stall leaves a statue for the watchdog (B1, F1)
        if (now < g_stall_until) l.frame_age_ms = 0;
        double pos[3] = {};
        float yaw = 0;
        const bool have_target = it != g_tracks.end() && it->second.At(render, pos, &yaw);
        l.dist_m = have_target ? Dist3(pos, sam) : 0;
        l.cls = erules::ClassOf(l.dist_m, g_ecfg.enemy_mirror_radius);
        l.radius_m = g_ecfg.enemy_mirror_radius;
        // round 23 B (enemy_mirror_vehicle): our copy tested every 1 s, the owner's by its newest SEN1 entry
        if (g_ecfg.enemy_mirror_vehicle) {
            if (same && now >= m.veh_next) {
                m.veh_next = now + erules::kVehicleCheckMs;
                m.veh = a.realized ? VehicleOf(m.id, m.actor, a.entity, &m.veh_e20, &m.veh_seat) : erules::VehTest::none;
            }
            l.vehicle_check = true;
            l.in_vehicle_here = m.veh != erules::VehTest::none;
            l.in_vehicle_host = it != g_tracks.end() && it->second.Newest() && (it->second.Newest()->flags & ewire::kInVehicle);
            // round 45 (M11 G99): the MULE got out of her V3 truck though the host's ride fields still name the truck
            if (truckv3::V3Live() && !l.in_vehicle_here && it != g_tracks.end() && it->second.Newest()) {
                const auto sh = g_seat_hid.find(m.id);
                const bool seat_hid = sh != g_seat_hid.end() && sh->second.actor == m.actor;
                truckv3::SeatFind sf;
                truckv3::SeatFindFor(m.id, now, sf);
                const bool in_rec = sf.in.on && sf.in.record;
                if (l.in_vehicle_host && !m.v3_got_out) {
                    const std::uint32_t tid = seat_hid && sh->second.truck ? sh->second.truck : m.v3_truck;
                    truckv3::Xf tx;
                    const bool tk = seat_hid && tid && truckv3::V3TruckXf(tid, tx);
                    const bool clear = tk && truckv3::SeatClearOf(tx, it->second.Newest()->pos);
                    m.v3_out_since = erules::V3GotOutSince(m.v3_out_since, erules::V3GotOutNow(seat_hid, tk, clear, in_rec), now);
                    if (erules::V3GotOut(m.v3_out_since, now)) {
                        m.v3_got_out = true;
                        Log("[enemy] mirror id=%05X got out of V3 truck 0x%06X on the host (G99): its host place clear of her truck and no occupant record "
                            "for %.1f s, though his ride fields still name the truck: out of the vehicle here",
                            m.id, tid, (now - m.v3_out_since) / 1000.0);
                    }
                } else if (!l.in_vehicle_host) {
                    m.v3_out_since = 0;
                }
                if (m.v3_got_out) {
                    m.v3_got_out = erules::V3GotOutKeep(true, l.in_vehicle_host, in_rec);
                    if (!m.v3_got_out) {
                        m.v3_out_since = 0;
                        Log("[enemy] mirror id=%05X: %s (G99)", m.id, l.in_vehicle_host ? "a fresh occupant record names it again: in the truck again"
                                                                                   : "the host's own test says out of the vehicle now");
                    }
                }
                if (m.v3_got_out) l.in_vehicle_host = false;
            }
            // round 28 T1 (vehicle_mule_v3): its host copy in a vehicle that is a truck she follows (within 5 m of the host's place)
            if (l.in_vehicle_host && !l.in_vehicle_here && truckv3::V3Live()) {
                std::uint32_t truck = 0;
                l.v3_live = true;
                l.v3_seat = truckv3::V3SeatNear(it->second.Newest()->pos, trucks::kV3SeatNearM, &truck);
                // round 45 (M11 G99): her follower of the truck it sat in lags more than 5 m: still seated (SeatLagKeeps)
                if (!l.v3_seat && m.v3_truck) {
                    truckv3::Xf tx;
                    double lead[3];
                    const bool followed = truckv3::V3FollowedXf(m.v3_truck, tx, lead);
                    const double dl = followed ? Dist3(tx.pos, it->second.Newest()->pos) : -1;
                    l.v3_lag_seat = erules::SeatLagKeeps(followed, dl);
                    if (l.v3_lag_seat && !m.v3_lag_logged) {
                        m.v3_lag_logged = true;
                        Log("[enemy] mirror id=%05X: her follower of V3 truck 0x%06X lags %.1f m behind its host copy: kept seated (G99: within %.0f m)", m.id, m.v3_truck,
                            dl, erules::kV3SeatLagM);
                    }
                }
                if (l.v3_seat) m.v3_truck = truck, m.v3_unseated_since = 0;
                else if (l.v3_lag_seat) m.v3_unseated_since = 0;
                else if (m.v3_unseated_since == 0) m.v3_unseated_since = now;
                l.v3_unseated_ms = (l.v3_seat || l.v3_lag_seat) ? 0 : now - m.v3_unseated_since;
            } else {
                m.v3_unseated_since = 0;
            }
            // round 45 (M11 G99): the MULE's exit: its host copy is out of the vehicle while it is seated (hidden) here
            {
                const auto sh = g_seat_hid.find(m.id);
                const bool seat_hid = sh != g_seat_hid.end() && sh->second.actor == m.actor;
                const double was = m.v3_exit_since;
                m.v3_exit_since = erules::SeatExitSince(m.v3_exit_since, seat_hid, l.in_vehicle_host, now);
                if (m.v3_exit_since > 0 && !l.in_vehicle_here && truckv3::V3Live() && it != g_tracks.end() && it->second.Newest()) {
                    l.v3_live = true;
                    l.v3_exit_ms = now - m.v3_exit_since;
                    const std::uint32_t truck = sh->second.truck ? sh->second.truck : m.v3_truck;
                    truckv3::Xf tx;
                    l.v3_exit_clear = !(truck && truckv3::V3TruckXf(truck, tx)) || truckv3::SeatClearOf(tx, it->second.Newest()->pos);
                    if (was == 0) {
                        m.v3_exit_logged = false;
                        Log("[enemy] mirror id=%05X: its host copy got out of V3 truck 0x%06X: %s (G99)", m.id, truck,
                            l.v3_exit_clear ? "it stands clear of her truck already: moved out and shown"
                                            : "kept hidden here until it stands clear of her truck (at most 3 s)");
                    }
                }
            }
            // round 25 V1 (enemy_single_hold_vehicle): while a member of its camp is hers as a single take, its in-vehicle release waits
            if (g_ecfg.enemy_single_hold_vehicle && (l.in_vehicle_here || l.in_vehicle_host) && CampOwnedHere(m.actor)) {
                l.hold_vehicle_single = true;
                if (g_v1_logged.insert(m.id).second)
                    Log("[enemy] mirror id=%05X in a vehicle: release held (V1: a member of its camp is hers alone; frozen at the host's frames until that ends)", m.id);
            }
        }
        const erules::LeaseVerdict v = erules::Lease(l);
        if (mk_down && v != erules::LeaseVerdict::release_silence && raw_age > (l.cls == erules::Class::near10 ? erules::kSilenceNearMs : erules::kSilenceFarMs)) {
            ++g_mk_tail_held;
            if (g_mk_tail_logged.insert(m.id).second)
                Log("[enemy] menu keep (guest) tail: mirror id=%05X (%s on the host) not given back for silence %.1f s after her menu (no SEN1 entry since; "
                    "6 s tail)", m.id, erules::DefeatText(ecombat::GuestDefeat(m.id)), (now - g_mk_guest_end) / 1000.0);
        }
        m.seated_v = v == erules::LeaseVerdict::seated || v == erules::LeaseVerdict::seat_exit;
        if (v == erules::LeaseVerdict::forget_taken) {
            ++g_gs.taken;
            m.frozen = false;
            changed = true;
            FreeSlot(m);
            SeatShowMirror(m.id, "taken by a game sequence", now);  // round 28 T1: never left hidden
            Log("[enemy] lease released id=%05X: taken (a game sequence cleared bit 14: forgotten, nothing posted; ea4 0x%X)", m.id, a.ea4);
            continue;
        }
        // round 23 C (enemy_down_hold; docs/enemy-sync.md 14.9): the host's Sam is down: near ones held frozen in their last pose (no
        // place, no pose, no posts), never posed ones and far down ones hidden here (kept frozen), never given back alive
        if (g_peer_down && !IsOwnedHere(m.id)) {
            erules::DownIn d;
            d.posed = m.slot >= 0 || m.posed_once;
            d.hidden_here = same && (a.a88 & 3u) && !g_down_hid.count(m.id);
            d.defeat = ecombat::GuestDefeat(m.id);
            d.dist_m = same && a.have_xf ? Dist3(a.pos, sam) : -1;
            d.radius_m = g_ecfg.enemy_down_hold_radius;
            const erules::DownAct act = erules::DownLease(g_ecfg.enemy_down_hold, true, v, d);
            // round 29 T2 review: a shown seated mirror whose verdict left `seated` is never placed while held: hidden and asleep
            // again (T1's state) until the usual rules give it back
            if (act != erules::DownAct::usual && v != erules::LeaseVerdict::seated) SeatHoldReHide(m, "the down hold");
            if (act == erules::DownAct::hold) {
                if (g_down_held.insert(m.id).second) ++g_ds.holds;
                continue;
            }
            if (act == erules::DownAct::hide) {
                g_down_held.erase(m.id);
                if (same) DownHideMirror(m.id, m.actor, d.dist_m >= 0 && d.dist_m > d.radius_m ? "far and down on the host while the host's Sam is down" : "never posed while the host's Sam is down");
                continue;
            }
        }
        g_down_held.erase(m.id);
        DownUnhideMirror(m.id, "the usual rules again");  // (only one we hid: a far standing one, or the hold turned off)
        // round 28 T1: seated in the truck she follows: hidden and asleep, nothing written; out of it: shown first
        if (v == erules::LeaseVerdict::seated || v == erules::LeaseVerdict::seat_exit) {  // round 45 (M11 G99): its exit too
            if (same) {
                SeatHideMirror(m, now);
                SeatShowTick(m, a, it != g_tracks.end() ? &it->second : nullptr, render, now);  // round 29 T2: shown at its seat when it can be
            }
            continue;
        }
        // round 45 (M11 G99): the exit's end (clear of her truck, or the 3 s wait) names itself
        char exit_why[96] = "its host copy is out of the vehicle";
        if (!l.in_vehicle_host && l.v3_exit_ms >= 0 && !m.v3_exit_logged && g_seat_hid.count(m.id)) {
            m.v3_exit_logged = true;
            std::snprintf(exit_why, sizeof(exit_why), "its host copy got out (%s after %.1f s)", l.v3_exit_clear ? "clear of her truck" : "the 3 s exit wait ended",
                          l.v3_exit_ms / 1000.0);
        }
        SeatShowMirror(m.id, l.in_vehicle_host ? "no truck of hers near its host copy" : exit_why, now);
        // Round 17 (R2, enemy_menu_keep; erules::MenuBackstopKeeps): a mirror down on the host whose silence or host-hidden release
        // falls while the host is in a menu (or its 6 s tail): kept frozen lying as it is (a v1.0.12 host stops SEN1 in his menu)
        if (!IsOwnedHere(m.id) && MenuBackstop(m, v, rx_ms, now)) continue;
        // Round 41 (M7 G57, docs/coop-session.md "Fast travel"): the host is mid fast travel (his FAST start, at most 60 s): his
        // copies unload and his Sam is far or hidden only for the travel, so these releases wait (the mirror stays frozen) until
        // his FAST end; then the usual rules
        if ((v == erules::LeaseVerdict::release_host_unrealized || v == erules::LeaseVerdict::release_host_hidden ||
             v == erules::LeaseVerdict::release_host_far)) {
            std::uint32_t ft_no = 0;
            if (scene::PartnerTravelling(&ft_no)) {
                static std::uint32_t told = 0;
                if (told != ft_no) {
                    told = ft_no;
                    Log("[enemy] the host is mid fast travel (FAST #%u): mirror id=%05X's '%s' release waits for its end (and every other mirror's)", ft_no, m.id,
                        erules::LeaseText(v));
                }
                continue;
            }
        }
        // Round 45 (M11 G90, P5): the host's copy is dead: a corpse lying where his lies (posed with his lying frame, kept), hidden
        // here while he carries it or until a lying frame is here, given back hidden once his is hidden, unloaded or gone
        // Round 45 (M11 G100): her own pick-up of this mirror of a host-owned MULE (her Sam's parent chain reaches it): refused,
        // hidden here (kept frozen) while she holds it, one native info-log line a session; shown again (his frames place it) after
        if (g_carry_want && same && a.realized && in.local_ok) {
            const bool hers = CarriedBySam(a.entity, reinterpret_cast<std::uintptr_t>(in.local));
            if (erules::HerPickUpGuard(true, true, hers)) {
                if (g_pickup_hid.insert(m.id).second) {
                    ++g_pickups;
                    CorpseHide(m, "her pick-up of a host-owned MULE refused");
                    const bool queued = !g_pickup_posted && nativeui::Post(erules::kHerPickUpText);
                    if (!g_pickup_posted) Log("[enemy] pick-up refused: \"%s\"%s", erules::kHerPickUpText, queued ? " (to the info log)" : " (log only: the native notices are off)");
                    g_pickup_posted = true;
                    Log("[enemy] pick-up refused id=%05X: her Sam carries a mirror of a host-owned MULE (the host's game decides it): hidden here, kept frozen", m.id);
                }
                continue;
            }
            if (g_pickup_hid.erase(m.id)) CorpseShow(m.id, "no longer on her Sam: shown where the host's frames place it");
        }
        // Round 45 (M11 G100): a down MULE the host's Sam carries: hidden here (kept frozen) while carried, shown again at the drop
        // (his frames place it where he put it down)
        if (g_carry_want && !HostDeadHere(m.id)) {
            const std::uint8_t gd = ecombat::GuestDefeat(m.id);
            const GuestCorpse* dr = DownRec(m.id, now);
            erules::DownCarryIn di;
            di.on = CarryOn(), di.down = erules::DownDefeat(gd), di.have_rec = dr != nullptr, di.lease = v;
            di.state = dr ? static_cast<erules::CorpseState>(dr->state) : erules::CorpseState::none;
            if (erules::DownCarryLease(di) == erules::CarryAct::hide) {
                if (same && g_carry_hid.insert(m.id).second) {
                    ++g_gd_hides;
                    CorpseHide(m, "a down MULE carried by the host's Sam");
                    Log("[enemy] carried down MULE id=%05X: hidden here while the host's Sam carries it (%s there; kept frozen)", m.id, erules::DefeatText(gd));
                }
                continue;
            }
            if (g_carry_hid.erase(m.id)) {
                ++g_gd_shows;
                CorpseShow(m.id, "put down by the host's Sam");
                Log("[enemy] carried down MULE id=%05X: shown again at the drop (the host's is %s at (%.1f %.1f %.1f); his frames place it)", m.id,
                    dr ? (dr->state == static_cast<std::uint8_t>(erules::CorpseState::none) ? "up" : erules::CorpseStateText(dr->state)) : "no record", dr ? dr->pos[0] : 0.0,
                    dr ? dr->pos[1] : 0.0, dr ? dr->pos[2] : 0.0);
            }
        }
        if (g_corpse_hid.count(m.id) && !HostDeadHere(m.id) && !g_pickup_hid.count(m.id)) CorpseShow(m.id, "alive again on the host");
        if (g_corpse_want && HostDeadHere(m.id)) {
            erules::CorpseIn ci;
            ci.on = CorpsesOn(), ci.dead = true, ci.lease = v;
            const GuestCorpse* cr = CorpseRec(m.id, now);
            ci.have_rec = cr != nullptr;
            ci.state = cr ? static_cast<erules::CorpseState>(cr->state) : erules::CorpseState::none;
            const auto pr = g_prx.find(m.id);
            const bool live = it != g_tracks.end() && it->second.Newest() && (it->second.Newest()->state & ewire::kPosed) && pr != g_prx.end() && pr->second.tb > -1e17;
            ci.have_pose = live || CorpseFrameOf(m.id) != nullptr;
            const erules::CorpseAct ca = erules::CorpseLease(ci);
            if (ca == erules::CorpseAct::usual) g_corpse_did.erase(m.id), g_corpse_entry_no.erase(m.id);  // (logged again when it is one again: frozen again lying)
            if (ca != erules::CorpseAct::usual) {
                std::uint8_t& did = g_corpse_did[m.id];
                if (did != static_cast<std::uint8_t>(ca) + 1) {
                    // the first act line after a corpse entry carries its number ("(corpse entry #n)"), once
                    const auto en = g_corpse_entry_no.find(m.id);
                    char entry[40] = "";
                    if (en != g_corpse_entry_no.end()) std::snprintf(entry, sizeof(entry), " (corpse entry #%u)", en->second), g_corpse_entry_no.erase(en);
                    if (LogNth(++g_gc_logged))
                        Log("[enemy] corpse id=%05X: %s (the host's %s; lease %s%s)%s", m.id, erules::CorpseActText(ca), cr ? erules::CorpseStateText(cr->state) : "dead (no record)",
                            erules::LeaseText(v), ci.have_pose ? (live ? "; his live frames" : "; its kept lying frame") : "; no lying frame yet", entry);
                }
                did = static_cast<std::uint8_t>(static_cast<std::uint8_t>(ca) + 1);
            }
            if (ca == erules::CorpseAct::release) {
                ++g_gc_released;
                ReleaseMirror(m, cr ? (cr->state == static_cast<std::uint8_t>(erules::CorpseState::gone) ? "a corpse gone on the host (incinerated, voided or removed)"
                                       : cr->state == static_cast<std::uint8_t>(erules::CorpseState::unloaded) ? "a corpse unloaded on the host"
                                                                                                               : "a corpse hidden on the host")
                                    : "a corpse");
                continue;
            }
            if (ca == erules::CorpseAct::hide) {
                if (same) CorpseHide(m, ci.state == erules::CorpseState::carried ? "carried by the host's Sam" : "no lying frame yet");
                continue;
            }
            if (ca == erules::CorpseAct::keep) {
                ++g_gc_kept;
                // placed where his lies: his frames, else the record's place (his frames may stop while the record says lying)
                double cpos[3] = {};
                float cyaw = 0;
                const bool have_place = have_target || cr;
                if (have_target) std::memcpy(cpos, pos, sizeof(cpos)), cyaw = yaw;
                else if (cr) std::memcpy(cpos, cr->pos, sizeof(cpos)), cyaw = cr->yaw;
                if (same && a.have_xf && have_place && DriveMirror(m, a, cpos, cyaw, now)) {
                    ++g_mb.nothold;
                    const std::uintptr_t actor = m.actor;
                    const std::uint32_t id = m.id;
                    if (ReleaseMirror(m, "not holding (a corpse: the host's place, after 3 teleports in 2 s)") && same) HideNotHolding(id, actor, now);
                    continue;
                }
                if (it != g_tracks.end()) GivePose(m, it->second, render, live);
                else CorpsePush(m);
                if (m.slot >= 0 && m.posed_once) CorpseShow(m.id, "posed lying where the host's lies");
                else if (same) CorpseHide(m, "no pose slot for its lying frame");
                continue;
            }
        }
        if (erules::Releases(v)) {
            if (v == erules::LeaseVerdict::release_host_unrealized || v == erules::LeaseVerdict::release_host_hidden || v == erules::LeaseVerdict::release_host_far)
                ++g_gs.host_released;
            if (v == erules::LeaseVerdict::release_vehicle) {
                ++g_mb.vehicle;
                Log("[enemy] mirror id=%05X in a vehicle (%s; our test: %s, +0xE20 0x%X seat %d): released to its own game until vehicles are synced", m.id,
                    erules::VehicleSideText(l.in_vehicle_here, l.in_vehicle_host), erules::VehTestText(m.veh), m.veh_e20, m.veh_seat);
            }
            const std::uintptr_t actor = m.actor;
            const std::uint32_t id = m.id;
            // M0's hide (enemy_host_hide): only once the release really posted (its weapon flag restored first); a release a
            // cutscene holds is given back alive later (review r20 enemy 3: hidden while still frozen, it could never fire again)
            const bool posted = ReleaseMirror(m, erules::LeaseText(v));
            if (erules::HideOnRelease(v, g_ecfg.enemy_host_hide, posted) && same) HideHostHidden(id, actor);
            continue;
        }
        if (!have_target || !a.have_xf) continue;
        if (HoldTick(m, now)) continue;  // round 23: a tie-up shown by the copy's own animation (no writes while held)
        // issue #30 (enemy_mirror_separate): a mirror's place kept out of her Sam's body (her push on it is dropped: it never yields);
        // review fix: only a standing, conscious one (never down, asleep, tied, dead or sequence-held on the host: erules::SeparateApplies)
        const auto* sep_f = it != g_tracks.end() ? it->second.Newest() : nullptr;
        const bool sep_ok = sep_f && erules::SeparateApplies(true, ewire::DefeatOfState(sep_f->state), (sep_f->state & ewire::kDead) != 0,
                                                             (sep_f->state & ewire::kSeqHeld) != 0, ecombat::GuestDefeat(m.id));
        if (SepOn() && have_sam && !g_seat_hid.count(m.id) && !l.v3_seat && !sep_ok) ++g_sep.skipped;
        if (SepOn() && have_sam && !g_seat_hid.count(m.id) && !l.v3_seat && sep_ok) {  // never a seated (V3 truck) copy
            ++g_sep.ticks;
            const double moved = erules::Separate(sam, sam_yaw, pos);
            if (moved > 0) {
                ++g_sep.pushes;
                if (moved > g_sep.max_m) g_sep.max_m = moved;
            }
        }
        if (DriveMirror(m, a, pos, yaw, now)) {
            // round 23 B: not holding the host's place: given back, then hidden and asleep (M0's hide, never a statue), retried in 5 s
            ++g_mb.nothold;
            const std::uintptr_t actor = m.actor;
            const std::uint32_t id = m.id;
            const bool posted = ReleaseMirror(m, "not holding (the host's place, after 3 teleports in 2 s)");
            if (posted && same) HideNotHolding(id, actor, now);
            continue;
        }
        GivePose(m, it->second, render, it->second.Newest() && (it->second.Newest()->state & ewire::kPosed));
    }
    if (changed) PublishMirrors();
    g_mirrors.erase(std::remove_if(g_mirrors.begin(), g_mirrors.end(), [](const Mirror& m) { return !m.frozen; }), g_mirrors.end());
    MeleeDiagTick(in, sam, now, g_mirrors);  // issue #30 (enemy_sync 14)
    OwnGuestTick(in, now);  // P1b: the enemies she owns (SEN1, SEP1, shooters, damage)
    // entry (a few a tick)
    unsigned tries = 0;
    for (const auto& kv : g_tracks) {
        if (tries >= 4) break;
        if (FindMirror(kv.first) || IsOwnedHere(kv.first) || g_nothold.count(kv.first)) continue;  // (round 23 B: hidden as not holding)
        const erules::Sample* z = kv.second.Newest();
        if (!z || now - kv.second.rx_ms > erules::FreshMs(erules::Class::near10) || Dist3(z->pos, sam) > g_ecfg.enemy_mirror_radius) continue;
        ++tries;
        TryEnter(kv.first, kv.second, now, sam, cutscene);
    }
    // the copies out of her world (2 Hz): placed at the host's places
    if (g_ecfg.enemy_place_far && now >= g_far_next) {
        g_far_next = now + 500;
        unsigned placed = 0;
        for (const auto& kv : g_tracks) {
            if (placed >= 16) break;
            const erules::Sample* z = kv.second.Newest();
            if (!z || now - kv.second.rx_ms > 1500 || Dist3(z->pos, sam) > kFarRadiusM || FindMirror(kv.first) || IsOwnedHere(kv.first)) continue;
            const std::uintptr_t actor = LocalActor(kv.first);
            ActorNow a;
            if (!actor || !ReadActor(actor, kv.first, a) || a.state != 0 || a.entity || !a.have_xf || a.held || a.seq_only) continue;
            double pos[3];
            float yaw = 0;
            if (!kv.second.At(render, pos, &yaw) || Dist3(pos, a.pos) < 1.0) continue;
            if (!g_far_orig.count(kv.first)) g_far_orig[kv.first] = FarOrig{actor, a.xf};  // its own place, once
            if (ActorPlaceFar(actor, XfFromYaw(a.xf, pos, yaw), g_place_variant == 1 && g_varb_ok)) {
                ++g_gs.far_placed, ++placed;
                if (g_far_checks.size() < 64) g_far_checks.push_back(FarCheck{kv.first, actor, now + 1000});
            } else {
                ++g_gs.far_faults;
            }
        }
        // a copy realized since (or gone) is the game's again: never put back
        for (auto it = g_far_orig.begin(); it != g_far_orig.end();) {
            ActorNow a;
            if (!ReadActor(it->second.actor, it->first, a) || a.state != 0 || a.entity) it = g_far_orig.erase(it);
            else ++it;
        }
        for (std::size_t i = 0; i < g_far_checks.size();) {
            const FarCheck c = g_far_checks[i];
            if (now < c.due) {
                ++i;
                continue;
            }
            g_far_checks.erase(g_far_checks.begin() + static_cast<std::ptrdiff_t>(i));
            const auto it = g_tracks.find(c.id);
            ActorNow a;
            double pos[3];
            float yaw = 0;
            if (it != g_tracks.end() && ReadActor(c.actor, c.id, a) && a.have_xf && it->second.At(render, pos, &yaw)) g_drift.push_back(Dist3(pos, a.pos));
        }
    }
    MirrorLine(now);  // the 5 s line
}

// ====================================================================================================================================
// P1b: ownership by proximity (docs/enemy-sync.md 10). The host decides (erules::HostDecide at 2 Hz); a hand-over freezes the old
// owner's copy first, then the new owner unfreezes its own (SCB1 OWN / OWNACK on the reliable channel 6).
// ====================================================================================================================================
constexpr std::uintptr_t kSetPhase = 0x142ACF630;        // SetPhase(actor, phase): +0x110 exact (DsMuleSetPhase1's)
constexpr std::uintptr_t kRisePhase = 0x142ACE9D0;       // RisePhase(actor, phase): max(old, new) (DsMuleRisePhase1's)
constexpr std::uintptr_t kGetPhaseRead = 0x142ECFF7D;    // DsMuleGetPhase0's read of +0x110
constexpr std::uintptr_t kCampLookup = 0x142AF93F0;      // the MULE manager's camp (CP) lookup: +0xD8 count, +0xE0 the CP actor ids
constexpr std::uintptr_t kCampPhaseSite = 0x142B649DD;   // MuleCP_ForceSetCPPhase: the CP's phase machine at +0x208 (phase +0x210)
constexpr std::uintptr_t kCampMembersSite = 0x142B37FD2; // the phase push: the members +0x4C0 count / +0x4C8 DSMuleGameActor*[]
constexpr std::uintptr_t kMuleMgr = 0x147BF09D8;
constexpr std::uintptr_t kActPhase = 0x110, kCpPhase = 0x210, kCpCount = 0x4C0, kCpMembers = 0x4C8, kMgrCpCount = 0xD8, kMgrCpIds = 0xE0;
using FnPhase = void (*)(std::uintptr_t actor, std::int32_t phase);

bool g_own_want = false;    // enemy_owner=1
bool g_own_ok = false;      // its byte checks
bool g_cp_ok = false;       // the camp group's checks (optional: the camp phase unknown without it)
bool g_own_switch = true;   // enemy_sync 8 0 / 1
bool g_own_on = false;      // live: both beacons carry kPartCamp, mirroring on
struct OwnStats {
    unsigned takes = 0, backs = 0, forced = 0, refused = 0, no_owner = 0, two_thinking = 0, sen_out = 0, stale = 0, taken_here = 0, given_here = 0,
             refused_here = 0, resets = 0;
} g_os;
std::uint32_t g_own_seq = 0;
std::vector<std::vector<std::uint8_t>> g_own_in, g_own_out;
double g_own_walk_next = 0, g_own_log_next = 0, g_hfar_next = 0, g_gsen_next = 0, g_gwalk_next = 0, g_cp_next = 0;
std::vector<double> g_change_times, g_refuse_times;
bool g_guest_cut = false;  // her newest frame says she is in a cutscene
bool g_cp_logged = false;
// Round 45 (M11 G94, docs/enemy-sync.md 38): the co-op pause policy. The partner's stop state comes on its poses (player_sync's
// PartnerStopped); the host keeps her camps hers while hers is fresh (erules::PauseKeeps, enemy_pause_keep_s).
double g_pause_keep_ms = erules::kPauseKeepDefaultS * 1000.0;
bool g_pause_keep = false;        // the host: her stop state keeps her camps hers now
// Round 17 (R2): her camps kept hers now: the pause keep or her menu keep (g_menu_keep_her: her terminal, cargo menu, pause menu or
// map fresh, or its 6 s tail; the native pause notice is not extended to menus)
bool CampKeep() { return g_pause_keep || g_menu_keep_her; }
double g_pause_keep_since = 0;
bool g_pause_noted = false;       // the native line posted in this stop run of the partner's
double g_pause_note_last = -1e18;
struct PauseStats {
    unsigned keeps = 0, capped = 0, notices = 0;
    double longest_ms = 0;
} g_ps;
// Round 45 (M11 G95, docs/enemy-sync.md 38.3): her camp alerts on camps the host owns (ALERT, SCB1 type 15).
bool g_alert_want = false;        // enemy_camp_alert=1 with enemy sync installed
double g_alert_next = 0;
std::map<std::uint64_t, double> g_alert_sent;  // the guest: a camp key -> its newest ALERT
struct AlertStats {
    unsigned sent = 0, tests = 0, no_peer = 0, rx = 0, bad = 0, raised = 0, skipped = 0;
} g_as;
bool g_alert_peer_logged = false, g_alert_off_logged = false;
// P1c (round 21, docs/enemy-sync.md 13): camps change owner as a whole. A camp's key: kCampCp | the CP actor id, or kCampLoose | the
// MULE's id (a MULE in no camp list: a camp of one, P1b's distances).
constexpr std::uint64_t kCampCp = 1ull << 32, kCampLoose = 2ull << 32;
// A member actor -> its CP camp and that camp's phase (CampWalk, 2 Hz). Kept kCampKeyKeepMs after the last walk that listed it: a
// partial or failed walk (a CP list emptied while loading) never turns a camp into loose ones (review rv-gameplay 12)
struct CampSeen {
    std::uint64_t key = 0;
    std::uint8_t phase = erules::kPhaseUnknown;
    double t = 0;
    std::uintptr_t cp = 0;  // the CP actor (round 24: its phase read live by CampViewOf)
};
std::map<std::uintptr_t, CampSeen> g_camp_of;
unsigned g_camp_conflicts = 0;
struct CampRec {
    double hold_until = -1e18, kept_next = 0, t_change = -1e18;
    double close_since = -1;  // (round 27 M4, take first) she within its engage distance without a take since (-1 not)
    bool refused = false, force_take = false;
    erules::CampIn last;
    erules::OwnVerdict v;
    unsigned n = 0, hers = 0;
    erules::CampChangeWindow changes;  // round 49 (M15 G08): the camp rules' own changes (no test-forced one), per minute
};
std::map<std::uint64_t, CampRec> g_camps;
unsigned g_camp_flip_max = 0;  // round 49: the most changes of one camp within a minute this session (the -net gate: <= 2)
// Counts a camp's change; returns the " (change #n, k in the last minute)" text for its line ("" for a test-forced one).
const char* CampChangeNote(CampRec& cr, erules::OwnReason why, double now, char* buf, std::size_t cap) {
    if (!erules::CampChangeCounts(why)) return "";
    const unsigned k = cr.changes.Add(now);
    if (cr.changes.max_min > g_camp_flip_max) g_camp_flip_max = cr.changes.max_min;
    std::snprintf(buf, cap, "; change #%u, %u in the last minute%s", cr.changes.total, k, k > erules::kCampFlipMaxPerMin ? " (FLIP-FLOP)" : "");
    return buf;
}
// Round 27 M4, take first (erules::CampTakeFirst; enemy_target_pick bit 64): the members of the camps it holds now, rebuilt at
// every 2 Hz camp walk (empty when no walk ran within kTakeFirstStaleMs)
struct TakeFirstRec {
    std::uint32_t cp = 0;
    double d_h = -1, d_g = -1;
};
std::map<std::uint32_t, TakeFirstRec> g_take_first;
double g_take_first_at = -1e18;
constexpr double kTakeFirstStaleMs = 1500.0;
double g_camp_last_take = -1e18;
std::uint64_t g_cnt_key = 0;  // the "no take" line's nearest camp, its reason
const char* g_cnt_why = nullptr;
double g_cnt_next = 0;
bool g_camp_carry = true;     // enemy_owner_outcomes
bool g_follow_guard = true;   // enemy_follow_guard
bool g_relay_want = true;     // enemy_owner_hits
struct CarryWait {
    std::uint32_t id = 0;
    std::uintptr_t actor = 0;
    int k = 0;
    double until = 0;
    std::uint8_t d = 0;  // her defeat (erules::Defeat)
};
// outcomes deferred (a hit still queued on the copy; the host's game saving; a cutscene holding the copy's return: review
// rv-correctness R4 / R5) and the carried ones read back a second later (spec 6.2; review rv-correctness R10)
std::vector<CarryWait> g_carry, g_readback;
unsigned g_carried = 0, g_carry_failed = 0, g_carry_down = 0, g_guard_hidden = 0;
struct FollowHid {
    std::uintptr_t actor = 0;
    bool pre = false;  // hidden before us
};
std::map<std::uint32_t, FollowHid> g_fhid;      // the host's followers the guard hid
std::map<std::uint32_t, double> g_fbad_since;   // her frames say unrealized / held since
// Members out of their camp's takes (her split refusals): id -> until (erules::kCampNoTakeWorld: this world; review rv-gameplay 1)
std::map<std::uint32_t, double> g_no_take;
unsigned g_stragglers = 0;
// (her body's last place, g_guest_last / g_guest_last_t: with the round-17 menu keep above)
bool NoTake(std::uint32_t id, double now) {
    const auto it = g_no_take.find(id);
    if (it == g_no_take.end()) return false;
    if (it->second < 0 || now < it->second) return true;
    g_no_take.erase(it);
    return false;
}
std::uint64_t CampKeyOf(std::uint32_t id, std::uintptr_t actor) {
    const auto it = g_camp_of.find(actor);
    return it != g_camp_of.end() ? it->second.key : kCampLoose | id;
}
const char* CampName(std::uint64_t key) {
    static char b[4][24];
    static unsigned i = 0;
    char* s = b[i++ & 3];
    std::snprintf(s, 24, "%s %05X", (key >> 32) == 1 ? "cp" : "loose", static_cast<unsigned>(key & 0xFFFFFFFFu));
    return s;
}
// Round 24 (the host: enemy_own <id> 3 / 4; docs/enemy-sync.md 14.17; real games too since round 26, 14.19): ONE member handed to her game alone, the rest of
// its camp left with its owner. While it is hers its camp is held out of the camp decisions (CampDecide, the stragglers, the loose
// rule), so nothing pulls the rest over or takes it back: only enemy_own <id> 4 (or 1), her refusal, the OWNACK timeout, a vehicle
// or a reset end it (SingleEnd at its return; the camp is decided again after the usual 15 s hold).
struct SingleRec {
    std::uint64_t key = 0;
    double t = 0;
};
std::map<std::uint32_t, SingleRec> g_single;  // id -> its camp at the take
struct SingleReq {
    std::uint32_t id = 0;
    bool to_guest = true;
    double held_until = 0;  // round 25 R1: a RULE-B hold's deadline (0: not held yet)
};
// round 25 R1 (enemy_single_rule): the MULEs that were hers earlier in this world (singles handed over), for RULE-W
std::set<std::uint32_t> g_was_hers;
constexpr double kRuleBHoldMs = 20000.0;
std::vector<SingleReq> g_single_req;  // enemy_own 3 / 4: done at the next walk
double g_single_line_next = 0;
bool SingleCamp(std::uint64_t key) {
    for (const auto& kv : g_single)
        if (kv.second.key == key) return true;
    return false;
}
void SingleEnd(std::uint32_t id, const char* how) {
    const auto it = g_single.find(id);
    if (it == g_single.end()) return;
    CampRec& cr = g_camps[it->second.key];
    cr.hold_until = g_tnow + erules::kCampHoldMs, cr.t_change = g_tnow, cr.force_take = false;
    g_camp_last_take = g_tnow;
    Log("[enemy] single OWN id=%05X back here (%s; hers %.1f s): its camp %s is decided again after the %.0f s hold", id, how, (g_tnow - it->second.t) / 1000.0,
        CampName(it->second.key), erules::kCampHoldMs / 1000.0);
    g_single.erase(it);
}
std::uint32_t g_gsen_seq = 0;

struct HostRec {
    erules::HostOwn e;
    std::uintptr_t actor = 0;
    bool far_follow = false;       // the host's copy is unrealized: placed at her frames (2 Hz)
    double t_rx = -1e18;           // her newest accepted frame for it (or the OWNACK)
    std::uint8_t g_phase = erules::kPhaseUnknown, g_state = 0;
    bool g_damaged = false;
    bool damaged = false, have_base = false;
    float base_h = 0, base_s = 0;
    bool forced = false;           // enemy_own <id> 1, or a game sequence took the host's copy
    double d_g = -1, d_h = -1;
    std::uint8_t phase = erules::kPhaseUnknown, cp = erules::kPhaseUnknown;
    double bad_since = -1;         // her fresh frames say unrealized or held there since (< 0: not)
};
std::map<std::uint32_t, HostRec> g_hown;
struct GuestRec {
    erules::GuestOwn g;
    std::uintptr_t actor = 0, entity = 0;
    double t_taken = 0;
    bool have_base = false, damaged = false;
    float base_h = 0, base_s = 0;
    double last_pos[3] = {}, last_t = -1e18;
    float vel[3] = {};
    bool have_pos = false;
    std::uint8_t last_phase = 0xFF;  // logged on change
    erules::VehTest veh = erules::VehTest::none;  // round 23 B: in a vehicle (every 1 s; her SEN1 kInVehicle)
    double veh_next = 0;
    bool alone = false;  // round 26: taken here as a single take (eprobe::TakeAlone; V1 holds its camp's in-vehicle release)
};
std::map<std::uint32_t, GuestRec> g_gown;
unsigned g_drain_forced = 0;  // round 26: the forced takes (OWN to her, reason 7) in the batch OwnDrain is handling now

std::uint8_t PhaseOf(std::uintptr_t actor) {
    if (!g_own_ok || !actor) return erules::kPhaseUnknown;
    std::int32_t p = -1;
    return mem::Rd(actor + kActPhase, p) && p >= 0 && p <= erules::kPhaseMax ? static_cast<std::uint8_t>(p) : erules::kPhaseUnknown;
}
bool CallPhase(std::uintptr_t fn, std::uintptr_t actor, int phase) noexcept {
    __try {
        reinterpret_cast<FnPhase>(A(fn))(actor, phase);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::uint8_t OwnEpochByte(std::uint32_t id) {
    const auto it = g_hown.find(id);
    return static_cast<std::uint8_t>(it != g_hown.end() ? it->second.e.epoch & 0xFF : 0);
}
bool HostSkips(std::uint32_t id) {
    if (g_hown.empty()) return false;
    const auto it = g_hown.find(id);
    return it != g_hown.end() && (it->second.e.owner == erules::Owner::guest || it->second.e.frozen);
}
bool IsOwnedHere(std::uint32_t id) {
    if (g_gown.empty()) return false;
    const auto it = g_gown.find(id);
    return it != g_gown.end() && it->second.g.owned;
}
unsigned GuestOwnedCount() {
    unsigned n = 0;
    for (const auto& kv : g_hown) n += kv.second.e.owner == erules::Owner::guest ? 1u : 0u;
    return n;
}
unsigned OwnedHereCount() {
    unsigned n = 0;
    for (const auto& kv : g_gown) n += kv.second.g.owned ? 1u : 0u;
    return n;
}
void PublishOwned() {
    std::uint64_t k[erules::KeySet::kCap];
    std::uint32_t v[erules::KeySet::kCap];
    unsigned n = 0;
    for (const auto& kv : g_gown)
        if (kv.second.g.owned && kv.second.entity && n < erules::KeySet::kCap) k[n] = kv.second.entity, v[n] = kv.first, ++n;
    g_oset.Publish(k, v, n);
}
// Vitals: a drop of health or stamina since the base (the last owner change) latches `damaged`; the base follows a rise.
void NoteVitals(std::uintptr_t entity, bool& have_base, float& bh, float& bs, bool& damaged) {
    float h = 0, s = 0;
    if (damaged || !entity || !ecombat::Vitals(entity, &h, &s)) return;
    if (!have_base) {
        have_base = true, bh = h, bs = s;
        return;
    }
    if (h < bh - 0.5f || s < bs - 0.5f) damaged = true;
    else bh = (std::max)(bh, h), bs = (std::max)(bs, s);
}

// ---- the camps (2 Hz): the MULE manager's CP ids -> the CP actors -> their members -> the camp phase
void WalkActorsById(const std::vector<std::uint32_t>& want, std::vector<LocalEnemy>& out) {
    out.clear();
    // round 17 (R3, actor_index=1): the camp actors from the shared index, each header read again now (in use, the same id)
    if (!want.empty() && actidx::Take(actidx::Use::esync_ids, actidx::CallMaxAgeMs(), "[enemy] camps:")) {
        for (const actidx::Entry& e : actidx::Current()) {
            if (!e.in_use || !std::binary_search(want.begin(), want.end(), e.id)) continue;
            std::uint8_t head[0x28] = {};
            std::uint32_t id = 0;
            if (!mem::Read(e.o, head, sizeof(head)) || !head[kActInUse]) continue;
            std::memcpy(&id, head + kActId, 4);
            if (id == e.id) out.push_back(LocalEnemy{e.id, e.o});
        }
        return;
    }
    const std::uintptr_t reg = mem::Q(A(kRegGlobal));
    std::int32_t ngroups = 0;
    if (want.empty() || !reg || !mem::Rd(reg + 0x440, ngroups) || ngroups <= 0 || ngroups > 512) return;
    const std::uintptr_t garr = mem::Q(reg + 0x448);
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = mem::Q(garr + 8ull * static_cast<unsigned>(gi));
        std::int32_t count = 0;
        if (!g || !mem::Rd(g + 0x40, count) || count <= 0 || count > 8192) continue;
        const std::uintptr_t arr = mem::Q(g + 0x48);
        if (!arr) continue;
        static std::vector<std::uintptr_t> objs;
        objs.resize(static_cast<std::size_t>(count));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (const std::uintptr_t o : objs) {
            if (!o) continue;
            std::uint8_t head[0x28] = {};
            if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) continue;
            std::uint32_t id = 0;
            std::memcpy(&id, head + kActId, 4);
            if (std::binary_search(want.begin(), want.end(), id)) out.push_back(LocalEnemy{id, o});
        }
    }
}
void CampAge(double now) {
    for (auto it = g_camp_of.begin(); it != g_camp_of.end();) it = now - it->second.t > erules::kCampKeyKeepMs ? g_camp_of.erase(it) : std::next(it);
}
void CampWalk(double now) {
    if (!g_cp_ok || now < g_cp_next) return;
    g_cp_next = now + 500;
    // (a failed walk keeps the last good keys until they age out)
    const std::uintptr_t mgr = mem::Q(A(kMuleMgr));
    std::int32_t n = 0;
    if (!mgr || !mem::Rd(mgr + kMgrCpCount, n) || n <= 0 || n > 512) return CampAge(now);
    std::vector<std::uint32_t> want(static_cast<std::size_t>(n));
    const std::uintptr_t ids = mem::Q(mgr + kMgrCpIds);
    if (!ids || !mem::Read(ids, want.data(), want.size() * 4)) return CampAge(now);
    std::map<std::uintptr_t, std::uint64_t> seen;  // this walk's (the first camp listing a MULE keeps it)
    std::sort(want.begin(), want.end());
    std::vector<LocalEnemy> cps;
    WalkActorsById(want, cps);
    unsigned members = 0;
    const char* cls = nullptr;
    for (const LocalEnemy& cp : cps) {
        std::int32_t ph = -1, cnt = 0;
        if (!mem::Rd(cp.actor + kCpPhase, ph) || ph < 0 || ph > erules::kPhaseMax) continue;
        if (!mem::Rd(cp.actor + kCpCount, cnt) || cnt <= 0 || cnt > 128) continue;
        const std::uintptr_t list = mem::Q(cp.actor + kCpMembers);
        if (!list) continue;
        for (std::int32_t i = 0; i < cnt; ++i) {
            const std::uintptr_t m = mem::Q(list + 8ull * static_cast<unsigned>(i));
            if (!m || mem::Q(m) != A(kMuleVt)) continue;
            ++members;
            // a MULE in two camp lists: the first camp keeps it (logged, the first 8)
            const auto ins = seen.emplace(m, kCampCp | cp.id);
            if (!ins.second) {
                if (ins.first->second != (kCampCp | cp.id) && g_camp_conflicts++ < 8)
                    Log("[enemy] camp conflict: a member of %s is also listed by %s (kept in the first)", CampName(ins.first->second), CampName(kCampCp | cp.id));
                continue;
            }
            g_camp_of[m] = CampSeen{kCampCp | cp.id, static_cast<std::uint8_t>(ph), now, cp.actor};
        }
        if (!cls) cls = mem::RttiName(mem::RttiOf(cp.actor));
    }
    CampAge(now);
    if (!g_cp_logged) {
        g_cp_logged = true;
        Log("[enemy] camps: n=%zu of %d ids (class %s), members n=%u", cps.size(), n, cls ? cls : "?", members);
    }
}
std::uint8_t CampPhaseOf(std::uintptr_t actor) {
    const auto it = g_camp_of.find(actor);
    return it != g_camp_of.end() ? it->second.phase : erules::kPhaseUnknown;
}

// The capture slot of one enemy off at once (it changes owner: its model is about to be a mirror's).
void CaptureOffFor(std::uint32_t id) {
    for (unsigned k = 0; k < erules::kPoseSlots; ++k)
        if (g_pslots.Id(k) == id) CaptureSlotOff(k);
}
// ---- freeze / unfreeze a copy here
bool FreezeCopy(std::uint32_t id, std::uintptr_t actor, bool* bit13_pre, std::uint32_t* ea4_out) {
    const std::uint32_t pre = U32(actor + kMuleSeq);
    if (bit13_pre) *bit13_pre = ((pre >> 13) & 1u) != 0;
    NoteWeaponPre(id, actor);
    if (!Post(id, kOccupiedVt, 1)) return false;
    const std::uint32_t ea4 = U32(actor + kMuleSeq);
    if (ea4_out) *ea4_out = ea4;
    return ((ea4 >> 14) & 1u) != 0;
}
void UnfreezeCopy(std::uint32_t id, std::uintptr_t actor, bool bit13_pre) {
    if (!((U32(actor + kMuleSeq) >> 14) & 1u)) return;  // not ours any more: nothing posted
    Post(id, kOccupiedVt, 0);
    if (!bit13_pre) Post(id, kRequiredVt, 0);  // a bit 13 the game set is never cleared by us
    RestoreWeapon(id, actor);
}
void AddFollower(std::uint32_t id, std::uintptr_t actor, const ActorNow& a, bool bit13_pre, std::uint32_t ea4, double now, bool own) {
    Mirror m;
    m.id = id, m.actor = actor, m.entity = a.entity, m.sm = mem::Q(a.entity + 0xB8);
    m.frozen = true, m.t_frozen = now, m.ea4_entry = ea4, m.bit13_pre = bit13_pre, m.own = own;
    g_mirrors.push_back(m);
    PublishMirrors();
}
// Takes one mirror out of the list (its apply slot freed, nothing posted). False: none.
bool TakeMirrorOut(std::uint32_t id, Mirror* out) {
    for (std::size_t i = 0; i < g_mirrors.size(); ++i) {
        if (g_mirrors[i].id != id) continue;
        // round 29 T2 review: never left seated (its hidden / asleep bits, its capsule out of the world) once out of the lease loop
        // (GuestTake refuses a seated one: this is the safety net)
        SeatShowMirror(id, "taken out of the mirrors", g_tnow);
        FreeSlot(g_mirrors[i]);
        if (out) *out = g_mirrors[i];
        g_mirrors.erase(g_mirrors.begin() + static_cast<std::ptrdiff_t>(i));
        PublishMirrors();
        return true;
    }
    return false;
}

// ---- the messages
void OwnSend(std::uint8_t type, const ewire::Own& o) {
    std::uint8_t buf[ewire::kScbHeader + ewire::kOwnSize];
    ewire::ScbHeader h;
    h.guids_fp = KeyGuids(), h.seq = g_own_seq + 1;
    const std::size_t n = ewire::EncodeOwns(h, type, &o, 1, buf, sizeof(buf));
    if (!n) {
        Log("[enemy] OWN id=%05X: the message did not encode (type %u)", o.id, type);
        return;
    }
    ++g_own_seq;
    g_own_out.emplace_back(buf, buf + n);
}
void OwnSendReset() {
    std::uint8_t buf[ewire::kScbHeader + ewire::kOwnResetSize];
    ewire::ScbHeader h;
    h.guids_fp = KeyGuids(), h.seq = ++g_own_seq;
    const std::size_t n = ewire::EncodeOwnReset(h, g_own_gen, buf, sizeof(buf));
    if (n) g_own_out.emplace_back(buf, buf + n);
}
void OwnFlush() {
    while (!g_own_out.empty() && link::SendCombat(g_own_out.front().data(), g_own_out.front().size())) g_own_out.erase(g_own_out.begin());
}
ewire::Own OwnOf(std::uint32_t id, std::uint16_t epoch, erules::Owner owner, std::uint8_t reason, std::uint8_t phase) {
    ewire::Own o;
    o.gen = g_own_gen, o.id = id, o.epoch = epoch, o.owner = static_cast<std::uint8_t>(owner), o.reason = reason, o.phase = phase;
    o.health = std::numeric_limits<float>::quiet_NaN();
    return o;
}
void PlaceInto(ewire::Own& o, const double (&pos)[3], float yaw, const float* vel) {
    std::memcpy(o.pos, pos, sizeof(o.pos));
    o.yaw = yaw;
    if (vel) std::memcpy(o.vel, vel, sizeof(o.vel));
    o.flags |= ewire::kOwnHasPlace;
}

// ---- the host
// The host's copy given back to its AI (a back's end, a refusal, a reset): placed at her place (her OWNACK / her newest frame),
// its phase raised to hers (capped at Caution, RisePhase: escalation only), then released (Occupied{0}, Required{0} by bit 13).
void FollowerShow(std::uint32_t id, const char* why);
void CarryOutcomeTo(std::uint32_t id, std::uintptr_t actor, std::uint8_t her_state, double now);
void HostBackDone(std::uint32_t id, HostRec& r, const double* pos, float yaw, std::uint8_t phase, const char* how, std::uint8_t her_state = 0) {
    FollowerShow(id, "back here");
    ActorNow a;
    const bool same = ReadActor(r.actor, id, a);
    double err = -1;
    char ph[64] = "phase unknown";
    const std::uint32_t ea4_before = same ? a.ea4 : 0;
    if (same) {
        if (pos && a.have_xf) {
            const double p[3] = {pos[0], pos[1], pos[2]};
            err = Dist3(p, a.pos);
            const WorldTransform xf = XfFromYaw(a.xf, p, yaw);
            // her place moves the host's copy (it persists in the host's save) only near where the host's follower stands: a copy of
            // hers that fell through the ground, a stale or a bad frame never relocates the host's enemy (review rv-safety 5)
            if (!erules::BackPlaceOk(err, p[2] - a.pos[2])) {
                static unsigned refused = 0;
                if (refused++ < 20)
                    Log("[enemy] OWN id=%05X: her place refused (err %.1f m, dz %.1f m; the bounds %.0f m, %.0f m down): released where it stands", id, err,
                        p[2] - a.pos[2], erules::kBackPlaceMaxM, erules::kBackPlaceMaxDropM);
            } else if (a.realized) {
                if (err > erules::kBandStillM) ActorXf(r.actor, kActorTeleport, xf);
            } else if (err > 1.0) {
                ActorPlaceFar(r.actor, xf, false);
            }
        }
        const std::uint8_t want = erules::ReturnPhase(phase), before = PhaseOf(r.actor);
        if (want != erules::kPhaseUnknown && before != erules::kPhaseUnknown && want > before && CallPhase(kRisePhase, r.actor, want))
            std::snprintf(ph, sizeof(ph), "phase raised %u->%u", before, PhaseOf(r.actor));
        else if (before != erules::kPhaseUnknown)
            std::snprintf(ph, sizeof(ph), "phase kept %u", before);
    }
    Mirror m;
    if (TakeMirrorOut(id, &m)) {
        if (ReleaseHeld() && !saveguard::Busy()) {  // (never held while the host's game saves: the save would capture it frozen)
            m.why = "an ownership return", m.own = false;
            g_pending.push_back(m);  // a cutscene: posted when the hold ends (P1a's)
            PublishMirrors();
        } else if (same) {
            UnfreezeCopy(id, r.actor, m.bit13_pre);
        }
    }
    r.far_follow = false;
    g_tracks.erase(id), g_prx.erase(id);
    Log("[enemy] OWN id=%05X back here (epoch %u; %s; err %.2f m; %s; health not carried; released ea4 0x%X->0x%X)", id, r.e.epoch, how, err, ph, ea4_before,
        same ? U32(r.actor + kMuleSeq) : 0);
    // P1c: her outcome on it (down or dead on her side) carried onto the host's copy: never back standing. Round 47 (M13 D1): her
    // kill kept since her SEN1 said dead (g_her_dead) counts even when her newest frame lost it (her copy unloaded or freed there)
    if (g_her_dead.erase(id) && !(her_state & ewire::kDead)) {
        her_state = static_cast<std::uint8_t>(her_state | ewire::kDead), ++g_her_dead_kept;
        Log("[enemy] OWN id=%05X her kill kept: her newest frame no longer says dead (state 0x%02X): carried as her kill", id, her_state);
    }
    if (same && her_state) CarryOutcomeTo(id, r.actor, her_state, g_tnow);
    SingleEnd(id, how);  // round 24: a single hand-over over
}
// The state byte of her newest frame for it (0: none)
std::uint8_t HerState(std::uint32_t id) {
    const auto it = g_tracks.find(id);
    const erules::Sample* z = it != g_tracks.end() ? it->second.Newest() : nullptr;
    return z ? z->state : 0;
}
bool PendingHas(std::uint32_t id) {
    for (const Mirror& m : g_pending)
        if (m.id == id) return true;
    return false;
}
// One try of the setter: true when it is settled (done, failed or down here already), false: try again (deferred).
bool CarryTry(const CarryWait& w, double now, bool last) {
    static const char* const kK[4] = {"faint", "sleep", "restrained", "dead"};  // (round 45 G90: k 3 only with lethal allowed on the host)
    const char* her = erules::DefeatText(w.d);
    // (the host's game saving or a cutscene holding the copy's return: the copy is still ours, frozen; never set under a save)
    if (saveguard::Busy() || PendingHas(w.id)) {
        if (!last) return false;
        ++g_carry_failed;
        Log("[enemy] OWN id=%05X her outcome %s NOT carried: its return was held past %.0f s (a save or a cutscene)", w.id, her, erules::kCarryWaitMs / 1000.0);
        return true;
    }
    const int res = ecombat::SetOutcome(w.actor, w.id, w.k);
    if (res == 0 && !last) return false;
    if (res == -2) {
        ++g_carry_down;
        Log("[enemy] OWN id=%05X her outcome %s not carried: down here already (%s)", w.id, her, erules::DefeatText(static_cast<std::uint8_t>(ecombat::OutcomeNow(w.actor, w.id))));
        return true;
    }
    ++(res > 0 ? g_carried : g_carry_failed);
    if (res > 0) {
        g_outcome_id = w.id;
        CarryWait rb = w;
        rb.until = now + 1000.0;
        g_readback.push_back(rb);
    }
    Log("[enemy] OWN id=%05X outcome carried: her %s -> %s here (k %d)%s", w.id, her, kK[w.k], w.k,
        res > 0 ? "" : res == 0 ? ": still a hit queued (back standing)" : ": the setter FAILED or it left this world (back standing)");
    return true;
}
void CarryOutcomeTo(std::uint32_t id, std::uintptr_t actor, std::uint8_t her_state, double now) {
    const std::uint8_t dv = ewire::DefeatOfState(her_state);
    const erules::Defeat d = (her_state & ewire::kDead) ? erules::Defeat::dead : dv > 5 ? erules::Defeat::other : static_cast<erules::Defeat>(dv);
    if (d == erules::Defeat::none) return;
    if (d == erules::Defeat::dead) g_no_take[id] = erules::kCampNoTakeWorld;  // her corpse: never taken again this world (rv-gameplay 1 / 10)
    // round 45 (M11 G90): her kill is carried as dead (k 3) only when the host allows lethal rounds here (enemy_hits_lethal: 1 by
    // default since 2026-12-06, the user's decision; round 47 D1 ran it); else (enemy_hits_lethal=0) as faint
    const bool lethal = erules::LethalAllowed(g_ecfg.enemy_hits_lethal, g_ecfg.enemy_hits_lethal_section, g_in_section);
    const int k = erules::CarryOutcome(d, g_camp_carry && ecombat::CarryReady(), lethal);
    if (k < 0) {
        ++g_carry_failed;
        Log("[enemy] OWN id=%05X her outcome %s NOT carried (enemy_owner_outcomes=0 or its checks): back standing", id, erules::DefeatText(static_cast<std::uint8_t>(d)));
        return;
    }
    CarryWait w{id, actor, k, now + erules::kCarryWaitMs, static_cast<std::uint8_t>(d)};
    if (CarryTry(w, now, false)) return;
    g_carry.push_back(w);
    Log("[enemy] OWN id=%05X her outcome %s: carry deferred (%s)", id, erules::DefeatText(w.d),
        saveguard::Busy() ? "the host's game saves" : PendingHas(id) ? "a cutscene holds its return" : "a hit queued on the copy");
}
void CarryTick(double now) {
    for (std::size_t i = 0; i < g_carry.size();) {
        if (!CarryTry(g_carry[i], now, now >= g_carry[i].until)) {
            ++i;
            continue;
        }
        g_carry.erase(g_carry.begin() + static_cast<std::ptrdiff_t>(i));
    }
    for (std::size_t i = 0; i < g_readback.size();) {
        const CarryWait& w = g_readback[i];
        if (now < w.until) {
            ++i;
            continue;
        }
        const int got = ecombat::OutcomeNow(w.actor, w.id);
        const int want = w.k + 1;  // k 0 faint, 1 sleep, 2 restrained, 3 dead (round 45) -> erules::Defeat 1, 2, 3, 4
        if (got != want) ++g_carry_failed;  // (a mismatch counts as a fallback: spec 6.2)
        Log("[enemy] OWN id=%05X outcome readback: k %d -> now %s%s", w.id, w.k, got < 0 ? "unread (it left this world)" : erules::DefeatText(static_cast<std::uint8_t>(got)),
            got == want ? "" : got == 0 ? ": NOT TAKEN (a fallback)" : ": a mismatch (a fallback)");
        g_readback.erase(g_readback.begin() + static_cast<std::ptrdiff_t>(i));
    }
}
// P1c: the host's follower guard (M0 the other way): a frozen copy of hers hidden while her frames say unrealized or held there
// (a second), or none came for 3 s (erules::FollowerGuard); shown again when they say realized and free, and at every return.
void FollowerShow(std::uint32_t id, const char* why) {
    g_fbad_since.erase(id);
    const auto it = g_fhid.find(id);
    if (it == g_fhid.end()) return;
    ActorNow a;
    bool ok = true;
    if (ReadActor(it->second.actor, id, a) && (a.a88 & 1u) && !it->second.pre) ok = ActorBool(it->second.actor, kVtHidden, 0);
    Log("[enemy] OWN id=%05X: the host's follower shown again (%s%s)", id, why, ok ? "" : ", the call FAULTED");
    g_fhid.erase(it);
}
void FollowerGuardTick(std::uint32_t id, std::uintptr_t actor, const ActorNow& a, double t_rx, double now) {
    if (!g_follow_guard) return;
    const auto t = g_tracks.find(id);
    const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
    // hidden there counts too, unless it is down or dead there (a down MULE is never hidden here: spec 8.1 / 8.3; review
    // rv-correctness N6)
    const bool down = z && ((z->state & ewire::kDead) || ewire::DefeatOfState(z->state) != 0);
    const bool bad = z && (!(z->state & ewire::kRealized) || (z->state & ewire::kSeqHeld) || ((z->state & ewire::kHidden) && !down));
    double since = 0;
    if (bad) {
        auto ins = g_fbad_since.emplace(id, now);
        since = ins.first->second;
    } else {
        g_fbad_since.erase(id);
    }
    // round 45 (M11 G94): her paused world is not a reason: no follower hidden or shown while the pause keep holds (round 17: or
    // her menu keep: her owned enemies' frames stop while her Sam sleeps in a menu)
    const bool hide = erules::PauseGuardHide(erules::FollowerGuard(now - t_rx, bad ? now - since : 0) == erules::Guard::hide, CampKeep());
    const bool hidden = g_fhid.count(id) != 0;
    if (CampKeep() && hidden) return;
    if (hide && !hidden) {
        FollowHid h;
        h.actor = actor, h.pre = (a.a88 & 1u) != 0;
        const bool ok = h.pre || ActorBool(actor, kVtHidden, 1);
        g_fhid[id] = h;
        ++g_guard_hidden;
        Log("[enemy] OWN id=%05X: the host's follower hidden (her copy %s%s)", id,
            !z || now - t_rx > erules::kNoEntryHideMs ? "sent no frame for 3 s" : !(z->state & ewire::kRealized) ? "is not realized there"
            : (z->state & ewire::kSeqHeld) ? "is held by a sequence there" : "is hidden there",
            ok ? "" : ", the call FAULTED");
    } else if (!hide && hidden) {
        FollowerShow(id, "her frames say realized and free again");
    }
}
void HostTakeOne(const HostEnemy& h, HostRec& r, double now, erules::OwnReason why) {
    const bool forced = why == erules::OwnReason::forced;
    const ActorNow& a = h.now;
    if (!a.have_xf) return;
    bool b13 = false;
    std::uint32_t ea4 = a.ea4;
    const bool ok = !a.realized || FreezeCopy(h.id, h.actor, &b13, &ea4);
    if (!erules::HostTake(r.e, now, ok, erules::kCampHoldMs, erules::kCampRefuseHoldMs)) {
        if (!ok) {
            if ((ea4 >> 14) & 1u) UnfreezeCopy(h.id, h.actor, b13);
            Log("[enemy] OWN id=%05X not handed over: the host's copy did not freeze (ea4 0x%X); hold 15 s", h.id, ea4);
        }
        return;
    }
    CaptureOffFor(h.id);
    if (a.realized) AddFollower(h.id, h.actor, a, b13, ea4, now, true);
    else r.far_follow = true;
    r.damaged = false, r.have_base = false, r.forced = false, r.t_rx = now;
    r.g_phase = erules::kPhaseUnknown, r.g_state = 0, r.g_damaged = false;
    g_tracks.erase(h.id), g_prx.erase(h.id);
    g_her_dead.erase(h.id);  // round 47 (M13 D1): a new take starts clean
    g_change_times.push_back(now);
    ++g_os.takes;
    // an unrealized copy's place and phase are stale here (its AI does not run on the host): neither is sent, her copy stays where
    // her game has it (review rv-correctness B1: a take of an unloaded camp teleported her running MULEs to the host's stale posts)
    const std::uint8_t phase = a.realized ? PhaseOf(h.actor) : erules::kPhaseUnknown;
    ewire::Own o = OwnOf(h.id, r.e.epoch, erules::Owner::guest, static_cast<std::uint8_t>(why), phase);
    if (a.realized) PlaceInto(o, a.pos, YawOfXf(a.xf), h.vel);
    OwnSend(ewire::kScbOwn, o);
    Log("[enemy] OWN id=%05X -> guest (%s: guest %.1f m, host %.1f m; epoch %u; phase %u; host copy %s)", h.id, forced ? "forced" : erules::OwnReasonText(why), r.d_g, r.d_h,
        r.e.epoch, phase, a.realized ? "frozen" : "far follower");
}
void HostBackStart(std::uint32_t id, HostRec& r, erules::OwnReason why, bool forced, double now) {
    const double silence = now - r.t_rx;
    if (!erules::HostBack(r.e, now, erules::kCampHoldMs)) return;
    g_change_times.push_back(now);
    ++(forced ? g_os.forced : g_os.backs);
    ewire::Own o = OwnOf(id, r.e.epoch, erules::Owner::host, static_cast<std::uint8_t>(why), r.g_phase);
    OwnSend(ewire::kScbOwn, o);
    char d[64];
    switch (why) {
        case erules::OwnReason::far_off: std::snprintf(d, sizeof(d), "far %.1f m", r.d_g); break;
        case erules::OwnReason::host_near: std::snprintf(d, sizeof(d), "host near %.1f m", r.d_h); break;
        case erules::OwnReason::silence: std::snprintf(d, sizeof(d), "silence %.1f s", silence / 1000.0); break;
        case erules::OwnReason::range: std::snprintf(d, sizeof(d), "range %.0f m", r.d_g); break;
        default: std::snprintf(d, sizeof(d), "%s", erules::OwnReasonText(why)); break;
    }
    Log("[enemy] OWN id=%05X -> host (%s; epoch %u; guest phase %u)", id, d, r.e.epoch, r.g_phase);
}
void HostAck(const ewire::Own& o, double now) {
    const auto it = g_hown.find(o.id);
    if (it == g_hown.end()) return;
    HostRec& r = it->second;
    const double sent = r.e.t_sent;
    const bool was_guest = r.e.owner == erules::Owner::guest;
    const erules::AckAct act = erules::HostOnAck(r.e, o.epoch, o.result, now, erules::kCampRefuseHoldMs);
    if (act == erules::AckAct::ignore) {
        ++g_os.stale;
        return;
    }
    if (now - sent > 1000.0) ++g_os.no_owner;  // a frozen copy and no thinking one for more than a second
    if (act == erules::AckAct::taken) {
        r.t_rx = now;
        return;
    }
    if (act == erules::AckAct::refused_back) {
        ++g_os.refused;
        // P1c: one member's state there (not mirrored, not realized, dead, held, hidden) splits: this one stays the host's and out of
        // its camp's takes (dead: this world; else 15 s); a cutscene, her cap, an alerted camp or a fault send the camp back. Only
        // those count toward the refusal cap, once a camp take (review rv-correctness B2 / B3, rv-gameplay 1)
        const bool split = erules::CampRefuseSplits(o.refusal);
        if (split) {
            const double ms = erules::CampNoTakeMs(o.refusal);
            g_no_take[o.id] = ms < 0 ? erules::kCampNoTakeWorld : now + ms;
        } else {
            CampRec& cr = g_camps[CampKeyOf(o.id, r.actor)];
            if (!cr.refused) g_refuse_times.push_back(now);
            cr.refused = true;
        }
        Log("[enemy] OWN id=%05X refused by the guest (%s): the host's again (epoch %u), hold 15 s%s", o.id, erules::OwnRefuseText(o.refusal), r.e.epoch,
            split ? (erules::CampNoTakeMs(o.refusal) < 0 ? "; its camp stays hers, it out of the camp's takes this world" : "; its camp stays hers, it out of the camp's takes 15 s")
                  : "; its camp goes back");
        HostBackDone(o.id, r, nullptr, 0, erules::kPhaseUnknown, "refused: it never left");
        return;
    }
    (void)was_guest;
    if (o.refusal == static_cast<std::uint8_t>(erules::OwnRefuse::fault)) ++g_os.two_thinking;  // her freeze did not take
    HostBackDone(o.id, r, (o.flags & ewire::kOwnHasPlace) ? o.pos : nullptr, o.yaw, o.phase, "her OWNACK", HerState(o.id));
}
// The host's followers: frozen copies driven and posed from her frames; far followers (unrealized here) placed at 2 Hz.
void HostFollow(double now, const double* hs) {
    const double render = g_clock.Render(now);
    bool changed = false;
    for (Mirror& m : g_mirrors) {
        if (!m.frozen || !m.own) continue;
        const auto rit = g_hown.find(m.id);
        ActorNow a;
        const bool same = ReadActor(m.actor, m.id, a);
        if (!same || !a.realized || a.entity != m.entity) {
            FreeSlot(m);
            m.frozen = false, changed = true;
            FollowerShow(m.id, "it left the host's world");
            if (same) UnfreezeCopy(m.id, m.actor, m.bit13_pre);
            if (rit != g_hown.end()) rit->second.far_follow = true;
            Log("[enemy] OWN id=%05X: the host's copy left its world: a far follower now", m.id);
            continue;
        }
        if (!a.held) {
            FollowerShow(m.id, "a game sequence took it");
            FreeSlot(m);
            m.frozen = false, changed = true;
            if (rit != g_hown.end()) rit->second.forced = true;
            Log("[enemy] OWN id=%05X: a game sequence took the host's copy (bit 14 cleared, ea4 0x%X): given back to the host", m.id, a.ea4);
            continue;
        }
        // round 23 C (enemy_down_hold; docs/enemy-sync.md 14.9): her Fragile is down: near ones held frozen in their last pose (no
        // guard, no place, no pose), never posed ones and far down ones hidden here by the follower guard's table (shown again when
        // she is back, or at any return); never handed back alive meanwhile (DownFreezesOwnership)
        if (DownOn()) {
            const auto t0 = g_tracks.find(m.id);
            const erules::Sample* z0 = t0 != g_tracks.end() ? t0->second.Newest() : nullptr;
            erules::DownIn d;
            d.posed = m.slot >= 0 || m.posed_once;
            d.hidden_here = (a.a88 & 3u) && !g_fhid.count(m.id);
            d.defeat = z0 ? ewire::SenDefeat(z0->state) : 0;
            const double hp[3] = {hs ? hs[0] : 0.0, hs ? hs[1] : 0.0, hs ? hs[2] : 0.0};
            d.dist_m = hs && a.have_xf ? Dist3(a.pos, hp) : -1;
            d.radius_m = g_ecfg.enemy_down_hold_radius;
            const erules::DownAct act = erules::DownHold(d);
            if (act == erules::DownAct::hold) {
                if (g_down_held.insert(m.id).second) ++g_ds.holds;
                continue;
            }
            if (act == erules::DownAct::hide) {
                g_down_held.erase(m.id);
                if (!g_fhid.count(m.id)) {
                    FollowHid h;
                    h.actor = m.actor, h.pre = (a.a88 & 1u) != 0;
                    const bool ok = h.pre || ActorBool(m.actor, kVtHidden, 1);
                    g_fhid[m.id] = h;
                    g_down_fhid.insert(m.id);
                    ++g_ds.hides;
                    Log("[enemy] down hold id=%05X: the host's follower hidden here, kept frozen (%s while her %s is down; a88 0x%X%s)", m.id,
                        d.dist_m > d.radius_m ? "far and down there" : "never posed", sync::PartnerCharacterWord(false), a.a88,
                        ok ? "" : ", the call FAULTED");
                }
                continue;
            }
        }
        g_down_held.erase(m.id);
        if (g_down_fhid.erase(m.id)) FollowerShow(m.id, "the usual rules again (far and standing)");
        if (rit != g_hown.end()) FollowerGuardTick(m.id, m.actor, a, rit->second.t_rx, now);
        const auto it = g_tracks.find(m.id);
        // round 23 B (enemy_mirror_vehicle): the host's follower or her copy in a vehicle: given back to the host's game (that member
        // only; out of its camp's takes for 15 s, tested again then) until vehicles are synced
        if (g_ecfg.enemy_mirror_vehicle && rit != g_hown.end() && now >= m.veh_next) {
            m.veh_next = now + erules::kVehicleCheckMs;
            const erules::VehTest was = m.veh;
            m.veh = VehicleOf(m.id, m.actor, a.entity, &m.veh_e20, &m.veh_seat);
            if (m.veh != was) NoteVehicle(m.id, "the host's follower", was, m.veh, m.veh_e20, m.veh_seat);
            const bool hers = it != g_tracks.end() && it->second.Newest() && (it->second.Newest()->flags & ewire::kInVehicle);
            const bool here = m.veh != erules::VehTest::none;
            if ((here || hers) && rit->second.e.owner == erules::Owner::guest && !rit->second.e.pending && !DownFreeze()) {  // (round 23 C)
                ++g_mb.vehicle;
                g_no_take[m.id] = now + erules::kCampHoldMs;
                Log("[enemy] follower id=%05X in a vehicle (%s; our test: %s, +0xE20 0x%X seat %d): given back to the host's game until vehicles are synced "
                    "(out of its camp's takes %.0f s)", m.id, erules::VehicleSideText(here, hers), erules::VehTestText(m.veh), m.veh_e20, m.veh_seat,
                    erules::kCampHoldMs / 1000.0);
                HostBackStart(m.id, rit->second, erules::OwnReason::forced, true, now);
            }
        }
        if (it == g_tracks.end()) continue;
        double pos[3];
        float yaw = 0;
        if (!it->second.At(render, pos, &yaw) || !a.have_xf) continue;
        if (HoldTick(m, now)) continue;  // round 23 (the host's tie-up of her owned one)
        DriveMirror(m, a, pos, yaw, now);  // (not holding: logged only here; her game owns it)
        GivePose(m, it->second, render, it->second.Newest() && (it->second.Newest()->state & ewire::kPosed));
    }
    if (changed) {
        g_mirrors.erase(std::remove_if(g_mirrors.begin(), g_mirrors.end(), [](const Mirror& x) { return !x.frozen; }), g_mirrors.end());
        PublishMirrors();
    }
    // a far follower realized here is frozen at once (every tick: its AI must not run a tick on the host; review rv-correctness
    // R6); its placement at her frames stays 2 Hz
    const bool place = now >= g_hfar_next;
    if (place) g_hfar_next = now + 500;
    const bool busy = saveguard::Busy();
    for (auto& kv : g_hown) {
        HostRec& r = kv.second;
        if (!r.far_follow || !r.e.frozen) continue;
        ActorNow a;
        if (!ReadActor(r.actor, kv.first, a) || !a.have_xf) continue;
        if (a.realized) {
            if (busy) continue;  // (never frozen while the host's game saves: OwnHostTick's reset hands it back first)
            // back in the host's world: frozen again as a follower (a game sequence's hold: given back)
            bool b13 = false;
            std::uint32_t ea4 = 0;
            if (!a.held && FreezeCopy(kv.first, r.actor, &b13, &ea4)) {
                AddFollower(kv.first, r.actor, a, b13, ea4, now, true);
                r.far_follow = false;
                Log("[enemy] OWN id=%05X: the host's copy is realized here again: frozen (a follower; ea4 0x%X)", kv.first, ea4);
            } else {
                r.forced = true;
            }
            continue;
        }
        if (!place) continue;
        const auto it = g_tracks.find(kv.first);
        double pos[3];
        float yaw = 0;
        if (it == g_tracks.end() || !it->second.At(render, pos, &yaw) || Dist3(pos, a.pos) < 1.0) continue;
        if (ActorPlaceFar(r.actor, XfFromYaw(a.xf, pos, yaw), false)) ++g_gs.far_placed;
        else ++g_gs.far_faults;
    }
}
// A reset on the host: every enemy the host's at once (its copies placed at her newest frames and released), a new generation.
void HostOwnReset(const char* why, bool announce, bool world_gone) {
    unsigned n = 0;
    if (world_gone) g_was_hers.clear();  // round 25 R1: "earlier in this world"
    for (auto& kv : g_hown) {
        HostRec& r = kv.second;
        if (r.e.owner == erules::Owner::guest) ++n;
        if (r.e.frozen && !world_gone) {
            const auto it = g_tracks.find(kv.first);
            const erules::Sample* z = it != g_tracks.end() ? it->second.Newest() : nullptr;
            r.e.owner = erules::Owner::host;  // (for the line)
            HostBackDone(kv.first, r, z ? z->pos : nullptr, z ? z->yaw : 0.0f, r.g_phase, why, z ? z->state : 0);
        }
    }
    if (world_gone) {
        // that world's actors are gone: nothing to post for them. But `ready` also drops for a private room or a short WorldReady
        // dropout, with the same actors (review rv-safety 1): a follower that still reads as the same in-use MULE frozen by us
        // (bit 14) is unfrozen here, as P1a's ReleaseAll does, else it would stay frozen in the host's world (and its save)
        unsigned kept = 0;
        for (Mirror& m : g_mirrors)
            if (m.own) {
                FreeSlot(m);
                ActorNow a;
                if (m.frozen && ReadActor(m.actor, m.id, a) && a.held) UnfreezeCopy(m.id, m.actor, m.bit13_pre), ++kept;
                m.frozen = false;
            }
        g_mirrors.erase(std::remove_if(g_mirrors.begin(), g_mirrors.end(), [](const Mirror& x) { return x.own; }), g_mirrors.end());
        PublishMirrors();
        if (kept) Log("[enemy] own reset (%s): %u host copies still in this world: released here", why, kept);
    }
    g_hown.clear();
    g_her_dead.clear();  // round 47 (M13 D1): the returns above consumed theirs; a world's ids never carry over (keys are reused)
    g_single.clear(), g_single_req.clear();  // (round 24)
    for (auto& kv : g_camps) kv.second.refused = kv.second.force_take = false;
    if (world_gone) {
        // that world's camps, keys and split members go with it (review rv-correctness N1)
        g_fhid.clear(), g_fbad_since.clear(), g_carry.clear(), g_readback.clear();
        g_camps.clear(), g_camp_of.clear(), g_no_take.clear();
        g_guest_last_t = -1e18;
    }
    ++g_own_gen;
    if (announce) OwnSendReset();
    ++g_os.resets;
    Log("[enemy] own reset (%s): every enemy is the host's (gen %u; %u were the guest's)", why, g_own_gen, n);
}
// P1c: the camps at the host's 2 Hz walk (erules::CampDecide). Every enemy of the host's world is in one camp (its CP's, else one
// of its own). A take hands every takeable member over (P1b's OWN each), a back every member she owns. One take a tick.
// A host-owned member a take would hand over: standing, free and shown here, not on the no-take list (her split refusals).
bool HostTakeable(const HostEnemy& h, double now) {
    const bool down = h.now.dead || ecombat::HostDefeat(h.id) != 0;
    // (round 23 B: the walk's 1 s in-vehicle test too: the ride fields)
    if (down || h.now.seq_only || h.now.held || (h.now.realized && (h.now.hidden_or_asleep || InVehicle(h.now.entity) || h.veh != erules::VehTest::none))) return false;
    return !NoTake(h.id, now);
}
void CampTake(std::uint64_t key, CampRec& cr, const std::vector<const HostEnemy*>& ms, const erules::CampIn& ci, erules::OwnReason why, double now,
              const double (&guest)[3], bool have_guest, const double (&hs)[3], bool have_host) {
    unsigned n = 0, failed = 0;
    char ids[200] = "";
    std::size_t len = 0;
    for (const HostEnemy* h : ms) {
        HostRec& r = g_hown[h->id];
        r.actor = h->actor;
        if (r.e.owner == erules::Owner::guest || r.e.pending) continue;
        if (!HostTakeable(*h, now)) continue;
        r.d_g = have_guest ? Dist3(h->now.pos, guest) : -1, r.d_h = have_host ? Dist3(h->now.pos, hs) : -1;
        HostTakeOne(*h, r, now, why);
        if (r.e.owner == erules::Owner::guest) {
            ++n;
            if (len + 8 < sizeof(ids)) len += static_cast<std::size_t>(std::snprintf(ids + len, sizeof(ids) - len, "%s%05X", n > 1 ? " " : "", h->id));
        } else {
            ++failed;
        }
    }
    if (failed && n) {
        // a member's copy did not freeze: the camp back at once (never a camp split by a fault)
        for (const HostEnemy* h : ms) {
            const auto it = g_hown.find(h->id);
            if (it != g_hown.end() && it->second.e.owner == erules::Owner::guest) HostBackStart(h->id, it->second, erules::OwnReason::refused, true, now);
        }
    }
    cr.hold_until = now + (failed ? erules::kCampRefuseHoldMs : erules::kCampHoldMs);
    cr.t_change = now, cr.refused = cr.force_take = false;
    g_camp_last_take = now;
    char note[96] = "";
    const char* change = n ? CampChangeNote(cr, why, now, note, sizeof(note)) : "";
    Log("[enemy] camp %s -> guest (%s: n=%u of %u, guest %.1f m, host %.1f m, r %.0f m, engage %.0f m, margin %.0f m, loaded %d, phase %u, camp %u; ids %s)%s%s",
        CampName(key), erules::OwnReasonText(why), n, ci.members, ci.d_g, ci.d_h, ci.r, erules::CampEngage(ci.r), erules::CampMargin(ci.r), ci.host_loaded ? 1 : 0, ci.phase,
        ci.cp_phase, ids, failed ? (n ? "; a copy did not freeze: back at once" : "; no copy froze") : "", change);
}
void CampBack(std::uint64_t key, CampRec& cr, const std::vector<const HostEnemy*>& ms, const erules::CampIn& ci, const erules::OwnVerdict& v, double now) {
    unsigned n = 0;
    for (const HostEnemy* h : ms) {
        const auto it = g_hown.find(h->id);
        if (it == g_hown.end() || it->second.e.owner != erules::Owner::guest) continue;
        it->second.forced = false;
        it->second.d_g = ci.d_g, it->second.d_h = ci.d_h;
        HostBackStart(h->id, it->second, v.reason, v.act == erules::OwnAct::forced_back, now);
        ++n;
    }
    cr.hold_until = now + erules::kCampHoldMs;
    cr.t_change = now, cr.refused = cr.force_take = false;
    g_camp_last_take = now;  // a back is a change too: one change at a time (review rv-gameplay 13)
    char note[96] = "";
    const char* change = n ? CampChangeNote(cr, v.reason, now, note, sizeof(note)) : "";
    Log("[enemy] camp %s -> host (%s%s: n=%u, guest %.1f m, host %.1f m, r %.0f m, her phase %u, a member down there %d, silence %.1f s)%s", CampName(key),
        erules::OwnReasonText(v.reason), v.act == erules::OwnAct::forced_back && v.reason != erules::OwnReason::forced ? ", forced" : "", n, ci.d_g, ci.d_h, ci.r, ci.phase, ci.down_guest ? 1 : 0,
        ci.silence_ms / 1000.0, change);
}
// One camp member as erules::CampAggregate reads it (her newest frame for hers; the host's read for the host's).
erules::CampMember MemberOf(const HostEnemy& h, double now) {
    erules::CampMember e;
    const auto it = g_hown.find(h.id);
    HostRec* r = it != g_hown.end() ? &it->second : nullptr;
    e.hers = r && r->e.owner == erules::Owner::guest;
    e.pending = r && r->e.pending;
    if (e.pending) e.ack_wait_ms = now - r->e.t_sent;
    e.realized_host = h.now.realized;
    std::memcpy(e.pos, h.now.pos, sizeof(e.pos));
    if (e.hers) {
        const auto t = g_tracks.find(h.id);
        const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
        if (z) std::memcpy(e.pos, z->pos, sizeof(e.pos));
        e.standing = !(z && ((z->state & ewire::kDead) || ewire::DefeatOfState(z->state) != 0));
        e.silence_ms = now - r->t_rx;
        // (a fresh frame only: a stale one is the silence's)
        const bool bad = z && now - r->t_rx < 1000.0 && (!(z->state & ewire::kRealized) || (z->state & ewire::kSeqHeld));
        if (bad) {
            if (r->bad_since < 0) r->bad_since = now;
            e.bad_guest = true, e.bad_for_ms = now - r->bad_since;
        } else {
            r->bad_since = -1;
        }
        e.forced = r->forced;
        e.phase = r->g_phase;
    } else {
        e.standing = !(h.now.dead || ecombat::HostDefeat(h.id) != 0);
        e.takeable = HostTakeable(h, now);
        e.phase = e.standing ? PhaseOf(h.actor) : erules::kPhaseUnknown;
    }
    return e;
}
// A straggler of a camp she owns (down, held or in a vehicle on the host at the take, standing and free now): taken on its own
// (review rv-gameplay 5). True: one taken.
bool CampStraggler(std::uint64_t key, const std::vector<const HostEnemy*>& ms, double now, const double (&guest)[3], bool have_guest, const double (&hs)[3],
                   bool have_host) {
    for (const HostEnemy* h : ms) {
        const auto it = g_hown.find(h->id);
        if (it != g_hown.end() && (it->second.e.owner == erules::Owner::guest || it->second.e.pending)) continue;
        if (!HostTakeable(*h, now)) continue;
        HostRec& r = g_hown[h->id];
        r.actor = h->actor;
        r.d_g = have_guest ? Dist3(h->now.pos, guest) : -1, r.d_h = have_host ? Dist3(h->now.pos, hs) : -1;
        HostTakeOne(*h, r, now, erules::OwnReason::proximity);
        g_camp_last_take = now;
        if (r.e.owner != erules::Owner::guest) return false;
        ++g_stragglers;
        Log("[enemy] camp %s: straggler id=%05X -> guest (it stands and is free on the host now; the camp is hers)", CampName(key), h->id);
        return true;
    }
    return false;
}
void CampHostTick(double now, const double (&guest_in)[3], bool have_guest_in, const double (&hs)[3], bool have_host, bool host_cut, bool guard_ready) {
    // her place: held kGuestPlaceHoldMs when her body is missing (a vehicle, a respawn, a hiccup: review rv-gameplay 14)
    double guest[3] = {guest_in[0], guest_in[1], guest_in[2]};
    bool have_guest = have_guest_in;  // (round 17: HostTick writes g_guest_last whenever her body is here, and passes her menu-held place)
    // round 45 (M11 G94): held for as long as the pause keep holds too (round 17: or her menu keep)
    if (!have_guest && g_guest_last_t > 0 && erules::HoldGuestPlace(now - g_guest_last_t, CampKeep())) std::memcpy(guest, g_guest_last, sizeof(guest)), have_guest = true;
    std::map<std::uint64_t, std::vector<const HostEnemy*>> views;
    std::set<std::uint32_t> seen;
    for (const HostEnemy& h : g_host)
        if (h.now.have_xf) views[CampKeyOf(h.id, h.actor)].push_back(&h), seen.insert(h.id);
    const unsigned guest_owned = GuestOwnedCount();
    bool any_pending = false;
    for (const auto& kv : g_hown) any_pending = any_pending || kv.second.e.pending;
    const bool carry_ok = g_camp_carry && ecombat::CarryReady();
    const double range = g_ecfg.enemy_mirror_radius + erules::kOwnRangeSlackM;
    // round 23 C (docs/enemy-sync.md 14.9): either player down: no take, no back, no forced back (critique R7c: no OWN hand-over)
    const bool down_freeze = DownFreeze();
    unsigned down_kept = 0;
    bool took = false;
    std::uint64_t near_key = 0;
    double near_d = 1e18;
    const char* near_why = nullptr;
    erules::CampIn near_in;
    std::vector<erules::CampMember> mm;
    g_take_first.clear();
    g_take_first_at = now;
    for (auto& cv : views) {
        const std::uint64_t key = cv.first;
        const std::vector<const HostEnemy*>& ms = cv.second;
        // round 24: a single member of it is hers (enemy_own <id> 3): the camp is not decided (no take, back or straggler)
        if (SingleCamp(key)) {
            if (now >= g_single_line_next) {
                g_single_line_next = now + 5000;
                unsigned hers = 0;
                for (const HostEnemy* h : ms) {
                    const auto o = g_hown.find(h->id);
                    hers += o != g_hown.end() && o->second.e.owner == erules::Owner::guest ? 1u : 0u;
                }
                Log("[enemy] camp %s held: a single member is hers (n=%zu, hers %u; no camp decision until it is back; every 5 s)", CampName(key), ms.size(), hers);
            }
            continue;
        }
        mm.clear();
        for (const HostEnemy* h : ms) mm.push_back(MemberOf(*h, now));
        erules::CampIn ci;
        const erules::CampAgg ag = erules::CampAggregate(mm.data(), mm.size(), have_guest ? guest : nullptr, have_host ? hs : nullptr, ci);
        // a host-owned camp nowhere near her: nothing to decide (and no record)
        if (ag.hers == 0 && ag.pend == 0 && (!have_guest || ci.d_g > erules::kCampEngageMaxM + 20.0) && !g_camps.count(key)) continue;
        CampRec& cr = g_camps[key];
        ci.cp_phase = (key >> 32) == 1 ? CampPhaseOf(ms.front()->actor) : erules::kPhaseUnknown;
        ci.guest_ok = !g_guest_cut && g_refuse_times.size() < 3 && !down_freeze;
        ci.host_ok = !host_cut && guard_ready;
        ci.hold_over = now >= cr.hold_until;
        ci.guest_owned = guest_owned;
        ci.since_change_ms = now - g_camp_last_take;
        ci.other_pending = (any_pending && ag.pend == 0) || took;
        ci.range_m = range;
        ci.refused = cr.refused;
        ci.outcomes_ok = carry_ok;
        ci.paused = CampKeep();  // round 45 (M11 G94); round 17 (R2): her menu keep too
        erules::OwnVerdict v = erules::CampDecide(ci);
        if (cr.force_take && ci.owner == erules::Owner::host && !ci.pending && !took) v = {erules::OwnAct::take, erules::OwnReason::forced};
        if (down_freeze && v.act != erules::OwnAct::none) v = {erules::OwnAct::none, v.reason}, ++down_kept;
        cr.last = ci, cr.v = v, cr.n = ci.members, cr.hers = ag.hers;
        // (round 27 M4) take first: her time within its engage distance without a take, then the rule
        const bool close = ci.owner == erules::Owner::host && ci.d_g >= 0 && ci.d_g <= erules::CampEngage(ci.r) && v.act != erules::OwnAct::take;
        if (!close) cr.close_since = -1;
        else if (cr.close_since < 0) cr.close_since = now;
        if (!down_freeze && v.act != erules::OwnAct::take && erules::CampTakeFirst(ci, cr.close_since < 0 ? 0.0 : now - cr.close_since))
            for (const HostEnemy* h : ms) g_take_first[h->id] = TakeFirstRec{static_cast<std::uint32_t>(key & 0xFFFFFFFFu), ci.d_h, ci.d_g};
        if (v.act == erules::OwnAct::take) {
            CampTake(key, cr, ms, ci, v.reason, now, guest, have_guest, hs, have_host);
            took = true;
            any_pending = true;
        } else if (v.act == erules::OwnAct::back || v.act == erules::OwnAct::forced_back) {
            CampBack(key, cr, ms, ci, v, now);
        } else if (ag.hers && !took && !down_freeze && erules::CampStragglerOk(ci) && CampStraggler(key, ms, now, guest, have_guest, hs, have_host)) {
            took = true;
            any_pending = true;
        } else if (ag.hers && !ci.pending && now >= cr.kept_next) {
            cr.kept_next = now + 10000;
            Log("[enemy] camp %s kept by the guest (n=%u of %u, guest %.1f m, host %.1f m, r %.0f m, her phase %u (%s), hold %.1f s): %s", CampName(key), ag.hers, ci.members,
                ci.d_g, ci.d_h, ci.r, ci.phase, erules::PhaseText(ci.phase), (std::max)(0.0, (cr.hold_until - now) / 1000.0), erules::CampStaysWhy(ci));
        } else if (!ag.hers && ci.d_g >= 0 && ci.d_g <= erules::CampEngage(ci.r) && ci.d_g < near_d) {
            near_d = ci.d_g, near_key = key, near_why = erules::CampTakeBlock(ci), near_in = ci;
        }
    }
    // the ones she owns that are in no camp of the host's view (unloaded or unread on the host): each decided as a loose camp of one
    // from her frames (silence, range, far; the host's distances do not count unloaded: review rv-gameplay 11)
    for (auto& kv : g_hown) {
        HostRec& r = kv.second;
        if (r.e.owner != erules::Owner::guest || seen.count(kv.first) || g_single.count(kv.first)) continue;  // (round 24: a single stays hers)
        HostEnemy h;
        h.id = kv.first, h.actor = r.actor;
        const auto t = g_tracks.find(kv.first);
        const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
        if (z) std::memcpy(h.now.pos, z->pos, sizeof(h.now.pos));
        else h.now.pos[0] = h.now.pos[1] = h.now.pos[2] = 1e7;  // (no frame: the silence or the range decides it)
        erules::CampMember e = MemberOf(h, now);
        e.realized_host = false;
        erules::CampIn ci;
        erules::CampAggregate(&e, 1, have_guest ? guest : nullptr, have_host ? hs : nullptr, ci);
        CampRec& cr = g_camps[kCampLoose | kv.first];
        ci.hold_over = now >= cr.hold_until;
        ci.range_m = range;
        ci.outcomes_ok = carry_ok;
        ci.paused = CampKeep();  // round 45 (M11 G94); round 17 (R2): her menu keep too
        const erules::OwnVerdict v = erules::CampDecide(ci);
        if (v.act != erules::OwnAct::back && v.act != erules::OwnAct::forced_back) continue;
        if (down_freeze) {
            ++down_kept;
            continue;
        }
        r.forced = false, r.d_g = ci.d_g, r.d_h = ci.d_h;
        HostBackStart(kv.first, r, v.reason, v.act == erules::OwnAct::forced_back, now);
        cr.hold_until = now + erules::kCampHoldMs, cr.t_change = now;
        g_camp_last_take = now;
        Log("[enemy] OWN id=%05X not in the host's view: -> host (%s, guest %.1f m, silence %.1f s)", kv.first, erules::OwnReasonText(v.reason), ci.d_g,
            ci.silence_ms / 1000.0);
    }
    // round 24 (review c-review): a single take's own forced backs still apply while its camp is held (else a lost OWNACK, her
    // silence, the range, its copy unrealized there or a game sequence on the host's copy would leave it hers and its camp held
    // until a reset): decided as a camp of one, the proximity backs left out (hold_over false: only enemy_own <id> 4 ends it so)
    for (const auto& sv : g_single) {
        const auto it = g_hown.find(sv.first);
        if (it == g_hown.end() || it->second.e.owner != erules::Owner::guest) continue;
        HostRec& r = it->second;
        HostEnemy h;
        const HostEnemy* hp = nullptr;
        for (const HostEnemy& x : g_host)
            if (x.id == sv.first && x.now.have_xf) hp = &x;
        if (!hp) {
            h.id = sv.first, h.actor = r.actor;
            const auto t = g_tracks.find(sv.first);
            const erules::Sample* z = t != g_tracks.end() ? t->second.Newest() : nullptr;
            if (z) std::memcpy(h.now.pos, z->pos, sizeof(h.now.pos));
            else h.now.pos[0] = h.now.pos[1] = h.now.pos[2] = 1e7;
            hp = &h;
        }
        erules::CampMember e = MemberOf(*hp, now);
        if (hp == &h) e.realized_host = false;
        erules::CampIn ci;
        erules::CampAggregate(&e, 1, have_guest ? guest : nullptr, have_host ? hs : nullptr, ci);
        ci.hold_over = false;
        ci.range_m = range;
        ci.outcomes_ok = carry_ok;
        ci.paused = CampKeep();  // round 45 (M11 G94); round 17 (R2): her menu keep too
        const erules::OwnVerdict v = erules::CampDecide(ci);
        if (v.act != erules::OwnAct::forced_back) continue;
        if (down_freeze) {
            ++down_kept;
            continue;
        }
        r.forced = false, r.d_g = ci.d_g, r.d_h = ci.d_h;
        HostBackStart(sv.first, r, v.reason, true, now);
        g_camp_last_take = now;
        Log("[enemy] single OWN id=%05X -> host (%s; guest %.1f m, silence %.1f s): its camp is decided again once it is back", sv.first,
            erules::OwnReasonText(v.reason), ci.d_g, ci.silence_ms / 1000.0);
    }
    if (down_kept && now >= g_down_own_next) {
        g_down_own_next = now + 10000;
        g_ds.no_change += down_kept;
        Log("[enemy] down hold: %u ownership change(s) not made (%s down: no hand-over until both are back; every 10 s)", down_kept,
            g_our_down && g_peer_down ? "both players" : g_our_down ? "our Sam" : DownWho(false));
    }
    // the nearest blocked camp's reason (changed, or every 10 s while one is within its engage distance)
    if (near_key && near_why && (near_key != g_cnt_key || near_why != g_cnt_why || now >= g_cnt_next)) {
        g_cnt_key = near_key, g_cnt_why = near_why, g_cnt_next = now + 10000;
        // round 23 B (design 7.4): the margin reason names this camp's own H and how much farther the host is
        char md[160] = "";
        const double h = erules::CampMargin(near_in.r);
        if (std::strcmp(near_why, "the host not its margin farther") == 0)
            std::snprintf(md, sizeof(md), " (the host %.1f m farther than her; this camp's margin H = clamp(0.3 x %.0f + 10, 15, 40) = %.0f m)",
                          near_in.d_h >= 0 ? near_in.d_h - near_in.d_g : -1.0, near_in.r, h);
        Log("[enemy] camp: no take %s (n=%u, guest %.1f m, host %.1f m, r %.0f m, engage %.0f m, margin %.0f m, loaded %d, phase %u, camp %u, hold %.1f s): %s%s",
            CampName(near_key), near_in.members, near_in.d_g, near_in.d_h, near_in.r, erules::CampEngage(near_in.r), h,
            near_in.host_loaded ? 1 : 0, near_in.phase, near_in.cp_phase, (std::max)(0.0, (g_camps[near_key].hold_until - now) / 1000.0), near_why, md);
    }
    if (g_camps.size() > 512) {
        for (auto it = g_camps.begin(); it != g_camps.end();) it = it->second.hers || now < it->second.hold_until ? std::next(it) : g_camps.erase(it);
    }
}
// Round 24: enemy_own <id> 3 / 4 at the walk: one member to her game alone (P1b's OWN; its camp held out of the camp decisions while
// it is hers) or back.
void SingleTick(double now, const double (&guest)[3], bool have_guest, const double (&hs)[3], bool have_host) {
    if (g_single_req.empty()) return;
    std::vector<SingleReq> req, keep;
    req.swap(g_single_req);
    for (const SingleReq& q0 : req) {
        SingleReq q = q0;
        if (!q.to_guest) {
            // round 25 R1: a give-back asked while RULE-B still holds its take: the hold ends (never handed over later)
            const std::size_t held = keep.size();
            keep.erase(std::remove_if(keep.begin(), keep.end(), [&](const SingleReq& k) { return k.id == q.id; }), keep.end());
            if (keep.size() != held) {
                Log("[enemy] single OWN id=%05X: its RULE-B hold dropped (a give-back was asked)", q.id);
                continue;
            }
            const auto it = g_hown.find(q.id);
            const char* why = it == g_hown.end() ? "never handed over" : it->second.e.pending ? "a change is pending" : it->second.e.owner != erules::Owner::guest ? "not hers" : nullptr;
            if (why) {
                Log("[enemy] single OWN id=%05X not given back: %s", q.id, why);
                continue;
            }
            HostRec& r = it->second;
            r.forced = false;
            HostBackStart(q.id, r, erules::OwnReason::forced, true, now);
            g_camp_last_take = now;
            Log("[enemy] single OWN id=%05X -> host (forced give-back; epoch %u%s)", q.id, r.e.epoch, g_single.count(q.id) ? "" : "; it was not a single take");
            continue;
        }
        const HostEnemy* h = nullptr;
        for (const HostEnemy& x : g_host)
            if (x.id == q.id) h = &x;
        const auto own = g_hown.find(q.id);
        const char* why = !h || !h->now.have_xf ? "not an enemy in the host's view"
                          : DownFreeze() ? "a player is down (no hand-over)"
                          : InCutscene() || saveguard::Busy() ? "the host is in a cutscene or saving"
                          : own != g_hown.end() && (own->second.e.owner == erules::Owner::guest || own->second.e.pending) ? "already hers or pending"
                          : !HostTakeable(*h, now) ? "not takeable (down, held, hidden, in a vehicle or out of the takes)"
                          : nullptr;
        if (why) {
            Log("[enemy] single OWN id=%05X not handed over: %s", q.id, why);
            continue;
        }
        const std::uint64_t key = CampKeyOf(h->id, h->actor);
        // round 25 R1 (enemy_single_rule): RULE-W (a camp with a member hers earlier: the whole camp) and RULE-B (only while it
        // faces her: within 60 deg, <= 25 m, alerted; else held, re-checked at this walk for 20 s)
        if (g_ecfg.enemy_single_rule) {
            erules::SingleIn si;
            si.rule_on = true;
            si.cp_phase = -1;  // (her CP's phase is not known to the host)
            for (const HostEnemy& x : g_host)
                if (x.id != h->id && CampKeyOf(x.id, x.actor) == key && g_was_hers.count(x.id)) ++si.earlier_hers;
            si.camp_allowed = (key & kCampCp) != 0 && !SingleCamp(key);
            if (have_guest) {
                si.dist_m = Dist3(h->now.pos, guest);
                si.off_deg = eprobe::OffDeg(YawOfXf(h->now.xf), h->now.pos[0], h->now.pos[1], guest[0], guest[1]);
            }
            const std::uint8_t ph = PhaseOf(h->actor);
            si.alerted = ph != erules::kPhaseUnknown && ph >= 4;
            const erules::SingleVerdict sv = erules::SingleRule(si);
            if (sv == erules::SingleVerdict::camp || sv == erules::SingleVerdict::hold_walk) {
                Log("[enemy] single OWN id=%05X held: %s (%u other member(s) of %s hers earlier; her CP unknown here)%s", h->id, erules::SingleVerdictText(sv),
                    si.earlier_hers, CampName(key), sv == erules::SingleVerdict::camp ? ": the whole camp is taken instead" : ": no camp take possible, not switched");
                if (sv == erules::SingleVerdict::camp) g_camps[key].force_take = true, g_camps[key].hold_until = 0;
                continue;
            }
            if (sv == erules::SingleVerdict::hold_behind) {
                const bool first = q.held_until == 0;
                if (first) q.held_until = now + kRuleBHoldMs;
                if (now > q.held_until) {
                    Log("[enemy] single OWN id=%05X not handed over: RULE-B held it %.0f s (Sam %.1f m, %.0f deg off, phase %u)", h->id, kRuleBHoldMs / 1000.0, si.dist_m,
                        si.off_deg, ph);
                    continue;
                }
                if (first)
                    Log("[enemy] single OWN id=%05X held: RULE-B (Sam %.1f m, %.0f deg off its facing, phase %u; needs <= %.0f m, <= %.0f deg, alerted)", h->id, si.dist_m,
                        si.off_deg, ph, erules::kSingleFaceM, erules::kSingleFaceDeg);
                keep.push_back(q);
                continue;
            }
            if (q.held_until > 0) Log("[enemy] single OWN id=%05X RULE-B passed after %.1f s (Sam %.1f m, %.0f deg off)", h->id, (now - (q.held_until - kRuleBHoldMs)) / 1000.0, si.dist_m, si.off_deg);
            else Log("[enemy] single OWN id=%05X R1: a single take (RULE-W: no member of %s hers earlier; RULE-B passed: Sam %.1f m, %.0f deg off, phase %u)", h->id,
                     CampName(key), si.dist_m, si.off_deg, ph);
        }
        HostRec& r = g_hown[h->id];
        r.actor = h->actor;
        r.d_g = have_guest ? Dist3(h->now.pos, guest) : -1, r.d_h = have_host ? Dist3(h->now.pos, hs) : -1;
        HostTakeOne(*h, r, now, erules::OwnReason::forced);
        g_camp_last_take = now;
        if (r.e.owner != erules::Owner::guest) {
            Log("[enemy] single OWN id=%05X not handed over: the host's copy did not freeze", q.id);
            continue;
        }
        g_single[h->id] = SingleRec{key, now};
        g_was_hers.insert(h->id);
        CampRec& cr = g_camps[key];
        cr.force_take = false, cr.t_change = now;
        unsigned left = 0, hers = 0;
        for (const HostEnemy& x : g_host) {
            if (x.id == h->id || CampKeyOf(x.id, x.actor) != key) continue;
            const auto o = g_hown.find(x.id);
            ++(o != g_hown.end() && o->second.e.owner == erules::Owner::guest ? hers : left);
        }
        Log("[enemy] single OWN id=%05X -> guest (forced; camp members left: %u; %s, %u other member(s) hers already; guest %.1f m, host %.1f m; epoch %u; "
            "its camp is not decided until it is back)",
            h->id, left, CampName(key), hers, r.d_g, r.d_h, r.e.epoch);
    }
    for (const SingleReq& q : keep) g_single_req.push_back(q);
}
// ---- round 17 (R2, enemy_menu_keep; docs/enemy-sync.md 43): the two menu runs (both roles, every tick, before the host's and the
// guest's ticks) and, on the host, her camps kept hers while her menu keep holds
void MenuTick(const TickIn& in, double now) {
    const wire::Activity la = sync::LocalActivity(nullptr, nullptr);
    const wire::Activity pa = in.net ? sync::PartnerActivity(nullptr, nullptr, nullptr) : wire::Activity::none;
    // round 17 review (finding 1, erules::ScreenSleep): our Sam asleep in the world with no menu state named and none of the
    // not-a-screen states (a cutscene, a load, the private room, death, ...) counts as a screen too: which state a vehicle's cargo
    // screen, a MULE postbox or a locker sets is not proven, so the keep does not hang on the activity code alone
    const bool asleep = in.local && sync::LocalAsleepSinceMs() > 0 && !sync::LocalAwake();
    bool screen = false;
    if (g_mk_want && in.net && asleep && la == wire::Activity::none && !InCutscene()) {
        std::uint64_t gc = 0, gr = 0;
        const bool gs_ok = game::ReadGameState(&gc, &gr);
        screen = erules::ScreenSleep(asleep, gs_ok, gc, gr);
    }
    const bool ours = g_mk_want && in.net && asleep && (wire::MenuActivity(la) || screen);
    const bool peer = g_mk_want && in.net && wire::MenuActivity(pa);
    if (peer && !g_mk_peer.on) g_mk_bs_logged.clear();  // the backstop logs once per mirror per partner menu run
    g_mk_ours.Step(ours, la, now);
    g_mk_peer.Step(peer, pa, now);
    const bool her = g_role == 1 && g_own_on && erules::MenuKeepNow(g_mk_peer.CapMs(), g_mk_peer.on, g_mk_peer.RunMs(now), g_mk_peer.SinceEndMs(now));
    if (her != g_menu_keep_her) {
        if (her) {
            ++g_mk_her_camp_runs;
            Log("[enemy] menu keep (host): her %s: her camps stay hers (n=%u members; no silence, range, unrealized or proximity back, no take; up to %.0f s "
                "and 6 s after)", wire::ActivityName(g_mk_peer.act), GuestOwnedCount(), g_mk_peer.CapMs() / 1000.0);
        } else {
            Log("[enemy] menu keep (host): her camps: the ordinary rules again (%s; n=%u members hers)",
                !g_own_on || g_role != 1 ? "ownership off" : g_mk_peer.on ? "the cap" : "her menu closed and its 6 s tail ended", GuestOwnedCount());
        }
        g_menu_keep_her = her;
    }
}
void MenuReset(double now, const char* why) {
    MenuHostEnd(now, why);
    MenuGuestEnd(now, why, true);
    g_mk_guest_end = 0;
    g_mk_ours = MenuRun{}, g_mk_peer = MenuRun{};
    g_mk_bs_logged.clear(), g_mk_tail_logged.clear();
    g_menu_keep_her = false;
}
// ---- round 45 (M11 G94): the co-op pause policy (both roles, every tick; docs/enemy-sync.md 38)
void PauseTick(const TickIn& in, double now) {
    double last = 0, since = 0;
    const bool fresh = in.net && (g_role == 1 || g_role == 2) && sync::PartnerStopped(&last, &since);
    const double run = fresh && since > 0 ? now - since : -1;
    const bool keep = g_role == 1 && g_own_on && erules::PauseKeeps(fresh, run, g_pause_keep_ms);
    if (keep != g_pause_keep) {
        if (keep) {
            g_pause_keep_since = now, ++g_ps.keeps;
            Log("[enemy] pause keep on: the guest's game is stopped (%.1f s; her pause menu, map or system pause): her camps stay hers (n=%u members; no "
                "silence, range or proximity back, no take; up to %.0f s, enemy_pause_keep_s)",
                run / 1000.0, GuestOwnedCount(), g_pause_keep_ms / 1000.0);
        } else {
            const double held = now - g_pause_keep_since;
            if (held > g_ps.longest_ms) g_ps.longest_ms = held;
            if (fresh && g_own_on) ++g_ps.capped;
            Log("[enemy] pause keep over after %.1f s: %s (n=%u members hers)", held / 1000.0,
                !g_own_on ? "ownership off" : fresh ? "the cap (enemy_pause_keep_s): the ordinary rules again" : "her game runs again", GuestOwnedCount());
        }
        g_pause_keep = keep;
    }
    // the native line on the game that waits (the native-UI rule: the game's own info log, no banner)
    if (!fresh) g_pause_noted = false;
    const bool waits = g_role == 1 ? g_own_on && GuestOwnedCount() != 0 : g_mirroring.load() && g_any_frozen.load();
    if (erules::PauseNoticeDue(fresh, run, waits, g_pause_noted, now - g_pause_note_last)) {
        g_pause_noted = true, g_pause_note_last = now, ++g_ps.notices;
        const char* text = erules::PauseNoticeText(g_role);
        const bool q = nativeui::Post(text);
        Log("[enemy] pause notice %s: \"%s\" (the partner stopped %.1f s ago)", q ? "posted" : "NOT posted (the native notices are off)", text, run / 1000.0);
    }
}
// ---- round 45 (M11 G95): her camp alert on a camp the host owns (the guest, 2 Hz; docs/enemy-sync.md 38.3)
struct AlertCamp {
    erules::AlertCampIn in;
    std::vector<std::uint32_t> ids;  // her frozen mirrors' ids (the host's enemies)
};
// The camps of her world (CP camps only) as erules::AlertBlock reads them.
void AlertCamps(double now, const double* sam, std::map<std::uint64_t, AlertCamp>& out) {
    std::map<std::uintptr_t, const Mirror*> mir;
    for (const Mirror& m : g_mirrors)
        if (m.frozen && !m.own) mir[m.actor] = &m;
    for (const auto& kv : g_camp_of) {
        const CampSeen& cs = kv.second;
        if ((cs.key >> 32) != 1 || now - cs.t > 2000.0) continue;
        AlertCamp& c = out[cs.key];
        c.in.cp_phase = cs.phase;
        ++c.in.members;
        const auto mi = mir.find(kv.first);
        std::uint32_t id = 0;
        if (mi != mir.end()) {
            ++c.in.mirrors, id = mi->second->id;
            if (c.ids.size() < ewire::kAlertMax) c.ids.push_back(id);
        } else {
            for (const auto& g : g_gown)
                if (g.second.g.owned && g.second.actor == kv.first) ++c.in.hers, id = g.first;
        }
        ActorNow a;
        if (sam && id && ReadActor(kv.first, id, a) && a.have_xf) {
            const double sp[3] = {sam[0], sam[1], sam[2]};
            const double d = Dist3(a.pos, sp);
            if (c.in.her_dist_m < 0 || d < c.in.her_dist_m) c.in.her_dist_m = d;
        }
        const auto s = g_alert_sent.find(cs.key);
        c.in.since_sent_ms = s != g_alert_sent.end() ? now - s->second : 1e18;
    }
}
bool AlertSend(std::uint64_t key, const AlertCamp& c, std::uint8_t phase, bool test, double now) {
    ewire::Alert al[ewire::kAlertMax];
    unsigned n = 0;
    for (std::uint32_t id : c.ids)
        if (n < ewire::kAlertMax) al[n].key = id, al[n].phase = phase, al[n].flags = test ? ewire::kAlertTest : 0, ++n;
    if (!n) return false;
    std::uint8_t buf[ewire::kScbHeader + ewire::kAlertMax * ewire::kAlertSize];
    ewire::ScbHeader h;
    h.guids_fp = KeyGuids(), h.seq = ++g_own_seq;
    const std::size_t size = ewire::EncodeAlerts(h, al, n, buf, sizeof(buf));
    if (!size) {
        Log("[enemy] camp alert %s: the message did not encode", CampName(key));
        return false;
    }
    g_own_out.emplace_back(buf, buf + size);
    g_alert_sent[key] = now;
    ++(test ? g_as.tests : g_as.sent);
    Log("[enemy] camp alert %s -> host%s: her camp's phase %u (%s) with every member a frozen mirror of the host's (n=%u, her Sam %.1f m from it): ids %05X..",
        CampName(key), test ? " (a TEST: enemy_sync 13 1)" : "", phase, erules::PhaseText(phase), n, c.in.her_dist_m, c.ids.front());
    return true;
}
void AlertGuestTick(const TickIn& in, double now) {
    if (!g_alert_want || g_role != 2 || !g_cp_ok || g_in_section || now < g_alert_next) return;
    g_alert_next = now + 500;
    CampWalk(now);
    double sam[3] = {};
    const bool have_sam = in.local_ok && LocalPlace(in.local, sam);
    std::map<std::uint64_t, AlertCamp> camps;
    AlertCamps(now, have_sam ? sam : nullptr, camps);
    for (const auto& kv : camps) {
        if (erules::AlertBlock(kv.second.in)) continue;
        if (!scene::PeerTakesEnemyAlert()) {
            ++g_as.no_peer;
            if (!g_alert_peer_logged) {
                g_alert_peer_logged = true;
                Log("[enemy] camp alert %s not sent: the host does not take camp alerts (its build or enemy_camp_alert=0: no kCap2EnemyAlert)", CampName(kv.first));
            }
            g_alert_sent[kv.first] = now;
            continue;
        }
        AlertSend(kv.first, kv.second, kv.second.in.cp_phase, false, now);
    }
}
// The host: her ALERT (its members raised to at most Caution where they are his, realized and calmer).
void AlertHostRx(const std::vector<std::uint8_t>& m) {
    static ewire::Alert al[ewire::kAlertMax];
    ewire::ScbHeader h;
    if (g_role != 1 || !ewire::DecodeAlerts(m.data(), m.size(), h, al)) {
        ++g_as.bad;
        return;
    }
    ++g_as.rx;
    if (!g_alert_want || !g_own_ok) {
        if (!g_alert_off_logged) {
            g_alert_off_logged = true;
            Log("[enemy] camp alert from the guest dropped: %s", !g_alert_want ? "enemy_camp_alert=0" : "the ownership byte checks (RisePhase) are not ok");
        }
        return;
    }
    unsigned raised = 0, skipped = 0;
    std::uint32_t ex_id = 0;
    std::uint8_t ex_before = erules::kPhaseUnknown, ex_after = erules::kPhaseUnknown;
    std::uint64_t key = 0;
    const std::uint8_t to = erules::AlertRaiseTo(al[0].phase);
    for (unsigned i = 0; i < h.n; ++i) {
        const HostEnemy* he = nullptr;
        for (const HostEnemy& x : g_host)
            if (x.id == al[i].key) he = &x;
        if (!he) {
            ++skipped;
            continue;
        }
        if (!key) key = CampKeyOf(he->id, he->actor);
        const auto o = g_hown.find(he->id);
        const bool host_owned = o == g_hown.end() || o->second.e.owner == erules::Owner::host;
        const bool pending = o != g_hown.end() && o->second.e.pending;
        const std::uint8_t before = PhaseOf(he->actor);
        if (!erules::AlertRaises(host_owned, pending, he->now.realized, before, to) || !CallPhase(kRisePhase, he->actor, to)) {
            ++skipped;
            continue;
        }
        ++raised;
        if (!ex_id) ex_id = he->id, ex_before = before, ex_after = PhaseOf(he->actor);
    }
    g_as.raised += raised, g_as.skipped += skipped;
    Log("[enemy] camp alert from the guest%s (%s, her camp's phase %u): n=%u members, raised %u to %s%s, skipped %u (hers, in flight, unrealized, not in the host's "
        "list or already alerted)",
        (al[0].flags & ewire::kAlertTest) ? " (a TEST)" : "", key ? CampName(key) : "camp ?", al[0].phase, h.n, raised, erules::PhaseText(to), "", skipped);
    if (ex_id) Log("[enemy] camp alert: id=%05X phase %u -> %u (RisePhase, the game's own decay from here)", ex_id, ex_before, ex_after);
}

void OwnHostTick(const TickIn& in, double now, const double (&guest)[3], bool have_guest) {
    if (!g_own_on) return;
    double hs[3] = {};
    const bool have_host = in.local_ok && LocalPlace(in.local, hs);
    GuestDrain(now);  // her SEN1 / SEP1 (the enemies she owns)
    HostFollow(now, have_host ? hs : nullptr);
    // a back whose OWNACK did not come: released anyway from her newest frame
    for (auto& kv : g_hown) {
        HostRec& r = kv.second;
        if (!erules::HostBackTimedOut(r.e, now)) continue;
        ++g_os.no_owner;
        const auto it = g_tracks.find(kv.first);
        const erules::Sample* z = it != g_tracks.end() ? it->second.Newest() : nullptr;
        HostBackDone(kv.first, r, z ? z->pos : nullptr, z ? z->yaw : 0.0f, r.g_phase, "no OWNACK in 3 s: her newest frame", z ? z->state : 0);
    }
    // a save of the host's world never captures a copy we froze: everything back first. Every frozen copy counts:
    // the followers' and the returns a cutscene holds (g_pending: the host freezes no P1a mirror, so all of them are its own;
    // review rv-safety 4). (Busy is polled once a tick: a capture in the very frame a save is posted is not ruled out.)
    // (a far follower is not frozen: unrealized on the host, its AI not running, nothing of ours in its state. A save with only far
    // followers keeps her camps hers: review rv-gameplay 2, rv-correctness R4)
    bool any_frozen = !g_pending.empty();
    for (const Mirror& m : g_mirrors) any_frozen = any_frozen || (m.own && m.frozen);
    if (any_frozen && saveguard::Busy()) {
        if (!g_pending.empty()) {
            std::vector<Mirror> p;
            p.swap(g_pending);
            PublishMirrors();
            for (const Mirror& m : p) PostRelease(m, "the host's game saves (a cutscene held it)");
            Log("[enemy] own: %zu held return(s) posted at once (the host's game saves)", p.size());
        }
        HostOwnReset("the host's game saves", true, false);
        return;
    }
    MirrorLine(now);
    CarryTick(now);
    if (now < g_own_walk_next) return;
    g_own_walk_next = now + 500;
    CampWalk(now);
    g_change_times.erase(std::remove_if(g_change_times.begin(), g_change_times.end(), [&](double t) { return now - t >= 1000.0; }), g_change_times.end());
    g_refuse_times.erase(std::remove_if(g_refuse_times.begin(), g_refuse_times.end(), [&](double t) { return now - t >= 60000.0; }), g_refuse_times.end());
    const bool host_cut = InCutscene() || saveguard::Busy();  // (no take while the host's game saves either)
    const bool guard_ready = g_sam_filter && shots::MirrorGuardReady();
    double hsp[3] = {hs[0], hs[1], hs[2]};
    SingleTick(now, guest, have_guest, hsp, have_host);  // (round 24: enemy_own 3 / 4)
    CampHostTick(now, guest, have_guest, hsp, have_host, host_cut, guard_ready);
}

// ---- the guest
void GuestAck(std::uint32_t id, std::uint16_t epoch, erules::Owner owner, std::uint8_t result, std::uint8_t refusal, std::uintptr_t actor) {
    ewire::Own o = OwnOf(id, epoch, owner, static_cast<std::uint8_t>(erules::OwnReason::ack), PhaseOf(actor));
    o.result = result, o.refusal = refusal;
    ActorNow a;
    if (actor && ReadActor(actor, id, a) && a.have_xf) {
        const auto it = g_gown.find(id);
        PlaceInto(o, a.pos, YawOfXf(a.xf), it != g_gown.end() ? it->second.vel : nullptr);
    }
    OwnSend(ewire::kScbOwnAck, o);
}
void GuestTake(const ewire::Own& o, GuestRec& r, double now) {
    Mirror* m = FindMirror(o.id);
    ActorNow a;
    erules::OwnRefuse code = erules::OwnRefuse::none;
    // P1c: a member of a camp the host takes that is no mirror here (P1a never entered it: not realized on the host, the host's Sam
    // far) already runs in her world: taken as it stands (nothing unfrozen) when it is realized, alive, free and shown here
    const std::uintptr_t loose = (!m || !m->frozen) ? LocalActor(o.id) : 0;
    if (loose) {
        if (!ReadActor(loose, o.id, a) || !a.realized) code = erules::OwnRefuse::not_realized;
        else if (a.dead) code = erules::OwnRefuse::dead;
        else if (a.held) code = erules::OwnRefuse::held;  // a game sequence holds it here
        else if (a.hidden_or_asleep) code = erules::OwnRefuse::hidden;
        else if (g_holding || InCutscene()) code = erules::OwnRefuse::cutscene;
        else if (OwnedHereCount() >= erules::kMaxGuestOwnedMembers) code = erules::OwnRefuse::cap;
    } else if (!m || !m->frozen) code = erules::OwnRefuse::not_mirror;
    else if (!ReadActor(m->actor, o.id, a) || !a.realized || a.entity != m->entity) code = erules::OwnRefuse::not_realized;
    else if (a.dead) code = erules::OwnRefuse::dead;
    else if (!a.held) code = erules::OwnRefuse::held;  // bit 14 not ours any more: a game sequence has it
    // round 29 T2 review: seated in her truck (T1 hidden and asleep, or T2 shown with its capsule out of the world): refused until its
    // verdict ends here (moved out of the truck, shown, its capsule back), as a hidden one (its camp's takes skip it 15 s)
    else if (g_seat_hid.count(o.id)) code = erules::OwnRefuse::hidden;
    else if (g_holding || InCutscene()) code = erules::OwnRefuse::cutscene;
    else if (OwnedHereCount() >= erules::kMaxGuestOwnedMembers) code = erules::OwnRefuse::cap;
    // (her camp alerted: taken all the same; its push makes it join her camp's fight here, logged below. Refusing would keep
    // every MULE of a camp that once saw her the host's until that camp calms: run 20261124-151942)
    if (code != erules::OwnRefuse::none) {
        r.g.owned = false;
        ++g_os.refused_here;
        GuestAck(o.id, o.epoch, erules::Owner::host, ewire::kOwnRefused, static_cast<std::uint8_t>(code), m ? m->actor : 0);
        Log("[enemy] OWN id=%05X refused here (epoch %u): %s", o.id, o.epoch, erules::OwnRefuseText(static_cast<std::uint8_t>(code)));
        return;
    }
    const std::uintptr_t actor = loose ? loose : m->actor;
    // the host's place and phase: a mirror only (it stood frozen at the host's frames). A loose one already runs in her world: as it
    // stands, its phase hers (review rv-correctness B1)
    double err = 0;
    if (!loose && (o.flags & ewire::kOwnHasPlace)) {
        const double p[3] = {o.pos[0], o.pos[1], o.pos[2]};
        err = Dist3(p, a.pos);
        if (err > erules::kBandStillM) ActorXf(actor, kActorTeleport, XfFromYaw(a.xf, p, o.yaw));
    }
    // round 25: her take hooks (the D3 lines, C1 before the SetPhase; K1 / T1 after the unfreeze). "alone": no other member of its
    // camp is hers here (her game does not know the host's single). Round 26 (the levers on in real games): and a forced take (the
    // host's enemy_own), so the first member of an ordinary camp take (proximity) is never "alone"; and the only forced take of
    // its OWN batch, so the first member of a forced whole-camp take (enemy_own .. 2, R1's camp verdict) is not either
    CampView cv_before;
    const bool forced = o.reason == static_cast<std::uint8_t>(erules::OwnReason::forced);
    const bool camp_read = forced && CampViewOf(o.id, &cv_before);
    const bool alone = eprobe::TakeAlone(forced, camp_read, cv_before.owned, g_drain_forced);
    r.alone = alone;
    ecombat::TakeBefore(o.id, actor, alone);
    // (calm there: SetPhase, exact)
    const std::uint8_t ph_before = PhaseOf(actor);
    if (!loose && o.phase <= erules::kPhaseMax && ph_before != erules::kPhaseUnknown && ph_before != o.phase) CallPhase(kSetPhase, actor, o.phase);
    // released here: her AI runs it from now (her hits on it are real)
    const std::uint32_t ea4_before = U32(actor + kMuleSeq);
    Mirror mm;
    if (!loose) {
        TakeMirrorOut(o.id, &mm);
        UnfreezeCopy(o.id, actor, mm.bit13_pre);
    }
    const std::uint32_t ea4_after = U32(actor + kMuleSeq);
    r.g.owned = true;
    r.actor = actor, r.entity = a.entity, r.t_taken = now;
    r.have_base = false, r.damaged = false, r.last_t = -1e18, r.have_pos = false;
    r.vel[0] = r.vel[1] = r.vel[2] = 0;
    g_tracks.erase(o.id), g_prx.erase(o.id);
    PublishOwned();
    ++g_os.taken_here;
    g_gsen_next = 0;  // her SEN1 for it at once
    GuestAck(o.id, o.epoch, erules::Owner::guest, ewire::kOwnTaken, 0, actor);
    Log("[enemy] OWN id=%05X taken here (epoch %u; err %.2f m; phase %u->%u; her camp %u; ea4 0x%X->0x%X; weapon268 %d%s)", o.id, o.epoch, err, ph_before,
        PhaseOf(actor), CampPhaseOf(actor), ea4_before, ea4_after, a.entity ? static_cast<int>(WeaponFlag(a.entity)) : -1, loose ? "; no mirror here: it ran here already" : "");
    ecombat::TakeAfter(o.id, actor, a.entity, alone);
}
// Her copy frozen again (a P1a mirror from now: the host's frames drive it; its lease's silence clock starts now).
bool GuestRefreeze(std::uint32_t id, GuestRec& r, double now, std::uint32_t* ea4_out, bool* realized_out, bool* dead_out = nullptr) {
    ActorNow a;
    const bool same = ReadActor(r.actor, id, a);
    bool frozen = false, b13 = false;
    std::uint32_t ea4 = same ? a.ea4 : 0;
    CaptureOffFor(id);
    const std::uint32_t st = same ? U32(r.actor + 0xEA0) : 0;
    if (same && a.realized && (a.dead || st == 3 || st == 5)) {
        // dead here (she killed it while it was hers): never frozen and posed from the host's standing frames (a corpse that
        // walks; review rv-safety 6). Left lying as her world's own corpse (nothing written). The host carries her kill onto his
        // copy (CarryOutcomeTo: dead, k 3, with lethal rounds allowed, the default; a faint with enemy_hits_lethal=0); round 47
        // (M13 D1): her corpse becomes a mirror again only once his copy is dead too (erules::HerCorpseRefused: then it is his corpse)
        Log("[enemy] OWN id=%05X dead here: not frozen again (her world's corpse; the host carries her kill onto his copy)", id);
        if (dead_out) *dead_out = true;
    } else if (same && a.realized) {
        frozen = FreezeCopy(id, r.actor, &b13, &ea4);
        if (frozen) {
            AddFollower(id, r.actor, a, b13, ea4, now, false);
            ++g_gs.on;
            Log("[enemy] mirror on id=%05X (given back to the host: frozen again here, ea4 0x%X; the host's frames from now)", id, ea4);
            ecombat::Refreeze(id, a.entity);  // round 25 T1
        }
    }
    r.g.owned = false, r.alone = false;
    ecombat::TakeEnded(id, true);  // round 25 R2: its role back, frozen or not
    g_tracks.erase(id), g_prx.erase(id);
    if (ea4_out) *ea4_out = ea4;
    if (realized_out) *realized_out = same && a.realized;
    return frozen;
}
void GuestGiveBack(const ewire::Own& o, GuestRec& r, double now) {
    std::uint32_t ea4 = 0;
    bool realized = false, dead = false;
    const bool frozen = GuestRefreeze(o.id, r, now, &ea4, &realized, &dead);
    PublishOwned();
    ++g_os.given_here;
    std::uint8_t refusal = 0;
    if (realized && !frozen && !dead) refusal = static_cast<std::uint8_t>(erules::OwnRefuse::fault), ++g_os.two_thinking;
    GuestAck(o.id, o.epoch, erules::Owner::host, ewire::kOwnReleased, refusal, r.actor);
    Log("[enemy] OWN id=%05X given back here (epoch %u; %s ea4 0x%X)", o.id, o.epoch,
        frozen ? "frozen" : dead ? "dead here: left lying, not frozen;" : realized ? "the freeze did NOT take (it runs here until P1a's next entry):" : "not realized here:",
        ea4);
}
// A reset on the guest: `refreeze` (the link and mirroring stay: a new generation) her copies are frozen again as P1a mirrors;
// else (the link, the gate, a world) she is solo again: they keep running in her world. `world_gone` (round 26): that world's
// actors are gone or going (R2's role is then never written back: an address can repeat after a load).
void GuestOwnReset(const char* why, bool refreeze, double now, bool world_gone = false) {
    unsigned n = 0;
    for (auto& kv : g_gown) {
        if (!kv.second.g.owned) continue;
        ++n;
        if (refreeze) GuestRefreeze(kv.first, kv.second, now, nullptr, nullptr);
        else ecombat::TakeEnded(kv.first, false, world_gone);  // round 25 R2: left running here: its own role back (not when the world is gone)
    }
    g_gown.clear();
    PublishOwned();
    if (n || refreeze) ++g_os.resets, Log("[enemy] own reset (%s): every enemy is the host's (gen %u; %u were the guest's%s)", why, g_own_gen, n,
                                         n ? refreeze ? ", frozen again here" : ", left running here (solo)" : "");
}
void GuestOwnMsg(const ewire::Own& o, double now) {
    if (erules::GenNewer(o.gen, g_own_gen)) {
        g_own_gen = o.gen;
        GuestOwnReset("a newer generation", true, now);
    } else if (o.gen != g_own_gen) {
        ++g_os.stale;
        return;
    }
    GuestRec& r = g_gown[o.id];
    switch (erules::GuestOnOwn(r.g, o.epoch, o.owner == 2 ? erules::Owner::guest : erules::Owner::host)) {
        case erules::GuestAct::ignore: ++g_os.stale; return;
        case erules::GuestAct::ack_taken: GuestAck(o.id, o.epoch, erules::Owner::guest, ewire::kOwnTaken, 0, r.actor); return;
        case erules::GuestAct::ack_released: GuestAck(o.id, o.epoch, erules::Owner::host, ewire::kOwnReleased, 0, r.actor); return;
        case erules::GuestAct::take: GuestTake(o, r, now); return;
        case erules::GuestAct::release: GuestGiveBack(o, r, now); return;
    }
}
void OwnGuestTick(const TickIn& in, double now) {
    if (!g_own_on) return;
    CampWalk(now);
    // the owned ones: what they are now
    if (now >= g_gwalk_next) {
        g_gwalk_next = now + 500;
        double body[3] = {};
        const bool have_body = in.body && LocalPlace(in.body, body);
        std::vector<erules::PoseCand> pc;
        unsigned ns = 0;
        bool entities_changed = false;
        for (auto& kv : g_gown) {
            GuestRec& r = kv.second;
            if (!r.g.owned) continue;
            ActorNow a;
            if (!ReadActor(r.actor, kv.first, a)) continue;
            if (a.realized && a.entity != r.entity) r.entity = a.entity, entities_changed = true;
            if (a.realized) NoteVitals(a.entity, r.have_base, r.base_h, r.base_s, r.damaged);
            if (g_ecfg.enemy_mirror_vehicle && now >= r.veh_next) {
                // round 23 B: every 1 s (her SEN1's kInVehicle: the host gives the member back while it is seated)
                r.veh_next = now + erules::kVehicleCheckMs;
                std::uint32_t e20 = erules::kVehicleIdNone;
                std::int32_t seat = -1;
                const erules::VehTest was = r.veh;
                r.veh = a.realized ? VehicleOf(kv.first, r.actor, a.entity, &e20, &seat) : erules::VehTest::none;
                if (r.veh != was) NoteVehicle(kv.first, "her owned", was, r.veh, e20, seat);
            }
            if (const std::uint8_t ph = PhaseOf(r.actor); ph != r.last_phase) {
                if (r.last_phase != 0xFF)
                    Log("[enemy] owned id=%05X phase %u -> %u (%s; its camp %u; weapon268 %d)", kv.first, r.last_phase, ph, erules::PhaseText(ph), CampPhaseOf(r.actor),
                        a.realized ? static_cast<int>(WeaponFlag(a.entity)) : -1);
                r.last_phase = ph;
            }
            if (a.realized && ns < erules::KeySet::kCap) g_shooter_keys[ns] = a.entity, g_shooter_vals[ns] = kv.first, ++ns;
            const bool down = a.dead || erules::OutcomeOf(U32(r.actor + 0xEA0), a.ea4) != erules::Defeat::none;
            pc.push_back(erules::PoseCand{kv.first, have_body && a.have_xf ? Dist3(a.pos, body) : -1, a.realized, down});
        }
        if (entities_changed) PublishOwned();
        shots::SetEnemyShooters(g_shooter_keys, g_shooter_vals, ns);
        UpdateCaptureSlots(pc.data(), static_cast<unsigned>(pc.size()), [](std::uint32_t id) -> std::uintptr_t {
            const auto it = g_gown.find(id);
            ActorNow a;
            return it != g_gown.end() && it->second.g.owned && ReadActor(it->second.actor, id, a) && a.realized ? mem::Q(a.entity + 0xB8) : 0;
        });
    }
    SendCaptures(now);
    // SEN1 for every owned one at 10 Hz (her frames: the host's follower and its ownership rules)
    if (now < g_gsen_next) return;
    g_gsen_next = now + 100;
    static ewire::EnemyFrame f;
    f.n = 0;
    f.flags = static_cast<std::uint16_t>(ewire::kFromGuest | (InCutscene() ? ewire::kSenderCutscene : 0));
    f.seq = ++g_gsen_seq;
    f.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now) & 0xFFFFFFFFull);
    f.gen_tag = g_own_gen;
    for (auto& kv : g_gown) {
        GuestRec& r = kv.second;
        if (!r.g.owned || f.n >= ewire::kSenMax) continue;
        ActorNow a;
        const bool same = ReadActor(r.actor, kv.first, a);
        if (same && a.have_xf) {
            if (r.last_t > -1e17 && now - r.last_t > 20 && now - r.last_t < 3000) {
                const double dt = (now - r.last_t) / 1000.0;
                for (int k = 0; k < 3; ++k) r.vel[k] = static_cast<float>((a.pos[k] - r.last_pos[k]) / dt);
            }
            std::memcpy(r.last_pos, a.pos, sizeof(r.last_pos));
            r.last_t = now, r.have_pos = true;
        }
        if (!r.have_pos) continue;
        ewire::Enemy& e = f.e[f.n];
        e = ewire::Enemy{};
        e.actor_id = kv.first;
        e.owner_epoch = static_cast<std::uint8_t>(r.g.epoch & 0xFF);
        e.state = static_cast<std::uint8_t>((same && a.realized ? ewire::kRealized : 0) | (same && a.dead ? ewire::kDead : 0) |
                                            (same && a.hidden_or_asleep ? ewire::kHidden : 0) | (same && a.held ? ewire::kSeqHeld : 0) |
                                            (g_pslots.SlotOf(kv.first) >= 0 ? ewire::kPosed : 0) |
                                            // her copy's outcome (dead or down: the host keeps it hers, never back by proximity)
                                            (same ? ewire::DefeatBits(static_cast<std::uint8_t>(erules::OutcomeOf(U32(r.actor + 0xEA0), a.ea4))) : 0));
        e.phase = same ? PhaseOf(r.actor) : erules::kPhaseUnknown;
        const double sp = std::sqrt(static_cast<double>(r.vel[0]) * r.vel[0] + static_cast<double>(r.vel[1]) * r.vel[1]);
        e.flags = static_cast<std::uint8_t>(ewire::kOwnerGuest | (sp > 0.2 ? ewire::kMoving : 0) | (r.damaged ? ewire::kDamaged : 0) |
                                            (r.veh != erules::VehTest::none ? ewire::kInVehicle : 0));
        for (int k = 0; k < 3; ++k) e.pos[k] = r.last_pos[k], e.vel[k] = r.vel[k];
        e.yaw = same && a.have_xf ? YawOfXf(a.xf) : 0.0f;
        ++f.n;
    }
    if (!f.n) return;
    std::uint8_t buf[ewire::kSenMaxSize];
    const std::size_t size = ewire::EncodeEnemies(f, buf, sizeof(buf));
    if (size && link::SendCombatFrame(buf, size)) ++g_os.sen_out;
}

// ---- the peer's frames under P1b's rules (GuestDrain)
bool AcceptPeerFrame(const ewire::EnemyFrame& f) {
    if (g_role == 1) {
        // the host takes only her frames (her owned enemies), this generation
        if (!(f.flags & ewire::kFromGuest) || !g_own_on) return false;
        g_guest_cut = (f.flags & ewire::kSenderCutscene) != 0;
        if (f.gen_tag != g_own_gen) {
            ++g_os.stale;
            return false;
        }
        return true;
    }
    if (f.flags & ewire::kFromGuest) return false;
    // the guest: a newer host generation resets her table (her copies frozen again)
    if (g_own_on && erules::GenNewer(f.gen_tag, g_own_gen)) {
        g_own_gen = f.gen_tag;
        GuestOwnReset("a newer generation (SEN1)", true, g_tnow);
    } else if (!g_own_on && f.gen_tag) {
        g_own_gen = f.gen_tag;
    }
    return true;
}
bool AcceptPeerEntry(const ewire::EnemyFrame& f, const ewire::Enemy& e, double now) {
    if (g_role == 1) {
        const auto it = g_hown.find(e.actor_id);
        if (it == g_hown.end() || it->second.e.owner != erules::Owner::guest || !(e.flags & ewire::kOwnerGuest) ||
            e.owner_epoch != static_cast<std::uint8_t>(it->second.e.epoch & 0xFF)) {
            ++g_os.stale;
            return false;
        }
        HostRec& r = it->second;
        r.t_rx = now, r.g_phase = e.phase, r.g_state = e.state, r.g_damaged = (e.flags & ewire::kDamaged) != 0;
        return true;
    }
    (void)f;
    if (IsOwnedHere(e.actor_id)) {
        ++g_os.stale;  // the host's frame of one she owns (in flight across the hand-over)
        return false;
    }
    return true;
}
bool AcceptPeerPose(std::uint32_t id) {
    if (g_role == 1) {
        const auto it = g_hown.find(id);
        return it != g_hown.end() && it->second.e.owner == erules::Owner::guest;
    }
    return !IsOwnedHere(id);
}

// ---- the SCB1 ownership messages (game thread)
void OwnDrain(double now) {
    if (!ecombat::DrainsCombat()) {
        // ecombat is not draining the reliable channel: the ownership messages are taken here, the rest dropped
        std::uint8_t buf[1100];
        std::size_t n = 0;
        std::uint32_t gen = 0;
        while (link::PopCombat(buf, sizeof(buf), n, gen)) {
            if (!link::RxCurrent(gen) || n < 5) continue;
            if (buf[4] == ewire::kScbOwn || buf[4] == ewire::kScbOwnAck || buf[4] == ewire::kScbOwnReset || buf[4] == ewire::kScbIdMap || buf[4] == ewire::kScbCorpse ||
                buf[4] == ewire::kScbAlert)
                g_own_in.emplace_back(buf, buf + n);
        }
    }
    if (g_own_in.empty()) return;
    std::vector<std::vector<std::uint8_t>> in;
    in.swap(g_own_in);
    static ewire::Own os[ewire::kOwnMax];
    // round 26: the forced takes to her in this batch (a forced whole-camp take is one OWN per member, sent in one host tick: none of
    // them counts as a single take, eprobe::TakeAlone)
    g_drain_forced = 0;
    if (g_role == 2 && g_own_on)
        for (const auto& m : in) {
            ewire::ScbHeader h;
            if (!ewire::DecodeScbHeader(m.data(), m.size(), h) || h.type != ewire::kScbOwn || !ewire::DecodeOwns(m.data(), m.size(), h, os)) continue;
            for (unsigned i = 0; i < h.n; ++i)
                if (os[i].owner == 2 && os[i].reason == static_cast<std::uint8_t>(erules::OwnReason::forced)) ++g_drain_forced;
        }
    for (const auto& m : in) {
        ewire::ScbHeader h;
        // round 45 (G87): the host's id table carries the host's print (before the guest adopted it): taken before the world check
        if (ewire::DecodeScbHeader(m.data(), m.size(), h) && h.type == ewire::kScbIdMap) {
            IdtGuestRx(m, now);
            continue;
        }
        if (!ewire::DecodeScbHeader(m.data(), m.size(), h) || (KeyGuids() && h.guids_fp != KeyGuids())) {
            ++g_os.stale;
            continue;
        }
        if (h.type == ewire::kScbCorpse) {  // round 45 (M11 G90): the host's corpses (whatever the ownership)
            CorpseGuestRx(m, now);
            continue;
        }
        if (h.type == ewire::kScbAlert) {  // round 45 (M11 G95): her camp alert (whatever the ownership)
            AlertHostRx(m);
            continue;
        }
        if (h.type == ewire::kScbOwnReset) {
            std::uint32_t gen = 0;
            if (g_role == 2 && ewire::DecodeOwnReset(m.data(), m.size(), h, &gen) && erules::GenNewer(gen, g_own_gen)) {
                g_own_gen = gen;
                GuestOwnReset("the host's reset", true, now);
            }
            continue;
        }
        if (!g_own_on || !ewire::DecodeOwns(m.data(), m.size(), h, os)) {
            ++g_os.stale;
            continue;
        }
        for (unsigned i = 0; i < h.n; ++i) {
            if (h.type == ewire::kScbOwn && g_role == 2) GuestOwnMsg(os[i], now);
            else if (h.type == ewire::kScbOwnAck && g_role == 1 && os[i].gen == g_own_gen) HostAck(os[i], now);
            else ++g_os.stale;
        }
    }
    g_drain_forced = 0;
}

// A reset of the whole table (a world or the link changed, the gate, the switch, a fault): the host's copies released (placed at
// her newest frames unless that world is gone), the guest's left running (solo) or frozen again (`refreeze`: mirroring stays);
// `announce`: OWNRESET to the guest (the link stays).
void OwnHardReset(const char* why, bool world_gone, bool announce, bool refreeze) {
    if (!g_hown.empty() || (g_role == 1 && g_own_on)) HostOwnReset(why, announce, world_gone);
    if (!g_gown.empty() || (g_role == 2 && g_own_on)) GuestOwnReset(why, refreeze && !world_gone, g_tnow, world_gone);
    if (g_role == 2) HostResetPoses();  // her captures
    g_hown.clear(), g_gown.clear();
    PublishOwned();
    g_own_in.clear();
    if (!announce) g_own_out.clear();
    g_change_times.clear(), g_refuse_times.clear();
    g_guest_cut = false;
    g_own_on = false;
}

void OwnLine(double now, bool force) {
    if (!force && (!g_own_on || now < g_own_log_next)) return;
    g_own_log_next = now + 5000;
    char ids[160] = {};
    std::size_t at = 0;
    unsigned here = 0, pending = 0;
    if (g_role == 2) {
        for (const auto& kv : g_gown)
            if (kv.second.g.owned) {
                ++here;
                if (at + 8 < sizeof(ids)) at += static_cast<std::size_t>(std::snprintf(ids + at, sizeof(ids) - at, "%s%05X", at ? " " : "", kv.first));
            }
    } else {
        here = static_cast<unsigned>(g_host.size()) - (std::min)(static_cast<unsigned>(g_host.size()), GuestOwnedCount());
        for (const auto& kv : g_hown)
            if (kv.second.e.owner == erules::Owner::guest && at + 8 < sizeof(ids))
                at += static_cast<std::size_t>(std::snprintf(ids + at, sizeof(ids) - at, "%s%05X", at ? " " : "", kv.first));
    }
    for (const auto& kv : g_hown) pending += kv.second.e.pending ? 1u : 0u;
    static unsigned sen_logged = 0;
    const double sen = (g_os.sen_out - sen_logged) / 5.0;
    sen_logged = g_os.sen_out;
    Log("[enemy] owned here: n=%u (ids %s); guest-owned n=%u (%s); pending %u; no-owner>1s %u; two-thinking %u; SEN1 out %.1f/s; changes: take %u back %u forced %u "
        "refused %u; here: taken %u given back %u refused %u; stale %u; owned hits on our Sam %u",
        here, g_role == 2 && at ? ids : "-", g_role == 1 ? GuestOwnedCount() : here, g_role == 1 && at ? ids : "-", pending, g_os.no_owner, g_os.two_thinking, sen,
        g_os.takes, g_os.backs, g_os.forced, g_os.refused, g_os.taken_here, g_os.given_here, g_os.refused_here, g_os.stale, g_owned_hits.load());
}

// The ownership byte checks. own false (round 27 run 2, enemy_owner=0): the same sites only for the camp walk the L1 probe's re-calm
// runs on demand (CampWalkNow): g_cp_ok, ownership stays off.
bool OwnChecks(bool own = true) {
    struct S {
        std::uintptr_t va;
        const char* sig;
        const char* name;
        bool cp;
    };
    // clang-format off
    const S sites[] = {
        {kSetPhase,        "3B 91 10 01 00 00 74 0A C7 81 18 01 00 00 00 00 80 3F 8D 42 FD 89 91 10 01 00 00 83 F8 02 77 0A", "SetPhase", false},
        {kRisePhase,       "8B 81 10 01 00 00 3B D0 44 8B C0 44 0F 4F C2 44 3B C0 74 0A C7 81 18 01 00 00 00 00 80 3F", "RisePhase", false},
        {kGetPhaseRead,    "48 8B 43 30 48 8B 48 58 48 85 C9 74 08 8B 91 10 01 00 00 EB 05 BA FF 00 00 00", "GetPhase's read of +0x110", false},
        {kCampLookup,      "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 99 E0 00 00 00 48 8B FA 48 63 81 D8 00 00 00", "the camp lookup (+0xD8 / +0xE0)", true},
        {kCampPhaseSite,   "48 8D 98 08 02 00 00 83 FF 05", "the camp phase (+0x210)", true},
        {kCampMembersSite, "48 63 86 C0 04 00 00 4C 8B B6 C8 04 00 00", "the camp members (+0x4C0 / +0x4C8)", true},
    };
    // clang-format on
    unsigned n = 0, ok = 0;
    bool main_ok = true, cp_ok = true;
    for (const S& s : sites) {
        ++n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
        } else {
            Log("[enemy] byte check FAILED: %s at 0x%llX (own)", s.name, static_cast<unsigned long long>(s.va));
            (s.cp ? cp_ok : main_ok) = false;
        }
    }
    g_cp_ok = main_ok && cp_ok;
    if (own) Log("[enemy] own byte checks: %u/%u ok%s", ok, n, !main_ok ? " (ownership off)" : !cp_ok ? " (the camp phase unknown)" : "");
    else Log("[enemy] camp byte checks (enemy_owner=0: the camp walk on demand only): %u/%u ok%s", ok, n, g_cp_ok ? "" : " (no camp walk)");
    return main_ok;
}

// ---------------------------------------------------------------- the gate and the tick
void AttackLine(const char* why) {
    unsigned seen = 0, dropped = 0;
    shots::MirrorShotCounts(&seen, &dropped);
    Log("[enemy] mirror attacks%s: shots %u (dropped %u), hits on our Sam dropped %u (seen %u), kept 0; hits on mirrors dropped %u (ours %u replays %u others %u), "
        "rcx matched %u (+-0x20 %u, -0x38 %u); bullet hits on mirrors dropped at the bullet %u (our Sam's own rounds %u, replays %u)",
        why, seen, dropped, g_att_drop.load(), g_att_seen.load(), g_tgt_drop.load(), g_tgt_ours.load(), g_tgt_replays.load(), g_tgt_others.load(), g_tgt_rcx.load(),
        g_tgt_rcx20.load(), g_tgt_rcx38.load(), shots::MirrorBulletDrops(), shots::MirrorBulletDropsOurs(), shots::MirrorBulletDropsReplays());
}

std::uint8_t OurParts() {
    // round 34 review: F3 drops the parts too, so the partner reads "off on the partner" and both games go off together
    if (!g_want || !g_p1_ok || !g_switch || g_stopped || g_section_off) return 0;
    std::uint8_t p = shotw::kPartMirror;
    // P1b: ownership (enemy_owner, its byte checks, enemy_sync 8; the host also needs the save reads: no save captures a copy it froze)
    if (g_own_want && g_own_ok && g_own_switch && (g_role != 1 || saveguard::ReadsOk())) p |= shotw::kPartCamp;  // (P1c: per camp. Never kPartOwn: a v0.33 host would run P1b against us; review rv-correctness R1)
    return p;
}

void Stop(const char* step) {
    l1probe::ReleaseBeforeFree("enemy sync stopped");  // round 27 M1 (C1)
    etarget::Stop("enemy sync stopped");             // round 27 M2 / M3: the partner stimulus released, the pick and redirects off
    g_stopped = true;
    Log("[enemy] FAULT in %s: enemy sync stopped", step);
    UnhideDead(true, "a fault");
    UnhideHostHidden(true, "a fault", 0);  // (review r20 enemy 1: Tick never reaches GuestTick again)
    UnhideNotHolding(true, "a fault", 0);  // round 23 review: the not-holding copies too (GuestTick's retry never runs again)
    SeatShowAll("a fault", 0);             // round 28 T1
    g_nothold_n.clear();
    DownResume("a fault");  // round 23 C
    g_peer_down = g_our_down = 0;
    shots::SetPlayerDown(0);
    OwnHardReset("a fault", false, false, false);
    ReleaseAll("fault");
    RestoreFar("fault");
    HostReset();
    g_mirroring = false;
    shots::SetEnemyShots(0);
    shots::SetEnemyBeacon(0, 0, 0, 0, 0);
}

// ---- round 23 C (enemy_down_hold; docs/enemy-sync.md 14.9): a player down (death or KnotSpace). Ours read from the game state
// (GameOver or KnotSpace; a faint never counts), latched (back after 1 s of not down), told to the partner in our SEH1 beacon
// (byte 22: only to a partner that advertises kPartRestrain). The partner's from its beacon, or the enemy_sync 9 fake (hidden runs).
// "host Sam" / "guest Fragile" with the launcher's default picks: the role word, then that player's
// character (either role may be Sam or Fragile). Two rotating buffers: a log line may name both.
const char* WhoWord(bool host, bool ours) {
    static thread_local char buf[2][40];
    static thread_local unsigned n = 0;
    char* b = buf[n++ & 1u];
    std::snprintf(b, sizeof(buf[0]), "%s %s", host ? "host" : "guest", ours ? sync::OwnCharacterWord() : sync::PartnerCharacterWord(host));
    return b;
}
const char* DownWho(bool ours) {
    const int role = g_role.load();
    return WhoWord((role == 1) == ours, ours);
}
const char* DownNoun() { return g_role.load() == 1 ? "followers" : "mirrors"; }
unsigned DownHiddenNow() {
    unsigned n = static_cast<unsigned>(g_down_hid.size());
    for (const std::uint32_t id : g_down_fhid) n += g_fhid.count(id) ? 1u : 0u;
    return n;
}
// The partner back (or the hold ended): every copy we hid shown again, the held ones driven again from the next tick.
unsigned DownResume(const char* why) {
    unsigned shown = 0;
    while (!g_down_hid.empty()) shown += DownUnhideMirror(g_down_hid.begin()->first, why) ? 1u : 0u;
    for (const std::uint32_t id : g_down_fhid) {
        if (!g_fhid.count(id)) continue;
        FollowerShow(id, why);
        ++shown;
    }
    g_down_fhid.clear();
    g_down_held.clear();
    g_down_kept = false;
    return shown;
}
// A world change: that world's actors are gone (an address and id can repeat after a reload): forgotten, never touched. The hold ends
// (a partner still down is seen again from its beacon next tick: no new mirror meanwhile).
void DownForget(const char* why) {
    if (g_peer_down || !g_down_hid.empty() || !g_down_held.empty())
        Log("[enemy] down hold ended: %s (%zu held, %zu hidden forgotten)", why, g_down_held.size(), g_down_hid.size());
    g_down_hid.clear(), g_down_held.clear(), g_down_fhid.clear();
    g_peer_down = 0;
    g_down_kept = false;
}
// The announce line once the first pass under the hold has run (GuestTick / HostFollow this tick).
bool g_down_announce = false;
const char* g_down_src = "";
void DownAnnounce() {
    g_down_announce = false;
    unsigned usual = 0;
    const bool host = g_role.load() == 1;
    for (const Mirror& m : g_mirrors)
        if (m.frozen && m.own == host && !g_down_held.count(m.id) && !g_down_hid.count(m.id) && !g_down_fhid.count(m.id)) ++usual;
    Log("[enemy] %s down (%s; %s): holding %zu %s, hiding %u (%u far and standing under the usual rules; radius %.0f m; no new %s, no ownership change "
        "until back)", DownWho(false), erules::PlayerDownText(g_peer_down), g_down_src, g_down_held.size(), DownNoun(), DownHiddenNow(), usual,
        g_ecfg.enemy_down_hold_radius, host ? "take" : "mirror");
}
void DownTick(double now, bool have_peer, const shotw::Beacon& peer) {
    const int role = g_role.load();
    if (role != 1 && role != 2) {
        if (g_peer_down || g_our_down) {
            const unsigned shown = DownResume("no partner role");
            Log("[enemy] down hold ended: no co-op role (shown again %u)", shown);
        }
        g_peer_down = g_our_down = 0;
        g_our_latch.Reset();
        shots::SetPlayerDown(0);
        return;
    }
    // ours
    std::uint64_t flags = 0;
    std::uint32_t mask = 0;
    const std::uint8_t raw = game::ReadStopGates(&flags, &mask) ? erules::DownOfState(flags) : std::uint8_t{0};
    const std::uint8_t latched = g_our_latch.Step(raw, now);
    const std::uint8_t ours = g_our_fake >= 0 ? static_cast<std::uint8_t>(g_our_fake) : latched;
    // round 38 (G35): no hold code: the faint (bit 14) while this game's Sam is fainted, to a partner that takes it (kCapFaint)
    const bool fainted = (flags & erules::kGsFaint) != 0;
    const bool peer_faint_ok = scene::PeerTakesFaint();
    const std::uint8_t beacon = erules::BeaconDown(ours, fainted, peer_faint_ok);
    const std::uint8_t carried = shots::SetPlayerDown(beacon);
    const bool faint_sent = beacon == static_cast<std::uint8_t>(erules::PlayerDown::faint);
    if ((fainted && !ours) != g_our_faint) {
        g_our_faint = fainted && !ours;
        if (g_our_faint)
            Log("[enemy] our %s fainted: %s", role == 1 ? "Sam" : "Fragile",
                !peer_faint_ok ? "not in our beacon (the partner's build or faint_regroup cannot take the faint code)"
                : carried == beacon && faint_sent ? "told the partner in our beacon (code 5, no hold)"
                                                  : "not sent (the partner's build or settings cannot take it)");
        else
            Log("[enemy] our %s faint over: told the partner", role == 1 ? "Sam" : "Fragile");
    }
    if (ours != g_our_down) {
        if (ours)
            Log("[enemy] our %s down (%s%s): told the partner in our beacon%s", role == 1 ? "Sam" : "Fragile", erules::PlayerDownText(ours),
                g_our_fake >= 0 ? "; enemy_sync 9 fake" : "", carried == ours ? "" : " (not sent: the partner's build or settings cannot take it)");
        else
            // round 23 F: a cleared fake (its codes are the test ones) is no "1 s not down"
            Log("[enemy] our %s back (%s): told the partner", role == 1 ? "Sam" : "Fragile",
                g_our_down == static_cast<std::uint8_t>(erules::PlayerDown::test_down) || g_our_down == static_cast<std::uint8_t>(erules::PlayerDown::test_limbo)
                    ? "enemy_sync 9 fake cleared"
                    : "1 s not down");
        g_our_down = ours;
    }
    // a frozen copy we hid that is no frozen mirror any more (taken by a game sequence, handed over): shown again
    for (auto it = g_down_hid.begin(); it != g_down_hid.end();) {
        const Mirror* m = FindMirror(it->first);
        if (m && m->frozen) {
            ++it;
            continue;
        }
        const std::uint32_t id = it->first;
        ++it;
        DownUnhideMirror(id, "no longer a frozen mirror here");
    }
    // the partner's
    // (review: no beacon, none yet or none for 20 s, keeps the code in force: "unknown", never "back")
    const std::uint8_t pd_raw = erules::PeerDownNow(g_peer_fake, have_peer, peer.player_down, g_peer_down);
    // round 38 (G35): the partner's faint is a notice only (MULEs knock players down; the game may move the fainted one away): logged,
    // never a hold (its copies stay under the usual rules)
    const bool pf = have_peer && g_peer_fake < 0 && pd_raw == static_cast<std::uint8_t>(erules::PlayerDown::faint);
    if (pf != g_peer_faint) {
        g_peer_faint = pf;
        if (pf) Log("[enemy] %s fainted (its beacon, code 5): no hold (a faint changes nothing for the enemies; the game may move them away)", DownWho(false));
        else Log("[enemy] %s faint over (its beacon)", DownWho(false));
    }
    const std::uint8_t pd = erules::DownHolds(pd_raw) ? pd_raw : std::uint8_t{0};
    if (!have_peer && g_peer_fake < 0 && g_peer_down && !g_down_nobeacon_logged) {
        g_down_nobeacon_logged = true;
        Log("[enemy] %s down, and no beacon from the partner now: the hold kept (no beacon is no \"back\")", DownWho(false));
    } else if (have_peer) {
        g_down_nobeacon_logged = false;
    }
    const erules::DownChange ch = erules::DownStep(g_peer_down, pd);
    if (ch == erules::DownChange::none) return;
    g_down_src = g_peer_fake >= 0 ? "enemy_sync 9 fake" : have_peer ? "its beacon" : "no beacon";
    if (ch == erules::DownChange::back) {
        const unsigned held = static_cast<unsigned>(g_down_held.size());
        char why[64];
        std::snprintf(why, sizeof(why), role == 1 ? "her %s is back" : "the host's %s is back", sync::PartnerCharacterWord(role != 1));
        const unsigned shown = DownResume(why);
        g_peer_down = 0;
        g_down_announce = false;
        ++g_ds.resumed;
        if (g_ecfg.enemy_down_hold)
            Log("[enemy] %s back: resuming %u (held %u, shown again %u; down %.1f s; %s)", DownWho(false), held + shown, held, shown, (now - g_down_t0) / 1000.0,
                g_down_src);
        else
            Log("[enemy] %s back (%s; enemy_down_hold=0)", DownWho(false), g_down_src);
        return;
    }
    if (ch == erules::DownChange::down) g_down_t0 = now, ++g_ds.downs;
    g_peer_down = pd;
    if (!g_ecfg.enemy_down_hold) {
        Log("[enemy] %s down (%s; %s): enemy_down_hold=0, the old rules (its copies given back to their own game)", DownWho(false), erules::PlayerDownText(pd),
            g_down_src);
        return;
    }
    if (ch == erules::DownChange::reason) {
        Log("[enemy] %s still down, now %s (%s)", DownWho(false), erules::PlayerDownText(pd), g_down_src);
        return;
    }
    g_down_announce = true;  // logged after this tick's pass (DownAnnounce)
}

// ---- round 34 E (docs/enemy-sync.md "Sections (round 34)"): the local area each tick, the section line on each change
const char* SyncStateText(bool on) noexcept { return on ? "on" : (g_section_off || !g_switch || g_stopped) ? "off" : "waiting"; }
void SectionTick(bool on) {
    std::uint16_t a = 0;
    if (game::ReadArea(&a)) {  // false while an area change runs: the last one kept
        if (a != g_area) ++g_area_changes;
        g_area = a;
    }
    g_in_section = g_area != 0xFFFF && erules::InSection(g_area);
    if (g_in_section) std::snprintf(g_sec_tag, sizeof(g_sec_tag), " (section %s)", scene::SectionLabel(g_area));
    else g_sec_tag[0] = 0;
    const int st = on ? 1 : (g_section_off || !g_switch || g_stopped) ? 0 : 2;
    if (g_in_section) {
        if (!g_sec_logged || g_area != g_sec_logged_area || st != g_sec_logged_state) {
            Log("[enemy] section: in %s (area %d): enemy sync %s%s", scene::SectionLabel(g_area), static_cast<int>(g_area), SyncStateText(on),
                g_section_off ? " (the boss watch turned it off for this section)" : "");
            g_sec_logged = true, g_sec_logged_area = g_area, g_sec_logged_state = st;
        }
    } else if (g_sec_logged) {
        Log("[enemy] section: out of %s (now area %d): enemy sync %s", scene::SectionLabel(g_sec_logged_area), g_area == 0xFFFF ? -1 : static_cast<int>(g_area),
            SyncStateText(on));
        g_sec_logged = false, g_sec_logged_state = -1;
        g_dead_due.clear();
    }
    if (!g_stall_logged_end && g_tnow >= g_stall_until) {
        g_stall_logged_end = true;
        Log("[enemy] stall test: ended (%s)", g_role == 1 ? "SEN1 sent again" : "the silence release back");
    }
}
bool MirrorOfLive(std::uint32_t id) {
    for (const Mirror& m : g_mirrors)
        if (m.id == id && m.frozen) return ecombat::GuestDefeat(id) != static_cast<std::uint8_t>(erules::Defeat::dead);
    return false;
}
// enemy_look -12: one step (P1Tick, the guest): stop on the host's OUTCOME dead for any id fired at, or the timeout; else every
// 4.5 s (her rifle: enemy_look <id> 5 1.0, then shots 4 2 2) or 1.5 s (test HITs: enemy_hit_send <attack> 4 <id>) at the
// current target while it is a live frozen mirror, else at the nearest one (never one seated in a V3 truck)
void FireTick(double now) {
    if (g_role != 2) {
        g_fire.on = false;
        Log("[enemy] fire loop: stopped (not the guest)");
        return;
    }
    for (std::uint32_t id : g_fire.fired)
        if (ecombat::GuestDefeat(id) == static_cast<std::uint8_t>(erules::Defeat::dead)) {
            g_fire.on = false;
            Log("[enemy] fire loop: id %05X dead (the host's OUTCOME) after %.1f s, %u bursts%s", id, (now - g_fire.t0) / 1000.0, g_fire.bursts, g_sec_tag);
            return;
        }
    if (now >= g_fire.until) {
        g_fire.on = false;
        Log("[enemy] fire loop: timeout after %.0f s (%u bursts, last id %05X)%s", (now - g_fire.t0) / 1000.0, g_fire.bursts, g_fire.id, g_sec_tag);
        return;
    }
    if (now < g_fire.next) return;
    std::uint32_t id = g_fire.id && MirrorOfLive(g_fire.id) && !g_seat_hid.count(g_fire.id) ? g_fire.id : 0;
    if (!id) {
        double sp[3] = {};
        const std::uintptr_t sam = g_our_sam.load(std::memory_order_relaxed);
        WorldTransform sx{};
        const bool have = sam && ReadXf(sam, sx);
        if (have) sp[0] = sx.pos.x, sp[1] = sx.pos.y, sp[2] = sx.pos.z;
        double best = 1e18;
        for (const Mirror& m : g_mirrors) {
            if (!m.frozen || !MirrorOfLive(m.id)) continue;
            if (g_seat_hid.count(m.id)) continue;  // never one seated in a V3 truck (round 28 T1: her rounds never reach it)
            ActorNow a;
            if (!ReadActor(m.actor, m.id, a) || !a.realized || a.dead || !a.have_xf) continue;
            const double d = have ? Dist3(a.pos, sp) : 0;
            if (d < best) best = d, id = m.id;
        }
    }
    if (!id) {
        g_fire.next = now + 1000;  // none now: looked for again in 1 s
        return;
    }
    if (id != g_fire.id) Log("[enemy] fire loop: target id %05X (%s)", id, g_fire.id ? "the last one is no live mirror now" : "the nearest live mirror");
    g_fire.id = id;
    g_fire.fired.insert(id);
    ++g_fire.bursts;
    char msg[192] = {};
    bool ok = false;
    if (g_fire.attack == 0) {
        const double lv[3] = {static_cast<double>(id), 5.0, 1.0};
        ok = Look(lv, msg, sizeof(msg));
        if (ok) {
            const double sv[3] = {4, 2, 2};
            char m2[128] = {};
            ok = shots::Command(4, sv, m2, sizeof(m2));
            if (!ok) std::snprintf(msg, sizeof(msg), "shots 4 2 2: %s", m2);
        }
        g_fire.next = now + 4500;
    } else {
        const double hv[3] = {static_cast<double>(g_fire.attack), 4, static_cast<double>(id)};
        ok = ecombat::HitSend(hv, msg, sizeof(msg));
        g_fire.next = now + 1500;
    }
    if (g_fire.bursts <= 3 || g_fire.bursts % 5 == 0 || !ok)
        Log("[enemy] fire loop: burst %u at id %05X (%s): %s%s", g_fire.bursts, id, g_fire.attack ? "test HITs" : "her rifle", ok ? "" : "refused: ", msg);
}

// ---- round 45 (M11 G87): the per-GUID id table (docs/enemy-sync.md "Round 45: the per-GUID id table")
// The guest's view of the table changed (her census or the host's table): the counts and the host-only / moved ids logged on a
// change; with the table on, a mirror whose id is no longer the same GUID in both worlds is released at once.
void IdtGuestApply(const char* why) {
    if (!g_idt.HaveHost() || !g_idt.HaveHer()) return;
    const erules::IdtabStats& s = g_idt.Stats();
    if (std::memcmp(&s, &g_idt_last, sizeof(s)) != 0) {
        g_idt_last = s;
        Log("[enemy] idtab (%s): host pairs %u, hers %u: bound %u, host only %u, moved %u, collide %u (her actor of the id is another GUID: never "
            "bound), dup %u, hers only %u",
            why, s.host, s.her, s.bound, s.host_only, s.moved, s.collide, s.dup, s.her_only);
        for (int k = 0; k < 2; ++k) {
            const erules::IdBind which = k == 0 ? erules::IdBind::host_only : erules::IdBind::moved;
            std::uint32_t ids[16] = {};
            const unsigned n = g_idt.List(which, ids, 16);
            if (!n) continue;
            char line[400] = {};
            std::size_t at = 0;
            for (unsigned i = 0; i < n && i < 16 && at + 16 < sizeof(line); ++i) {
                std::uint32_t her = 0;
                g_idt.Verdict(ids[i], &her);
                at += static_cast<std::size_t>(k == 0 ? std::snprintf(line + at, sizeof(line) - at, " %05X", ids[i])
                                                      : std::snprintf(line + at, sizeof(line) - at, " %05X->%05X", ids[i], her));
            }
            Log("[enemy] idtab: %s (%u):%s%s (never bound; logged only: no marker or puppet is drawn for them)", k == 0 ? "host only" : "moved (host id->hers)", n,
                line, n > 16 ? " ..." : "");
        }
    }
    if (!IdtOn()) return;
    unsigned rel = 0;
    for (Mirror& m : g_mirrors) {
        if (!m.frozen) continue;
        const erules::IdBind b = g_idt.Verdict(m.id);
        if (b == erules::IdBind::bind) continue;
        Log("[enemy] idtab: mirror id=%05X released: %s (%s)%s", m.id, erules::IdBindText(b), why,
            g_idt.Collides(m.id) ? "; her actor of this id is ANOTHER GUID now" : "");
        if (g_idt.Collides(m.id)) g_idt_collide_ids.insert(m.id);
        g_idt_refused_ids.erase(m.id);  // its refusal from now is logged once (IdtRefuse)
        ReleaseMirror(m, "idtab: no longer the same GUID in both worlds");
        ++rel;
    }
    if (rel) {
        g_mirrors.erase(std::remove_if(g_mirrors.begin(), g_mirrors.end(), [](const Mirror& x) { return !x.frozen; }), g_mirrors.end());
        PublishMirrors();
        g_idt_released += rel;
    }
    for (const auto& kv : g_gown)
        if (kv.second.g.owned && g_idt.Verdict(kv.first) != erules::IdBind::bind)
            Log("[enemy] idtab: her owned id=%05X is no longer the same GUID in both worlds (%s): left to the ownership's own checks", kv.first,
                erules::IdBindText(g_idt.Verdict(kv.first)));
}
// Our pairs (300 ms after a walk saw the enemy ids change, else every 30 s): the host marks its table to send, the guest re-checks.
void IdtCensus(double now) {
    if (now < g_idt_next) return;
    g_idt_next = now + erules::kIdtabRecomputeMs;
    std::vector<enemy::IdGuid> v;
    std::uint32_t ids = 0, guids = 0;
    std::uint16_t count = 0;
    LARGE_INTEGER f{}, q0{}, q1{};
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&q0);
    if (!enemy::IdGuids(&v, &ids, &guids, &count)) return;
    QueryPerformanceCounter(&q1);
    const double ms = f.QuadPart ? static_cast<double>(q1.QuadPart - q0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart) : 0.0;
    ++g_idt_censuses;
    bool faked = false;
    if (g_role == 2 && g_idt_fake)
        for (enemy::IdGuid& x : v)
            if (x.id == g_idt_fake) x.guid[15] ^= 0x5A, faked = true;  // enemy_sync 10 1 (hidden runs): her GUID for it differs
    std::uint32_t h = enemy::kFnvSeed;
    for (const enemy::IdGuid& x : v) h = enemy::Fnv1a(enemy::Fnv1a(h, &x.id, 4), x.guid, 16);
    if (g_idt_have_ours && h == g_idt_ours_hash) return;
    static unsigned changes = 0;
    ++changes;
    if (changes <= 20 || changes % 20 == 0)
        Log("[enemy] idtab: %s %zu pairs with a GUID (of %u enemies; census #%u, %.1f ms)%s", g_idt_have_ours ? "our census changed:" : "our census:", v.size(), count,
            g_idt_censuses, ms, faked ? " (enemy_sync 10 1: the test's differing GUID applied to our id)" : "");
    g_idt_ours.swap(v);
    g_idt_ours_hash = h, g_idt_have_ours = true;
    if (g_role == 1) {
        g_idt_dirty = true;
    } else {
        g_idt.SetHer(g_idt_ours.data(), static_cast<unsigned>(g_idt_ours.size()));
        IdtGuestApply("her census");
    }
}
// The host: its table as IDMP packets (its print in the header and in each packet: count, guids, and its ids print in the
// classes field), on a change, a new link session, and every 30 s; queued for channel 6 (IdtFlush).
void IdtHostSend(double now) {
    if (!g_idt_have_ours || !g_fp_done) return;
    const bool new_link = g_idt_sent_gen != g_gen;
    if (!erules::IdtabSendDue(g_idt_dirty, new_link, now, g_idt_sent_ms) || !g_idt_out.empty()) return;
    const bool changed = g_idt_dirty || new_link;
    if (g_idt_dirty || !g_idt_seq) g_idt_seq = static_cast<std::uint16_t>(g_idt_seq == 0xFFFF ? 1 : g_idt_seq + 1);
    const unsigned total = static_cast<unsigned>((std::min)(g_idt_ours.size(), static_cast<std::size_t>(ewire::kIdmpTotalMax)));
    const unsigned packets = ewire::IdmpPackets(total);
    static ewire::IdmpPart p;
    for (unsigned i = 0; i < packets; ++i) {
        p = ewire::IdmpPart{};
        p.total = static_cast<std::uint16_t>(total);
        p.index = static_cast<std::uint8_t>(i), p.packets = static_cast<std::uint8_t>(packets);
        p.count = g_count, p.map_seq = g_idt_seq, p.guids = g_guids, p.classes = g_ids;
        p.n = static_cast<std::uint8_t>(ewire::IdmpPairsIn(total, i));
        for (unsigned k = 0; k < p.n; ++k) {
            const enemy::IdGuid& x = g_idt_ours[i * ewire::kIdmpMax + k];
            p.pair[k].id = x.id;
            std::memcpy(p.pair[k].guid, x.guid, 16);
        }
        std::uint8_t buf[ewire::kIdmpMaxSize];
        ewire::ScbHeader hh;
        hh.guids_fp = g_guids, hh.seq = ++g_own_seq;
        const std::size_t n = ewire::EncodeIdmp(hh, p, buf, sizeof(buf));
        if (!n) {
            Log("[enemy] idtab: the table #%u did not encode (packet %u of %u): not sent", g_idt_seq, i, packets);
            g_idt_out.clear();
            g_idt_sent_ms = now;  // tried again in 30 s
            return;
        }
        g_idt_out.emplace_back(buf, buf + n);
    }
    g_idt_dirty = false, g_idt_sent_gen = g_gen, g_idt_sent_ms = now;
    ++g_idt_maps;
    if (changed)
        Log("[enemy] idtab: sent the table #%u: %u pairs in %u packet(s) (count %u, print ids %08X guids %08X)%s", g_idt_seq, total, packets, g_count, g_ids, g_guids,
            total < g_idt_ours.size() ? " (more than 512 pairs: the rest left out, never bound there)" : "");
}
void IdtFlush() {
    while (!g_idt_out.empty() && link::SendCombat(g_idt_out.front().data(), g_idt_out.front().size())) {
        g_idt_out.erase(g_idt_out.begin());
        ++g_idt_tx;
    }
}
// The guest: one IDMP packet of the host's (OwnDrain, before the world check: it carries the host's print).
void IdtGuestRx(const std::vector<std::uint8_t>& m, double now) {
    (void)now;
    if (g_role != 2 || !g_idt_want) {
        ++g_os.stale;
        return;
    }
    ewire::ScbHeader h;
    static ewire::IdmpPart p;
    if (!ewire::DecodeIdmp(m.data(), m.size(), h, p)) {
        if (++g_idt_rx_bad <= 3) Log("[enemy] idtab: an IDMP packet did not decode (%zu B; %u bad)", m.size(), g_idt_rx_bad);
        return;
    }
    ++g_idt_rx;
    g_idt_collect.Add(p);
    if (!g_idt_collect.Complete()) return;
    if (g_idt_complete && g_idt_collect.MapSeq() == g_idt_t_seq && g_idt_collect.Guids() == g_idt_t_guids && g_idt_collect.Classes() == g_idt_t_ids &&
        g_idt_collect.Count() == g_idt_t_count)
        return;  // the same table again (the 30 s resend)
    g_idt.SetHost(g_idt_collect.Data(), g_idt_collect.Pairs());
    g_idt_t_seq = g_idt_collect.MapSeq(), g_idt_t_guids = g_idt_collect.Guids(), g_idt_t_ids = g_idt_collect.Classes(), g_idt_t_count = g_idt_collect.Count();
    g_idt_complete = true;
    Log("[enemy] idtab: the host's table #%u: %u pairs (count %u, print ids %08X guids %08X; ours ids %08X guids %08X: %s)", g_idt_t_seq, g_idt_collect.Pairs(),
        g_idt_t_count, g_idt_t_ids, g_idt_t_guids, g_ids, g_guids, g_fp_done && g_ids == g_idt_t_ids && g_guids == g_idt_t_guids ? "equal" : "differ");
    IdtGuestApply("the host's table");
}
// A world (ours) or the link changed.
void IdtReset(bool world_changed, bool link_changed, double now) {
    if (link_changed) {
        g_gen_ms = now;
        g_idt_collect.Reset();
        g_idt_complete = false;
        g_idt_out.clear();
        g_idt_peer_last = -2;
    }
    if (world_changed) {
        g_idt.ClearHer();
        g_idt_ours.clear();
        g_idt_have_ours = false, g_idt_dirty = true;
        g_idt_next = 0;
        g_idt_refused_ids.clear();
        g_idt_last = erules::IdtabStats{};
        if (g_role == 1) g_idt_out.clear();
    }
    if ((link_changed || world_changed) && g_idt_adopted) {
        g_idt_adopted = false;
        Log("[enemy] idtab: the host's print dropped (%s)", world_changed ? "our world changed" : "the link changed");
    }
}

// ---- round 45 (M11 G87): her reinforcement calls refused in her sandbox while her enemy sync is on. The script exports
// RequestMuleReinforce (0x142B2DCE0; 13 args, the 13th the out list of the ids it spawned) and RequestReinforceForEachRoute
// (0x142B2EB70; 12 args) both return at once when their first argument is 0 (the decompile: `if (param_1 != 0) { ... }`); the
// detour returns without calling them (no MULE spawned, the out list untouched) while blocked. Registered by the DSMuleManager's
// export table builder 0x142AE8880 (LEA of the name and the function, byte-checked through their RIP targets).
constexpr std::uintptr_t kReinfFn[2] = {0x142B2DCE0, 0x142B2EB70};
constexpr std::uintptr_t kReinfRegName[2] = {0x142AE8AC4, 0x142AE89D8}, kReinfRegFn[2] = {0x142AE8ACB, 0x142AE89DF};
constexpr std::uintptr_t kReinfStr[2] = {0x143DB8B70, 0x143DB8B28};
constexpr const char* kReinfSig[2] = {"4C 8B DC 49 89 73 18 49 89 7B 20 41 55 41 56 41 57 48 81 EC 40 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4",
                                      "40 57 41 57 48 81 EC 68 02 00 00 C5 78 29 8C 24 20 02 00 00 C5 78 29 AC 24 E0 01 00 00 48 8B 05"};
constexpr const char* kReinfName[2] = {"RequestMuleReinforce", "RequestReinforceForEachRoute"};
using U = std::uintptr_t;
using FnReinfMule = void (*)(U, U, U, U, U, U, U, U, U, U, U, U, U);
using FnReinfRoute = void (*)(U, U, U, U, U, U, U, U, U, U, U, U);
FnReinfMule o_reinf_mule = nullptr;
FnReinfRoute o_reinf_route = nullptr;
std::atomic<bool> g_reinf_block{false}, g_reinf_force{false};
std::atomic<unsigned> g_reinf_refused[2] = {}, g_reinf_passed[2] = {};
bool g_reinf_on = false;
unsigned g_reinf_logged = 0;
void H_ReinfMule(U a1, U a2, U a3, U a4, U a5, U a6, U a7, U a8, U a9, U a10, U a11, U a12, U a13) {
    if (g_reinf_block.load(std::memory_order_relaxed) || g_reinf_force.load(std::memory_order_relaxed)) {
        g_reinf_refused[0].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_reinf_passed[0].fetch_add(1, std::memory_order_relaxed);
    o_reinf_mule(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
}
void H_ReinfRoute(U a1, U a2, U a3, U a4, U a5, U a6, U a7, U a8, U a9, U a10, U a11, U a12) {
    if (g_reinf_block.load(std::memory_order_relaxed) || g_reinf_force.load(std::memory_order_relaxed)) {
        g_reinf_refused[1].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_reinf_passed[1].fetch_add(1, std::memory_order_relaxed);
    o_reinf_route(a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
}
bool ReinfInstall() {
    unsigned ok = 0;
    for (int k = 0; k < 2; ++k) {
        const bool code = mem::CodeMatches(A(kReinfFn[k]), kReinfSig[k]);
        const bool name = mem::RipTarget(A(kReinfRegName[k]), 3, 7) == A(kReinfStr[k]);
        const bool fn = mem::RipTarget(A(kReinfRegFn[k]), 3, 7) == A(kReinfFn[k]);
        if (code && name && fn) {
            ++ok;
            continue;
        }
        Log("[enemy] reinforce guard: byte check FAILED: %s 0x%llX (code %d, its export name %d, its export entry %d): the guard OFF", kReinfName[k],
            static_cast<unsigned long long>(kReinfFn[k]), code ? 1 : 0, name ? 1 : 0, fn ? 1 : 0);
    }
    if (ok != 2) return false;
    void* t0 = reinterpret_cast<void*>(A(kReinfFn[0]));
    void* t1 = reinterpret_cast<void*>(A(kReinfFn[1]));
    MH_STATUS st = MH_CreateHook(t0, reinterpret_cast<void*>(&H_ReinfMule), reinterpret_cast<void**>(&o_reinf_mule));
    if (st == MH_OK) st = MH_CreateHook(t1, reinterpret_cast<void*>(&H_ReinfRoute), reinterpret_cast<void**>(&o_reinf_route));
    if (st == MH_OK) st = MH_EnableHook(t0);
    if (st == MH_OK) st = MH_EnableHook(t1);
    if (st != MH_OK) {
        MH_DisableHook(t0), MH_DisableHook(t1);
        MH_RemoveHook(t0), MH_RemoveHook(t1);
        Log("[enemy] reinforce guard: the detours failed (%s): the guard OFF", MH_StatusToString(st));
        return false;
    }
    return true;
}
void ReinfLine() {
    const unsigned r = g_reinf_refused[0].load() + g_reinf_refused[1].load();
    if (r == g_reinf_logged) return;
    if (r - g_reinf_logged >= 1 && (g_reinf_logged < 20 || r / 50 != g_reinf_logged / 50))
        Log("[enemy] reinforce guard: refused %u reinforcement call(s) in her sandbox (%s %u, %s %u; passed %u / %u): her enemy sync is on, the host's world "
            "decides its enemies",
            r - g_reinf_logged, kReinfName[0], g_reinf_refused[0].load(), kReinfName[1], g_reinf_refused[1].load(), g_reinf_passed[0].load(), g_reinf_passed[1].load());
    g_reinf_logged = r;
}
// enemy_sync 10 2 (hidden runs, the guest): the detour called with a forced block and all-zero arguments (the game's own export with a
// first argument 0 returns at once, so nothing is spawned either way): refused, nothing called.
bool ReinfDevCheck(char* msg, std::size_t cap) {
    if (!g_reinf_on) return std::snprintf(msg, cap, "enemy_sync 10 2: the reinforce guard is off (%s)", g_role == 2 ? "byte checks or enemy_reinforce_guard=0" : "the guest only"), false;
    const unsigned before = g_reinf_refused[0].load() + g_reinf_refused[1].load();
    g_reinf_force.store(true);
    bool ok = true;
    __try {
        H_ReinfMule(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        H_ReinfRoute(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    g_reinf_force.store(false);
    const unsigned after = g_reinf_refused[0].load() + g_reinf_refused[1].load();
    const bool refused = ok && after == before + 2;
    if (refused) g_reinf_refused[0].fetch_sub(1), g_reinf_refused[1].fetch_sub(1);  // the check's own two: not counted as her game's calls
    Log("[enemy] reinforce guard: dev check: both exports' detours called with a forced block: %s (refused %u -> %u)%s", refused ? "refused, nothing called" : "NOT refused",
        before, after, ok ? "" : " (FAULT)");
    return std::snprintf(msg, cap, "reinforce guard: %s", refused ? "refused" : "NOT refused"), refused;
}

// enemy_sync 0 / 10: the table's state.
void IdtStatus() {
    const erules::IdtabStats& s = g_idt.Stats();
    Log("[enemy] idtab: %s (partner %s), role %s; ours %zu pairs (censuses %u); %s: table #%u %s (rx %u, bad %u; sent maps %u, packets %u); host pairs %u, hers "
        "%u: bound %u, host only %u, moved %u, collide %u, dup %u, hers only %u; refused ids %zu (collide %zu), mirrors released %u, binds %u; reinforce guard %s "
        "(refused %u / %u, passed %u / %u)",
        !g_idt_want ? "off (enemy_idtab=0)" : g_role == 1 ? (g_idt_peer_last == 1 ? "on (this game sends the table)" : "not sent") : IdtOn() ? "on" :
        g_idt_adopted ? "adopted (a section: the equal-print gate)" : "not adopted",
        g_idt_peer_last == 1 ? "takes it" : g_idt_peer_last == 0 ? "does not take it" : "not known yet", g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo",
        g_idt_ours.size(), g_idt_censuses, g_role == 1 ? "sent" : "the host's", g_role == 1 ? g_idt_seq : g_idt_t_seq,
        g_role == 1 ? "" : g_idt_complete ? "complete" : "not complete", g_idt_rx, g_idt_rx_bad, g_idt_maps, g_idt_tx, s.host, s.her, s.bound, s.host_only, s.moved,
        s.collide, s.dup, s.her_only, g_idt_refused_ids.size(), g_idt_collide_ids.size(), g_idt_released, g_idt_binds,
        g_reinf_on ? (g_reinf_block.load() ? "on, blocking now" : "on, not blocking now") : "off", g_reinf_refused[0].load(), g_reinf_refused[1].load(),
        g_reinf_passed[0].load(), g_reinf_passed[1].load());
    if (g_role == 2)
        Log("[enemy] idtab: pinned host print %08X (his world %u, in her world %u; hers now %u)%s; his world moved on %u time(s), his world counter not hers %u time(s)%s, too few bound %u time(s)%s",
            g_idt_pin_guids, g_idt_pin_host_world, g_idt_pin_world, g_world, g_idt_host_moved ? ": HIS WORLD MOVED ON WITHOUT HERS, refused until hers changes" : "",
            g_idt_moved_count, g_idt_differ_count, g_idt_worlds_differ ? " (now)" : "", g_idt_share_refused, g_idt_fake_moved ? " (enemy_sync 10 3 1: the test's moved world on)" : "");
    // every frozen mirror's verdict (the proof that none binds a differing GUID)
    unsigned n = 0, ok = 0;
    for (const Mirror& m : g_mirrors)
        if (m.frozen) ++n, ok += !IdtOn() || g_idt.Verdict(m.id) == erules::IdBind::bind ? 1u : 0u;
    if (g_role == 2) {
        if (!IdtOn()) Log("[enemy] idtab: frozen mirrors %u (the table is off: not checked)", n);
        else if (ok == n) Log("[enemy] idtab: frozen mirrors %u: every one the same GUID in both worlds", n);
        else Log("[enemy] idtab: frozen mirrors %u: %u NOT the same GUID in both worlds", n, n - ok);
    }
}

// The table's step (P1Tick, before the gate): the partner's capability, our census, the host's table, the guest's adoption.
// Returns IdtPeer (1 / 0 / -1).
int IdtTick(const TickIn& in, double now, bool have_peer, const shotw::Beacon& peer) {
    const int p = in.net && (g_role == 1 || g_role == 2) ? IdtPeer(now) : 0;
    if (p != g_idt_peer_last && g_idt_want && in.net && (g_role == 1 || g_role == 2) && p >= 0) {
        if (p == 1)
            Log("[enemy] idtab: the partner takes the per-GUID id table (kCap2EnemyIdtab): %s", g_role == 1 ? "this game sends its {actor id, GUID} pairs" :
                "a host id is bound here only when her actor of the same id has the same GUID");
        else if (!g_idt_old_logged || g_idt_peer_last != -2)
            Log("[enemy] idtab: the partner does not take the per-GUID id table (an older build, or enemy_idtab=0 there): the equal-print gate as before (keyed by "
                "the actor id alone)");
        if (p == 0) g_idt_old_logged = true;
    }
    if (p >= 0) g_idt_peer_last = p;
    if (p == 0 || !g_ready || !g_fp_done) {
        if (g_idt_adopted) {
            g_idt_adopted = false;
            Log("[enemy] idtab: the host's print dropped (%s)", p == 0 ? "the partner does not take the table" : "the world is not ready");
        }
        return p;
    }
    IdtCensus(now);
    if (g_role == 1 && p == 1) IdtHostSend(now);
    if (g_role == 1) IdtFlush();
    if (g_role == 2) {
        // round 45 review (G87 fix): the pin belongs to her world: cleared when hers changed (her follow load)
        if ((g_idt_pin_guids || g_idt_host_moved) && g_idt_pin_world != g_world) {
            Log("[enemy] idtab: her world changed (world %u -> %u): the pinned host print %08X%s cleared", g_idt_pin_world, g_world, g_idt_pin_guids,
                g_idt_host_moved ? " and the 'his world moved on' refusal" : "");
            g_idt_pin_guids = g_idt_pin_host_world = 0, g_idt_host_moved = false;
        }
        const std::uint32_t beacon_guids = have_peer ? peer.guids_fp : 0;
        std::uint32_t beacon_world = have_peer ? peer.world : 0;
        if (g_idt_fake_moved && beacon_world) beacon_world += 0x10000u;  // enemy_sync 10 3 1 (a test): as if he loaded another world
        if (!g_idt_host_moved &&
            erules::IdtabHostMoved(g_idt_pin_guids, g_idt_pin_host_world, g_idt_complete ? g_idt_t_guids : 0, beacon_guids, beacon_world)) {
            g_idt_host_moved = true;
            ++g_idt_moved_count;
            Log("[enemy] idtab: the host's world moved on without hers (adopted %08X with his world %u in her world %u; now his table %08X, beacon %08X, "
                "world %u): his print refused here until her own world changes (her follow load)",
                g_idt_pin_guids, g_idt_pin_host_world, g_idt_pin_world, g_idt_complete ? g_idt_t_guids : 0, beacon_guids, beacon_world);
        }
        // round 45 review 2: his counter and hers differ (his reload while her follow is late): not his world, pin or no pin
        const bool worlds_differ = erules::IdtabWorldsDiffer(beacon_world, g_world);
        if (worlds_differ != g_idt_worlds_differ) {
            g_idt_worlds_differ = worlds_differ;
            if (worlds_differ) ++g_idt_differ_count;
            Log("[enemy] idtab: %s (his world %u, hers %u)", worlds_differ ? "the host's world counter is not hers: his print refused here until they match" :
                "the host's world counter is hers again", beacon_world, g_world);
        }
        const erules::IdtabStats& st = g_idt.Stats();
        const bool table_ok = g_idt_complete && g_idt.HaveHer() && g_idt_t_guids != 0 && g_idt_t_guids == beacon_guids && p == 1;
        const bool adopt = !g_in_section && erules::IdtabAdopt(p == 1, g_idt_complete && g_idt.HaveHer(), g_idt_t_guids, beacon_guids, st, g_idt_adopted,
                                                               g_idt_host_moved || worlds_differ);
        // the bound share too low (her world is not his): logged once per refusal spell
        if (!g_in_section && table_ok && !g_idt_host_moved && !worlds_differ && !erules::IdtabBoundEnough(st, g_idt_adopted)) {
            if (!g_idt_share_logged) {
                g_idt_share_logged = true;
                ++g_idt_share_refused;
                Log("[enemy] idtab: the host's print NOT adopted: too few pairs bound (bound %u of host %u / hers %u; needs >= %u and %u%% of each%s): her "
                    "world is not his",
                    st.bound, st.host, st.her, erules::kIdtabAdoptMinBound, g_idt_adopted ? erules::kIdtabKeepPct : erules::kIdtabAdoptPct,
                    g_idt_adopted ? ", kept down to that" : "");
            }
        } else {
            g_idt_share_logged = false;
        }
        if (adopt != g_idt_adopted) {
            g_idt_adopted = adopt;
            if (adopt) {
                g_idt_pin_guids = g_idt_t_guids, g_idt_pin_host_world = beacon_world, g_idt_pin_world = g_world;
                Log("[enemy] idtab: adopted the host's print (count %u, ids %08X guids %08X; ours count %u ids %08X guids %08X: %s; bound %u of host %u / hers "
                    "%u; pinned to his world %u, hers %u): each host id bound only on the same GUID",
                    g_idt_t_count, g_idt_t_ids, g_idt_t_guids, g_count, g_ids, g_guids, g_ids == g_idt_t_ids && g_guids == g_idt_t_guids ? "equal" : "differ",
                    st.bound, st.host, st.her, beacon_world, g_world);
                g_idt_last = erules::IdtabStats{};
                IdtGuestApply("adopted");
            } else {
                Log("[enemy] idtab: the host's print dropped (%s)", g_in_section ? "a section: the equal-print gate there" :
                    !g_idt_complete ? "no complete table" : g_idt_host_moved ? "the host's world moved on without hers" :
                    g_idt_t_guids != beacon_guids ? "the host's beacon says another print (its world changed)" :
                    !g_idt.HaveHer() ? "her census not here" : "too few pairs bound");
            }
        }
    }
    return p;
}

void P1Tick(const TickIn& in, double now) {
    g_tnow = now;
    g_body = in.body;
    g_our_sam.store(in.local_ok ? reinterpret_cast<std::uintptr_t>(in.local) : 0, std::memory_order_relaxed);
    g_role = in.net ? in.role : 0;
    // the world: its counter, the link session, the private room
    std::uint32_t counter = 0;
    const bool ready = coop::WorldReady(&counter) && !InPrivateRoom();
    const std::uint32_t gen = LinkKey(g_role);
    if (ready != g_ready || counter != g_world || gen != g_gen) {
        const bool world_changed = counter != g_world || ready != g_ready;
        if (g_mirroring || !g_mirrors.empty()) Log("[enemy] the world or the link changed (world %u -> %u%s, link %u -> %u): every mirror released", g_world, counter,
                                                   ready ? "" : ", not ready", g_gen, gen);
        if (g_own_on || !g_hown.empty() || !g_gown.empty()) OwnHardReset(world_changed ? "a world changed" : "the link changed", world_changed, false, false);
        if (counter != g_world) {
            DownForget("the world changed");  // round 23 C
            // a new world: the old one's actors are gone (an address and id can repeat after a reload): forgotten, never touched
            // (review r20 enemy 1)
            if (!g_dead_hidden.empty() || !g_host_hid.empty() || !g_nothold.empty())
                Log("[enemy] the world changed: %zu + %zu + %zu hidden mirror(s) of the old world forgotten", g_dead_hidden.size(), g_host_hid.size(),
                    g_nothold.size());
            g_dead_hidden.clear(), g_host_hid.clear();
            g_corpse_hid.clear();  // round 45 (M11 G90): likewise
            g_nothold.clear(), g_nothold_n.clear();  // round 23 review: the not-holding ones too (never touched in the new world)
            if (!g_seat_hid.empty()) Log("[enemy] the world changed: %zu seated (V3) mirror(s) of the old world forgotten", g_seat_hid.size());
            g_seat_hid.clear();  // round 28 T1 (likewise)
            g_cap_back.clear();  // round 29 T2: their capsules too (never touched in the new world)
            g_gs.host_hidden_now = 0;
        } else {
            UnhideDead(true, world_changed ? "the world changed" : "the link changed");
            UnhideHostHidden(true, world_changed ? "the world changed" : "the link changed", now);
            UnhideNotHolding(true, world_changed ? "the world changed" : "the link changed", now);  // round 23 review
            const unsigned shown = DownResume(world_changed ? "the world changed" : "the link changed");  // round 23 C
            if (g_peer_down) Log("[enemy] down hold ended: %s (shown again %u)", world_changed ? "the world changed" : "the link changed", shown);
            g_peer_down = 0;
        }
        if (gen != g_gen) {
            if (g_peer_fake >= 0 || g_our_fake >= 0) Log("[enemy] enemy_sync 9: the fakes cleared (the link changed)");
            g_peer_fake = g_our_fake = -1;
            if (!g_corpse_fake.empty()) Log("[enemy] enemy_sync 11: %zu corpse test state(s) cleared (the link changed)", g_corpse_fake.size());
            g_corpse_fake.clear();
        }
        // round 45 (M11 G90): the corpses of the old world / link session (a new host epoch; her records and kept frames dropped)
        CorpseHostReset(world_changed ? "the world changed" : "the link changed");
        CorpseGuestForget(world_changed ? "the world changed" : "the link changed");
        ReleaseAll(world_changed ? "world" : "link");
        if (world_changed) g_far_orig.clear();  // that world's actors: nothing to put back
        else RestoreFar("link");
        HostReset();
        g_tracks.clear(), g_prx.clear(), g_clock.Reset();
        if (world_changed) g_fp_done = false, g_count = 0, g_ids = g_guids = 0, g_differ_logged = false, g_fp_retry = 0;
        IdtReset(counter != g_world || ready != g_ready, gen != g_gen, now);  // round 45 (G87)
        MenuReset(now, world_changed ? "the world changed" : "the link changed");  // round 17 (R2)
        g_ready = ready, g_world = counter, g_gen = gen;
        g_ready_ms = now;
        g_mirroring = false;
    }
    if (StarHost(g_role)) {
        std::uint32_t e = 0;
        for (unsigned k = 0; k < link::Slots(); ++k) e += link::ResyncEpoch(k);
        if (e != g_star_epoch) {
            // a guest came, came back or fell behind: the id table and the corpses again (to everybody: each keeps what is newer)
            g_star_epoch = e;
            g_gen_ms = now;
            g_idt_sent_gen = ~g_gen, g_corpse_full_next = 0;
        }
    }
    // round 23 review: the not-holding copies shown and woken again once this game is no guest (link lost: GuestTick no longer runs)
    if (g_role != 2 && !g_nothold.empty()) UnhideNotHolding(true, "no guest role", now);
    // the fingerprint, once per world (5 s after it is ready)
    if (g_ready && !g_fp_done && now - g_ready_ms >= 5000 && now >= g_next_fp_try) {
        g_next_fp_try = now + 5000;
        std::uint32_t ids = 0, guids = 0;
        std::uint16_t count = 0;
        if (enemy::Fingerprint(&ids, &guids, &count)) {
            g_fp_done = true, g_ids = ids, g_guids = guids, g_count = count;
            Log("[enemy] fingerprint (world %u): count %u, ids %08X guids %08X", g_world, count, ids, guids);
        }
    }
    const std::uint8_t parts = OurParts();
    // the gate
    const unsigned slots = StarHost(g_role) ? link::Slots() : 1;
    shotw::Beacon beat[link::kMaxGuests];
    double ages[link::kMaxGuests] = {};
    bool have[link::kMaxGuests] = {};
    for (unsigned k = 0; k < slots; ++k) ages[k] = 1e18, have[k] = shots::PeerBeacon(&beat[k], &ages[k], k);
    // round 45 (G87): the per-GUID id table first: the guest's adopted print (the host's) is the key both gates compare
    const int idt_peer = IdtTick(in, now, have[0], beat[0]);
    shots::SetEnemyBeacon(parts, KeyCount(), KeyIds(), KeyGuids(), parts ? 1 : 0, g_ready ? g_world : 0);  // round 45 review: + our world counter
    const erules::Print ours{parts, KeyCount(), KeyIds(), KeyGuids()};
    // one gate each; the enemies go out while any guest mirrors this world (two players: the partner's gate, as ever)
    erules::FpGate gates[link::kMaxGuests];
    for (unsigned k = 0; k < slots; ++k) {
        const shotw::Beacon& b = beat[k];
        gates[k] = in.net && g_ready && (g_role == 1 || g_role == 2)
                       ? erules::FingerprintGate(ours, erules::Print{b.parts, b.enemy_count, b.ids_fp, b.guids_fp}, have[k], ages[k])
                       : erules::FpGate::not_ours;
        const bool now_on = gates[k] == erules::FpGate::on;
        if (slots > 1 && now_on != g_guest_on[k])
            Log("[enemy] guest %u %s", k + 1, now_on ? "mirrors our enemies" : (std::string("does not mirror our enemies: ") + erules::FpGateText(gates[k])).c_str());
        g_guest_on[k] = now_on;
    }
    const unsigned who = erules::PickGate(gates, slots);
    const shotw::Beacon& peer = beat[who];
    const bool have_peer = have[who];
    const erules::Print theirs{peer.parts, peer.enemy_count, peer.ids_fp, peer.guids_fp};
    erules::FpGate gate = gates[who];
    // the guest: while the host takes the table (or its CAPS are not here yet), never on before her table is adopted (open world only)
    if (g_role == 2 && !g_in_section && in.net && g_ready) gate = erules::IdtabGuestGate(gate, idt_peer != 0, g_idt_adopted);
    DownTick(now, have[0], beat[0]);  // round 23 C: ours told, the partner's read (before this tick's pass)
    // round 34 H: F3 (the watchdog) turns this game's sync off for the section, until the next section edge (SectionRestore)
    const bool on = gate == erules::FpGate::on && !g_section_off;
    if (gate == erules::FpGate::differ && !g_differ_logged) {
        g_differ_logged = true;
        if (g_role == 1 && idt_peer == 1 && !g_in_section)
            Log("[enemy] fingerprints differ (ids ours %08X theirs %08X, guids ours %08X theirs %08X, count %u/%u): waiting for the guest to adopt this game's "
                "per-GUID id table (idtab)", ours.ids, theirs.ids, ours.guids, theirs.guids, ours.count, theirs.count);
        else
            Log("[enemy] fingerprints differ (ids ours %08X theirs %08X, guids ours %08X theirs %08X, count %u/%u): enemy sync off until they match (ours "
                "recomputed every 30 s)", ours.ids, theirs.ids, ours.guids, theirs.guids, ours.count, theirs.count);
    }
    // spawn timing can make the two first prints differ (review rv-safety 10): ours again every 30 s while they do, logged on change.
    // Round 45 (G87): not on the host whose guest takes the table (its first print is the key she adopts: it stays for the world)
    if (gate == erules::FpGate::differ && g_fp_done && now >= g_fp_retry && !(g_role == 1 && idt_peer == 1 && !g_in_section)) {
        if (g_fp_retry > 0) {
            std::uint32_t ids = 0, guids = 0;
            std::uint16_t count = 0;
            if (enemy::Fingerprint(&ids, &guids, &count) && (ids != g_ids || guids != g_guids || count != g_count)) {
                Log("[enemy] fingerprint recomputed (world %u): count %u, ids %08X guids %08X (was %u, %08X, %08X)", g_world, count, ids, guids, g_count, g_ids, g_guids);
                g_ids = ids, g_guids = guids, g_count = count;
                g_differ_logged = false;
            }
        }
        g_fp_retry = now + 30000;
    }
    if (on != g_mirroring) {
        g_mirroring = on;
        if (on)
            Log("[enemy] sync on (%s): count %u, fp ids %08X guids %08X (equal: key = actor id%s); freeze occupied, poses %d, radius %.0f m, shots %d",
                g_role == 1 ? "host" : "guest", KeyCount(), KeyIds(), KeyGuids(),
                IdtOn() ? (g_ids == g_idt_t_ids && g_guids == g_idt_t_guids ? "; idtab: bound only on the same GUID" : "; idtab: the host's print adopted (ours differs), bound only on the same GUID")
                : g_role == 1 && idt_peer == 1 && !g_in_section ? "; idtab: the guest binds only on the same GUID" : "",
                g_ecfg.enemy_pose_count, g_ecfg.enemy_mirror_radius, g_ecfg.enemy_shots ? 1 : 0);
        else
            Log("[enemy] sync off: %s", g_section_off ? "off for this section (the boss watch's F3)" : erules::FpGateText(gate));
        if (!on) {
            // round 23 review: not while the host's Sam is down on the guest (GuestTick keeps them frozen: DownKeep)
            if (erules::DownKeepsOff(g_ecfg.enemy_down_hold, g_peer_down, g_role == 2)) DownKeep(erules::FpGateText(gate));
            else ReleaseAll("off");
            HostReset();
        }
    } else if (!on && !g_section_off && gate != g_last_gate && g_ready && in.net) {
        Log("[enemy] sync waiting: %s", erules::FpGateText(gate));
    }
    g_last_gate = gate;
    // P1c: ownership while both beacons carry kPartCamp (and mirroring is on). This build advertises kPartCamp alone: a v0.33 partner
    // (kPartOwn alone, per-enemy P1b) sees no ownership part and runs none with us
    constexpr std::uint8_t kOwnParts = shotw::kPartCamp;
    const bool own_on = on && (parts & kOwnParts) == kOwnParts && have_peer && (peer.parts & kOwnParts) == kOwnParts;
    if (own_on != g_own_on) {
        if (own_on) {
            g_own_on = true;
            g_own_walk_next = g_hfar_next = g_gsen_next = g_gwalk_next = g_cp_next = 0;
            Log("[enemy] own on (parts ours 0x%02X theirs 0x%02X; gen %u)", parts, peer.parts, g_own_gen);
        } else {
            const char* why = !on                                   ? "mirroring off"
                              : (parts & kOwnParts) != kOwnParts       ? "off here"
                              : have_peer && (peer.parts & shotw::kPartOwn) ? "parts: the partner's build has no camp ownership"
                                                                        : "off on the partner";
            Log("[enemy] own off: %s (gen %u)", why, g_own_gen);
            OwnHardReset(why, false, on, on);
        }
    }
    if (in.net) OwnDrain(now);
    MenuTick(in, now);   // round 17 (R2): before PauseTick and the host's / guest's ticks
    if (g_mk_host_on && !(on && g_role == 1)) MenuHostEnd(now, "enemy sync off or not the host");
    PauseTick(in, now);  // round 45 (M11 G94)
    // round 45 (G87): her reinforcement calls refused while her enemy sync is on in the open world
    g_reinf_block.store(g_reinf_on && g_role == 2 && on && !g_in_section, std::memory_order_relaxed);
    if (g_reinf_on) ReinfLine();
    shots::SetEnemyShots(on && g_ecfg.enemy_shots ? (g_own_on ? shotw::kEnemyCapture | shotw::kEnemyReplay : g_role.load()) : 0);
    if (g_role == 1) {
        if (on) HostTick(in, now);
        if (on && g_md.on) {
            // issue #30: the melee diagnostic on the host (his own enemies, not frozen: the reference her mirrors are compared with)
            static std::vector<Mirror> list;
            list.clear();
            double sam[3] = {};
            if (in.local_ok && LocalPlace(in.local, sam)) {
                for (const HostEnemy& h : g_host)
                    if (h.now.realized) {
                        Mirror m;
                        m.id = h.id, m.actor = h.actor, m.entity = h.now.entity, m.frozen = true;
                        list.push_back(m);
                    }
                MeleeDiagTick(in, sam, now, list);
            }
        }
    } else if (g_role == 2) {
        GuestTick(in, now, !on, gate == erules::FpGate::differ ? "world" : "off");
        if (on) AlertGuestTick(in, now);  // round 45 (M11 G95)
    }
    if (g_down_announce) DownAnnounce();  // round 23 C (after this tick's pass)
    if (g_fire.on) FireTick(now);  // round 34 E (enemy_look -12, hidden runs)
    if (in.net) OwnFlush();
    if (in.net && g_role == 1) CorpseFlush();  // round 45 (M11 G90)
    OwnLine(now, false);
    if ((g_any_frozen.load() || g_att_drop.load() || g_tgt_drop.load() || shots::MirrorBulletDrops()) && now >= g_att_next) {
        g_att_next = now + 10000;
        AttackLine("");
    }
}
void HoldTick(double now) {
    g_cut_step = g_cut.Step(InCutscene(), now);
    g_holding = g_cut_step == 1;
    DrainPending();
}
bool HoldGuarded(double now) noexcept {
    __try {
        HoldTick(now);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool P1Guarded(const TickIn& in, double now) noexcept {
    __try {
        P1Tick(in, now);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool MirrorChecks() {
    char msg[96];
    const bool probe = Check(msg, sizeof(msg));
    unsigned n = g_n, ok = g_pass;
    struct S {
        std::uintptr_t va;
        const char* sig;
        const char* name;
        bool varb;
    };
    const S extra[] = {
        {kPlaceRealized, "40 53 56 57 48 81 EC B0 00 00 00 48 8B 05 3E EE 48 02 48 33 C4 48 89 84", "PlaceRealized", false},
        {kRePath, "40 53 48 83 EC 20 80 B9 88 10 00 00 00 48 8B D9 74 33", "the patrol re-path (variant B)", true},
    };
    bool all = probe;
    for (const S& s : extra) {
        ++n;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
            if (s.varb) g_varb_ok = true;
        } else {
            Log("[enemy] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            if (!s.varb) all = false;
        }
    }
    ++n;
    if (mem::Q(A(kMuleVt) + 0x138) == A(kVtCutsceneRel)) ++ok;
    else Log("[enemy] byte check FAILED: DSMuleGameActor vt+0x138"), all = false;
    Log("[enemy] mirror byte checks: %u/%u ok%s", ok, n, all ? "" : " (enemy sync off)");
    return all;
}
// Round 23 B: the ride fields (+0xE20 the vehicle actor id, +0x3C0 the seat) for enemy_mirror_vehicle's second test. A mismatch turns
// only that test off (the parent chain stays).
bool RideChecks() {
    const Site sites[] = {
        {kRideSeatSite, "49 8B 45 58 48 85 C0 48 8D 98 C0 03 00 00 49 0F 44 DF 74 18 83 B8 A0 0E 00 00 01", "the ride action's seat (+0x3C0, the +0xEA0 gate)"},
        {kRideIdSite, "49 8B 46 68 4C 8D B3 68 0A 00 00 48 85 C0 44 89 A3 60 0A 00 00", "the ride action's vehicle id (+0x3C0 + 0xA60 = +0xE20)"},
        {kActorVehNoneSite, "8B 05 FE 8E 05 02 48 8D 8B 28 0E 00 00 89 83 20 0E 00 00", "the MULE constructor's +0xE20 = none"},
    };
    unsigned n = 0, ok = 0;
    for (const Site& s : sites) {
        ++n;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[enemy] byte check FAILED: %s at 0x%llX (vehicle test)", s.name, static_cast<unsigned long long>(s.va));
    }
    ++n;
    std::uint32_t none = 0;
    if (mem::Rd(A(kVehIdNoneGlobal), none) && none == erules::kVehicleIdNone) ++ok;
    else Log("[enemy] byte check FAILED: the none id at 0x%llX is 0x%X, not 0x1FFFFF (vehicle test)", static_cast<unsigned long long>(kVehIdNoneGlobal), none);
    Log("[enemy] vehicle test byte checks: %u/%u ok%s", ok, n, ok == n ? "" : " (the ride-field test off; the parent chain stays)");
    return ok == n;
}

}  // namespace

// ---------------------------------------------------------------- public (P1a)
void Install(const Config& config) noexcept {
    g_ecfg = config;
    g_want = config.enemy_sync && config.enemy_freeze == 1;
    g_guard.store(config.enemy_mirror_guard);
    if (!g_want) {
        Log("[enemy] sync off (enemy_sync=%d%s)", config.enemy_sync ? 1 : 0, config.enemy_freeze == 1 ? "" : ", enemy_freeze not built");
        return;
    }
    if (!config.host_save) {
        // the guest writes the host's places into her world's actors (the drive, the far placement): only into the host-held
        // session's world, which her game never saves (coop::WorldReady is false without it)
        g_want = false;
        Log("[enemy] sync off: it needs host_save=1 (the guest's own save world is never mirrored)");
        return;
    }
    g_p1_ok = MirrorChecks();
    if (!g_p1_ok) {
        Log("[enemy] sync OFF: byte checks");
        return;
    }
    g_sam_filter = samdmg::Ensure("enemy") && samdmg::Register(&MirrorAttackerFilter, "enemy: hits from frozen mirrors");
    g_observer = samdmg::Installed() && samdmg::Observe(&MirrorHitObserver);
    g_npc_filter = npcdmg::Ensure("enemy") && npcdmg::Register(&MirrorTargetFilter, "enemy: hits on frozen mirrors (P1a: the host decides)");
    if (!g_sam_filter) Log("[enemy] the Sam damage filter is not in (%s): the guest freezes nothing (the host still sends)", samdmg::OffReason());
    if (!g_npc_filter) Log("[enemy] the NPC damage filter is not in (%s): hits on mirrors are not dropped", npcdmg::OffReason());
    // round 45 (M11 G87): the per-GUID id table (both games must take it: scene CAPS kCap2EnemyIdtab) and her reinforcement guard
    g_idt_want = config.enemy_idtab;
    Log("[enemy] idtab: %s", g_idt_want ? "on (the open world's mirrors keyed by the per-GUID id table when the partner takes it too: kCap2EnemyIdtab)"
                                        : "off (enemy_idtab=0: the equal-print gate, keyed by the actor id alone)");
    // round 45 (M11 G90, P5): the host's corpses (both games must take them: scene CAPS kCap2EnemyCorpse)
    g_corpse_want = config.enemy_corpses;
    // round 45 (M11 G100): the carried down MULEs (both games must take them: scene CAPS kCap2EnemyCarry; they ride on CORPSE)
    g_carry_want = config.enemy_corpses && config.enemy_carry;
    Log("[enemy] carried down MULEs: %s", g_carry_want ? "on (a knocked-out, asleep or tied MULE the host's Sam carries is hidden on her mirror and shown at the drop; "
                                                         "her pick-up of a host-owned mirror refused; when the partner takes them too: kCap2EnemyCarry)"
                                                       : "off (enemy_carry=0 or enemy_corpses=0)");
    Log("[enemy] corpses: %s", g_corpse_want ? "on (the host's corpses lie on her mirrors where his lie, when the partner takes them too: kCap2EnemyCorpse)"
                                             : "off (enemy_corpses=0: a dead mirror is hidden at its release, the old rule)");
    // round 45 (M11 G94 + G95): the pause keep and her camp alerts
    g_pause_keep_ms = erules::ClampPauseKeepS(config.enemy_pause_keep_s) * 1000.0;
    // round 17 (R2): the menu keep (its cap: the larger of enemy_pause_keep_s and 600 s; enemy_pause_keep_s=0 turns it off too)
    g_mk_want = config.enemy_menu_keep;
    g_mk_cap_ms = g_mk_want ? erules::MenuKeepCapMs(config.enemy_pause_keep_s) : 0.0;
    g_mk_pause_keep_s = config.enemy_pause_keep_s;
    Log("[enemy] menu keep: %s", !g_mk_want ? "off (enemy_menu_keep=0: a menu's sleeping Sam gives the frozen mirrors back, the v1.0.12 rules)"
                                 : g_mk_cap_ms <= 0 ? "off (enemy_pause_keep_s=0)"
                                                    : "on (enemy_menu_keep=1: while either player's Sam sleeps in a terminal, the cargo menu, the pause menu, the map or "
                                                      "another screen, and 6 s after (the host: 20 s while her poses arrive), the host sends from her place and her "
                                                      "frozen mirrors are kept; up to 600 s a terminal or cargo menu, enemy_pause_keep_s a pause menu or map)");
    g_alert_want = config.enemy_camp_alert;
    Log("[enemy] pause keep: %s; camp alerts: %s", g_pause_keep_ms > 0 ? "on (her camps stay hers while her game is stopped, up to enemy_pause_keep_s)" : "off (enemy_pause_keep_s=0)",
        g_alert_want ? "on (her world's alert of a host-owned camp raises the host's members to at most Caution, when the partner takes it too: kCap2EnemyAlert)"
                     : "off (enemy_camp_alert=0)");
    if (config.role == Role::guest) {
        if (!config.enemy_reinforce_guard) {
            Log("[enemy] reinforce guard: off (enemy_reinforce_guard=0)");
        } else {
            g_reinf_on = ReinfInstall();
            if (g_reinf_on)
                Log("[enemy] reinforce guard: on (2/2 byte checks ok; her RequestMuleReinforce / RequestReinforceForEachRoute calls refused in her sandbox while her "
                    "enemy sync is on in the open world)");
        }
    }
    // issue #30: the melee diagnostic's physics mover reads, and the separation of her mirrors from her Sam's body
    g_sep_key = config.enemy_mirror_separate;
    MdChecks();
    Log("[enemy] mirror separation (issue #30): %s", g_sep_key ? "ON (enemy_mirror_separate=1: a mirror's driven place is kept 0.6 m out of her Sam's body)"
                                                               : "off (enemy_mirror_separate=0)");
    Log("[enemy] sync installed: radius %.0f m, poses %d, far placement %d, shots %d (hurt %d, sound %d), guard %d", config.enemy_mirror_radius, config.enemy_pose_count,
        config.enemy_place_far ? 1 : 0, config.enemy_shots ? 1 : 0, config.enemy_shots_hurt ? 1 : 0, config.enemy_shots_sound ? 1 : 0, config.enemy_mirror_guard ? 1 : 0);
    // round 23 B: the mirror diagnostics (always), the not-holding rule, the in-vehicle test (docs/enemy-sync.md 14.8)
    g_ride_ok = config.enemy_mirror_vehicle && RideChecks();
    Log("[enemy] mirror checks (round 23 B): hold check %d (error above %.0f m after %u teleports within %.0f s: given back hidden, retried every %.0f s), vehicle "
        "test %d (every %.0f s: the parent chain%s; SEN1 kInVehicle; a seated copy on either side given back to its own game); diagnostics: the worst mirror every "
        "5 s while p95 > %.0f m, one line per id over %.0f m, the error summary every %.0f s",
        config.enemy_mirror_hold_check ? 1 : 0, erules::kNotHoldErrM, erules::kNotHoldTeleports, erules::kNotHoldWindowMs / 1000.0, erules::kNotHoldRetryMs / 1000.0,
        config.enemy_mirror_vehicle ? 1 : 0, erules::kVehicleCheckMs / 1000.0, g_ride_ok ? ", then the actor's +0xE20 / +0x3C0" : " only",
        erules::kMirrorWorstP95M, erules::kMirrorFirstFullM, erules::kMirrorSummaryMs / 1000.0);
    // P1b: ownership by proximity (enemy_owner)
    g_own_want = config.enemy_owner;
    g_camp_carry = config.enemy_owner_outcomes, g_follow_guard = config.enemy_follow_guard, g_relay_want = config.enemy_owner_hits;
    if (g_own_want) {
        g_own_ok = OwnChecks();
        if (!g_own_ok) Log("[enemy] own OFF: byte checks (P1a stays on)");
        // round 23 B (design 7.4): each camp has its own engage E and margin H (by its spread r); the text names the formulas, and each
        // camp's line ("camp ... margin H .. m", "no take ... the host .. m farther, its margin H .. m") prints the camp's own numbers
        else Log("[enemy] own installed (per camp, P1c): take within the camp's engage E = clamp(r + %.0f, %.0f, %.0f) m of her (the host the camp's margin "
                 "H = clamp(%.1f r + %.0f, %.0f, %.0f) m farther, printed per camp, and beyond %.0f m; a camp the host has not loaded: her distance only), back beyond "
                 "E + %.0f m, the host within %.0f m or H nearer (calm), forced beyond %.0f m, silence %.0f s; "
                 "at most %u hers; hold %.0f s; outcomes %d, follower guard %d, host hits relayed %d",
                 erules::kCampEngageAddM, erules::kCampEngageMinM, erules::kCampEngageMaxM, erules::kCampMarginK, erules::kCampMarginAddM, erules::kCampMarginMinM,
                 erules::kCampMarginMaxM, erules::kTakeHostMinM, erules::kCampLeftAddM, erules::kBackHostNearM, config.enemy_mirror_radius + erules::kOwnRangeSlackM,
                 erules::kOwnSilenceMs / 1000.0, erules::kMaxGuestOwnedMembers, erules::kCampHoldMs / 1000.0, g_camp_carry ? 1 : 0, g_follow_guard ? 1 : 0,
                 g_relay_want ? 1 : 0);
    } else {
        Log("[enemy] own off (enemy_owner=0)");
        OwnChecks(false);  // round 27 run 2: the CP reads for the L1 probe's re-calm (CampWalkNow); g_own_ok stays false
    }
}

void Tick(const TickIn& in, double now) noexcept {
    LogFlushLater();  // the guards' lines (worker threads only format them)
    ProbeTick(in.local, in.local_ok, now);
    if (!g_want || !g_p1_ok) return;
    g_tnow = now;
    SectionTick(g_mirroring.load());  // round 34 E: the local area, the section line on each change (any state)
    // the cutscene hold and the releases it held (also after a fault-stop)
    if (!HoldGuarded(now)) {
        if (!g_stopped) Stop("the cutscene hold");
        return;
    }
    if (g_stopped) return;
    if (!g_switch) {
        // the mirrors hidden here are shown again while the switch is off (review r20 enemy 1)
        if (!g_dead_hidden.empty()) UnhideDead(true, "off");
        if (!g_host_hid.empty()) UnhideHostHidden(true, "off", now);
        if (!g_nothold.empty()) UnhideNotHolding(true, "off", now);
        if (!g_seat_hid.empty() || !g_cap_back.empty()) SeatShowAll("off", now);  // round 28 T1 (round 29 T2: the deferred capsules)
        if (!g_down_hid.empty() || !g_down_fhid.empty()) DownResume("off");  // round 23 C
        if (!g_mirrors.empty() || g_mirroring) {
            OwnHardReset("off (enemy_sync 2)", false, true, false);
            OwnFlush();
            ReleaseAll("off");
            HostReset();
            g_mirroring = false;
            shots::SetEnemyShots(0);
        }
        RestoreFar("off");
        shots::SetEnemyBeacon(0, 0, 0, 0, 0);
        return;
    }
    if (!P1Guarded(in, now)) Stop("the tick");
}

bool TakesIdtab() noexcept { return g_idt_want; }
bool OwnedIdOf(std::uintptr_t entity, std::uint32_t* id) noexcept { return entity && g_oset.Size() && g_oset.Find(entity, id); }
bool AnyOwned() noexcept { return g_oset.Size() != 0; }
bool TakesCorpses() noexcept { return g_corpse_want; }
bool TakesCarry() noexcept { return g_carry_want; }
bool TakesAlert() noexcept { return g_alert_want; }
bool IsFrozenMirror(std::uintptr_t entity) noexcept { return g_any_frozen.load(std::memory_order_relaxed) && g_mset.Find(entity); }
bool AnyFrozen() noexcept { return g_any_frozen.load(std::memory_order_relaxed); }
bool HoldCopy(std::uint32_t id, double ms, const char* why) noexcept {
    for (const Mirror& m : g_mirrors)
        if (m.id == id && m.frozen) {
            HoldRec& h = g_hold[id];
            const bool fresh = !h.on;
            if (fresh) h.t0 = g_tnow, h.have_native = false;
            h.on = true;
            h.until = (std::max)(h.until, g_tnow + ms);
            if (fresh) Log("[enemy] restrain hold id=%05X: the copy's own animation kept (%s; up to %.1f s): no transform writes, no pose apply", id, why ? why : "?", ms / 1000.0);
            return true;
        }
    return false;
}
void ReleaseHold(std::uint32_t id, const char* why) noexcept {
    const auto it = g_hold.find(id);
    if (it == g_hold.end() || !it->second.on) return;
    it->second.on = false, it->second.end = g_tnow;
    Log("[enemy] restrain hold id=%05X released: %s (held %.1f s): the owner's frames blended back in over %.0f ms", id, why ? why : "?", (g_tnow - it->second.t0) / 1000.0,
        erules::kRestrainBlendMs);
}
bool Holding(std::uint32_t id) noexcept {
    const auto it = g_hold.find(id);
    return it != g_hold.end() && it->second.on;
}
std::uint8_t PeerDefeat(std::uint32_t id) noexcept {
    const auto it = g_tracks.find(id);
    const erules::Sample* z = it != g_tracks.end() ? it->second.Newest() : nullptr;
    return z ? ewire::SenDefeat(z->state) : 0;
}
unsigned FrozenCopies(std::uint32_t* ids, std::uintptr_t* actors, std::uintptr_t* entities, unsigned cap) noexcept {
    unsigned n = 0;
    for (const Mirror& m : g_mirrors)
        if (m.frozen && n < cap) ids[n] = m.id, actors[n] = m.actor, entities[n] = m.entity, ++n;
    return n;
}
unsigned OwnedCopies(std::uint32_t* ids, std::uintptr_t* actors, unsigned cap) noexcept {
    unsigned n = 0;
    if (g_role != 2) return 0;
    for (const auto& kv : g_gown)
        if (kv.second.g.owned && n < cap) ids[n] = kv.first, actors[n] = kv.second.actor, ++n;
    return n;
}
bool SeatedCopy(std::uint32_t id) noexcept { return g_seat_hid.count(id) != 0; }
bool GuardOn() noexcept { return g_guard.load(std::memory_order_relaxed); }
std::uintptr_t MirrorEntity(std::uint32_t actor_id) noexcept {
    for (const Mirror& m : g_mirrors)
        if (m.id == actor_id && m.frozen) return m.entity;
    return 0;
}
bool MirrorIdOf(std::uintptr_t entity, std::uint32_t* id) noexcept { return g_any_frozen.load(std::memory_order_relaxed) && g_mset.Find(entity, id); }
bool NotHoldingShooter(std::uint32_t actor_id, double (&place)[3], std::uintptr_t* entity) noexcept {
    const auto h = g_nothold.find(actor_id);
    if (h == g_nothold.end() || !g_clock.have) return false;
    const auto t = g_tracks.find(actor_id);
    float yaw = 0;
    if (t == g_tracks.end() || !t->second.At(g_clock.Render(g_tnow), place, &yaw)) return false;
    if (entity) {
        ActorNow a;
        *entity = ReadActor(h->second.actor, actor_id, a) && a.realized ? a.entity : 0;
    }
    return true;
}
std::uint32_t LinkKey(int role) noexcept { return StarHost(role) ? 1u : link::Generation(); }
bool GuestMirrors(unsigned slot) noexcept { return slot < link::kMaxGuests && g_mirroring.load() && g_guest_on[slot]; }
GateView Gate() noexcept {
    GateView g;
    g.role = g_role.load();
    g.mirroring = g_mirroring.load();
    // round 45 review (G87 fix): our own world print for every other module's "same world" check (bt_sync KILL, bt_void, odradek:
    // host-side gates on his real save), the enemy key (the host's print once the guest adopted it) only for enemy_combat / enemy_phit
    g.guids = g_fp_done ? g_guids : 0;
    g.key_guids = KeyGuids();
    g.world = g_world;
    g.gen = g_gen;
    return g;
}
unsigned NearEnemies(std::uint32_t* ids, std::uintptr_t* actors, unsigned cap) noexcept {
    unsigned n = 0;
    if (g_role != 1 || !g_mirroring) return 0;
    for (const HostEnemy& h : g_host)
        if (n < cap && h.now.realized && h.dist >= 0 && h.dist <= g_ecfg.enemy_mirror_radius) ids[n] = h.id, actors[n] = h.actor, ++n;
    return n;
}
bool MirrorOf(std::uint32_t actor_id, std::uintptr_t* actor, std::uintptr_t* entity) noexcept {
    for (const Mirror& m : g_mirrors)
        if (m.id == actor_id && m.frozen) {
            if (actor) *actor = m.actor;
            if (entity) *entity = m.entity;
            return true;
        }
    return false;
}
std::uint32_t PickedId() noexcept { return g_pick.actor && StillOurs() ? g_pick.id : 0; }
std::uint32_t LookId() noexcept { return g_look_id; }
bool PosedHere(std::uint32_t id) noexcept {
    for (const Mirror& m : g_mirrors)
        if (m.id == id && m.frozen) return m.slot >= 0;
    return false;
}
bool RenderClock(double* render_ms) noexcept {
    if (!g_clock.have) return false;
    *render_ms = g_clock.Render(g_tnow);
    return true;
}

// ---- round 34 E / H (docs/enemy-sync.md "Sections (round 34)")
bool InSectionNow() noexcept { return g_in_section; }
std::uint16_t AreaNow() noexcept { return g_area; }
std::uint32_t AreaChanges() noexcept { return g_area_changes; }
const char* SectionTag() noexcept { return g_sec_tag; }
void NoteDeadOutcome(std::uint32_t id) noexcept {
    if (g_role != 2 || !g_in_section || !MirrorOf(id, nullptr, nullptr)) return;
    if (g_dead_due.emplace(id, g_tnow).second)
        Log("[enemy] mirror id=%05X dead on the host%s: it lies dead with the host's frames, released in %.0f s (hidden and asleep here)", id, g_sec_tag,
            erules::kSectionDeadReleaseMs / 1000.0);
}
bool StallTest(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
    const int role = g_role.load();
    if (role != 1 && role != 2) return std::snprintf(msg, cap, "no co-op role"), false;
    const double s = v[0];
    if (!(s >= 0 && s <= 120)) return std::snprintf(msg, cap, "enemy_stall_test <s 0..120> (0 ends it)"), false;
    g_stall_until = s > 0 ? g_tnow + s * 1000.0 : 0;
    g_stall_logged_end = s <= 0;
    if (role == 1) Log("[enemy] stall test: SEN1 not sent for %.0f s (hidden runs)", s);
    else Log("[enemy] stall test: the mirrors' silence release held for %.0f s (hidden runs; a statue for the boss watch's B1)", s);
    return std::snprintf(msg, cap, "%s for %.0f s", role == 1 ? "no SEN1" : "silence release held", s), true;
}
unsigned MirrorAges(std::uint32_t* ids, double* age_ms, unsigned cap) noexcept {
    unsigned n = 0;
    if (g_down_kept) return 0;  // round 34 review: the round-23 down keep holds them without frames on purpose (never a B1 statue)
    for (const Mirror& m : g_mirrors) {
        if (!m.frozen || n >= cap) continue;
        if (g_down_held.count(m.id) || g_down_hid.count(m.id) || g_seat_hid.count(m.id)) continue;  // held on purpose (down hold, V3 seat)
        const auto it = g_tracks.find(m.id);
        ids[n] = m.id;
        age_ms[n] = g_tnow - (std::max)(it != g_tracks.end() ? it->second.rx_ms : -1e18, m.t_frozen);
        ++n;
    }
    return n;
}
bool ReleaseMirrorId(std::uint32_t id, const char* why) noexcept {
    for (Mirror& m : g_mirrors)
        if (m.id == id && m.frozen) {
            ReleaseMirror(m, why ? why : "the boss watch");
            g_mirrors.erase(std::remove_if(g_mirrors.begin(), g_mirrors.end(), [](const Mirror& x) { return !x.frozen; }), g_mirrors.end());
            return true;
        }
    return false;
}
void SectionLocal(std::uint32_t id, const char* why) noexcept {
    if (!g_sec_local.insert(id).second) return;
    const bool was = ReleaseMirrorId(id, why);
    Log("[enemy] section local: id %05X never entered again until the next section edge (%s%s)", id, why ? why : "?", was ? "; its mirror released" : "");
}
void SectionSyncOff(const char* why) noexcept {
    if (g_section_off) return;
    g_section_off = true;
    Log("[enemy] section sync off: %s (until the next section edge)", why ? why : "?");
}
bool SectionSyncIsOff() noexcept { return g_section_off; }
bool IsSectionLocal(std::uint32_t id) noexcept { return g_sec_local.count(id) != 0; }
bool SamPlace(double (&p)[3]) noexcept {
    const std::uintptr_t sam = g_our_sam.load(std::memory_order_relaxed);
    WorldTransform x{};
    if (!sam || !ReadXf(sam, x)) return false;
    p[0] = x.pos.x, p[1] = x.pos.y, p[2] = x.pos.z;
    return true;
}
bool PartnerPlace(double (&p)[3]) noexcept { return g_body && LocalPlace(g_body, p); }
void SectionRestore(const char* why) noexcept {
    if (!g_section_off && g_sec_local.empty()) return;
    Log("[enemy] section sync restored: %s (%zu local id(s) cleared%s)", why ? why : "?", g_sec_local.size(), g_section_off ? ", sync back on the gate" : "");
    g_section_off = false;
    g_sec_local.clear();
}

bool Command(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept {
    switch (op) {
        case 0: {
            unsigned frozen = 0, posed = 0, seated = 0;
            for (const Mirror& m : g_mirrors) {
                frozen += m.frozen ? 1 : 0, posed += m.slot >= 0 ? 1 : 0;
                // seated now: its newest verdict `seated` and this actor's seat entry (never one the down hold keeps, its verdict gone)
                const auto sh = g_seat_hid.find(m.id);
                seated += m.seated_v && sh != g_seat_hid.end() && sh->second.actor == m.actor ? 1 : 0;
            }
            // round 28 T1: a mirror seated in a V3 truck is kept beyond her radius (seated beats range): said plainly when every
            // remaining mirror is one (hidden runs wait on "mirrors n=0 frozen=0" or this after her long goto)
            char all_seated[48] = {};
            if (!g_mirrors.empty() && seated == g_mirrors.size()) std::snprintf(all_seated, sizeof(all_seated), " (all %u seated in a V3 truck)", seated);
            shotw::Beacon peer;
            double age = 0;
            const bool hp = shots::PeerBeacon(&peer, &age);
            for (unsigned k = 1; k < link::Slots(); ++k) {
                shotw::Beacon gb;
                double ga = 0;
                const bool gh = shots::PeerBeacon(&gb, &ga, k);
                Log("[enemy] sync: guest %u: %s, parts 0x%02X%s", k + 1, g_guest_on[k] ? "mirrors our enemies" : "does not mirror our enemies", gh ? gb.parts : 0,
                    gh ? "" : " (no beacon)");
            }
            char es[512] = {};
            shots::EnemyShotStatus(es, sizeof(es));
            unsigned seen = 0, dropped = 0;
            shots::MirrorShotCounts(&seen, &dropped);
            Log("[enemy] sync: role %s, %s, parts ours 0x%02X theirs 0x%02X%s, fp ids %08X guids %08X count %u (%s), mirrors n=%zu frozen=%u posed=%u/%d%s, SEN1 rx %u (bad %u) "
                "SEP1 rx %u, sent: SEN1 %u SEP1 %u; %s; guards: attacker drops %u, target drops %u, shot drops %u",
                g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo", !g_want ? "off (enemy_sync=0)" : g_stopped ? "STOPPED" : !g_switch ? "off (enemy_sync 2)" : g_mirroring ? "on" : "waiting",
                OurParts(), hp ? peer.parts : 0, hp ? "" : " (no beacon)", KeyIds(), KeyGuids(), KeyCount(),
                hp && peer.ids_fp == KeyIds() && peer.guids_fp == KeyGuids() && peer.enemy_count == KeyCount() && KeyCount() ? "equal" : "differ", g_mirrors.size(), frozen, posed,
                g_ecfg.enemy_pose_count, all_seated, g_gs.rx_sen, g_gs.rx_bad, g_gs.rx_sep, g_ss.sen, g_ss.sep, es, g_att_drop.load(), g_tgt_drop.load(), dropped);
            Log("[enemy] host guard (M0): %s, entries refused %u (host unrealized / hidden / far), mirrors released %u (host unrealized / hidden / far), "
                "hidden here for the host now %u; entry err max %.0f m, host far %.0f m",
                g_ecfg.enemy_host_guard ? "on" : "off (enemy_host_guard=0)", g_gs.host_refused, g_gs.host_released, g_gs.host_hidden_now, g_ecfg.enemy_entry_err_max,
                g_ecfg.enemy_host_far);
            Log("[enemy] down hold: %s radius %.0f m, ours %s (%s), partner %s (%s), held %zu, hidden %u, ownership %s; downs %u, resumed %u, holds %u, hides %u, "
                "entries refused %u, ownership changes not made %u",
                g_ecfg.enemy_down_hold ? "on" : "off (enemy_down_hold=0)", g_ecfg.enemy_down_hold_radius, erules::PlayerDownText(g_our_down),
                g_our_fake >= 0 ? "fake" : "game state", erules::PlayerDownText(g_peer_down), g_peer_fake >= 0 ? "fake" : "beacon", g_down_held.size(),
                DownHiddenNow(), DownFreeze() ? "frozen" : "free", g_ds.downs, g_ds.resumed, g_ds.holds, g_ds.hides, g_ds.refused, g_ds.no_change);
            AttackLine(" (status)");
            IdtStatus();
            CorpseStatus();  // round 45 (M11 G90)
            CarryStatus();   // round 45 (M11 G100)
            ecombat::Status();
            {
                unsigned pending = 0;
                for (const auto& kv : g_hown) pending += kv.second.e.pending ? 1u : 0u;
                Log("[enemy] own: %s (%s), owned here n=%u, guest-owned n=%u, pending n=%u, changes take %u back %u forced %u refused %u, no-owner>1s %u, "
                    "two-thinking %u, resets %u, gen %u",
                    g_own_on ? "on" : "off",
                    !g_own_want ? "enemy_owner=0" : !g_own_ok ? "byte checks" : !g_own_switch ? "enemy_sync 8 0" : g_own_on ? "both beacons" : "waiting for the gate",
                    g_role == 2 ? OwnedHereCount() : static_cast<unsigned>(g_host.size()) - (std::min)(static_cast<unsigned>(g_host.size()), GuestOwnedCount()),
                    g_role == 2 ? OwnedHereCount() : GuestOwnedCount(), pending, g_os.takes, g_os.backs, g_os.forced, g_os.refused, g_os.no_owner, g_os.two_thinking,
                    g_os.resets, g_own_gen);
            }
            return std::snprintf(msg, cap, "mirrors n=%zu frozen=%u (%s)", g_mirrors.size(), frozen, g_mirroring ? "on" : "off"), true;
        }
        case 5: {
            // the ownership table
            unsigned n = 0;
            for (const auto& kv : g_hown) {
                const HostRec& r = kv.second;
                if (r.e.owner != erules::Owner::guest && !r.e.pending && r.e.epoch == 0) continue;
                ++n;
                Log("[enemy] own id=%05X owner %s epoch %u pending %.0f ms phase %u guest phase %u damaged %d d_g %.1f d_h %.1f hold %.1f s follower %s", kv.first,
                    r.e.owner == erules::Owner::guest ? "guest" : "host", r.e.epoch, r.e.pending ? g_tnow - r.e.t_sent : 0.0, r.phase, r.g_phase,
                    (r.damaged || r.g_damaged) ? 1 : 0, r.d_g, r.d_h, (std::max)(0.0, (r.e.hold_until - g_tnow) / 1000.0),
                    !r.e.frozen ? "none" : r.far_follow ? "far" : "mirror");
            }
            for (const auto& kv : g_gown) {
                ++n;
                Log("[enemy] own id=%05X owner %s epoch %u (here) damaged %d phase %u", kv.first, kv.second.g.owned ? "guest" : "host", kv.second.g.epoch,
                    kv.second.damaged ? 1 : 0, PhaseOf(kv.second.actor));
            }
            OwnLine(g_tnow, true);
            return std::snprintf(msg, cap, "%u ownership rows", n), true;
        }
        case 9: {
            // round 23 C (hidden runs): a player down faked, fed where the beacon's code goes. 9 <1 host | 2 guest> <0 clear | 1 down | 2 limbo>:
            // our own player's fake also goes out in our beacon (the partner holds as for a real one); the partner's acts here only
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            const int who = static_cast<int>(v[1]), what = static_cast<int>(v[2]);
            const int role = g_role.load();
            if ((who != 1 && who != 2) || what < 0 || what > 2) return std::snprintf(msg, cap, "enemy_sync 9 <1 host|2 guest> <0 clear|1 down|2 limbo>"), false;
            if (role != 1 && role != 2) return std::snprintf(msg, cap, "no co-op role"), false;
            const int code = what == 0 ? -1 : what == 1 ? static_cast<int>(erules::PlayerDown::test_down) : static_cast<int>(erules::PlayerDown::test_limbo);
            const bool ours = who == role;
            (ours ? g_our_fake : g_peer_fake) = code;
            Log("[enemy] enemy_sync 9: %s %s (%s; applied at the next tick)", WhoWord(who == 1, ours),
                code < 0 ? "fake cleared" : erules::PlayerDownText(static_cast<std::uint8_t>(code)), ours ? "ours: also sent in our beacon" : "the partner's: here only");
            return std::snprintf(msg, cap, "%s %s", who == 1 ? "host" : "guest", code < 0 ? "clear" : what == 1 ? "down" : "limbo"), true;
        }
        case 8:
            g_own_switch = v[1] != 0;
            Log("[enemy] ownership %s (enemy_sync 8)", g_own_switch ? "on" : "off: everything back to the host");
            return std::snprintf(msg, cap, "ownership %s", g_own_switch ? "on" : "off"), true;
        case 1:
            if (!g_want || !g_p1_ok) return std::snprintf(msg, cap, "enemy sync is not installed (enemy_sync=0 or byte checks)"), false;
            if (g_stopped) return std::snprintf(msg, cap, "stopped after a fault"), false;
            g_switch = true;
            Log("[enemy] sync on (debug action)");
            return std::snprintf(msg, cap, "on"), true;
        case 2: {
            const std::size_t n = g_mirrors.size();
            g_switch = false;
            OwnHardReset("off (enemy_sync 2)", false, true, false);
            OwnFlush();
            ReleaseAll("off");
            RestoreFar("off");
            HostReset();
            g_mirroring = false;
            shots::SetEnemyShots(0);
            Log("[enemy] sync off (debug action): %zu mirrors released", n);
            return std::snprintf(msg, cap, "off, %zu released", n), true;
        }
        case 3: {
            for (const Mirror& m : g_mirrors) {
                const auto it = g_tracks.find(m.id);
                const auto pr = g_prx.find(m.id);
                // round 17 (R2): + the host's newest SEN1 state bits (kHidden 0x40 answers whether his MULEs hide during his menu) and its outcome
                const erules::Sample* z = it != g_tracks.end() ? it->second.Newest() : nullptr;
                Log("[enemy] mirror id=%05X frozen %d err %.2f m lease age %.0f ms slot %d pose age %.0f ms a88 0x%X ea4 0x%X entity %p host state 0x%02X outcome %s", m.id,
                    m.frozen ? 1 : 0, m.err, it != g_tracks.end() ? g_tnow - it->second.rx_ms : -1.0, m.slot, pr != g_prx.end() ? g_tnow - pr->second.rx : -1.0,
                    U32(m.actor + kActFlags88), U32(m.actor + kMuleSeq), reinterpret_cast<void*>(m.entity), z ? z->state : 0u,
                    erules::DefeatText(ecombat::GuestDefeat(m.id)));
            }
            Log("[enemy] mirror table: %zu (tracks %zu)", g_mirrors.size(), g_tracks.size());
            // round 17 (R2, enemy_menu_keep): the menu keep's state on this game
            Log("[enemy] menu keep (round 17): %s; our menu %s%s, the partner's %s%s; host keep %s (runs %u, place used %u ticks), her camps kept %s (runs %u); "
                "guest keep %s (runs %u, mirrors kept %u, down %u; tail held %u); backstop kept %u",
                !g_mk_want ? "off (enemy_menu_keep=0)" : g_mk_cap_ms <= 0 ? "off (enemy_pause_keep_s=0)" : "on", g_mk_ours.on ? MenuRunName(g_mk_ours.act) : "none",
                g_mk_ours.on ? " now" : "", g_mk_peer.on ? wire::ActivityName(g_mk_peer.act) : "none", g_mk_peer.on ? " now" : "",
                g_mk_host_on ? (g_mk_host_used ? "ON (her place held)" : "armed") : "off", g_mk_host_runs, g_mk_host_ticks, g_menu_keep_her ? "ON" : "no",
                g_mk_her_camp_runs, g_mk_guest_on ? "ON" : "off", g_mk_guest_runs, g_mk_guest_kept, g_mk_guest_down, g_mk_tail_held, g_mk_bs_kept);
            return std::snprintf(msg, cap, "%zu mirrors", g_mirrors.size()), true;
        }
        case 4:
            ecombat::OutcomeTable();
            return std::snprintf(msg, cap, "the outcome table"), true;
        case 6:
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (v[1] != 0 && !g_varb_ok) return std::snprintf(msg, cap, "variant B's byte check failed"), false;
            g_place_variant = v[1] != 0 ? 1 : 0;
            Log("[enemy] far placement: variant %s", g_place_variant ? "B (+0x1089 and the re-path)" : "A (save, place, restore)");
            return std::snprintf(msg, cap, "variant %s", g_place_variant ? "B" : "A"), true;
        case 7:
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            g_tp_cadence = static_cast<int>(v[1]) == 3 ? 3 : 0;
            Log("[enemy] the driver's teleport cadence: %s", g_tp_cadence ? "every 500 ms" : "above 2 m only");
            return std::snprintf(msg, cap, "cadence %d", g_tp_cadence), true;
        case 10: {
            // round 45 (M11 G87): the per-GUID id table. 10 [0]: its state; 10 1 <id> (hidden runs, the guest): her GUID for that id made
            // to differ (-1 the first frozen mirror; 0 clears), her census at once; 10 2 (hidden runs, the guest): the reinforce guard's check;
            // 10 3 <1|0> (hidden runs, the guest; round 45 review): 1 the host's beacon world counter read as moved on (her adopted print
            // dropped and refused: erules::IdtabHostMoved), 0 that cleared and her pin cleared as her own world change (a follow load) does
            const int sub = static_cast<int>(v[1]);
            if (sub == 0) {
                IdtStatus();
                return std::snprintf(msg, cap, "idtab: %s, bound %u, host only %u, moved %u, collide %u",
                                     IdtOn() || (g_role == 1 && g_idt_peer_last == 1) ? "on" : "off", g_idt.Stats().bound, g_idt.Stats().host_only,
                                     g_idt.Stats().moved, g_idt.Stats().collide), true;
            }
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "the guest only"), false;
            if (sub == 2) return ReinfDevCheck(msg, cap);
            if (sub == 3) {
                g_idt_fake_moved = v[2] != 0;
                if (!g_idt_fake_moved) g_idt_pin_guids = g_idt_pin_host_world = 0, g_idt_host_moved = false;
                Log("[enemy] idtab: enemy_sync 10 3: %s", g_idt_fake_moved ? "the host's world counter read as moved on (a test)" :
                    "the test's moved world cleared, her pin cleared as her own world change does");
                return std::snprintf(msg, cap, "idtab moved test %d", g_idt_fake_moved ? 1 : 0), true;
            }
            if (sub != 1) return std::snprintf(msg, cap, "enemy_sync 10 [0 | 1 <id: -1 the first frozen mirror, 0 clear> | 2 | 3 <1|0>]"), false;
            std::uint32_t id = 0;
            if (v[2] < 0) {
                for (const Mirror& m : g_mirrors)
                    if (m.frozen && !id) id = m.id;
                if (!id) return std::snprintf(msg, cap, "enemy_sync 10 1 -1: no frozen mirror now"), false;
            } else {
                id = static_cast<std::uint32_t>(v[2]);
            }
            g_idt_fake = id;
            g_idt_next = 0;
            Log("[enemy] idtab: enemy_sync 10 1: %s", id ? "her GUID for one id made to differ (a test; her census again at once)" : "the test's differing GUID cleared");
            if (id) Log("[enemy] idtab: test: her GUID for id=%05X differs from now (it is %s here)", id, FindMirror(id) ? "a frozen mirror" : "no mirror");
            return std::snprintf(msg, cap, "idtab test id %05X", id), true;
        }
        case 11: {
            // round 45 (M11 G90): the corpses. 11 [0]: their state; 11 <state 1..5 | -1> [id | 0] (hidden runs, the host): the state its
            // CORPSE reports for that dead enemy (0: the newest lying corpse), a test (1 lying, 2 carried, 3 hidden, 4 unloaded, 5 gone);
            // -1 clears every test state
            const int sub = static_cast<int>(v[1]);
            if (sub == 0) {
                CorpseStatus();
                return std::snprintf(msg, cap, "corpses: %s, host %zu, guest records %zu, frames %zu", g_corpse_want ? "on" : "off", g_hcorpse.size(), g_gcorpse.size(),
                                     g_corpse_pose.size()), true;
            }
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 1) return std::snprintf(msg, cap, "the host only"), false;
            if (sub < 0) {
                Log("[enemy] enemy_sync 11 -1: %zu corpse test state(s) cleared (the real states again)", g_corpse_fake.size());
                g_corpse_fake.clear();
                return std::snprintf(msg, cap, "corpse test states cleared"), true;
            }
            if (sub > 5) return std::snprintf(msg, cap, "enemy_sync 11 [0 | <state 1..5> [id | 0] | -1]"), false;
            const std::uint32_t id = v[2] > 0 ? static_cast<std::uint32_t>(v[2]) : g_hc_newest;
            if (!id || !g_hcorpse.count(id)) return std::snprintf(msg, cap, "enemy_sync 11: no such corpse (%05X)", id), false;
            g_corpse_fake[id] = static_cast<std::uint8_t>(sub);
            Log("[enemy] enemy_sync 11: corpse id=%05X reported as %s from now (a TEST state; its real state: %s)", id, erules::CorpseStateText(static_cast<std::uint8_t>(sub)),
                erules::CorpseStateText(g_hcorpse[id].state));
            return std::snprintf(msg, cap, "corpse %05X test state %d", id, sub), true;
        }
        case 12: {
            // round 45 (M11 G100): the carried down MULEs. 12 [0]: their state; 12 <state 1..5 | -1> [id | 0] (hidden runs, the host): the
            // state its CORPSE kCorpseDown entry reports for that down MULE (0: the newest tie-up this game keeps, else the newest carried),
            // a test (1 lying, 2 carried, 3 hidden, 4 unloaded, 5 gone); -1 clears every test state
            const int sub = static_cast<int>(v[1]);
            if (sub == 0) {
                CarryStatus();
                return std::snprintf(msg, cap, "carried down MULEs: %s, host %zu, guest records %zu, hidden %zu", g_carry_want ? "on" : "off", g_hdown.size(), g_gdown.size(),
                                     g_carry_hid.size()), true;
            }
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 1) return std::snprintf(msg, cap, "the host only"), false;
            if (sub < 0) {
                Log("[enemy] enemy_sync 12 -1: %zu carried-MULE test state(s) cleared (the real states again)", g_down_fake.size());
                g_down_fake.clear();
                return std::snprintf(msg, cap, "carried-MULE test states cleared"), true;
            }
            if (sub > 5) return std::snprintf(msg, cap, "enemy_sync 12 [0 | <state 1..5> [id | 0] | -1]"), false;
            std::uint32_t id = v[2] > 0 ? static_cast<std::uint32_t>(v[2]) : ecombat::TieNewest();
            if (!id) id = g_hd_newest;
            const HostEnemy* he = nullptr;
            for (const HostEnemy& h : g_host)
                if (h.id == id) he = &h;
            if (!id || !he) return std::snprintf(msg, cap, "enemy_sync 12: no such enemy here (%05X)", id), false;
            const erules::Defeat d = he->now.realized ? erules::OutcomeOf(U32(he->actor + 0xEA0), he->now.ea4) : erules::Defeat::none;
            if (d == erules::Defeat::none || d == erules::Defeat::dead || he->now.dead)
                return std::snprintf(msg, cap, "enemy_sync 12: %05X is not down (%s)", id, erules::DefeatText(static_cast<std::uint8_t>(d))), false;
            g_down_fake[id] = static_cast<std::uint8_t>(sub);
            Log("[enemy] enemy_sync 12: down MULE id=%05X (%s) reported as %s from now (a TEST state of the carried-MULE entry)", id, erules::DefeatText(static_cast<std::uint8_t>(d)),
                erules::CorpseStateText(static_cast<std::uint8_t>(sub)));
            return std::snprintf(msg, cap, "carried MULE %05X test state %d", id, sub), true;
        }
        case 13: {
            // round 45 (M11 G94 + G95): 13 [0] the pause keep and the camp alerts; 13 1 [phase 3..5] (hidden runs, the guest): a TEST
            // ALERT for the nearest camp of hers whose members are all frozen mirrors of the host's (its phase, the gap and her distance
            // not checked)
            const int sub = static_cast<int>(v[1]);
            double last = 0, since = 0;
            const bool fresh = sync::PartnerStopped(&last, &since);
            if (sub == 0) {
                Log("[enemy] pause (round 45): keep %s (enemy_pause_keep_s=%.0f; partner stopped %s%.1f s; keeps %u, capped %u, longest %.1f s, notices %u); this game "
                    "stopped %d; camp alerts %s: sent %u, tests %u, no peer %u, received %u (bad %u), raised %u, skipped %u",
                    g_pause_keep ? "ON" : "off", g_pause_keep_ms / 1000.0, fresh ? "now, " : "no, ", fresh && since > 0 ? (g_tnow - since) / 1000.0 : 0.0, g_ps.keeps,
                    g_ps.capped, g_ps.longest_ms / 1000.0, g_ps.notices, sync::LocalStopped() ? 1 : 0, g_alert_want ? "on" : "off", g_as.sent, g_as.tests, g_as.no_peer,
                    g_as.rx, g_as.bad, g_as.raised, g_as.skipped);
                return std::snprintf(msg, cap, "pause keep %s, camp alerts sent %u received %u raised %u", g_pause_keep ? "on" : "off", g_as.sent + g_as.tests, g_as.rx,
                                     g_as.raised), true;
            }
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "the guest only"), false;
            if (sub != 1) return std::snprintf(msg, cap, "enemy_sync 13 [0 | 1 [phase 3..5]]"), false;
            if (!g_cp_ok) return std::snprintf(msg, cap, "no camp walk (its byte checks)"), false;
            if (!scene::PeerTakesEnemyAlert()) return std::snprintf(msg, cap, "the host does not take camp alerts (no kCap2EnemyAlert)"), false;
            const int ph = v[2] >= 3 && v[2] <= 5 ? static_cast<int>(v[2]) : 3;
            CampWalk(g_tnow);
            double sam[3] = {};
            std::uintptr_t local = g_our_sam.load(std::memory_order_relaxed);
            const bool have_sam = local && LocalPlace(reinterpret_cast<game::Entity*>(local), sam);
            std::map<std::uint64_t, AlertCamp> camps;
            AlertCamps(g_tnow, have_sam ? sam : nullptr, camps);
            const AlertCamp* best = nullptr;
            std::uint64_t bk = 0;
            for (const auto& kv : camps) {
                const erules::AlertCampIn& c = kv.second.in;
                if (c.mirrors == 0 || c.hers != 0 || c.mirrors != c.members || c.her_dist_m < 0) continue;
                if (!best || c.her_dist_m < best->in.her_dist_m) best = &kv.second, bk = kv.first;
            }
            if (!best) return std::snprintf(msg, cap, "enemy_sync 13 1: no camp of frozen mirrors here"), false;
            if (!AlertSend(bk, *best, static_cast<std::uint8_t>(ph), true, g_tnow)) return std::snprintf(msg, cap, "the ALERT did not encode"), false;
            return std::snprintf(msg, cap, "test ALERT %s phase %d sent (n=%zu)", CampName(bk), ph, best->ids.size()), true;
        }
        case 14: {
            // issue #30 (hidden runs, the guest): 14 <s> the melee diagnostic on for s seconds (at most 300); 14 0 off and its
            // summary; 14 -1 the summary now (it goes on)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (v[1] < 0) return MeleeDiagSummary("asked"), std::snprintf(msg, cap, "melee diag summary"), true;
            if (v[1] == 0) return MeleeDiagStop("asked"), std::snprintf(msg, cap, "melee diag off"), true;
            return MeleeDiagStart(v[1], msg, cap);
        }
        case 15: {
            // issue #30 (hidden runs): 15 <0|1> the separation off / on for this run, -1 back to the key (enemy_mirror_separate)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            g_sep_run = v[1] < 0 ? -1 : v[1] > 0 ? 1 : 0;
            Log("[enemy] separation %s for this run (enemy_sync 15; key %d; pushes so far %u, largest %.2f m; skipped %u: not standing)", SepOn() ? "ON" : "off", g_sep_key ? 1 : 0,
                g_sep.pushes, g_sep.max_m, g_sep.skipped);
            return std::snprintf(msg, cap, "separation %s", SepOn() ? "on" : "off"), true;
        }
        default: return std::snprintf(msg, cap, "unknown op %d (0 status, 1 on, 2 off, 3 table, 4 outcomes, 5 ownership, 6 variant, 7 cadence, 8 0/1 ownership, 9 1|2 0|1|2 a player down faked, 10 the id table, 11 corpses, 12 carried down MULEs, 13 the pause keep and camp alerts, 14 the melee diag, 15 the separation)", op), false;
    }
}

namespace {
// Run 3: the realized enemy `id` (its entity's vtable in the image before any read) and its transform; false when not here.
bool RealizedXf(std::uint32_t id, WorldTransform& xf, double (&pos)[3]) noexcept {
    std::vector<LocalEnemy> all;
    WalkEnemies(all);
    for (const LocalEnemy& e : all) {
        if (e.id != id) continue;
        ActorNow a;
        if (!ReadActor(e.actor, e.id, a) || !a.realized || a.dead || !a.entity || !mem::InImage(mem::Q(a.entity))) continue;
        if (!ReadXf(a.entity, xf)) continue;
        pos[0] = xf.pos.x, pos[1] = xf.pos.y, pos[2] = xf.pos.z;
        return true;
    }
    return false;
}
}  // namespace

bool PlaceLocalOffLine(std::uint32_t id, double dist, double deg, int mode, char* why, std::size_t cap) noexcept {
    if (why && cap) why[0] = 0;
    if (!automation::Enabled()) return std::snprintf(why, cap, "hidden runs only"), false;
    if (!id || !(dist > 0.5) || dist > 1000.0) return std::snprintf(why, cap, "bad id or distance"), false;
    WorldTransform mx{};
    double mp[3] = {};
    if (!RealizedXf(id, mx, mp)) return std::snprintf(why, cap, "id %05X not realized here", id), false;
    double fx = mx.rot.m[1][0], fy = mx.rot.m[1][1];
    const double fl = std::sqrt(fx * fx + fy * fy);
    if (!(fl > 1e-6)) return std::snprintf(why, cap, "id %05X has no facing", id), false;
    fx /= fl, fy /= fl;
    double dx = fx, dy = fy;
    if (mode == 0) {
        // its line to the partner body (validated: the body's vtable in the image), turned `deg` toward its facing
        WorldTransform bx{};
        const std::uintptr_t body = reinterpret_cast<std::uintptr_t>(g_body);
        if (!body || !mem::InImage(mem::Q(body)) || !ReadXf(body, bx)) return std::snprintf(why, cap, "no partner body"), false;
        double ux = bx.pos.x - mp[0], uy = bx.pos.y - mp[1];
        const double ul = std::sqrt(ux * ux + uy * uy);
        if (ul < 0.5) return std::snprintf(why, cap, "the partner stands on it"), false;
        ux /= ul, uy /= ul;
        const double r = deg * 3.14159265358979323846 / 180.0, c = std::cos(r), s = std::sin(r);
        const double ax = ux * c - uy * s, ay = ux * s + uy * c;  // +deg
        const double bx2 = ux * c + uy * s, by2 = -ux * s + uy * c;  // -deg
        if (ax * fx + ay * fy >= bx2 * fx + by2 * fy) dx = ax, dy = ay;
        else dx = bx2, dy = by2;
    }
    char tp[160] = {};
    const bool ok = game::TeleportLocalPlayerFacing(mp[0] + dx * dist, mp[1] + dy * dist, game::kSnapRayCentreZ, -dx, -dy, game::TeleportMode::snap_to_ground, tp,
                                                    sizeof(tp));
    std::snprintf(why, cap, "%s", tp);
    return ok;
}

bool Look(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
    if (v[0] == -12) {
        // round 34 E: the fire loop (the guest): <-12> <timeout s, 0 = 90; -1 stops it> <attack: 0 her rifle, else test HITs of it>
        if (g_role != 2) return std::snprintf(msg, cap, "the guest's"), false;
        if (v[1] < 0) {
            g_fire.on = false;
            Log("[enemy] fire loop: stopped (enemy_look -12 -1; %u bursts)", g_fire.bursts);
            return std::snprintf(msg, cap, "stopped"), true;
        }
        const double secs = v[1] > 0 && v[1] <= 600 ? v[1] : 90.0;
        const int attack = v[2] > 0 && v[2] < 0x18C ? static_cast<int>(v[2]) : 0;
        g_fire = FireLoop{};
        g_fire.on = true, g_fire.t0 = g_tnow, g_fire.until = g_tnow + secs * 1000.0, g_fire.next = 0, g_fire.attack = attack;
        Log("[enemy] fire loop on: %s, up to %.0f s (the nearest live mirror until the host's OUTCOME dead)%s",
            attack ? "test HITs (enemy_hit_send)" : "her rifle (enemy_look, shots 4 2 2)", secs, g_sec_tag);
        if (attack) Log("[enemy] fire loop: attack 0x%X", attack);
        return std::snprintf(msg, cap, "fire loop on (%.0f s, %s)", secs, attack ? "test HITs" : "her rifle"), true;
    }
    if (v[0] == -13) return LookBoss(v[1], v[2], msg, cap);  // round 35: the nearest boss (enemy::BossActors)
    if (v[0] == -11) {
        // run 3 (round 27, TB): our Sam v[1] m from the last enemy_look's enemy, v[2] deg (default 25) off its line to her, on its
        // facing's side, facing it (both players in its view, apart)
        const std::uint32_t id = g_look_id;
        if (!id) return std::snprintf(msg, cap, "no enemy_look yet"), false;
        const double d = v[1] > 0 ? v[1] : 15.0, deg = v[2] > 0 && v[2] < 90 ? v[2] : 25.0;
        char why[160] = {};
        WorldTransform mx{};
        double mp[3] = {};
        const bool have = RealizedXf(id, mx, mp);
        const bool ok = PlaceLocalOffLine(id, d, deg, 0, why, sizeof(why));
        Log("[enemy] look id=%05X dist %.1f m (%.0f deg off its line to her, on its facing's side; it stands at %.2f, %.2f, %.2f): %s", id, d, deg,
            have ? mp[0] : 0.0, have ? mp[1] : 0.0, have ? mp[2] : 0.0, why);
        return std::snprintf(msg, cap, "id %05X: %s", id, why), ok;
    }
    game::Entity* le = nullptr;
    WorldTransform sx{};
    if (!game::TryGetLocalPlayer(&le) || !le || !game::TryGetTransform(le, &sx)) return std::snprintf(msg, cap, "no local Sam"), false;
    const double sp[3] = {sx.pos.x, sx.pos.y, sx.pos.z};
    const bool behind = v[0] == -3;  // behind the newest shooter, looking along its line of fire at the partner
    const bool side = v[0] == -4;    // beside the newest shooter's line of fire, facing it (its muzzle and rounds across the view)
    const bool newest_hit = v[0] == -5;  // P2: the newest HIT's enemy (down and dead ones allowed)
    const bool picked = v[0] == -6;      // P2-0: the probe's pick
    const bool owned = v[0] == -7;       // P1b: the nearest enemy the guest owns (the guest: hers; the host: its copy)
    const bool front40 = v[0] == -10;    // round 27 M1 (arm D): as -8, but 40 deg off its facing (her and our Sam both in view)
    const bool front = v[0] == -8 || front40;  // round 20 M2: in front of the newest enemy_look's enemy, along its facing, facing it
    const bool outcome = v[0] == -9;     // P1c: the newest outcome set (enemy_camp 3) or carried here
    std::uint32_t owned_id = 0;
    if (owned) {
        double bd = 1e18;
        std::vector<std::uint32_t> ids;
        for (const auto& kv : g_gown)
            if (kv.second.g.owned) ids.push_back(kv.first);
        for (const auto& kv : g_hown)
            if (kv.second.e.owner == erules::Owner::guest) ids.push_back(kv.first);
        std::vector<LocalEnemy> lst;
        WalkEnemies(lst);
        for (const LocalEnemy& e : lst) {
            if (std::find(ids.begin(), ids.end(), e.id) == ids.end()) continue;
            ActorNow a;
            if (!ReadActor(e.actor, e.id, a) || !a.realized || !a.have_xf) continue;
            const double d = Dist3(a.pos, sp);
            if (d < bd) bd = d, owned_id = e.id;
        }
        if (!owned_id) return std::snprintf(msg, cap, "no realized enemy the guest owns"), false;
    }
    const std::uint32_t want = v[0] > 0 ? static_cast<std::uint32_t>(v[0])
                               : v[0] == -2 || behind || side ? shots::LastEnemyShooter()
                               : newest_hit ? ecombat::LastHitId()
                               : picked ? PickedId()
                               : owned  ? owned_id
                               : front  ? g_look_id
                               : outcome ? (ecombat::TieNewest() ? ecombat::TieNewest() : g_outcome_id)  // round 45 (G91): the newest kept tie-up first
                                        : 0;
    if (picked && !want) return std::snprintf(msg, cap, "no probe pick (enemy_probe 0)"), false;
    if ((v[0] == -2 || behind || side) && !want) return std::snprintf(msg, cap, "no enemy shot replayed yet"), false;
    if (newest_hit && !want) return std::snprintf(msg, cap, "no HIT yet"), false;
    if (front && !want) return std::snprintf(msg, cap, "no enemy_look yet"), false;
    if (outcome && !want) return std::snprintf(msg, cap, "no outcome set or carried here yet"), false;
    WorldTransform fxf{};
    bool have_fxf = false;
    const bool faced = v[0] == -1;
    std::uint32_t best_id = 0;
    double best = 1e18, bpos[3] = {};
    std::uintptr_t bent = 0;
    const char* how = "";
    // the candidates: the guest's frozen mirrors, the host's realized enemies
    std::vector<LocalEnemy> all;
    WalkEnemies(all);
    double face_from[3] = {}, face_dir[2] = {};
    if (faced) {
        // the enemy the partner body faces (the guest looked at it first): the smallest angle off its forward, within 25 deg and 60 m
        game::Entity* body = g_body;
        WorldTransform bx{};
        if (!body || !ReadXf(reinterpret_cast<std::uintptr_t>(body), bx)) return std::snprintf(msg, cap, "no partner body"), false;
        face_from[0] = bx.pos.x, face_from[1] = bx.pos.y, face_from[2] = bx.pos.z;
        face_dir[0] = bx.rot.m[1][0], face_dir[1] = bx.rot.m[1][1];
        const double l = std::sqrt(face_dir[0] * face_dir[0] + face_dir[1] * face_dir[1]);
        if (l < 1e-6) return std::snprintf(msg, cap, "the partner body has no heading"), false;
        face_dir[0] /= l, face_dir[1] /= l;
    }
    for (const LocalEnemy& e : all) {
        ActorNow a;
        if (!ReadActor(e.actor, e.id, a) || !a.realized || (a.dead && !newest_hit) || !a.have_xf) continue;
        if (want && e.id != want) continue;
        if (!want && g_role == 2 && !g_mset.Find(a.entity)) continue;  // the guest: frozen mirrors only
        // ... never one seated in a V3 truck (round 28 T1: kept hidden or posed at its seat, its capsule out of the world: her rounds
        // never reach it; seated beats range, runs 20261128-233419 / -225014 of two-games-enemy-mirror)
        if (!want && g_role == 2 && g_seat_hid.count(e.id)) continue;
        double score = Dist3(a.pos, sp);
        if (faced) {
            const double dx = a.pos[0] - face_from[0], dy = a.pos[1] - face_from[1];
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d < 1 || d > 60) continue;
            const double c = (dx * face_dir[0] + dy * face_dir[1]) / d;
            const double ang = std::acos(c > 1 ? 1 : c < -1 ? -1 : c) * 180.0 / 3.14159265358979323846;
            if (ang > 25) continue;
            score = ang * 4 + d * 0.05;
        }
        if (score < best) best = score, best_id = e.id, bent = a.entity, std::memcpy(bpos, a.pos, sizeof(bpos)), fxf = a.xf, have_fxf = true;
    }
    how = front40 ? "in front of it, 40 deg off its facing" : front ? (v[1] < 0 ? "behind it, along its facing" : "in front of it, along its facing") : owned ? (g_role == 1 ? "the nearest the guest owns (its copy here)" : "the nearest she owns") : newest_hit ? (g_role == 1 ? "the newest applied HIT's enemy" : "the newest sent HIT's enemy") : side ? "beside the newest replayed shooter's line to the partner" : behind ? "behind the newest replayed shooter, toward the partner" : v[0] == -2 ? (g_role == 1 ? "the newest sent shooter" : "the newest replayed shooter") : want ? "by id" : faced ? "the one the partner faces" : g_role == 2 ? "the nearest frozen mirror not seated in a V3 truck" : "the nearest realized";
    if (!best_id && faced) {
        // none within 25 deg of her heading: the one nearest the partner body
        for (const LocalEnemy& e : all) {
            ActorNow a;
            if (!ReadActor(e.actor, e.id, a) || !a.realized || a.dead || !a.have_xf) continue;
            if (g_role == 2 && (!g_mset.Find(a.entity) || g_seat_hid.count(e.id))) continue;  // (never a seated V3 one)
            const double d = Dist3(a.pos, face_from);
            if (d < best) best = d, best_id = e.id, bent = a.entity, std::memcpy(bpos, a.pos, sizeof(bpos));
        }
        how = "the one nearest the partner (none in her view)";
    }
    if (!best_id) return std::snprintf(msg, cap, "no enemy (%s)", how), false;
    double dx = sp[0] - bpos[0], dy = sp[1] - bpos[1];
    const double l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.5) dx = 1, dy = 0;
    else dx /= l, dy /= l;
    if (front && have_fxf) {
        const double fl = std::sqrt(static_cast<double>(fxf.rot.m[1][0]) * fxf.rot.m[1][0] + static_cast<double>(fxf.rot.m[1][1]) * fxf.rot.m[1][1]);
        if (fl > 1e-6) dx = fxf.rot.m[1][0] / fl, dy = fxf.rot.m[1][1] / fl;
        if (front40) {
            const double c = std::cos(40.0 * 3.14159265358979323846 / 180.0), s = std::sin(40.0 * 3.14159265358979323846 / 180.0);
            const double rx = dx * c - dy * s, ry = dx * s + dy * c;
            dx = rx, dy = ry;
        }
    }
    // round 23 E: in front mode a negative distance places our Sam that far behind it (along its facing), facing its back
    const double d = v[1] > 0 ? v[1] : front && v[1] < 0 ? v[1] : 12.0;
    const double face = d < 0 ? 1.0 : -1.0;
    char why[160] = {};
    WorldTransform bx{};
    if (side && g_body && ReadXf(reinterpret_cast<std::uintptr_t>(g_body), bx)) {
        // d m off the shooter's line to the partner, at a quarter of the way, facing the shooter; the next steered aim points at it
        double ux = bx.pos.x - bpos[0], uy = bx.pos.y - bpos[1];
        const double ul = std::sqrt(ux * ux + uy * uy);
        if (ul > 0.5) {
            ux /= ul, uy /= ul;
            const double along = ul * 0.25 < 6.0 ? ul * 0.25 : 6.0;
            const double x = bpos[0] + ux * along + uy * d, y = bpos[1] + uy * along - ux * d;
            double fx = bpos[0] - x, fy = bpos[1] - y;
            const double fl = std::sqrt(fx * fx + fy * fy);
            fx /= fl, fy /= fl;
            const bool ok = game::TeleportLocalPlayerFacing(x, y, game::kSnapRayCentreZ, fx, fy, game::TeleportMode::snap_to_ground, why, sizeof(why));
            const double aim[3] = {bpos[0] + ux * along * 0.5, bpos[1] + uy * along * 0.5, bpos[2] + 1.3};
            shots::SetAimTarget(aim, 20000);
            Log("[enemy] look id=%05X dist %.1f m (%s; it stands at %.2f, %.2f, %.2f, the partner %.1f m beyond): %s", best_id, d, how, bpos[0], bpos[1], bpos[2], ul, why);
            g_look_id = best_id;
            return std::snprintf(msg, cap, "id %05X: %s", best_id, why), ok;
        }
    }
    if (behind && g_body && ReadXf(reinterpret_cast<std::uintptr_t>(g_body), bx)) {
        // d m behind the shooter on the line from the partner through it, 2 m to the side, facing the partner: the shooter's gun
        // and its rounds' path in view
        double ux = bx.pos.x - bpos[0], uy = bx.pos.y - bpos[1];
        const double ul = std::sqrt(ux * ux + uy * uy);
        if (ul > 0.5) {
            ux /= ul, uy /= ul;
            const double x = bpos[0] - ux * d + uy * 2.0, y = bpos[1] - uy * d - ux * 2.0;
            const bool ok = game::TeleportLocalPlayerFacing(x, y, game::kSnapRayCentreZ, ux, uy, game::TeleportMode::snap_to_ground, why, sizeof(why));
            Log("[enemy] look id=%05X dist %.1f m (%s; it stands at %.2f, %.2f, %.2f, the partner %.1f m beyond): %s", best_id, d, how, bpos[0], bpos[1], bpos[2], ul, why);
            g_look_id = best_id;
            return std::snprintf(msg, cap, "id %05X: %s", best_id, why), ok;
        }
    }
    const bool ok = game::TeleportLocalPlayerFacing(bpos[0] + dx * d, bpos[1] + dy * d, game::kSnapRayCentreZ, face * dx, face * dy, game::TeleportMode::snap_to_ground,
                                                    why, sizeof(why));
    const double up = v[2] > 0.2 && v[2] < 2.0 ? v[2] : 1.2;  // the aim point's height over its root (1.2 m: a standing chest)
    const double chest[3] = {bpos[0], bpos[1], bpos[2] + up};
    // a steered aim (shots 4 <deg> 1) in the next 20 s points at it, followed live (run 20261124-114315: the mirror walked 7 s
    // while the aim settled on the place it had left, and her burst went over it)
    if (bent) shots::SetAimEntity(bent, up, 60000);
    else shots::SetAimTarget(chest, 20000);
    Log("[enemy] look id=%05X dist %.1f m (%s; it stands at %.2f, %.2f, %.2f): %s", best_id, d, how, bpos[0], bpos[1], bpos[2], why);
    g_look_id = best_id;
    return std::snprintf(msg, cap, "id %05X: %s", best_id, why), ok;
}

void QueueOwnMessage(const std::uint8_t* bytes, std::size_t size) noexcept {
    if (!bytes || !size || size > 1100 || g_own_in.size() >= 64) return;
    g_own_in.emplace_back(bytes, bytes + size);
}

bool OwnRelay() noexcept { return g_own_on && g_relay_want && g_role == 1; }
bool OwnedHere(std::uint32_t id) noexcept { return g_role == 2 && IsOwnedHere(id); }

unsigned OwnedHitsOn(std::uint32_t id) noexcept {
    if (!id) return g_owned_hits.load(std::memory_order_relaxed);
    for (const HitsById& s : g_owned_by_id)
        if (s.id.load(std::memory_order_relaxed) == id) return s.n.load(std::memory_order_relaxed);
    return 0;
}

namespace {
// round 25 V1: another member of this actor's camp is hers here, taken as a single take (round 26 review: singles only, as the key
// says; with V1 on by default an ordinary camp take must not hold its in-vehicle members frozen)
bool CampOwnedHere(std::uintptr_t actor) {
    const auto it = g_camp_of.find(actor);
    if (it == g_camp_of.end()) return false;
    for (const auto& g : g_gown) {
        if (!g.second.g.owned || !g.second.alone || g.second.actor == actor) continue;
        const auto o = g_camp_of.find(g.second.actor);
        if (o != g_camp_of.end() && o->second.key == it->second.key) return true;
    }
    return false;
}
}  // namespace
bool TakeFirstOf(std::uint32_t id, TakeFirstInfo* info) noexcept {
    if (!g_own_on || g_tnow - g_take_first_at > kTakeFirstStaleMs) return false;
    const auto it = g_take_first.find(id);
    if (it == g_take_first.end()) return false;
    if (info) info->cp = it->second.cp, info->d_h = it->second.d_h, info->d_g = it->second.d_g;
    return true;
}
bool OwnOn() noexcept { return g_own_on; }
bool CampWalkNow() noexcept {
    if (!g_cp_ok) return false;
    g_cp_next = 0;  // (its own 500 ms limit is for the 2 Hz walk)
    CampWalk(g_tnow);
    return true;
}
// round 25: the camp of <id> here, its CP actor and its other members (ecombat's D3-D5 and levers)
bool CampOfId(std::uint32_t id, CampOf* out) noexcept {
    if (!out) return false;
    *out = CampOf{};
    std::uintptr_t actor = 0;
    if (g_role == 2) {
        const auto it = g_gown.find(id);
        if (it != g_gown.end() && it->second.g.owned) actor = it->second.actor;
        if (!actor)
            if (const Mirror* m = FindMirror(id)) actor = m->actor;
        if (!actor) actor = LocalActor(id);
    } else {
        for (const HostEnemy& h : g_host)
            if (h.id == id) actor = h.actor;
    }
    if (!actor) return false;
    const auto it = g_camp_of.find(actor);
    if (it == g_camp_of.end()) return true;
    out->cp_id = static_cast<std::uint32_t>(it->second.key & 0xFFFFFFFFu);
    out->cp = g_cp_ok && (it->second.key & kCampCp) ? it->second.cp : 0;
    for (const auto& kv : g_camp_of) {
        if (kv.first == actor || kv.second.key != it->second.key || out->n >= kCampOfMax) continue;
        CampMember& c = out->m[out->n++];
        c.actor = kv.first, c.id = U32(kv.first + kActId), c.entity = EntityOfActor(kv.first), c.phase = PhaseOf(kv.first);
        bool frozen = false, owned = false;
        for (const Mirror& m : g_mirrors) frozen = frozen || (m.actor == kv.first && m.frozen);
        if (g_role == 2)
            for (const auto& g : g_gown) owned = owned || (g.second.g.owned && g.second.actor == kv.first);
        c.state = frozen ? 1 : owned ? 2 : 0;
    }
    return true;
}
// round 25 e F1: her copy turned in place to `yaw` (radians) with the take's own teleport (the copy still frozen). 1 done, 0 not
// done, -1 a fault (the caller turns F1 off)
int TurnInPlace(std::uint32_t id, std::uintptr_t actor, float yaw) noexcept {
    ActorNow a;
    if (g_role != 2 || !actor || !ReadActor(actor, id, a) || !a.realized || !a.have_xf) return 0;
    return ActorXf(actor, kActorTeleport, XfFromYaw(a.xf, a.pos, yaw)) ? 1 : -1;
}
bool CampViewOf(std::uint32_t id, CampView* out) noexcept {
    if (!out) return false;
    *out = CampView{};
    std::uintptr_t actor = 0;
    if (g_role == 2) {
        const auto it = g_gown.find(id);
        if (it != g_gown.end() && it->second.g.owned) actor = it->second.actor;
        if (!actor)
            if (const Mirror* m = FindMirror(id)) actor = m->actor;
        if (!actor) actor = LocalActor(id);
    } else {
        for (const HostEnemy& h : g_host)
            if (h.id == id) actor = h.actor;
    }
    if (!actor) return false;
    out->phase = PhaseOf(actor);
    out->single = g_single.count(id) != 0;
    const auto it = g_camp_of.find(actor);
    if (it == g_camp_of.end()) return true;  // loose (or the walk has not listed it)
    out->cp_id = static_cast<std::uint32_t>(it->second.key & 0xFFFFFFFFu);
    out->cp_phase = it->second.phase;
    std::int32_t ph = -1;
    if (g_cp_ok && it->second.cp && mem::Rd(it->second.cp + kCpPhase, ph) && ph >= 0 && ph <= erules::kPhaseMax) out->cp_phase = static_cast<std::uint8_t>(ph), out->cp_live = true;
    for (const auto& kv : g_camp_of) {
        if (kv.first == actor || kv.second.key != it->second.key) continue;
        ++out->members;
        bool frozen = false, owned = false;
        for (const Mirror& m : g_mirrors) frozen = frozen || (m.actor == kv.first && m.frozen);
        if (g_role == 2)
            for (const auto& g : g_gown) owned = owned || (g.second.g.owned && g.second.actor == kv.first);
        ++(frozen ? out->frozen : owned ? out->owned : out->running);
    }
    return true;
}

// enemy_camp <op> <id | 0> <k> (hidden runs): 0 the camp table (`[enemy] camp row ...`); 3 her outcome k (0 faint, 1 sleep, 2 restrained)
// on this game's copy of <id> (0: enemy_look's), the outcome setter (a test of the carry: the guest downs one she owns); 4 (the guest)
// her owned copy of <id> (0: the nearest she owns) hidden (k 1) or shown (k 0) here: a test of the host's follower guard.
bool Camp(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        unsigned rows = 0;
        for (const auto& kv : g_camps) {
            const erules::CampIn& c = kv.second.last;
            if (!kv.second.hers && !(c.d_g >= 0 && c.d_g <= erules::CampEngage(c.r) + 60.0)) continue;
            ++rows;
            Log("[enemy] camp row %s: owner %s, n=%u hers %u, guest %.1f m, host %.1f m, r %.0f m, engage %.0f m, margin %.0f m, loaded %d, phase %u, camp %u, "
                "pending %d, hold %.1f s, last %s",
                CampName(kv.first), kv.second.hers ? "guest" : "host", kv.second.n, kv.second.hers, c.d_g, c.d_h, c.r, erules::CampEngage(c.r), erules::CampMargin(c.r),
                c.host_loaded ? 1 : 0, c.phase, c.cp_phase, c.pending ? 1 : 0, (std::max)(0.0, (kv.second.hold_until - g_tnow) / 1000.0),
                erules::OwnReasonText(kv.second.v.reason));
        }
        unsigned own_changes = 0;
        for (const auto& kv : g_camps) own_changes += kv.second.changes.total;
        Log("[enemy] camp rows n=%u (of %zu known; owned here n=%u; carried %u, carry failed %u, down already %u, followers hidden %u now %zu, stragglers %u, "
            "no-take %zu; her kills seen %u, kept %u, pending %zu; own changes %u, most in a minute %u)",
            rows, g_camps.size(), OwnedHereCount(), g_carried, g_carry_failed, g_carry_down, g_guard_hidden, g_fhid.size(), g_stragglers, g_no_take.size(),
            g_her_dead_seen, g_her_dead_kept, g_her_dead.size(), own_changes, g_camp_flip_max);
        return std::snprintf(msg, cap, "camp rows n=%u", rows), true;
    }
    if (op == 3) {
        const int k = static_cast<int>(v[2]);
        std::uint32_t id = v[1] > 0 ? static_cast<std::uint32_t>(v[1]) : LookId();
        if (!id || k < 0 || k > 2) return std::snprintf(msg, cap, "enemy_camp 3 <id | 0> <k 0..2>"), false;
        std::uintptr_t actor = 0;
        if (g_role == 2) {
            const auto it = g_gown.find(id);
            if (it != g_gown.end() && it->second.g.owned) actor = it->second.actor;
        } else {
            for (const HostEnemy& h : g_host)
                if (h.id == id) actor = h.actor;
        }
        if (!actor) return std::snprintf(msg, cap, "%05X: not %s here", id, g_role == 2 ? "owned" : "an enemy"), false;
        const int res = ecombat::SetOutcome(actor, id, k);
        if (res > 0) g_outcome_id = id;
        ActorNow a;
        const bool same = ReadActor(actor, id, a);
        Log("[enemy] camp test: outcome k %d on %05X here: %s (state %u, ea4 0x%X)", k, id,
            res > 0 ? "set" : res == 0 ? "deferred (a hit queued)" : res == -2 ? "down here already" : "FAILED", same ? U32(actor + 0xEA0) : 0, same ? a.ea4 : 0);
        return std::snprintf(msg, cap, "%05X outcome k %d: %s", id, k, res > 0 ? "set" : "not set"), res > 0;
    }
    if (op == 4) {
        if (g_role != 2) return std::snprintf(msg, cap, "the guest's test"), false;
        const bool hide = v[2] != 0;
        static std::uint32_t last_hidden = 0;  // (show 0: the one hidden last)
        const std::uint32_t want = v[1] > 0 ? static_cast<std::uint32_t>(v[1]) : hide ? 0 : last_hidden;
        std::uint32_t id = 0;
        std::uintptr_t actor = 0;
        double sp[3] = {};
        const bool have_sp = LocalPlace(reinterpret_cast<game::Entity*>(g_our_sam.load()), sp);
        double bd = 1e18;
        for (const auto& kv : g_gown) {
            if (!kv.second.g.owned || (want && kv.first != want)) continue;
            ActorNow a;
            if (!ReadActor(kv.second.actor, kv.first, a) || !a.realized || a.dead) continue;
            // picked by distance: a standing one only (the host's follower guard never hides a down one, spec 8.1 / 8.3, so a
            // down pick would test nothing; gate fix round 23); a given id is taken as it is
            if (!want && erules::OutcomeOf(U32(kv.second.actor + 0xEA0), a.ea4) != erules::Defeat::none) continue;
            const double d = have_sp && a.have_xf ? Dist3(a.pos, sp) : 1e17;
            if (d < bd) bd = d, actor = kv.second.actor, id = kv.first;
        }
        if (!actor) return std::snprintf(msg, cap, "no %sowned copy here%s", want ? "" : "standing ", want ? " for that id" : ""), false;
        const bool ok = ActorBool(actor, kVtHidden, hide ? 1 : 0);
        if (hide) last_hidden = id;
        Log("[enemy] camp test: her owned copy %05X %s here%s", id, hide ? "hidden" : "shown", ok ? "" : " (the call FAULTED)");
        return std::snprintf(msg, cap, "%05X %s", id, hide ? "hidden" : "shown"), ok;
    }
    return std::snprintf(msg, cap, "enemy_camp 0 (the table) | 3 <id> <k> | 4 <id> <1 hide | 0 show>"), false;
}

bool MuleRideInfo(std::uint32_t actor_id, char* camp, std::size_t cap, std::int32_t* seat) noexcept {
    if (camp && cap) std::snprintf(camp, cap, "-");
    if (seat) *seat = -1;
    if (!g_want || !g_p1_ok || !actor_id) return false;
    const std::uintptr_t actor = LocalActor(actor_id);
    if (!actor) return false;
    const auto it = g_camp_of.find(actor);
    if (camp && cap && it != g_camp_of.end()) std::snprintf(camp, cap, "%s", CampName(it->second.key));
    std::int32_t s = -1;
    if (seat && g_ride_ok && mem::Rd(actor + kActSeat, s)) *seat = s;
    return true;
}
bool RideFields(std::uintptr_t actor, std::uint32_t* e20, std::int32_t* seat) noexcept {
    static int checked = -1;  // the probe's own run of the ride checks (-1 not yet)
    if (!g_ride_ok && checked < 0) checked = RideChecks() ? 1 : 0;
    if (!actor || !(g_ride_ok || checked == 1)) return false;
    std::uint32_t v = 0;
    std::int32_t s = -1;
    if (!mem::Rd(actor + kActVehId, v) || !mem::Rd(actor + kActSeat, s)) return false;
    if (e20) *e20 = v;
    if (seat) *seat = s;
    return true;
}

// round 26 (docs/enemy-sync.md 14.19, at the user's request): no longer hidden runs only. What it starts is what ownership does by
// itself (the host's copy frozen, her copy placed, its phase set and released; back: frozen again), for one MULE or its camp.
bool Own(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (g_role != 1) return std::snprintf(msg, cap, "the host's action"), false;
    if (!g_own_on) return std::snprintf(msg, cap, "ownership is not on (enemy_owner=1 on both, the gate)"), false;
    const int to = static_cast<int>(v[1]);
    if (to < 1 || to > 4) return std::snprintf(msg, cap, "owner 1 host | 2 guest (its camp) | 3 guest (this one alone) | 4 host (a single back)"), false;
    double body[3] = {};
    const bool have_body = g_body && LocalPlace(g_body, body);
    std::uint32_t id = v[0] > 0 ? static_cast<std::uint32_t>(v[0]) : 0;
    if (!id) {
        // 0: the nearest the host owns to the partner body; -5 / -7: the nearest the guest owns
        double bd = 1e18;
        for (const HostEnemy& h : g_host) {
            const auto it = g_hown.find(h.id);
            const bool hers = it != g_hown.end() && it->second.e.owner == erules::Owner::guest;
            if ((v[0] < 0) != hers || !h.now.have_xf || !have_body || (!hers && (!h.now.realized || h.now.dead))) continue;
            const double d = Dist3(h.now.pos, body);
            if (d < bd) bd = d, id = h.id;
        }
        if (!id) return std::snprintf(msg, cap, "no candidate"), false;
    }
    // round 24: a single hand-over (3) and its give-back (4; 1 on a single take does the same): at the next walk
    if (to == 3 || to == 4 || (to == 1 && g_single.count(id))) {
        bool known = to != 3;
        for (const HostEnemy& h : g_host) known = known || h.id == id;
        if (!known) return std::snprintf(msg, cap, "%05X is not an enemy here", id), false;
        g_single_req.push_back(SingleReq{id, to == 3});
        g_own_walk_next = 0;
        Log("[enemy] own: %05X alone %s (enemy_own %d; the next walk)", id, to == 3 ? "forced to the guest" : "forced back to the host", to);
        return std::snprintf(msg, cap, "%05X alone -> %s (forced, next walk)", id, to == 3 ? "guest" : "host"), true;
    }
    if (to == 1) {
        const auto it = g_hown.find(id);
        if (it == g_hown.end() || it->second.e.owner != erules::Owner::guest) return std::snprintf(msg, cap, "%05X is not the guest's", id), false;
        it->second.forced = true;
        Log("[enemy] own: %05X forced back to the host (enemy_own; the next walk)", id);
        return std::snprintf(msg, cap, "%05X back (forced)", id), true;
    }
    for (const HostEnemy& h : g_host) {
        if (h.id != id) continue;
        const auto it = g_hown.find(id);
        if (it != g_hown.end() && (it->second.e.owner == erules::Owner::guest || it->second.e.pending))
            return std::snprintf(msg, cap, "%05X: already hers or pending", id), false;
        // P1c: its whole camp, at the next walk
        const std::uint64_t key = CampKeyOf(id, h.actor);
        if (SingleCamp(key)) return std::snprintf(msg, cap, "camp %s: a single member is hers (enemy_own <id> 4 first)", CampName(key)), false;
        g_camps[key].force_take = true, g_camps[key].hold_until = 0;
        g_own_walk_next = 0;
        Log("[enemy] own: the camp %s of %05X forced to the guest (enemy_own; the next walk)", CampName(key), id);
        return std::snprintf(msg, cap, "camp %s of %05X -> guest (forced, next walk)", CampName(key), id), true;
    }
    return std::snprintf(msg, cap, "%05X is not an enemy here", id), false;
}

bool ShotTest(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
    if (g_role != 2) return std::snprintf(msg, cap, "the guest's test"), false;
    std::uint32_t want = v[0] > 0 ? static_cast<std::uint32_t>(v[0]) : 0;
    if (!want && g_look_id && MirrorEntity(g_look_id)) want = g_look_id;
    double sp[3] = {};
    if (!LocalPlace(reinterpret_cast<game::Entity*>(g_our_sam.load()), sp)) return std::snprintf(msg, cap, "no local Sam"), false;
    const Mirror* best = nullptr;
    double bd = 1e18;
    for (const Mirror& m : g_mirrors) {
        if (!m.frozen || (want && m.id != want)) continue;
        WorldTransform x{};
        if (!ReadXf(m.entity, x)) continue;
        const double p[3] = {x.pos.x, x.pos.y, x.pos.z};
        const double d = Dist3(p, sp);
        if (d < bd) bd = d, best = &m;
    }
    if (!best) return std::snprintf(msg, cap, "no live mirror"), false;
    return shots::EnemyShotTest(best->entity, best->id, v[1] != 0, msg, cap);
}

bool PeerDownNow() noexcept { return g_peer_down != 0; }
bool OurDownNow() noexcept { return g_our_down != 0; }
bool CutsceneNow() noexcept { return InCutscene(); }

// ---------------------------------------------------------------- round 35 S1: the shared Cliff (boss_share.cpp; game thread)
namespace {
const char* SiteSig(std::uintptr_t va) noexcept {
    for (const Site& s : kSites)
        if (s.va == va) return s.sig;
    return nullptr;
}
bool g_bs_checked = false, g_bs_ok = false;
}  // namespace
bool BossShareCheck() noexcept {
    if (g_bs_checked) return g_bs_ok;
    g_bs_checked = true;
    unsigned n = 1, ok = BossLeverCheck() ? 1u : 0u;  // the lever's 7 (Cliff's vt+0x10 / +0x48 / +0x50, his Occupied handler)
    const char* post = SiteSig(kPostToActor);
    const char* ctor = SiteSig(kOccupiedCtor);
    const char* tele = SiteSig(kActorTeleport);
    const char* setx = SiteSig(kEntitySetXf);
    const struct {
        bool good;
        const char* what;
        std::uintptr_t va;
    } kChecks[] = {
        {post && mem::CodeMatches(A(kPostToActor), post), "PostToActor", kPostToActor},
        {ctor && mem::CodeMatches(A(kOccupiedCtor), ctor), "MsgGameActorSequenceOccupied ctor", kOccupiedCtor},
        {mem::RipTarget(A(kOccupiedCtor + 5), 3, 7) == A(kOccupiedVt), "the Occupied vtable", kOccupiedVt},
        {tele && mem::CodeMatches(A(kActorTeleport), tele), "the actor teleport", kActorTeleport},
        {setx && mem::CodeMatches(A(kEntitySetXf), setx), "Entity_ExportedSetWorldTransform", kEntitySetXf},
    };
    for (const auto& c : kChecks) {
        ++n;
        if (c.good) ++ok;
        else Log("[boss] share byte check FAILED: %s at 0x%llX", c.what, static_cast<unsigned long long>(c.va));
    }
    g_bs_ok = ok == n;
    Log("[boss] share byte checks: %u/%u ok%s", ok, n, g_bs_ok ? "" : " (the shared Cliff is off in this game)");
    return g_bs_ok;
}
bool g_bh_checked = false, g_bh_ok = false;
bool BossHiggsCheck() noexcept {
    if (g_bh_checked) return g_bh_ok;
    g_bh_checked = true;
    const char* post = SiteSig(kPostToActor);
    const char* ctor = SiteSig(kOccupiedCtor);
    const char* tele = SiteSig(kActorTeleport);
    const char* setx = SiteSig(kEntitySetXf);
    unsigned n = 0, ok = 0;
    const struct {
        bool good;
        const char* what;
        std::uintptr_t va;
    } kChecks[] = {
        {post && mem::CodeMatches(A(kPostToActor), post), "PostToActor", kPostToActor},
        {ctor && mem::CodeMatches(A(kOccupiedCtor), ctor), "MsgGameActorSequenceOccupied ctor", kOccupiedCtor},
        {mem::RipTarget(A(kOccupiedCtor + 5), 3, 7) == A(kOccupiedVt), "the Occupied vtable", kOccupiedVt},
        {tele && mem::CodeMatches(A(kActorTeleport), tele), "the actor teleport", kActorTeleport},
        {setx && mem::CodeMatches(A(kEntitySetXf), setx), "Entity_ExportedSetWorldTransform", kEntitySetXf},
        {mem::CodeMatches(A(kHiggsVtSet), kHiggsVtSetSig), "the actors' transform copy (DSHiggsGameActor vt+0x10)", kHiggsVtSet},
        {mem::Q(A(kHiggsVt) + 0x10) == A(kHiggsVtSet), "DSHiggsGameActor vtable +0x10", kHiggsVt + 0x10},
        {mem::Q(A(kHiggsVt) + 0x40) == A(kActorTeleport), "DSHiggsGameActor vtable +0x40", kHiggsVt + 0x40},
        {mem::CodeMatches(A(kHiggsVtHidden), kHiggsHiddenSig), "DSHiggsGameActor vt+0x48 SetHidden", kHiggsVtHidden},
        {mem::Q(A(kHiggsVt) + 0x48) == A(kHiggsVtHidden), "DSHiggsGameActor vtable +0x48", kHiggsVt + 0x48},
        {mem::CodeMatches(A(kHiggsVtSleep), kHiggsSleepSig), "DSHiggsGameActor vt+0x50 SetSleeping", kHiggsVtSleep},
        {mem::Q(A(kHiggsVt) + 0x50) == A(kHiggsVtSleep), "DSHiggsGameActor vtable +0x50", kHiggsVt + 0x50},
        {mem::CodeMatches(A(kHiggsOccThunk), kHiggsOccThunkSig), "Higgs' Occupied handler (the thunk)", kHiggsOccThunk},
        {mem::CodeMatches(A(kHiggsOccBody), kHiggsOccBodySig), "Higgs' Occupied handler (its body)", kHiggsOccBody},
        {mem::Q(A(kHiggsOccEntry)) == A(kOccupiedRtti) && mem::Q(A(kHiggsOccEntry) + 8) == A(kHiggsOccThunk),
         "DSHiggsGameActor's message table entry {Occupied, the thunk}", kHiggsOccEntry},
    };
    for (const auto& c : kChecks) {
        ++n;
        if (c.good) ++ok;
        else Log("[boss] share Higgs byte check FAILED: %s at 0x%llX", c.what, static_cast<unsigned long long>(c.va));
    }
    g_bh_ok = ok == n;
    Log("[boss] share Higgs byte checks: %u/%u ok%s", ok, n, g_bh_ok ? "" : " (the shared Higgs is off in this game)");
    return g_bh_ok;
}
bool BossLeverRunning() noexcept { return BossLeverBusy() || g_bp.on; }
bool BossIsRealized(std::uintptr_t actor, std::uint32_t id, std::uintptr_t entity, int cls) noexcept {
    return actor && entity && BossRealized(actor, id, entity, cls) && !EntityRemoving(entity);
}
bool BossSameNow(std::uintptr_t actor, std::uint32_t id, int cls) noexcept { return BossSameActor(actor, id, cls); }
bool BossRealizedNow(std::uintptr_t actor, std::uint32_t id, int cls) noexcept {
    std::uint32_t state = 0;
    const std::uintptr_t ref = BossSameActor(actor, id, cls) ? mem::Q(actor + kActEntRef) : 0;
    return ref && mem::Rd(actor + kActState, state) && state == 2 && !EntityRemoving(ref - 0x20);
}
bool BossOccupied(std::uint32_t id, bool on) noexcept { return Post(id, kOccupiedVt, on ? 1 : 0); }
bool BossFlags(std::uintptr_t actor, std::uint32_t* f1F8, std::uint32_t* a88, std::int32_t* state, std::int32_t* phase, float* life, int cls) noexcept {
    const BossDesc* d = DescOf(cls);
    if (!d || !actor || mem::Q(actor) != A(d->vt)) return false;
    if (f1F8) *f1F8 = U32(actor + d->flags);
    if (a88) *a88 = U32(actor + kActFlags88);
    if (state) *state = d->state >= 0 ? I32(actor + static_cast<std::uintptr_t>(d->state)) : 0;
    if (phase) {
        std::uint8_t b = 0xFF;
        *phase = !d->phase_u8 ? I32(actor + d->phase) : mem::Rd(actor + d->phase, b) ? static_cast<std::int32_t>(b) : -1;
    }
    if (life) {
        float f = -1.0f;
        *life = mem::Rd(actor + d->life, f) && std::isfinite(f) ? f : -1.0f;
    }
    return true;
}
bool BossReadPlace(std::uintptr_t entity, double (&pos)[3], float* yaw) noexcept {
    WorldTransform x{};
    if (!ReadXf(entity, x)) return false;
    pos[0] = x.pos.x, pos[1] = x.pos.y, pos[2] = x.pos.z;
    if (yaw) *yaw = YawOfXf(x);
    return true;
}
// The lever's per-tick set (his vt+0x10, then Entity_ExportedSetWorldTransform): the same pair round 35's probe held him with.
bool BossPlace(std::uintptr_t actor, std::uintptr_t entity, const double (&pos)[3], float yaw, int cls) noexcept {
    const BossDesc* d = DescOf(cls);
    WorldTransform cur{};
    if (!d || !actor || !entity || !ReadXf(entity, cur)) return false;
    if (mem::Q(actor) != A(d->vt) || mem::Q(A(d->vt) + 0x10) != A(d->vt_set)) return false;
    const WorldTransform x = XfFromYaw(cur, pos, yaw);
    return ActorXf(actor, d->vt_set, x) && EntityXf(entity, x);
}
// A long jump (beyond 10 m): the actor teleport (his vt+0x10, then the realized entity's teleport).
bool BossTeleport(std::uintptr_t actor, std::uintptr_t entity, const double (&pos)[3], float yaw, int cls) noexcept {
    const BossDesc* d = DescOf(cls);
    WorldTransform cur{};
    if (!d || !actor || !entity || !ReadXf(entity, cur) || mem::Q(actor) != A(d->vt)) return false;
    return ActorXf(actor, kActorTeleport, XfFromYaw(cur, pos, yaw));
}
// +0x88 bits 0 (hidden) / 1 (asleep) in `bits` undone through his own vt+0x48 / vt+0x50 (what a release set).
bool BossShow(std::uintptr_t actor, std::uint32_t bits, int cls) noexcept {
    const BossDesc* d = DescOf(cls);
    if (!d || !actor || mem::Q(actor) != A(d->vt)) return false;
    bool ok = true;
    const std::uint32_t now = U32(actor + kActFlags88);
    if ((bits & 1u) && (now & 1u)) ok = ActorBool(actor, d->vt_hidden, 0) && ok;
    if ((bits & 2u) && (now & 2u)) ok = ActorBool(actor, d->vt_sleep, 0) && ok;
    return ok;
}
// Round 35 S2 (the hidden follow): +0x88 bit 0 set or cleared through his own vt+0x48 (only when it differs).
bool BossSetHidden(std::uintptr_t actor, bool hidden, int cls) noexcept {
    const BossDesc* d = DescOf(cls);
    if (!d || !actor || mem::Q(actor) != A(d->vt) || mem::Q(A(d->vt) + 0x48) != A(d->vt_hidden)) return false;
    if (((U32(actor + kActFlags88) & 1u) != 0) == hidden) return true;
    return ActorBool(actor, d->vt_hidden, hidden ? 1 : 0);
}
int BossStopKind() noexcept { return static_cast<int>(BossStopNow(false, 0)); }
// One of the 8 enemy pose slots for boss_share (erules::PoseAlloc::kBoss: a free one only; it yields to any MULE take).
int BorrowBossSlot(std::uintptr_t sm, bool capture) noexcept {
    if (!sm) return -1;
    const int k = g_palloc.Take(erules::PoseAlloc::kBoss, 1);
    if (k < 0) return -1;
    if (!realbody::SetEnemySlot(static_cast<unsigned>(k), sm, capture ? realbody::EnemySlotMode::capture : realbody::EnemySlotMode::apply)) {
        g_palloc.Free(k);
        return -1;
    }
    return k;
}
bool BossSlotHeld(int k, std::uintptr_t sm) noexcept {
    return k >= 0 && g_palloc.At(k) == erules::PoseAlloc::kBoss && realbody::EnemySlotModel(static_cast<unsigned>(k)) == sm;
}
void ReturnBossSlot(int k) noexcept {
    if (k < 0 || g_palloc.At(k) != erules::PoseAlloc::kBoss) return;  // a MULE took it: its own now
    realbody::SetEnemySlot(static_cast<unsigned>(k), 0, realbody::EnemySlotMode::off);
    g_palloc.Free(k);
}
// Round 35 puppet Build 1: the puppet's apply slot (erules::PoseAlloc::kPuppet: a free one below slot 7 only; it never yields).
int BorrowPuppetSlot(std::uintptr_t sm) noexcept {
    if (!sm) return -1;
    const int k = g_palloc.Take(erules::PoseAlloc::kPuppet, 1);
    if (k < 0) return -1;
    if (!realbody::SetEnemySlot(static_cast<unsigned>(k), sm, realbody::EnemySlotMode::apply)) {
        g_palloc.Free(k);
        return -1;
    }
    return k;
}
bool PuppetSlotHeld(int k, std::uintptr_t sm) noexcept {
    return k >= 0 && g_palloc.At(k) == erules::PoseAlloc::kPuppet && realbody::EnemySlotModel(static_cast<unsigned>(k)) == sm;
}
void ReturnPuppetSlot(int k) noexcept {
    if (k < 0 || g_palloc.At(k) != erules::PoseAlloc::kPuppet) return;
    realbody::SetEnemySlot(static_cast<unsigned>(k), 0, realbody::EnemySlotMode::off);  // the slot off first, then free
    g_palloc.Free(k);
}
// Round 35 puppet Build 1: XfFromYaw for the puppet (its own rotation turned about the up axis to the wanted yaw).
game::WorldTransform PlaceWithYaw(const game::WorldTransform& cur, const double (&pos)[3], float yaw) noexcept { return XfFromYaw(cur, pos, yaw); }

}  // namespace st::esync
