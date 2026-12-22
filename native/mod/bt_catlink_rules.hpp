// Round 46 (M12 G105; docs/coop-session.md "Catcher fights after a capture", docs/enemy-sync.md section 26.9): bt_catlink's pure
// part (no game, no Windows), tested by tests/bt_catlink_rules_tests.cpp (st_bt_catlink_rules_tests).
//
// The S3b "link" share of design35b section 4 for open-world catchers (catcher_base and the Quad: the open-world bring at
// bt-field-mknot-s makes three Quads, record type 1, a DSCatcherQuadDamageComponent beside the DSCatcherBaseComponent [P run
// 20261206-052553-boss-probe-catcher]). No freeze lever exists, so each world runs its own catcher AI and only the LIFE is linked:
//   * the host is the authority: his catcher's life (DSCatcherBaseComponent +0x13C, max +0x138; the record +0xF4 is life / max x 100,
//     written from +0x13C by the catcher update FUN_142A56D30, which never writes +0x13C itself [D this round]) travels to the guest
//     in bt_catcher's CATCH (key, class, place, hp %, 4 Hz);
//   * PairCatchers: each game's catcher records by class and place (never by key: both worlds number their brings E001.. [P b2]),
//     the nearest pairs first within 60 m, one to one, at most 4 (design35b X1: boss::Decide / PairOf cannot pair three catchers);
//   * her paired catcher's life follows his (FollowLife: clamped to [1, max], so her copy never runs its own death or DEFEAT);
//   * her hits on her paired catcher are measured in her apply (Measure: raised to max, the game's own apply 0x142A68DA0, the drop
//     read, the life put back) and relayed as BHT1 (class catcher / quad, kBhtMeasured, the amount in life points, the host's key);
//   * the host applies a relayed amount once per hit seq (SeqRing), gated (HostGate), capped (CapAmount), floored (HostPlanOf: 1 with
//     boss_hits_lethal=0; with boss_hits_lethal=1, the default, a hit that would end it FINISHES it through the game's own apply:
//     round 47 M13 D2, "her hit may finish his catcher" below), on the game thread;
//   * the host's catcher gone (DEFEAT / GONE / ANNIHILATE or no CATCH): her paired one retreats (the single-target DsNotify
//     0x3DC0213F, the game's own retreat: GONE, no mission notify, no stat), once (RetreatDue). Link loss: the same.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "boss_rules.hpp"

