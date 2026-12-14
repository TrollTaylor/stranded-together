// Round 50 (r14, Discord "Guest picking up Lost Cargo is not synced on world pickup"): lost_take, the pure part.
//
// A piece lying in both worlds (the host's save piece and her sandbox copy of it: a "twin") that the GUEST picks up in her
// sandbox. Before this, the host's table refused her claim (only his order cargo is handed over: handover_rules.hpp
// Proxyable) and his piece stayed visible and pickable on his ground: two players each had "the same" piece. With lost_take
// (both games, CAPS3 kCap3LostTake) his piece is HELD for her: hidden where it lies (the game's Entity SetVisible), his
// pick-up of it refused by the game's own can-move check, nothing deleted, nothing moved until she puts hers down:
//   * she puts hers down: his piece is moved to her piece's place with the game's baggage transform setter and shown; from
//     then it is #36's moved piece (world_cargo's Gives): his pick-up of it asks her game to delete hers (TAKE).
//   * her piece left her Sam some other way (put in a locker): his piece is shown again where it lay; delivered in her
//     sandbox: his held piece is deleted (r15 B3, delivery_lost=2, cargo_drop_rules GoneDecide).
//   * her world was loaded again: re-checked on her next CARRY (r15). The link went (also at the session's end): kept hidden and
//     re-checked on her first CARRY after it is back, shown again after 5 minutes without it (r15 review; an older guest
//     without CARRY: shown again at once).
//   * his world was loaded again: found again where it lay and held again, else 'released' (r15 review).
//   * he picked it up anyway (the refusal did not apply): the hold ends, her copy is asked to go (TAKE).
// r15 (B1, lost_take on by default; docs/coop-session.md "Lost cargo: her pick-up holds his piece"):
//   * the case fix: only story cargo is refused (cargorules::StoryOf of HIS piece's list item case +0x3B and contents byte +0x3C:
//     a body bag, a bomb, living cargo); materials, liquids, weapon cases, equipment, ladders, delicate cargo and toxic gas are
//     held like a normal case (before, every case other than 0 was refused as a "hazard").
//   * CARRY (BAG1 type 17, the guest to a host whose CAPS3 say kCap3CargoCarry): every piece in her holders (her Sam, her
//     vehicles, her carriers) at 1 Hz and on change, with her world serial and world epoch. The host decides held / missing from
//     it instead of her census' kHeld list (at most 4 pieces, and only while her 64-entry memo still remembers the piece lay on
//     the ground: a hold ended early and his piece showed again while she still carried hers: a duplicate).
//   * the world epoch: a world-ready rising edge of her game (a reload, a native retry, a Knot Space return, but also a private
//     room exit or a pull) never releases a hold by itself: her first CARRY after the change keeps every hold whose
//     NameCode it still lists as held, the others are shown again (RecheckMatch).
// Pure: no game reads, no sockets (the caller reads, hides, moves and sends).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "cargo_rules.hpp"
#include "world_cargo_rules.hpp"

