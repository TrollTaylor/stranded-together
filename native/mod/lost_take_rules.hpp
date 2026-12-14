// Round 50 (r14, Discord "Guest picking up Lost Cargo is not synced on world pickup"): lost_take, the pure part.
//
// A piece lying in both worlds (the host's save piece and her sandbox copy of it: a "twin") that the GUEST picks up in her
// sandbox. Before this, the host's table refused her claim (only his order cargo is handed over: handover_rules.hpp
// Proxyable) and his piece stayed visible and pickable on his ground: two players each had "the same" piece. With lost_take
// (both games, CAPS3 kCap3LostTake) his piece is HELD for her: hidden where it lies (the game's Entity SetVisible), his
// pick-up of it refused by the game's own can-move check, nothing deleted, nothing moved until she puts hers down:
//   * she puts hers down: his piece is moved to her piece's place with the game's baggage transform setter and shown; from
//     then it is #36's moved piece (world_cargo's Gives): his pick-up of it asks her game to delete hers (TAKE).
//   * her piece left her Sam some other way (delivered, put in a vehicle, a locker): his piece is shown again where it lay
//     (phase 2, deleting it from his world, needs the user's yes).
//   * the link went, her world was loaded again, the session ended: shown again where it lay.
//   * his world was loaded again: forgotten (his piece lies where his save has it).
//   * he picked it up anyway (the refusal did not apply): the hold ends, her copy is asked to go (TAKE).
// Pure: no game reads, no sockets (the caller reads, hides, moves and sends).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "world_cargo_rules.hpp"

namespace st::lostrules {

namespace W = st::wcargorules;

inline constexpr unsigned kHoldMax = 8;               // pieces held for her at once
inline constexpr double kHideEveryMs = 2000;           // his held piece's entity hidden again (the game may stream a new one in)
inline constexpr double kGoneGraceMs = 3000;           // her piece missing from her fresh census this long: it left her Sam
inline constexpr double kOrderCheckMs = 5000;          // her piece's order key (+0xB0) read again this long after her pick-up
inline constexpr std::uint8_t kCaseNormal = 0;         // the piece's case: 0 a normal case; 1 body bag, 2 bomb, 3 living cargo

// Why his piece is (not) held for her pick-up of her copy.
enum class Why : std::uint8_t { ok = 0, off, no_peer, order, hazard, not_found, his_held, owned, full, already };
inline const char* WhyText(Why w) noexcept {
    switch (w) {
        case Why::ok: return "held for her";
        case Why::off: return "lost_take is off here";
        case Why::no_peer: return "her build does not take it (no kCap3LostTake in her CAPS3)";
        case Why::order: return "his order cargo: the hand-over's rules (G69) decide";
        case Why::hazard: return "a body bag, a bomb or living cargo: never held";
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
    std::uint8_t kase = 0;     // the census' case byte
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
    if (in.kase != kCaseNormal) return Why::hazard;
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
// One hold's step (`missing_ms` is kept by the caller: the first time her piece was missing, < 0 not missing).
inline Step StepOf(Hold& x, Her her, W::Where his, double now) noexcept {
    if (his == W::Where::on_sam || his == W::Where::shared_vehicle) return Step::took;
    if (his != W::Where::ground) return Step::show;  // not readable / elsewhere: nothing more to hold
    if (her == Her::dropped) return Step::move;
    if (her == Her::missing) {
        if (x.missing_ms < 0) x.missing_ms = now;
        if (now - x.missing_ms >= kGoneGraceMs) return Step::show;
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
// census, the hold list after her reload: not built).
//   picked (type 14, the host to the guest; a = Picked): 8 u16 her slot, 10 u16 sid (0 none), 12 u32 code.      16 B
inline constexpr std::uint8_t kTypePicked = 14;
inline constexpr std::size_t kPickedSize = 16;
enum class Picked : std::uint8_t {
    held = 1,      // his piece is hidden and held for her
    not_his = 2,   // no piece of his at that place (hers only): nothing in his world
    refused = 3,   // not held (order cargo, a hazard, his piece not on his ground, too many)
    released = 4,  // the hold ended (moved to her drop, shown again, or he took it)
};
inline const char* PickedText(Picked p) noexcept {
    switch (p) {
        case Picked::held: return "his piece is hidden and held for her";
        case Picked::not_his: return "no piece of his lies there: nothing in his world";
        case Picked::refused: return "not held";
        case Picked::released: return "the hold ended";
    }
    return "?";
}
struct PickedMsg {
    Picked verdict = Picked::refused;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
};
inline std::size_t EncodePicked(const PickedMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t v = static_cast<std::uint8_t>(m.verdict);
    if (!out || cap < kPickedSize || v < 1 || v > 4) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypePicked), v, 0);
    P16(out, at, m.her_idx), P16(out, at, m.sid), P32(out, at, m.code);
    return at;
}
inline bool DecodePicked(const std::uint8_t* d, std::size_t size, PickedMsg& m) noexcept {
    if (W::TypeOf(d, size) != kTypePicked || size != kPickedSize) return false;
    const std::uint8_t v = d[6];
    if (v < 1 || v > 4) return false;
    using namespace W::detail;
    std::size_t at = 8;
    PickedMsg x;
    x.verdict = static_cast<Picked>(v);
    x.her_idx = G16(d, at), x.sid = G16(d, at), x.code = G32(d, at);
    m = x;
    return true;
}

// Her piece's order key before and after her pick-up (the critique's check: a dynamic lost-cargo mission may give her piece an
// order key in her sandbox after the pick-up; cargo_strip / order_cargo_once would then treat it as order cargo).
inline const char* OrderKeyText(std::uint64_t before, bool before_known, std::uint64_t now) noexcept {
    if (!before_known) return now ? "has an order key now (before: not read)" : "has no order key (before: not read)";
    if (before == now) return now ? "the same order key as before" : "no order key, as before";
    return before ? "its order key CHANGED" : "GAINED an order key after her pick-up";
}

}  // namespace st::lostrules
