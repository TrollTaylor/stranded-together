// Round 43 (M9 G69, docs/coop-session.md "Hand-over"): one of the host's pieces carried by the guest, the pure part.
//
// The host's piece never leaves his world: when the cargo table (world_cargo_rules.hpp, G68) grants a piece of his that lies on
// the ground to the guest, his piece stays where he put it (the hold: his world's own ground, saved with his world like any
// dropped piece) and her sandbox gets a proxy of it on her Sam (the game's own CreateAndAddBaggageToPlayer with the same
// NameCode, then its contents life and coating set to his piece's). Her drop / pick-up of the proxy are seen by the table (her
// census names the proxy's session id). The grant ends on a link loss, her world loaded again (her death's reload, a follow
// load), the host picking his piece up, her proxy gone from her world, or the session's end: the proxy is deleted from her
// (the game's own DeleteBaggage, cargo_strip's path) and the piece is the host's again, exactly once. Because the host's piece is
// never deleted, moved or created by the mod, his next save after any failure (a crash, a link drop, a save at any moment) has
// it exactly once, where he put it. Unit-tested in tests/handover_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "cargo_rules.hpp"
#include "give_rules.hpp"
#include "world_cargo_rules.hpp"

namespace st::handrules {

inline constexpr unsigned kMaxHolds = 32;     // the host's pieces granted at once (r15 B3: 4 -> 32, a big order's every piece)
inline constexpr unsigned kMaxProxies = 32;   // her proxies at once (r15 B3: 4 -> 32)
inline constexpr double kOfferMs = 2500.0;    // the table grants within this after the handler said yes (else no grant came)
inline constexpr double kMadeMs = 12000.0;    // the host waits this long for "proxy made", then the piece is his again
inline constexpr double kHandEveryMs = 3000.0;  // HAND resent while no "made" came (her side: the same sid, the same proxy)
inline constexpr unsigned kHandTries = 3;
inline constexpr double kArriveMs = 1500.0;   // her create request is the manager's next update: the new slot is read then
inline constexpr unsigned kArriveTries = 4;   // ... again every kArriveMs
inline constexpr double kCensusTrustMs = 3000.0;  // a host census received this long after her proxy was made speaks for its grant
inline constexpr unsigned kBefore = 16;       // her held slots of that NameCode before the create

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save, off_world_cargo };
inline Gate GateOf(int role, bool host_save, bool handover, bool world_cargo_on) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!handover) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    if (!world_cargo_on) return Gate::off_world_cargo;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (handover=0)";
        case Gate::off_host_save: return "off (host_save=0: each game plays its own save)";
        case Gate::off_world_cargo: return "off (world cargo is off: no cargo table, no BAG1)";
    }
    return "?";
}

// ---------------------------------------------------------------- what the piece is (the proxy rule table)
// Proxied: order cargo (cargorules::Classify's order: attribute 0, not a gear case, an order link, not story cargo; the proxy is
// the same NameCode with its condition; a proxy made by NameCode has no order link, so the terminal check of her proxy is G67's).
// Refused: kit (a weapon, equipment or consumable of dev give's allow list: her use of a proxy consumable would spend nothing of
// his, so it waits for the user's choice), story cargo (a body bag, a bomb, living cargo: their own rules), a hazard (a body bag
// or bomb without an order), materials (a piece with an amount: the proxy would not carry it), cargo without an order (lost
// cargo the game has not tied to an order), other personal pieces, anything unread.
enum class Kind : std::uint8_t { order = 1, kit = 2, story = 3, hazard = 4, material = 5, no_order = 6, other = 7, unread = 8 };
struct PieceInfo {
    bool item_ok = false;      // the list item is a DSGameBaggageListItem and its fields were read
    std::uint8_t attr = 0;     // list item +0x3A (0: delivery cargo; else Personal and the like)
    std::uint8_t kase = 0;     // +0x3B
    std::uint8_t contents = 0; // +0x3C
    std::uint32_t order = 0;   // cargorules::OrderIdOf(+0xB0)
    float amount = 0;          // the slot's +0x100 (a material's amount)
    std::uint32_t code = 0;
};
inline bool InKitList(std::uint32_t code) noexcept { return giverules::Find(code) != nullptr; }
inline Kind KindOf(const PieceInfo& p) noexcept {
    if (!p.item_ok) return Kind::unread;
    if (p.attr != 0 || cargorules::GearCase(p.kase)) return InKitList(p.code) ? Kind::kit : Kind::other;
    const cargorules::Story st = cargorules::StoryOf(p.kase, p.contents);
    if (st != cargorules::Story::none) return p.order ? Kind::story : Kind::hazard;
    if (p.order) return Kind::order;
    if (std::isfinite(p.amount) && p.amount > 0) return Kind::material;
    return InKitList(p.code) ? Kind::kit : Kind::no_order;
}
inline bool Proxyable(Kind k) noexcept { return k == Kind::order; }
inline const char* KindText(Kind k) noexcept {
    switch (k) {
        case Kind::order: return "order cargo";
        case Kind::kit: return "kit (a weapon, equipment or consumable): not handed over (her use of a proxy would spend nothing of his)";
        case Kind::story: return "story cargo (body bag, bomb, living cargo): not handed over";
        case Kind::hazard: return "a body bag or bomb without an order: not handed over";
        case Kind::material: return "materials (an amount the proxy would not carry): not handed over";
        case Kind::no_order: return "cargo without an order: not handed over";
        case Kind::other: return "a personal piece outside the kit list: not handed over";
        case Kind::unread: return "its list item was not read: not handed over";
    }
    return "?";
}

