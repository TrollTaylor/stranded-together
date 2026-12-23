// Enemy sync P1a (docs/enemy-sync.md 8): the pure rules the host sender and the guest's mirrors run on. No game, no link:
// unit-tested in tests/enemy_rules_tests.cpp (st_enemy_rules_tests).
//
//   Schedule       the SEN1 classes by distance from the guest (10 Hz within the mirror radius, 2 Hz within 1000 m, 0.2 Hz the
//                  rest), oldest first, at most 32 entries a frame and 2 frames a tick
//   PoseSlots      the nearest n (0..8) enemies realized on the host within 120 m of the guest (10 m hysteresis), each with a
//                  stable slot; 10 Hz for the nearest 3, 5 Hz for the rest
//   SenderClock    the host's tick clock seen from the guest (unwrapped; offset = min(receive - sent))
//   Track          one enemy's SEN1 samples: interpolated 100 ms behind, extrapolated by its velocity for at most 300 ms, a
//                  jump of more than 5 m between two samples a snap, the yaw along the shortest arc
//   Band           what the guest's mirror driver does with an error: nothing, the per-tick set, or a teleport (<= 2 a second)
//   Eligible       whether the guest may freeze its copy (every refusal named)
//   Lease          when a frozen mirror is given back (silence, range, unrealized, off), held (a cutscene) or forgotten (a game
//                  sequence took it)
//   CutsceneHold   hold everything through a cutscene, release everything 2 s after it ends
//   KeySet         a lock-free set of entity -> actor id (the frozen mirrors; the host's shooters), read on any thread
//   EnemyShotGate  when an enemy shot is replayed against the mirror's render time
//   SamPolicy      keep / drop for a hit on our Sam: replays by kind, and hits from frozen mirrors
//   FingerprintGate whether both games mirror this world (both on, equal fingerprints, a fresh peer)
//
// P2 (round 17, docs/enemy-sync.md 9): her hits on the host's enemies and their outcomes
//   AttackOk       the attacks a HIT may carry (1..0x18C, never 0x180 AimTarget)
//   HitVerdict     a hit on an entity at Entity OnHit: pass (not a mirror), drop, or drop and capture (hers, hits on)
//   HitDedupe      the guest's 300 ms dedupe of one hit seen twice (the same key, serial and attack; serial 0 never dedupes)
//   ToLocal/ToWorld a point (or a direction) in an enemy's yaw frame and back
//   HostSerial     the serial the host stamps for a guest serial (the same guest serial -> the same host serial)
//   RateLimit      the host's HITs a second per enemy and in all
//   ApplyGate      whether the host applies a HIT (every refusal named, the HITRES result)
//   OutcomeOf      an enemy's defeat from the MULE state (+0xEA0) and the down bits (+0xEA4)
//   MergeOutcome   the guest's table: newer versions win, dead is sticky (only a revive from the host lifts it)
//   DeadRelease    a mirror given back: alive, or (the host's is dead) hidden and asleep here
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "shot_wire.hpp"

namespace st::erules {

inline constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- classes
enum class Class : std::uint8_t { near10 = 0, mid2 = 1, far02 = 2 };
inline constexpr double kMidRadiusM = 1000.0;
inline constexpr double kPeriodMs[3] = {100.0, 500.0, 5000.0};
inline Class ClassOf(double dist_m, double radius_m) noexcept {
    if (!(dist_m >= 0)) return Class::far02;
    return dist_m <= radius_m ? Class::near10 : dist_m <= kMidRadiusM ? Class::mid2 : Class::far02;
}
inline double PeriodOf(Class c) noexcept { return kPeriodMs[static_cast<unsigned>(c) < 3 ? static_cast<unsigned>(c) : 2]; }
// How old a frame may be and still count as fresh for its class (3 periods: 0.3 s / 1.5 s / 15 s).
inline double FreshMs(Class c) noexcept { return 3.0 * PeriodOf(c); }

// ---------------------------------------------------------------- the SEN1 schedule
struct Cand {
    std::uint32_t id = 0;
    double dist = -1;  // from the guest's place (m); < 0 unknown (the far class)
};
class Schedule {
public:
    static constexpr unsigned kMaxIds = 256, kPerFrame = 32, kFramesPerTick = 2, kPerTick = kPerFrame * kFramesPerTick;
    static constexpr double kSlackMs = 10.0;  // a tick's jitter: due a little early rather than a whole tick late
    void Reset() noexcept { n_ = 0; }
    // Picks this tick's entries: the indices into `in`, the 10 Hz class first, then the 2 Hz, then the rest, each oldest first.
    // At most min(cap, kPerTick). Their send time becomes `now`.
    unsigned Pick(const Cand* in, unsigned n, double now, double radius_m, unsigned* out, unsigned cap) noexcept {
        if (cap > kPerTick) cap = kPerTick;
        struct Due {
            unsigned i;
            unsigned cls;
            double last;
        };
        Due due[kMaxIds];
        unsigned nd = 0;
        for (unsigned i = 0; i < n && nd < kMaxIds; ++i) {
            const Class c = ClassOf(in[i].dist, radius_m);
            const double last = LastOf(in[i].id);
            if (now - last >= PeriodOf(c) - kSlackMs) due[nd++] = Due{i, static_cast<unsigned>(c), last};
        }
        std::sort(due, due + nd, [](const Due& a, const Due& b) { return a.cls != b.cls ? a.cls < b.cls : a.last != b.last ? a.last < b.last : a.i < b.i; });
        unsigned k = 0;
        for (unsigned j = 0; j < nd && k < cap; ++j) {
            out[k++] = due[j].i;
            SetLast(in[due[j].i].id, now);
        }
        return k;
    }
    double LastOf(std::uint32_t id) const noexcept {
        for (unsigned i = 0; i < n_; ++i)
            if (e_[i].id == id) return e_[i].last;
        return -1e18;
    }

private:
    struct E {
        std::uint32_t id;
        double last;
    };
    void SetLast(std::uint32_t id, double t) noexcept {
        for (unsigned i = 0; i < n_; ++i)
            if (e_[i].id == id) {
                e_[i].last = t;
                return;
            }
        if (n_ < kMaxIds) {
            e_[n_++] = E{id, t};
            return;
        }
        unsigned o = 0;  // full: the oldest goes
        for (unsigned i = 1; i < n_; ++i)
            if (e_[i].last < e_[o].last) o = i;
        e_[o] = E{id, t};
    }
    E e_[kMaxIds] = {};
    unsigned n_ = 0;
};

// ---------------------------------------------------------------- the pose slots (SEP1, host)
inline constexpr unsigned kPoseSlots = 8;
inline constexpr double kPoseRadiusM = 120.0, kPoseHystM = 10.0;
inline constexpr double kPoseSeatedRankM = 1000.0;  // round 29 T2: a seated V3 occupant's rank lead
inline constexpr double kPoseHitRankM = 500.0;      // round 45 (M11 G97): a MULE she hit lately (HitPoseBoost): behind a seated one
inline constexpr double kPoseSeatedRadiusM = 270.0;  // and its radius: the mirrors' (enemy_mirror_radius 250 + 20; a V3 truck is sent from 145 m)
inline constexpr double kPoseFastMs = 100.0, kPoseSlowMs = 200.0;
struct PoseCand {
    std::uint32_t id = 0;
    double dist = -1;
    bool realized = false;  // realized on the host (its pose can be captured); P2: a dead one too (its corpse keeps being posed)
    bool slow = false;      // P2: a dead or down one (it lies still) is posed in the 5 Hz half whatever its rank, and is not counted
                            // in the live ones' fast ranks
    bool seated = false;    // round 29 T2: a MULE riding a truck the host sends as V3 (its occupants go to the guest): ranked
                            // ahead of every other candidate, to kPoseSeatedRadiusM (the guest shows it only with the host's pose)
    bool hit = false;       // round 45 (M11 G97): she hit it in the last kHitPoseMs (HitPoseBoost): ranked kPoseHitRankM nearer
};
class PoseSlots {
public:
    void Reset() noexcept {
        for (unsigned k = 0; k < kPoseSlots; ++k) id_[k] = 0, period_[k] = 0;
    }
    // The nearest `count` (0..8) realized candidates within radius (members keep their slot to radius + hyst and rank hyst
    // nearer), each in a stable slot; the nearest 3 every 100 ms, the others every 200 ms.
    void Update(const PoseCand* c, unsigned n, unsigned count, double radius_m = kPoseRadiusM, double hyst_m = kPoseHystM) noexcept {
        if (count > kPoseSlots) count = kPoseSlots;
        struct R {
            unsigned i;
            double score;
        };
        R r[256];
        unsigned nr = 0;
        for (unsigned i = 0; i < n && nr < 256; ++i) {
            if (!c[i].realized || !c[i].id || !(c[i].dist >= 0)) continue;
            const bool member = SlotOf(c[i].id) >= 0;
            const double rad = c[i].seated && kPoseSeatedRadiusM > radius_m ? kPoseSeatedRadiusM : radius_m;
            if (c[i].dist > rad + (member ? hyst_m : 0.0)) continue;
            r[nr++] = R{i, c[i].dist - (member ? hyst_m : 0.0) - (c[i].seated ? kPoseSeatedRankM : 0.0) - (c[i].hit ? kPoseHitRankM : 0.0)};
        }
        std::sort(r, r + nr, [&](const R& a, const R& b) { return a.score != b.score ? a.score < b.score : c[a.i].id < c[b.i].id; });
        if (nr > count) nr = count;
        // free the slots of ids no longer chosen
        for (unsigned k = 0; k < kPoseSlots; ++k) {
            if (!id_[k]) continue;
            bool keep = false;
            for (unsigned j = 0; j < nr && !keep; ++j) keep = c[r[j].i].id == id_[k];
            if (!keep) id_[k] = 0, period_[k] = 0;
        }
        for (unsigned j = 0; j < nr; ++j) {
            const std::uint32_t id = c[r[j].i].id;
            if (SlotOf(id) >= 0) continue;
            for (unsigned k = 0; k < kPoseSlots; ++k)
                if (!id_[k]) {
                    id_[k] = id;
                    break;
                }
        }
        // periods by the real distance among the chosen live ones: the nearest 3 fast (a slow one, dead or down, never fast and
        // never ranked: it does not push a live attacker into the 5 Hz half)
        for (unsigned j = 0; j < nr; ++j) {
            const int k = SlotOf(c[r[j].i].id);
            if (k < 0) continue;
            unsigned rank = 0;
            for (unsigned m = 0; m < nr; ++m)
                if (!c[r[m].i].slow && (c[r[m].i].dist < c[r[j].i].dist || (c[r[m].i].dist == c[r[j].i].dist && m < j))) ++rank;
            period_[k] = rank < 3 && !c[r[j].i].slow ? kPoseFastMs : kPoseSlowMs;
        }
    }
    std::uint32_t Id(unsigned k) const noexcept { return k < kPoseSlots ? id_[k] : 0; }
    double Period(unsigned k) const noexcept { return k < kPoseSlots ? period_[k] : 0; }
    int SlotOf(std::uint32_t id) const noexcept {
        if (!id) return -1;
        for (unsigned k = 0; k < kPoseSlots; ++k)
            if (id_[k] == id) return static_cast<int>(k);
        return -1;
    }
    unsigned Used() const noexcept {
        unsigned u = 0;
        for (unsigned k = 0; k < kPoseSlots; ++k) u += id_[k] != 0;
        return u;
    }

private:
    std::uint32_t id_[kPoseSlots] = {};
    double period_[kPoseSlots] = {};
};

// ---------------------------------------------------------------- the sender's clock (guest)
struct SenderClock {
    bool have = false;
    double offset = 0;         // min(receive - sent): our clock minus the sender's, plus the fastest path
    double newest_sent = -1e18;
    void Reset() noexcept { *this = SenderClock{}; }
    double Unwrap(std::uint32_t sent) const noexcept {
        return newest_sent > -1e17 ? shotw::UnwrapNear(sent, newest_sent) : static_cast<double>(sent);
    }
    void Note(double sent, double rx) noexcept {
        const double o = rx - sent;
        if (!have || o < offset) offset = o;
        have = true;
        if (sent > newest_sent) newest_sent = sent;
    }
    // The sender time a mirror shows now: delay_ms behind the newest path.
    double Render(double now, double delay_ms = 100.0) const noexcept { return now - offset - delay_ms; }
};

// ---------------------------------------------------------------- one enemy's samples (guest)
inline constexpr double kInterpDelayMs = 100.0, kMaxExtrapMs = 300.0, kSnapM = 5.0;
struct Sample {
    double t = 0;  // the sender's unwrapped ms
    double pos[3] = {};
    float yaw = 0;
    float vel[3] = {};
    std::uint8_t state = 0;
    std::uint8_t phase = 0xFF, flags = 0;  // round 23 B: the entry's phase and flags (the mirror diagnostics, kInVehicle)
};
inline float WrapPi(float a) noexcept {
    double x = std::fmod(static_cast<double>(a) + kPi, 2.0 * kPi);
    if (x < 0) x += 2.0 * kPi;
    return static_cast<float>(x - kPi);
}
inline float YawLerp(float a, float b, double t) noexcept { return WrapPi(static_cast<float>(a + static_cast<double>(WrapPi(b - a)) * t)); }
inline double YawDiffDeg(float a, float b) noexcept { return std::fabs(static_cast<double>(WrapPi(a - b))) * 180.0 / kPi; }
struct Track {
    static constexpr unsigned kN = 8;
    Sample s[kN];
    unsigned n = 0;  // oldest first
    double rx_ms = -1e18;  // our clock at the newest sample
    void Reset() noexcept { n = 0, rx_ms = -1e18; }
    // Keeps the newest kN by sender time; an older-or-equal one is dropped (a duplicate or reordered frame).
    bool Push(const Sample& x, double rx) noexcept {
        if (n && x.t <= s[n - 1].t) return false;
        if (n == kN) {
            for (unsigned i = 1; i < kN; ++i) s[i - 1] = s[i];
            --n;
        }
        s[n++] = x;
        rx_ms = rx;
        return true;
    }
    const Sample* Newest() const noexcept { return n ? &s[n - 1] : nullptr; }
    // The place at sender time t. extrapolated: t was past the newest sample.
    bool At(double t, double (&pos)[3], float* yaw, bool* extrapolated = nullptr) const noexcept {
        if (extrapolated) *extrapolated = false;
        if (!n) return false;
        const Sample& z = s[n - 1];
        if (t >= z.t) {
            double dt = t - z.t;
            if (dt > kMaxExtrapMs) dt = kMaxExtrapMs;
            for (int k = 0; k < 3; ++k) pos[k] = z.pos[k] + static_cast<double>(z.vel[k]) * dt / 1000.0;
            *yaw = z.yaw;
            if (extrapolated) *extrapolated = t > z.t;
            return true;
        }
        if (t <= s[0].t) {
            for (int k = 0; k < 3; ++k) pos[k] = s[0].pos[k];
            *yaw = s[0].yaw;
            return true;
        }
        unsigned i = 0;
        while (i + 1 < n && s[i + 1].t <= t) ++i;
        const Sample& a = s[i];
        const Sample& b = s[i + 1];
        const double dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1], dz = b.pos[2] - a.pos[2];
        if (dx * dx + dy * dy + dz * dz > kSnapM * kSnapM) {  // a snap: a's place until b's time
            for (int k = 0; k < 3; ++k) pos[k] = a.pos[k];
            *yaw = a.yaw;
            return true;
        }
        const double f = (t - a.t) / (b.t - a.t);
        for (int k = 0; k < 3; ++k) pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
        *yaw = YawLerp(a.yaw, b.yaw, f);
        return true;
    }
};

// ---------------------------------------------------------------- the driver's band
enum class Drive : std::uint8_t { none, set, teleport };
inline constexpr double kBandStillM = 0.05, kBandStillDeg = 3.0, kBandSetM = 2.0, kTeleportGapMs = 500.0;
inline Drive Band(double err_m, double yaw_err_deg, double now, double last_teleport_ms, double teleport_gap_ms = kTeleportGapMs) noexcept {
    if (err_m < kBandStillM && yaw_err_deg < kBandStillDeg) return Drive::none;
    if (err_m <= kBandSetM) return Drive::set;
    return now - last_teleport_ms >= teleport_gap_ms ? Drive::teleport : Drive::set;
}

// Issue #30 (docs/enemy-sync.md "Issue #30: her punches on a mirror"): her body never pushes a frozen mirror (her push 0x15E on it
// is dropped, the host decides; a MULE has no physics capsule: runs 20261209-164802 / -165359), so her melee step went into its
// body ("behind or to the side"). The guest's drive puts a mirror's target out of her Sam's body: when her Sam stands within
// kSeparateM of it (horizontal) and within kSeparateDzM vertically, the target moves away from her Sam along the line between them
// (straight ahead of her facing when they coincide) to kSeparateM. Returns how far it moved it (0: untouched).
inline constexpr double kSeparateM = 0.6, kSeparateDzM = 1.2;
inline double Separate(const double (&her)[3], double her_yaw_rad, double (&target)[3], double min_m = kSeparateM, double max_dz = kSeparateDzM) noexcept {
    const double dx = target[0] - her[0], dy = target[1] - her[1], dz = target[2] - her[2];
    if (!(min_m > 0) || std::fabs(dz) > max_dz) return 0;
    const double d = std::sqrt(dx * dx + dy * dy);
    if (d >= min_m) return 0;
    double ux = 0, uy = 0;
    if (d > 1e-3) ux = dx / d, uy = dy / d;
    else ux = std::cos(her_yaw_rad), uy = std::sin(her_yaw_rad);
    target[0] = her[0] + ux * min_m, target[1] = her[1] + uy * min_m;
    return min_m - d;
}
// Review fix (issue #30): the separation is only for a standing, conscious mirror. Never one the host has down (faint, asleep,
// tied, another down kind: its SEN1 defeat bits) or dead, never one a game sequence holds on the host (SEN1 kSeqHeld: a
// tie-up, a carry, a grab), never one whose down outcome her own game merged (ecombat::GuestDefeat), and never without a host
// frame: a lying body must not slide away from her as she walks past it, and a grab must play in contact.
inline bool SeparateApplies(bool have_frame, std::uint8_t host_defeat, bool host_dead, bool host_seq_held, std::uint8_t guest_defeat) noexcept {
    return have_frame && host_defeat == 0 && !host_dead && !host_seq_held && guest_defeat == 0;
}

// ---------------------------------------------------------------- entry (guest)
struct EligibleIn {
    bool fresh = true;             // a fresh frame for it (its class)
    bool realized = true;          // state 2 here, the entity the actor names
    bool dead = false;             // entity +0x88 bit 7
    bool hidden_or_asleep = false; // actor +0x88 & 3
    bool sequence_only = false;    // +0x124 bit 12
    bool held_here = false;        // +0xEA4 bit 14 (a real sequence holds it here)
    bool held_on_host = false;     // SEN1 state bit 7
    bool cutscene = false;
    bool in_vehicle = false;       // its entity's parent chain (+0x70) names a vehicle: seated in a truck (untested: refused)
    // M0 "no statues" (round 20, docs/enemy-sync.md 8.10; enemy_host_guard): the newest SEN1 sample's host bits. A copy the host has
    // unloaded (2 km away after a faint) or hidden is never mirrored: it would stand frozen, unposed, at a stale place.
    bool host_realized = true;     // SEN1 state kRealized
    bool host_hidden = false;      // SEN1 state kHidden (hidden or asleep there)
    double entry_err_m = -1;       // the host's place vs ours at entry (-1 unknown)
    double entry_err_max_m = 0;    // enemy_entry_err_max (0 off)
    // M0's quick path (enemy_host_far): the host's own Sam this far from it (his player sync, seen here at once; the host's frames
    // for it stop while his world loads, so the bits above come only after the silence window)
    double host_dist_m = -1;       // the partner body (the host's Sam) from it here (-1 unknown)
    double host_far_m = 0;         // enemy_host_far (0 off)
    // round 23 B (enemy_mirror_vehicle): the owner's SEN1 entry says its copy sits in a vehicle (EntryFlag kInVehicle)
    bool host_in_vehicle = false;
    // round 23 C (enemy_down_hold): the owner's player is down (death / KnotSpace): no new freeze until it is back (critique R7d: the
    // owner's game may have hidden its copy for the Seam)
    bool owner_down = false;
    // round 28 T1 (vehicle_mule_v3): V3 is live and a truck of hers is within 5 m (trucks::kV3SeatNearM) of the host's copy (the truck the host's MULE
    // drives, followed here): its host copy in a vehicle no longer refuses it (it is frozen and hidden, LeaseVerdict::seated)
    bool v3_seat = false;
};
enum class Refusal : std::uint8_t {
    ok, stale, not_realized, dead, hidden_or_asleep, sequence_only, held_here, held_on_host, cutscene, in_vehicle, host_unrealized, host_hidden, entry_far,
    host_far, host_in_vehicle, owner_down
};
// M0: the host's Sam beyond enemy_host_far from it (the distance known, the switch on)
inline constexpr bool HostFar(double host_dist_m, double host_far_m) noexcept { return host_far_m > 0 && host_dist_m > host_far_m; }
inline Refusal Eligible(const EligibleIn& e) noexcept {
    if (e.cutscene) return Refusal::cutscene;
    if (e.owner_down) return Refusal::owner_down;
    if (!e.fresh) return Refusal::stale;
    if (!e.realized) return Refusal::not_realized;
    if (e.dead) return Refusal::dead;
    if (e.hidden_or_asleep) return Refusal::hidden_or_asleep;
    if (e.sequence_only) return Refusal::sequence_only;
    if (e.held_here) return Refusal::held_here;
    if (e.held_on_host) return Refusal::held_on_host;
    if (e.in_vehicle) return Refusal::in_vehicle;
    if (e.host_in_vehicle && !e.v3_seat) return Refusal::host_in_vehicle;
    if (!e.host_realized) return Refusal::host_unrealized;
    // round 28 T1: a host copy seated in her V3 truck is taken hidden and never placed: a seated MULE may read hidden there, its
    // copy here stays where it was (the entry error and the host's distance do not matter)
    if (e.v3_seat) return Refusal::ok;
    if (e.host_hidden) return Refusal::host_hidden;
    if (e.entry_err_max_m > 0 && e.entry_err_m > e.entry_err_max_m) return Refusal::entry_far;
    if (HostFar(e.host_dist_m, e.host_far_m)) return Refusal::host_far;
    return Refusal::ok;
}
inline const char* RefusalText(Refusal r) noexcept {
    switch (r) {
        case Refusal::ok: return "ok";
        case Refusal::stale: return "no fresh frame";
        case Refusal::not_realized: return "not realized here";
        case Refusal::dead: return "dead";
        case Refusal::hidden_or_asleep: return "hidden or asleep";
        case Refusal::sequence_only: return "sequence-only";
        case Refusal::held_here: return "a real sequence holds it";
        case Refusal::held_on_host: return "a real sequence holds it on the host";
        case Refusal::cutscene: return "cutscene";
        case Refusal::in_vehicle: return "in a vehicle";
        case Refusal::host_unrealized: return "not realized on the host (unloaded there)";
        case Refusal::host_hidden: return "hidden or asleep on the host";
        case Refusal::entry_far: return "the host's place is too far from ours (enemy_entry_err_max)";
        case Refusal::host_far: return "the host's Sam is too far from it (enemy_host_far)";
        case Refusal::host_in_vehicle: return "in a vehicle on the host (its own game runs it until vehicles are synced)";
        case Refusal::owner_down: return "the owner's player is down (death or KnotSpace): no new mirror until it is back";
    }
    return "?";
}

