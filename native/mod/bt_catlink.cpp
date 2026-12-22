// Round 46 (M12 G105): bt_catlink (bt_catlink.hpp). The pure part is bt_catlink_rules.hpp.
//
// ds.exe sites (each byte-checked before use; a failed group turns off only its part, one log line):
//   measure  the catcher damage apply 0x142A68DA0 (comp, P) [D r35-catchers 5; this round: the update FUN_142A56D30 reads +0x13C
//            and never writes it, the apply is its only writer], and the MsgDamage gate's tail jump to it at 0x142A25A7F
//            (add rdx,0x20; jmp): one MinHook detour, the guest only, put in at the first pair; it touches only a comp in the
//            paired table (atomics; any thread; the game's own live comp it was called with).
//   retreat  the DsNotify post FUN_142A6CF20(cm, id, &hash, a4, a5) and the catcher command 1's call of it at 0x142A92A88 (hash
//            0x3DC0213F, id -1): the guest calls its single-id branch (FUN_142A08960(cm, id) -> FUN_14235C990) for her paired key.
//   command  the catcher command FUN_142A928C0(u8) and its manager load (0x142A928DC -> 0x147BEE060): catcher_link 3 only (hidden
//            runs), no hook (design35b X2: bt_probe 33's notify hook would keep bt_catcher's out).
//   titan    round 47 (M13 G108; no call, no hook: reads and one write): the Titan's health update 0x142A5EC50, its read of
//            [dmg+0x880] (0x142A5ECB4), its phase table read [dmg+0x8A8] with life +0x50 / max +0x54 (0x142A5F944) and its phase-floor
//            write min(lo x max + 100, h) to +0x50 (0x142A5FBCC, the 100.0f at 0x143B93074): the layout the host's Titan apply
//            relies on. Failed: the Titan is never taken (one line).
// The records and the manager come through bt_catcher / bt_sync (byte-checked there); the component through partner::
// FindComponentByName (guarded reads). Writes: the host's catcher life (+0x13C) for a relayed hit; the guest's paired catcher life
// (+0x13C) when it follows. Both with WriteProcessMemory (a stale address fails, never raises). Round 47 (M13 G108): the host's Titan
// life ([DSCatcherTitanDamageComponent+0x880]+0x50) for a relayed hit, never across its current phase entry.
// Round 47 (M13 D2, boss_hits_lethal=1): a relayed hit that would end his catcher writes it down to 0.01 only; the end itself is one
// real hematic DamageInfo handed to the catcher's entity through enemy_combat's byte-checked direct path (ecombat::BossApply: the
// game's OnHit, its damage queue, the MsgDamage gate 0x142A25A60, the apply 0x142A68DA0), so the game's own apply takes it to 0 and
// runs its death (btrules::catlink "her hit may finish his catcher"). The same path takes a hit on his Titan at its phase floor (its
// own update decides). No new ds.exe site: the delivery's sites are enemy_combat's (its kGApply group).
#include "bt_catlink.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "MinHook.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "boss_rules.hpp"
#include "boss_sync.hpp"
#include "boss_share_rules.hpp"
#include "bt_catcher.hpp"
#include "bt_catlink_rules.hpp"
#include "bt_catpuppet.hpp"
#include "bt_rules.hpp"
#include "bt_sync_internal.hpp"
#include "config.hpp"
#include "dev_tools.hpp"
#include "enemy_combat.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"

namespace st::bt::catlink {
namespace {

namespace R = st::btrules;
namespace L = st::btrules::catlink;
namespace I = st::bt::internal;
namespace S = st::bshare;
namespace B = st::boss;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using uptr = std::uintptr_t;

constexpr uptr kApplyFn = 0x142A68DA0, kGateJmp = 0x142A25A7F, kPostFn = 0x142A6CF20, kCmdFn = 0x142A928C0, kRetreatSite = 0x142A92A88,
               kCatcherGlobal = 0x147BEE060;
constexpr u32 kRetreatHash = 0x3DC0213Fu;
// DSCatcherBaseComponent [D r35-catchers 5]
constexpr uptr kMax = 0x138, kLife = 0x13C, kKey = 0x58, kParam = 0x60, kRetreat = 0x269, kGrabbed = 0x26E, kDismiss = 0x271, kTimer = 0x290,
               kStep = 0x2C4;
constexpr const char* kBaseComp = "DSCatcherBaseComponent";

enum Group : int { kGMeasure = 0, kGRetreat, kGCmd, kGTitan, kGroups };
struct Site {
    uptr va;
    const char* sig;
    const char* name;
    int group;
};
// clang-format off
constexpr Site kSites[] = {
    {kApplyFn,     "40 55 53 41 55 41 56 48 8D AC 24 58 FF FF FF 48 81 EC A8 01 00 00",                            "the catcher damage apply 0x142A68DA0", kGMeasure},
    {kGateJmp,     "48 83 C2 20 E9",                                                                               "the MsgDamage gate's tail jump to the apply (P = msg + 0x20)", kGMeasure},
    {kPostFn,      "4C 8B DC 55 53 49 8D 6B A9 48 81 EC B8 00 00 00",                                              "the catcher DsNotify post 0x142A6CF20", kGRetreat},
    {kRetreatSite, "33 C0 C7 45 B7 3F 21 C0 3D 45 33 C9 89 44 24 20 4C 8D 45 B7 BA FF FF FF FF 49 8B CA E8",       "the command 1's retreat post (0x3DC0213F, id -1)", kGRetreat},
    {kCmdFn,       "40 55 48 8D 6C 24 A9 48 81 EC D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 27 4C 8B 15", "the catcher command FUN_142A928C0", kGCmd},
};
// round 47 (M13 G108): the Titan's health update (checked on their own: the line above keeps its count for the older scenarios)
constexpr uptr kTitanUpd = 0x142A5EC50, kTitanUpd880 = 0x142A5ECB4, kTitanUpdPhase = 0x142A5F944, kTitanUpdFloor = 0x142A5FBCC, kTitan100 = 0x143B93074;
constexpr Site kTitanSites[] = {
    {kTitanUpd,      "4C 8B DC 53 57 48 81 EC 08 06 00 00",                                                         "the Titan health update 0x142A5EC50", kGTitan},
    {kTitanUpd880,   "48 8B 81 80 08 00 00",                                                                        "its read of [dmg+0x880]", kGTitan},
    {kTitanUpdPhase, "49 8B 87 A8 08 00 00 C4 C1 7A 10 41 50 C4 C1 7A 5E 49 54",                                    "its phase table [dmg+0x8A8] and life +0x50 / max +0x54", kGTitan},
    {kTitanUpdFloor, "49 8B 87 80 08 00 00 C5 FA 10 46 20 C5 FA 59 48 54 C5 F2 58 15 ?? ?? ?? ?? C5 EA 5D DE C5 FA 11 58 50", "its phase-floor write min(lo x max + 100, h)", kGTitan},
};
// clang-format on

// ---------------------------------------------------------------- state (game thread unless marked)
int g_key = 0, g_role = 0, g_level = 0, g_end_key = 0;
bool g_host_save = false, g_lethal = false, g_dev = false;
std::uint32_t g_types = L::kTypesDefault;  // round 47 (M13 G106 / G107): catcher_link_types
// The test paths (catcher_link 1, the host taking her kind-4 test hits): a hidden run, or the dev tools on a game whose saves
// are sandboxed. Never on a real save, even with dev_tools=1 (review M12: they write a real catcher's life).
bool ToolsNow() { return automation::Enabled() || (g_dev && dev::RealSaveRefusal() == nullptr); }
std::atomic<bool> g_dead{false};
bool g_checked = false, g_ok[kGroups] = {};
bool g_peer_was = false, g_titan_peer_was = false;
L::AreaMatch g_area_was = L::AreaMatch::same;  // round 47 F0: the last logged area match (the pass)

R::LineBudget g_budget;
template <class... A>
void Lg(const char* fmt, A... a) {
    if (g_budget.Take(I::NowMs())) Log(fmt, a...);
}
const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
template <class T>
T Rd(uptr a, T def) {
    T v{};
    return a && I::Read(a, v) ? v : def;
}
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
const char* TypeName(u8 class1) { return R::CatcherTypeName(class1); }

void Check() {
    if (g_checked) return;
    g_checked = true;
    for (bool& b : g_ok) b = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (I::SiteOk(s.va, s.sig)) {
            ++ok;
            continue;
        }
        g_ok[s.group] = false;
        Log("[bt] catlink: byte check FAILED: %s", s.name);
    }
    // the targets: the gate's jmp lands on the apply, the command 1's call on the post, the command's manager load on 0x147BEE060
    ++total;
    if (I::RipOk(kGateJmp + 4, 1, 5, kApplyFn)) ++ok;
    else g_ok[kGMeasure] = false, Log("[bt] catlink: byte check FAILED: the gate's jmp does not land on 0x142A68DA0");
    ++total;
    if (I::RipOk(kRetreatSite + 28, 1, 5, kPostFn)) ++ok;
    else g_ok[kGRetreat] = false, Log("[bt] catlink: byte check FAILED: the command 1's call does not land on 0x142A6CF20");
    ++total;
    if (I::RipOk(0x142A928DC, 3, 7, kCatcherGlobal)) ++ok;
    else g_ok[kGCmd] = false, Log("[bt] catlink: byte check FAILED: the command's manager load is not 0x147BEE060");
    Log("[bt] catlink: byte checks %d/%d ok; measure %s, retreat %s, command %s", ok, total, g_ok[kGMeasure] ? "ok" : "OFF", g_ok[kGRetreat] ? "ok" : "OFF",
        g_ok[kGCmd] ? "ok" : "OFF");
    // round 47 (M13 G108): the Titan's
    int tok = 0, ttot = 0;
    for (const Site& s : kTitanSites) {
        ++ttot;
        if (I::SiteOk(s.va, s.sig)) {
            ++tok;
            continue;
        }
        g_ok[kGTitan] = false;
        Log("[bt] catlink: Titan byte check FAILED: %s", s.name);
    }
    ++ttot;
    float hundred = 0;
    if (I::RipOk(kTitanUpdFloor + 17, 4, 8, kTitan100) && I::Read(I::Addr(kTitan100), hundred) && hundred == L::kTitanPhaseMargin) ++tok;
    else g_ok[kGTitan] = false, Log("[bt] catlink: Titan byte check FAILED: the phase floor's margin is not the 100.0f at 0x143B93074");
    Log("[bt] catlink: Titan byte checks %d/%d ok; the Titan apply %s", tok, ttot, g_ok[kGTitan] ? "ok" : "OFF (the Titan is never taken)");
}

// The DSCatcherBaseComponent of a record's entity ref (record +0; the entity is ref - 0x20), checked against the key (+0x58).
uptr CompOf(uptr ent_ref, u32 key) {
    if (ent_ref <= 0x20) return 0;
    const uptr comp = partner::FindComponentByName(reinterpret_cast<game::Entity*>(ent_ref - 0x20), kBaseComp);
    if (!comp || Rd<u32>(comp + kKey, 0) != key) return 0;
    return comp;
}
struct CompRead {
    bool ok = false;
    float life = -1, max = -1, param_r = -1, timer = 0;
    u8 retreat = 0, dismiss = 0, grabbed = 0;
};
CompRead ReadComp(uptr comp) {
    CompRead c;
    if (!comp) return c;
    c.life = Rd<float>(comp + kLife, -1.0f), c.max = Rd<float>(comp + kMax, -1.0f), c.timer = Rd<float>(comp + kTimer, 0.0f);
    c.retreat = Rd<u8>(comp + kRetreat, 0), c.dismiss = Rd<u8>(comp + kDismiss, 0), c.grabbed = Rd<u8>(comp + kGrabbed, 0);
    const uptr prm = Rd<uptr>(comp + kParam, 0);
    c.param_r = prm ? Rd<float>(prm + 0x20, -1.0f) : -1.0f;
    c.ok = std::isfinite(c.life) && std::isfinite(c.max) && c.max > 0.0f && c.max <= L::kLifeMax;
    return c;
}

// ---- round 47 (M13 G108): the Titan's life and phase table (DSCatcherTitanDamageComponent: [+0x880] +0x50 life, +0x54 max, +0x134
// flags; [+0x8A8] the phase table: +0x20 count, +0x28 the entry pointers, entry +0x20 lo / +0x24 hi) [D r35-amelie 2, this round]
constexpr const char* kTitanDmg = "DSCatcherTitanDamageComponent";
constexpr uptr kTDmgLife = 0x880, kTDmgPhases = 0x8A8, kTLife = 0x50, kTMax = 0x54, kTFlags = 0x134;
struct TitanRead {
    bool ok = false;
    uptr dmg = 0, obj = 0;  // the damage component; [dmg+0x880] (the Titan component +0xE0)
    float life = -1, max = -1;
    u32 flags = 0;
    L::TitanPhases ph;
};
TitanRead ReadTitan(uptr ent_ref) {
    TitanRead t;
    if (ent_ref <= 0x20) return t;
    t.dmg = partner::FindComponentByName(reinterpret_cast<game::Entity*>(ent_ref - 0x20), kTitanDmg);
    if (!t.dmg) return t;
    t.obj = Rd<uptr>(t.dmg + kTDmgLife, 0);
    if (!t.obj) return t;
    t.life = Rd<float>(t.obj + kTLife, -1.0f), t.max = Rd<float>(t.obj + kTMax, -1.0f), t.flags = Rd<u32>(t.obj + kTFlags, 0);
    const uptr tbl = Rd<uptr>(t.dmg + kTDmgPhases, 0);
    const int n = tbl ? Rd<int>(tbl + 0x20, 0) : 0;
    const uptr arr = tbl ? Rd<uptr>(tbl + 0x28, 0) : 0;
    if (arr && n >= 1 && n <= L::kTitanPhaseMax) {
        t.ph.n = n;
        for (int i = 0; i < n; ++i) {
            const uptr e = Rd<uptr>(arr + 8u * static_cast<uptr>(i), 0);
            if (!e) {
                t.ph.n = 0;
                break;
            }
            t.ph.lo[i] = Rd<float>(e + 0x20, -1.0f), t.ph.hi[i] = Rd<float>(e + 0x24, -1.0f);
        }
    }
    t.ok = L::LifeOk(t.life, t.max);
    return t;
}
void TitanPhasesText(const L::TitanPhases& ph, char* out, std::size_t cap) {
    std::size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < ph.n && k + 1 < cap; ++i)
        k += static_cast<std::size_t>(std::snprintf(out + k, cap - k, "%s%.3f-%.3f", i ? " " : "", static_cast<double>(ph.lo[i]), static_cast<double>(ph.hi[i])));
    if (!ph.n) std::snprintf(out, cap, "unknown");
}