// ---------------------------------------------------------------- the host's grant decision (wcargo::SetGrantHandler)
enum class GrantWhy : std::uint8_t { ok = 0, peer_old, kind, holds_full, piece_unread, piece_held, already };
struct GrantIn {
    bool peer_takes = false;    // her scene CAPS says kCap2Handover
    Kind kind = Kind::unread;
    unsigned holds_active = 0;  // his pieces granted now
    bool piece_read = false;    // his piece read now: in use, the same NameCode
    bool piece_on_ground = false;
    bool already_held = false;  // a hold for this session id exists (a resent request: the table answers it)
};
inline GrantWhy DecideGrant(const GrantIn& in) noexcept {
    if (!in.peer_takes) return GrantWhy::peer_old;
    if (in.already_held) return GrantWhy::already;
    if (!in.piece_read) return GrantWhy::piece_unread;
    if (!in.piece_on_ground) return GrantWhy::piece_held;
    if (!Proxyable(in.kind)) return GrantWhy::kind;
    if (in.holds_active >= kMaxHolds) return GrantWhy::holds_full;
    return GrantWhy::ok;
}
inline const char* GrantWhyText(GrantWhy w) noexcept {
    switch (w) {
        case GrantWhy::ok: return "handed over";
        case GrantWhy::peer_old: return "her build does not take the hand-over (no kCap2Handover in her scene CAPS)";
        case GrantWhy::kind: return "not a kind the hand-over carries";
        case GrantWhy::holds_full: return "32 of his pieces are with her already";
        case GrantWhy::piece_unread: return "his piece was not read now (not in use or another NameCode)";
        case GrantWhy::piece_held: return "his piece is not on the ground or in a shared vehicle";
        case GrantWhy::already: return "already being handed over";
    }
    return "?";
}

// ---------------------------------------------------------------- the wire: BAG1 types 4 and 5 (channel 6, kCap2Handover)
// Little-endian, the BAG1 header (0 "BAG1", 4 u8 version 1, 5 u8 type, 6 u8 a, 7 u8 b).
//   hand  (type 4, the host to the guest; a = Kind, b = flags (1: her own copy is the proxy)): 8 u32 the request the table
//         granted, 12 u16 sid, 14 u16 the host's slot, 16 u32 NameCode, 20 u32 order id, 24 u8 contents condition, 25 u8 coating
//         condition (cargorules::CondByte; 0xFF unknown), 26 u8 his piece's cargo slot of its order + 1 (0 unknown; round 43
//         G67 review fix: an older guest ignores it), 27 u8 0.                                                              28 B
//   proxy (type 5, the guest to the host; a = PState, b = 0): 8 u32 request, 12 u16 sid, 14 u16 her slot (0xFFFF none),
//         16 u32 NameCode, 20 f32 x3 where it is (her world).                                                                32 B
inline constexpr std::uint8_t kTypeHand = 4, kTypeProxy = 5;
inline constexpr std::size_t kHandSize = 28, kProxySize = 32;
inline constexpr std::uint8_t kHandHerCopy = 1;