// ---------------------------------------------------------------- the lease (guest)
inline constexpr double kSilenceNearMs = 1500.0, kSilenceFarMs = 3000.0, kRangeSlackM = 20.0;
struct LeaseIn {
    bool frozen_by_us = false;
    bool hold = false;          // a cutscene (CutsceneHold says hold): nothing is posted
    bool off = false;           // the world, the link or the switch: give everything back
    bool bit14_now = true;      // +0xEA4 bit 14 still set (cleared: the game took it)
    bool realized_here = true;
    bool host_guard = false;    // enemy_host_guard: the two host bits below are read (M0)
    bool host_realized = true;  // the newest SEN1 sample: kRealized
    bool host_hidden = false;   // the newest SEN1 sample: kHidden
    double host_dist_m = -1;    // M0 quick path: the host's Sam from it here (-1 unknown)
    double host_far_m = 0;      // enemy_host_far (0 off)
    double frame_age_ms = 0;
    Class cls = Class::near10;  // its class by the last frame's distance
    double dist_m = 0;          // from our Sam
    double radius_m = 250.0;
    // round 23 B (enemy_mirror_vehicle, checked every 1 s): our copy or the owner's copy sits in a vehicle
    bool vehicle_check = false;
    bool in_vehicle_here = false, in_vehicle_host = false;
    // round 25 V1 (enemy_single_hold_vehicle): a MULE of its camp is owned here as a single, so the in-vehicle release waits (the
    // mirror stays frozen at the host's frames, as before round 23) until the single ends
    bool hold_vehicle_single = false;
    // round 28 T1 (vehicle_mule_v3; docs/enemy-sync.md 14.21): V3 is live (both games run it); a truck of hers is within 5 m (trucks::kV3SeatNearM) of the
    // host's copy (the host's MULE truck, followed here: the same truck); how long the host's copy has been in a vehicle with no
    // such truck near (0 while one is; a passenger boarding before the follower attaches waits kV3SeatWaitMs)
    bool v3_live = false;
    bool v3_seat = false;
    double v3_unseated_ms = 0;
    // round 45 (M11 G99): the truck it last sat in here is still followed by her follower and within kV3SeatLagM of its host copy
    // (SeatLagKeeps: her follower lags more than 5 m behind the host's truck; not a release "in a vehicle")
    bool v3_lag_seat = false;
    // round 45 (M11 G99): its host copy got out of the vehicle while this mirror was seated (hidden) here: since then (ms; -1 not),
    // and whether the host copy's newest place stands clear of her truck's box (or no truck of hers is known)
    double v3_exit_ms = -1;
    bool v3_exit_clear = true;
};
inline constexpr double kV3SeatWaitMs = 3000.0;
inline constexpr double kV3SeatLagM = 30.0;     // round 45 (M11 G99): the follower's lag a seated mirror tolerates
inline constexpr double kV3ExitWaitMs = 3000.0; // round 45 (M11 G99): the MULE's exit: hidden here at most this long until clear
enum class LeaseVerdict : std::uint8_t {
    none, keep, hold, release_off, release_unrealized, release_silence, release_range, forget_taken, release_host_unrealized, release_host_hidden,
    release_host_far, release_vehicle, seated, seat_exit
};
// Round 45 (M11 G99): a seated mirror whose host copy is still in a vehicle but more than 5 m (trucks::kV3SeatNearM) from her truck
// stays seated while the truck it sat in is still followed here (her follower attached) within kV3SeatLagM of its host copy
// (round 28's open risk: a follower lag over 5 m for 3 s released it "in a vehicle", alive, beside her truck).
inline constexpr bool SeatLagKeeps(bool followed, double dist_m) noexcept { return followed && dist_m >= 0 && dist_m <= kV3SeatLagM; }
// Round 45 (M11 G99): the exit clock of a mirror seated (hidden) here: starts when its host copy is out of the vehicle, kept while
// it stays out, cleared when the host copy is in a vehicle again or the mirror is no longer seated here. Returns the new `since`
// (0: none).
inline constexpr double SeatExitSince(double since, bool seat_hidden_here, bool in_vehicle_host, double now_ms) noexcept {
    return (!seat_hidden_here || in_vehicle_host) ? 0.0 : (since > 0 ? since : (now_ms > 0 ? now_ms : 1.0));
}
// Round 45 (M11 G99): the host's MULE got out of the V3 truck although its host copy's ride fields (+0xE20) still name the truck:
// they stay set while it climbs out and long after (run 20261206-021328: 10+ s, while it stood 5 m off and shot at her). Out, here:
// it was seated (hidden or shown at its seat) here, her copy of the truck it sat in is known, its host place has stood clear of that
// truck's box (truckv3::SeatClearOf) and no fresh occupant record (STO1) has named it for kV3GotOutMs. Then its host copy counts as
// out of the vehicle (the exit above, then the usual rules) until the host's own test says out, or a fresh record names it again.
inline constexpr double kV3GotOutMs = 1000.0;
inline constexpr bool V3GotOutNow(bool seated_here, bool truck_known, bool clear, bool in_record) noexcept {
    return seated_here && truck_known && clear && !in_record;
}
inline constexpr double V3GotOutSince(double since, bool now_out, double now_ms) noexcept {
    return !now_out ? 0.0 : (since > 0 ? since : (now_ms > 0 ? now_ms : 1.0));
}
inline constexpr bool V3GotOut(double since, double now_ms) noexcept { return since > 0 && now_ms - since >= kV3GotOutMs; }
// ... and it stays out (sticky) until the host's test says out (raw false) or a fresh record names it again.
inline constexpr bool V3GotOutKeep(bool was, bool raw_in_vehicle_host, bool in_record) noexcept { return was && raw_in_vehicle_host && !in_record; }
// Round 28 T1: the host's copy sits in a vehicle that is the same truck here (V3): kept frozen, hidden and asleep here (the
// occupants are seated on her truck in T2), never given back alive to board her copy. Not while the host has it unloaded.
inline constexpr bool SeatedV3(const LeaseIn& l) noexcept {
    return l.v3_live && l.vehicle_check && l.in_vehicle_host && !l.in_vehicle_here && !(l.host_guard && !l.host_realized) &&
           (l.v3_seat || l.v3_lag_seat || (l.v3_unseated_ms >= 0 && l.v3_unseated_ms < kV3SeatWaitMs));
}
// Round 45 (M11 G99): the MULE's exit as a seat verdict. Its host copy got out of the V3 truck while this mirror was seated here:
// kept frozen, hidden and asleep (as seated) until the host copy's newest place stands clear of her truck's box, at most
// kV3ExitWaitMs; then the usual verdict (it is moved out of her truck, shown and placed at the host's frames). Never a MULE shown
// inside her moving truck with its collision back (it shoves the truck), never one left at the boarding spot. Not while the host
// has it unloaded.
inline constexpr bool SeatExitV3(const LeaseIn& l) noexcept {
    return l.v3_live && l.vehicle_check && !l.in_vehicle_host && !l.in_vehicle_here && !(l.host_guard && !l.host_realized) && l.v3_exit_ms >= 0 &&
           l.v3_exit_ms < kV3ExitWaitMs && !l.v3_exit_clear;
}
inline LeaseVerdict Lease(const LeaseIn& l) noexcept {
    if (!l.frozen_by_us) return LeaseVerdict::none;  // never touch what we did not freeze
    if (l.hold) return LeaseVerdict::hold;
    if (!l.bit14_now) return LeaseVerdict::forget_taken;
    if (l.off) return LeaseVerdict::release_off;
    if (!l.realized_here) return LeaseVerdict::release_unrealized;
    if (l.frame_age_ms > (l.cls == Class::near10 ? kSilenceNearMs : kSilenceFarMs)) return LeaseVerdict::release_silence;
    // round 28 T1: its host copy seated in the truck she follows (V3): frozen and hidden here, not released
    if (SeatedV3(l)) return LeaseVerdict::seated;
    // round 45 (M11 G99): its host copy just got out: hidden here until it stands clear of her truck (at most 3 s)
    if (SeatExitV3(l)) return LeaseVerdict::seat_exit;
    // ... but a seated copy the host has unloaded is given back as unloaded there (M0), not as "in a vehicle"
    if (l.v3_live && l.vehicle_check && l.in_vehicle_host && !l.in_vehicle_here && l.host_guard && !l.host_realized)
        return LeaseVerdict::release_host_unrealized;
    // round 23 B: seated in a vehicle (here or on the owner's side): given back to its own game (M0's release, not hidden) until
    // vehicles are synced (design 8, V3)
    if (l.vehicle_check && (l.in_vehicle_here || l.in_vehicle_host) && !l.hold_vehicle_single) return LeaseVerdict::release_vehicle;
    // M0: the host unloaded or hid its copy (the newest frame says so, within the silence window): never a statue
    if (l.host_guard && !l.host_realized) return LeaseVerdict::release_host_unrealized;
    if (l.host_guard && l.host_hidden) return LeaseVerdict::release_host_hidden;
    // M0's quick path: the host's Sam went far (a teleport, a faint's relocation): his copy unloads there, his frames stop
    if (l.host_guard && HostFar(l.host_dist_m, l.host_far_m)) return LeaseVerdict::release_host_far;
    if (l.dist_m > l.radius_m + kRangeSlackM) return LeaseVerdict::release_range;
    return LeaseVerdict::keep;
}
inline bool Releases(LeaseVerdict v) noexcept {
    return v == LeaseVerdict::release_off || v == LeaseVerdict::release_unrealized || v == LeaseVerdict::release_silence || v == LeaseVerdict::release_range ||
           v == LeaseVerdict::release_host_unrealized || v == LeaseVerdict::release_host_hidden || v == LeaseVerdict::release_host_far ||
           v == LeaseVerdict::release_vehicle;
}
// M0: how a mirror is given back. The host hid its copy: with enemy_host_hide on (default off: no run has hidden a mirrored MULE on
// the host yet), hers is hidden here too (never a live MULE beside her that the host's world has put away), and only when the
// release really posted now (`posted`: not held by a cutscene, its weapon flag restored first; review r20 enemy 3). Every other
// release: given back alive (her own game runs it).
inline constexpr bool HideOnRelease(LeaseVerdict v, bool hide_on, bool posted) noexcept {
    return v == LeaseVerdict::release_host_hidden && hide_on && posted;
}
// M0: a copy hidden here because the host's is hidden is shown again once the host's newest frame is fresh (3 s) and says realized
// and not hidden, or once the frames stop (the host no longer sends it: her own game takes it), or on off / reset.
inline constexpr double kHostHiddenStaleMs = 3000.0;
inline constexpr bool KeepHostHidden(bool have_frame, double frame_age_ms, bool host_realized, bool host_hidden) noexcept {
    return have_frame && frame_age_ms <= kHostHiddenStaleMs && host_realized && host_hidden;
}
inline const char* LeaseText(LeaseVerdict v) noexcept {
    switch (v) {
        case LeaseVerdict::release_off: return "off";
        case LeaseVerdict::release_unrealized: return "unrealized";
        case LeaseVerdict::release_silence: return "silence";
        case LeaseVerdict::release_range: return "range";
        case LeaseVerdict::release_host_unrealized: return "host unrealized";
        case LeaseVerdict::release_host_hidden: return "host hidden";
        case LeaseVerdict::release_host_far: return "host far";
        case LeaseVerdict::release_vehicle: return "in a vehicle";
        case LeaseVerdict::seated: return "seated in a V3 truck";
        case LeaseVerdict::seat_exit: return "getting out of a V3 truck";
        case LeaseVerdict::forget_taken: return "taken";
        case LeaseVerdict::hold: return "hold";
        case LeaseVerdict::keep: return "keep";
        case LeaseVerdict::none: return "none";
    }
    return "?";
}

// A cutscene: hold every mirror (nothing posted, nothing driven) while it plays and for 2 s after; then release everything once.
struct CutsceneHold {
    static constexpr double kAfterMs = 2000.0;
    bool in = false, pending = false;
    double end_ms = 0;
    // 0 normal, 1 hold, 2 release everything now (once, 2 s after the end)
    int Step(bool cutscene, double now) noexcept {
        if (cutscene) {
            in = true, pending = false;
            return 1;
        }
        if (in) in = false, pending = true, end_ms = now;
        if (pending) {
            if (now - end_ms >= kAfterMs) {
                pending = false;
                return 2;
            }
            return 1;
        }
        return 0;
    }
};