namespace st::btrules::catlink {

// ---------------------------------------------------------------- constants
constexpr double kGateMs = 500.0;         // the guest's pairing / follow pass at 2 Hz
constexpr double kPairMaxM = 60.0;        // a pair: the two records within 60 m (world space)
constexpr int kPairMax = 4;               // at most 4 pairs (a bring makes 3)
constexpr float kFollowStep = 0.5f;       // her life is written when it is 0.5 points or more off the target
constexpr float kFloorSafe = 1.0f;        // the host's floor for a relayed hit (boss_hits_lethal=0)
constexpr float kFloorLethal = 0.01f;     // with boss_hits_lethal=1: the life a finishing hit leaves before the game's own hit ends it
                                          // (the floor the game's own apply keeps for a hit without the hematic bit; round 47 D2)
constexpr float kAmountCapPts = 25.0f;    // one relayed hit carries at most 25 life points
constexpr float kAmountCapFrac = 0.25f;   // and at most a quarter of his max
constexpr float kLifeMax = 1.0e6f;        // a sane max life (the catchers read 100 [P])
constexpr unsigned kHitsPerSecond = 10;   // the host takes at most 10 relayed hits a second
constexpr unsigned kSeqRing = 64;         // the hit seqs the host remembers (a resend never applies twice)
constexpr std::uint8_t kClass1Quad = 2;   // CATCH's class + 1 of the Quad (record type 1; btrules::CatcherTypeName(2) "Quad")

// The BHT1 / BST1 class of a catcher record's class + 1: the Quad, the Titan (round 47: its life is its own damage component's, never
// linked here: M13 G108), else the catcher base (the Octopus, the Whale, the ghost catcher: the life is the DSCatcherBaseComponent's
// [D r35-catchers 5; I for all but the Quad]).
inline constexpr boss::Class BossClassOf(std::uint8_t class1) noexcept {
    return class1 == kClass1Quad ? boss::Class::quad : class1 == 4 ? boss::Class::titan : boss::Class::catcher_base;  // round 47: the Titan (4)
}
// The classes bt_catlink takes over BHT1 (boss_share's drain hands them over; boss_share has no profile for them). Round 47 (M13
// G108): the Titan too (bt_catlink answers it: applied only with "titan" in the host's catcher_link_types, else refused type_off).
inline constexpr bool TakesClass(boss::Class c) noexcept { return c == boss::Class::catcher_base || c == boss::Class::quad || c == boss::Class::titan; }

// ---------------------------------------------------------------- pairing
struct Cat {
    std::uint32_t key = 0;
    std::uint8_t class1 = 0;   // the record type + 1 (0 unknown)
    bool active = false;       // the record is live (not gone) with an entity
    bool pos_ok = false;       // its place is set (a fresh record reads 0 0 0 for a second [P])
    double pos[3] = {0, 0, 0};
    float hp = -1;             // the host's: percent; hers: unused
};
struct Pair {
    std::uint32_t host_key = 0, her_key = 0;
    std::uint8_t class1 = 0;
    double dist_m = 0;
};
inline double Dist(const double* a, const double* b) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
inline bool Pairable(const Cat& c) noexcept { return c.key != 0 && c.class1 != 0 && c.active && c.pos_ok; }
// Greedy nearest-first: every (host, her) of the same class within max_m, the nearest taken first (ties: the lower host key, then
// the lower her key), each record at most once. Returns the pairs written (<= cap, <= kPairMax), ordered by distance.
inline int PairCatchers(const Cat* host, int nh, const Cat* her, int ng, Pair* out, int cap, double max_m = kPairMaxM) noexcept {
    if (!host || !her || !out || cap <= 0 || nh <= 0 || ng <= 0) return 0;
    if (cap > kPairMax) cap = kPairMax;
    constexpr int kMaxEach = 16;
    if (nh > kMaxEach) nh = kMaxEach;
    if (ng > kMaxEach) ng = kMaxEach;
    bool hu[kMaxEach] = {}, gu[kMaxEach] = {};
    int n = 0;
    while (n < cap) {
        int bi = -1, bj = -1;
        double bd = 0;
        for (int i = 0; i < nh; ++i) {
            if (hu[i] || !Pairable(host[i])) continue;
            for (int j = 0; j < ng; ++j) {
                if (gu[j] || !Pairable(her[j]) || her[j].class1 != host[i].class1) continue;
                const double d = Dist(host[i].pos, her[j].pos);
                if (!(d <= max_m)) continue;
                const bool better = bi < 0 || d < bd ||
                                    (d == bd && (host[i].key < host[bi].key || (host[i].key == host[bi].key && her[j].key < her[bj].key)));
                if (better) bi = i, bj = j, bd = d;
            }
        }
        if (bi < 0) break;
        hu[bi] = gu[bj] = true;
        out[n].host_key = host[bi].key, out[n].her_key = her[bj].key, out[n].class1 = host[bi].class1, out[n].dist_m = bd;
        ++n;
    }
    return n;
}
// Sticky pairing (run 20261206-054022: three Quads at one place each side swapped partners every 500 ms as CATCH's places moved by
// centimetres, so her lives jumped 85 / 100): every previous pair whose two records are still pairable, of one class and within
// max_m is kept first (its distance updated); the records left are paired by PairCatchers' greedy rule. Returns the pairs written.
inline int KeepPairs(const Pair* prev, int np, const Cat* host, int nh, const Cat* her, int ng, Pair* out, int cap, double max_m = kPairMaxM) noexcept {
    if (!host || !her || !out || cap <= 0 || nh <= 0 || ng <= 0) return 0;
    if (cap > kPairMax) cap = kPairMax;
    constexpr int kMaxEach = 16;
    if (nh > kMaxEach) nh = kMaxEach;
    if (ng > kMaxEach) ng = kMaxEach;
    Cat hr[kMaxEach], gr[kMaxEach];
    for (int i = 0; i < nh; ++i) hr[i] = host[i];
    for (int j = 0; j < ng; ++j) gr[j] = her[j];
    int n = 0;
    for (int k = 0; prev && k < np && n < cap; ++k) {
        int hi = -1, gi = -1;
        for (int i = 0; i < nh; ++i)
            if (hr[i].key == prev[k].host_key && Pairable(hr[i])) hi = i;
        for (int j = 0; j < ng; ++j)
            if (gr[j].key == prev[k].her_key && Pairable(gr[j])) gi = j;
        if (hi < 0 || gi < 0 || hr[hi].class1 != gr[gi].class1) continue;
        const double d = Dist(hr[hi].pos, gr[gi].pos);
        if (!(d <= max_m)) continue;
        out[n].host_key = hr[hi].key, out[n].her_key = gr[gi].key, out[n].class1 = hr[hi].class1, out[n].dist_m = d;
        ++n;
        hr[hi].active = false, gr[gi].active = false;  // taken: out of the greedy pass
    }
    if (n < cap) n += PairCatchers(hr, nh, gr, ng, out + n, cap - n, max_m);
    return n;
}
// The pair of her key / of his key in a list (-1 none).
inline int FindHer(const Pair* p, int n, std::uint32_t her_key) noexcept {
    for (int i = 0; i < n; ++i)
        if (p[i].her_key == her_key) return i;
    return -1;
}
inline int FindHost(const Pair* p, int n, std::uint32_t host_key) noexcept {
    for (int i = 0; i < n; ++i)
        if (p[i].host_key == host_key) return i;
    return -1;
}

// ---------------------------------------------------------------- the guest: her life follows his
// The target for her catcher: his percent of her max, clamped to [1, max] (her copy never reaches its own death); -1 when unknown.
inline float FollowLife(float host_pct, float her_max) noexcept {
    if (!std::isfinite(host_pct) || host_pct < 0.0f || !std::isfinite(her_max) || her_max <= 0.0f || her_max > kLifeMax) return -1.0f;
    float t = host_pct * her_max / 100.0f;
    if (t > her_max) t = her_max;
    if (t < kFloorSafe) t = kFloorSafe;
    return t;
}
inline bool FollowDue(float her_life, float target) noexcept {
    return target > 0.0f && std::isfinite(her_life) && std::fabs(her_life - target) >= kFollowStep;
}

// ---------------------------------------------------------------- the guest: her hit measured
// Her apply ran with her catcher's life raised to `raised` (its max): `after` is what the game's own apply left. ok: d = raised -
// after is the life her hit would have taken. Refused: no damage (d below 0.001: the apply returned early: a dropped serial, the
// regen delay, a type that does not hurt it), or after <= 0 (a one-shot of at least max: its death branch already ran).
enum class MeasureWhy : std::uint8_t { ok = 0, none, one_shot, values };
struct Measured {
    MeasureWhy why = MeasureWhy::none;
    float d = 0;
};
inline Measured Measure(float raised, float after) noexcept {
    Measured m;
    if (!std::isfinite(raised) || !std::isfinite(after) || raised <= 0.0f || raised > kLifeMax) return m.why = MeasureWhy::values, m;
    if (after <= 0.0f) return m.why = MeasureWhy::one_shot, m;
    const float d = raised - after;
    if (!(d >= 0.001f)) return m.why = MeasureWhy::none, m;
    m.why = MeasureWhy::ok, m.d = d;
    return m;
}
inline const char* MeasureWhyText(MeasureWhy w) noexcept {
    switch (w) {
        case MeasureWhy::ok: return "measured";
        case MeasureWhy::none: return "no damage (the apply returned before the life)";
        case MeasureWhy::one_shot: return "a one-shot (her copy's life reached 0: its own death branch ran; not relayed)";
        case MeasureWhy::values: return "values out of range";
    }
    return "?";
}

// ---------------------------------------------------------------- the host: one relayed hit
enum class HostR : std::uint8_t {
    applied = 0, off, not_measured, test_off, no_catcher, gone, floor, values, rate, dup, failed, type_off, phase_floor,
    finishing, finish_spent, game_hit,  // round 47 (M13 D2)
    count
};
inline const char* HostRText(HostR r) noexcept {
    static const char* const k[] = {"applied",
                                    "the catcher link is off here (catcher_link=0, bt_sync=0 or the partner's CAPS lack kCap2CatcherLink)",
                                    "not a measured amount (a catcher takes only kBhtMeasured)",
                                    "a test hit (kind 4) while the host's debug tools are off",
                                    "no catcher of that key in his world",
                                    "his catcher is gone or retreating",
                                    "at the floor (boss_hits_lethal=0: life <= 1, a relayed hit never ends it; =1: its life is 0 already)",
                                    "values out of range",
                                    "over 10 hits a second",
                                    "a hit seq already applied (a resend)",
                                    "the write did not hold",
                                    "its type is not in the host's catcher_link_types (the Titan: \"titan\" is not in it, or its life / phase table is unknown)",
                                    "his Titan is at its phase floor (a relayed hit never crosses a phase: his own hits or his mission move it on)",
                                    "his catcher is being finished (the game's own finishing hit is on its way)",
                                    "the game's own finishing hit did not end his catcher (tried 3 times): his own hit ends it",
                                    "handed to the game's own damage path (his Titan's own phase rules decide)"};
    static_assert(sizeof(k) / sizeof(k[0]) == static_cast<unsigned>(HostR::count), "HostRText");
    const unsigned i = static_cast<unsigned>(r);
    return i < static_cast<unsigned>(HostR::count) ? k[i] : "?";
}
struct HostIn {
    bool on = false;          // catcher_link=1 here and the partner's CAPS carry kCap2CatcherLink
    bool measured = false;    // the BHT1 flags carry kBhtMeasured
    bool test = false;        // kind 4
    bool tools = false;       // a hidden run or dev_tools on the host
    bool found = false;       // the key is a record in his world with a DSCatcherBaseComponent
    bool active = false;      // the record is live, not retreating (+0x269), not dismissed (+0x271)
    float life = -1, max = -1;
    float amount = 0;
    bool dup = false;         // the hit seq was applied before
    bool rate_ok = true;
    bool lethal = false;      // boss_hits_lethal
    bool type_ok = true;      // round 47: the record's type is linkable and in the host's catcher_link_types
    bool finishing = false;   // round 47 (M13 D2): a finish of this catcher is on its way (its game hit not landed yet)
    bool finish_spent = false;  // round 47 (M13 D2): the game's own finishing hit was tried kFinishTries times and did not end it
};
inline float Floor(bool lethal) noexcept { return lethal ? kFloorLethal : kFloorSafe; }
// The amount as the host takes it: at most kAmountCapPts and kAmountCapFrac of his max; -1 when not a damage.
inline float CapAmount(float amount, float max) noexcept {
    if (!std::isfinite(amount) || amount <= 0.0f) return -1.0f;
    float cap = kAmountCapPts;
    if (std::isfinite(max) && max > 0.0f && max * kAmountCapFrac < cap) cap = max * kAmountCapFrac;
    return amount > cap ? cap : amount;
}
inline HostR HostGate(const HostIn& h) noexcept {
    if (!h.on) return HostR::off;
    if (h.dup) return HostR::dup;
    if (!h.measured) return HostR::not_measured;
    if (h.test && !h.tools) return HostR::test_off;
    if (!h.found) return HostR::no_catcher;
    if (!h.type_ok) return HostR::type_off;
    if (!h.active) return HostR::gone;
    if (!std::isfinite(h.life) || !std::isfinite(h.max) || h.max <= 0.0f || h.max > kLifeMax || h.life > h.max * 1.001f) return HostR::values;
    if (CapAmount(h.amount, h.max) < 0.0f) return HostR::values;
    if (h.lethal && h.finishing) return HostR::finishing;
    // boss_hits_lethal=0: a relayed hit stops at 1; =1 (round 47 D2): any live catcher (life above 0) takes it, down to its finish
    if (!(h.life > (h.lethal ? 0.0f : kFloorSafe))) return HostR::floor;
    if (h.lethal && h.finish_spent && !(h.life > kFloorLethal)) return HostR::finish_spent;
    if (!h.rate_ok) return HostR::rate;
    return HostR::applied;
}
// ---------------------------------------------------------------- round 47 (M13 D2): her relayed hit may finish his catcher
// With boss_hits_lethal=1 (the default since 2026-12-06, the user's decision) a relayed hit that would take his catcher to
// kFloorLethal (0.01) or below FINISHES it, and only through the game's own path, never by a raw write of 0 (RE this round, the apply
// 0x142A68DA0): the apply alone writes life +0x13C, as max(life - hit, floor) with floor 0.01 unless the parsed hit carries the bit
// 0x80 without 0x2000 (FUN_1429F0E60 sets 0x80 when the attack resource's +0x90 flag bit 6 is clear: the hematic hits); at 0 it
// sets the killed bit 0x200, records the death hit (+0x538 place, +0x550 part) and posts its health message 0x25B051A2 (ratio 0)
// to the entity; the catcher's handler of that message starts the death action, whose event 0x3F3 (FUN_142A241D0) posts DEFEAT
// 0x4C8F5A9D to the catcher manager. The catcher update FUN_142A56D30 only reads +0x13C. So the host writes his life down to
// kFloorLethal (a value the game's own apply leaves) and hands one real DamageInfo of a hematic attack to the catcher's entity
// (ecombat::BossApply: the game's OnHit, its damage queue, the MsgDamage gate 0x142A25A60, the apply): the game ends it itself.
// HostPlanOf: his new life and whether the hit finishes. boss_hits_lethal=0: max(life - d, 1), never a finish.
struct HostPlan {
    float life = -1;
    bool finish = false;
};
inline HostPlan HostPlanOf(float life, float d, bool lethal) noexcept {
    HostPlan p;
    const float n = life - d;
    if (lethal && !(n > kFloorLethal)) return p.life = life < kFloorLethal ? life : kFloorLethal, p.finish = true, p;
    const float f = Floor(lethal);
    p.life = n > f ? n : f;
    return p;
}
// His new life: max(life - d, floor) (d already capped; the finish's life when the hit finishes).
inline float HostApply(float life, float d, bool lethal) noexcept { return HostPlanOf(life, d, lethal).life; }
// The attack of the finishing game hit: her own hit's attack (kind 3: the one her measure detour read from her real hit, which hurt
// her copy of that catcher) on the first try, then the apply's own hematic set (its tail 0x142A69660 names 0x0E..0x10 and
// 0x168..0x16A): BloodGrenadeBlast 0x168, the hematic grenade 0x0E, in turn.
constexpr std::uint16_t kFinishAttacks[] = {0x168, 0x0E};
constexpr unsigned kFinishTries = 3;        // game hits per finish (each waits kFinishWaitMs for the queued hit to land)
constexpr double kFinishWaitMs = 1000.0;
constexpr float kFinishAmount = 100.0f;     // the game hit's amount (his life is 0.01 by then: any hematic damage ends it)
inline constexpr bool HematicAttack(std::uint16_t a) noexcept { return (a >= 0x0E && a <= 0x10) || (a >= 0x168 && a <= 0x16A); }
inline constexpr bool HerAttackUsable(std::uint16_t a) noexcept { return a != 0 && a <= 0x1FF; }
inline std::uint16_t FinishAttackOf(std::uint16_t her, unsigned attempt) noexcept {
    if (HerAttackUsable(her)) {
        if (attempt == 0) return her;
        --attempt;
    }
    return kFinishAttacks[attempt % (sizeof(kFinishAttacks) / sizeof(kFinishAttacks[0]))];
}
// One pending finish, stepped at the host's tick: done when his life reads 0 or below; gone when the record (key and component) is
// no longer live; a game hit when due; gave_up after kFinishTries hits that did not end it (left at 0.01: his own hit ends it).
enum class FinishAct : std::uint8_t { deliver = 0, wait, done, gone, gave_up };
struct FinishIn {
    bool present = false;  // the record of the key is there with the same component
    bool active = false;   // live, not dismissed
    float life = -1;
    unsigned tries = 0;
    double now_ms = 0, next_ms = 0;
};
inline FinishAct FinishNext(const FinishIn& f) noexcept {
    if (f.present && std::isfinite(f.life) && f.life <= 0.0f) return FinishAct::done;
    if (!f.present || !f.active) return FinishAct::gone;
    if (f.now_ms < f.next_ms) return FinishAct::wait;
    if (f.tries >= kFinishTries) return FinishAct::gave_up;
    return FinishAct::deliver;
}
// ---------------------------------------------------------------- hers ends with his (round 20 of the releases, catcher_end=1)
// His catcher ended when his DEFEAT edge came, or when his CATCH says exactly 0 % for kEndHoldMs after it was seen alive. "Near 0" is not
// an end: his life waits at 0.01 for the finish, and the floor of 1 on a large maximum also reads near 0; -1 is an unknown life.
// The guest then ends her copy the same way he ended his: its life down to kEndLife and one real hematic hit (FinishNext); a copy
// that three hits did not end retreats.
constexpr double kEndHoldMs = 500.0;
constexpr double kEndFreshMs = 3000.0;  // his CATCH entry counts while it is at most this old
constexpr float kEndLife = 0.01f;
struct HisLife {
    bool alive = false;      // his life was read above 0 while paired
    double zero_ms = -1;     // since when it reads exactly 0 (-1: it does not)
};
inline bool HisEnded(HisLife& s, float hp, double age_ms, bool defeated, double now_ms) noexcept {
    if (defeated) return true;
    if (!std::isfinite(hp) || hp != 0.0f || !(age_ms >= 0 && age_ms <= kEndFreshMs)) {
        if (std::isfinite(hp) && hp > 0.0f) s.alive = true;
        s.zero_ms = -1;
        return false;
    }
    if (!s.alive) return false;
    if (s.zero_ms < 0) s.zero_ms = now_ms;
    return now_ms - s.zero_ms >= kEndHoldMs;
}
inline const char* FinishActName(FinishAct a) noexcept {
    switch (a) {
        case FinishAct::deliver: return "deliver";
        case FinishAct::wait: return "wait";
        case FinishAct::done: return "done";
        case FinishAct::gone: return "gone";
        case FinishAct::gave_up: return "gave_up";
    }
    return "?";
}
// The BHT1 result byte for a HostR (bshare::HitR values; boss_share_rules.hpp): applied 0, not_shared 1, wrong_id 2, dead 4,
// values 9, rate 10, lethal 11, failed 12, test_off 14, kind 15, no_change 16.
inline std::uint8_t HitRByte(HostR r) noexcept {
    switch (r) {
        case HostR::applied: return 0;
        case HostR::off: return 1;
        case HostR::no_catcher: return 2;
        case HostR::gone: return 4;
        case HostR::values: return 9;
        case HostR::rate: return 10;
        case HostR::floor: return 11;
        case HostR::failed: return 12;
        case HostR::test_off: return 14;
        case HostR::not_measured: return 15;
        case HostR::dup: return 16;
        case HostR::type_off: return 1;
        case HostR::phase_floor: return 11;  // round 47 (M13 G108): as the floor (lethal)
        case HostR::finishing: return 4;     // round 47 (M13 D2): as dead (its end is on its way)
        case HostR::finish_spent: return 11;  // as the floor (lethal)
        case HostR::game_hit: return 0;      // applied (the game's own update takes it)
        case HostR::count: break;
    }
    return 12;
}

// The hit seqs the host applied (the newest kSeqRing; cleared on a new link session).
struct SeqRing {
    std::uint32_t s[kSeqRing] = {};
    unsigned n = 0, at = 0;
    bool Seen(std::uint32_t seq) const noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (s[i] == seq) return true;
        return false;
    }
    void Add(std::uint32_t seq) noexcept {
        s[at] = seq;
        at = (at + 1) % kSeqRing;
        if (n < kSeqRing) ++n;
    }
    void Clear() noexcept { n = 0, at = 0; }
};
// At most kHitsPerSecond in any one-second window.
struct Rate {
    double t[kHitsPerSecond] = {};
    unsigned n = 0, at = 0;
    bool Ok(double now_ms) const noexcept { return n < kHitsPerSecond || now_ms - t[at] >= 1000.0; }
    void Note(double now_ms) noexcept {
        t[at] = now_ms;
        at = (at + 1) % kHitsPerSecond;
        if (n < kHitsPerSecond) ++n;
    }
};