struct Hand {
    Kind kind = Kind::order;
    std::uint8_t flags = 0;
    std::uint32_t req = 0;
    std::uint16_t sid = 0, host_slot = 0xFFFF;
    std::uint32_t code = 0, order = 0;
    std::uint8_t life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown;
    std::uint8_t cargo = 0;  // round 43 (G67 review fix): his piece's cargo slot within its order + 1 (CargoSlotOf; 0 unknown)
};
// A piece's cargo id (DSBaggage2 +0x18): an order's piece carries its order id with its cargo slot (0..63) in bits 48..53 (the
// terminal's request builder 0x1433BD3B0 matches an order's cargo by it: (slot << 48 ^ order) & 0x3F000000000000 ^ order).
// CargoSlotOf: the slot + 1 when `cargo_id` is a piece of order `order` (0: not one, or no order).
inline std::uint8_t CargoSlotOf(std::uint64_t cargo_id, std::uint32_t order) noexcept {
    constexpr std::uint64_t kSlotBits = 0x3F000000000000ull;
    if (!order || (cargo_id & ~kSlotBits) != static_cast<std::uint64_t>(order)) return 0;
    return static_cast<std::uint8_t>(((cargo_id & kSlotBits) >> 48) + 1);
}
// The cargo id of slot `slot1` - 1 of order `order` (0: none).
inline std::uint64_t CargoIdOf(std::uint32_t order, std::uint8_t slot1) noexcept {
    if (!order || slot1 == 0 || slot1 > 64) return 0;
    return static_cast<std::uint64_t>(order) | (static_cast<std::uint64_t>(slot1 - 1) << 48);
}
enum class PState : std::uint8_t { made = 1, failed = 2, gone = 3, removed = 4, dropped = 5, picked = 6, left = 7 };
inline const char* PStateText(PState s) noexcept {
    switch (s) {
        case PState::made: return "made on her Sam";
        case PState::failed: return "NOT made";
        case PState::gone: return "gone from her world (delivered, destroyed or taken by the game)";
        case PState::removed: return "removed from her (back to the host)";
        case PState::dropped: return "on the ground in her world";
        case PState::picked: return "on her Sam again";
        case PState::left: return "gone with her world (loaded again)";
    }
    return "?";
}
struct ProxyMsg {
    PState state = PState::made;
    std::uint32_t req = 0;
    std::uint16_t sid = 0, slot = 0xFFFF;
    std::uint32_t code = 0;
    float pos[3] = {};
};

namespace detail = wcargorules::detail;
inline std::size_t EncodeHand(const Hand& h, std::uint8_t* out, std::size_t cap) noexcept {
    const auto k = static_cast<std::uint8_t>(h.kind);
    if (!out || cap < kHandSize || h.sid == 0 || k < 1 || k > 8 || (h.flags & ~kHandHerCopy)) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeHand), detail::P8(out, at, k), detail::P8(out, at, h.flags);
    detail::P32(out, at, h.req), detail::P16(out, at, h.sid), detail::P16(out, at, h.host_slot), detail::P32(out, at, h.code);
    detail::P32(out, at, h.order), detail::P8(out, at, h.life), detail::P8(out, at, h.coat), detail::P8(out, at, h.cargo > 64 ? 0 : h.cargo);
    detail::P8(out, at, 0);
    return at;
}
inline bool DecodeHand(const std::uint8_t* d, std::size_t size, Hand& h) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeHand || size != kHandSize) return false;
    std::size_t at = 6;
    const std::uint8_t k = detail::G8(d, at), f = detail::G8(d, at);
    if (k < 1 || k > 8 || (f & ~kHandHerCopy)) return false;
    Hand t;
    t.kind = static_cast<Kind>(k), t.flags = f;
    t.req = detail::G32(d, at), t.sid = detail::G16(d, at), t.host_slot = detail::G16(d, at), t.code = detail::G32(d, at);
    t.order = detail::G32(d, at), t.life = detail::G8(d, at), t.coat = detail::G8(d, at), t.cargo = detail::G8(d, at);
    if (t.cargo > 64) t.cargo = 0;
    if (t.sid == 0) return false;
    h = t;
    return true;
}
inline std::size_t EncodeProxy(const ProxyMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    const auto s = static_cast<std::uint8_t>(m.state);
    if (!out || cap < kProxySize || m.sid == 0 || s < 1 || s > 7 || !wcargorules::Finite3(m.pos)) return 0;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    detail::P8(out, at, wcargorules::kVersion), detail::P8(out, at, kTypeProxy), detail::P8(out, at, s), detail::P8(out, at, 0);
    detail::P32(out, at, m.req), detail::P16(out, at, m.sid), detail::P16(out, at, m.slot), detail::P32(out, at, m.code);
    for (float v : m.pos) detail::PF(out, at, v);
    return at;
}
inline bool DecodeProxy(const std::uint8_t* d, std::size_t size, ProxyMsg& m) noexcept {
    if (wcargorules::TypeOf(d, size) != kTypeProxy || size != kProxySize) return false;
    std::size_t at = 6;
    const std::uint8_t s = detail::G8(d, at);
    detail::G8(d, at);
    if (s < 1 || s > 7) return false;
    ProxyMsg t;
    t.state = static_cast<PState>(s);
    t.req = detail::G32(d, at), t.sid = detail::G16(d, at), t.slot = detail::G16(d, at), t.code = detail::G32(d, at);
    for (float& v : t.pos) v = detail::GF(d, at);
    if (t.sid == 0 || !wcargorules::Finite3(t.pos)) return false;
    m = t;
    return true;
}