namespace st::lostrules {

namespace W = st::wcargorules;

inline constexpr unsigned kHoldMax = 32;              // pieces held for her at once (r15: 8 -> 32; her CARRY lists up to 64)
inline constexpr double kHideEveryMs = 2000;           // his held piece's entity hidden again (the game may stream a new one in)
inline constexpr double kGoneGraceMs = 3000;           // her piece missing from her fresh CARRY (or census) this long: it left her
inline constexpr double kOrderCheckMs = 5000;          // her piece's order key (+0xB0) read again this long after her pick-up
// The list item's case (+0x3B; DSBaggage2_GetBaggageCaseType): 0 a normal case, 1 liquids, 2 a weapon case, 4 equipment, 6 a body
// bag, 9 materials, 12 a ladder, 13 / 17 delicate cargo, 16 living cargo, 18 toxic gas (the catalogue, round 40). Only story cargo
// (cargorules::StoryOf: case 6, case 16, contents byte 3 a bomb) is never held (r15: every other case is).
inline constexpr std::uint8_t kCaseNormal = 0;
// Story cargo is the host's, always (the user's "cutscenes always Sam"; design 1.6): never held for her. Every other case is.
inline bool Holdable(std::uint8_t kase, std::uint8_t contents) noexcept { return cargorules::StoryOf(kase, contents) == cargorules::Story::none; }

// Why his piece is (not) held for her pick-up of her copy.
enum class Why : std::uint8_t { ok = 0, off, no_peer, order, hazard, not_found, his_held, owned, full, already };
inline const char* WhyText(Why w) noexcept {
    switch (w) {
        case Why::ok: return "held for her";
        case Why::off: return "lost_take is off here";
        case Why::no_peer: return "her build does not take it (no kCap3LostTake in her CAPS3)";
        case Why::order: return "his order cargo: the hand-over's rules (G69) decide";
        case Why::hazard: return "story cargo (a body bag, a bomb or living cargo): never held";
        case Why::not_found: return "no piece of that NameCode lies at that place in his world (a piece of her world only)";
        case Why::his_held: return "his piece is not on his ground (on his Sam, in a vehicle)";
        case Why::owned: return "the host owns it";
        case Why::full: return "too many pieces held for her";
        case Why::already: return "already held for her";
    }
    return "?";
}
struct In {
    bool on = false;           // lost_take on here (and its sites checked)
    bool peer = false;         // her CAPS3 says kCap3LostTake
    bool order = false;        // the table's entry is order cargo (kOrder)
    std::uint8_t kase = 0;     // HIS piece's list item case (+0x3B; r15), else the census' case byte
    std::uint8_t contents = 0; // HIS piece's list item contents byte (+0x3C; 3 a bomb; r15), 0 when not read
    bool found = false;        // his piece of that NameCode found at the place (his slot known)
    W::Where his = W::Where::unknown;  // that piece read now
    bool host_owns = false;    // the table's owner is the host
    bool already = false;      // a hold for that slot exists
    unsigned holds = 0;        // holds now
};
inline Why Decide(const In& in) noexcept {
    if (!in.on) return Why::off;
    if (!in.peer) return Why::no_peer;
    if (in.order) return Why::order;
    if (!Holdable(in.kase, in.contents)) return Why::hazard;  // r15: only story cargo (was: every case but 0)
    if (in.already) return Why::already;
    if (!in.found) return Why::not_found;
    if (in.his != W::Where::ground) return Why::his_held;
    if (in.host_owns) return Why::owned;
    if (in.holds >= kHoldMax) return Why::full;
    return Why::ok;
}

// One of his pieces held for her.
struct Hold {
    bool used = false;
    std::uint16_t sid = 0;      // the table's session id
    int host_idx = -1;          // his slot
    std::uint16_t her_idx = 0;  // her copy's slot
    std::uint32_t code = 0;
    float at[3] = {};           // where his piece lies (hidden)
    double since_ms = 0, hide_ms = 0, missing_ms = -1;
    bool recheck = false;       // r15: her world changed (epoch / serial): kept hidden until her first CARRY after it
};
struct Holds {
    Hold h[kHoldMax];
    Hold* Find(std::uint16_t sid) noexcept {
        for (Hold& x : h)
            if (x.used && x.sid == sid) return &x;
        return nullptr;
    }
    Hold* BySlot(int host_idx) noexcept {
        for (Hold& x : h)
            if (x.used && x.host_idx == host_idx) return &x;
        return nullptr;
    }
    Hold* New() noexcept {
        for (Hold& x : h)
            if (!x.used) return &x;
        return nullptr;
    }
    unsigned Count() const noexcept {
        unsigned n = 0;
        for (const Hold& x : h) n += x.used ? 1u : 0u;
        return n;
    }
    void Clear() noexcept {
        for (Hold& x : h) x = Hold{};
    }
};

// Her copy as her newest census shows it (the caller passes her piece by slot and NameCode, or none).
enum class Her : std::uint8_t { held = 0, dropped, missing, unknown };
inline Her HerOf(bool fresh, bool found, bool held) noexcept {
    if (!fresh) return Her::unknown;
    if (!found) return Her::missing;
    return held ? Her::held : Her::dropped;
}
// What the host does with a hold now.
enum class Step : std::uint8_t {
    none = 0,
    move,   // she put hers down: his piece moved to her piece's place and shown (then #36's moved piece)
    show,   // her piece left her Sam some other way (or his piece cannot be read): shown again where it lay
    took,   // he picked his piece up anyway: the hold ends, her copy is asked to go (TAKE)
    hide,   // still held: his piece's entity hidden again (the 2 s re-hide)
};
inline const char* StepText(Step s) noexcept {
    switch (s) {
        case Step::none: return "none";
        case Step::move: return "she put hers down: his piece moved to her place and shown";
        case Step::show: return "her piece left her Sam: his piece shown again where it lay";
        case Step::took: return "he picked his piece up: the hold ends, her copy is asked to go";
        case Step::hide: return "hidden again";
    }
    return "?";
}
// r15 (CARRY): her copy from her newest CARRY (every piece in her holders) and her newest census (a piece of hers lying on her
// ground is in her census, not in her CARRY). `carry_newer`: the CARRY came after the census (she picked it up again since).
// A CARRY that is not complete (more than 64 pieces) never says missing; a stale one (> kCarryFreshMs) says unknown. Her census'
// kHeld list (at most 4 pieces, her 64-entry memo) plays no part: a held piece with any number of other carried pieces stays held.
inline constexpr double kCarryFreshMs = 5000;
struct CarryView {
    bool fresh = false;         // a CARRY no older than kCarryFreshMs
    bool complete = false;      // it lists every piece in her holders
    bool listed = false;        // it lists her slot with that NameCode (any holder: her Sam, her vehicle, her carrier)
    bool newer_than_census = false;
};
inline Her HerFrom(const CarryView& c, bool census_fresh, bool census_ground) noexcept {
    if (c.fresh && c.listed && c.newer_than_census) return Her::held;
    if (census_fresh && census_ground) return Her::dropped;
    if (!c.fresh) return Her::unknown;
    if (c.listed) return Her::held;
    return c.complete ? Her::missing : Her::unknown;
}
// One hold's step (`missing_ms` is kept by the caller: the first time her piece was missing, < 0 not missing).
// r15 (B2): `grace_ms` is kGoneGraceMs, or kDropGraceMs with a guest whose CAPS3 say kCap3CargoDrop (her DROP / GONE decide; a
// missing piece waits for them, so a throw that settles in 3 s never shows his piece at the old place first).
inline constexpr double kDropGraceMs = 20000;
inline Step StepOf(Hold& x, Her her, W::Where his, double now, double grace_ms = kGoneGraceMs) noexcept {
    if (his == W::Where::on_sam || his == W::Where::shared_vehicle) return Step::took;
    if (his != W::Where::ground) return Step::show;  // not readable / elsewhere: nothing more to hold
    if (her == Her::dropped) return Step::move;
    if (her == Her::missing) {
        if (x.missing_ms < 0) x.missing_ms = now;
        if (now - x.missing_ms >= grace_ms) return Step::show;
    } else if (her == Her::held) {
        x.missing_ms = -1;
    }
    return now >= x.hide_ms ? Step::hide : Step::none;
}

// The can-move detour's test: is any piece of the game's move list one held for her (by its address)? `list` the pieces'
// addresses (n of them), `held` the held pieces' addresses (0 an empty slot).
inline bool ListHasHeld(const std::uintptr_t* list, unsigned n, const std::uintptr_t* held, unsigned nh) noexcept {
    for (unsigned i = 0; i < n; ++i)
        for (unsigned j = 0; j < nh; ++j)
            if (list[i] && list[i] == held[j]) return true;
    return false;
}

// The wire (BAG1, world cargo's link channel 6). Types 13 and 15 are reserved for lost_take (her pick-up far from any
// census, the hold list after her reload: not built; design r15: PICK and HOLDS, builder B2). Type 17 is CARRY (r15, below).
//   picked (type 14, the host to the guest; a = Picked): 8 u16 her slot, 10 u16 sid (0 none), 12 u32 code.      16 B
inline constexpr std::uint8_t kTypePicked = 14;
inline constexpr std::size_t kPickedSize = 16;
enum class Picked : std::uint8_t {
    held = 1,      // his piece is hidden and held for her
    not_his = 2,   // no piece of his at that place (hers only): nothing in his world
    refused = 3,   // not held (order cargo, a hazard, his piece not on his ground, too many)
    released = 4,  // the hold ended (moved to her drop, shown again, or he took it)
    his_first = 5, // r15 (B2, cargo_drop; only to a guest whose CAPS3 say kCap3CargoDrop: an older decoder refuses 5): his piece was
                   // on his Sam / in his vehicle / held already when her PICK came (or his ledger is full): her game deletes her copy
};
// r15 (B2): PICKED's header b (offset 7) says why a his_first came (0 his pick-up first, 1 his ledger is full); older decoders ignore b.
inline constexpr std::uint8_t kPickedWhyFirst = 0, kPickedWhyFull = 1;
inline const char* PickedText(Picked p) noexcept {
    switch (p) {
        case Picked::held: return "his piece is hidden and held for her";
        case Picked::not_his: return "no piece of his lies there: nothing in his world";
        case Picked::refused: return "not held";
        case Picked::released: return "the hold ended";
        case Picked::his_first: return "the host picked his piece up first: her copy goes";
    }
    return "?";
}
struct PickedMsg {
    Picked verdict = Picked::refused;
    std::uint8_t why = 0;  // r15 (B2): header b (kPickedWhyFirst / kPickedWhyFull)
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
};
inline std::size_t EncodePicked(const PickedMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t v = static_cast<std::uint8_t>(m.verdict);
    if (!out || cap < kPickedSize || v < 1 || v > 5) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypePicked), v, m.why);
    P16(out, at, m.her_idx), P16(out, at, m.sid), P32(out, at, m.code);
    return at;
}
inline bool DecodePicked(const std::uint8_t* d, std::size_t size, PickedMsg& m) noexcept {
    if (W::TypeOf(d, size) != kTypePicked || size != kPickedSize) return false;
    const std::uint8_t v = d[6];
    if (v < 1 || v > 5) return false;
    using namespace W::detail;
    std::size_t at = 8;
    PickedMsg x;
    x.verdict = static_cast<Picked>(v);
    x.why = d[7];
    x.her_idx = G16(d, at), x.sid = G16(d, at), x.code = G32(d, at);
    m = x;
    return true;
}