// ---------------------------------------------------------------- the guest: the pair's end
// Her paired catcher retreats (once) when his catcher is gone from her view (an end edge or no CATCH for 3 s) or the link dropped,
// while hers is still live and not retreating already.
inline constexpr bool RetreatDue(bool host_present, bool link_up, bool her_active, bool her_retreating, bool retreat_sent) noexcept {
    return (!host_present || !link_up) && her_active && !her_retreating && !retreat_sent;
}

// The guest's test target (catcher_link 2): her pair's host key when one is paired, else his catcher nearest to her Sam in her view.
inline int PickTarget(const Pair* p, int np, const Cat* host, int nh, const double* me, bool me_ok) noexcept {
    if (np > 0) {
        for (int i = 0; i < nh; ++i)
            if (host[i].key == p[0].host_key) return i;
    }
    int best = -1;
    double bd = 0;
    for (int i = 0; i < nh; ++i) {
        if (!host[i].active || host[i].key == 0) continue;
        const double d = me_ok && host[i].pos_ok ? Dist(host[i].pos, me) : 1e9;
        if (best < 0 || d < bd) best = i, bd = d;
    }
    return best;
}

// ================================================================ round 47 (M13 G106 / G107): the catcher types, the S3-0 census, the
// one-sided puppet (docs/coop-session.md "Catcher fights after a capture", "Round 47: every catcher type, the census, the puppet").
// The record's type + 1 (btrules::CatcherTypeName): 1 Octopus, 2 Quad, 3 Whale, 4 Titan, 5 Ghost.
constexpr std::uint8_t kClass1Octopus = 1, kClass1Whale = 3, kClass1Titan = 4, kClass1Ghost = 5;
struct TypeInfo {
    std::uint8_t class1;
    const char* name;       // its word in catcher_link_types
    boss::Class cls;        // its class in BST1 / BHT1
    bool base_life;         // its life is the DSCatcherBaseComponent's (+0x13C / +0x138): the Quad [P], the Octopus [D r35-catchers 5:
                            // its body's MsgDamage is a stub, the hits reach the base], the Whale and the ghost [U: read at run time]
    const char* body_path;  // the cutscene body (a DSControlledEntityResource: no AI, no collision of its own) standing in for it on her
    const char* body_guid;  // screen, read from the game's packfiles (tools/re/ds_archive.py); null: none known
};
inline const TypeInfo* TypeOf(std::uint8_t class1) noexcept {
    static const TypeInfo k[] = {
        {kClass1Octopus, "octopus", boss::Class::catcher_base, true, "ds/entities/cinematics/demo_cto_main_knot", "f9d91f54-f411-c54d-8959-574da3d615e4"},
        {kClass1Quad, "quad", boss::Class::quad, true, "ds/entities/cinematics/demo_ctq_main_def", "80a45cda-726e-fd40-ae8b-2de2d7112596"},
        {kClass1Whale, "whale", boss::Class::catcher_base, true, nullptr, nullptr},
        {kClass1Titan, "titan", boss::Class::titan, false, "ds/entities/cinematics/demo_ctt_main_def_new", "1fc4b36f-6226-dc40-b777-4da91f051a67"},
        {kClass1Ghost, "ghost", boss::Class::catcher_base, true, nullptr, nullptr},
    };
    for (const TypeInfo& t : k)
        if (t.class1 == class1) return &t;
    return nullptr;
}
inline constexpr std::uint32_t TypeBit(std::uint8_t class1) noexcept { return class1 >= 1 && class1 <= 8 ? 1u << class1 : 0u; }
// The types the link may pair (a base-component life): never the Titan (its life is its own damage component's: M13 G108).
constexpr std::uint32_t kTypesLinkable = TypeBit(kClass1Octopus) | TypeBit(kClass1Quad) | TypeBit(kClass1Whale) | TypeBit(kClass1Ghost);
// The types with a known cutscene body (the one-sided puppet).
constexpr std::uint32_t kTypesPuppet = TypeBit(kClass1Octopus) | TypeBit(kClass1Quad) | TypeBit(kClass1Titan);
constexpr std::uint32_t kTypesAll = kTypesLinkable | kTypesPuppet;
// catcher_link_types' default: the Quad (20261206-054245-two-games-catcher-link) and, since release round 20, the Octopus
// (20261221-232822-two-games-octopus-link). design35b 4.6: the other types stay out until a two-game run passes with them.
constexpr std::uint32_t kTypesDefault = TypeBit(kClass1Quad) | TypeBit(kClass1Octopus);
inline constexpr bool Linkable(std::uint8_t class1, std::uint32_t mask) noexcept { return (TypeBit(class1) & mask & kTypesLinkable) != 0; }
// The guest pairs an Octopus only with a host that says it takes hits on one (kCap3OctopusLink): an older one refuses them by type while
// her copy's life would be held on his, so she could not hurt it at all.
inline constexpr bool PairType(std::uint8_t class1, std::uint32_t mask, bool peer_octopus) noexcept {
    return Linkable(class1, mask) && (class1 != kClass1Octopus || peer_octopus);
}
inline constexpr bool PuppetType(std::uint8_t class1, std::uint32_t mask) noexcept { return (TypeBit(class1) & mask & kTypesPuppet) != 0; }
// Round 20: the Octopus is linked by default, but its cutscene body was never seen in a run: drawn only with catcher_puppet=2.
inline constexpr std::uint32_t PuppetMask(std::uint32_t types, int puppet_level) noexcept {
    return puppet_level >= 2 ? types : puppet_level == 1 ? types & ~TypeBit(kClass1Octopus) : 0u;
}
// "quad,octopus" (commas, semicolons or spaces; any case; "octpus" and "lion" too; "all"; "none" and empty: nothing). An unknown word
// adds nothing and counts in *bad.
inline std::uint32_t ParseTypes(const char* s, unsigned* bad = nullptr) noexcept {
    std::uint32_t m = 0;
    unsigned nbad = 0;
    auto sep = [](char c) { return c == ',' || c == ' ' || c == '\t' || c == ';'; };
    auto eq = [](const char* a, const char* b) {
        while (*a && *a == *b) ++a, ++b;
        return *a == 0 && *b == 0;
    };
    if (s) {
        while (*s) {
            while (*s && sep(*s)) ++s;
            char w[16] = {};
            unsigned n = 0;
            bool too_long = false;
            while (*s && !sep(*s)) {
                const char c = *s++;
                if (n < sizeof(w) - 1)
                    w[n++] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
                else
                    too_long = true;
            }
            if (!n) continue;
            bool found = false;
            if (!too_long) {
                if (eq(w, "none")) found = true;
                else if (eq(w, "all")) m |= kTypesAll, found = true;
                else if (eq(w, "octpus")) m |= TypeBit(kClass1Octopus), found = true;
                else if (eq(w, "lion")) m |= TypeBit(kClass1Quad), found = true;
                for (std::uint8_t c = 1; c <= 5 && !found; ++c)
                    if (const TypeInfo* t = TypeOf(c); t && eq(w, t->name)) m |= TypeBit(c), found = true;
            }
            if (!found) ++nbad;
        }
    }
    if (bad) *bad = nbad;
    return m;
}
// "octopus,quad" ("none" for 0) into out (always terminated when cap > 0).
inline void TypesText(std::uint32_t mask, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::size_t k = 0;
    out[0] = 0;
    auto put = [&](const char* t) {
        for (; *t && k + 1 < cap; ++t) out[k++] = *t;
        out[k] = 0;
    };
    for (std::uint8_t c = 1; c <= 5; ++c)
        if (mask & TypeBit(c))
            if (const TypeInfo* t = TypeOf(c)) {
                if (k) put(",");
                put(t->name);
            }
    if (!k) put("none");
}

