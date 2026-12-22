// Round 43 (M9 G73, docs/coop-session.md "MULE cargo theft"): a host MULE's grab at the guest steals one of her proxies into his
// MULE post; a MULE of hers that is his frozen mirror is told no when it asks to take a piece. The pure part.
//
// The host (mule_theft.cpp): a MULE's grab engaged at her partner body (enemy_phit's MeleeAttackEventInstance Start detour, the
// grab hook installed on the host for this) or the dev op 'mule_theft 2' asks Decide() here. With one of her proxies carried on
// her Sam (a G69 hold, her proxy not dropped), his piece of it still read where it lies in his world, and a live MULE post of his
// within reach (PickPost: the nearest whose type is a MULE post and whose carrier has the MULE post slot 9 / 0x13), his game moves
// his piece into that post (the game's own locked baggage move, as when a MULE delivers stolen cargo), checks it is there, ends
// the hold ("stolen": no give-back, no revoke) and sends her THEFT (BAG1 type 9, only to a guest whose scene CAPS says
// kCap2MuleTheft): her game deletes her proxy (the game's DeleteBaggage). Her own pack is hers: a grab with no proxy on her steals
// nothing in his world (log only). One line in each game's own info log (native UI).
// Review fix (round 43): the theft is OPT-IN (mule_theft=0 by default, GateOf): it changes the host's real save outside the
// sanctioned effects and needs the user's confirmation; off, a grab at her body changes nothing (log only).
// The guest (mule_theft.cpp): a MULE of hers that is a host-owned frozen mirror is told "no" when it asks whether it may take a
// piece: RefuseTake (r21; its own switch, mule_guard=1 by default: GuardGateOf; her sandbox only, independent of the theft). Which
// byte check a detour needs when this module may already sit on the site: UseSite. Unit-tested in
// tests/mule_theft_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "world_cargo_rules.hpp"

namespace st::mtrules {

namespace W = wcargorules;

// ---------------------------------------------------------------- the game's values (RE'd, round 43)
inline constexpr std::uint8_t kCarSam = 1, kCarMule = 8, kCarMulePost = 9;  // EDSBaggage2CarrierType (store_guard_rules.hpp's)
inline constexpr std::uint8_t kSlotMulePost = 0x13;                         // a MULE post's slot (0x142CE6E40's lookup)
inline constexpr std::uint8_t kCpMulePost = 20;                             // EDSConstructionPointType: cp +0x34 of a MULE post
inline constexpr std::uint32_t kMoverRefused = 3;                           // the core mover's own refusal reason ([0x147BF4950])
inline constexpr double kGrabPostM = 800.0;      // a real grab: his MULE post this near her body (a camp's post; G73)
inline constexpr double kDevPostM = 20000.0;     // the dev op: any live post of his (the proof's seed has no camp beside it)
inline constexpr double kCooldownMs = 15000.0;   // one theft per this (a grab's Start comes once per attack, a combo more)

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save, off_handover, off_guard_switch, off_not_guest };
// The theft (round 43 review fix: OPT-IN, mule_theft=0 by default: moving his piece into his MULE post changes the host's real
// save outside the sanctioned G67 / G69 / G63 effects and the user has not confirmed it). role 1 host, 2 guest. The host steals
// only through the hand-over (her proxies); the guest takes THEFT (and says kCap2MuleTheft) only with mule_theft=1 too.
inline Gate GateOf(int role, bool host_save, bool mule_theft, bool handover_on) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!mule_theft) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    if (role == 1 && !handover_on) return Gate::off_handover;
    return Gate::on;
}
// The guest's MULE guard (her sandbox only; r21: the MULE's question 0x142AA48E0 answered no for a frozen mirror of the host's,
// RefuseTake; no move into a post or by any other MULE is refused), independent of the theft: mule_guard=1 (default) on a host_save=1
// guest. It never touches the host's world.
inline Gate GuardGateOf(int role, bool host_save, bool mule_guard) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (role != 2) return Gate::off_not_guest;
    if (!mule_guard) return Gate::off_guard_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (mule_theft=0, the default: opt-in, needs the user's confirmation)";
        case Gate::off_host_save: return "off (host_save=0: no proxies, no sandbox)";
        case Gate::off_handover: return "off (the hand-over is off: she carries no proxies)";
        case Gate::off_guard_switch: return "off (mule_guard=0)";
        case Gate::off_not_guest: return "off (the host: his MULEs are his own world's)";
    }
    return "?";
}