// ---------------------------------------------------------------- the host's holds
// One of his pieces granted to her. offered: the handler said yes, the table's grant is awaited; handed: HAND sent, "made" is
// awaited; carried: her proxy is on her (or where she put it); returned: the grant ended, logged once.
enum class HoldState : std::uint8_t { free = 0, offered, handed, carried, returned };
// Why the piece is the host's again.
// delivered (round 43 G67, delivery.cpp): her delivery consumed his piece in his world through the game's own delivery: the hold
// ends without a return (nothing goes back; the piece is gone from both worlds by the game's path).
// stolen (round 43 G73, mule_theft.cpp): a MULE's grab at her took her proxy: his piece was moved into his MULE post in his world
// (the game's own baggage move, checked there first); the hold ends without a give-back line, her proxy is deleted.
enum class Back : std::uint8_t { none = 0, link_lost, host_took, revoked, entry_gone, no_proxy, proxy_failed, proxy_gone, her_world, removed, ended, not_granted, delivered, stolen };
inline const char* BackText(Back b) noexcept {
    switch (b) {
        case Back::none: return "-";
        case Back::link_lost: return "the link went";
        case Back::host_took: return "the host picked his piece up";
        case Back::revoked: return "the table revoked her grant";
        case Back::entry_gone: return "the piece left the table (his world was loaded again, or it is gone)";
        case Back::no_proxy: return "no proxy was made on her in time";
        case Back::proxy_failed: return "her game could not make the proxy";
        case Back::proxy_gone: return "her proxy left her world (delivered, destroyed or taken by the game)";
        case Back::her_world: return "her world was loaded again (her death's reload, a follow load)";
        case Back::removed: return "her proxy was removed";
        case Back::ended: return "the session ended";
        case Back::not_granted: return "the table did not grant it";
        case Back::delivered: return "her delivery took it in his world (the game's own delivery)";
        case Back::stolen: return "a MULE stole it from her: his piece is in his MULE post";
    }
    return "?";
}
// The table's view of the hold's entry now.
enum class Seen : std::uint8_t { missing = 0, owner_none, owner_host, owner_guest };
struct Hold {
    HoldState st = HoldState::free;
    std::uint16_t sid = 0;
    std::uint32_t code = 0, order = 0, req = 0;
    int host_slot = -1;
    Kind kind = Kind::order;
    std::uint8_t life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown;
    bool her_copy = false;
    double t_offer = 0, t_hand = 0, t_sent = 0, t_made = 0;
    unsigned hand_sent = 0;
    int her_slot = -1;
    bool dropped = false;  // round 43 (G73): her last report says the proxy lies on the ground in her world (not on her)
    Back back = Back::none;
};
// What the host does for one hold this tick.
enum class HoldAct : std::uint8_t { none = 0, send_hand, give_back, cancel };
struct HoldStep {
    HoldAct act = HoldAct::none;
    Back why = Back::none;
};
inline HoldStep StepHold(Hold& h, Seen seen, bool peer_up, double now) noexcept {
    HoldStep s;
    auto back_for = [&](Seen v) {
        return !peer_up ? Back::link_lost : v == Seen::owner_host ? Back::host_took : v == Seen::missing ? Back::entry_gone : Back::revoked;
    };
    switch (h.st) {
        case HoldState::free:
        case HoldState::returned: break;
        case HoldState::offered:
            if (seen == Seen::owner_guest && peer_up) {
                h.st = HoldState::handed, h.t_hand = now, h.t_sent = now, h.hand_sent = 1;
                s.act = HoldAct::send_hand;
            } else if (now - h.t_offer >= kOfferMs || !peer_up) {
                s.act = HoldAct::cancel, s.why = Back::not_granted;
            }
            break;
        case HoldState::handed:
            if (seen != Seen::owner_guest || !peer_up) s.act = HoldAct::give_back, s.why = back_for(seen);
            else if (now - h.t_hand >= kMadeMs) s.act = HoldAct::give_back, s.why = Back::no_proxy;
            else if (now - h.t_sent >= kHandEveryMs && h.hand_sent < kHandTries) {
                h.t_sent = now, ++h.hand_sent;
                s.act = HoldAct::send_hand;
            }
            break;
        case HoldState::carried:
            if (seen != Seen::owner_guest || !peer_up) s.act = HoldAct::give_back, s.why = back_for(seen);
            break;
    }
    return s;
}
// Her report on a hold's proxy: the new state, or a return.
inline HoldStep OnProxyMsg(Hold& h, PState p, double now) noexcept {
    HoldStep s;
    if (h.st != HoldState::handed && h.st != HoldState::carried) return s;
    switch (p) {
        case PState::made:
            if (h.st == HoldState::handed) h.st = HoldState::carried, h.t_made = now;
            break;
        case PState::failed: s.act = HoldAct::give_back, s.why = Back::proxy_failed; break;
        case PState::gone: s.act = HoldAct::give_back, s.why = Back::proxy_gone; break;
        case PState::removed: s.act = HoldAct::give_back, s.why = Back::removed; break;
        case PState::left: s.act = HoldAct::give_back, s.why = Back::her_world; break;
        case PState::dropped:
        case PState::picked:
            if (h.st == HoldState::handed) h.st = HoldState::carried, h.t_made = now;  // a lost "made": her later report says it exists
            h.dropped = p == PState::dropped;
            break;
    }
    return s;
}
// The grant ends: true only the first time (the piece is the host's again exactly once).
inline bool GiveBack(Hold& h, Back why) noexcept {
    if (h.st == HoldState::free || h.st == HoldState::returned) return false;
    const bool was_handed = h.st != HoldState::offered;
    h.st = HoldState::returned;
    h.back = why;
    return was_handed;
}