// ---------------------------------------------------------------- the S3-0 census (boss_sync's BST1 entries; read only)
// One record's life as the census lists it: the base component's for a base-life type, the Titan's damage component's
// ([dmg+0x880]+0x50 / +0x54 [D design35b 7]) for the Titan, else the record's percent (+0xF4) of 100; -1 / -1 unknown.
struct CensusLife {
    float health = -1, max = -1;
    const char* src = "none";
};
inline bool LifeOk(float life, float max) noexcept {
    return std::isfinite(life) && std::isfinite(max) && max > 0.0f && max <= kLifeMax && life >= -0.001f && life <= max * 1.001f;
}
inline CensusLife CensusLifeOf(std::uint8_t class1, bool base_found, float base_life, float base_max, bool titan_found, float titan_life,
                               float titan_max, float rec_pct) noexcept {
    CensusLife c;
    const TypeInfo* t = TypeOf(class1);
    const bool base_first = !t || t->base_life;
    if (base_first && base_found && LifeOk(base_life, base_max)) return c.health = base_life, c.max = base_max, c.src = "base +0x13C", c;
    if (titan_found && LifeOk(titan_life, titan_max)) return c.health = titan_life, c.max = titan_max, c.src = "titan [dmg+0x880]+0x50", c;
    if (!base_first && base_found && LifeOk(base_life, base_max)) return c.health = base_life, c.max = base_max, c.src = "base +0x13C", c;
    if (std::isfinite(rec_pct) && rec_pct >= 0.0f && rec_pct <= 100.5f) return c.health = rec_pct, c.max = 100.0f, c.src = "record +0xF4 %", c;
    return c;
}