// ---------------------------------------------------------------- the host's theft decision
enum class Trigger : std::uint8_t { grab = 0, dev };
inline const char* TriggerText(Trigger t) noexcept { return t == Trigger::grab ? "a MULE's grab at her body" : "the dev op (a simulated grab)"; }

// One open hand-over hold, as the host sees it.
struct HoldIn {
    std::uint16_t sid = 0;
    bool carried = false;   // her proxy reported made
    bool dropped = false;   // her last report: the proxy lies on the ground in her world (not on her)
};
// The hold a grab at her body steals from: the first carried one whose proxy is on her (-1: none; her own pack only).
inline int PickHold(const HoldIn* h, unsigned n) noexcept {
    if (!h) return -1;
    for (unsigned i = 0; i < n; ++i)
        if (h[i].sid && h[i].carried && !h[i].dropped) return static_cast<int>(i);
    return -1;
}

// One live construction point, as read.
struct PostIn {
    bool mule_post = false;  // cp +0x34 == kCpMulePost
    bool slot_ok = false;    // its carrier's slot 0x13 read as carrier 9 / slot 0x13
    double d = 0;            // metres from her body (the host's view of it)
};
// The nearest usable MULE post (-1: none), whatever its distance (Decide checks the reach).
inline int PickPost(const PostIn* p, unsigned n) noexcept {
    if (!p) return -1;
    int best = -1;
    for (unsigned i = 0; i < n; ++i) {
        if (!p[i].mule_post || !p[i].slot_ok || !std::isfinite(p[i].d) || p[i].d < 0) continue;
        if (best < 0 || p[i].d < p[static_cast<unsigned>(best)].d) best = static_cast<int>(i);
    }
    return best;
}

enum class Why : std::uint8_t { ok = 0, off, sites, peer, busy, cooldown, her_own_pack, piece_unread, piece_moved, no_post, post_far };
inline const char* WhyText(Why w) noexcept {
    switch (w) {
        case Why::ok: return "ok";
        case Why::off: return "the MULE theft is off (opt-in: mule_theft=1 turns it on)";
        case Why::sites: return "a byte check failed (the theft is off)";
        case Why::peer: return "the guest's build does not take THEFT (no kCap2MuleTheft in her scene CAPS): nothing is sent to it";
        case Why::busy: return "not in the world";
        case Why::cooldown: return "a theft happened moments ago";
        case Why::her_own_pack: return "she carries no piece of his (her own pack is hers: never stolen into his world)";
        case Why::piece_unread: return "his piece was not read at its slot";
        case Why::piece_moved: return "his piece no longer lies where the hand-over left it";
        case Why::no_post: return "no live MULE post of his was found";
        case Why::post_far: return "his nearest MULE post is out of reach";
    }
    return "?";
}
struct TheftIn {
    Trigger trig = Trigger::grab;
    bool on = false, sites_ok = false, in_world = false, peer_takes = false;
    bool cooling = false;
    bool have_hold = false;   // PickHold found one
    bool piece_read = false;  // his piece read at the hold's slot, its NameCode the hold's
    bool piece_ground = false;
    bool have_post = false;   // PickPost found one
    double post_m = 0;
};
inline double ReachM(Trigger t) noexcept { return t == Trigger::dev ? kDevPostM : kGrabPostM; }
inline Why Decide(const TheftIn& in) noexcept {
    if (!in.on) return Why::off;
    if (!in.sites_ok) return Why::sites;
    if (!in.in_world) return Why::busy;
    if (!in.have_hold) return Why::her_own_pack;  // before the peer and the cooldown: her own pack is never a theft
    if (!in.peer_takes) return Why::peer;
    if (in.cooling) return Why::cooldown;
    if (!in.piece_read) return Why::piece_unread;
    if (!in.piece_ground) return Why::piece_moved;
    if (!in.have_post) return Why::no_post;
    if (!(in.post_m <= ReachM(in.trig))) return Why::post_far;
    return Why::ok;
}