struct Holds {
    Hold h[kMaxHolds];
    unsigned offers = 0, handed = 0, returns = 0, cancels = 0, refused = 0, delivered = 0, stolen = 0;
    Hold* Find(std::uint16_t sid) noexcept {
        if (!sid) return nullptr;
        for (Hold& x : h)
            if (x.st != HoldState::free && x.st != HoldState::returned && x.sid == sid) return &x;
        return nullptr;
    }
    unsigned Active() const noexcept {
        unsigned n = 0;
        for (const Hold& x : h) n += (x.st != HoldState::free && x.st != HoldState::returned) ? 1u : 0u;
        return n;
    }
    Hold* Offer(std::uint16_t sid, std::uint32_t code, int host_slot, Kind kind, std::uint32_t order, std::uint8_t life, std::uint8_t coat, double now) noexcept {
        for (Hold& x : h) {
            if (x.st != HoldState::free && x.st != HoldState::returned) continue;
            x = Hold{};
            x.st = HoldState::offered;
            x.sid = sid, x.code = code, x.host_slot = host_slot, x.kind = kind, x.order = order, x.life = life, x.coat = coat, x.t_offer = now;
            ++offers;
            return &x;
        }
        return nullptr;
    }
};

// ---------------------------------------------------------------- the guest's proxies
enum class ProxyState : std::uint8_t { free = 0, making, on_sam, on_ground };
struct Proxy {
    ProxyState st = ProxyState::free;
    std::uint16_t sid = 0;
    std::uint32_t code = 0, req = 0, order = 0;
    Kind kind = Kind::order;
    std::uint8_t life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown;
    bool her_copy = false;
    bool untagged = false;  // her copy with no order key of its own (world_cargo's cargo_spawn made it): tagged as a made proxy is
    int slot = -1;
    std::uint32_t serial = 0;  // her world (coop::LocalWorldSerial) the proxy lives in
    double t_make = 0, t_made = 0;
    unsigned tries = 0;
    std::uint32_t before[kBefore] = {};
    unsigned n_before = 0;
    std::uint8_t cargo = 0;  // round 43 (G67 review fix): his piece's cargo slot + 1 (Hand::cargo; 0 unknown)
    // r15 B3 (F9): the order tag retried every second until it is made (her terminal lists the proxy only then)
    bool tagged = false;     // carries his order key and cargo id (or needs none: her own copy from the save)
    double t_tag = 0;        // the next try
    unsigned tag_tries = 0;
};
struct Proxies {
    Proxy p[kMaxProxies];
    unsigned made = 0, failed = 0, removed = 0, gone = 0, left = 0, delivered = 0, stolen = 0;
    Proxy* Find(std::uint16_t sid) noexcept {
        if (!sid) return nullptr;
        for (Proxy& x : p)
            if (x.st != ProxyState::free && x.sid == sid) return &x;
        return nullptr;
    }
    Proxy* BySlot(int slot, std::uint32_t code) noexcept {
        if (slot < 0) return nullptr;
        for (Proxy& x : p)
            if (x.st != ProxyState::free && x.st != ProxyState::making && x.slot == slot && x.code == code) return &x;
        return nullptr;
    }
    unsigned Active() const noexcept {
        unsigned n = 0;
        for (const Proxy& x : p) n += x.st != ProxyState::free ? 1u : 0u;
        return n;
    }
    Proxy* New(std::uint16_t sid) noexcept {
        for (Proxy& x : p)
            if (x.st == ProxyState::free) {
                x = Proxy{};
                x.sid = sid;
                return &x;
            }
        return nullptr;
    }
};