// ---------------------------------------------------------------- the link mode of one of his catchers (the census' line)
// pair: the link pairs it with hers; puppet: her screen shows its stand-in; local: she has her own of its class within 60 m (each
// world fights its own: the type is not in catcher_link_types, or the link is off); host_only: nothing of it in her world.
enum class LinkMode : std::uint8_t { host_only = 0, pair, puppet, local };
inline const char* LinkModeName(LinkMode m) noexcept {
    switch (m) {
        case LinkMode::host_only: return "host_only";
        case LinkMode::pair: return "pair";
        case LinkMode::puppet: return "puppet";
        case LinkMode::local: return "local";
    }
    return "?";
}
inline constexpr LinkMode LinkModeOf(bool paired, bool puppet, bool hers_near) noexcept {
    return paired ? LinkMode::pair : puppet ? LinkMode::puppet : hers_near ? LinkMode::local : LinkMode::host_only;
}
// One of hers of host's class within max_m of it (any record of hers that is live and placed).
inline bool HersNear(const Cat& host, const Cat* her, int ng, double max_m = kPairMaxM) noexcept {
    if (!Pairable(host) || !her) return false;
    for (int j = 0; j < ng; ++j)
        if (Pairable(her[j]) && her[j].class1 == host.class1 && Dist(host.pos, her[j].pos) <= max_m) return true;
    return false;
}

