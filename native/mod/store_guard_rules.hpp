// Round 43 (M9 G70 + G72 phase 1, docs/coop-session.md "Lockers, posts and recycling"): the guest's storage refusals, the pure
// part.
//
// Her private locker, the shared locker, a postbox's contents, a MULE post's (camp) loot and the terminal's recycling belong to
// each world: in the host_save=1 guest's sandbox a take copies the host's stored cargo (a duplicate), a store is lost at her next
// reload, a recycle adds materials to her terminal only. store_guard.cpp's detour on the cargo menu's move (the game's
// 0x142D1A590, the one every take / store / recycle of the menu goes through) asks Classify() here for each move: a move that
// touches one of those boxes is refused (the game's own "cannot move" return 3: nothing moves), and one line goes to her game's
// own info log (Text(); the same box not again within kRepeatMs). Her other moves (her Sam, her vehicles, the ground, a
// terminal's order / delivery shelves) are not touched. Unit-tested in tests/store_guard_rules_tests.cpp. No game.
#pragma once
#include <cstddef>
#include <cstdint>

namespace st::sgrules {

// ---------------------------------------------------------------- the game's enums (EDSBaggage2CarrierType / SlotType, RE'd)
inline constexpr std::uint8_t kCarSam = 1, kCarPost = 6, kCarTerminal = 7, kCarMule = 8, kCarMulePost = 9, kCarGround = 0xC,
                              kCarPrivateRoom = 0x11;
inline constexpr std::uint8_t kSlotBackPack = 1, kSlotPrivate = 0x13, kSlotPublic = 0x14, kSlotPublicReceived = 0x15,
                              kSlotShelfOrder = 0x1D, kSlotShelfDonation = 0x1E, kSlotShelfBridgesDonation = 0x1F, kSlotShelfCommit = 0x22;
inline constexpr std::uint32_t kRefused = 3;      // the menu move's own "refused" return (its early-outs return 3)
inline constexpr unsigned kListMax = 7832;        // the baggage manager's slots: a move list never holds more
inline constexpr double kRepeatMs = 5000.0;       // the same box's line not again within this (the menu tries a move twice)

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_host, off_switch, off_host_save };
inline Gate GateOf(int role, bool host_save, bool store_guard) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (role == 1) return Gate::off_host;  // the host's boxes are his own world's: never touched
    if (!store_guard) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_host: return "off (the host: his lockers and posts are his own world's)";
        case Gate::off_switch: return "off (store_guard=0)";
        case Gate::off_host_save: return "off (host_save=0: each game plays its own save)";
    }
    return "?";
}

// ---------------------------------------------------------------- what a slot is
struct Loc {
    std::uint8_t carrier = 0, slot = 0;  // the slot's +0 carrier type, +1 slot type
};
enum class Box : std::uint8_t { none = 0, locker, shared, post, mule, recycle, donation };
inline constexpr unsigned kBoxes = 7;
inline Box BoxOf(Loc l) noexcept {
    if (l.slot == kSlotShelfDonation) return Box::recycle;  // the terminal's recycle shelf (the menu's Recycle and Top_Recycle)
    if (l.slot == kSlotShelfBridgesDonation) return Box::donation;
    if (l.carrier == kCarMulePost || l.carrier == kCarMule) return Box::mule;  // a camp's post, a MULE's own pack
    if (l.carrier == kCarPost) return Box::post;
    if (l.slot == kSlotPrivate || l.carrier == kCarPrivateRoom) return Box::locker;
    if (l.slot == kSlotPublic || l.slot == kSlotPublicReceived) return Box::shared;
    return Box::none;
}
inline const char* BoxName(Box b) noexcept {
    switch (b) {
        case Box::none: return "none";
        case Box::locker: return "private locker";
        case Box::shared: return "shared locker";
        case Box::post: return "postbox";
        case Box::mule: return "MULE post";
        case Box::recycle: return "recycle";
        case Box::donation: return "donation";
    }
    return "?";
}

// ---------------------------------------------------------------- a move
enum class Kind : std::uint8_t { none = 0, take, store, recycle };
struct Verdict {
    Kind kind = Kind::none;
    Box box = Box::none;
    bool Refused() const noexcept { return kind != Kind::none; }
};
// pieces: where each piece of the move lies now (its slot); dst: the slot it goes to. A move into one of the boxes is a store
// (into the recycle / donation shelf: a recycle); a move out of one is a take. A piece already on the recycle shelf going back
// (the menu's undo) is not refused. A move with a piece whose slot is unknown (n_unknown) is judged on the others.
inline Verdict Classify(const Loc* pieces, std::size_t n, Loc dst) noexcept {
    Verdict v;
    const Box d = BoxOf(dst);
    if (d == Box::recycle || d == Box::donation) return v.kind = Kind::recycle, v.box = d, v;
    if (d != Box::none) return v.kind = Kind::store, v.box = d, v;
    for (std::size_t i = 0; i < n; ++i) {
        const Box s = BoxOf(pieces[i]);
        if (s == Box::none || s == Box::recycle || s == Box::donation) continue;
        return v.kind = Kind::take, v.box = s, v;
    }
    return v;
}