constexpr int kOwnCap = 16;
catcher::OwnRecord g_own[kOwnCap];
int ReadOwn() {
    const int n = catcher::OwnRecords(g_own, kOwnCap);
    return n < 0 ? 0 : n;
}
const catcher::OwnRecord* OwnByKey(int n, u32 key) {
    for (int i = 0; i < n; ++i)
        if (g_own[i].key == key) return &g_own[i];
    return nullptr;
}

// ---------------------------------------------------------------- BHT1 out
unsigned g_bht_sent = 0, g_bht_unsent = 0;
bool SendBht(const S::Bht& h) {
    std::uint8_t out[S::kBhtSize];
    const std::size_t n = S::EncodeBht(h, out, sizeof(out));
    if (n && link::SendCombat(out, n)) return ++g_bht_sent, true;
    ++g_bht_unsent;
    return false;
}

// ================================================================ the host: one hit on his catcher (hers relayed, or a test)
L::SeqRing g_seqs;
L::Rate g_rate;
unsigned g_h_applied = 0, g_h_refused = 0, g_h_dup = 0, g_h_tests = 0;
// ---- round 47 (M13 D2): the finishes (boss_hits_lethal=1). A relayed hit that would end his catcher left it at 0.01; one real
// hematic DamageInfo through the game's own damage path ends it (L::FinishNext at the host's tick). Keyed by the record key AND its
// component (keys are reused after a load: review lesson 7); cleared on a load.
struct Fin {
    u32 key = 0;
    uptr comp = 0;
    u8 class1 = 0;
    u16 her_attack = 0;   // her hit's attack (kind 3), 0 for a test hit
    u32 seq = 0;          // her hit seq (0: a local test)
    unsigned tries = 0;
    double next_ms = 0, start_ms = 0;
    bool pending = false, spent = false;
};
constexpr int kFinCap = 8;
Fin g_fin[kFinCap];
unsigned g_fin_started = 0, g_fin_done = 0, g_fin_gone = 0, g_fin_spent = 0, g_fin_hits = 0, g_fin_hit_fail = 0, g_titan_game_hits = 0;
Fin* FinOf(u32 key, uptr comp) {
    for (Fin& f : g_fin)
        if ((f.pending || f.spent) && f.key == key && f.comp == comp) return &f;
    return nullptr;
}
void ForgetFinishes(const char* why) {
    unsigned n = 0;
    for (Fin& f : g_fin) {
        if (f.pending) ++n;
        f = Fin{};
    }
    if (n) Log("[bt] catlink: host: %u finish(es) dropped (%s): nothing more is sent to the game", n, why);
}
bool StartFinish(u32 key, uptr comp, u8 class1, u16 her_attack, u32 seq, double now) {
    Fin* slot = FinOf(key, comp);  // a spent one of this catcher is taken again (its life went above 0.01 meanwhile)
    for (int i = 0; !slot && i < kFinCap; ++i)
        if (!g_fin[i].pending && !g_fin[i].spent) slot = &g_fin[i];
    for (int i = 0; !slot && i < kFinCap; ++i)
        if (!g_fin[i].pending) slot = &g_fin[i];  // the oldest spent one goes
    if (!slot) return false;
    *slot = Fin{};
    slot->key = key, slot->comp = comp, slot->class1 = class1, slot->her_attack = her_attack, slot->seq = seq;
    slot->pending = true, slot->start_ms = now, slot->next_ms = now;  // its first game hit at the next tick
    ++g_fin_started;
    return true;
}
// Round 47 (M13 G108): one apply on this game's Titan record `key` (the Titan's own life, never across its current phase entry).
L::TitanWhy g_titan_why = L::TitanWhy::values;  // the last Titan apply's TitanHostApply result (its log line)
double g_titan_game_ms = -1e18;
L::HostR HostApplyTitan(const catcher::OwnRecord* r, u32 key, L::HostIn in, bool her, u32 seq, u16 attack, float* before, float* after) {
    const TitanRead t = ReadTitan(r->ent_ref);
    const uptr comp = CompOf(r->ent_ref, key);  // a base component on the Titan's entity, if any: its dismiss
    const CompRead c = ReadComp(comp);
    in.found = t.ok;
    in.type_ok = L::TitanTakes(r->class1, g_types) && g_ok[kGTitan] && L::TitanPhasesOk(t.ph);
    in.active = r->entity && !r->inactive && !c.dismiss;
    in.life = t.life, in.max = t.max;
    *before = t.life;
    g_titan_why = L::TitanWhy::values;
    L::HostR res = L::HostGate(in);
    if (res != L::HostR::applied) return res;
    const float d = L::CapAmount(in.amount, t.max);
    const L::TitanNew nw = L::TitanHostApply(t.life, t.max, d, g_lethal, t.ph);
    g_titan_why = nw.why;
    if (nw.why == L::TitanWhy::at_floor) {
        // round 47 (M13 D2): boss_hits_lethal=1: the hit goes to the game's own damage path (its own phase rules decide), at most 1 a second
        const double now = I::NowMs();
        if (!L::TitanGameHitDue(g_lethal, nw.why, now, g_titan_game_ms)) return L::HostR::phase_floor;
        g_titan_game_ms = now;
        g_rate.Note(now);
        ecombat::BossApplyIn ai;
        ai.entity = r->ent_ref - 0x20;
        ai.attack = L::FinishAttackOf(her ? attack : 0, 0);
        ai.amount = d;
        ai.owner_mode = 2;  // no owner: a blast's damage falls off from its owner's place (FUN_14298C7E0)
        for (int k = 0; k < 3; ++k) ai.point[k] = r->pos[k];
        char why[128] = "";
        const int ar = ecombat::BossApply(ai, nullptr, why, sizeof(why));
        Lg("[bt] catlink: host: Titan %05X at its phase floor (life %.1f): her hit #%u handed to the game's own damage path (attack 0x%X, %.1f): %s%s%s", key,
           static_cast<double>(t.life), seq, static_cast<unsigned>(ai.attack), static_cast<double>(d), ar == 1 ? "delivered" : ar < 0 ? "FAULTED" : "not delivered",
           why[0] ? ": " : "", why);
        if (ar != 1) return L::HostR::failed;
        ++g_titan_game_hits;
        *after = t.life;
        if (her) g_seqs.Add(seq);
        return L::HostR::game_hit;
    }
    if (nw.why == L::TitanWhy::values) return L::HostR::values;
    g_rate.Note(I::NowMs());
    if (!I::Write(t.obj + kTLife, nw.life)) return L::HostR::failed;
    const float back = Rd<float>(t.obj + kTLife, -1.0f);
    *after = back;
    if (!(back <= nw.life + 0.001f)) return L::HostR::failed;  // his own hit may land between: anything at or below holds
    if (her) g_seqs.Add(seq);
    return L::HostR::applied;
}