// ---------------------------------------------------------------- round 47 F0 (review lesson 10): the same area
// His catcher places (CATCH: his world's coordinates, no area) mean something on her map only while both games are in the same area:
// the pairs, the puppets and the census' "one of hers near" compare places only then. mine: her area; host_scene: his from his
// scene AREA (scene::HostArea, fresh); host_bst: his from his newest BST1 (boss_sync::PartnerArea, fresh). Each -1 (or 0xFFFF)
// when unknown. Any known one of his naming another area: differ; else one naming hers: same; else unknown (nothing compared).
enum class AreaMatch : std::uint8_t { same = 0, differ, unknown };
inline constexpr bool AreaKnown(int a) noexcept { return a >= 0 && a != 0xFFFF; }
inline constexpr AreaMatch AreaMatchOf(int mine, int host_scene, int host_bst) noexcept {
    if (!AreaKnown(mine)) return AreaMatch::unknown;
    if ((AreaKnown(host_scene) && host_scene != mine) || (AreaKnown(host_bst) && host_bst != mine)) return AreaMatch::differ;
    if (AreaKnown(host_scene) || AreaKnown(host_bst)) return AreaMatch::same;
    return AreaMatch::unknown;
}
inline const char* AreaMatchText(AreaMatch m) noexcept {
    switch (m) {
        case AreaMatch::same: return "the same area";
        case AreaMatch::differ: return "the host is in another area";
        case AreaMatch::unknown: return "the host's area is unknown";
    }
    return "?";
}

