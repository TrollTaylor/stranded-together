// Friendly fire (docs/coop-session.md "Friendly fire"): the pure rules. No I/O, no game memory; tests/ff_rules_tests.cpp.
//
// One session rule, the HOST's: the launcher's "Friendly fire" checkbox (Play > Host, the Local test card; default off) writes
// friendly_fire=1 into the host's session.ini only. Both games say in CAPS3 that they know the rule (kCap3FriendlyFireRule); the
// host adds kCap3FriendlyFireOn when its key is 1. The guest's game follows the host's bits and ignores any key of its own. Off
// until the partner's CAPS3 came (an older build: never on), off with no partner (echo, solo).
//
// With the rule on, each game decides for its own Sam (the victim's game): the partner's replayed bullets (shot_sync's policy,
// erules::ReplayPolicy kind 1) and, with ff_melee, the partner's FHIT (a melee strike, tackle, swung / thrown case or grenade
// blast the attacker's game caught on our partner body there) hurt our Sam with the game's full damage.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "scene_rules.hpp"

namespace st::ffrules {

enum class Side : std::uint8_t { none = 0, host = 1, guest = 2 };

// The CAPS3 bits this game sends: the Rule bit from both players, the On bit from a host whose key is 1.
inline std::uint32_t Caps3Bits(Side side, bool cfg_ff) noexcept {
    if (side == Side::none) return 0;
    return scenerules::kCap3FriendlyFireRule | (side == Side::host && cfg_ff ? scenerules::kCap3FriendlyFireOn : 0u);
}

// The effective rule. Host: its own key, once the guest's CAPS3 say she knows the rule. Guest: the host's On bit (her own key
// does not count). Before the partner's CAPS3, without the Rule bit, or with no partner: off.
inline bool Effective(Side side, bool cfg_ff, bool peer_caps3_seen, std::uint32_t peer_caps3) noexcept {
    if (side == Side::none || !peer_caps3_seen || (peer_caps3 & scenerules::kCap3FriendlyFireRule) == 0) return false;
    if (side == Side::host) return cfg_ff;
    return (peer_caps3 & scenerules::kCap3FriendlyFireOn) != 0;
}

// shots_friendly_fire (the old per-game key) is only a developer override now: it counts with dev_tools=1 or in a hidden run, so a
// stale hand-edited ini cannot turn on one-sided friendly fire.
inline bool ShotsDevOverride(bool shots_friendly_fire, bool dev_tools, bool hidden_run) noexcept {
    return shots_friendly_fire && (dev_tools || hidden_run);
}

// ---------------------------------------------------------------- FHIT (SCN1 type 22, 32 B)
// The attacker's game caught its own Sam's strike on the partner body (OnHit) and tells the victim's game; the victim applies it to
// its own Sam. Layout after the 8 B SCN1 header: u16 attack, u8 kind (FhitKind), u8 flags (bit 0 lethal), u32 serial (the
// attacker's, per hit), f32 amount (the DamageInfo's, -1 unknown), f32 x, y, z (the strike's point in the attacker's world, which
// is the victim's: both play the host's world).
using scenerules::kScnFhit;
using scenerules::kScnFhitSize;
enum class FhitKind : std::uint8_t { none = 0, melee = 1, tackle = 2, cargo = 3, blast = 4 };
inline constexpr std::uint8_t kFhitKindMax = 4;
inline constexpr std::uint8_t kFhitLethal = 1, kFhitFlagsKnown = 1;
struct FhitMsg {
    std::uint16_t attack = 0;
    FhitKind kind = FhitKind::none;
    std::uint8_t flags = 0;
    std::uint32_t serial = 0;
    float amount = -1.0f;
    float pos[3] = {};
};

// The player attacks the relay carries (enemy_rules' lists: PlayerTackle 0x10B, the punch combo 0x117-0x119, sliding / low kick
// 0x11D-0x11F, the kicks and strikes 0x124-0x129, the cases 0x104-0x106; grenade blasts by throwrules). Push 0x15E (body contact)
// and AimTarget 0x180 never.
inline FhitKind KindOfAttack(std::uint16_t attack, bool blast) noexcept {
    if (blast) return FhitKind::blast;
    if (attack == 0x10B) return FhitKind::tackle;
    if ((attack >= 0x117 && attack <= 0x119) || (attack >= 0x11D && attack <= 0x11F) || (attack >= 0x124 && attack <= 0x129)) return FhitKind::melee;
    if (attack >= 0x104 && attack <= 0x106) return FhitKind::cargo;
    return FhitKind::none;
}
inline const char* KindName(FhitKind k) noexcept {
    switch (k) {
        case FhitKind::melee: return "melee";
        case FhitKind::tackle: return "tackle";
        case FhitKind::cargo: return "cargo";
        case FhitKind::blast: return "blast";
        default: return "none";
    }
}

namespace detail {
using scenerules::detail::G16;
using scenerules::detail::G32;
using scenerules::detail::P16;
using scenerules::detail::P32;
inline void PF(std::uint8_t* o, std::size_t& at, float f) {
    std::uint32_t v = 0;
    std::memcpy(&v, &f, 4);
    P32(o, at, v);
}
inline float GF(const std::uint8_t* d, std::size_t& at) {
    const std::uint32_t v = G32(d, at);
    float f = 0;
    std::memcpy(&f, &v, 4);
    return f;
}
inline bool Finite(float f) { return f == f && f > -1e7f && f < 1e7f; }
}  // namespace detail

inline std::size_t EncodeFhit(std::uint16_t seq, const FhitMsg& m, std::uint8_t* out, std::size_t cap) {
    if (!out || cap < kScnFhitSize || m.kind == FhitKind::none || static_cast<std::uint8_t>(m.kind) > kFhitKindMax || (m.flags & ~kFhitFlagsKnown)) return 0;
    std::size_t at = scenerules::detail::Head(out, kScnFhit, seq);
    detail::P16(out, at, m.attack);
    out[at++] = static_cast<std::uint8_t>(m.kind);
    out[at++] = m.flags;
    detail::P32(out, at, m.serial);
    detail::PF(out, at, m.amount);
    for (float p : m.pos) detail::PF(out, at, p);
    return at;
}
inline bool DecodeFhit(const std::uint8_t* d, std::size_t size, FhitMsg& m) {
    scenerules::ScnHeader h;
    if (!scenerules::DecodeScnHeader(d, size, h) || h.type != kScnFhit) return false;
    std::size_t at = scenerules::kScnHeader;
    FhitMsg r;
    r.attack = detail::G16(d, at);
    const std::uint8_t kind = d[at++];
    r.flags = d[at++];
    r.serial = detail::G32(d, at);
    r.amount = detail::GF(d, at);
    for (float& p : r.pos) p = detail::GF(d, at);
    if (kind == 0 || kind > kFhitKindMax || (r.flags & ~kFhitFlagsKnown)) return false;
    if (!detail::Finite(r.amount) || !detail::Finite(r.pos[0]) || !detail::Finite(r.pos[1]) || !detail::Finite(r.pos[2])) return false;
    r.kind = static_cast<FhitKind>(kind);
    m = r;
    return true;
}

// ---------------------------------------------------------------- the attacker's send limiter (PHIT's rule)
// One FHIT per attack within kSameAttackMs (a strike's frames each reach OnHit), at most kMaxPerSecond in any 1 s window.
inline constexpr double kSameAttackMs = 300.0;
inline constexpr unsigned kMaxPerSecond = 3;
struct SendLimiter {
    std::uint16_t last_attack = 0;
    double last_ms = -1e18;
    double window[kMaxPerSecond] = {-1e18, -1e18, -1e18};
    unsigned next = 0;
};
inline bool LimiterAllows(SendLimiter& l, std::uint16_t attack, double now_ms) noexcept {
    if (attack == l.last_attack && now_ms - l.last_ms < kSameAttackMs) return false;
    if (now_ms - l.window[l.next] < 1000.0) return false;  // the oldest of the last 3 is within 1 s
    l.window[l.next] = now_ms;
    l.next = (l.next + 1) % kMaxPerSecond;
    l.last_attack = attack;
    l.last_ms = now_ms;
    return true;
}

// ---------------------------------------------------------------- the victim's repeat check
// The last kRecent FHIT serials applied here. The attacker numbers its FHITs per process (from 1), so a new link session
// (the partner's game restarted and joined again) starts a clean window: Clear in OnNewLink (review fix: a kept window refused
// a restarted partner's first strikes as repeats).
inline constexpr unsigned kRecent = 16;
struct RecentSerials {
    std::uint32_t s[kRecent] = {};
    unsigned at = 0;
    // True: a repeat (refused). Else remembered. Serial 0 is never a repeat.
    bool Repeat(std::uint32_t serial) noexcept {
        for (std::uint32_t x : s)
            if (x == serial && serial != 0) return true;
        s[at++ % kRecent] = serial;
        return false;
    }
    void Clear() noexcept { *this = RecentSerials{}; }
};

// ---------------------------------------------------------------- the victim's gate
// Applied to our own Sam unless: the rule is off here; she moved more than kDodgeM since the attacker's game saw the strike (our Sam
// is that far from the strike's point: the hit came too late); our Sam is down, in a vehicle, carried as a passenger, in a cutscene
// or a load; or the serial repeats one already applied.
inline constexpr double kDodgeM = 4.0;
enum class FhitGate : std::uint8_t { apply, rule_off, dodged, down, vehicle, passenger, busy, repeat, no_sam };
struct FhitGateIn {
    bool rule_on = false;
    bool have_sam = false;
    double dist_m = 0;  // our Sam's chest to the strike's point
    bool down = false, vehicle = false, passenger = false, busy = false, repeat = false;
};
inline FhitGate GateFhit(const FhitGateIn& g) noexcept {
    if (!g.rule_on) return FhitGate::rule_off;
    if (!g.have_sam) return FhitGate::no_sam;
    if (g.repeat) return FhitGate::repeat;
    if (g.busy) return FhitGate::busy;
    if (g.passenger) return FhitGate::passenger;
    if (g.vehicle) return FhitGate::vehicle;
    if (g.down) return FhitGate::down;
    if (!(g.dist_m <= kDodgeM)) return FhitGate::dodged;
    return FhitGate::apply;
}
inline const char* GateText(FhitGate g) noexcept {
    switch (g) {
        case FhitGate::apply: return "applied";
        case FhitGate::rule_off: return "friendly fire is off";
        case FhitGate::dodged: return "dodged (our Sam is over 4 m from the strike)";
        case FhitGate::down: return "our Sam is down";
        case FhitGate::vehicle: return "our Sam is in a vehicle";
        case FhitGate::passenger: return "our Sam rides as the passenger (the ride's guard)";
        case FhitGate::busy: return "a cutscene or a load";
        case FhitGate::repeat: return "a repeated serial";
        case FhitGate::no_sam: return "no Sam";
    }
    return "?";
}

}  // namespace st::ffrules