// One apply on this game's catcher `key` (her relayed hit: her = true; a local test: her = false). Fills life before / after.
// *finish: round 47 (M13 D2): the hit left it at 0.01 and its finish (the game's own hit) is on its way.
L::HostR HostApplyKey(u32 key, float amount, bool measured, bool test, bool her, u32 seq, u16 attack, float* before, float* after, bool* finish) {
    *before = *after = -1.0f;
    *finish = false;
    L::HostIn in;
    in.on = her ? (g_key >= 1 && scene::PeerTakesCatcherLink()) : (g_key >= 1);
    in.measured = measured, in.test = test, in.tools = ToolsNow();
    in.dup = her && g_seqs.Seen(seq);
    const int n = ReadOwn();
    const catcher::OwnRecord* r = OwnByKey(n, key);
    in.amount = amount, in.rate_ok = g_rate.Ok(I::NowMs()), in.lethal = g_lethal;
    if (r && r->class1 == L::kClass1Titan) return HostApplyTitan(r, key, in, her, seq, attack, before, after);  // round 47 (M13 G108)
    const uptr comp = r ? CompOf(r->ent_ref, key) : 0;
    const CompRead c = ReadComp(comp);
    in.found = comp != 0 && c.ok;
    in.type_ok = r && L::Linkable(r->class1, g_types);  // round 47: the types in catcher_link_types (never the Titan)
    in.active = r && r->entity && !r->inactive && !c.dismiss;  // retreating by distance (+0x269) still takes hits in the game; told to go (+0x271) not
    in.life = c.life, in.max = c.max, in.amount = amount;
    in.rate_ok = g_rate.Ok(I::NowMs());
    in.lethal = g_lethal;
    if (const Fin* f = comp ? FinOf(key, comp) : nullptr) in.finishing = f->pending, in.finish_spent = f->spent;  // round 47 (M13 D2)
    *before = c.life;
    L::HostR res = L::HostGate(in);
    if (res != L::HostR::applied) return res;
    const float d = L::CapAmount(amount, c.max);
    const L::HostPlan pl = L::HostPlanOf(c.life, d, g_lethal);
    const double now = I::NowMs();
    g_rate.Note(now);
    if (pl.life < c.life) {  // a finish of a catcher already at 0.01 (a spent finish taken again) writes nothing
        if (!I::Write(comp + kLife, pl.life)) return L::HostR::failed;
    }
    const float back = Rd<float>(comp + kLife, -1.0f);
    *after = back;
    // the game's own hit may land between the write and the read: anything at or below the written value holds
    if (!(back <= pl.life + 0.001f)) return L::HostR::failed;
    if (pl.finish && back > 0.0f) {  // round 47 (M13 D2): the end is the game's own (the next tick hands it the finishing hit)
        if (!StartFinish(key, comp, r->class1, her && !test ? attack : 0, her ? seq : 0, now))
            Log("[bt] catlink: %s: his %s %05X left at %.2f: no finish slot free (his own hit ends it)", RoleName(), TypeName(r->class1), key, static_cast<double>(back));
        else
            *finish = true;
    }
    if (her) g_seqs.Add(seq);
    return L::HostR::applied;
}

// Round 47 (M13 D2): the host's finishes, at the BT tick (the host or solo; game thread).
void HostTick(double now) {
    bool any = false;
    for (const Fin& f : g_fin) any = any || f.pending;
    if (!any) return;
    const int n = ReadOwn();
    for (Fin& f : g_fin) {
        if (!f.pending) continue;
        const catcher::OwnRecord* r = OwnByKey(n, f.key);
        const uptr comp = r ? CompOf(r->ent_ref, f.key) : 0;
        const CompRead c = ReadComp(comp == f.comp ? comp : 0);
        L::FinishIn in;
        in.present = r && comp && comp == f.comp;
        in.active = in.present && r->entity && !r->inactive && !c.dismiss;
        in.life = c.ok ? c.life : -1.0f;
        in.tries = f.tries, in.now_ms = now, in.next_ms = f.next_ms;
        const L::FinishAct act = L::FinishNext(in);
        if (act == L::FinishAct::wait) continue;
        if (act == L::FinishAct::done) {
            ++g_fin_done;
            Log("[bt] catlink: %s: his %s %05X FINISHED by the game's own apply (life %.2f after %u game hit(s), %.0f ms; her hit #%u): its death and DEFEAT "
                "are the game's",
                RoleName(), TypeName(f.class1), f.key, static_cast<double>(in.life), f.tries, now - f.start_ms, f.seq);
            f = Fin{};
            continue;
        }
        if (act == L::FinishAct::gone) {
            ++g_fin_gone;
            Log("[bt] catlink: %s: his %s %05X finish ended: the catcher is %s (after %u game hit(s))", RoleName(), TypeName(f.class1), f.key,
                in.present ? "no longer live (retreating or gone)" : "gone from the records", f.tries);
            f = Fin{};
            continue;
        }
        if (act == L::FinishAct::gave_up) {
            ++g_fin_spent;
            f.pending = false, f.spent = true;
            Log("[bt] catlink: %s: his %s %05X NOT finished: %u game hit(s) did not end it (life %.2f): left there, his own hit ends it", RoleName(), TypeName(f.class1),
                f.key, f.tries, static_cast<double>(in.life));
            continue;
        }
        // deliver: one real hematic DamageInfo on the catcher's entity, through the game's own damage path
        ecombat::BossApplyIn ai;
        ai.entity = r->ent_ref - 0x20;
        ai.attack = L::FinishAttackOf(f.her_attack, f.tries);
        ai.amount = L::kFinishAmount;
        ai.owner_mode = 2;  // no owner: a blast's damage falls off from its owner's place (FUN_14298C7E0: her body may stand far away)
        for (int k = 0; k < 3; ++k) ai.point[k] = r->pos[k];
        char why[128] = "";
        const int ar = ecombat::BossApply(ai, nullptr, why, sizeof(why));
        ++f.tries;
        f.next_ms = now + L::kFinishWaitMs;
        if (ar == 1) ++g_fin_hits;
        else ++g_fin_hit_fail;
        Log("[bt] catlink: %s: his %s %05X finish: game hit #%u (attack 0x%X%s, %.0f) %s%s%s", RoleName(), TypeName(f.class1), f.key, f.tries,
            static_cast<unsigned>(ai.attack), f.her_attack && f.tries == 1 ? ", her hit's" : "", static_cast<double>(ai.amount),
            ar == 1 ? "handed to the game's own damage path (OnHit)" : ar < 0 ? "FAULTED" : "not delivered", why[0] ? ": " : "", why);
        if (ar < 0) f.tries = L::kFinishTries;  // the boss apply stopped itself: no more tries
    }
}

void HostHit(const S::Bht& h) {
    float before = -1, after = -1;
    bool finish = false;
    const bool measured = (h.flags & S::kBhtMeasured) != 0, test = h.kind == 4;
    const L::HostR r = HostApplyKey(h.actor_id, h.amount, measured, test, true, h.hit_seq, h.attack, &before, &after, &finish);
    if (r == L::HostR::applied || r == L::HostR::game_hit) ++g_h_applied;
    else if (r == L::HostR::dup) ++g_h_dup;
    else ++g_h_refused;
    char kind[48];
    if (test) std::snprintf(kind, sizeof(kind), "kind 4 test");
    else std::snprintf(kind, sizeof(kind), "kind 3 her hit, attack 0x%X", static_cast<unsigned>(h.attack));  // round 47 (M13 D2)
    if (r == L::HostR::applied)
        Lg("[bt] catlink: host: her hit #%u on %s %05X (%s, %.1f measured%s): applied (life %.1f -> %.1f)%s%s", h.hit_seq, B::ClassName(h.cls), h.actor_id,
           kind, static_cast<double>(h.amount), L::CapAmount(h.amount, 100.0f) < h.amount ? ", capped" : "",
           static_cast<double>(before), static_cast<double>(after),
           h.cls == B::Class::titan && g_titan_why == L::TitanWhy::clamped ? " (held at the Titan's phase floor)" : "",
           finish ? " (boss_hits_lethal=1: it ends it: the game's own finishing hit next)" : "");
    else if (r == L::HostR::game_hit)
        Lg("[bt] catlink: host: her hit #%u on %s %05X (%s, %.1f): %s", h.hit_seq, B::ClassName(h.cls), h.actor_id, test ? "kind 4 test" : "kind 3 her hit",
           static_cast<double>(h.amount), L::HostRText(r));
    else
        Lg("[bt] catlink: host: her hit #%u on %s %05X (%s, %.1f): refused (%s)", h.hit_seq, B::ClassName(h.cls), h.actor_id, test ? "kind 4 test" : "her hit",
           static_cast<double>(h.amount), L::HostRText(r));
    S::Bht res;
    res.type = S::kBhtResult;
    res.cls = h.cls;
    res.result = static_cast<S::HitR>(L::HitRByte(r));
    res.actor_id = h.actor_id;
    res.hit_seq = h.hit_seq;
    res.attack = h.attack;
    res.kind = h.kind >= 1 && h.kind <= 4 ? h.kind : 4;
    res.flags = static_cast<u8>(h.flags & S::kBhtKnown);
    res.amount = h.amount;
    res.life_before = std::isfinite(before) && std::fabs(before) < S::kSbsLifeMax ? before : -1.0f;
    res.life_after = std::isfinite(after) && std::fabs(after) < S::kSbsLifeMax ? after : (r == L::HostR::applied ? -1.0f : res.life_before);
    SendBht(res);
}