// ---------------------------------------------------------------- the one-sided puppet (her screen; the guest, host_save=1)
constexpr double kPuppetDrawM = 300.0;    // her Sam within 300 m of his catcher (bt211's catcher territory reads 280 m [P])
constexpr double kPuppetKeepM = 350.0;     // a puppet already up stays to 350 m
constexpr double kPuppetClusterM = 10.0;   // one body for his catchers within 10 m of each other (a bring makes three at one place [P])
constexpr int kPuppetMax = 2;              // at most two bodies
constexpr double kPuppetStableMs = 2000.0; // a candidate held 2 s before its body is loaded
constexpr double kPuppetLostMs = 1500.0;   // a puppet whose catcher left the pick for 1.5 s is removed
constexpr unsigned kPuppetLoadsPerArea = 6;  // body loads per area (then none until the next area)
constexpr unsigned kPuppetFailsPerType = 3;  // failed loads of one body (then that type has none this game run)
// The host's catchers that get a puppet on her screen: live, placed, a type with a body in mask, not in a pair, no record of hers of
// its class within kPairMaxM of it (she pairs or fights her own), her Sam placed and within kPuppetDrawM (kPuppetKeepM for a key in
// prev), one per kPuppetClusterM cluster; the keys in prev first (sticky), then the nearest to her Sam. Writes host indexes; the count.
inline int PickPuppets(const Cat* host, int nh, const Cat* her, int ng, const Pair* p, int np, const std::uint32_t* prev, int nprev, const double* me,
                       bool me_ok, std::uint32_t mask, int* out, int cap) noexcept {
    if (!host || !out || !me || !me_ok || cap <= 0 || nh <= 0) return 0;
    if (cap > kPuppetMax) cap = kPuppetMax;
    constexpr int kMaxEach = 16;
    if (nh > kMaxEach) nh = kMaxEach;
    auto ok = [&](int i, double reach) {
        const Cat& c = host[i];
        if (!Pairable(c) || !PuppetType(c.class1, mask)) return false;
        if (p && FindHost(p, np, c.key) >= 0) return false;
        if (her && HersNear(c, her, ng)) return false;
        return Dist(c.pos, me) <= reach;
    };
    auto clustered = [&](int i, int n) {
        for (int k = 0; k < n; ++k)
            if (host[out[k]].class1 == host[i].class1 && Dist(host[out[k]].pos, host[i].pos) <= kPuppetClusterM) return true;
        return false;
    };
    int n = 0;
    for (int k = 0; prev && k < nprev && n < cap; ++k)
        for (int i = 0; i < nh; ++i)
            if (host[i].key == prev[k] && ok(i, kPuppetKeepM) && !clustered(i, n)) {
                out[n++] = i;
                break;
            }
    bool used[kMaxEach] = {};
    for (int k = 0; k < n; ++k) used[out[k]] = true;
    while (n < cap) {
        int bi = -1;
        double bd = 0;
        for (int i = 0; i < nh; ++i) {
            if (used[i] || !ok(i, kPuppetDrawM) || clustered(i, n)) continue;
            const double d = Dist(host[i].pos, me);
            if (bi < 0 || d < bd || (d == bd && host[i].key < host[bi].key)) bi = i, bd = d;
        }
        if (bi < 0) break;
        used[bi] = true;
        out[n++] = bi;
    }
    return n;
}
// Round 47 F0: the guest's pass compares his places with hers only in the same area (AreaMatchOf): another or an unknown area gives
// no puppet and no pair (the ones up are removed / unpaired by the caller).
inline constexpr bool PlacesComparable(AreaMatch a) noexcept { return a == AreaMatch::same; }
inline int PickPuppetsIn(AreaMatch a, const Cat* host, int nh, const Cat* her, int ng, const Pair* p, int np, const std::uint32_t* prev, int nprev,
                         const double* me, bool me_ok, std::uint32_t mask, int* out, int cap) noexcept {
    return PlacesComparable(a) ? PickPuppets(host, nh, her, ng, p, np, prev, nprev, me, me_ok, mask, out, cap) : 0;
}
inline int KeepPairsIn(AreaMatch a, const Pair* prev, int np, const Cat* host, int nh, const Cat* her, int ng, Pair* out, int cap) noexcept {
    return PlacesComparable(a) ? KeepPairs(prev, np, host, nh, her, ng, out, cap) : 0;
}
// The puppet's rows (right, forward, up; z up): turned about the vertical to face her Sam from its place (the identity when the two
// are one place). The same matrix as a quaternion about z by atan2(dx, dy) (world_cargo_rules RowsFromQuat).
inline void FaceRows(const double* from, const double* to, float (&r)[3][3]) noexcept {
    double dx = to[0] - from[0], dy = to[1] - from[1];
    const double l = std::sqrt(dx * dx + dy * dy);
    if (!(l > 1e-3) || !std::isfinite(l)) dx = 0, dy = 1;
    else dx /= l, dy /= l;
    r[0][0] = static_cast<float>(dy), r[0][1] = static_cast<float>(-dx), r[0][2] = 0.0f;
    r[1][0] = static_cast<float>(dx), r[1][1] = static_cast<float>(dy), r[1][2] = 0.0f;
    r[2][0] = 0.0f, r[2][1] = 0.0f, r[2][2] = 1.0f;
}