// The new piece of that NameCode on her Sam after the create: a held slot not held before (the highest; -1: none yet).
inline int NewSlot(const std::uint32_t* before, unsigned nb, const std::uint32_t* now, unsigned nn) noexcept {
    int best = -1;
    for (unsigned i = 0; i < nn; ++i) {
        bool old = false;
        for (unsigned k = 0; k < nb; ++k) old = old || before[k] == now[i];
        if (!old && static_cast<int>(now[i]) > best) best = static_cast<int>(now[i]);
    }
    return best;
}

// Where her proxy is, from one read of its slot.
enum class Where : std::uint8_t { gone = 0, on_sam, on_ground, elsewhere };
struct SlotRead {
    bool read = false;        // the slot was read
    std::uint8_t use = 0;     // +0x21
    bool same_code = false;   // its list item's NameCode is the proxy's
    std::uint8_t held = 0;    // +0x80
    bool holder = false;      // +0x90 set
    bool entity = false;      // +0xD8 >= 0
    double dist = 1e18;       // from her Sam
};
inline Where WhereOf(const SlotRead& r) noexcept {
    if (!r.read || !r.use || !r.same_code) return Where::gone;
    if (r.held == 1 && r.dist <= wcargorules::kOnSamM) return Where::on_sam;
    if (!r.holder && r.held != 1 && r.entity) return Where::on_ground;
    return Where::elsewhere;  // a vehicle, a carrier, a post: still in her world (the table sees it again on the ground)
}

// The host's census says the grant is over: the sid is in a census received well after the proxy was made, without kOwnGuest.
// `granted`: -1 not in his current census, 0 there without kOwnGuest, 1 with it.
inline bool CensusRevokes(int granted, double census_rx_ms, double made_ms) noexcept {
    return granted == 0 && made_ms > 0 && census_rx_ms - made_ms >= kCensusTrustMs;
}

// The proxy's contents life / coating from the host's condition byte and her list item's durability (-1: leave the game's).
inline double ValueOf(std::uint8_t cond, std::uint32_t durability) noexcept {
    if (cond > cargorules::kCondFull || durability == 0) return -1.0;
    return static_cast<double>(durability) * cond / cargorules::kCondFull;
}

// ---------------------------------------------------------------- the info-log lines (native UI: the game's own info log)
enum class Line : std::uint8_t { her_received = 0, her_back, host_given, host_back };
inline void LineText(Line l, const char* partner, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const bool named = partner && partner[0];
    const char* n = named ? partner : l == Line::her_received ? "The host" : l == Line::her_back ? "the host" : "The guest";
    switch (l) {
        case Line::her_received: std::snprintf(out, cap, "%s handed you the cargo", n); break;
        case Line::her_back: std::snprintf(out, cap, "The cargo went back to %s", n); break;
        case Line::host_given: std::snprintf(out, cap, "%s carries your cargo", n); break;
        case Line::host_back: std::snprintf(out, cap, "%s no longer carries your cargo", n); break;
    }
}

}  // namespace st::handrules