// ================================================================ the guest
// ---- the measure detour (any thread: atomics and a lock-free ring only)
using ApplyFn = void (*)(u64, u64);
ApplyFn g_apply = nullptr;
std::atomic<bool> g_pass{false};
bool g_hook_tried = false, g_hook_in = false;
char g_hook_why[96] = "not yet (it goes in at the first pair)";
struct Slot {
    std::atomic<uptr> comp{0};
    std::atomic<u32> her_key{0};
};
Slot g_slots[L::kPairMax];
std::atomic<unsigned> g_det_calls{0}, g_det_lost{0};
struct Ev {
    u32 her_key = 0;
    float raised = 0, after = 0, before = 0;
    u16 attack = 0;  // round 47 (M13 D2): her hit's attack (its context's resource +0x20, else P+0x0C), 0 unread
};
constexpr unsigned kRing = 32;  // bt_catcher's Vyukov bounded MPMC ring; the Tick is the only consumer
struct Cell {
    std::atomic<unsigned> seq;
    Ev e;
};
Cell g_ring[kRing];
std::atomic<unsigned> g_enq{0};
unsigned g_deq = 0;
bool g_ring_init = false;
void RingInit() {
    if (g_ring_init) return;
    for (unsigned i = 0; i < kRing; ++i) g_ring[i].seq.store(i, std::memory_order_relaxed);
    g_ring_init = true;
}
void Push(const Ev& e) noexcept {
    unsigned pos = g_enq.load(std::memory_order_relaxed);
    for (;;) {
        Cell& c = g_ring[pos % kRing];
        const unsigned seq = c.seq.load(std::memory_order_acquire);
        const int dif = static_cast<int>(seq - pos);
        if (dif == 0) {
            if (g_enq.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                c.e = e;
                c.seq.store(pos + 1, std::memory_order_release);
                return;
            }
        } else if (dif < 0) {
            g_det_lost.fetch_add(1, std::memory_order_relaxed);
            return;
        } else {
            pos = g_enq.load(std::memory_order_relaxed);
        }
    }
}
bool Pop(Ev* out) noexcept {
    if (!g_ring_init) return false;
    Cell& c = g_ring[g_deq % kRing];
    const unsigned seq = c.seq.load(std::memory_order_acquire);
    if (static_cast<int>(seq - (g_deq + 1)) != 0) return false;
    *out = c.e;
    c.seq.store(g_deq + kRing, std::memory_order_release);
    ++g_deq;
    return true;
}
// Round 47 (M13 D2): the attack of a DamageInfo P (the apply's second argument): its holder [P+0x28] -> the context ref [+0x18]
// (the context = ref - 0x20) -> its parameter block (context + 0x120): the attack resource [+0x18] with its id at +0x20, else the
// u16 at +0x0C (enemy_combat's ReadHit reads the same). ReadProcessMemory only (any thread; a stale pointer reads nothing).
u16 AttackOfP(uptr p) noexcept {
    uptr holder = 0, cref = 0, res = 0;
    if (!p || !I::Read(p + 0x28, holder) || !holder || !I::Read(holder + 0x18, cref) || cref <= 0x20) return 0;
    const uptr prm = cref - 0x20 + 0x120;
    u16 a = 0;
    if (I::Read(prm + 0x18, res) && res && I::Read(res + 0x20, a) && L::HerAttackUsable(a)) return a;
    a = 0;
    return I::Read(prm + 0x0C, a) && L::HerAttackUsable(a) ? a : 0;
}
// The game calls this with a live comp (it is about to read and write it itself): plain loads and stores on that comp only.
void ApplyDetour(u64 comp, u64 p) {
    int s = -1;
    if (comp && !g_pass.load(std::memory_order_relaxed))
        for (int i = 0; i < L::kPairMax; ++i)
            if (g_slots[i].comp.load(std::memory_order_acquire) == comp) {
                s = i;
                break;
            }
    if (s < 0) return g_apply(comp, p);
    g_det_calls.fetch_add(1, std::memory_order_relaxed);
    volatile float* life = reinterpret_cast<volatile float*>(comp + kLife);
    volatile float* step = reinterpret_cast<volatile float*>(comp + kStep);
    const float mx = *reinterpret_cast<volatile float*>(comp + kMax);
    if (!(mx > 0.0f && mx <= L::kLifeMax)) return g_apply(comp, p);
    const float before = *life, step0 = *step;
    *life = mx;  // raised: one hit below max cannot reach the death branch, and the drop is the whole hit
    g_apply(comp, p);
    const float after = *life;
    if (after > 0.0f) {  // put back (a one-shot: its death branch ran: left as the game left it)
        *life = before;
        *step = step0;
    }
    Ev e;
    e.her_key = g_slots[s].her_key.load(std::memory_order_relaxed), e.raised = mx, e.after = after, e.before = before;
    e.attack = AttackOfP(static_cast<uptr>(p));
    Push(e);
}
void HookIn() {
    if (g_hook_tried || g_dead.load()) return;
    g_hook_tried = true;
    if (!g_ok[kGMeasure]) {
        std::snprintf(g_hook_why, sizeof(g_hook_why), "off: its byte checks failed");
        Log("[bt] catlink: guest: measure detour not in: %s; her hits on a paired catcher are not relayed", g_hook_why);
        return;
    }
    char msg[128] = "";
    if (!I::MhInit(msg, sizeof(msg))) {
        std::snprintf(g_hook_why, sizeof(g_hook_why), "off: %s", msg);
        Log("[bt] catlink: guest: measure detour not in: %s", msg);
        return;
    }
    RingInit();
    void* target = reinterpret_cast<void*>(I::Addr(kApplyFn));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&ApplyDetour), reinterpret_cast<void**>(&g_apply));
    if (st == MH_OK) st = MH_EnableHook(target);
    g_hook_in = st == MH_OK;
    if (g_hook_in) {
        std::snprintf(g_hook_why, sizeof(g_hook_why), "in");
        Log("[bt] catlink: guest: measure detour on the catcher apply 0x142A68DA0 in (her paired catchers only: raised, applied, measured, put back)");
    } else {
        std::snprintf(g_hook_why, sizeof(g_hook_why), "off: %s", MH_StatusToString(st));
        Log("[bt] catlink: guest: measure detour not in: %s", g_hook_why);
    }
}