// ================================================================ round 47 (M13 G108): the Titan (Higgs part 1 m610, Amelie's Beach m650)
// docs/coop-session.md "The Titan link (M13 G108)". The Titan has no freeze lever and her world has no mission (so no Titan of her
// own): the host's Titan is linked by LIFE only, taken from her relayed hits (her test hits today: the puppet is a body only), never
// paired (its life is its own damage component's, not the base +0x13C the pair follows and measures). "titan" in catcher_link_types
// (not in the default) turns it on: the host takes BHT1 class titan on his Titan record, her screen draws its puppet.
// Life: DSCatcherTitanDamageComponent [+0x880] = the Titan component +0xE0; [..]+0x50 life, +0x54 max, +0x134 flags [D r35-amelie 2].
// The game's own update 0x142A5EC50 [D this round, 0x142A5F944..0x142A5FBE9]: h -= min(sum x dmg+0x8E0, dmg+0x8E4); the ratio h / max
// (clamped to [0, 1]) picks a phase entry of the table [dmg+0x8A8] (+0x20 count, +0x28 the entry pointers; entry +0x20 lo, +0x24 hi:
// the first with lo <= r <= hi); when the hit moved the ratio into another entry, the life is put back to min(lo(old) x max + 100,
// h before) on its strict path (flag bit 29 SET, or bit 29 clear and its timer / AI checks say so); only its scripted phase advance
// lets a hit cross. A relayed hit always takes the strict path: it fills the current phase down to its floor and never crosses
// (the host's own hits and his mission's script move the phase): design35b's clamp-to-phase-floor.
constexpr int kTitanPhaseMax = 16;       // the phase entries read (the fight has a handful)
constexpr float kTitanPhaseMargin = 100.0f;  // the game's floor: lo x max + 100 (0x143B93074 = 100.0f)
constexpr std::uint32_t kTypesTitanTake = TypeBit(kClass1Titan);
// The host takes her relayed hits on his Titan (and her screen draws its puppet) only when "titan" is in catcher_link_types.
inline constexpr bool TitanTakes(std::uint8_t class1, std::uint32_t mask) noexcept { return class1 == kClass1Titan && (mask & kTypesTitanTake) != 0; }
// A type the host's apply takes: a linkable base-life type in the mask, or the Titan with "titan" in the mask.
inline constexpr bool HostTakesType(std::uint8_t class1, std::uint32_t mask) noexcept { return Linkable(class1, mask) || TitanTakes(class1, mask); }
struct TitanPhases {
    int n = 0;                       // entries read (0: the table is unknown)
    float lo[kTitanPhaseMax] = {}, hi[kTitanPhaseMax] = {};
};
inline float TitanRatio(float life, float max) noexcept {
    if (!std::isfinite(life) || !std::isfinite(max) || max <= 0.0f) return -1.0f;
    float r = life / max;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    return r;
}
// The phase entry of a ratio as the game picks it (the first entry with lo <= r <= hi); -1 none.
inline int TitanPhaseOf(float ratio, const TitanPhases& t) noexcept {
    if (!(ratio >= 0.0f)) return -1;
    const int n = t.n < kTitanPhaseMax ? t.n : kTitanPhaseMax;
    for (int i = 0; i < n; ++i)
        if (t.lo[i] <= ratio && ratio <= t.hi[i]) return i;
    return -1;
}
// The table is usable: 1..kTitanPhaseMax entries, each finite, 0 <= lo <= hi <= 1 (a little slack).
inline bool TitanPhasesOk(const TitanPhases& t) noexcept {
    if (t.n < 1 || t.n > kTitanPhaseMax) return false;
    for (int i = 0; i < t.n; ++i)
        if (!std::isfinite(t.lo[i]) || !std::isfinite(t.hi[i]) || t.lo[i] < -0.001f || t.hi[i] > 1.001f || t.lo[i] > t.hi[i]) return false;
    return true;
}
enum class TitanWhy : std::uint8_t { ok = 0, clamped, at_floor, values };
struct TitanNew {
    TitanWhy why = TitanWhy::values;
    float life = -1;   // the new life (ok / clamped)
    int phase = -1;    // the current phase entry
    float floor = -1;  // the current phase's floor (lo x max + 100; -1 none known)
};
// His new Titan life for one relayed amount d (already capped): life - d, never across the current phase entry (put at
// min(lo x max + 100, life) as the game's strict path does), never below Floor(lethal). at_floor: nothing would change (the
// current phase is filled: only his own hits or his script go on). values: life / max / the table out of range.
inline TitanNew TitanHostApply(float life, float max, float d, bool lethal, const TitanPhases& t) noexcept {
    TitanNew r;
    if (!std::isfinite(life) || !std::isfinite(max) || max <= 0.0f || max > kLifeMax || life > max * 1.001f || !std::isfinite(d) || d <= 0.0f) return r;
    if (!TitanPhasesOk(t)) return r;
    const int p0 = TitanPhaseOf(TitanRatio(life, max), t);
    if (p0 < 0) return r;
    r.phase = p0;
    r.floor = t.lo[p0] * max + kTitanPhaseMargin;
    float nl = life - d;
    TitanWhy why = TitanWhy::ok;
    if (TitanPhaseOf(TitanRatio(nl, max), t) != p0) {
        nl = r.floor < life ? r.floor : life;
        why = TitanWhy::clamped;
    }
    const float f = Floor(lethal);
    if (nl < f) nl = f;
    if (!(nl < life - 0.001f)) return r.why = TitanWhy::at_floor, r.life = life, r;
    r.why = why, r.life = nl;
    return r;
}
inline const char* TitanWhyText(TitanWhy w) noexcept {
    switch (w) {
        case TitanWhy::ok: return "applied";
        case TitanWhy::clamped: return "applied, held at the phase floor (a relayed hit never crosses a phase)";
        case TitanWhy::at_floor: return "at the phase floor (the current phase is filled: his own hits or his mission move it on)";
        case TitanWhy::values: return "life, max or the phase table out of range";
    }
    return "?";
}
// Round 47 (M13 D2): with boss_hits_lethal=1, a relayed hit on his Titan at its phase floor is not refused: it goes to the game's own
// damage path as one real DamageInfo on the Titan's entity (ecombat::BossApply), at most one a second, and his Titan's own update
// 0x142A5EC50 takes it by its own rules (its phase floor and its scripted phase advance decide; nothing is written by us). With
// boss_hits_lethal=0 the phase floor refuses it as before.
constexpr double kTitanGameHitMs = 1000.0;
inline constexpr bool TitanGameHitDue(bool lethal, TitanWhy why, double now_ms, double last_ms) noexcept {
    return lethal && why == TitanWhy::at_floor && now_ms - last_ms >= kTitanGameHitMs;
}

}  // namespace st::btrules::catlink