// ---------------------------------------------------------------- the lock-free entity set (any thread reads)
// An entity matches a key exactly, or one is the other + 0x20 (an entity and its reference differ by 0x20).
inline bool NearKey(std::uint64_t v, std::uint64_t k) noexcept { return v && k && (v == k || v == k + 0x20 || v + 0x20 == k); }
class KeySet {
public:
    static constexpr unsigned kCap = 64;
    // One writer (the game thread).
    void Publish(const std::uint64_t* keys, const std::uint32_t* vals, unsigned n) noexcept {
        if (n > kCap) n = kCap;
        const std::uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (unsigned i = 0; i < kCap; ++i) {
            key_[i].store(i < n ? keys[i] : 0, std::memory_order_relaxed);
            val_[i].store(i < n && vals ? vals[i] : 0, std::memory_order_relaxed);
        }
        n_.store(n, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }
    void Clear() noexcept { Publish(nullptr, nullptr, 0); }
    // `near20`: the +-0x20 match (NearKey). A read torn by a publish is retried; after 4 tries the last scan answers.
    bool Find(std::uint64_t v, std::uint32_t* val = nullptr, bool near20 = true) const noexcept {
        if (!v) return false;
        bool found = false;
        std::uint32_t got = 0;
        for (int tries = 0; tries < 4; ++tries) {
            const std::uint32_t a = seq_.load(std::memory_order_acquire);
            found = false;
            if (!(a & 1)) {
                for (unsigned i = 0; i < kCap && !found; ++i) {
                    const std::uint64_t k = key_[i].load(std::memory_order_relaxed);
                    if (k && (near20 ? NearKey(v, k) : v == k)) found = true, got = val_[i].load(std::memory_order_relaxed);
                }
                std::atomic_thread_fence(std::memory_order_acquire);
                if (seq_.load(std::memory_order_relaxed) == a) break;
            }
        }
        if (found && val) *val = got;
        return found;
    }
    unsigned Size() const noexcept { return n_.load(std::memory_order_relaxed); }

private:
    std::atomic<std::uint32_t> seq_{0};
    std::atomic<std::uint64_t> key_[kCap] = {};
    std::atomic<std::uint32_t> val_[kCap] = {};
    std::atomic<unsigned> n_{0};
};

// ---------------------------------------------------------------- the enemy shots' play gate (guest)
// due: the shot's fire time on the host's clock; render: the mirror's render time on the same clock (SEN1's). No clock: at
// once. Past due: fire (late after 500 ms). Over 2 s ahead (a clock jump): at once.
inline shotw::Gate EnemyShotGate(bool have_clock, double render_ms, double due_ms) noexcept { return shotw::PlayGate(have_clock, render_ms, due_ms); }

// ---------------------------------------------------------------- the damage policy on our Sam
// Replays (the "shots" filter decides; kinds: 1 the partner's, 2 an enemy's, 3 a test, 4 the aimed test): the partner's are
// dropped unless shots_friendly_fire; an enemy's are kept when enemy_shots_hurt (the victim decides; a one-shot nohurt test
// drops it); a test's are dropped unless the test asked to keep it. A hit that is not a replay is dropped when its attacker is a
// frozen mirror and the guard is on. A replay is never decided by the mirror rule (its attacker is the bullet system's dummy).
enum class Dmg : std::uint8_t { keep, drop };
struct DamageIn {
    bool replay = false;
    std::uint8_t kind = 0;
    bool friendly_fire = false;    // shots_friendly_fire
    bool enemy_hurt = true;        // enemy_shots_hurt
    bool test_nofilter = false;    // shots_test flag 1
    bool nohurt_once = false;      // enemy_shot_test nohurt
    bool mirror_attacker = false;  // the attacker is a frozen mirror
    bool guard = true;             // enemy_mirror_guard
};
inline Dmg ReplayPolicy(const DamageIn& d) noexcept {
    if (d.kind == 3) return d.test_nofilter ? Dmg::keep : Dmg::drop;
    if (d.kind == 2) return d.enemy_hurt && !d.nohurt_once ? Dmg::keep : Dmg::drop;
    return d.friendly_fire ? Dmg::keep : Dmg::drop;
}
inline Dmg SamPolicy(const DamageIn& d) noexcept {
    if (d.replay) return ReplayPolicy(d);
    return d.mirror_attacker && d.guard ? Dmg::drop : Dmg::keep;
}

// ---------------------------------------------------------------- the fingerprint gate
struct Print {
    std::uint8_t parts = 0;
    std::uint16_t count = 0;
    std::uint32_t ids = 0, guids = 0;
};
// no_map (round 34 D): only SectionGate returns it; FingerprintGate (the open world) never does.
// no_table (round 45 G87): only IdtabGuestGate returns it.
enum class FpGate : std::uint8_t { on, not_ours, no_peer, stale, not_theirs, unready, differ, no_map, no_table };
inline constexpr double kPeerFreshMs = 20000.0;
inline FpGate FingerprintGate(const Print& ours, const Print& theirs, bool have_peer, double peer_age_ms) noexcept {
    if (!(ours.parts & shotw::kPartMirror)) return FpGate::not_ours;
    if (!have_peer) return FpGate::no_peer;
    if (!(peer_age_ms <= kPeerFreshMs)) return FpGate::stale;
    if (!(theirs.parts & shotw::kPartMirror)) return FpGate::not_theirs;
    if (!ours.count || !ours.ids || !ours.guids || !theirs.count || !theirs.ids || !theirs.guids) return FpGate::unready;
    if (ours.count != theirs.count || ours.ids != theirs.ids || ours.guids != theirs.guids) return FpGate::differ;
    return FpGate::on;
}
inline const char* FpGateText(FpGate g) noexcept {
    switch (g) {
        case FpGate::on: return "on";
        case FpGate::not_ours: return "off here";
        case FpGate::no_peer: return "no beacon from the partner";
        case FpGate::stale: return "the partner's beacon is stale";
        case FpGate::not_theirs: return "off on the partner";
        case FpGate::unready: return "fingerprints not ready";
        case FpGate::differ: return "fingerprints differ";
        case FpGate::no_map: return "the actor id map is not complete";
        case FpGate::no_table: return "the host's per-GUID id table is not here yet";
    }
    return "?";
}

// ---------------------------------------------------------------- more than two players (the host; docs/enemy-sync.md)
// One gate per guest: the host's enemies go out while any guest mirrors this world. Which gate speaks for all: the first that is on,
// else the first guest heard at all, else the first.
inline unsigned PickGate(const FpGate* gates, unsigned n) noexcept {
    for (unsigned i = 0; i < n; ++i)
        if (gates[i] == FpGate::on) return i;
    for (unsigned i = 0; i < n; ++i)
        if (gates[i] != FpGate::no_peer) return i;
    return 0;
}
// Where the guests are: an enemy is near when any of them is near it.
struct GuestPlaces {
    static constexpr unsigned kCap = 7;
    double p[kCap][3] = {};
    unsigned n = 0;
    void Add(const double (&at)[3]) noexcept {
        if (n < kCap) std::memcpy(p[n++], at, sizeof(at));
    }
    double NearestM(const double (&at)[3]) const noexcept {  // -1: no guest has a place
        double best = -1;
        for (unsigned i = 0; i < n; ++i) {
            const double x = p[i][0] - at[0], y = p[i][1] - at[1], z = p[i][2] - at[2], d = std::sqrt(x * x + y * y + z * z);
            if (best < 0 || d < best) best = d;
        }
        return best;
    }
};
// The host's answers go to whoever asked: one message holds one guest's, in order. The next one: the slot of the oldest waiting answer
// that is not `blocked` (her window is full: a bit each; the others' go on), and the indices of up to `cap` of hers. 0: nothing to send.
template <class Answer>
unsigned NextAnswers(const std::vector<Answer>& q, unsigned blocked, unsigned cap, unsigned* slot, unsigned* idx) noexcept {
    unsigned n = 0;
    for (unsigned i = 0; i < q.size() && n < cap; ++i) {
        if (n ? q[i].slot != *slot : (blocked & (1u << q[i].slot)) != 0) continue;
        *slot = q[i].slot;
        idx[n++] = i;
    }
    return n;
}

// ---------------------------------------------------------------- round 34 D: sections (the section print and the id map)
// The scripted sections (WW1 500, WW2 510, VW 520, the Beach fight 600: scene_sync's SectionLabel != "?"). Nightmares
// (1100 / 1200 / 1400) and 700 stay out until probed. The open world keeps FingerprintGate, unchanged.
inline constexpr bool InSection(std::uint32_t area) noexcept { return area == 500 || area == 510 || area == 520 || area == 600; }
// enemy_hits_lethal_section (round 34 E3): in a section its own key decides, in the open world enemy_hits_lethal (as before).
// Feeds both the guest's refusal (LethalRefused) and ApplyGate's lethal_allowed.
inline constexpr bool LethalAllowed(bool lethal_cfg, bool section_cfg, bool in_section) noexcept { return in_section ? section_cfg : lethal_cfg; }
// Round 34 E (probe34: about 1 in 4 of WW1's wave soldiers entered 20..60 m from the host's place: their ids differ between the
// worlds): in a section an entry error above 25 m is logged once per id and counted ("far entries"); the mirror still takes the
// host's place (the probe's err p95 stayed 0.05..0.11 m after it). The open world: no such line (MirrorFirstFull as before).
inline constexpr double kSectionFarEntryM = 25.0;
inline constexpr bool SectionFarEntry(bool in_section, double err_m) noexcept { return in_section && err_m > kSectionFarEntryM; }
// Round 34 E: in a section the mirror of a soldier the host's OUTCOME made dead lies dead with the host's frames for 3 s, then it
// is released (PostRelease: hidden and asleep here, never given back alive). The open world keeps the release at lease end.
inline constexpr double kSectionDeadReleaseMs = 3000.0;
inline constexpr bool SectionDeadReleaseDue(bool in_section, bool dead, double since_ms) noexcept {
    return in_section && dead && since_ms >= kSectionDeadReleaseMs;
}

// A section's print: the actor ids are not compared (the two worlds number a section's actors differently; the id map
// translates them). guids: GuidSetPrint (enemy_census.hpp) of the type-1 actors' GUIDs; classes: ClassSetPrint of their Decima
// type-name hashes. The FNV seed is an empty set.
inline constexpr std::uint32_t kPrintSeed = 0x811C9DC5u;
struct SectionPrint {
    std::uint16_t count = 0;
    std::uint32_t guids = 0, classes = 0;
};
// FNV-1a over the sorted hashes (4 bytes each, little-endian): order-free. Sorts `h` in place. n 0: the seed.
inline std::uint32_t ClassSetPrint(std::uint32_t* h, unsigned n) noexcept {
    std::uint32_t p = kPrintSeed;
    if (!h) return p;
    std::sort(h, h + n);
    for (unsigned i = 0; i < n; ++i)
        for (int k = 0; k < 4; ++k) {
            p ^= static_cast<std::uint8_t>(h[i] >> (8 * k));
            p *= 16777619u;
        }
    return p;
}
// In order: no_peer and stale exactly as FingerprintGate; unready when either GUID set is empty (the seed, run 151244) or not
// computed (0); differ when the count, the GUIDs or the classes differ; no_map when the prints agree but the id map is not
// complete; else on. (The caller checks the beacon parts first, as FingerprintGate's not_ours / not_theirs.)
inline FpGate SectionGate(const SectionPrint& ours, const SectionPrint& theirs, bool have_peer, double peer_age_ms, bool idmap_complete) noexcept {
    if (!have_peer) return FpGate::no_peer;
    if (!(peer_age_ms <= kPeerFreshMs)) return FpGate::stale;
    if (ours.guids == kPrintSeed || theirs.guids == kPrintSeed || !ours.guids || !theirs.guids) return FpGate::unready;
    if (ours.count != theirs.count || ours.guids != theirs.guids || ours.classes != theirs.classes) return FpGate::differ;
    if (!idmap_complete) return FpGate::no_map;
    return FpGate::on;
}

// The id map (the host is the key authority): the host's {id, GUID} pairs (IDMP) against hers (her census by GUID) give
// host id -> her id. Lookup answers 0 for "not mapped" (the frame is dropped). A host id 0 or >= 0x1FFFFF (none) is refused.
inline constexpr std::uint32_t kIdNone = 0x1FFFFF;
inline constexpr bool IdOk(std::uint32_t id) noexcept { return id != 0 && id < kIdNone; }
struct IdMapStats {
    unsigned mapped = 0;   // host pairs with exactly one of hers by GUID
    unsigned missing = 0;  // host pairs with none of hers (a zero GUID: missing)
    unsigned dup = 0;      // host pairs whose GUID or id is twice in the host's list, or whose GUID she has twice
    unsigned refused = 0;  // host pairs with an id 0 or >= 0x1FFFFF
    unsigned host = 0;     // the host's pairs (all of them)
    bool complete = false; // mapped == host and dup == 0
};
class IdMap {
public:
    static constexpr unsigned kMax = 512;
    // P, Q: any pair type with `std::uint32_t id` and `std::uint8_t guid[16]` (ewire::IdmpPair, the census's). At most kMax of
    // each are read (the rest count as host pairs not mapped). Replaces the map.
    template <class P, class Q>
    IdMapStats Build(const P* host, unsigned nh, const Q* her, unsigned nher) noexcept {
        IdMapStats s;
        n_ = 0;
        s.host = nh;
        if (!host) nh = 0;
        if (!her) nher = 0;
        const unsigned h = nh < kMax ? nh : kMax;
        const unsigned g = nher < kMax ? nher : kMax;
        unsigned ng = 0;
        for (unsigned i = 0; i < g; ++i) {
            if (!IdOk(her[i].id) || Zero(her[i].guid)) continue;
            std::memcpy(her_[ng].guid, her[i].guid, 16);
            her_[ng++].id = her[i].id;
        }
        std::sort(her_, her_ + ng, [](const E& a, const E& b) { return std::memcmp(a.guid, b.guid, 16) < 0; });
        unsigned nk = 0;
        for (unsigned i = 0; i < h; ++i) {
            if (!IdOk(host[i].id)) continue;
            std::memcpy(key_[nk].guid, host[i].guid, 16);
            key_[nk++].id = host[i].id;
        }
        std::sort(key_, key_ + nk, [](const E& a, const E& b) { return std::memcmp(a.guid, b.guid, 16) < 0; });
        for (unsigned i = 0; i < h; ++i) {
            const std::uint32_t id = host[i].id;
            if (!IdOk(id)) {
                ++s.refused;
                continue;
            }
            if (Zero(host[i].guid)) {
                ++s.missing;
                continue;
            }
            unsigned same_id = 0;
            for (unsigned j = 0; j < h; ++j) same_id += host[j].id == id;
            if (same_id > 1 || Count(key_, nk, host[i].guid) > 1) {
                ++s.dup;
                continue;
            }
            const unsigned c = Count(her_, ng, host[i].guid);
            if (c == 0) {
                ++s.missing;
                continue;
            }
            if (c > 1) {
                ++s.dup;
                continue;
            }
            map_[n_++] = M{id, Find(her_, ng, host[i].guid)};
            ++s.mapped;
        }
        std::sort(map_, map_ + n_, [](const M& a, const M& b) { return a.host < b.host; });
        s.complete = s.mapped == s.host && s.dup == 0;
        return s;
    }
    // Her id for a host id; 0: not mapped (or a host id 0 / >= 0x1FFFFF).
    std::uint32_t Lookup(std::uint32_t host_id) const noexcept {
        if (!IdOk(host_id)) return 0;
        const M* e = std::lower_bound(map_, map_ + n_, host_id, [](const M& a, std::uint32_t v) { return a.host < v; });
        return e != map_ + n_ && e->host == host_id ? e->her : 0;
    }
    unsigned Size() const noexcept { return n_; }
    void Clear() noexcept { n_ = 0; }

private:
    struct E {
        std::uint8_t guid[16];
        std::uint32_t id;
    };
    struct M {
        std::uint32_t host, her;
    };
    static bool Zero(const std::uint8_t* g) noexcept {
        for (int k = 0; k < 16; ++k)
            if (g[k]) return false;
        return true;
    }
    static unsigned Count(const E* v, unsigned n, const std::uint8_t* g) noexcept {
        const E* lo = std::lower_bound(v, v + n, g, [](const E& a, const std::uint8_t* x) { return std::memcmp(a.guid, x, 16) < 0; });
        unsigned c = 0;
        for (; lo != v + n && std::memcmp(lo->guid, g, 16) == 0; ++lo) ++c;
        return c;
    }
    static std::uint32_t Find(const E* v, unsigned n, const std::uint8_t* g) noexcept {
        const E* lo = std::lower_bound(v, v + n, g, [](const E& a, const std::uint8_t* x) { return std::memcmp(a.guid, x, 16) < 0; });
        return lo != v + n && std::memcmp(lo->guid, g, 16) == 0 ? lo->id : 0;
    }
    E her_[kMax] = {}, key_[kMax] = {};
    M map_[kMax] = {};
    unsigned n_ = 0;
};

// ---------------------------------------------------------------- round 45 (M11 G87): the open world's per-GUID id table (IDTAB)
// The all-or-nothing fingerprint gate keyed every mirror by the actor id alone: a host-only mission enemy at world start turned
// ALL enemy sync off, and an enemy spawned after the gate went on could bind by id to an unrelated enemy in her world. With
// the table (both games take it: scene CAPS kCap2EnemyIdtab) the host, the key authority, sends its {actor id, GUID} pairs (IDMP,
// SCB1 type 13: on every change of its census and every 30 s); the guest holds her own pairs (her census: when a walk sees the
// enemy ids change, and every 30 s). A host
// id is bound on the guest (mirrored, taken, driven by its frames) only when HER actor of the SAME id carries the SAME GUID: never
// by the id alone. A GUID she has under another id (moved) or not at all (host only) is logged and never bound; an id whose
// actor is another GUID in her world (collide) is the case the id-keyed mirrors bound wrongly before.
enum class IdBind : std::uint8_t { bind, no_table, unlisted, host_only, moved, dup };
inline const char* IdBindText(IdBind b) noexcept {
    switch (b) {
        case IdBind::bind: return "bound (the same id and GUID in both worlds)";
        case IdBind::no_table: return "no id table yet";
        case IdBind::unlisted: return "not in the host's table (no GUID there)";
        case IdBind::host_only: return "host only (its GUID is not in her world)";
        case IdBind::moved: return "moved (its GUID is another id in her world)";
        case IdBind::dup: return "a GUID or id twice";
    }
    return "?";
}
struct IdtabStats {
    unsigned host = 0, her = 0;  // the pairs each side listed (bad ids and zero GUIDs dropped)
    unsigned bound = 0, host_only = 0, moved = 0, dup = 0;  // the host's pairs by verdict
    unsigned collide = 0;   // host pairs whose id is another GUID in her world (never bound)
    unsigned her_only = 0;  // her pairs whose GUID the host does not list
};
class Idtab {
public:
    // P: any pair type with `std::uint32_t id` and `std::uint8_t guid[16]` (ewire::IdmpPair, enemy::IdGuid). Replaces that side;
    // an id 0 / >= 0x1FFFFF or a zero GUID is dropped. An empty list still counts as "listed" (HaveHost / HaveHer).
    template <class P>
    void SetHost(const P* p, unsigned n) {
        Fill(host_id_, host_guid_, p, n);
        have_host_ = true;
        Count();
    }
    template <class P>
    void SetHer(const P* p, unsigned n) {
        Fill(her_id_, her_guid_, p, n);
        have_her_ = true;
        Count();
    }
    void Clear() noexcept {
        host_id_.clear(), host_guid_.clear(), her_id_.clear(), her_guid_.clear();
        have_host_ = have_her_ = false;
        stats_ = IdtabStats{};
    }
    void ClearHer() noexcept {
        her_id_.clear(), her_guid_.clear();
        have_her_ = false;
        Count();
    }
    bool HaveHost() const noexcept { return have_host_; }
    bool HaveHer() const noexcept { return have_her_; }
    const IdtabStats& Stats() const noexcept { return stats_; }
    // The verdict for a host id (her_id: her id for a moved GUID, else the host id or 0).
    IdBind Verdict(std::uint32_t host_id, std::uint32_t* her_id = nullptr) const noexcept {
        if (her_id) *her_id = 0;
        if (!have_host_ || !have_her_) return IdBind::no_table;
        if (!IdOk(host_id)) return IdBind::unlisted;
        const unsigned nh = CountId(host_id_, host_id);
        if (nh == 0) return IdBind::unlisted;
        const E& h = *FindId(host_id_, host_id);
        if (nh > 1 || CountGuid(host_guid_, h.guid) > 1 || CountGuid(her_guid_, h.guid) > 1 || CountId(her_id_, host_id) > 1) return IdBind::dup;
        const E* same = FindId(her_id_, host_id);
        if (same && std::memcmp(same->guid, h.guid, 16) == 0) {
            if (her_id) *her_id = host_id;
            return IdBind::bind;
        }
        const E* g = FindGuid(her_guid_, h.guid);
        if (g) {
            if (her_id) *her_id = g->id;
            return IdBind::moved;
        }
        return IdBind::host_only;
    }
    // True when her actor of this id carries another GUID than the host's for it (the wrong binding the table prevents).
    bool Collides(std::uint32_t host_id) const noexcept {
        const E* h = FindId(host_id_, host_id);
        const E* s = FindId(her_id_, host_id);
        return h && s && std::memcmp(h->guid, s->guid, 16) != 0;
    }
    // The host ids with verdict `which`, in id order, up to cap (the logs). The count of all of them.
    unsigned List(IdBind which, std::uint32_t* ids, unsigned cap) const noexcept {
        unsigned n = 0;
        for (const E& e : host_id_)
            if (Verdict(e.id) == which) {
                if (ids && n < cap) ids[n] = e.id;
                ++n;
            }
        return n;
    }
    // The host's GUID for a host id (false: not listed).
    bool HostGuid(std::uint32_t host_id, std::uint8_t (&g)[16]) const noexcept {
        const E* h = FindId(host_id_, host_id);
        if (!h) return false;
        std::memcpy(g, h->guid, 16);
        return true;
    }

private:
    struct E {
        std::uint32_t id;
        std::uint8_t guid[16];
    };
    template <class P>
    static void Fill(std::vector<E>& by_id, std::vector<E>& by_guid, const P* p, unsigned n) {
        by_id.clear();
        if (!p) n = 0;
        by_id.reserve(n);
        for (unsigned i = 0; i < n; ++i) {
            if (!IdOk(p[i].id) || Zero(p[i].guid)) continue;
            E e{};
            e.id = p[i].id;
            std::memcpy(e.guid, p[i].guid, 16);
            by_id.push_back(e);
        }
        std::sort(by_id.begin(), by_id.end(), [](const E& a, const E& b) { return a.id < b.id; });
        by_guid = by_id;
        std::sort(by_guid.begin(), by_guid.end(), [](const E& a, const E& b) { return std::memcmp(a.guid, b.guid, 16) < 0; });
    }
    static bool Zero(const std::uint8_t* g) noexcept {
        for (int k = 0; k < 16; ++k)
            if (g[k]) return false;
        return true;
    }
    static const E* FindId(const std::vector<E>& v, std::uint32_t id) noexcept {
        const auto it = std::lower_bound(v.begin(), v.end(), id, [](const E& a, std::uint32_t x) { return a.id < x; });
        return it != v.end() && it->id == id ? &*it : nullptr;
    }
    static unsigned CountId(const std::vector<E>& v, std::uint32_t id) noexcept {
        auto it = std::lower_bound(v.begin(), v.end(), id, [](const E& a, std::uint32_t x) { return a.id < x; });
        unsigned c = 0;
        for (; it != v.end() && it->id == id; ++it) ++c;
        return c;
    }
    static const E* FindGuid(const std::vector<E>& v, const std::uint8_t* g) noexcept {
        const auto it = std::lower_bound(v.begin(), v.end(), g, [](const E& a, const std::uint8_t* x) { return std::memcmp(a.guid, x, 16) < 0; });
        return it != v.end() && std::memcmp(it->guid, g, 16) == 0 ? &*it : nullptr;
    }
    static unsigned CountGuid(const std::vector<E>& v, const std::uint8_t* g) noexcept {
        auto it = std::lower_bound(v.begin(), v.end(), g, [](const E& a, const std::uint8_t* x) { return std::memcmp(a.guid, x, 16) < 0; });
        unsigned c = 0;
        for (; it != v.end() && std::memcmp(it->guid, g, 16) == 0; ++it) ++c;
        return c;
    }
    void Count() noexcept {
        stats_ = IdtabStats{};
        stats_.host = static_cast<unsigned>(host_id_.size());
        stats_.her = static_cast<unsigned>(her_id_.size());
        if (!have_host_ || !have_her_) return;
        for (const E& e : host_id_) {
            switch (Verdict(e.id)) {
                case IdBind::bind: ++stats_.bound; break;
                case IdBind::host_only: ++stats_.host_only; break;
                case IdBind::moved: ++stats_.moved; break;
                case IdBind::dup: ++stats_.dup; break;
                default: break;
            }
            if (Collides(e.id)) ++stats_.collide;
        }
        for (const E& e : her_id_)
            if (!FindGuid(host_guid_, e.guid)) ++stats_.her_only;
    }
    std::vector<E> host_id_, host_guid_, her_id_, her_guid_;
    bool have_host_ = false, have_her_ = false;
    IdtabStats stats_;
};
// Round 45 review (G87 fix): the adoption needs evidence that her world is his. At least kIdtabAdoptMinBound host pairs bound (the
// same id and GUID in both worlds) and the bound pairs at least kIdtabAdoptPct % of the host's pairs AND of hers (a world reloaded on
// one side alone binds few: her old world's pairs against his new table). Once adopted it is kept down to kIdtabKeepPct % (a few
// host-only spawns mid-session never make it flap). No pairs on either side: nothing to bind, never adopted.
inline constexpr unsigned kIdtabAdoptMinBound = 1, kIdtabAdoptPct = 50, kIdtabKeepPct = 25;
inline constexpr bool IdtabBoundEnough(const IdtabStats& s, bool adopted) noexcept {
    const unsigned long long pct = adopted ? kIdtabKeepPct : kIdtabAdoptPct;
    return s.bound >= kIdtabAdoptMinBound && 100ull * s.bound >= pct * s.host && 100ull * s.bound >= pct * s.her;
}
// Round 45 review (G87 fix): the host's world changed and hers has not since. pinned: the host print she adopted in her current
// world (0 none; the caller clears it when her own world changes), pinned_world: his beacon's world load counter then (0 an older
// host). With both counters known his counter alone decides (a reload of the same save moves it; a private-room visit or a
// recomputed print in the same world does not). Otherwise (an older host, or his counter not known now) a table or beacon print of
// his other than the pinned one (0: not known, never counts; his print stays for the world while she takes the table). Moved means
// his world changed without hers: the adoption is refused (latched) until her own world changes (her follow load).
inline constexpr bool IdtabHostMoved(std::uint32_t pinned, std::uint32_t pinned_world, std::uint32_t table_guids, std::uint32_t beacon_guids,
                                     std::uint32_t beacon_world) noexcept {
    return pinned != 0 && (pinned_world != 0 && beacon_world != 0 ? beacon_world != pinned_world :
                           (table_guids != 0 && table_guids != pinned) || (beacon_guids != 0 && beacon_guids != pinned));
}
// Round 45 review 2 (G87 fix): his beacon's world counter and hers are the same counter (coop::WorldReady: the host's world
// counter; hers is the one she loaded, kept across a story follow). Both known and different: she is not in his world (his reload
// or another save while her follow is late), so the adoption is refused, even with no pin yet (the reload came before her first
// adoption, or during a too-few-bound spell). 0 on either side: not known (an older host sends 0): the pin and print rules decide.
inline constexpr bool IdtabWorldsDiffer(std::uint32_t beacon_world, std::uint32_t her_world) noexcept {
    return beacon_world != 0 && her_world != 0 && beacon_world != her_world;
}
// The guest adopts the host's print (her beacon and her SCB1 headers say the host's, so both fingerprint gates agree) while the
// host takes the table (peer_cap), her copy of its table is complete, the table's print is the host's beacon's newest, enough of
// the pairs are bound (IdtabBoundEnough) and the host's world has not moved on without hers (host_moved, IdtabHostMoved latched).
// The adopted print is the ENEMY key only (enemy sync's beacon / SCB1 headers, enemy_combat / enemy_phit HIT, PLACE, PHIT); every
// other module's "same world" key stays her own print (esync::GateView::guids).
inline constexpr bool IdtabAdopt(bool peer_cap, bool complete, std::uint32_t table_guids, std::uint32_t beacon_guids, const IdtabStats& s, bool adopted,
                                 bool host_moved) noexcept {
    return peer_cap && complete && table_guids != 0 && table_guids == beacon_guids && !host_moved && IdtabBoundEnough(s, adopted);
}
// The guest's gate with the table: while the host takes it and her table is not adopted, on / differ become no_table (the old
// equal-print path would key by the id alone); an older host (no cap): the fingerprint gate as before.
inline constexpr FpGate IdtabGuestGate(FpGate g, bool peer_cap, bool adopted) noexcept {
    return !peer_cap || adopted ? g : g == FpGate::on || g == FpGate::differ ? FpGate::no_table : g;
}
// The host's IDMP: sent when its pairs changed, on a new link session, and again every 30 s (a guest whose world reloaded alone).
// Our census: 300 ms after a walk (500 ms) sees the enemy ids change, else every 30 s (one census costs a few ms on the game thread).
inline constexpr double kIdtabResendMs = 30000.0, kIdtabRecomputeMs = 30000.0;
inline constexpr bool IdtabSendDue(bool changed, bool new_link, double now_ms, double last_ms) noexcept {
    return changed || new_link || now_ms - last_ms >= kIdtabResendMs;
}

// ==================================================================================================================== P2
// ---------------------------------------------------------------- attacks
// (0x18D is the narrow table's placeholder row, never a real attack: review rv-correctness N5)
inline constexpr std::uint16_t kAttackAim = 0x180, kAttackMax = 0x18C;
inline constexpr bool AttackOk(std::uint16_t a) noexcept { return a >= 1 && a <= kAttackMax && a != kAttackAim; }

// ---------------------------------------------------------------- a hit at Entity OnHit (any thread)
// mirror: the receiver's entity (or a parent within 4 levels) is a frozen mirror here; ours: her own (our Sam, his weapon or a
// part of him, our player id in the context, the vehicle she drives); hits_on: both beacons carry the hits part and mirroring is
// on. A mirror's hit is always dropped (the host decides: no damage, stats or telemetry in her world); hers is also captured.
enum class HitV : std::uint8_t { pass, drop, capture };
inline constexpr HitV HitVerdict(bool mirror, bool ours, bool hits_on) noexcept {
    return !mirror ? HitV::pass : ours && hits_on ? HitV::capture : HitV::drop;
}
// The lethal policy (with enemy_hits_lethal=0: the opt-out since 2026-12-06, when 1 became the default): a round whose attack resource does damage
// (+0x24 > 0) is refused at the guest (her own setting) and again at the host (the host's setting decides: ApplyGate `lethal`).
inline constexpr bool LethalRefused(bool lethal, bool lethal_allowed) noexcept { return lethal && !lethal_allowed; }

// ---------------------------------------------------------------- a HIT's values (both sides; review rv-safety 3)
// The ranges the P2-0 probe and the gate saw, with room: the DamageInfo amount 0 (every round), the multiplier 0.11..1 and a20
// 0.4..1 (rifle rounds and her Sam's 0x15E), the context's power (P+0x64 as f32) 12.5..13 (her rifle) and 1 (the test HITs),
// parts 1..10 (0xFFFFFFFF none). Anything outside is refused (`values`): a wrong layout or a bad peer never reaches the game's
// damage path with an instant faint or kill (a huge multiplier) or a part index the MULE does not have.
inline constexpr float kHitAmountMax = 500.0f, kHitMultMax = 4.0f, kHitA20Max = 2.0f, kHitPowerMax = 100.0f;
inline constexpr std::uint32_t kHitPartMax = 32;  // parts below 32 (a MULE's seen 1..10), or 0xFFFFFFFF
inline bool HitValuesOk(float amount, float mult, float a20, std::uint32_t power_bits, std::uint32_t part) noexcept {
    float power = 0;
    static_assert(sizeof(power) == sizeof(power_bits), "f32");
    std::memcpy(&power, &power_bits, sizeof(power));
    if (!(amount >= 0.0f && amount <= kHitAmountMax)) return false;
    if (!(mult >= 0.0f && mult <= kHitMultMax)) return false;
    if (!(a20 >= 0.0f && a20 <= kHitA20Max)) return false;
    if (!(power >= 0.0f && power <= kHitPowerMax)) return false;
    return part == 0xFFFFFFFFu || part < kHitPartMax;
}

// ---------------------------------------------------------------- the guest's dedupe (game thread)
// One hit can reach the capture twice (the job path and the MULE handler, a part and its owner): the same key, serial and
// attack within 300 ms is dropped. A serial of 0 never dedupes (nothing names it).
class HitDedupe {
public:
    static constexpr unsigned kN = 64;
    static constexpr double kWindowMs = 300.0;
    void Reset() noexcept { n_ = 0, head_ = 0; }
    // True: seen within the window (drop it). False: new (remembered).
    bool Seen(std::uint32_t key, std::uint32_t serial, std::uint16_t attack, double now) noexcept {
        if (!serial) return false;
        for (unsigned i = 0; i < n_; ++i) {
            const E& e = e_[i];
            if (e.key == key && e.serial == serial && e.attack == attack && now - e.t <= kWindowMs && now >= e.t) return true;
        }
        e_[head_] = E{key, serial, attack, now};
        head_ = (head_ + 1) % kN;
        if (n_ < kN) ++n_;
        return false;
    }

private:
    struct E {
        std::uint32_t key, serial;
        std::uint16_t attack;
        double t;
    };
    E e_[kN] = {};
    unsigned n_ = 0, head_ = 0;
};

// ---------------------------------------------------------------- an enemy's yaw frame (the yaw: atan2 of the forward row)
// local = Rz(-yaw)(p - root); world = root + Rz(yaw) local. A direction the same without the root.
inline void DirToLocal(double yaw, const double (&d)[3], double (&out)[3]) noexcept {
    const double c = std::cos(yaw), s = std::sin(yaw);
    const double x = d[0], y = d[1];
    out[0] = c * x + s * y, out[1] = -s * x + c * y, out[2] = d[2];
}
inline void DirToWorld(double yaw, const double (&d)[3], double (&out)[3]) noexcept {
    const double c = std::cos(yaw), s = std::sin(yaw);
    const double x = d[0], y = d[1];
    out[0] = c * x - s * y, out[1] = s * x + c * y, out[2] = d[2];
}
inline void ToLocal(const double (&root)[3], double yaw, const double (&p)[3], double (&out)[3]) noexcept {
    const double d[3] = {p[0] - root[0], p[1] - root[1], p[2] - root[2]};
    DirToLocal(yaw, d, out);
}
inline void ToWorld(const double (&root)[3], double yaw, const double (&local)[3], double (&out)[3]) noexcept {
    DirToWorld(yaw, local, out);
    for (int k = 0; k < 3; ++k) out[k] += root[k];
}
inline constexpr double kHitLocalMaxM = 8.0;   // the guest: a point further from the mirror's root is refused (`far`)
inline constexpr double kApplyMaxM = 3.0;      // the host: the point turned into its world within 3 m of its copy's root

// ---------------------------------------------------------------- the host's serial
// The MULE's own dedupe ring ignores a serial seen within 4 s: the same guest serial (one bullet hitting twice) maps to the same
// host serial; a guest serial of 0 maps by the HIT's sequence. Never 0, never a game serial's range (they count up from 1).
// Every game counts from 1, so two guests can send the same serial: a further one's (`slot` 1 to 7) has her number in it.
inline constexpr std::uint32_t HostSerial(std::uint32_t guest_serial, std::uint32_t hit_seq, unsigned slot = 0) noexcept {
    const std::uint32_t n = guest_serial ? guest_serial : hit_seq, form = guest_serial ? 0x5C000000u : 0x5D000000u;
    return form | (slot ? (slot & 7u) << 21 | (n & 0x1FFFFFu) : n & 0xFFFFFFu);
}

// ---------------------------------------------------------------- the host's rate (game thread)
class RateLimit {
public:
    static constexpr unsigned kN = 256;
    static constexpr double kWindowMs = 1000.0;
    void Reset() noexcept { n_ = 0; }
    // True (and counted): within per_key a second for this key and total a second in all.
    bool Allow(std::uint32_t key, double now, unsigned per_key, unsigned total) noexcept {
        unsigned k = 0;
        for (unsigned i = 0; i < n_; ++i)
            if (now - e_[i].t < kWindowMs && now >= e_[i].t) e_[k++] = e_[i];
        n_ = k;
        unsigned mine = 0;
        for (unsigned i = 0; i < n_; ++i) mine += e_[i].key == key ? 1u : 0u;
        if (mine >= per_key || n_ >= total || n_ >= kN) return false;
        e_[n_++] = E{key, now};
        return true;
    }

private:
    struct E {
        std::uint32_t key;
        double t;
    };
    E e_[kN] = {};
    unsigned n_ = 0;
};

// ---------------------------------------------------------------- the host's gate
// The HITRES results (the wire's numbers).
// lethal: a damaging round while the host's enemy_hits_lethal=0; values: a value outside HitValuesOk's ranges.
enum class HitResult : std::uint8_t {
    applied = 0, off = 1, dead = 2, unrealized = 3, world = 4, rate = 5, too_far = 6, fault = 7, receiver = 8, attack = 9, hidden = 10, lethal = 11, values = 12,
    down = 13  // round 23: a restrain (HIT kind 5) refused: the owner's copy is down already (only ever sent to a partner with kPartRestrain)
};
inline constexpr unsigned kHitResults = 14;
inline const char* HitResultText(std::uint8_t r) noexcept {
    static const char* const k[kHitResults] = {"applied", "off", "dead", "unrealized", "world", "rate", "far", "fault", "receiver", "attack", "hidden", "lethal", "values",
                                               "down already"};
    return r < kHitResults ? k[r] : "?";
}
struct ApplyIn {
    bool host = true, mirroring = true, hits_on = true;
    bool fp_equal = true;          // the HIT's guids fingerprint is ours
    bool attack_ok = true;         // AttackOk
    bool kind_ok = true;           // not a test HIT (kind 4) outside a hidden run
    bool values_ok = true;         // HitValuesOk
    bool lethal = false;           // the host's own registry entry for the attack does damage (+0x24 > 0) or the HIT says lethal
    bool lethal_allowed = true;    // the host's enemy_hits_lethal
    bool found = true;             // the key names an in-use MULE actor here (the same actor id)
    bool realized = true;          // state 2 with an entity
    std::uint32_t state = 1;       // +0xEA0: 3 / 5 dead
    bool hidden_or_asleep = false; // a88 & 3
    bool held = false;             // +0xEA4 bit 14 (a sequence holds it)
    bool rate_ok = true;           // RateLimit
    double point_m = 0;            // the point in the host's world from its copy's root
};
inline HitResult ApplyGate(const ApplyIn& a) noexcept {
    if (!a.host || !a.mirroring || !a.hits_on) return HitResult::off;
    if (!a.fp_equal) return HitResult::world;
    if (!a.attack_ok || !a.kind_ok) return HitResult::attack;
    if (!a.values_ok) return HitResult::values;
    if (LethalRefused(a.lethal, a.lethal_allowed)) return HitResult::lethal;
    if (!a.found || !a.realized) return HitResult::unrealized;
    if (a.state == 3 || a.state == 5) return HitResult::dead;
    if (a.hidden_or_asleep || a.held) return HitResult::hidden;
    if (!a.rate_ok) return HitResult::rate;
    if (!(a.point_m <= kApplyMaxM)) return HitResult::too_far;
    return HitResult::applied;
}

// ---------------------------------------------------------------- outcomes
// The wire's defeat (OUTCOME, SEN1 state bits 2-4): 0 none, 1 faint, 2 sleep, 3 restrained, 4 dead, 5 another down kind.
enum class Defeat : std::uint8_t { none = 0, faint = 1, sleep = 2, restrained = 3, dead = 4, other = 5 };
inline constexpr unsigned kDefeats = 6;
inline const char* DefeatText(std::uint8_t d) noexcept {
    static const char* const k[kDefeats] = {"none", "faint", "sleep", "restrained", "dead", "down"};
    return d < kDefeats ? k[d] : "?";
}
inline constexpr std::uint32_t kDownFaint = 0x80000, kDownSleep = 0x100000, kDownRestrained = 0x200000, kDownOther = 0x1000000;
// state 3 / 5 dead; state 4 down: by bit 19 / 20 / 21, else another down kind; anything else none. Down is not terminal (a
// fainted MULE gets up: the host reads it back to none).
inline constexpr Defeat OutcomeOf(std::uint32_t state, std::uint32_t ea4) noexcept {
    return state == 3 || state == 5 ? Defeat::dead
           : state == 4             ? ((ea4 & kDownFaint) ? Defeat::faint : (ea4 & kDownSleep) ? Defeat::sleep : (ea4 & kDownRestrained) ? Defeat::restrained : Defeat::other)
                                    : Defeat::none;
}
inline constexpr std::uint8_t DownBits(std::uint32_t ea4) noexcept { return static_cast<std::uint8_t>((ea4 >> 19) & 0x3Fu); }
// The OUTCOME causes: 0 the host's world, 1 a guest HIT (applied to it in the last 3 s), 2 a resync, 3 a revive (dead -> alive:
// the game brought it back, the only way out of dead).
enum class Cause : std::uint8_t { world = 0, guest = 1, resync = 2, revive = 3 };
inline const char* CauseText(std::uint8_t c) noexcept {
    static const char* const k[4] = {"host", "guest", "resync", "revive"};
    return c < 4 ? k[c] : "?";
}
inline constexpr bool VerNewer(std::uint16_t a, std::uint16_t b) noexcept { return static_cast<std::int16_t>(static_cast<std::uint16_t>(a - b)) > 0; }
struct OutcomeRec {
    bool have = false;
    std::uint8_t defeat = 0;
    std::uint16_t ver = 0;
};
// The guest's merge: a newer version wins; dead stays dead unless the host says it was revived. True: the record changed.
inline bool MergeOutcome(OutcomeRec& cur, std::uint8_t defeat, std::uint16_t ver, std::uint8_t cause) noexcept {
    if (defeat >= kDefeats) return false;
    if (cur.have && !VerNewer(ver, cur.ver)) return false;
    if (cur.have && cur.defeat == static_cast<std::uint8_t>(Defeat::dead) && defeat != cur.defeat && cause != static_cast<std::uint8_t>(Cause::revive)) return false;
    const bool changed = !cur.have || cur.defeat != defeat;
    cur.have = true, cur.defeat = defeat, cur.ver = ver;
    return changed;
}

// ---------------------------------------------------------------- the dead release (guest)
// A mirror whose host copy is dead is never given back alive (it would stand up in her world): after Occupied{0} / Required{0}
// it is hidden and put to sleep (Eligible then refuses it: hidden or asleep). Down or alive: given back as before.
enum class ReleaseAs : std::uint8_t { alive, hide_sleep };
inline constexpr ReleaseAs DeadRelease(std::uint8_t defeat) noexcept {
    return defeat == static_cast<std::uint8_t>(Defeat::dead) ? ReleaseAs::hide_sleep : ReleaseAs::alive;
}

// ==================================================================================================================== P5
// Round 45 (M11 G90 + G89; docs/enemy-sync.md "Round 45: corpses and lethal rounds"): the host decides every death. The host's
// corpses go to the guest as CORPSE (SCB1 type 14: the state, where it lies); her mirror of one stays a corpse lying where his lies
// (the lying pose from his SEP1 frames, kept), hidden while he carries it or once his is hidden, unloaded or gone (incinerated,
// voided, removed), and frozen again lying when she comes back to it. Her world never has a corpse of its own while lethal rounds
// are refused (her lethal rounds on the enemies she owns are dropped too), so no necrosis and no crater there; his corpse's
// necrosis voidout reaches her as the voidout blast only (bt_void's VB; craters are dropped).
enum class CorpseState : std::uint8_t { none = 0, lying = 1, carried = 2, hidden = 3, unloaded = 4, gone = 5 };
inline constexpr unsigned kCorpseStates = 6;
inline const char* CorpseStateText(std::uint8_t s) noexcept {
    static const char* const k[kCorpseStates] = {"alive again", "lying", "carried by the host's Sam", "hidden there", "unloaded there",
                                                 "gone (incinerated, voided or removed)"};
    return s < kCorpseStates ? k[s] : "?";
}
// The host: its copy's corpse state from its own read (`listed`: still that in-use enemy in its walk; `hidden`: actor +0x88 bit 0,
// never bit 1 alone: a corpse may be put to sleep and still lie there; `carried`: its entity's parent chain reaches the host's Sam).
struct CorpseHostIn {
    bool dead = false;
    bool listed = true;
    bool realized = true;
    bool hidden = false;
    bool carried = false;
};
inline constexpr CorpseState HostCorpseState(const CorpseHostIn& c) noexcept {
    return !c.listed     ? CorpseState::gone
           : !c.dead     ? CorpseState::none
           : c.carried   ? CorpseState::carried
           : !c.realized ? CorpseState::unloaded
           : c.hidden    ? CorpseState::hidden
                         : CorpseState::lying;
}
// The host sends a corpse within this distance of her (her mirrors reach enemy_mirror_radius + 20 m), a change at once and the
// whole set every kCorpseResendMs; a gone or alive-again record is sent and kept kCorpseForgetMs, then forgotten.
inline constexpr double kCorpseSendM = 500.0, kCorpseResendMs = 5000.0, kCorpseForgetMs = 10000.0;
// The guest keeps a record this long after its newest CORPSE (three resends).
inline constexpr double kCorpseFreshMs = 15000.0;
inline constexpr bool CorpseFresh(double age_ms) noexcept { return age_ms >= 0 && age_ms <= kCorpseFreshMs; }
// The guest's merge: a new epoch replaces the record, else a newer version wins. True: take it.
inline constexpr bool CorpseNewer(bool have, std::uint8_t cur_epoch, std::uint16_t cur_ver, std::uint8_t epoch, std::uint16_t ver) noexcept {
    return !have || epoch != cur_epoch || VerNewer(ver, cur_ver);
}
// The guest, each tick, for a frozen mirror whose host copy is dead (the OUTCOME table): what the corpse rules do with the usual
// lease verdict.
//   usual    the usual rules (not a corpse, the switch off, or a verdict the corpse never changes: none, a cutscene hold, taken by
//            a game sequence, off, unrealized here, a vehicle, seated, range: a far corpse is given back hidden and asleep here,
//            DeadRelease, and frozen again lying when she comes back)
//   keep     frozen and shown, posed with the lying frame (the host's live SEP1 or the newest one kept), placed where his lies
//   hide     frozen, hidden here (carried by the host's Sam; no lying frame yet: never a standing corpse)
//   release  given back hidden and asleep here (DeadRelease): his corpse is hidden, unloaded or gone there
enum class CorpseAct : std::uint8_t { usual, keep, hide, release };
inline const char* CorpseActText(CorpseAct a) noexcept {
    static const char* const k[4] = {"usual", "kept lying", "hidden here (kept frozen)", "released hidden"};
    return k[static_cast<unsigned>(a) < 4 ? static_cast<unsigned>(a) : 0];
}
struct CorpseIn {
    bool on = false;          // enemy_corpses and the partner sends CORPSE (scene CAPS kCap2EnemyCorpse)
    bool dead = false;        // her OUTCOME table: the host's copy is dead
    bool have_rec = false;    // a fresh CORPSE record for it
    CorpseState state = CorpseState::none;
    LeaseVerdict lease = LeaseVerdict::keep;
    bool have_pose = false;   // a lying frame to apply (the host's live SEP1 or the kept one) and a pose slot for it
};
inline CorpseAct CorpseLease(const CorpseIn& c) noexcept {
    if (!c.on || !c.dead) return CorpseAct::usual;
    switch (c.lease) {
        case LeaseVerdict::none:
        case LeaseVerdict::hold:
        case LeaseVerdict::forget_taken:
        case LeaseVerdict::release_off:
        case LeaseVerdict::release_unrealized:
        case LeaseVerdict::release_vehicle:
        case LeaseVerdict::seated:
        case LeaseVerdict::seat_exit:
        case LeaseVerdict::release_range: return CorpseAct::usual;
        default: break;
    }
    if (c.have_rec) {
        if (c.state == CorpseState::carried) return CorpseAct::hide;
        if (c.state != CorpseState::lying) return CorpseAct::release;  // hidden, unloaded, gone (none: the OUTCOME's revive comes)
        // lying there: kept whatever SEN1's bits say (asleep is the "hidden" bit there), its frames' silence or the host's distance
        return c.have_pose ? CorpseAct::keep : CorpseAct::hide;
    }
    // no record (an older host, or none yet): the usual releases; kept only while the usual rules keep it
    if (c.lease != LeaseVerdict::keep) return CorpseAct::usual;
    return c.have_pose ? CorpseAct::keep : CorpseAct::hide;
}
// The guest's entry of a corpse (TryEnter): her copy of an enemy the host's world keeps lying dead is mirrored again, even when the
// host's SEN1 says asleep (kHidden) and even when this game hid and put it to sleep at an earlier release (HideDead: every one of
// its +0x88 bits is one this game set). Her own dead copy (she killed it) is never one.
struct CorpseEntryIn {
    bool on = false, dead = false, have_rec = false;
    CorpseState state = CorpseState::none;
    std::uint32_t a88 = 0;       // her copy's +0x88 & 3 now
    std::uint32_t ours = 0;      // the +0x88 bits HideDead set on it (0: never hidden by this game)
    bool her_dead = false;       // her own corpse that is not the host's (HerCorpseRefused: false once his copy is dead too)
};
inline constexpr bool CorpseEntry(const CorpseEntryIn& e) noexcept {
    return e.on && e.dead && e.have_rec && e.state == CorpseState::lying && !e.her_dead && ((e.a88 & 3u) & ~(e.ours & 3u)) == 0;
}

// Round 47 (M13 D1): her copy dead here (entity +0x88 bit 7, or the MULE state 3 / 5: a MULE corpse need not carry the entity bit;
// run 20261206-100745 mirrored her own corpse with the bit clear) is never a mirror of a live host copy (a corpse that walks:
// rv-safety 6, the opt-out enemy_hits_lethal=0 carries her kill as a faint). Once the host's copy is dead too (her owned kill
// carried as dead, k 3: his OUTCOME or SEN1 says dead) her corpse is HIS corpse here: mirrored, kept lying where his lies, frozen
// again lying on her return (round 45 G90: the host decides every death).
inline constexpr bool HerCorpseRefused(bool her_dead_here, bool host_dead) noexcept { return her_dead_here && !host_dead; }

// ---------------------------------------------------------------- P5: her lethal rounds (G89) and her own kills
// The lethal policy at her capture: send (not lethal, or lethal allowed: enemy_hits_lethal=1, the default since 2026-12-06, the
// user's decision), refuse (the opt-out enemy_hits_lethal=0), or stagger (with it, enemy_hits_lethal_stagger=1: the round goes as
// the Non-Lethal Assault Rifle's 0x47 with no damage amount, so his MULE staggers and falls as from her non-lethal rifle; nothing
// lethal reaches his world).
enum class LethalAct : std::uint8_t { send, refuse, stagger };
inline constexpr std::uint16_t kAttackStagger = 0x47;
inline constexpr LethalAct LethalPolicy(bool lethal, bool lethal_allowed, bool stagger) noexcept {
    return !lethal || lethal_allowed ? LethalAct::send : stagger ? LethalAct::stagger : LethalAct::refuse;
}
// One native info-log line, the first time a lethal round of hers is refused or staggered (a session): never again after.
inline constexpr bool LethalNoticeDue(bool posted, LethalAct a) noexcept { return !posted && a != LethalAct::send; }
// Its text (the game's info log; the user's rule: native UI only).
inline constexpr const char* LethalNoticeText(LethalAct a) noexcept {
    return a == LethalAct::stagger ? "Co-op: lethal rounds only stagger enemies here"
                                   : "Co-op: lethal rounds have no effect on enemies here (non-lethal weapons work)";
}
// Her lethal round on an enemy SHE owns (her copy runs it: the host's is a frozen follower) is dropped at OnHit / the MULE handler
// while lethal rounds are refused (the opt-out enemy_hits_lethal=0 with enemy_owned_lethal_guard, default 1): her world never makes
// a corpse of its own (P5; else her kill left a corpse in her world and a fainted MULE on the host). With lethal rounds allowed (the
// default) nothing is dropped: her kill is carried to the host as dead at its return (CarryOutcome k 3, HerDeadSticky). Hers: her Sam, his weapon or vehicle, or her player id.
inline constexpr bool OwnedLethalDrop(bool guard_on, bool owned, bool ours, bool lethal, bool lethal_allowed) noexcept {
    return guard_on && owned && ours && lethal && !lethal_allowed;
}

// ==================================================================================================================== P1b
// Ownership by proximity (round 17, docs/enemy-sync.md 10). The host decides everything (HostDecide at 2 Hz); the guest only
// answers its OWN messages (GuestOnOwn) and reports through SEN1. At most one THINKING copy (unfrozen and realized) per enemy
// across the two worlds: the old owner freezes first, the new one unfreezes after.
inline constexpr double kTakeM = 40.0, kTakeMarginM = 15.0, kTakeHostMinM = 25.0, kBackFarM = 60.0, kBackHostNearM = 20.0;
inline constexpr double kHoldMs = 10000.0, kOwnSilenceMs = 3000.0, kAckTimeoutMs = 3000.0, kRefuseHoldMs = 10000.0;
inline constexpr unsigned kMaxGuestOwned = 16, kMaxChangesPerSec = 4;
inline constexpr double kOwnRangeSlackM = 20.0;  // forced back beyond enemy_mirror_radius + 20
inline constexpr std::uint8_t kPhaseUnknown = 0xFF, kPhaseCaution = 3, kPhaseMax = 5;
// EDSMulePhase (the RTTI enum 0x144C0E818): 0 Normal, 1 Return, 2 PreCaution, 3 Caution, 4 Evasion, 5 Alert.
inline const char* PhaseText(std::uint8_t p) noexcept {
    static const char* const k[6] = {"normal", "return", "precaution", "caution", "evasion", "alert"};
    return p <= kPhaseMax ? k[p] : "unknown";
}
enum class Owner : std::uint8_t { host = 1, guest = 2 };
// The wire's reason byte (SCB1 OWN).
enum class OwnReason : std::uint8_t {
    none = 0, proximity = 1, far_off = 2, host_near = 3, silence = 4, refused = 5, ack = 6, forced = 7, unrealized = 8, range = 9, ack_timeout = 10,
    outcome = 11, reset = 12, unloaded = 13, host_nearer = 14  // (13, 14: P1c, round 21)
};
inline constexpr std::uint8_t kOwnReasonMax = 14;
inline const char* OwnReasonText(OwnReason r) noexcept {
    static const char* const k[15] = {"none", "proximity", "far", "host near", "silence", "refused", "ack", "forced", "unrealized on the guest", "range",
                                      "ack timeout", "outcome", "reset", "not loaded on the host", "the host nearer"};
    const unsigned i = static_cast<unsigned>(r);
    return i <= kOwnReasonMax ? k[i] : "?";
}
// The guest's refusal codes (OWNACK).
enum class OwnRefuse : std::uint8_t { none = 0, not_realized = 1, held = 2, hidden = 3, dead = 4, cutscene = 5, not_mirror = 6, cap = 7, camp_alerted = 8, fault = 9 };
inline const char* OwnRefuseText(std::uint8_t r) noexcept {
    static const char* const k[10] = {"none", "not realized here", "held by a sequence here", "hidden or asleep here", "dead here", "cutscene",
                                      "not a live mirror here", "owned cap", "her camp is alerted", "the freeze or release faulted"};
    return r < 10 ? k[r] : "?";
}

// One enemy's inputs at the host's 2 Hz walk. P1b's per-enemy decision (OwnIn, TakeBlock, HostDecide): since round 21 the host
// decides per camp (CampDecide); these stay as the model TestOwnProperty proves the OWN / OWNACK protocol on (test-only).
struct OwnIn {
    Owner owner = Owner::host;
    bool pending = false;          // an OWN sent, its OWNACK not in
    double d_g = -1, d_h = -1;     // the enemy (its owner's place) to the guest (the partner body) / to the host's Sam; < 0 unknown
    std::uint8_t phase = 0;        // the owner's copy's phase (+0x110; 0xFF unknown)
    std::uint8_t cp_phase = kPhaseUnknown;  // the host's camp phase (+0x210) for a host-owned enemy (0xFF unknown: ignored)
    bool damaged = false;          // a hit on the owner's copy since the last owner change
    bool terminal = false;         // dead or defeated on the owner (host-owned: no take; guest-owned: no back by proximity)
    bool guest_ok = true;          // her newest frames: no cutscene there, refusals under the cap
    bool host_ok = true;           // the host's copy: not sequence-only, not held, not hidden / asleep, not in a vehicle, no host cutscene
    bool hold_over = true;         // the 10 s hold since the last change (or a refusal) is over
    unsigned guest_owned = 0;      // how many she owns now (pending takes included)
    unsigned changes_this_sec = 0; // owner changes started in the last second
    bool parts_ok = true;          // both beacons carry kPartOwn
    // the forced rules (guest-owned)
    double silence_ms = 0;         // since her newest accepted frame for it (or the OWNACK)
    bool unrealized_guest = false; // her frame: not realized there, or held by a sequence there
    double range_m = 270.0;        // enemy_mirror_radius + 20
    double ack_wait_ms = 0;        // since the OWN while pending
    bool refused = false;          // an OWNACK refused it
    bool forced = false;           // enemy_own <id> host (hidden runs)
};
enum class OwnAct : std::uint8_t { none, take, back, forced_back };
struct OwnVerdict {
    OwnAct act = OwnAct::none;
    OwnReason reason = OwnReason::none;
};
// Calm: Normal (0), Return (1, walking back to its post after a search) or PreCaution (2, suspicious: the camp's push never
// escalates its members with it). Caution and up: alerted (it never changes owner by proximity). Unknown: not calm.
inline constexpr std::uint8_t kPhaseCalmMax = 2;
inline constexpr bool Calm(std::uint8_t phase) noexcept { return phase <= kPhaseCalmMax; }
// A camp (CP +0x210) is alerted from Caution (3) up: the phases its push (0x142B37EB0) escalates its members with. A camp at
// PreCaution (2) with calm members is common (run 20261124-151238: the camp SW of Lake Knot City at 2, its MULEs at 0) [I].
inline constexpr bool CampAlerted(std::uint8_t cp_phase) noexcept { return cp_phase != kPhaseUnknown && cp_phase >= kPhaseCaution; }
// Why a host-owned enemy is not taken now (nullptr: take it). The order is the log's.
inline const char* TakeBlock(const OwnIn& in) noexcept {
    if (in.owner != Owner::host) return "not the host's";
    if (in.pending) return "pending";
    if (!in.parts_ok) return "parts";
    if (!(in.d_g >= 0) || in.d_g > kTakeM) return "the guest beyond 40 m";
    if (!(in.d_h >= 0) || in.d_h < in.d_g + kTakeMarginM) return "the host not 15 m farther";  // the host wins ties
    if (in.d_h <= kTakeHostMinM) return "the host within 25 m";
    if (!Calm(in.phase)) return "its phase";
    if (in.cp_phase != kPhaseUnknown && CampAlerted(in.cp_phase)) return "its camp's phase";
    if (in.damaged) return "damaged";
    if (in.terminal) return "dead or down";
    if (!in.guest_ok) return "the guest (a cutscene, refusals)";
    if (!in.host_ok) return "the host's copy (held, hidden, sequence-only, a vehicle, a cutscene, a save, the guards)";
    if (!in.hold_over) return "the hold";
    if (in.guest_owned >= kMaxGuestOwned) return "her cap";
    if (in.changes_this_sec >= kMaxChangesPerSec) return "the changes a second";
    return nullptr;
}
inline OwnVerdict HostDecide(const OwnIn& in) noexcept {
    if (in.owner == Owner::guest) {
        // forced: ignore phase, damage and the hold
        if (in.refused) return {OwnAct::forced_back, OwnReason::refused};
        if (in.forced) return {OwnAct::forced_back, OwnReason::forced};
        if (in.pending) return in.ack_wait_ms > kAckTimeoutMs ? OwnVerdict{OwnAct::forced_back, OwnReason::ack_timeout} : OwnVerdict{};
        if (in.silence_ms > kOwnSilenceMs) return {OwnAct::forced_back, OwnReason::silence};
        if (in.d_g > in.range_m) return {OwnAct::forced_back, OwnReason::range};
        if (in.unrealized_guest) return {OwnAct::forced_back, OwnReason::unrealized};
        // dead or down on her side (her SEN1 state: kDead or its defeat bits): hers, never handed back by proximity. Back here the
        // host's copy would get up alive at her place while hers lies (review rv-safety 6); only the forced rules above end it.
        if (in.terminal) return {};
        // by proximity: calm (an alerted one stays hers until a forced rule), after the hold
        if (!in.hold_over || !Calm(in.phase)) return {};
        if (in.d_g > kBackFarM) return {OwnAct::back, OwnReason::far_off};
        if (in.d_h >= 0 && in.d_h <= kBackHostNearM) return {OwnAct::back, OwnReason::host_near};
        return {};
    }
    return TakeBlock(in) ? OwnVerdict{} : OwnVerdict{OwnAct::take, OwnReason::proximity};
}
// The place a return gives the host's copy (her OWNACK or her newest frame): only within 10 m of where the host's follower stands
// and at most 3 m below it (review rv-safety 5: a copy of hers that fell through the ground, a stale or bad frame never moves
// the host's enemy, a move its save keeps); else it is released where it stands.
inline constexpr double kBackPlaceMaxM = 10.0, kBackPlaceMaxDropM = 3.0;
inline constexpr bool BackPlaceOk(double err_m, double dz_m) noexcept { return err_m >= 0 && err_m <= kBackPlaceMaxM && dz_m >= -kBackPlaceMaxDropM; }
// The phase a forced return gives the host's copy (RisePhase: escalation only): hers capped at Caution (the Alert path takes the
// LOCAL player as the camp's target); unknown: nothing.
inline constexpr std::uint8_t ReturnPhase(std::uint8_t guest_phase) noexcept {
    return guest_phase > kPhaseMax ? kPhaseUnknown : guest_phase > kPhaseCaution ? kPhaseCaution : guest_phase;
}

// u16 epochs and u32 generations, newer by the serial-number rule (65535 -> 0 is newer).
inline constexpr bool EpochNewer(std::uint16_t a, std::uint16_t b) noexcept { return static_cast<std::int16_t>(static_cast<std::uint16_t>(a - b)) > 0; }
inline constexpr bool GenNewer(std::uint32_t a, std::uint32_t b) noexcept { return static_cast<std::int32_t>(a - b) > 0; }

// ---------------------------------------------------------------- the host's table entry (pure state machine)
struct HostOwn {
    Owner owner = Owner::host;
    std::uint16_t epoch = 0;
    bool pending = false;          // an OWN out, no OWNACK yet
    bool frozen = false;           // the host's copy is frozen by us (guest-owned, or a back waiting for her OWNACK)
    double t_sent = -1e18, t_change = -1e18, hold_until = -1e18;
};
// Take: the host's copy is frozen FIRST (the caller did it; `frozen_ok` false: nothing changes, hold 10 s). (P1c passes its
// camp holds, 15 s.)
inline bool HostTake(HostOwn& e, double now, bool frozen_ok, double hold_ms = kHoldMs, double refuse_hold_ms = kRefuseHoldMs) noexcept {
    if (e.owner != Owner::host || e.pending) return false;
    if (!frozen_ok) {
        e.hold_until = now + refuse_hold_ms;
        return false;
    }
    e.epoch = static_cast<std::uint16_t>(e.epoch + 1);
    e.owner = Owner::guest, e.pending = true, e.frozen = true;
    e.t_sent = e.t_change = now, e.hold_until = now + hold_ms;
    return true;
}
// Back (by proximity or forced): OWN(host); the host's copy stays frozen until her OWNACK(released) or the ack timeout.
inline bool HostBack(HostOwn& e, double now, double hold_ms = kHoldMs) noexcept {
    if (e.owner != Owner::guest) return false;
    e.epoch = static_cast<std::uint16_t>(e.epoch + 1);
    e.owner = Owner::host, e.pending = true;
    e.t_sent = e.t_change = now, e.hold_until = now + hold_ms;
    return true;
}
// Her OWNACK. result 0 taken, 1 released, 2 refused. Returns what the host does now.
enum class AckAct : std::uint8_t { ignore, taken, refused_back, release };
inline AckAct HostOnAck(HostOwn& e, std::uint16_t epoch, std::uint8_t result, double now, double refuse_hold_ms = kRefuseHoldMs) noexcept {
    if (epoch != e.epoch || !e.pending) return AckAct::ignore;
    if (e.owner == Owner::guest) {
        if (result == 0) {
            e.pending = false;
            return AckAct::taken;
        }
        // refused (or an odd answer): hers never unfroze; the host's again at once, hold 10 s
        e.epoch = static_cast<std::uint16_t>(e.epoch + 1);
        e.owner = Owner::host, e.pending = false, e.frozen = false;
        e.t_change = now, e.hold_until = now + refuse_hold_ms;
        return AckAct::refused_back;
    }
    // a back: released (or refused: she has nothing; the host's either way)
    e.pending = false, e.frozen = false;
    return AckAct::release;
}
// A back whose OWNACK did not come within the timeout: the host's copy released anyway (from her newest frame).
inline bool HostBackTimedOut(HostOwn& e, double now) noexcept {
    if (e.owner != Owner::host || !e.pending || now - e.t_sent <= kAckTimeoutMs) return false;
    e.pending = false, e.frozen = false;
    return true;
}
// A reset (gate, link, a world, the switch, a fault, a save): everything the host's at once, nothing pending.
inline void HostResetEntry(HostOwn& e, double now) noexcept {
    if (e.owner == Owner::guest || e.pending) e.epoch = static_cast<std::uint16_t>(e.epoch + 1), e.t_change = now;
    e.owner = Owner::host, e.pending = false, e.frozen = false;
}

// ---------------------------------------------------------------- the guest's side of one enemy
struct GuestOwn {
    bool owned = false;            // her copy runs its own AI here
    bool known = false;            // an OWN seen for it (this generation)
    std::uint16_t epoch = 0;
};
enum class GuestAct : std::uint8_t { ignore, take, release, ack_taken, ack_released };
// One OWN for this enemy, this generation (a newer generation resets the whole table first: the caller). take / release: do it
// and answer; ack_*: a repeat (the same epoch), answer the state again; ignore: an older epoch.
inline GuestAct GuestOnOwn(GuestOwn& g, std::uint16_t epoch, Owner owner) noexcept {
    if (g.known && epoch != g.epoch && !EpochNewer(epoch, g.epoch)) return GuestAct::ignore;
    if (g.known && epoch == g.epoch) return g.owned ? GuestAct::ack_taken : GuestAct::ack_released;
    g.known = true, g.epoch = epoch;
    if (owner == Owner::guest) return g.owned ? GuestAct::ack_taken : GuestAct::take;
    return g.owned ? GuestAct::release : GuestAct::ack_released;
}

// ==================================================================================================================== P1c
// Ownership per camp (round 21, docs/enemy-sync.md 13). A camp (a DSMuleCPGameActor's members; a MULE in no camp list is a camp of
// one) changes owner as a whole: the host decides per camp at 2 Hz (CampDecide) and hands each member over with P1b's OWN / OWNACK
// (the protocol TestOwnProperty proves). The guest needs no camp knowledge. A loose camp (r 10 m) gets P1b's distances exactly.
inline constexpr double kCampRMinM = 10.0, kCampRMaxM = 120.0;
inline constexpr double kCampEngageMinM = 40.0, kCampEngageAddM = 30.0, kCampEngageMaxM = 150.0;
inline constexpr double kCampMarginMinM = 15.0, kCampMarginK = 0.3, kCampMarginAddM = 10.0, kCampMarginMaxM = 40.0;
inline constexpr double kCampLeftAddM = 20.0;
inline constexpr double kCampHoldMs = 15000.0, kCampRefuseHoldMs = 15000.0, kCampChangeGapMs = 1000.0;
inline constexpr unsigned kCampMaxMembers = 30, kMaxGuestOwnedMembers = 32;
inline constexpr double kMemberGuardMs = 1000.0, kNoEntryHideMs = 3000.0;
inline constexpr double Clamp(double v, double lo, double hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }
// r: the members' spread around their centre (the farthest member), 10..120 m.
inline constexpr double CampR(double spread_m) noexcept { return Clamp(spread_m, kCampRMinM, kCampRMaxM); }
// E: she engages (takes) within this of the nearest standing member: 40..150 m (r + 30).
inline constexpr double CampEngage(double r) noexcept { return Clamp(r + kCampEngageAddM, kCampEngageMinM, kCampEngageMaxM); }
// H: the hysteresis margin (take: the host H farther than she is; back: she H farther than the host): 15..40 m.
inline constexpr double CampMargin(double r) noexcept { return Clamp(kCampMarginK * r + kCampMarginAddM, kCampMarginMinM, kCampMarginMaxM); }
// She left it: beyond E + 20.
inline constexpr double CampLeft(double r) noexcept { return CampEngage(r) + kCampLeftAddM; }

// One camp's inputs at the host's 2 Hz walk.
struct CampIn {
    Owner owner = Owner::host;      // guest: a member is hers (or its take is in flight)
    bool pending = false;           // a member's OWN is out, its OWNACK not in
    double r = kCampRMinM;
    double d_g = -1, d_h = -1;      // the nearest standing member (its owner's place) to her body / to the host's Sam; < 0 unknown
    std::uint8_t phase = 0;         // the highest member phase on the owner's side (kPhaseUnknown: one unknown)
    std::uint8_t cp_phase = kPhaseUnknown;  // the host's CP phase (+0x210); unknown for a loose camp
    bool host_loaded = true;        // a member realized on the host
    unsigned members = 1;           // the camp's members on the host
    unsigned takeable = 1;          // members a take would hand over (standing, readable, not held on the host)
    bool guest_ok = true;           // her frames: no cutscene there, refusals under the cap
    bool host_ok = true;            // the host: no cutscene, no save busy, the guards in, no vehicle
    bool hold_over = true;          // the camp's 15 s hold (since its last change or a refusal) is over
    bool parts_ok = true;           // both beacons carry kPartCamp
    unsigned guest_owned = 0;       // members she owns now (every camp)
    double since_change_ms = 1e9;   // since the newest camp take
    bool other_pending = false;     // another camp's hand-over in flight
    // guest-owned
    double silence_ms = 0;          // since her newest frame for its quietest member (or the OWNACK)
    bool unrealized_guest = false;  // a member not realized there or held by a sequence there (her newest frame)
    double range_m = 270.0;         // enemy_mirror_radius + 20
    double ack_wait_ms = 0;         // since the oldest pending OWN
    bool refused = false;           // a member's OWNACK refused it (a hard refusal: CampRefuseSplits false)
    bool forced = false;            // enemy_own / enemy_camp forced it back, or a game sequence took a host follower
    bool down_guest = false;        // a member down or dead on her side
    bool outcomes_ok = true;        // the outcome setter can carry her outcomes (enemy_owner_outcomes and its checks)
    // Round 45 (M11 G94): her game is stopped (her pause menu, map or system pause: PauseKeeps): no take; a camp of hers stays hers
    // (no silence, range, unrealized or proximity back: only her refusal, a forced back or an OWNACK timeout end it)
    bool paused = false;
};
// Why a host-owned camp is not taken now (nullptr: take it). The order is the log's.
inline const char* CampTakeBlock(const CampIn& in) noexcept {
    if (in.owner != Owner::host) return "not the host's";
    if (in.pending) return "pending";
    if (!in.parts_ok) return "parts";
    if (in.members > kCampMaxMembers) return "too big";
    if (in.takeable == 0) return "nothing to take (down, held or unread on the host)";
    const double e = CampEngage(in.r), h = CampMargin(in.r);
    if (!(in.d_g >= 0) || in.d_g > e) return "the guest beyond its engage distance";
    if (in.host_loaded) {
        if (!(in.d_h >= 0) || in.d_h < in.d_g + h) return "the host not its margin farther";  // the host wins ties
        if (in.d_h <= kTakeHostMinM) return "the host within 25 m";
        // the phases count only on a loaded camp: an unloaded one's AI does not run on the host (its phase is stale, run
        // 20261125-082959: caution kept 40 s at 2 km after a range back) while her game runs it already (M0 released her mirrors)
        if (!Calm(in.phase)) return "a member's phase";
        if (CampAlerted(in.cp_phase)) return "the camp's phase";
    }
    if (in.paused) return "the guest is stopped (her pause menu, map or system pause)";
    if (!in.guest_ok) return "the guest (a cutscene, refusals)";
    if (!in.host_ok) return "the host (a cutscene, a save, the guards)";
    if (!in.hold_over) return "the hold";
    if (in.guest_owned + in.takeable > kMaxGuestOwnedMembers) return "her cap";
    if (in.since_change_ms < kCampChangeGapMs || in.other_pending) return "one change at a time";
    return nullptr;
}
// Round 27 M4, take first (enemy_target_pick bit 64; docs/enemy-sync.md 16.7): with the partner stimulus on, the host's MULEs
// would notice her on her approach and alert their camp on the host, which then refuses her take for "the camp's phase" (the
// fight stays on the host's game). While a calm, loaded host camp would go to her on her approach (the host its margin farther,
// beyond 25 m), her stimulus is refused for its members so the camp stays calm until the take. `close_ms`: how long she has been
// within its engage distance without a take (the caller's clock); after kTakeFirstCloseMaxMs a blocked take never hides her for
// good. Her engage distance is deliberately left out: the rule covers her approach.
inline constexpr double kTakeFirstCloseMaxMs = 20000.0;
inline bool CampTakeFirst(const CampIn& in, double close_ms) noexcept {
    if (in.owner != Owner::host || in.pending || !in.parts_ok) return false;
    if (in.members > kCampMaxMembers || in.takeable == 0) return false;
    if (!in.host_loaded || !(in.d_g >= 0) || !(in.d_h >= 0)) return false;
    if (in.d_h < in.d_g + CampMargin(in.r) || in.d_h <= kTakeHostMinM) return false;
    if (!Calm(in.phase) || CampAlerted(in.cp_phase)) return false;
    if (!in.guest_ok || !in.host_ok || in.paused) return false;
    return close_ms < kTakeFirstCloseMaxMs;
}
inline OwnVerdict CampDecide(const CampIn& in) noexcept {
    if (in.owner == Owner::guest) {
        // forced: ignore phase, the hold and her downs (each member's outcome is carried or left as P1b left it)
        if (in.refused) return {OwnAct::forced_back, OwnReason::refused};
        if (in.forced) return {OwnAct::forced_back, OwnReason::forced};
        if (in.pending) return in.ack_wait_ms > kAckTimeoutMs ? OwnVerdict{OwnAct::forced_back, OwnReason::ack_timeout} : OwnVerdict{};
        // round 45 (M11 G94): her game is stopped: hers while the keep lasts (critique R7: her map over 3 s handed a fight back)
        if (in.paused) return {};
        if (in.silence_ms > kOwnSilenceMs) return {OwnAct::forced_back, OwnReason::silence};
        if (in.d_g > in.range_m) return {OwnAct::forced_back, OwnReason::range};
        if (in.unrealized_guest && in.host_loaded) return {OwnAct::forced_back, OwnReason::unrealized};
        // a member down on her side and no way to carry it: hers (the host's copy would get up at her place)
        if (in.down_guest && !in.outcomes_ok) return {};
        // by proximity: calm (a camp fighting her stays hers: the host walking in does not take it), after the hold
        if (!in.hold_over || !Calm(in.phase)) return {};
        const double h = CampMargin(in.r);
        if (in.d_g > CampLeft(in.r)) return {OwnAct::back, OwnReason::far_off};
        // the host's distances count only on a camp loaded on the host (as the take's: the unloaded take's hysteresis; review
        // rv-correctness R9: an unloaded camp taken with the host 30 m away would come back at once)
        if (in.host_loaded && in.d_h >= 0 && in.d_h <= kBackHostNearM) return {OwnAct::back, OwnReason::host_near};
        if (in.host_loaded && in.d_h >= 0 && in.d_h <= CampEngage(in.r) && in.d_h + h <= in.d_g) return {OwnAct::back, OwnReason::host_nearer};
        return {};
    }
    if (CampTakeBlock(in)) return {};
    return {OwnAct::take, in.host_loaded ? OwnReason::proximity : OwnReason::unloaded};
}
// Why a guest-owned camp stays hers now (the 10 s log line).
inline const char* CampStaysWhy(const CampIn& in) noexcept {
    if (in.pending) return "pending";
    if (in.paused) return "her game is stopped (the pause keep)";
    if (in.down_guest && !in.outcomes_ok) return "a member down on her side (no outcome carry)";
    if (!in.hold_over) return "the hold";
    if (!Calm(in.phase)) return "alerted on her side";
    return "she is nearer";
}
// Her OWNACK refusal for one member splits (that member stays the host's, the camp hers): not mirrored, not realized, dead, held
// or hidden there (one member's state; the host leaves it out of the camp's takes: CampNoTakeMs). A cutscene, her cap, an alerted
// camp or a fault send the whole camp back. (Review rv-gameplay 1: a member she killed came back standing on the host, her
// refusal `dead` sent the camp back every 15 s.)
inline constexpr bool CampRefuseSplits(std::uint8_t refusal) noexcept {
    return refusal == static_cast<std::uint8_t>(OwnRefuse::not_mirror) || refusal == static_cast<std::uint8_t>(OwnRefuse::not_realized) ||
           refusal == static_cast<std::uint8_t>(OwnRefuse::dead) || refusal == static_cast<std::uint8_t>(OwnRefuse::held) ||
           refusal == static_cast<std::uint8_t>(OwnRefuse::hidden);
}
// How long a split member stays out of its camp's takes (ms): dead there, the rest of this world (< 0); any other split 15 s.
inline constexpr double kCampNoTakeWorld = -1.0;
inline constexpr double CampNoTakeMs(std::uint8_t refusal) noexcept {
    return refusal == static_cast<std::uint8_t>(OwnRefuse::dead) ? kCampNoTakeWorld : kCampRefuseHoldMs;
}
// Round 49 (M15 G08, the -net scenarios): one camp's owner changes the camp rules made on their own (every take and back but a
// test op's forced one: reason forced), the newest kCampChangeRing kept; the gate is at most kCampFlipMaxPerMin within any minute.
inline constexpr unsigned kCampChangeRing = 8, kCampFlipMaxPerMin = 2;
inline constexpr double kCampFlipWindowMs = 60000.0;
inline constexpr bool CampChangeCounts(OwnReason why) noexcept { return why != OwnReason::forced; }
struct CampChangeWindow {
    double t[kCampChangeRing] = {};
    unsigned total = 0;    // every counted change
    unsigned max_min = 0;  // the most counted changes within one window seen
    // Adds a change at now; returns the changes within the window ending now (this one included).
    unsigned Add(double now, double window_ms = kCampFlipWindowMs) noexcept {
        t[total % kCampChangeRing] = now;
        ++total;
        const unsigned k = InLast(now, window_ms);
        if (k > max_min) max_min = k;
        return k;
    }
    unsigned InLast(double now, double window_ms = kCampFlipWindowMs) const noexcept {
        const unsigned m = total < kCampChangeRing ? total : kCampChangeRing;
        unsigned k = 0;
        for (unsigned i = 0; i < m; ++i)
            if (now - t[i] < window_ms) ++k;
        return k;
    }
};
// A refusal that counts toward the "refusals under the cap" of CampIn::guest_ok (3 a minute): the hard ones only.
inline constexpr bool CampRefuseCounts(std::uint8_t refusal) noexcept { return !CampRefuseSplits(refusal); }

// The whole camp she owns unrealized (or held by a sequence) there for this long sends it back (spec 8.2). One member alone
// never does: the follower guard hides that one's host copy (review rv-gameplay 3).
inline constexpr double kCampUnrealizedMs = 2000.0;
// Her body missing from the host's view (a vehicle, a respawn, a hiccup): her last place held this long (review rv-gameplay 14).
inline constexpr double kGuestPlaceHoldMs = 3000.0;
// A camp key kept for a member that a camp walk did not list (a partial walk while loading): this long (review rv-gameplay 12).
inline constexpr double kCampKeyKeepMs = 5000.0;

// ---------------------------------------------------------------- round 45 (M11 G94): the co-op pause policy
// docs/enemy-sync.md "Round 45: the co-op pause policy". Each game sends its stop state on its poses (pose_wire.hpp kPoseStopped:
// its pause menu, the cuff map, the system pause). While the guest's is fresh the host keeps her camps hers (CampIn::paused: no
// silence, range, unrealized or proximity back, no take) and holds her last place, for at most session.ini enemy_pause_keep_s of
// one stop run (default 120 s; 0 = the old rules: a pause over 3 s could hand a fight back). Past the cap the ordinary rules apply.
inline constexpr double kPauseKeepDefaultS = 120.0, kPauseKeepMaxS = 600.0;
inline constexpr double ClampPauseKeepS(double s) noexcept { return !(s > 0) ? 0.0 : s > kPauseKeepMaxS ? kPauseKeepMaxS : s; }
// The keep holds: her stop state fresh, its run at most cap_ms old (cap_ms 0: off).
inline constexpr bool PauseKeeps(bool fresh, double run_ms, double cap_ms) noexcept { return cap_ms > 0 && fresh && run_ms >= 0 && run_ms <= cap_ms; }
// Her place while her body is missing on the host: held kGuestPlaceHoldMs, or for as long as the keep holds.
inline constexpr bool HoldGuestPlace(double since_seen_ms, bool keep) noexcept { return keep || since_seen_ms <= kGuestPlaceHoldMs; }
// The follower guard (her copy's frame missing or bad there) hides no host follower of hers while the keep holds: her paused
// world's state is not a reason (one already hidden stays hidden until her frames say realized and free).
inline constexpr bool PauseGuardHide(bool hide, bool keep) noexcept { return hide && !keep; }
// The native info-log line (the roadmap's 'visible hold banners'; the native-UI rule: no banner) on the game that waits: once per
// partner stop run, after kPauseNoticeAfterMs of it, at most every kPauseNoticeGapMs, and only while something waits for it (the
// host: a camp of hers kept; the guest: a frozen mirror of the host's enemies).
inline constexpr double kPauseNoticeAfterMs = 3000.0, kPauseNoticeGapMs = 60000.0;
inline constexpr bool PauseNoticeDue(bool fresh, double run_ms, bool waits, bool posted_this_run, double since_last_post_ms) noexcept {
    return fresh && waits && !posted_this_run && run_ms >= kPauseNoticeAfterMs && since_last_post_ms >= kPauseNoticeGapMs;
}
inline constexpr const char* PauseNoticeText(int role) noexcept {
    return role == 1 ? "Co-op: your partner paused: the fight near her waits" : "Co-op: the host paused: the enemies near you wait";
}

// ---------------------------------------------------------------- round 17 (R2): the enemy menu keep (enemy_menu_keep)
// docs/enemy-sync.md 43. A terminal, a postbox, a MULE post, a locker, the cargo menu, the pause menu or the cuff map puts that
// player's Sam to sleep (pose_wire.hpp MenuActivity). On the guest a knocked-down MULE is a frozen mirror posed lying from the
// host's frames; its own state in her world is alive, so a mirror given back (released) during a menu stood up there until it was
// frozen lying again after the menu (the report: "makes all knocked down mules revive for the guest until I close the cargo menu").
// The keep: the host goes on sending SEN1 / SEP1 from her last place (or her live pose place) while either game is in a menu; the
// guest holds every frozen mirror as it is while her Sam sleeps in a menu; a down mirror's silence or host-hidden release waits
// while the host's menu is fresh. Every part holds for kMenuTailMs after the menu ends (the host needs up to about 3.5 s to have
// her body back and send SEN1 again), and at most MenuKeepCapMs of one menu run. A load, cutscene or world change ends it.
inline constexpr double kMenuTailMs = 6000.0;
// The cap of one menu run: max(enemy_pause_keep_s, 600 s) after the clamp (an ordinary cargo-sorting session passes 2 minutes);
// 0 (enemy_pause_keep_s=0) turns the keep off.
inline constexpr double MenuKeepCapMs(double pause_keep_s) noexcept {
    const double s = ClampPauseKeepS(pause_keep_s);
    return s <= 0 ? 0.0 : (s < kPauseKeepMaxS ? kPauseKeepMaxS : s) * 1000.0;
}
// Round 17 review (finding 3): the cap of one menu run by its kind. A terminal, the cargo menu, or a screen that names no menu
// state (ui: sorting cargo passes 2 minutes): MenuKeepCapMs. The pause menu or the cuff map: enemy_pause_keep_s itself (the pause
// keep's own cap, default 120 s: the key still limits a long pause, as before round 17). 0 turns both off.
inline constexpr double MenuRunCapMs(double pause_keep_s, bool ui) noexcept {
    const double s = ClampPauseKeepS(pause_keep_s);
    return s <= 0 ? 0.0 : ui ? MenuKeepCapMs(pause_keep_s) : s * 1000.0;
}
// Round 17 review (finding 1): which game state a vehicle's cargo screen, a MULE postbox or a locker sets is not proven (the
// activity code knows TerminalOperation(Simple) 0 / 1 and BaggageSelect 4 only). Sam asleep in the world with none of the states
// below is taken as such a screen too: PrivateRoom 3, Cutscene 6, KnotSpace 9, FastTravel 12, GameOver 13, Faint 14,
// Annihilation 17, Movie 18, InGameCutscene 19, InGameActing 20, Loading 22, HeartmanRoom 23, Renovation 24, Onsen 25, Setup 26,
// SystemPause 28, AreaChanging 29, DirectIntoPrivateRoom 30, StayPrivateRoom 39 (game_actions.hpp GameStateFlagName).
inline constexpr std::uint64_t kSleepNotScreenGs = (1ull << 3) | (1ull << 6) | (1ull << 9) | (1ull << 12) | (1ull << 13) | (1ull << 14) | (1ull << 17) |
                                                   (1ull << 18) | (1ull << 19) | (1ull << 20) | (1ull << 22) | (1ull << 23) | (1ull << 24) | (1ull << 25) |
                                                   (1ull << 26) | (1ull << 28) | (1ull << 29) | (1ull << 30) | (1ull << 39);
// Sam asleep (for any time) in a screen the activity code does not name: the game state read and none of kSleepNotScreenGs set.
inline constexpr bool ScreenSleep(bool asleep, bool gs_ok, std::uint64_t gs_cur, std::uint64_t gs_req) noexcept {
    return asleep && gs_ok && ((gs_cur | gs_req) & kSleepNotScreenGs) == 0;
}
// Within the tail of a menu run (since_end_ms: since its end; negative: no menu run ended yet).
inline constexpr bool InMenuTail(double since_end_ms) noexcept { return since_end_ms >= 0 && since_end_ms < kMenuTailMs; }
// A menu keep holds now: a menu open (its run at most cap_ms) or the tail after one. cap_ms 0: never.
inline constexpr bool MenuKeepNow(double cap_ms, bool menu, double run_ms, double since_end_ms) noexcept {
    return cap_ms > 0 && (menu ? run_ms >= 0 && run_ms <= cap_ms : InMenuTail(since_end_ms));
}
// Round 17 review (finding 2): the host's tail is longer while her live pose place is fresh. After his menu her body comes back
// only once his Sam has been awake 1 s (body_ui_hold), her load and the next walk; a stall, a load timeout or a retry passes 6 s,
// and without SEN1 then her down mirrors were released alive 1.5 s later. While her poses still arrive (she is here, only her
// body is not yet) the place is held up to kMenuTailLiveMs after the menu; her body back ends it at once.
inline constexpr double kMenuTailLiveMs = 20000.0;
inline constexpr bool InHostMenuTail(double since_end_ms, bool live) noexcept {
    return since_end_ms >= 0 && since_end_ms < (live ? kMenuTailLiveMs : kMenuTailMs);
}
// One side's menu keeps her place on the host: its menu open (its run at most cap_ms, the run's own cap: MenuRunCapMs) or its
// host tail. cap_ms 0: never.
inline constexpr bool MenuSideKeeps(double cap_ms, bool on, double run_ms, double since_end_ms, bool live) noexcept {
    return cap_ms > 0 && (on ? run_ms >= 0 && run_ms <= cap_ms : InHostMenuTail(since_end_ms, live));
}
// The host: her place while her body is missing here (HoldGuestPlace's menu form). Held while either side's menu keeps it
// (MenuSideKeeps); it STARTS only while her place is still held by the ordinary rule (her body here, or missing under
// kGuestPlaceHoldMs: never a place from another region) and goes on once started (was_on). Neither side keeping: the old 3 s rule
// alone (the caller's HoldGuestPlace).
inline constexpr bool MenuHoldsGuestPlace(double since_seen_ms, bool ours_keeps, bool hers_keeps, bool was_on) noexcept {
    return (ours_keeps || hers_keeps) && (was_on || since_seen_ms <= kGuestPlaceHoldMs);
}
// The guest: her Sam is not there (GuestTick's "no local Sam" release). keep: every frozen mirror held as it is (nothing placed,
// posed or posted). usual: the old rules (the key off, her sync off, the host's Sam down: DownKeep first, a cutscene, her Sam
// awake or not in a menu). cap / load: the keep ends and the old release follows.
enum class MenuKeepAct : std::uint8_t { usual = 0, keep = 1, cap = 2, load = 3 };
inline constexpr MenuKeepAct GuestMenuKeep(double cap_ms, bool off, bool host_down_keeps, bool cutscene, bool asleep, bool menu, bool load, double run_ms) noexcept {
    if (cap_ms <= 0 || off || host_down_keeps || cutscene || !asleep || !menu) return MenuKeepAct::usual;
    if (load) return MenuKeepAct::load;
    if (run_ms < 0 || run_ms > cap_ms) return MenuKeepAct::cap;
    return MenuKeepAct::keep;
}
// A menu's first frames: Sam may fall asleep a frame or two before the game state says which menu (the activity still none); asleep
// with no activity yet for under kMenuFirstMs counts as a menu (nothing is written while it holds; a load says system pause and a
// cutscene ends it through its own release).
inline constexpr double kMenuFirstMs = 1000.0;
inline constexpr bool MenuOrFirstFrames(bool menu_activity, bool no_activity, double asleep_ms) noexcept {
    return menu_activity || (no_activity && asleep_ms >= 0 && asleep_ms < kMenuFirstMs);
}
inline const char* MenuKeepActText(MenuKeepAct a) noexcept {
    return a == MenuKeepAct::keep ? "kept" : a == MenuKeepAct::cap ? "the cap" : a == MenuKeepAct::load ? "a load" : "the usual rules";
}
// The guest, after her menu keep ended at keep_end (0: none this session): a mirror's silence clock counts from max(its newest
// SEN1, its freeze, keep_end), and for a mirror whose host outcome is down from keep_end + kMenuTailMs (even a new host has her
// body back and sends SEN1 only up to about 3.5 s after her menu: without the tail every down mirror stood up just after it). A
// SEN1 entry newer than keep_end ends the tail at once.
inline constexpr double MenuSilenceFrom(double rx_ms, double t_frozen, double keep_end, bool down) noexcept {
    const double from = rx_ms > t_frozen ? rx_ms : t_frozen;
    if (keep_end <= 0 || rx_ms > keep_end) return from;
    const double held = keep_end + (down ? kMenuTailMs : 0.0);
    return held > from ? held : from;
}
// The guest's backstop (a v1.0.12 host that stops SEN1 during his menu, or his MULEs hidden while he is in one): a mirror whose
// host outcome is down (not dead: the corpse rules) and whose verdict is release_silence or release_host_hidden is kept frozen
// (its last lying frame) while the host's activity is a fresh menu (that run at most cap_ms), or within the tail of his menu run
// unless a SEN1 entry for it came after his menu ended (sen_after_end).
inline constexpr bool MenuBackstopKeeps(double cap_ms, bool down, bool dead, LeaseVerdict v, bool host_menu, double host_run_ms, double since_host_end_ms,
                                        bool sen_after_end) noexcept {
    return cap_ms > 0 && down && !dead && (v == LeaseVerdict::release_silence || v == LeaseVerdict::release_host_hidden) &&
           (host_menu ? host_run_ms >= 0 && host_run_ms <= cap_ms : InMenuTail(since_host_end_ms) && !sen_after_end);
}

// ---------------------------------------------------------------- round 45 (M11 G95): her camp alert relayed (ALERT, SCB1 type 15)
// docs/enemy-sync.md 38.3. A camp the host owns is frozen mirrors in her world, but its CP (DSMuleCPGameActor) and her world's
// sensor poles still run there: when her world alerts that camp (its CP phase +0x210 rises to Caution or above: the poles sensing
// her cargo, or any other sensing of her Sam), the host's own camp never knew (critique: "she walks through host-owned pole
// fields unseen"). The guest relays it; the host raises the members it owns to at most Caution (RisePhase: escalation only, the
// game's own decay brings them down). The pole itself is not reverse engineered: the CP phase is the signal.
inline constexpr double kAlertGapMs = 10000.0;   // one ALERT per camp at most this often (while it stays alerted: a refresh)
inline constexpr double kAlertNearM = 150.0;     // her Sam within this of the camp's nearest member (a far camp's phase is not hers)
struct AlertCampIn {
    std::uint8_t cp_phase = kPhaseUnknown;  // her CP's phase
    unsigned members = 0;                   // the CP's members in her world
    unsigned mirrors = 0;                   // of them her frozen mirrors of the host's enemies
    unsigned hers = 0;                      // of them owned here (her game runs them)
    double since_sent_ms = 1e18;            // since this camp's last ALERT
    double her_dist_m = -1;                 // her Sam to the nearest member (< 0 unknown)
};
// Why no ALERT goes for this camp now (nullptr: send one).
inline const char* AlertBlock(const AlertCampIn& in) noexcept {
    if (!CampAlerted(in.cp_phase) || in.cp_phase > kPhaseMax) return "not alerted here";
    if (in.members == 0 || in.mirrors == 0) return "no mirror of the host's";
    if (in.hers != 0 || in.mirrors != in.members) return "not wholly the host's";
    if (!(in.her_dist_m >= 0) || in.her_dist_m > kAlertNearM) return "her Sam not near it";
    if (in.since_sent_ms < kAlertGapMs) return "sent within 10 s";
    return nullptr;
}
// The host: the phase a member of his gets for her ALERT phase (Caution at most; kPhaseUnknown: nothing).
inline constexpr std::uint8_t AlertRaiseTo(std::uint8_t her_phase) noexcept {
    return her_phase < kPhaseCaution || her_phase > kPhaseMax ? kPhaseUnknown : kPhaseCaution;
}
// The host raises a member when it is his (not hers, not in flight), realized there, and calmer than the raise.
inline constexpr bool AlertRaises(bool host_owned, bool pending, bool realized, std::uint8_t phase_now, std::uint8_t to) noexcept {
    return host_owned && !pending && realized && to != kPhaseUnknown && phase_now != kPhaseUnknown && phase_now < to;
}

// One member of one camp at the host's 2 Hz walk, as CampAggregate reads it.
struct CampMember {
    bool hers = false;              // its owner is the guest (its take acked or in flight)
    bool pending = false;           // its OWN is out
    bool forced = false;            // enemy_own forced it, or a game sequence took the host's copy
    bool standing = true;           // hers: her newest frame shows no defeat; the host's: not dead or down here
    bool takeable = false;          // the host's: a take would hand it over (standing, read, free here, not on the no-take list)
    bool realized_host = false;     // realized in the host's world
    bool bad_guest = false;         // hers: her fresh frame says not realized there or held by a sequence there
    double bad_for_ms = 0;          // since bad_guest
    double silence_ms = 0;          // hers, not pending: since her newest frame (or the OWNACK)
    double ack_wait_ms = 0;         // pending: since its OWN
    std::uint8_t phase = kPhaseUnknown;  // its owner's side
    double pos[3] = {};             // its owner's place
};
struct CampAgg {
    unsigned hers = 0, pend = 0;
};
inline double Dist3m(const double* a, const double* b) noexcept {
    const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
// The per-camp part of CampIn from its members (review rv-gameplay 15): owner, pending, r, the distances (the nearest standing
// member; none standing: every member), the phase (her standing members' if she owns one, else the host's standing ones'), loaded,
// takeable, silence, ack wait, unrealized (every settled member of hers bad for kCampUnrealizedMs), down there, forced. `guest` /
// `host` nullptr: unknown (her camp with her place unknown: d_g 1e9, a range back). The rest of CampIn is the caller's.
inline CampAgg CampAggregate(const CampMember* m, std::size_t n, const double* guest, const double* host, CampIn& in) noexcept {
    CampAgg g;
    in.members = static_cast<unsigned>(n);
    in.takeable = 0, in.host_loaded = false, in.silence_ms = 0, in.ack_wait_ms = 0, in.down_guest = false;
    bool forced = false, ph_g_unknown = false, ph_h_unknown = false;
    std::uint8_t ph_g = 0, ph_h = 0;
    unsigned settled = 0, bad = 0;
    double dg = 1e18, dh = 1e18, dg_all = 1e18, dh_all = 1e18, c[3] = {0, 0, 0};
    for (std::size_t i = 0; i < n; ++i) {
        const CampMember& e = m[i];
        in.host_loaded = in.host_loaded || e.realized_host;
        if (e.pending) ++g.pend, in.ack_wait_ms = (std::max)(in.ack_wait_ms, e.ack_wait_ms);
        if (e.hers) {
            ++g.hers;
            in.down_guest = in.down_guest || !e.standing;
            forced = forced || e.forced;
            if (!e.pending) {
                ++settled;
                in.silence_ms = (std::max)(in.silence_ms, e.silence_ms);
                if (e.bad_guest && e.bad_for_ms >= kCampUnrealizedMs) ++bad;
            }
            if (e.standing) {
                if (e.phase == kPhaseUnknown) ph_g_unknown = true;
                else ph_g = (std::max)(ph_g, e.phase);
            }
        } else {
            if (e.takeable) ++in.takeable;
            if (e.standing) {
                if (e.phase == kPhaseUnknown) ph_h_unknown = true;
                else ph_h = (std::max)(ph_h, e.phase);
            }
        }
        const double a_g = guest ? Dist3m(e.pos, guest) : 1e9, a_h = host ? Dist3m(e.pos, host) : 1e18;
        dg_all = (std::min)(dg_all, a_g), dh_all = (std::min)(dh_all, a_h);
        if (e.standing) dg = (std::min)(dg, a_g), dh = (std::min)(dh, a_h);
        c[0] += e.pos[0], c[1] += e.pos[1], c[2] += e.pos[2];
    }
    if (dg > 1e17) dg = dg_all, dh = dh_all;  // none standing: every member counts
    double spread = 0;
    if (n) {
        const double k = 1.0 / static_cast<double>(n);
        c[0] *= k, c[1] *= k, c[2] *= k;
        for (std::size_t i = 0; i < n; ++i) spread = (std::max)(spread, Dist3m(m[i].pos, c));
    }
    in.r = CampR(spread);
    in.owner = g.hers ? Owner::guest : Owner::host;
    in.pending = g.pend > 0;
    in.d_g = !guest ? (g.hers ? 1e9 : -1) : dg;
    in.d_h = host ? dh : -1;
    in.phase = g.hers ? (ph_g_unknown ? kPhaseUnknown : ph_g) : (ph_h_unknown ? kPhaseUnknown : ph_h);
    in.unrealized_guest = settled > 0 && bad == settled;
    in.forced = in.forced || forced;
    return g;
}
// A straggler of a camp she owns (a member that was down, held or in a vehicle on the host at the take): taken on its own when the
// camp is settled and calm, one a tick, under her cap and the change gap (review rv-gameplay 5).
inline bool CampStragglerOk(const CampIn& in) noexcept {
    return in.owner == Owner::guest && !in.pending && in.takeable > 0 && Calm(in.phase) && in.parts_ok && in.guest_ok && in.host_ok &&
           in.guest_owned + 1 <= kMaxGuestOwnedMembers && in.since_change_ms >= kCampChangeGapMs && !in.other_pending;
}
// A carry that waits (a queued hit, the host's game saving, a cutscene holding the copy's return) gives up after this.
inline constexpr double kCarryWaitMs = 15000.0;
// Her outcome carried onto the host's copy at its return: the outcome setter's k (0 faint, 1 sleep, 2 restrained, 3 dead), -1 none.
// Dead is carried as dead, k 3, when the host allows lethal rounds here (`lethal`: erules::LethalAllowed with the host's
// enemy_hits_lethal, 1 by default since 2026-12-06, the user's decision; the setter 0x142AA8000's k 3: on a realized MULE the damage
// component's own state 5, else the MULE state 3 with the down bits cleared); as faint with lethal rounds refused (the opt-out
// enemy_hits_lethal=0), an unknown down too.
inline constexpr int CarryOutcome(Defeat d, bool setter_ok, bool lethal = false) noexcept {
    if (!setter_ok) return -1;
    switch (d) {
        case Defeat::none: return -1;
        case Defeat::faint: return 0;
        case Defeat::sleep: return 1;
        case Defeat::restrained: return 2;
        case Defeat::dead: return lethal ? 3 : 0;
        case Defeat::other: return 0;
    }
    return -1;
}
// Round 47 (M13 D1): her kill of an enemy she owns, kept on the host until its return. Her newest SEN1 frame alone can lose it: her
// copy unloaded or freed there before the back sends no kDead (and no defeat bits) any more, and the copy would come back standing.
// Dead on her side (her frame's SenDefeat 4) sets it; only a frame of hers that says realized and neither dead nor down clears it
// (the game brought it back there); an unrealized frame keeps it. A take, the return and a world change end it (the caller's).
inline constexpr std::uint8_t kSenDead = 4;  // ewire::SenDefeat's dead
inline constexpr bool HerDeadSticky(bool was, bool realized, std::uint8_t sen_defeat) noexcept {
    return sen_defeat == kSenDead ? true : (was && realized && sen_defeat == 0) ? false : was;
}
// The host's follower guard (M0 the other way): a frozen host copy of a member of hers is hidden while her newest frame says it is
// not realized there or held by a sequence there for a second, or while no frame of hers came for 3 s; shown again when her frames
// say realized and free.
enum class Guard : std::uint8_t { show, hide };
inline constexpr Guard FollowerGuard(double frame_age_ms, double bad_for_ms) noexcept {
    return frame_age_ms > kNoEntryHideMs || bad_for_ms >= kMemberGuardMs ? Guard::hide : Guard::show;
}

// ---------------------------------------------------------------- the 8 enemy pose slots, shared by capture and apply
// Apply (mirrors) first: an apply may take a capture's slot when none is free (the caller turns that capture off). Slot 7 is
// the probe's while it runs. Round 35 S1: kBoss is boss_share's one borrowed slot (the host's capture of Cliff or the guest's apply
// on her mirror): it takes a free slot only and gives it up to any MULE take that finds none free (before an apply steals a
// capture), so the MULE slots never starve; boss_share sees At(k) != kBoss and forgets it (esync::BossSlotHeld).
// Round 35 puppet Build 1 (docs/enemy-sync.md section 33): kPuppet is the puppet Higgs' apply slot (boss_puppet.cpp, through
// esync::BorrowPuppetSlot): a free slot only, never slot 7 (the P1-0 probe writes slot 7 regardless of this allocator), and it
// never yields: no MULE take, apply or capture, gets it while the puppet holds it (the puppet is the only show of the host's boss).
class PoseAlloc {
public:
    enum Use : std::uint8_t { kFree = 0, kApply = 1, kCapture = 2, kBoss = 3, kPuppet = 4 };
    static constexpr unsigned kProbeSlot = kPoseSlots - 1;
    void Reset() noexcept {
        for (unsigned k = 0; k < kPoseSlots; ++k) use_[k] = kFree;
    }
    void SetProbing(bool on) noexcept { probing_ = on; }
    // A free slot for `u` while fewer than `limit` of that use are taken (-1 none). An apply may take a capture's (`*stolen`).
    int Take(Use u, unsigned limit, bool* stolen = nullptr) noexcept {
        if (stolen) *stolen = false;
        if (u == kFree || Count(u) >= limit) return -1;
        if (u == kPuppet) {  // a free slot below the probe's, else none (it takes nothing from anyone)
            for (unsigned k = 0; k < kProbeSlot; ++k)
                if (use_[k] == kFree) return use_[k] = u, static_cast<int>(k);
            return -1;
        }
        const unsigned n = probing_ ? kPoseSlots - 1 : kPoseSlots;
        for (unsigned k = 0; k < n; ++k)
            if (use_[k] == kFree) return use_[k] = u, static_cast<int>(k);
        if (u == kBoss) return -1;
        for (unsigned k = n; k-- > 0;)
            if (use_[k] == kBoss) return use_[k] = u, static_cast<int>(k);  // the boss slot yields (never `stolen`: no capture lost)
        if (u == kApply)
            for (unsigned k = n; k-- > 0;)
                if (use_[k] == kCapture) {
                    if (stolen) *stolen = true;
                    return use_[k] = kApply, static_cast<int>(k);
                }
        return -1;
    }
    void Free(int k) noexcept {
        if (k >= 0 && k < static_cast<int>(kPoseSlots)) use_[k] = kFree;
    }
    Use At(int k) const noexcept { return k >= 0 && k < static_cast<int>(kPoseSlots) ? static_cast<Use>(use_[k]) : kFree; }
    unsigned Count(Use u) const noexcept {
        unsigned c = 0;
        for (unsigned k = 0; k < kPoseSlots; ++k) c += use_[k] == u ? 1u : 0u;
        return c;
    }

private:
    std::uint8_t use_[kPoseSlots] = {};
    bool probing_ = false;
};

// ==================================================================================================================== round 23
// The tie-up relay (docs/enemy-sync.md 14). The ACTING game (its Sam strands or bolas its frozen copy of an enemy the OTHER game
// owns) reads its own copy: when the game tied it up (+0xEA4 bit 21) or knocked it out (bit 19) it sends a HIT of kind 5 (k 2 / k 0,
// no damage) and holds the copy's own animation; the OWNER applies the outcome setter (0x142AA8000) on its real copy instead of the
// old stun. The fallback (no native read within 1.5 s): the strand's weapon 41 with attack 0x15C at contact.
inline constexpr std::uint16_t kAttackStrand = 0x15C, kAttackBola = 0x102;
inline constexpr std::uint8_t kWeaponStrand = 41;
inline constexpr double kRestrainWatchMs = 1500.0, kRestrainHoldMs = 3000.0, kRestrainBlendMs = 250.0, kRestrainContactM = 2.5;
inline constexpr std::uint8_t kRestrainK = 2, kFaintK = 0;  // the outcome setter's k (HIT b180)
// What one of our captured HITs on a copy starts: strand / bola (held back while the copy is watched) or none (sent as before).
enum class RestrainTrig : std::uint8_t { none = 0, strand = 1, bola = 2 };
inline constexpr RestrainTrig RestrainTrigger(std::uint16_t attack, std::uint8_t weapon) noexcept {
    return attack == kAttackStrand || weapon == kWeaponStrand ? RestrainTrig::strand : attack == kAttackBola ? RestrainTrig::bola : RestrainTrig::none;
}
inline const char* RestrainTrigText(RestrainTrig t) noexcept { return t == RestrainTrig::strand ? "strand" : t == RestrainTrig::bola ? "bola" : "hit"; }
// The fallback's evidence: the strand's attack AND its weapon, the hit at contact (the acting Sam within 2.5 m). A hidden-run test
// (the debug action's synthetic strand) waives the weapon and the distance; it is logged as a test, never as native.
inline constexpr bool RestrainFallback(std::uint16_t attack, std::uint8_t weapon, double her_dist_m, bool test) noexcept {
    return attack == kAttackStrand && (test || (weapon == kWeaponStrand && her_dist_m >= 0.0 && her_dist_m <= kRestrainContactM));
}
inline constexpr bool DownDefeat(std::uint8_t d) noexcept { return d != static_cast<std::uint8_t>(Defeat::none) && d < kDefeats; }
// One watch (the acting side, each tick while open).
struct WatchIn {
    double age_ms = 0;          // since the watch opened
    bool frozen = true;         // still a frozen copy here (the other game owns it)
    std::uint8_t copy = 0;      // Defeat of our copy now (OutcomeOf +0xEA0 / +0xEA4)
    std::uint8_t copy_was = 0;  // ... when the watch opened (only an edge counts)
    std::uint8_t owner = 0;     // the owner's outcome as known here (the guest: its OUTCOME table; the host: her SEN1 defeat bits)
    bool held_hit = false;      // a strand / bola HIT held back
    bool fallback = false;      // RestrainFallback for that HIT
};
enum class WatchDo : std::uint8_t { wait = 0, send_restrain = 1, send_faint = 2, fallback = 3, release = 4, drop = 5 };
inline const char* WatchDoText(WatchDo d) noexcept {
    static const char* const k[6] = {"wait", "restrained (native)", "knocked out (native)", "restrained (fallback)", "no tie-up: the held HIT sent", "closed"};
    return k[static_cast<unsigned>(d) < 6 ? static_cast<unsigned>(d) : 0];
}
inline WatchDo RestrainWatch(const WatchIn& w) noexcept {
    if (!w.frozen) return WatchDo::drop;            // no longer a copy (ours now, or released): nothing for the other game
    if (DownDefeat(w.owner)) return WatchDo::drop;  // down there already: nothing to send (the held stun is dropped too)
    const std::uint8_t r = static_cast<std::uint8_t>(Defeat::restrained), f = static_cast<std::uint8_t>(Defeat::faint);
    if (w.copy == r && w.copy_was != r) return WatchDo::send_restrain;
    if (w.copy == f && w.copy_was != f) return WatchDo::send_faint;
    if (w.age_ms < kRestrainWatchMs) return WatchDo::wait;
    if (w.fallback) return WatchDo::fallback;
    return w.held_hit ? WatchDo::release : WatchDo::drop;
}
// The owner's gate for one HIT of kind 5 (the host for her restrains; the guest for the host's, relayed P1c).
struct RestrainIn {
    bool on = true;               // enemy_restrain_relay here, hits on
    bool peer_part = true;        // the sender's beacon carries kPartRestrain (else it never may send kind 5)
    bool k_ok = true;             // b180 0 / 2
    bool fp_equal = true;         // the HIT's guids fingerprint is ours
    bool owned = true;            // this game owns it (the host: not hers; the guest: hers now)
    bool found = true;            // the key names an in-use MULE actor here (the same actor id)
    bool realized = true;
    std::uint32_t state = 1;      // +0xEA0
    bool hidden_or_asleep = false;
    std::uint8_t defeat_now = 0;  // OutcomeOf now
};
inline HitResult RestrainGate(const RestrainIn& r) noexcept {
    if (!r.on) return HitResult::off;
    if (!r.peer_part || !r.k_ok) return HitResult::attack;
    if (!r.fp_equal) return HitResult::world;
    if (!r.owned) return HitResult::receiver;
    if (!r.found || !r.realized) return HitResult::unrealized;
    if (r.state == 3 || r.state == 5) return HitResult::dead;
    if (r.hidden_or_asleep) return HitResult::hidden;
    if (DownDefeat(r.defeat_now)) return HitResult::down;
    return HitResult::applied;
}
// ecombat::SetOutcome's answer as a HITRES: 1 done / 0 deferred (read back later) applied, -2 down already, else a fault.
inline constexpr HitResult RestrainSetResult(int rc) noexcept { return rc == 1 || rc == 0 ? HitResult::applied : rc == -2 ? HitResult::down : HitResult::fault; }
// The acting side's pose hold on its copy: ends on the owner's down outcome, a refusal, or after 3 s (then the owner's frames are
// blended back in over 250 ms).
enum class HoldEnd : std::uint8_t { none = 0, outcome = 1, refused = 2, timeout = 3 };
inline constexpr HoldEnd HoldStep(double held_ms, bool owner_down, bool refused) noexcept {
    return refused ? HoldEnd::refused : owner_down ? HoldEnd::outcome : held_ms >= kRestrainHoldMs ? HoldEnd::timeout : HoldEnd::none;
}
inline constexpr float BlendBack(double since_ms) noexcept {
    return since_ms <= 0 ? 0.0f : since_ms >= kRestrainBlendMs ? 1.0f : static_cast<float>(since_ms / kRestrainBlendMs);
}
// The replay flush: a shooter's queued shot replays are dropped when its outcome turns down (faint, sleep, restrained, dead, other).
inline constexpr bool FlushOnDefeat(std::uint8_t was, std::uint8_t now) noexcept { return DownDefeat(now) && !DownDefeat(was); }

// ==================================================================================================================== round 45 G91
// Round 45 (M11 G91; docs/enemy-sync.md 36). The game's own restraint is a gauge on the MULE's damage component
// (DSMuleDamageComponent +0x1F8, its maximum +0x1E8; ds.exe 0x142B26320 ties the MULE up when the gauge reaches the maximum, and the
// strand's own fill sets it to the maximum). The component's tick (0x142B25E94) lets a FULL gauge decay only when its type's flag
// +0x6D4 is set (the rate +0x20C x the game's factor 93); an empty gauge unties it (the about-22 s untie of the round-23 tie runs).
// The OWNER of a MULE the PARTNER tied up (HIT kind 5, the outcome setter k 2) fills the gauge to its maximum once (what the game's
// own strand does to a MULE it ties) and, for a type whose full gauge decays, keeps it full for enemy_tie_keep seconds (default 60;
// 0: the one fill only), then the game's own decay runs. A MULE untied by the game meanwhile (a comrade frees it) stays untied.
// The bola: its attack 0x102 as a damage message never restrains (9.6) and a frozen copy shows no native bit, so its contact goes to
// the owner as the fallback (kind 5 k 2) like the strand's, from up to kBolaRangeM.
inline constexpr double kBolaRangeM = 60.0;
inline constexpr bool BolaFallback(std::uint16_t attack, double her_dist_m, bool test) noexcept {
    return attack == kAttackBola && (test || (her_dist_m >= 0.0 && her_dist_m <= kBolaRangeM));
}
inline constexpr double kTieKeepTickMs = 500.0;
inline constexpr int kTieKeepDefaultS = 60, kTieKeepMaxS = 600;
inline constexpr int ClampTieKeep(int s) noexcept { return s < 0 ? 0 : s > kTieKeepMaxS ? kTieKeepMaxS : s; }
// The gauge's values as read (finite, the maximum positive and sane): else nothing is written.
inline bool TieGaugeOk(float gauge, float max) noexcept { return std::isfinite(gauge) && std::isfinite(max) && max > 0.0f && max < 1.0e6f && gauge >= 0.0f; }
struct TieKeepIn {
    double age_ms = 0;        // since the owner's setter k 2 for the partner
    double keep_ms = 60000;   // enemy_tie_keep x 1000 (0: the one fill only)
    bool same = true;         // still that in-use MULE here
    bool owned = true;        // still this game's (the host: not hers; the guest: hers)
    bool comp = true;         // realized, its damage component readable (kMuleDmgVt)
    std::uint8_t defeat = static_cast<std::uint8_t>(Defeat::restrained);  // OutcomeOf now
    bool filled = false;      // the one fill done
    float gauge = 0, max = 0;  // +0x1F8, +0x1E8
    bool decays = false;      // +0x6D4 != 0: its full gauge decays (the game's own untie)
};
// wait: nothing this tick; fill: the one fill (raise to the maximum; nothing written when full already); top_up: kept full (a type
// that decays, within the keep); over: the keep is over (the game's own decay from now); untied: the game untied it (a comrade,
// a script) or another outcome came: dropped; lost: no longer that MULE, or no longer this game's.
enum class TieDo : std::uint8_t { wait = 0, fill = 1, top_up = 2, over = 3, untied = 4, lost = 5 };
inline const char* TieDoText(TieDo d) noexcept {
    static const char* const k[6] = {"wait", "filled to the maximum (the strand's own fill)", "kept full", "the keep is over", "untied in the game",
                                     "no longer that MULE here, or no longer this game's"};
    return k[static_cast<unsigned>(d) < 6 ? static_cast<unsigned>(d) : 0];
}
inline TieDo TieKeep(const TieKeepIn& t) noexcept {
    if (!t.same || !t.owned) return TieDo::lost;
    if (t.defeat != static_cast<std::uint8_t>(Defeat::restrained)) return TieDo::untied;
    if (!t.comp || !TieGaugeOk(t.gauge, t.max)) return TieDo::wait;  // unrealized: the actor keeps its own copy of the gauge
    if (!t.filled) return TieDo::fill;
    if (t.age_ms >= t.keep_ms) return TieDo::over;
    if (t.decays && t.gauge < t.max) return TieDo::top_up;
    return TieDo::wait;
}

// ==================================================================================================================== round 45 G100
// Round 45 (M11 G100; docs/enemy-sync.md 36). A knocked-out, asleep or tied MULE the host's Sam carries: the host's 2 Hz walk sends
// it as a CORPSE entry flagged kCorpseDown (only to a guest whose scene CAPS say kCap2EnemyCarry): carried while his Sam carries it,
// lying where he put it down, unloaded, gone, alive again (up: forget it). A record starts only when his Sam carries it. Her mirror
// of it is hidden (kept frozen) while carried and shown again at the drop (his frames place it there). Her own pick-up of a mirror
// of a host-owned MULE (her Sam's parent chain reaches it) is refused: hidden here, kept frozen, one native info-log line.
struct DownCarryHostIn {
    bool listed = true;     // still that in-use enemy in his walk
    bool down = false;      // faint, sleep, restrained or another down (not dead: a dead one is a corpse)
    bool realized = true;
    bool carried = false;   // its entity's parent chain reaches his Sam
};
inline constexpr CorpseState HostDownCarryState(const DownCarryHostIn& c) noexcept {
    return !c.listed     ? CorpseState::gone
           : !c.down     ? CorpseState::none
           : !c.realized ? CorpseState::unloaded
           : c.carried   ? CorpseState::carried
                         : CorpseState::lying;
}
// The host keeps a record of a down MULE once his Sam carries it (known: a record exists).
inline constexpr bool HostDownTrack(bool known, bool down, bool carried) noexcept { return known || (down && carried); }
enum class CarryAct : std::uint8_t { usual = 0, hide = 1 };
struct DownCarryIn {
    bool on = false;          // enemy_carry here and the host sends them (CAPS kCap2EnemyCarry)
    bool down = false;        // her OUTCOME table: the host's copy is down, not dead
    bool have_rec = false;    // a fresh kCorpseDown record for it
    CorpseState state = CorpseState::none;
    LeaseVerdict lease = LeaseVerdict::keep;
};
inline CarryAct DownCarryLease(const DownCarryIn& c) noexcept {
    if (!c.on || !c.down || !c.have_rec || c.state != CorpseState::carried) return CarryAct::usual;
    switch (c.lease) {
        case LeaseVerdict::none:
        case LeaseVerdict::hold:
        case LeaseVerdict::forget_taken:
        case LeaseVerdict::release_off:
        case LeaseVerdict::release_unrealized:
        case LeaseVerdict::release_vehicle:
        case LeaseVerdict::seated:
        case LeaseVerdict::seat_exit:
        case LeaseVerdict::release_range: return CarryAct::usual;
        default: return CarryAct::hide;
    }
}
inline constexpr bool HerPickUpGuard(bool on, bool frozen_host_owned, bool carried_by_her) noexcept { return on && frozen_host_owned && carried_by_her; }
inline constexpr const char* kHerPickUpText = "Co-op: this MULE is the host's; it can't be carried here";

// ---------------------------------------------------------------- round 23 B: the mirrors (design 7.2; docs/enemy-sync.md 14.8)
// Diagnostics (log only): the 5 s "mirror worst" line while the window's error p95 is above 5 m, one full line the first time an id's
// error is above 20 m, and the 30 s "mirror error" summary.
inline constexpr double kMirrorWorstP95M = 5.0, kMirrorFirstFullM = 20.0, kMirrorSummaryMs = 30000.0;
inline constexpr bool MirrorWorstDue(double p95_m) noexcept { return p95_m > kMirrorWorstP95M; }
inline constexpr bool MirrorFirstFull(double err_m, bool logged_before) noexcept { return !logged_before && err_m > kMirrorFirstFullM; }
// The not-holding rule (enemy_mirror_hold_check): a mirror whose error is still above 10 m after 3 teleports within 2 s does not
// hold its owner's place. It is given back and hidden here (M0's hide: never a statue), retried every 5 s; its shots are still
// replayed from the owner's place.
inline constexpr double kNotHoldErrM = 10.0, kNotHoldWindowMs = 2000.0, kNotHoldRetryMs = 5000.0;
inline constexpr unsigned kNotHoldTeleports = 3;
// One mirror's newest teleports (a ring of 3, the driver's own; the entry's teleport is not counted).
struct TeleportRing {
    double t[kNotHoldTeleports] = {-1e18, -1e18, -1e18};
    unsigned head = 0;
    void Note(double now) noexcept {
        t[head] = now;
        head = (head + 1) % kNotHoldTeleports;
    }
    // teleports at or before `now` and at most `window_ms` old
    unsigned Within(double now, double window_ms) const noexcept {
        unsigned n = 0;
        for (const double x : t)
            if (x > -1e17 && x <= now && now - x <= window_ms) ++n;
        return n;
    }
    void Reset() noexcept {
        for (double& x : t) x = -1e18;
        head = 0;
    }
};
// `err_m`: the error measured this tick before the drive writes (so it is the place after the earlier teleports).
inline constexpr bool NotHolding(bool on, double err_m, unsigned teleports_2s) noexcept {
    return on && err_m > kNotHoldErrM && teleports_2s >= kNotHoldTeleports;
}
// A copy hidden as not holding is shown again (and may be mirrored again) once it has been hidden this long.
inline constexpr bool NotHoldRetry(double hidden_ms) noexcept { return hidden_ms >= kNotHoldRetryMs; }
// The in-vehicle test (enemy_mirror_vehicle), every 1 s on both sides for every lease (not only at entry). Two tests, the first
// that fires is logged: the entity's parent chain (+0x70, up to 4 levels, a vehicle class), else the MULE actor's ride fields:
// +0xE20 the vehicle actor id and +0x3C0 the seat, written by the ride action FUN_142B51E70 (0x142B52075 / 0x142B51F69) and set to
// none by the actor's constructor (0x1FFFFF from 0x144AF1150 / -1). [U] whether getting out clears them (probe P6).
inline constexpr double kVehicleCheckMs = 1000.0;
inline constexpr std::uint32_t kVehicleIdNone = 0x1FFFFF;
// Round 23 D (docs/enemy-sync.md 14.10): a third test, `driver`: the shared vehicles' truck rules (vehicle_truck_rules.hpp) name the
// MULE as a vehicle's driver (unit +0x158, entity +0x8B0) in this game (vehicle_mule_hold).
enum class VehTest : std::uint8_t { none = 0, parent = 1, ride = 2, driver = 3 };
inline const char* VehTestText(VehTest t) noexcept {
    return t == VehTest::parent ? "the parent chain +0x70" : t == VehTest::ride ? "the actor's +0xE20 / +0x3C0" : t == VehTest::driver ? "a truck's driver seat (unit +0x158)" : "none";
}
inline constexpr bool SeatedByRide(std::uint32_t e20, std::int32_t seat) noexcept {
    return (e20 & kVehicleIdNone) != kVehicleIdNone && (e20 & kVehicleIdNone) != 0 && seat >= 0 && seat < 16;
}
inline constexpr VehTest VehicleTest(bool parent_chain, bool ride_ok, std::uint32_t e20, std::int32_t seat, bool truck_driver = false) noexcept {
    return parent_chain ? VehTest::parent : ride_ok && SeatedByRide(e20, seat) ? VehTest::ride : truck_driver ? VehTest::driver : VehTest::none;
}
// Which side's copy is in a vehicle (the release line).
inline const char* VehicleSideText(bool here, bool owner) noexcept {
    return here && owner ? "both copies" : here ? "our copy" : owner ? "the owner's copy" : "neither";
}

// ---------------------------------------------------------------- round 23 C: the other player down (design 7.3 with critique R7,
// B2, B3; docs/enemy-sync.md 14.9; session.ini enemy_down_hold, enemy_down_hold_radius)
// "Down" is death or the Seam only: the game state's GameOver (bit 13) or KnotSpace (bit 9: death, repatriation, limbo). Never a
// faint (bit 14) or a stagger: MULEs knock Sam down to steal his cargo, and that must not change anything. Each game sends its own
// player's code in its SEH1 beacon (byte 22; only to a partner whose parts carry kPartRestrain, a round-23 build: an older decoder
// refuses a non-zero byte 22 and the whole beacon with it). 3 / 4 are the hidden-run fakes (enemy_sync 9).
// Round 38 (M4 G35): 5 the faint (bit 14), a notice only: never a hold (DownHolds), and sent only to a partner whose scene
// HELLO has kCapFaint (a round-38 G35 build: an older decoder's kBeaconDownMax is 4). Not 3 as the roadmap's first sketch said:
// 3 / 4 were taken by the test fakes.
enum class PlayerDown : std::uint8_t { none = 0, dead = 1, knot = 2, test_down = 3, test_limbo = 4, faint = 5 };
inline constexpr std::uint8_t kPlayerDownMax = 5;
inline constexpr std::uint64_t kGsKnotSpace = 1ull << 9, kGsGameOver = 1ull << 13, kGsFaint = 1ull << 14;
// Round 38 (M4 G37): PlayerDied (bit 42) counts as down too, sent as the Knot Space code (2: old peers know it). A real death
// sets bit 42 at once and Knot Space only ~4 s later, and in that same tick the host's game hides or puts to sleep his enemies:
// with Knot Space alone the guest's mirrors were released as "hidden or asleep on the host" before the beacon's code came, so
// the hold held 0 (run 20261204-025829). With bit 42 the hold is in force before the hide.
inline constexpr std::uint64_t kGsPlayerDied = 1ull << 42;
inline constexpr std::uint8_t DownOfState(std::uint64_t flags) noexcept {
    return (flags & kGsGameOver)                     ? static_cast<std::uint8_t>(PlayerDown::dead)
           : (flags & (kGsKnotSpace | kGsPlayerDied)) ? static_cast<std::uint8_t>(PlayerDown::knot)
                                                      : std::uint8_t{0};
}
inline const char* PlayerDownText(std::uint8_t d) noexcept {
    switch (d) {
        case 0: return "up";
        case 1: return "death: game over";
        case 2: return "KnotSpace: death, repatriation or limbo";
        case 3: return "test: down";
        case 4: return "test: limbo";
        case 5: return "faint: knocked out (no hold)";
    }
    return "?";
}
// Round 38 (G35): whether a code holds the enemies (the round 23 C rules): every down but the faint.
inline constexpr bool DownHolds(std::uint8_t c) noexcept { return c != 0 && c != static_cast<std::uint8_t>(PlayerDown::faint); }
// The beacon's byte 22: the hold code (latched, or the fake) first; else the faint while this game's Sam is fainted and the
// partner takes it; else 0.
inline constexpr std::uint8_t BeaconDown(std::uint8_t hold, bool fainted, bool peer_takes_faint) noexcept {
    return hold ? hold : fainted && peer_takes_faint ? static_cast<std::uint8_t>(PlayerDown::faint) : std::uint8_t{0};
}
// The sender's latch: down at once (a change of reason too); back only after 1 s of not down (the Seam's own cutscene and load steps
// may flicker the flags).
inline constexpr double kDownClearMs = 1000.0;
struct DownLatch {
    std::uint8_t code = 0;
    double clear_since = -1;
    std::uint8_t Step(std::uint8_t raw, double now) noexcept {
        if (raw) {
            code = raw, clear_since = -1;
        } else if (code) {
            if (clear_since < 0) clear_since = now;
            if (now - clear_since >= kDownClearMs) code = 0, clear_since = -1;
        }
        return code;
    }
    void Reset() noexcept { code = 0, clear_since = -1; }
};
// The receiver's change of the partner's code: 0 none, 1 went down, 2 back up, 3 still down, another reason.
enum class DownChange : std::uint8_t { none = 0, down = 1, back = 2, reason = 3 };
inline constexpr DownChange DownStep(std::uint8_t was, std::uint8_t now) noexcept {
    return was == now ? DownChange::none : !was ? DownChange::down : !now ? DownChange::back : DownChange::reason;
}
// The partner's code this tick (round 23 review): the enemy_sync 9 fake when set (-1 none); else its beacon's byte; with no beacon
// (none yet, or none for 20 s) the code in force is kept: a missing beacon is "unknown", never "back" (the hold ends on a world or
// link change, the role, the switch or a fault instead).
inline constexpr std::uint8_t PeerDownNow(int fake, bool have_peer, std::uint8_t beacon_down, std::uint8_t was) noexcept {
    return fake >= 0 ? static_cast<std::uint8_t>(fake) : have_peer ? beacon_down : was;
}
// The guest's mirrors when sync is off or her Sam is not there while the host's Sam is down (round 23 review): every frozen copy is
// kept frozen as it is (held, or hidden by the hold), never given back alive, instead of the usual "every mirror released". The
// usual release runs once he is back (the hold resumed first), or at a world / link change, the switch or a fault.
inline constexpr bool DownKeepsOff(bool hold_on, std::uint8_t peer_down, bool guest) noexcept { return hold_on && peer_down != 0 && guest; }
// The guest's "not holding" copies (14.8: given back hidden and asleep) are shown and woken again by the 5 s retry, or by sync off,
// only while the host's Sam is not down (review): shown while he is down, the entry would refuse it (owner_down) and leave a live,
// unmirrored MULE beside her. The final unhides (the switch off, a fault, a link change, no guest role) always run.
inline constexpr bool NotHoldUnhideNow(bool final_unhide, bool down_on) noexcept { return final_unhide || !down_on; }
// While either player is down, no ownership changes between the two games (no take, no back, no forced back): the copies of the
// down player's fights stay frozen, held or hidden by DownHold (critique R7c: no OWN hand-over for this case, the reload after a
// death throws it away). Off (enemy_down_hold=0): the old rules.
inline constexpr bool DownFreezesOwnership(bool on, bool ours_down, bool partner_down) noexcept { return on && (ours_down || partner_down); }
// One frozen copy (a guest's mirror of a host-owned enemy, or the host's follower of a guest-owned one) while the player whose game
// owns it is down:
//   near our player (within enemy_down_hold_radius; an unknown distance counts as near):
//     shown with the owner's pose before (posed), or hidden by our own game already (the Seam hid it here: never touched) -> hold:
//       frozen in its last pose, nothing written (no place, no pose, no hide), until that player is back;
//     never posed -> hide (kept frozen, hidden here; shown again when that player is back);
//   far: down (faint, sleep, restrained, dead) -> hide (never given back alive: it would stand up); standing -> usual (M0's
//     release, as before: far from us).
struct DownIn {
    bool posed = false;          // it has had the owner's pose here (a slot now, or one before)
    bool hidden_here = false;    // our own game hides or sleeps it (actor +0x88 & 3, not by us)
    std::uint8_t defeat = 0;     // its last known outcome (erules::Defeat)
    double dist_m = -1;          // our copy's place to our player (-1 unknown)
    double radius_m = 120.0;     // enemy_down_hold_radius
};
enum class DownAct : std::uint8_t { usual = 0, hold = 1, hide = 2 };
inline constexpr DownAct DownHold(const DownIn& d) noexcept {
    const bool is_near = d.dist_m < 0 || d.dist_m <= d.radius_m;  // (not `near`: a Windows macro)
    if (is_near) return d.posed || d.hidden_here ? DownAct::hold : DownAct::hide;
    return DownDefeat(d.defeat) ? DownAct::hide : DownAct::usual;
}
// The lease verdicts the hold overrides (the guest's mirrors): keeping and every release the owner's side or the distance causes. Not
// overridden: our own copy taken by a game sequence or unloaded here, the switch / the link / the world (a reset), a vehicle, our
// own cutscene's hold.
inline constexpr bool DownOverrides(LeaseVerdict v) noexcept {
    return v == LeaseVerdict::keep || v == LeaseVerdict::release_silence || v == LeaseVerdict::release_host_unrealized ||
           v == LeaseVerdict::release_host_hidden || v == LeaseVerdict::release_host_far || v == LeaseVerdict::release_range;
}
inline constexpr DownAct DownLease(bool on, bool partner_down, LeaseVerdict v, const DownIn& d) noexcept {
    return on && partner_down && DownOverrides(v) ? DownHold(d) : DownAct::usual;
}
inline const char* DownActText(DownAct a) noexcept { return a == DownAct::hold ? "held" : a == DownAct::hide ? "hidden" : "usual"; }

// ---------------------------------------------------------------- round 25 R1: the single-take rule (enemy_single_rule, host)
// docs/enemy-sync.md 14.18 (design section 5). Asked when the host would hand ONE MULE to the guest:
//   RULE-W (walk): a single is allowed only when her CP phase is <= 3 (unknown: not counted) AND no other member of that camp was
//     hers earlier in this world (a frozen copy now); otherwise the WHOLE camp switches, or nothing when a camp take is not allowed.
//   RULE-B (behind): it switches only while it already faces her in the old game: her Sam within 60 deg of its facing, <= 25 m, and
//     the host copy alerted; else it stays with its owner (re-checked at the 2 Hz walk).
// Off (rule_on false): always single (the round-24 behaviour).
enum class SingleVerdict : std::uint8_t { single, camp, hold_walk, hold_behind };
inline constexpr double kSingleFaceDeg = 60.0, kSingleFaceM = 25.0;
struct SingleIn {
    bool rule_on = false;
    int cp_phase = -1;          // her CP's phase (-1 unknown)
    int earlier_hers = 0;       // other members of the camp that were hers earlier in this world
    bool camp_allowed = false;  // a whole-camp take is possible now
    double off_deg = -1;        // her Sam off the host copy's facing (-1 unknown)
    double dist_m = -1;         // her Sam from the host copy (-1 unknown)
    bool alerted = false;       // the host copy's phase >= 4
};
inline SingleVerdict SingleRule(const SingleIn& s) noexcept {
    if (!s.rule_on) return SingleVerdict::single;
    if (s.cp_phase > 3 || s.earlier_hers > 0) return s.camp_allowed ? SingleVerdict::camp : SingleVerdict::hold_walk;
    if (s.off_deg < 0 || s.off_deg > kSingleFaceDeg || s.dist_m < 0 || s.dist_m > kSingleFaceM || !s.alerted) return SingleVerdict::hold_behind;
    return SingleVerdict::single;
}
inline const char* SingleVerdictText(SingleVerdict v) noexcept {
    switch (v) {
        case SingleVerdict::single: return "single";
        case SingleVerdict::camp: return "camp";
        case SingleVerdict::hold_walk: return "RULE-W";
        case SingleVerdict::hold_behind: return "RULE-B";
    }
    return "?";
}

// ==================================================================================================================== round 45
// ---------------------------------------------------------------- M11 G92: what kind of hit of hers on a mirror (the logs; the ram's
// dedupe). Attack ids from the game's attack enum (its names next to "BaggageThrow" 0x106 at 0x143D96068, Ghidra): 0x104
// BaggageAttack, 0x105 BaggageAttackBig, 0x106 BaggageThrow (a swung or thrown case), 0x10B PlayerTackle, 0x117..0x119
// PlayerComboA_0..2 (pad X: her punch lands as 0x117 with a new context serial per punch, about 230 ms after the press; run
// 20261206-010032: 10 of 20 presses at 0.8 m from a frozen mirror, serials 0x245, 0x247 ..), 0x11D PlayerSliding, 0x11E
// PlayerLowKick, 0x11F, 0x124..0x129 (her other strikes, as boss_share's allow-list), 0x157 VehicleTackle, 0x158
// VehicleTacklePlayer (a vehicle's ram). NOT melee: 0x15E Push, her body against the mirror's (one long-lived context, serial 0x5
// in every run; it fires the frame enemy_look puts her 0.8 m into the mirror, before any press, and every ~300 ms while she stands
// in contact). Review fix: round 45 had called it her pad X shove; it is body contact, see PushRelayed below. A MULE's push is the
// same id (enemy_phit's relay, the other way).
enum class HitSource : std::uint8_t { bullet, melee, ram, cargo, other };
inline constexpr bool CargoAttack(std::uint16_t a) noexcept { return a >= 0x104 && a <= 0x106; }
inline constexpr bool MeleeAttack(std::uint16_t a) noexcept {
    return a == 0x10B || (a >= 0x117 && a <= 0x119) || (a >= 0x11D && a <= 0x11F) || (a >= 0x124 && a <= 0x129);
}
// Her push 0x15E on a mirror (G92 review fixes): her body against the mirror, never a HIT (the host's MULE is not hurt or shoved
// by her walking into it or standing against it). Review 2: not even in her punch's frame: the same-frame push is the same
// long-lived contact context (serial 0x5, run 20261206-032042) and her punch's own MeleeAttack HIT already carries the strike.
inline constexpr std::uint16_t kAttackPush = 0x15E;
inline constexpr bool PushAttack(std::uint16_t a) noexcept { return a == kAttackPush; }
inline constexpr bool RamAttack(std::uint16_t a) noexcept { return a == 0x157 || a == 0x158; }
// bullet: the hit came inside a bullet's damage (shot_sync's mark); our_vehicle: the attacker is the vehicle she drives
inline constexpr HitSource HitSourceOf(std::uint16_t attack, bool bullet, bool our_vehicle) noexcept {
    return bullet ? HitSource::bullet
                  : RamAttack(attack) || our_vehicle ? HitSource::ram
                  : CargoAttack(attack)              ? HitSource::cargo
                  : MeleeAttack(attack)              ? HitSource::melee
                                                     : HitSource::other;
}
inline constexpr const char* HitSourceText(HitSource s) noexcept {
    return s == HitSource::bullet ? "a round" : s == HitSource::melee ? "melee" : s == HitSource::ram ? "a vehicle ram" : s == HitSource::cargo ? "cargo" : "other";
}
// A case she swung or threw (0x104..0x106) whose context names no attacker of hers (the attacker is the case itself; the context's
// P+0x20 not her player id): still hers when the attacker is a cargo entity (its class a baggage) and her Sam is within
// kThrownOursM of the mirror. In her world nobody else throws cargo at the host's enemies (her MULEs are mirrors or hers).
inline constexpr double kThrownOursM = 40.0;
inline constexpr bool ThrownOurs(std::uint16_t attack, bool attacker_is_cargo, double sam_dist_m) noexcept {
    return CargoAttack(attack) && attacker_is_cargo && sam_dist_m >= 0 && sam_dist_m <= kThrownOursM;
}
// A ram is many contacts (the vehicle's capsule and sphere over several frames, each a new context serial): ONE HIT per mirror
// per kRamDedupeMs (a sliding window: a repeat moves it on), so a ram on a frozen mirror is applied once on the host, never twice.
inline constexpr double kRamDedupeMs = 800.0;
struct RamDedupe {
    static constexpr unsigned kN = 16;
    std::uint32_t id[kN] = {};
    double at[kN] = {};
    // true: send it (and remember it); false: the same ram
    bool Take(std::uint32_t key, double now_ms) noexcept {
        int empty = -1;
        unsigned oldest = 0;
        for (unsigned i = 0; i < kN; ++i) {
            if (id[i] == key && key) {
                const bool repeat = now_ms >= at[i] && now_ms - at[i] < kRamDedupeMs;
                at[i] = now_ms;
                return !repeat;
            }
            if (!id[i]) {
                if (empty < 0) empty = static_cast<int>(i);
            } else if (at[i] < at[oldest] || !id[oldest]) {
                oldest = i;
            }
        }
        const unsigned s = empty >= 0 ? static_cast<unsigned>(empty) : oldest;
        id[s] = key, at[s] = now_ms;
        return true;
    }
    void Reset() noexcept { *this = RamDedupe{}; }
};

// ---------------------------------------------------------------- M11 G97: hit feedback on her mirrors
// The host's MULE reacts to her applied HIT with its own native hit reaction (stagger, flinch, fall); her mirror shows it only
// through his SEP1 frames, and only the nearest enemy_pose_count are posed. A MULE she hit in the last kHitPoseMs is ranked ahead
// of the others (behind a seated V3 occupant) so the one she shoots is posed while she fights it (the count itself is unchanged).
inline constexpr double kHitPoseMs = 5000.0;  // (kPoseHitRankM: the pose slots, above)
inline constexpr bool HitPoseBoost(bool key, double last_hit_ms, double now_ms) noexcept {
    return key && last_hit_ms > -1e17 && now_ms >= last_hit_ms && now_ms - last_hit_ms <= kHitPoseMs;
}
// Her side: one "hit feedback played" per mirror per kFeedbackGapMs (a burst's HITRES come 10 a second).
inline constexpr double kFeedbackGapMs = 1000.0;
inline constexpr bool FeedbackDue(bool key, std::uint8_t result, bool restrain, double last_ms, double now_ms) noexcept {
    return key && result == 0 && !restrain && (last_ms < -1e17 || now_ms < last_ms || now_ms - last_ms >= kFeedbackGapMs);
}

// ---------------------------------------------------------------- round 49 (r12-health): shared MULE vitals (VITALS, SCB1 type 16)
// The game that runs a MULE (the host for his, the guest for the ones she owns) is its vitals' owner. Its health (+0x1EC), stamina
// (+0x1F0) and sleep gauge (+0x1F4) go to the partner, who writes them into its frozen copy's own DSMuleDamageComponent, so a camp
// handed over in either direction keeps its damage and both games' copies read alike. Index 0 health, 1 stamina, 2 sleep.
inline constexpr float kVitalsStep = 5.0f;         // a change this big is sent (stamina regenerates in small steps)
inline constexpr double kVitalsGapMs = 200.0;      // at most 5 a second per enemy
inline constexpr double kVitalsRefreshMs = 2000.0; // while any value is off its rest (below full, or a sleep gauge up), again every 2 s
inline constexpr double kVitalsKeepMs = 30000.0;   // a received entry older than this is not written
inline constexpr float kVitalsFloor = 1.0f;        // health / stamina never written below this: a down stays the OUTCOME's
inline constexpr float kVitalsTolerance = 0.5f;    // the copy within this of the owner's value: nothing written
struct VitalsSent {
    bool have = false;
    float v[3] = {0, 0, 0};
    double ms = -1e18;
};
// The rest state: health and stamina at their maxima (when known: a max <= 0 is unknown and counts as at rest), the sleep gauge 0.
inline bool VitalsAtRest(const float (&now)[3], const float (&max)[3]) noexcept {
    return (!(max[0] > 0) || now[0] >= max[0] - kVitalsTolerance) && (!(max[1] > 0) || now[1] >= max[1] - kVitalsTolerance) && now[2] <= kVitalsTolerance;
}
// The owner's send decision for one MULE: never sent and off its rest (a copy at rest needs nothing); a step of kVitalsStep or
// more since the last send, or back at rest from a sent value off it (the last regenerating steps), at most every kVitalsGapMs; off
// its rest, again every kVitalsRefreshMs (a copy that came in late, a follow-load). Non-finite values are never sent.
inline bool VitalsSendDue(const VitalsSent& s, const float (&now)[3], const float (&max)[3], double now_ms) noexcept {
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(now[k])) return false;
    const bool rest = VitalsAtRest(now, max);
    if (!s.have) return !rest;
    const double since = now_ms - s.ms;
    if (since < kVitalsGapMs && since >= 0) return false;
    bool step = false, moved = false;
    for (int k = 0; k < 3; ++k) {
        const float d = std::fabs(now[k] - s.v[k]);
        step = step || d >= kVitalsStep;
        moved = moved || d > kVitalsTolerance;
    }
    if (step) return true;
    if (rest) return moved;  // back at rest: once with the exact values
    return since >= kVitalsRefreshMs || since < 0;
}
inline void VitalsNoteSent(VitalsSent& s, const float (&now)[3], double now_ms) noexcept {
    s.have = true, s.ms = now_ms;
    for (int k = 0; k < 3; ++k) s.v[k] = now[k];
}
// The copy's write: which fields (bit k) and the clamped values. Health and stamina within [kVitalsFloor, their max] (max unknown:
// no upper clamp), the sleep gauge within [0, its max - 1] (max unknown: never written: a full gauge is a sleep). A field already
// within kVitalsTolerance of the clamped value is left alone; a non-finite input is never written.
struct VitalsWrite {
    unsigned mask = 0;
    float v[3] = {0, 0, 0};
};
inline VitalsWrite VitalsWriteFor(const float (&copy)[3], const float (&want)[3], const float (&max)[3]) noexcept {
    VitalsWrite w;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(want[k]) || !std::isfinite(copy[k])) continue;
        float t = want[k];
        if (k < 2) {
            if (t < kVitalsFloor) t = kVitalsFloor;
            if (max[k] > kVitalsFloor && t > max[k]) t = max[k];
        } else {
            if (!(max[2] > 1.0f)) continue;
            if (t < 0) t = 0;
            if (t > max[2] - 1.0f) t = max[2] - 1.0f;
        }
        if (std::fabs(copy[k] - t) <= kVitalsTolerance) continue;
        w.mask |= 1u << k;
        w.v[k] = t;
    }
    return w;
}

}  // namespace st::erules