// ---- the retreat (game thread)
bool SehPost(uptr fn, uptr cm, u32 id, const u32* hash) noexcept {
    __try {
        reinterpret_cast<void (*)(uptr, u32, const u32*, u32, u32)>(fn)(cm, id, hash, 0, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool SehCmd(uptr fn, u8 cmd) noexcept {
    __try {
        reinterpret_cast<void (*)(u8)>(fn)(cmd);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
unsigned g_retreats = 0, g_retreat_fail = 0;
bool Retreat(u32 her_key, const char* why) {
    if (!g_ok[kGRetreat] || g_dead.load()) {
        Lg("[bt] catlink: guest: her catcher %05X NOT retreated (%s): %s", her_key, why, g_dead.load() ? "stopped" : "the retreat's byte checks failed");
        return false;
    }
    const uptr cm = I::CatcherMgr();
    if (!cm) return Lg("[bt] catlink: guest: her catcher %05X NOT retreated (%s): no catcher manager", her_key, why), false;
    static const u32 hash = kRetreatHash;
    if (!SehPost(I::Addr(kPostFn), cm, her_key, &hash)) {
        ++g_retreat_fail;
        Log("[bt] catlink: guest: her catcher %05X retreat FAULTED (%s)", her_key, why);
        return false;
    }
    ++g_retreats;
    Lg("[bt] catlink: guest: her catcher %05X told to retreat (%s): the single-target DsNotify 0x3DC0213F (GONE follows, no mission notify)", her_key, why);
    return true;
}

// ---- the pairs
struct Live {
    L::Pair p;
    uptr comp = 0;
    float last_target = -1, logged = -1;
    L::HisLife his;  // r20: when his ended (L::HisEnded)
    unsigned follows = 0;
};
Live g_pairs[L::kPairMax];
int g_np = 0;
// Her catchers told to retreat: the record key AND its component, since a later bring (or a reload) numbers its catchers
// with the same keys (0E001..): only that same catcher is 'already retreated' (review M12). Cleared on a load.
struct Retreated {
    u32 key = 0;
    uptr comp = 0;
};
Retreated g_retreated[16] = {};
unsigned g_nret = 0;
bool RetreatedAlready(u32 k, uptr comp) {
    for (unsigned i = 0; i < g_nret && i < 16; ++i)
        if (g_retreated[i].key == k && g_retreated[i].comp == comp) return true;
    return false;
}
void NoteRetreated(u32 k, uptr comp) { g_retreated[g_nret++ % 16] = Retreated{k, comp}; }
void ForgetRetreated() {
    for (Retreated& r : g_retreated) r = Retreated{};
    g_nret = 0;
}
unsigned g_pair_on = 0, g_pair_off = 0, g_follow_writes = 0, g_measured = 0, g_relayed = 0, g_meas_refused = 0, g_g_results = 0;
unsigned g_real_tests = 0, g_real_none = 0;  // round 47 (M13 D2): catcher_link 6, and its hits that did no damage
double g_real_test_ms = -1e18;
u32 g_hit_seq = 0;
double g_gate_ms = -1e18;

void PublishSlots() {
    for (int i = 0; i < L::kPairMax; ++i) {
        const bool on = i < g_np && g_pairs[i].comp;
        g_slots[i].her_key.store(on ? g_pairs[i].p.her_key : 0, std::memory_order_relaxed);
        g_slots[i].comp.store(on ? g_pairs[i].comp : 0, std::memory_order_release);
    }
}
void DropAll(const char* why, bool retreat) {
    for (int i = 0; i < g_np; ++i) {
        ++g_pair_off;
        Lg("[bt] catlink: guest: unpaired %s host %05X <-> hers %05X (%s)", TypeName(g_pairs[i].p.class1), g_pairs[i].p.host_key, g_pairs[i].p.her_key, why);
        if (retreat && !RetreatedAlready(g_pairs[i].p.her_key, g_pairs[i].comp)) {
            NoteRetreated(g_pairs[i].p.her_key, g_pairs[i].comp);
            Retreat(g_pairs[i].p.her_key, why);
        }
    }
    g_np = 0;
    PublishSlots();
}

// ---- r20 (catcher_end=1): hers ends with his. A pair whose host catcher ended leaves the pair table (her hits on it are no longer
// measured, its life no longer written) and its own list ends it: life 0.01, then one real hematic hit through the game's OnHit
// (ecombat::GuestFinishHit), so the game's own apply runs its death. Keyed by the record key AND the component; cleared on a load.
struct End {
    u32 key = 0, host_key = 0;
    uptr comp = 0;
    u8 class1 = 0;
    unsigned tries = 0;
    double start_ms = 0, next_ms = 0;
    bool pending = false, used = false;  // used: his record is still in the view and is never paired or drawn again
};
constexpr int kEndCap = 8;
End g_ends[kEndCap];
unsigned g_end_started = 0, g_end_done = 0, g_end_gone = 0, g_end_retreat = 0;
void ForgetEnds() {
    for (End& e : g_ends) e = End{};
}
bool HostEnded(u32 host_key) {
    for (const End& e : g_ends)
        if (e.used && e.host_key == host_key) return true;
    return false;
}
void StartEnd(const L::Pair& p, uptr comp, const char* why, double now) {
    End* slot = nullptr;
    for (End& e : g_ends)
        if (!e.used && !slot) slot = &e;
    if (!slot)
        for (End& e : g_ends)
            if (!e.pending && !slot) slot = &e;
    if (!slot) return void(Retreat(p.her_key, "too many endings at once"));
    *slot = End{};
    slot->key = p.her_key, slot->host_key = p.host_key, slot->comp = comp, slot->class1 = p.class1;
    slot->start_ms = slot->next_ms = now, slot->pending = slot->used = true;
    NoteRetreated(p.her_key, comp);  // never paired again
    ++g_end_started, ++g_pair_off;
    Log("[bt] catlink: guest: the host's %s %05X ended (%s): her %s %05X ends too: the pair is over, the game's own finishing hit next", TypeName(p.class1), p.host_key,
        why, TypeName(p.class1), p.her_key);
}
void EndTick(double now) {
    bool any = false;
    for (const End& e : g_ends) any = any || e.pending;
    if (!any) return;
    const int n = ReadOwn();
    for (End& e : g_ends) {
        if (!e.pending) continue;
        const catcher::OwnRecord* r = OwnByKey(n, e.key);
        const uptr comp = r ? CompOf(r->ent_ref, e.key) : 0;
        const CompRead c = ReadComp(comp == e.comp ? comp : 0);
        L::FinishIn in;
        in.present = r && comp && comp == e.comp;
        in.active = in.present && r->entity && !r->inactive && !c.dismiss;
        in.life = c.ok ? c.life : -1.0f;
        in.tries = e.tries, in.now_ms = now, in.next_ms = e.next_ms;
        const L::FinishAct act = L::FinishNext(in);
        if (act == L::FinishAct::wait) continue;
        if (act == L::FinishAct::done) {
            ++g_end_done, e.pending = false;
            Log("[bt] catlink: guest: her %s %05X ENDED with the host's (life %.2f after %u game hit(s), %.0f ms): its death is the game's own", TypeName(e.class1), e.key,
                static_cast<double>(in.life), e.tries, now - e.start_ms);
            continue;
        }
        if (act == L::FinishAct::gone) {
            ++g_end_gone, e.pending = false;
            Log("[bt] catlink: guest: her %s %05X is %s: nothing left to end (after %u game hit(s))", TypeName(e.class1), e.key,
                in.present ? "no longer live" : "gone from the records", e.tries);
            continue;
        }
        if (act == L::FinishAct::gave_up) {
            ++g_end_retreat, e.pending = false;
            Log("[bt] catlink: guest: her %s %05X NOT ended by %u game hit(s) (life %.2f): it retreats instead", TypeName(e.class1), e.key, e.tries, static_cast<double>(in.life));
            Retreat(e.key, "the host's catcher ended");
            continue;
        }
        if (c.ok && c.life > L::kEndLife) I::Write(comp + kLife, L::kEndLife);  // any hematic damage ends it then
        char why[128] = "";
        const u16 attack = L::FinishAttackOf(0, e.tries);
        const int ar = ecombat::GuestFinishHit(r->ent_ref - 0x20, attack, r->pos, why, sizeof(why));
        ++e.tries;
        e.next_ms = now + L::kFinishWaitMs;
        Log("[bt] catlink: guest: her %s %05X: game hit #%u (attack 0x%X) %s%s%s", TypeName(e.class1), e.key, e.tries, static_cast<unsigned>(attack),
            ar == 1 ? "handed to the game's own damage path (OnHit)" : ar < 0 ? "FAULTED" : "not delivered", why[0] ? ": " : "", why);
        if (ar < 0) e.tries = L::kFinishTries;  // no more hits: it retreats at the next step
    }
}

bool SendHit(u32 host_key, u8 class1, float amount, bool test, u32* seq_out, u16 attack = 0) {
    S::Bht h;
    h.type = S::kBhtHit;
    h.cls = L::BossClassOf(class1);
    h.actor_id = host_key;
    h.hit_seq = ++g_hit_seq;
    h.attack = attack;  // round 47 (M13 D2): her real hit's attack (the host's finishing game hit takes it first)
    h.kind = test ? 4 : 3;
    h.flags = S::kBhtMeasured;
    h.amount = amount;
    if (seq_out) *seq_out = h.hit_seq;
    return SendBht(h);
}

constexpr int kViewCap = 8;
catcher::PartnerCatcher g_view[kViewCap];
L::Cat g_hc[kViewCap];
int g_nh = 0;
int ReadHost() {
    const int n = catcher::PartnerCatchers(g_view, kViewCap);
    g_nh = 0;
    for (int i = 0; i < n && i < kViewCap; ++i) {
        L::Cat& c = g_hc[g_nh++];
        c = L::Cat{};
        c.key = g_view[i].key, c.class1 = g_view[i].class1, c.hp = g_view[i].hp;
        c.active = (g_view[i].flags & R::kCfCombat) != 0 && !(g_view[i].flags & R::kCfDefeated) && !HostEnded(c.key);
        for (int j = 0; j < 3; ++j) c.pos[j] = g_view[i].pos[j];
        c.pos_ok = std::isfinite(c.pos[0]) && std::isfinite(c.pos[1]) && std::isfinite(c.pos[2]) &&
                   (std::fabs(c.pos[0]) > 0.001 || std::fabs(c.pos[1]) > 0.001 || std::fabs(c.pos[2]) > 0.001);
    }
    return g_nh;
}

// Round 47 F0 (review lesson 10): her area against the host's (his scene AREA and his BST1, each when fresh): btrules::catlink::
// AreaMatchOf. The values for the log (-1 unknown).
L::AreaMatch HostAreaMatch(double now, int* mine, int* host_scene, int* host_bst) {
    std::uint16_t a = 0;
    *mine = game::ReadArea(&a) ? static_cast<int>(a) : -1;
    scenerules::AreaMsg msg;
    *host_scene = scene::HostArea(now, &msg, nullptr) ? static_cast<int>(msg.area) : -1;
    std::uint16_t b = 0;
    *host_bst = bosssync::PartnerArea(now, &b) ? static_cast<int>(b) : -1;
    return L::AreaMatchOf(*mine, *host_scene, *host_bst);
}

// Test hits queued by catcher_link 2 (one per 300 ms).
struct TestQ {
    int left = 0;
    float amount = 0;
    double next_ms = 0;
} g_tq;

void GuestTick(const TickCtx& c) {
    const double now = c.now_ms;
    if (!c.loading) EndTick(now);
    // her measured hits: relayed while the pair holds
    Ev e;
    while (Pop(&e)) {
        const L::Measured m = L::Measure(e.raised, e.after);
        int k = -1;
        for (int i = 0; i < g_np; ++i)
            if (g_pairs[i].p.her_key == e.her_key) k = i;
        if (m.why != L::MeasureWhy::ok || k < 0) {
            if (m.why != L::MeasureWhy::none) {
                ++g_meas_refused;
                Lg("[bt] catlink: guest: her hit on her catcher %05X: %s%s", e.her_key, L::MeasureWhyText(m.why), k < 0 ? " (no longer paired)" : "");
            } else if (now - g_real_test_ms < 3000.0) {  // round 47 (M13 D2): a real test hit that did no damage, said once each
                ++g_real_none;
                Lg("[bt] catlink: guest: her hit on her catcher %05X (attack 0x%X): %s (raised %.2f, after %.2f; no damage #%u)", e.her_key,
                   static_cast<unsigned>(e.attack), L::MeasureWhyText(m.why), static_cast<double>(e.raised), static_cast<double>(e.after), g_real_none);
            }
            continue;
        }
        ++g_measured;
        u32 seq = 0;
        const bool sent = SendHit(g_pairs[k].p.host_key, g_pairs[k].p.class1, m.d, false, &seq, e.attack);
        if (sent) ++g_relayed;
        Lg("[bt] catlink: guest: her hit #%u on her %s %05X: %.2f measured (attack 0x%X; her life %.1f kept), relayed for the host's %05X: %s", seq,
           TypeName(g_pairs[k].p.class1), e.her_key, static_cast<double>(m.d), static_cast<unsigned>(e.attack), static_cast<double>(e.before), g_pairs[k].p.host_key,
           sent ? "sent" : "NOT sent");
    }
    // the test hits (catcher_link 2)
    if (g_tq.left > 0 && now >= g_tq.next_ms) {
        ReadHost();
        L::Pair pp[L::kPairMax];
        for (int i = 0; i < g_np; ++i) pp[i] = g_pairs[i].p;
        double me[3] = {0, 0, 0};
        const bool me_ok = I::LocalPos(me);
        const int t = L::PickTarget(pp, g_np, g_hc, g_nh, me, me_ok);
        if (t < 0) {
            Lg("[bt] catlink: guest: test hit dropped: no catcher of the host's in her view (%d left dropped)", g_tq.left);
            g_tq.left = 0;
        } else if (g_hc[t].class1 == L::kClass1Titan && !scene::PeerTakesTitanLink()) {  // round 47 (M13 G108)
            Lg("[bt] catlink: guest: test hit for the host's Titan %05X NOT sent: the host does not take Titan hits (its scene CAPS lack kCap2TitanLink: "
               "\"titan\" not in its catcher_link_types, its Titan byte checks failed, or an older build); %d left dropped",
               g_hc[t].key, g_tq.left);
            g_tq.left = 0;
        } else {
            u32 seq = 0;
            const bool sent = SendHit(g_hc[t].key, g_hc[t].class1, g_tq.amount, true, &seq);
            Lg("[bt] catlink: guest: test hit #%u (kind 4, %.1f measured) for the host's %s %05X (%s, his hp %.0f%%): %s", seq, static_cast<double>(g_tq.amount),
               TypeName(g_hc[t].class1), g_hc[t].key, g_np > 0 ? "her pair's" : "his nearest in her view", static_cast<double>(g_hc[t].hp), sent ? "sent" : "NOT sent");
            --g_tq.left;
            g_tq.next_ms = now + 300.0;
        }
    }
    if (now - g_gate_ms < L::kGateMs) return;
    g_gate_ms = now;
    const bool peer = scene::PeerTakesCatcherLink();
    if (peer != g_peer_was) {
        Lg("[bt] catlink: guest: the host %s the catcher link (scene CAPS kCap2CatcherLink)", peer ? "takes" : "no longer takes");
        g_peer_was = peer;
    }
    if (const bool tp = scene::PeerTakesTitanLink(); tp != g_titan_peer_was) {  // round 47 (M13 G108)
        Lg("[bt] catlink: guest: the host %s the Titan link (scene CAPS kCap2TitanLink)", tp ? "takes" : "no longer takes");
        g_titan_peer_was = tp;
    }
    if (c.loading) {
        if (g_np) DropAll("a load: her records are freed", false);
        catpuppet::OnLoadStart();
        return;
    }
    if (!peer || !c.link_up) {
        if (g_np) DropAll(!c.link_up ? "link lost" : "the host no longer takes the link", true);
        catpuppet::Clear(!c.link_up ? "link lost" : "the host no longer takes the link");
        g_area_was = L::AreaMatch::same;  // round 47 F0: logged afresh once the link is back
        return;
    }
    // round 47 F0 (review lesson 10): his catcher places (CATCH, his world's coordinates) are compared with hers only while both
    // games are in the same area: no pair and no puppet otherwise (the pairs held end without a retreat, the bodies up go)
    int my_area = -1, host_scene = -1, host_bst = -1;
    const L::AreaMatch am = HostAreaMatch(now, &my_area, &host_scene, &host_bst);
    if (am != g_area_was) {
        Lg("[bt] catlink: guest: %s (hers %d, his %d by his AREA, %d by his BST1): %s", L::AreaMatchText(am), my_area, host_scene, host_bst,
           L::PlacesComparable(am) ? "his catchers' places are compared with hers again" : "no pair, no puppet, no place compared");
        g_area_was = am;
    }
    if (!L::PlacesComparable(am)) {
        if (g_np) DropAll(L::AreaMatchText(am), false);
        catpuppet::Pass(now, nullptr, 0, nullptr, 0, nullptr, 0, c.me, c.me_ok, am);
        return;
    }
    ReadHost();
    for (End& x : g_ends) {  // r20: his ended record left the view: its key may name another catcher from now on
        bool seen = false;
        for (int h = 0; h < g_nh; ++h) seen = seen || g_hc[h].key == x.host_key;
        if (x.used && !x.pending && !seen) x = End{};
    }
    const int no = ReadOwn();
    // r20: a pair whose host catcher ended: hers ends too
    if (g_end_key >= 1 && g_host_save) {
        int k = 0;
        for (int i = 0; i < g_np; ++i) {
            Live& lv = g_pairs[i];
            bool ended = false, defeated = false;
            for (int h = 0; h < g_nh; ++h)
                if (g_view[h].key == lv.p.host_key) {
                    defeated = (g_view[h].flags & R::kCfDefeated) != 0;
                    ended = L::HisEnded(lv.his, g_view[h].hp, now - g_view[h].seen_ms, defeated, now);
                }
            const catcher::OwnRecord* r = ended ? OwnByKey(no, lv.p.her_key) : nullptr;
            const uptr comp = r ? CompOf(r->ent_ref, r->key) : 0;
            if (comp && !RetreatedAlready(lv.p.her_key, comp)) {
                StartEnd(lv.p, comp, defeated ? "its DEFEAT" : "its life at 0", now);
                continue;
            }
            if (k != i) g_pairs[k] = lv;
            ++k;
        }
        if (k != g_np) {
            g_np = k;
            PublishSlots();
            for (int h = 0; h < g_nh; ++h)
                if (HostEnded(g_hc[h].key)) g_hc[h].active = false;
        }
    }
    L::Cat her[kOwnCap], her_all[kOwnCap];
    for (int i = 0; i < no; ++i) {
        her[i] = L::Cat{};
        her[i].key = g_own[i].key, her[i].class1 = g_own[i].class1, her[i].active = g_own[i].entity && !g_own[i].inactive, her[i].pos_ok = g_own[i].pos_ok;
        if (her[i].active) {  // one told to retreat (or retreating by itself) is never paired again
            const uptr comp = CompOf(g_own[i].ent_ref, g_own[i].key);
            const CompRead cr = ReadComp(comp);
            if (cr.dismiss || RetreatedAlready(g_own[i].key, comp)) her[i].active = false;
        }
        for (int j = 0; j < 3; ++j) her[i].pos[j] = g_own[i].pos[j];
        her_all[i] = her[i];
        her_all[i].active = g_own[i].entity && !g_own[i].inactive;  // the puppet's "one of hers near": any live record of hers
        if (!L::Linkable(her[i].class1, g_types)) her[i].active = false;  // round 47: a type out of catcher_link_types is never paired
    }
    L::Cat hc_link[kViewCap];  // his, the linkable types only
    const bool peer_octopus = scene::PeerCaps3(scenerules::kCap3OctopusLink);  // r20: an older host refuses her hits on one
    for (int i = 0; i < g_nh; ++i) {
        hc_link[i] = g_hc[i];
        if (!L::PairType(hc_link[i].class1, g_types, peer_octopus)) hc_link[i].active = false;
    }
    L::Pair prev[L::kPairMax], np[L::kPairMax];
    for (int i = 0; i < g_np; ++i) prev[i] = g_pairs[i].p;
    const int nn = L::KeepPairsIn(am, prev, g_np, hc_link, g_nh, her, no, np, L::kPairMax);  // the pairs held stay; the rest by place
    // pairs that ended
    Live keep[L::kPairMax];
    int nk = 0;
    for (int i = 0; i < g_np; ++i) {
        const int j = L::FindHer(np, nn, g_pairs[i].p.her_key);
        if (j >= 0 && np[j].host_key == g_pairs[i].p.host_key) {
            keep[nk++] = g_pairs[i];
            continue;
        }
        bool host_present = false;
        for (int h = 0; h < g_nh; ++h)
            if (g_hc[h].key == g_pairs[i].p.host_key && g_hc[h].active) host_present = true;
        const catcher::OwnRecord* r = OwnByKey(no, g_pairs[i].p.her_key);
        const bool her_active = r && r->entity && !r->inactive;
        const uptr comp = r ? CompOf(r->ent_ref, r->key) : 0;
        const CompRead cr = ReadComp(comp);
        const bool retreating = cr.dismiss != 0;  // +0x269 alone (Sam beyond its radius) still lets the retreat post go
        ++g_pair_off;
        Lg("[bt] catlink: guest: unpaired %s host %05X <-> hers %05X (%s)", TypeName(g_pairs[i].p.class1), g_pairs[i].p.host_key, g_pairs[i].p.her_key,
           !host_present ? "the host's catcher is gone" : !her_active ? "hers is gone" : "no longer within 60 m");
        if (L::RetreatDue(host_present, true, her_active, retreating, RetreatedAlready(g_pairs[i].p.her_key, comp))) {
            NoteRetreated(g_pairs[i].p.her_key, comp);
            Retreat(g_pairs[i].p.her_key, "the host's catcher is gone");
        }
    }
    // new pairs
    for (int j = 0; j < nn; ++j) {
        bool known = false;
        for (int i = 0; i < nk; ++i)
            if (keep[i].p.her_key == np[j].her_key && keep[i].p.host_key == np[j].host_key) known = true;
        if (known || nk >= L::kPairMax) continue;
        Live lv;
        lv.p = np[j];
        keep[nk++] = lv;
        ++g_pair_on;
        Lg("[bt] catlink: guest: pair %s host %05X <-> hers %05X (%.1f m apart): her catcher's life follows his, her hits on it are relayed", TypeName(np[j].class1),
           np[j].host_key, np[j].her_key, np[j].dist_m);
    }
    g_np = nk;
    for (int i = 0; i < nk; ++i) g_pairs[i] = keep[i];
    // each pair: her comp, the follow
    for (int i = 0; i < g_np; ++i) {
        Live& lv = g_pairs[i];
        const catcher::OwnRecord* r = OwnByKey(no, lv.p.her_key);
        lv.comp = r ? CompOf(r->ent_ref, r->key) : 0;
        const CompRead cr = ReadComp(lv.comp);
        float hp = -1;
        for (int h = 0; h < g_nh; ++h)
            if (g_hc[h].key == lv.p.host_key) hp = g_hc[h].hp;
        if (!cr.ok || cr.dismiss) continue;
        const float target = L::FollowLife(hp, cr.max);
        if (!L::FollowDue(cr.life, target) || !g_host_save) continue;
        if (I::Write(lv.comp + kLife, target)) {
            ++lv.follows, ++g_follow_writes;
            if (lv.logged < 0 || std::fabs(lv.logged - target) >= 5.0f || lv.follows == 1) {
                lv.logged = target;
                Lg("[bt] catlink: guest: her %s %05X follows the host's %05X: life %.1f -> %.1f (his %.0f%%; follow #%u)", TypeName(lv.p.class1), lv.p.her_key,
                   lv.p.host_key, static_cast<double>(cr.life), static_cast<double>(target), static_cast<double>(hp), lv.follows);
            }
        }
    }
    if (g_np > 0) HookIn();
    PublishSlots();
    // round 47 (M13 G106): his catchers her world lacks, as their cutscene bodies on her screen
    {
        L::Pair pp[L::kPairMax];
        for (int i = 0; i < g_np; ++i) pp[i] = g_pairs[i].p;
        catpuppet::Pass(now, g_hc, g_nh, her_all, no, pp, g_np, c.me, c.me_ok, am);
    }
}

void GuestResult(const S::Bht& h) {
    ++g_g_results;
    const S::HitR r = h.result;
    if (r == S::HitR::applied)
        Lg("[bt] catlink: guest: her hit #%u on the host's %s %05X: applied on the host (life %.1f -> %.1f)", h.hit_seq, B::ClassName(h.cls), h.actor_id,
           static_cast<double>(h.life_before), static_cast<double>(h.life_after));
    else
        Lg("[bt] catlink: guest: her hit #%u on the host's %s %05X: refused on the host (%s)", h.hit_seq, B::ClassName(h.cls), h.actor_id, S::HitRText(r));
}

// ---- catcher_link 0: this world's records
void DumpRecords() {
    const int n = ReadOwn();
    double me[3] = {0, 0, 0};
    const bool me_ok = I::LocalPos(me);
    Log("[bt] catlink: records: %d in this world", n);
    for (int i = 0; i < n; ++i) {
        const catcher::OwnRecord& r = g_own[i];
        const uptr comp = CompOf(r.ent_ref, r.key);
        const CompRead c = ReadComp(comp);
        const double d = me_ok && r.pos_ok ? L::Dist(r.pos, me) : -1.0;
        if (r.class1 == L::kClass1Titan) {  // round 47 (M13 G108): the Titan's own life, flags and phase table
            const TitanRead t = ReadTitan(r.ent_ref);
            char ph[160];
            TitanPhasesText(t.ph, ph, sizeof(ph));
            const int p = L::TitanPhaseOf(L::TitanRatio(t.life, t.max), t.ph);
            Log("[bt] catlink: record %05X Titan %s at (%.1f %.1f %.1f) %.0f m: titan damage %s, life %.1f / %.1f, flags 0x%08X, phase %d of %d (%s)", r.key,
                r.entity && !r.inactive ? "live" : "gone", r.pos[0], r.pos[1], r.pos[2], d, t.dmg ? "found" : "none", static_cast<double>(t.life),
                static_cast<double>(t.max), t.flags, p, t.ph.n, ph);
        }
        Log("[bt] catlink: record %05X %s (type %d) %s at (%.1f %.1f %.1f) %.0f m: comp %s life %.1f / %.1f, parameter radius %.1f m, retreat %u dismiss %u "
            "grabbed %u timer %.2f",
            r.key, TypeName(r.class1), r.class1 ? r.class1 - 1 : -1, r.entity && !r.inactive ? "live" : "gone", r.pos[0], r.pos[1], r.pos[2], d,
            comp ? "found" : "none", static_cast<double>(c.life), static_cast<double>(c.max), static_cast<double>(c.param_r), c.retreat, c.dismiss, c.grabbed,
            static_cast<double>(c.timer));
    }
    for (int i = 0; i < g_np; ++i)
        Log("[bt] catlink: pair %s host %05X <-> hers %05X (%.1f m), comp %s, follows %u", TypeName(g_pairs[i].p.class1), g_pairs[i].p.host_key, g_pairs[i].p.her_key,
            g_pairs[i].p.dist_m, g_pairs[i].comp ? "found" : "none", g_pairs[i].follows);
}

// ---- round 47 (M13 G106, design35b S3-0): the census' reads of one record (read only). The components each record's entity carries
// (by RTTI, partner::FindComponentByName), logged once per record key and entity (cleared on a load: keys are reused).
constexpr const char* kCompNames[] = {"DSCatcherBaseComponent",        "DSCatcherQuadDamageComponent", "DSCatcherTitanDamageComponent",
                                      "DSCatcherOctpusBodyComponent",  "DSCatcherWhaleComponent",      "DSCatcherGhostComponent",
                                      "DSCatcherTitanComponent"};
constexpr const char* kCompShort[] = {"base", "quad damage", "titan damage", "octopus body", "whale", "ghost", "titan"};
struct CensusSeen {
    u32 key = 0;
    uptr ent = 0;
};
CensusSeen g_census_seen[16] = {};
unsigned g_census_nseen = 0;
void ForgetCensusLogged() {
    for (CensusSeen& s : g_census_seen) s = CensusSeen{};
    g_census_nseen = 0;
}
bool CensusLogged(u32 key, uptr ent) {
    for (unsigned i = 0; i < g_census_nseen && i < 16; ++i)
        if (g_census_seen[i].key == key && g_census_seen[i].ent == ent) return true;
    g_census_seen[g_census_nseen++ % 16] = CensusSeen{key, ent};
    return false;
}

}  // namespace

// ================================================================ the interface
void Install(const Config& config) noexcept {
    g_role = config.role == Role::host ? 1 : config.role == Role::guest ? 2 : 0;
    g_level = config.bt_sync;
    g_host_save = config.host_save;
    g_lethal = config.boss_hits_lethal;
    g_dev = config.dev_tools;
    g_key = config.catcher_link >= 1 ? 1 : 0;
    g_end_key = config.catcher_end >= 1 ? 1 : 0;
    g_types = config.catcher_link_types;
    if (g_key < 1) {
        if (g_role) Log("[bt] catlink: off (catcher_link=0, the opt-out: catcher fights stay each world's own; bt_catcher's view only)");
        return;
    }
    if (g_level < 1 || config.bt_catcher < 1) {
        Log("[bt] catlink: off (%s)", g_level < 1 ? "bt_sync=0" : "bt_catcher=0: no CATCH view to pair with");
        g_key = 0;
        return;
    }
    Check();
    if (g_role == 2 && !g_host_save) {
        Log("[bt] catlink: guest on her own real save (host_save=0): off (her catchers are never written)");
        g_key = 0;
        return;
    }
    {
        char ty[64];
        L::TypesText(g_types & L::kTypesLinkable, ty, sizeof(ty));
        Log("[bt] catlink: %s: catcher types paired and taken: %s (catcher_link_types; the Titan is never paired: its own link below, M13 G108)", RoleName(), ty);
        if (g_types & L::kTypesTitanTake)
            Log("[bt] catlink: %s: Titan link %s (\"titan\" in catcher_link_types): %s", RoleName(), g_ok[kGTitan] ? "on" : "OFF (its byte checks failed)",
                g_role == 1   ? "her relayed hits on his Titan applied to [dmg+0x880]+0x50, once per hit, never across its current phase, never below the floor"
                : g_role == 2 ? "her test hits reach the host's Titan (CAPS kCap2TitanLink); her screen draws his Titan's puppet"
                              : "solo: catcher_link 1 applies on this world's Titan");
        else
            Log("[bt] catlink: %s: Titan link off (\"titan\" is not in catcher_link_types, the default: the Titan fight stays the host's own)", RoleName());
    }
    catpuppet::Install(config, true);
    Log("[bt] catlink: %s: on (catcher_link=1, bt_sync %d, boss_hits_lethal=%d): %s", RoleName(), g_level, g_lethal ? 1 : 0,
        g_role == 1   ? (g_lethal ? "the guest's measured hits applied on his catchers (BHT1 catcher / quad), once per hit; one that ends his catcher leaves "
                                    "it at 0.01 and the game's own hematic hit finishes it (boss_hits_lethal=1)"
                              : "the guest's measured hits applied on his catchers (BHT1 catcher / quad), once per hit, never below 1 (boss_hits_lethal=0)")
        : g_role == 2 ? "her catchers paired with the host's by class and place: her paired one's life follows his, her hits on it relayed, it retreats when his is gone"
                      : "solo: catcher_link 0 / 1 / 3 only");
    if (g_role == 2)
        Log("[bt] catlink: guest: her catcher's end %s (catcher_end=%d)", g_end_key ? "on: when the host's dies, hers dies by the game's own hit" : "off: hers retreats once his is gone",
            g_end_key);
}

bool Takes() noexcept { return g_key >= 1 && !g_dead.load() && (g_role == 1 || g_role == 2); }
bool TakesOctopus() noexcept { return Takes() && (g_types & L::TypeBit(L::kClass1Octopus)) != 0; }
bool TakesTitan() noexcept { return Takes() && (g_types & L::kTypesTitanTake) != 0 && g_ok[kGTitan]; }

void OnBht(const bshare::Bht& h, double now_ms) noexcept {
    (void)now_ms;
    if (h.type == S::kBhtHit) {
        if (g_role == 1 && !g_dead.load()) return HostHit(h);
        Lg("[bt] catlink: %s: a catcher BHT1 hit #%u dropped (only the host applies)", RoleName(), h.hit_seq);
        return;
    }
    if (h.type == S::kBhtResult && g_role == 2) return GuestResult(h);
}

void Tick(const TickCtx& c) noexcept {
    if (g_key < 1 || g_dead.load()) return;
    if (c.role == 2) GuestTick(c);
    else HostTick(c.now_ms);  // round 47 (M13 D2): the host's (and solo's) finishes
}

void OnWorldEvent(WorldEvent e, double now_ms) noexcept {
    (void)now_ms;
    if (e == WorldEvent::load_start) ForgetCensusLogged();  // round 47: the census' component lines (keys are reused after a load)
    if (g_key < 1 || g_dead.load()) return;
    switch (e) {
        case WorldEvent::load_start:
            catpuppet::OnLoadStart();
            if (g_np) DropAll("a load: her records are freed", false);
            ForgetEnds();       // r20; the same keys again
            ForgetRetreated();  // the next world numbers its catchers 0E001.. again
            ForgetFinishes("a load: his records are freed");  // round 47 (M13 D2); keys are reused (review lesson 7)
            g_titan_game_ms = -1e18;
            g_tq.left = 0;
            break;
        case WorldEvent::link_lost:
            if (g_role == 1) g_seqs.Clear();  // a new link session numbers her hits from 1 again
            if (g_np) DropAll("link lost", true);
            catpuppet::Clear("link lost");
            g_tq.left = 0;
            break;
        case WorldEvent::partner_gone:
            if (g_np) DropAll("the partner is gone", true);
            catpuppet::Clear("the partner is gone");
            g_tq.left = 0;
            break;
        case WorldEvent::load_end: break;
    }
}

void EmergencyStop() noexcept {
    g_dead.store(true);
    catpuppet::EmergencyStop();
    g_pass.store(true);
    for (Slot& s : g_slots) s.comp.store(0, std::memory_order_release);
    if (g_key >= 1) Log("[bt] catlink: emergency stop: the measure detour passes through; nothing more written or sent");
}

void Status(char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (g_key < 1) return void(std::snprintf(out, cap, "catlink: off (catcher_link=0, bt_sync=0, bt_catcher=0 or a real-save guest)"));
    std::snprintf(out, cap,
                  "catlink: %s, peer %s; host: applied %u refused %u dup %u tests %u; guest: pairs %d (on %u off %u), follows %u, measured %u relayed %u "
                  "refused %u, results %u, retreats %u (fail %u), ends %u (done %u, gone %u, retreated %u); detour %s (calls %u lost %u); BHT1 sent %u unsent %u",
                  RoleName(), scene::PeerTakesCatcherLink() ? "takes it" : "no", g_h_applied, g_h_refused, g_h_dup, g_h_tests, g_np, g_pair_on, g_pair_off,
                  g_follow_writes, g_measured, g_relayed, g_meas_refused, g_g_results, g_retreats, g_retreat_fail, g_end_started, g_end_done, g_end_gone, g_end_retreat, g_hook_why, g_det_calls.load(), g_det_lost.load(),
                  g_bht_sent, g_bht_unsent);
}

int CensusRecords(CensusRec* out, int cap) noexcept {
    if (!out || cap <= 0 || g_dead.load()) return -1;
    catcher::OwnRecord own[kOwnCap];  // its own buffer: the guest's pass keeps g_own between its reads
    const int n = catcher::OwnRecords(own, kOwnCap);
    if (n < 0) return -1;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        const catcher::OwnRecord& r = own[i];
        if (!r.key || !r.entity || r.inactive) continue;
        CensusRec& c = out[k++];
        c = CensusRec{};
        c.key = r.key, c.class1 = r.class1, c.pos_ok = r.pos_ok;
        for (int j = 0; j < 3; ++j) c.pos[j] = r.pos[j];
        game::Entity* ent = r.ent_ref > 0x20 ? reinterpret_cast<game::Entity*>(r.ent_ref - 0x20) : nullptr;
        uptr comp[7] = {};
        for (int j = 0; ent && j < 7; ++j) {
            comp[j] = partner::FindComponentByName(ent, kCompNames[j]);
            if (comp[j]) c.comps |= static_cast<u8>(1u << j);
        }
        const bool base_ok = comp[0] && Rd<u32>(comp[0] + kKey, 0) == r.key;
        const float bl = base_ok ? Rd<float>(comp[0] + kLife, -1.0f) : -1.0f, bm = base_ok ? Rd<float>(comp[0] + kMax, -1.0f) : -1.0f;
        // the Titan: [dmg+0x880]+0x50 / +0x54 (design35b 7: the Titan's own life and max)
        const uptr ttn = comp[2] ? Rd<uptr>(comp[2] + 0x880, 0) : 0;
        const float tl = ttn ? Rd<float>(ttn + 0x50, -1.0f) : -1.0f, tm = ttn ? Rd<float>(ttn + 0x54, -1.0f) : -1.0f;
        const L::CensusLife life = L::CensusLifeOf(r.class1, base_ok, bl, bm, ttn != 0, tl, tm, r.hp);
        c.health = life.health, c.max = life.max, c.src = life.src;
        if (!CensusLogged(r.key, r.ent_ref)) {
            char cl[160] = "";
            std::size_t len = 0;
            for (int j = 0; j < 7; ++j)
                if (c.comps & (1u << j)) len += static_cast<std::size_t>(std::snprintf(cl + len, sizeof(cl) - len, "%s%s", len ? ", " : "", kCompShort[j]));
            Log("[bt] catlink: census: record %05X %s (type %d): components %s; life %.1f / %.1f (%s)", r.key, TypeName(r.class1), r.class1 ? r.class1 - 1 : -1,
                len ? cl : "none of the catcher ones", static_cast<double>(c.health), static_cast<double>(c.max), c.src);
        }
    }
    return k;
}

void HostKeyState(std::uint32_t host_key, bool* paired, bool* puppet) noexcept {
    bool pr = false;
    for (int i = 0; i < g_np; ++i)
        if (g_pairs[i].p.host_key == host_key) pr = true;
    if (paired) *paired = pr;
    if (puppet) *puppet = catpuppet::Shows(host_key);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (g_dead.load()) return Put(msg, cap, "catcher_link: stopped (emergency stop)"), false;
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        char line[kStatusCap + 96];
        Status(line, sizeof(line));
        Log("[bt] catlink: status (action): %s", line);
        // round 47 (M13 D2): the finishes and the real test hits (their own line: the status line is capped)
        Log("[bt] catlink: finishes (action): boss_hits_lethal=%d; started %u, done %u, gone %u, spent %u; game hits %u (not delivered %u); Titan game hits %u; "
            "guest real test hits %u, detour calls %u, measured %u relayed %u",
            g_lethal ? 1 : 0, g_fin_started, g_fin_done, g_fin_gone, g_fin_spent, g_fin_hits, g_fin_hit_fail, g_titan_game_hits, g_real_tests, g_det_calls.load(),
            g_measured, g_relayed);
        char pl[256];
        catpuppet::Status(pl, sizeof(pl));
        Log("[bt] catlink: %s", pl);
        DumpRecords();
        return Put(msg, cap, "catcher_link: status and records (log)"), true;
    }
    if (op == 5) {  // round 47: the puppet's status and this world's census records
        char pl[256];
        catpuppet::Status(pl, sizeof(pl));
        Log("[bt] catlink: puppet status (action): %s", pl);
        CensusRec r[8];
        const int n = CensusRecords(r, 8);
        Log("[bt] catlink: census (action): %d record(s)", n);
        return Put(msg, cap, "catcher_link 5: puppet status and census (log)"), true;
    }
    if (g_key < 1) return Put(msg, cap, "catcher_link: off (catcher_link=0, bt_sync=0, bt_catcher=0 or a real-save guest)"), false;
    if (op == 1) {
        if (!ToolsNow()) return Put(msg, cap, "catcher_link 1: hidden runs, or dev tools on redirected saves only"), false;
        if (g_role == 2) return Put(msg, cap, "catcher_link 1: the host or solo (the guest uses 2)"), false;
        const float amount = v[1] > 0 && v[1] <= 100 ? static_cast<float>(v[1]) : 5.0f;
        const int n = v[2] >= 1 && v[2] <= 10 ? static_cast<int>(v[2]) : 1;
        const int no = ReadOwn();
        double me[3] = {0, 0, 0};
        const bool me_ok = I::LocalPos(me);
        int best = -1;
        double bd = 1e18;
        for (int i = 0; i < no; ++i) {
            if (!g_own[i].entity || g_own[i].inactive) continue;
            const double d = me_ok && g_own[i].pos_ok ? L::Dist(g_own[i].pos, me) : 1e9;
            if (d < bd) best = i, bd = d;
        }
        if (best < 0) return Put(msg, cap, "catcher_link 1: no live catcher in this world"), false;
        const u32 key = g_own[best].key;
        for (int k = 0; k < n; ++k) {
            float b = -1, a = -1;
            bool fin = false;
            const L::HostR r = HostApplyKey(key, amount, true, true, false, 0, 0, &b, &a, &fin);
            ++g_h_tests;
            Log("[bt] catlink: %s: hit test #%u on %s %05X (%.1f): %s (life %.1f -> %.1f)%s", RoleName(), g_h_tests, TypeName(g_own[best].class1), key,
                static_cast<double>(amount),
                r == L::HostR::applied ? (g_own[best].class1 == L::kClass1Titan && g_titan_why == L::TitanWhy::clamped ? "applied (held at the Titan's phase floor)" : "applied")
                                       : L::HostRText(r),
                static_cast<double>(b), static_cast<double>(a), fin ? " (boss_hits_lethal=1: it ends it: the game's own finishing hit next)" : "");
        }
        return Put(msg, cap, "catcher_link 1: %d test apply(s) of %.1f on %05X (log)", n, static_cast<double>(amount), key), true;
    }
    if (op == 2) {
        if (!ToolsNow()) return Put(msg, cap, "catcher_link 2: hidden runs, or dev tools on redirected saves only"), false;
        if (g_role != 2) return Put(msg, cap, "catcher_link 2: the guest only"), false;
        if (!scene::PeerTakesCatcherLink()) return Put(msg, cap, "catcher_link 2: the host does not take the catcher link (kCap2CatcherLink)"), false;
        g_tq.amount = v[1] > 0 && v[1] <= 100 ? static_cast<float>(v[1]) : 5.0f;
        g_tq.left = v[2] >= 1 && v[2] <= 10 ? static_cast<int>(v[2]) : 1;
        g_tq.next_ms = 0;
        Lg("[bt] catlink: guest: %d test hit(s) of %.1f queued (one per 300 ms) for the host's catcher", g_tq.left, static_cast<double>(g_tq.amount));
        return Put(msg, cap, "catcher_link 2: %d test hit(s) queued", g_tq.left), true;
    }
    if (op == 3) {
        if (!automation::Enabled()) return Put(msg, cap, "catcher_link 3: hidden runs only"), false;
        const int cmd = static_cast<int>(v[1]);
        if (cmd != 0 && cmd != 1) return Put(msg, cap, "catcher_link 3: cmd 0 (the open-world bring) or 1 (all retreat)"), false;
        if (!g_ok[kGCmd]) return Put(msg, cap, "catcher_link 3: the command's byte checks failed"), false;
        if (!I::CatcherMgr()) return Put(msg, cap, "catcher_link 3: no catcher manager"), false;
        const int before = ReadOwn();
        if (!SehCmd(I::Addr(kCmdFn), static_cast<u8>(cmd))) {
            Log("[bt] catlink: %s: catcher command %d FAULTED", RoleName(), cmd);
            return Put(msg, cap, "catcher_link 3: the call faulted"), false;
        }
        Log("[bt] catlink: %s: catcher command %d called (records %d; no hook; hidden run)", RoleName(), cmd, before);
        return Put(msg, cap, "catcher_link 3: command %d called", cmd), true;
    }
    if (op == 4) {
        if (!automation::Enabled()) return Put(msg, cap, "catcher_link 4: hidden runs only"), false;
        if (g_role != 2) return Put(msg, cap, "catcher_link 4: the guest only"), false;
        if (!g_np) return Put(msg, cap, "catcher_link 4: no pair"), false;
        const int n = g_np;
        DropAll("catcher_link 4 (test)", true);
        return Put(msg, cap, "catcher_link 4: %d paired catcher(s) told to retreat", n), true;
    }
    if (op == 6) {  // round 47 (M13 D2): one real game hit on her paired catcher (her measure detour takes it as hers)
        // review M13d: hidden runs only. Her measure detour relays this hit as an ordinary kind-3 hit of hers, which the host
        // applies (and with boss_hits_lethal finishes) without his tools gate, so dev tools on her sandbox must not reach it.
        if (!automation::Enabled()) return Put(msg, cap, "catcher_link 6: hidden runs only"), false;
        if (g_role != 2 || !g_host_save) return Put(msg, cap, "catcher_link 6: the guest (host_save=1) only"), false;
        if (!g_np || !g_pairs[0].comp) return Put(msg, cap, "catcher_link 6: no pair"), false;
        const u16 attack = v[1] >= 1 && v[1] <= 0x1FF ? static_cast<u16>(v[1]) : L::kFinishAttacks[0];
        const float amount = v[2] > 0 && v[2] <= 1000 ? static_cast<float>(v[2]) : 1.0f;
        const int no = ReadOwn();
        const catcher::OwnRecord* r = OwnByKey(no, g_pairs[0].p.her_key);
        if (!r || !r->entity || r->inactive || CompOf(r->ent_ref, r->key) != g_pairs[0].comp) return Put(msg, cap, "catcher_link 6: her paired catcher is not live"), false;
        const unsigned calls0 = g_det_calls.load();
        char why[128] = "";
        const int ar = ecombat::TestHitEntity(r->ent_ref - 0x20, attack, amount, r->pos, why, sizeof(why));
        ++g_real_tests;
        g_real_test_ms = I::NowMs();
        Log("[bt] catlink: guest: real test hit #%u on her paired %s %05X (attack 0x%X, %.1f, through the game's OnHit; detour calls %u so far): %s%s%s", g_real_tests,
            TypeName(g_pairs[0].p.class1), r->key, static_cast<unsigned>(attack), static_cast<double>(amount), calls0,
            ar == 1 ? "delivered" : ar < 0 ? "FAULTED" : "not delivered", why[0] ? ": " : "", why);
        return Put(msg, cap, "catcher_link 6: %s", ar == 1 ? "delivered (log)" : why), ar == 1;
    }
    return Put(msg, cap, "catcher_link: 0 status, 1 <amount> [n] host test apply, 2 <amount> [n] guest test hits, 3 <0|1> command, 4 guest retreat, 5 puppet / census, "
                         "6 [attack] [amount] guest real game hit"), false;
}

}  // namespace st::bt::catlink