// ---------------------------------------------------------------- r15: CARRY (BAG1 type 17, the guest to the host)
// Only to a host whose CAPS3 say kCap3CargoCarry (scene_rules.hpp). a = n (<= 64), b = 1 when complete (every piece in her
// holders is listed). 8 u32 her world serial (coop::LocalWorldSerial), 12 u32 her world epoch (her world-ready rising edges),
// 16 u32 seq; then n x 12 B: u16 her slot, u16 sid (0 none), u32 NameCode, u8 where (CarryWhere), u8 life (cargorules::CondByte
// of the contents life, 0xFF unknown), u16 flags (kCarryHeld: the host answered held for it; kCarryProxy: the hand-over's
// proxy of his order cargo; kCarryHers: neither). 20 + 12n B (<= 788; channel 6 takes 1024).
inline constexpr std::uint8_t kTypeCarry = 17;
inline constexpr unsigned kCarryMax = 64;
inline constexpr std::size_t kCarryHead = 20, kCarryItem = 12, kCarryMaxSize = kCarryHead + kCarryMax * kCarryItem;
inline constexpr double kCarryEveryMs = 1000;  // the guest's CARRY at least this often (and at once when it changed)
inline constexpr double kCarryMissMs = kGoneGraceMs;  // a hold ends when her complete CARRY misses the piece this long
enum class CarryWhere : std::uint8_t { none = 0, back = 1, hands = 2, hips = 3, vehicle = 4, carrier = 5 };
inline const char* CarryWhereText(CarryWhere w) noexcept {
    switch (w) {
        case CarryWhere::none: return "not carried";
        case CarryWhere::back: return "on her back";
        case CarryWhere::hands: return "in her hands";
        case CarryWhere::hips: return "on her hips / equipped";
        case CarryWhere::vehicle: return "in one of her vehicles";
        case CarryWhere::carrier: return "on one of her carriers";
    }
    return "?";
}
inline constexpr std::uint16_t kCarryHeld = 1, kCarryProxy = 2, kCarryHers = 4;
struct CarryItem {
    std::uint16_t slot = 0, sid = 0;
    std::uint32_t code = 0;
    std::uint8_t where = 0, life = 0xFF;
    std::uint16_t flags = 0;
};
struct Carry {
    std::uint8_t n = 0;
    bool complete = false;
    std::uint32_t serial = 0, epoch = 0, seq = 0;
    CarryItem it[kCarryMax];
    const CarryItem* Find(std::uint16_t slot, std::uint32_t code) const noexcept {
        for (unsigned i = 0; i < n && i < kCarryMax; ++i)
            if (it[i].slot == slot && it[i].code == code) return &it[i];
        return nullptr;
    }
    unsigned Count(std::uint16_t flag) const noexcept {
        unsigned k = 0;
        for (unsigned i = 0; i < n && i < kCarryMax; ++i) k += (it[i].flags & flag) ? 1u : 0u;
        return k;
    }
};
inline std::size_t EncodeCarry(const Carry& c, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || c.n > kCarryMax) return 0;
    const std::size_t size = kCarryHead + c.n * kCarryItem;
    if (cap < size) return 0;
    for (unsigned i = 0; i < c.n; ++i)
        if (c.it[i].where < 1 || c.it[i].where > 5) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypeCarry), c.n, c.complete ? 1 : 0);
    P32(out, at, c.serial), P32(out, at, c.epoch), P32(out, at, c.seq);
    for (unsigned i = 0; i < c.n; ++i) {
        const CarryItem& x = c.it[i];
        P16(out, at, x.slot), P16(out, at, x.sid), P32(out, at, x.code), P8(out, at, x.where), P8(out, at, x.life), P16(out, at, x.flags);
    }
    return at;
}
inline bool DecodeCarry(const std::uint8_t* d, std::size_t size, Carry& c) noexcept {
    if (W::TypeOf(d, size) != kTypeCarry || size < kCarryHead) return false;
    const std::uint8_t n = d[6], b = d[7];
    if (n > kCarryMax || b > 1 || size != kCarryHead + n * kCarryItem) return false;
    using namespace W::detail;
    std::size_t at = 8;
    Carry x;
    x.n = n, x.complete = b == 1;
    x.serial = G32(d, at), x.epoch = G32(d, at), x.seq = G32(d, at);
    for (unsigned i = 0; i < n; ++i) {
        CarryItem& y = x.it[i];
        y.slot = G16(d, at), y.sid = G16(d, at), y.code = G32(d, at), y.where = G8(d, at), y.life = G8(d, at), y.flags = G16(d, at);
        if (y.where < 1 || y.where > 5) return false;
    }
    c = x;
    return true;
}
// Where a piece of hers is from her own read (DSBaggage2 +0x80 held, +0x90 its holder slot: +0 carrier type, +1 slot type;
// EDSBaggage2CarrierType 1 Sam, 6 a postbox, 7 a terminal, 8 a MULE, 9 a MULE post, 0xC the ground, 0xD .. 0x14 the game's
// storages (the auto-delivery carrier, the terminal shelf, a warehouse, mission delivered, the private room, area change, ...)).
// A piece in a storage, on a terminal or delivered is not carried (her CARRY leaves it out: a delivery in her sandbox ends the
// hold; r15 B3 deletes his held piece for a sandbox delivery). Any other holder is one of her vehicles (`cart`: a floating carrier).
inline constexpr std::uint8_t kCarSam = 1, kSlotBackPack = 1;
inline bool StoreCarrier(std::uint8_t carrier) noexcept { return carrier == 0 || (carrier >= 6 && carrier <= 9) || carrier >= 0xC; }
struct HolderIn {
    bool held = false;         // +0x80 == 1
    bool has_holder = false;   // +0x90 not null
    bool holder_read = false;  // the holder slot's +0 / +1 read
    std::uint8_t carrier = 0, slot = 0;
    bool cart = false;         // that carrier is a floating carrier's
    bool delivered = false;    // +0x204 bit 0x80
};
inline CarryWhere CarryWhereOf(const HolderIn& in) noexcept {
    if (in.delivered) return CarryWhere::none;
    if (in.has_holder) {
        if (!in.holder_read) return in.held ? CarryWhere::hips : CarryWhere::none;
        if (in.carrier == kCarSam) return in.slot == kSlotBackPack ? CarryWhere::back : CarryWhere::hips;
        if (StoreCarrier(in.carrier)) return CarryWhere::none;
        return in.cart ? CarryWhere::carrier : CarryWhere::vehicle;
    }
    return in.held ? CarryWhere::hands : CarryWhere::none;
}
// The guest's world epoch: every world-ready rising edge of her game (the mod's own loads, a native death retry, a Knot Space
// return, a private room exit, a pull: whatever drops coop::WorldReady for a moment). Step returns true on a rising edge.
struct EpochCounter {
    bool was = false;
    std::uint32_t epoch = 0;
    bool Step(bool ready) noexcept {
        const bool rise = ready && !was;
        was = ready;
        if (rise) ++epoch;
        return rise;
    }
};
// The host's watch over her world (serial, epoch) from her CARRYs: true when it changed since the last CARRY (the first is none).
struct HerWorldWatch {
    bool known = false;
    std::uint32_t serial = 0, epoch = 0;
    bool See(std::uint32_t s, std::uint32_t e) noexcept {
        const bool changed = known && (s != serial || e != epoch);
        known = true, serial = s, epoch = e;
        return changed;
    }
};
// After her world changed: the item of her first CARRY after it (held-for-her pieces come first: even one cut at 64 lists them) that keeps the hold of `code` (her slot `old_slot`
// before): her same slot first (an edge without a reload keeps her slots), then any item of that NameCode the host answered held
// for (after a reload her slots start over). -1: none: the hold ends, his piece shown again. `used[kCarryMax]` marks the items
// already given to an earlier hold (two holds of one NameCode keep two items, never one).
inline int RecheckMatch(const Carry& c, std::uint16_t old_slot, std::uint32_t code, bool* used) noexcept {
    for (int pass = 0; pass < 2; ++pass)
        for (unsigned i = 0; i < c.n && i < kCarryMax; ++i) {
            const CarryItem& x = c.it[i];
            if ((used && used[i]) || x.code != code || !(x.flags & kCarryHeld)) continue;
            if (pass == 0 && x.slot != old_slot) continue;
            if (used) used[i] = true;
            return static_cast<int>(i);
        }
    return -1;
}

// Her piece's order key before and after her pick-up (the critique's check: a dynamic lost-cargo mission may give her piece an
// order key in her sandbox after the pick-up; cargo_strip / order_cargo_once would then treat it as order cargo).
inline const char* OrderKeyText(std::uint64_t before, bool before_known, std::uint64_t now) noexcept {
    if (!before_known) return now ? "has an order key now (before: not read)" : "has no order key (before: not read)";
    if (before == now) return now ? "the same order key as before" : "no order key, as before";
    return before ? "its order key CHANGED" : "GAINED an order key after her pick-up";
}

}  // namespace st::lostrules