// ---------------------------------------------------------------- a detour's site (r21)
// A site this module may already have hooked: its first bytes are then our own jump and must not be byte-checked again (from
// v1.0.11 to v1.0.16 that turned mule_guard off on every guest: the story lock had hooked the guard's site first). Not hooked by us:
// the bytes must be the game's.
enum class SiteUse : std::uint8_t { off = 0, install, share };
inline SiteUse UseSite(bool hooked_by_us, bool bytes_match) noexcept { return hooked_by_us ? SiteUse::share : bytes_match ? SiteUse::install : SiteUse::off; }

// ---------------------------------------------------------------- the guest's guard (r21)
// The game's question "may this MULE take this piece" (0x142AA48E0). Refused only for a MULE that is itself a host-owned frozen
// mirror, and never on the one path that asks with the piece already out of its post (0x142ACC050): a refusal must never meet a
// piece that has no slot. Her own MULEs, an unread actor: the game's own answer.
struct TakeIn {
    bool guard = false;         // mule_guard on, every byte check passed
    bool actor_read = false;    // the MULE's entity was read
    bool frozen_mirror = false; // that entity is a frozen mirror of the host's
    bool piece_in_air = false;  // asked by 0x142ACC050 (it took the piece out of a post first)
};
inline bool RefuseTake(const TakeIn& in) noexcept { return in.guard && in.actor_read && in.frozen_mirror && !in.piece_in_air; }

// ---------------------------------------------------------------- THEFT (BAG1 type 9, host -> guest)
// 'BAG1', version, type 9, flags 0, 0; u16 sid, u32 NameCode, i32 the post's id, f32 x3 the post's place. 30 bytes.
inline constexpr std::uint8_t kTypeTheft = 9;
inline constexpr std::size_t kTheftSize = 30;
struct Theft {
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    std::int32_t post_id = -1;
    float pos[3] = {};
};
inline std::size_t EncodeTheft(const Theft& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kTheftSize || !m.sid || !W::Finite3(m.pos)) return 0;
    namespace d = W::detail;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    d::P8(out, at, W::kVersion), d::P8(out, at, kTypeTheft), d::P8(out, at, 0), d::P8(out, at, 0);
    d::P16(out, at, m.sid), d::P32(out, at, m.code), d::P32(out, at, static_cast<std::uint32_t>(m.post_id));
    for (float v : m.pos) d::PF(out, at, v);
    return at;
}
inline bool DecodeTheft(const std::uint8_t* b, std::size_t size, Theft& m) noexcept {
    if (W::TypeOf(b, size) != kTypeTheft || size != kTheftSize) return false;
    namespace d = W::detail;
    std::size_t at = 8;
    Theft t;
    t.sid = d::G16(b, at), t.code = d::G32(b, at), t.post_id = static_cast<std::int32_t>(d::G32(b, at));
    for (float& v : t.pos) v = d::GF(b, at);
    if (!t.sid || !W::Finite3(t.pos)) return false;
    m = t;
    return true;
}

// ---------------------------------------------------------------- the info-log lines (native UI: the game's own info log)
enum class Line : std::uint8_t { host_stolen = 0, her_stolen };
inline void LineText(Line l, const char* partner, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const bool named = partner && partner[0];
    switch (l) {
        case Line::host_stolen: std::snprintf(out, cap, "A MULE stole your cargo from %s: it is in a MULE post", named ? partner : "the guest"); break;
        case Line::her_stolen: std::snprintf(out, cap, "A MULE stole %s's cargo from you: it is in their MULE post", named ? partner : "the host"); break;
    }
}

}  // namespace st::mtrules