// ---------------------------------------------------------------- her info-log line
inline const char* Text(Verdict v) noexcept {
    if (v.kind == Kind::recycle)
        return v.box == Box::donation ? "Co-op: donations belong to the host's world. Nothing was donated."
                                      : "Co-op: recycling belongs to the host's world. Nothing was recycled.";
    const bool take = v.kind == Kind::take;
    switch (v.box) {
        case Box::locker: return take ? "Co-op: the private locker belongs to the host's world. Nothing was taken." : "Co-op: the private locker belongs to the host's world. Nothing was stored.";
        case Box::shared: return take ? "Co-op: the shared locker belongs to the host's world. Nothing was taken." : "Co-op: the shared locker belongs to the host's world. Nothing was stored.";
        case Box::post: return take ? "Co-op: this postbox belongs to the host's world. Nothing was taken." : "Co-op: this postbox belongs to the host's world. Nothing was stored.";
        case Box::mule: return take ? "Co-op: MULE loot belongs to the host's world. Nothing was taken." : "Co-op: MULE posts belong to the host's world. Nothing was stored.";
        default: break;
    }
    return "";
}
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::none: return "allowed";
        case Kind::take: return "take";
        case Kind::store: return "store";
        case Kind::recycle: return "recycle";
    }
    return "?";
}

// One line per refusal: the same box and kind not again within kRepeatMs (the menu asks the move more than once per press).
struct Throttle {
    double last[4][kBoxes] = {};
    bool seen[4][kBoxes] = {};
    bool Allow(Verdict v, double now_ms) noexcept {
        const unsigned k = static_cast<unsigned>(v.kind), b = static_cast<unsigned>(v.box);
        if (k >= 4 || b >= kBoxes || v.kind == Kind::none) return false;
        if (seen[k][b] && now_ms - last[k][b] < kRepeatMs && now_ms >= last[k][b]) return false;
        seen[k][b] = true, last[k][b] = now_ms;
        return true;
    }
};

// Counts per kind (the status line).
struct Counts {
    unsigned take = 0, store = 0, recycle = 0, lines = 0, faults = 0;
    void Add(Kind k) noexcept {
        if (k == Kind::take) ++take;
        else if (k == Kind::store) ++store;
        else if (k == Kind::recycle) ++recycle;
    }
    unsigned Total() const noexcept { return take + store + recycle; }
};

// The census's fingerprint (op 1: her inventory and boxes unchanged by a refused move): FNV-1a over each piece in use (its
// index, its slot's carrier and slot type, its slot pointer's low 32 bits).
inline std::uint32_t Fnv(std::uint32_t h, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) h = (h ^ ((v >> (8 * i)) & 0xFFu)) * 16777619u;
    return h;
}
inline constexpr std::uint32_t kFnvSeed = 2166136261u;

// ---------------------------------------------------------------- round 50 (r14): the carried passenger's cargo menu moves
// Discord "the passenger ... can throw the stack out of the ride": while our Sam rides as the carried passenger (ride_together),
// the game's menu is open (the input block is lifted there) and its cargo screen can put his pieces on the road or swap them with
// the vehicle's carrier. ride_cargo_guard=1 (both games: the host or the guest can be the passenger) refuses, with the menu's own
// "refused" return, every move that is not inside his own carrier (carrier type kCarSam both ends): to the ground, onto the
// vehicle (or any other carrier), from the vehicle (or any other carrier) onto him. Rearranging his own pack stays allowed.
enum class RideMove : std::uint8_t { none = 0, to_ground, to_other, from_other };
struct RideIn {
    bool guard = false;    // ride_cargo_guard=1 and the hook installed
    bool carried = false;  // our Sam is carried as the passenger now
};
// pieces: the slots the pieces lie in (unknown slots skipped); dst: the destination slot.
inline RideMove RideMoveOf(const RideIn& in, const Loc* pieces, std::size_t n, Loc dst) noexcept {
    if (!in.guard || !in.carried) return RideMove::none;
    if (dst.carrier == kCarGround) return RideMove::to_ground;
    if (dst.carrier != kCarSam) return RideMove::to_other;
    for (std::size_t i = 0; i < n; ++i)
        if (pieces[i].carrier != kCarSam) return RideMove::from_other;
    return RideMove::none;
}
inline const char* RideMoveName(RideMove m) noexcept {
    switch (m) {
        case RideMove::none: return "allowed";
        case RideMove::to_ground: return "a put-down to the ground";
        case RideMove::to_other: return "a move off his Sam (onto the vehicle or another carrier)";
        case RideMove::from_other: return "a take onto his Sam from the vehicle or another carrier";
    }
    return "?";
}
// The game's info log (native_ui PostFrom "ride-cargo": one line per 10 s).
inline const char* RideMoveText() noexcept { return "Co-op: you cannot handle cargo while riding as a passenger. Nothing was moved."; }

}  // namespace st::sgrules
