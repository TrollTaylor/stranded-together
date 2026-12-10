// Dev cargo (docs/debug-actions.md "Dev cargo"; roadmap G27), the pure part: which delivery cargo the dev tools may create on
// Sam, the refusals, the weight budget, and which of the pieces it gave the drop and the pick-up act on. No game memory, no
// Windows: unit-tested in tests/dev_cargo_rules_tests.cpp. The game side is dev_tools.cpp (Op::cargo: the same byte-checked
// CreateAndAddBaggageToPlayer as dev_give; the drop through AddBaggageToTemporaryList + PlaceTemporaryListBaggagesAroundPlayer(1);
// the pick-up through AddBaggageToPlayerByGameActorId), on the game thread, sandboxed saves only (devrules::Tool::world).
//
// Every code below is a DSGameBaggageListItem NameCode (list item +0x34) read from a carrier in the round 37 cargo probe
// (run 20261203-204052-probe-cargo-solo, the story pack's points 10, 11 and 13): list item attribute 0 (+0x3A, not Personal),
// case 0 (+0x3B, Normal), volume +0x3E (0 S, 1 M). They are the orders' own cargo NameCodes; a piece made by NameCode belongs
// to no order (the request carries only the code), so no terminal lists it for delivery (HasCanDeliveryBaggage is per order).
// The weapons and gear are dev_give's (give_rules.hpp): refused here, as dev_give refuses cargo.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "cargo_rules.hpp"
#include "give_rules.hpp"

namespace st::devcargo {

struct Entry {
    std::uint32_t code;  // the baggage NameCode
    const char* name;    // what it is (the order it was carried for), its case and size
    float kg;            // the list item's weight (+0x50) as read
    std::uint8_t kase;   // +0x3B (0 Normal)
    std::uint8_t volume; // +0x3E (0 S, 1 M)
};

// clang-format off
// dev_cargo 1 <n>: n is the 1-based position here (scenario numbers stop at 1e9, several codes are above it).
inline constexpr Entry kAllowed[] = {
    {1214985639u, "Order 1 cargo (Normal M, 15.0 kg)", 15.0f, 0, 1},   // point 10, Order 1 "Smart Drug Delivery": model 2 (Normal M)
    {709475486u, "Order 2 cargo (Normal S, 1.5 kg)", 1.5f, 0, 0},      // point 11, Order 2 "Morphine Delivery" (list item +0x30 200)
    {1366003053u, "Order 5 cargo (Normal S, 5.0 kg)", 5.0f, 0, 0},     // point 13, Order 5 "Rare Metal Delivery" (7 carried)
    {973125284u, "Order 1 cargo A (Normal S, 1.5 kg)", 1.5f, 0, 0},    // point 10 (3 carried)
    {854578786u, "Order 1 cargo B (Normal S, 1.5 kg)", 1.5f, 0, 0},    // point 10
    {158392326u, "Order 1 cargo C (Normal S, 1.5 kg)", 1.5f, 0, 0},    // point 10
    // round 40 (M6 G54): a delivery case of another model, the cargo catalogue's (dev_cargo 5, run 20261203-225142-dev-cargo-solo)
    // ToxicGas example: drawn with its own model (30 PoisonGas) on the partner; volume 3 as the give read it (run
    // 20261204-135152-two-games-cargo-exact). Its SmallDelicate example (1727491467, case 17) is not listed: given the same
    // way it arrived in the world 1262 m from Sam (+0x21 1, no holder), never on him.
    {1634533454u, "ToxicGas cargo (case 18, 30.0 kg)", 30.0f, 18, 3},     // model 30 PoisonGas
};
// clang-format on
inline constexpr int kCount = static_cast<int>(sizeof(kAllowed) / sizeof(kAllowed[0]));

inline const Entry* Find(std::uint32_t code) noexcept {
    for (const Entry& e : kAllowed)
        if (e.code == code) return &e;
    return nullptr;
}
inline const Entry* At(int n) noexcept { return n >= 1 && n <= kCount ? &kAllowed[n - 1] : nullptr; }

inline constexpr const char* kNotListed = "not on the verified list of delivery cargo (docs/debug-actions.md \"Dev cargo\")";
inline constexpr const char* kGearReason = "personal gear (a weapon, tool or equipment): dev_give gives it, not dev_cargo";

// nullptr when the code may be created, else why not.
inline const char* RefuseCode(std::uint32_t code) noexcept {
    if (code == 0) return "no baggage code";
    if (Find(code)) return nullptr;
    if (giverules::Find(code)) return kGearReason;
    if (giverules::IsSpecial(code)) return giverules::kSpecialReason;
    if (code == giverules::kRevolver) return giverules::kStoryReason;
    return kNotListed;
}

// The list item the game's own lookup returned must be cargo: attribute 0 (not Personal) and a delivery case
// (cargorules::DeliveryCase). nullptr = ok.
inline const char* RefuseListItem(std::uint8_t attribute, std::uint8_t kase) noexcept {
    if (attribute != 0) return "the game's list item is Personal (attribute 1): not cargo";
    if (!cargorules::DeliveryCase(kase)) return "the game's list item is not a delivery case";
    return nullptr;
}

// ---------------------------------------------------------------- the ops (dev_cargo <op> ...)
enum class Op : int { none = 0, give = 1, drop = 2, pickup = 3, status = 4, catalogue = 5, give_code = 6, wear = 7, story = 8, dispose = 9, adopt = 10, material = 11 };
inline Op ParseOp(double v) noexcept {
    if (!(v >= 1 && v <= 11) || v != static_cast<double>(static_cast<int>(v))) return Op::none;
    return static_cast<Op>(static_cast<int>(v));
}
inline constexpr const char* kUsage =
    "dev_cargo 1 <n> [count] give list entry n, 2 drop the newest given piece Sam carries, 3 [1] pick the nearest given piece up (1: at any distance), 4 status, "
    "5 the game's cargo catalogue, 6 <code> [count] give by NameCode, 7 <percent> wear the newest given piece Sam carries, "
    "8 <1 body bag | 2 bomb | 3 living cargo> [n] give the catalogue's n-th such piece, 9 delete the newest given piece Sam carries, "
    "10 <code> [1] remember the piece of that NameCode Sam holds (1: the nearest on the ground within 10 m; a seed's piece: 2 drops it, 3 picks it up), "
    "11 <material 1 resins | 2 metals | 3 ceramics | 4 chemicals | 5 special alloys> [n] give the game's n-th raw material piece of that kind";

inline constexpr int kMaxCount = 4;  // pieces a press

// op 1 (n = list entry) or op 6 (n = a NameCode): a giverules::Plan the dev_give machinery sends (one request a piece), within
// max_kg (a piece over the budget is skipped and named). nullptr = a plan (maybe empty), else why the press is refused.
inline const char* BuildPlan(Op op, double n, double count, double max_kg, giverules::Plan* out) noexcept {
    if (!out) return "no plan";
    *out = giverules::Plan{};
    if (!(max_kg > 0)) max_kg = giverules::kDefaultMaxKg;
    const Entry* e = nullptr;
    if (op == Op::give) {
        if (!(n >= 1 && n <= kCount) || n != static_cast<double>(static_cast<int>(n)) || !(e = At(static_cast<int>(n)))) return "dev_cargo 1 <n>: n is 1..7 (docs/debug-actions.md \"Dev cargo\")";
    } else if (op == Op::give_code) {
        if (!(n >= 1 && n <= 4294967295.0) || n != static_cast<double>(static_cast<std::uint32_t>(n))) return "dev_cargo 6 <baggage code> [count]";
        if (const char* why = RefuseCode(static_cast<std::uint32_t>(n))) return why;
        e = Find(static_cast<std::uint32_t>(n));
    } else {
        return kUsage;
    }
    const int k = count >= 1 && count <= kMaxCount && count == static_cast<double>(static_cast<int>(count)) ? static_cast<int>(count)
                  : count == 0                                                                              ? 1
                                                                                                            : -1;
    if (k < 1) return "count 1..4";
    out->name = e->name;
    for (int i = 0; i < k; ++i) {
        if (out->kg + e->kg > max_kg + 1e-6) {
            ++out->skipped;
            if (!out->skipped_names[0]) std::snprintf(out->skipped_names, sizeof(out->skipped_names), "%s (%.1f kg)", e->name, static_cast<double>(e->kg));
            continue;
        }
        out->codes[out->n++] = e->code;
        out->kg += e->kg;
    }
    return nullptr;
}

// ---------------------------------------------------------------- round 40 (M6 G55): dev_cargo 7 <percent> (the wear)
// The newest given piece Sam carries gets its contents life (+0x34) and coating (+0x30) set to `percent` of its list item's
// ContentsDurability (+0x54) / CaseDurability (+0x58), the values the game's own rate getters divide (cargorules::CondByte):
// a worn piece for the partner's condition watch (STC1's trailer). 1..100, whole numbers (0 would be a broken piece: not this op).
inline int WearPercent(double v) noexcept {
    return v >= 1 && v <= 100 && v == static_cast<double>(static_cast<int>(v)) ? static_cast<int>(v) : -1;
}
// The value written for a durability (the list item's u32); < 0 when the durability is 0 (nothing to wear: refused).
inline double WearValue(int percent, std::uint32_t durability) noexcept {
    if (percent < 1 || percent > 100 || durability == 0) return -1.0;
    return static_cast<double>(durability) * percent / 100.0;
}

// ---------------------------------------------------------------- round 40 (M6 G51-G53): dev_cargo 8 / 9 (story cargo)
// dev_cargo 8 <kind> [n]: one piece of story cargo (1 a body bag: case 6; 2 a bomb: contents byte 3; 3 living cargo: case 16;
// cargorules::StoryOf), not Personal, picked from the game's own baggage list (the cargo catalogue's map): the n-th (1-based,
// default 1) by ascending NameCode, so a run picks the same piece each time. Made by NameCode like dev_cargo 6, it belongs to no
// order (no terminal takes it, no order timer runs for it). One piece a press, outside the weight budget (a body bag is 45 kg).
// dev_cargo 9: the newest given piece Sam carries is deleted with the game's own DeleteBaggage (cargo_strip.cpp's verified
// path): the host's bomb "disposed" / body bag "gone" for the ORD1 cargo events (order_rules.hpp CargoTrack) without a tar
// belt or an incinerator. Both sandboxed saves only (the dev tools' world tier).
inline cargorules::Story StoryKindOf(double v) noexcept {
    if (v == 1) return cargorules::Story::body_bag;
    if (v == 2) return cargorules::Story::bomb;
    if (v == 3) return cargorules::Story::living;
    return cargorules::Story::none;
}
inline constexpr int kMaxStoryNth = 64;
// n as given (0: 1); -1 when not 1..kMaxStoryNth.
// Round 45 (M10 G80 phase B, dev_cargo 11): a raw material kind 1..5 (the contribution's m[] order: 1 resins, 2 metals,
// 3 ceramics, 4 chemicals, 5 special alloys), else 0.
inline int MaterialOf(double v) noexcept {
    return v >= 1 && v <= 5 && v == static_cast<double>(static_cast<int>(v)) ? static_cast<int>(v) : 0;
}
inline int StoryNth(double v) noexcept {
    if (v == 0) return 1;
    return v >= 1 && v <= kMaxStoryNth && v == static_cast<double>(static_cast<int>(v)) ? static_cast<int>(v) : -1;
}
// A list item of that kind (attribute +0x3A 0, case +0x3B, contents +0x3C).
inline bool StoryMatch(cargorules::Story want, std::uint8_t attr, std::uint8_t kase, std::uint8_t contents) noexcept {
    return want != cargorules::Story::none && attr == 0 && cargorules::StoryOf(kase, contents) == want;
}
// The matching NameCodes (sorted here, ascending) -> the nth one's index, -1 when there are fewer.
inline int PickStory(std::uint32_t* codes, int n, int nth) noexcept {
    for (int i = 1; i < n; ++i) {
        const std::uint32_t v = codes[i];
        int j = i - 1;
        while (j >= 0 && codes[j] > v) {
            codes[j + 1] = codes[j];
            --j;
        }
        codes[j + 1] = v;
    }
    return nth >= 1 && nth <= n ? nth - 1 : -1;
}

// ---------------------------------------------------------------- the pieces it gave (the drop and the pick-up)
// One DSBaggage2 of the baggage manager's array that a dev_cargo press created ([mgr] +0x20 + i * 0x240), as read now.
struct Piece {
    std::uint32_t index = 0;
    std::uint8_t use = 0;     // +0x21: 0 free (gone), 2 on Sam (dev_give's runs), 1 in the world [observed for unheld pieces]
    bool held = false;        // +0x80 == 1: on a holder (+0x90)
    std::uint8_t holder_kind = 0;  // holder +1 when held (Sam's back: 1)
    bool same_item = true;    // +0x28 is still the list item it was created with (the slot was not reused)
    double dist = 1e9;        // from Sam, m
};

inline constexpr double kOnSamM = 4.0;     // a held piece this close is on Sam (dev_give: 1.3-2.6 m)
inline constexpr double kPickupM = 10.0;   // a piece on the ground this close may be picked up

// PlaceTemporaryListBaggagesAroundPlayer's step 0x142CD9070 with its u8 set: a held piece is put down unless its holder's kind
// (holder +1) is excluded: kind - 10 in the mask 0xF000000007FE21FF (kind 10..73), kind 0x4D, kind 0x25..0x44 [observed].
inline bool PlaceTakesHolder(std::uint8_t kind) noexcept {
    const std::uint8_t k = static_cast<std::uint8_t>(kind - 10u);
    if (k <= 0x3F && ((0xF000000007FE21FFull >> k) & 1u)) return false;
    if (kind == 0x4D) return false;
    if (static_cast<std::uint8_t>(kind - 0x25u) <= 0x1F) return false;
    return true;
}
// The baggage manager's request consumer 0x142C95530 handles an add-to-player request (type 1) for a piece whose +0x21 is
// 1, 2 or 8 only [observed].
inline bool PickupTakesState(std::uint8_t use) noexcept { return use == 1 || use == 2 || use == 8; }

// The newest piece (the highest position in `p`: the pieces are kept in the order they arrived) on Sam that the drop can put
// down: -1 when none, *why says which rule stopped it.
inline int PickDrop(const Piece* p, int n, const char** why) noexcept {
    const char* w = "no piece given by dev_cargo is in the game any more";
    for (int i = n - 1; i >= 0; --i) {
        if (!p[i].use || !p[i].same_item) continue;
        if (!p[i].held || p[i].dist > kOnSamM) {
            w = "no given piece is on Sam (all on the ground?)";
            continue;
        }
        if (!PlaceTakesHolder(p[i].holder_kind)) {
            w = "the piece's holder kind is one the game's place step skips";
            continue;
        }
        return i;
    }
    if (why) *why = w;
    return -1;
}
// The wear's piece (round 40 G55): the newest given piece on Sam (held, within kOnSamM), whatever its holder kind: -1 when none.
inline int PickWear(const Piece* p, int n, const char** why) noexcept {
    const char* w = "no piece given by dev_cargo is in the game any more";
    for (int i = n - 1; i >= 0; --i) {
        if (!p[i].use || !p[i].same_item) continue;
        if (!p[i].held || p[i].dist > kOnSamM) {
            w = "no given piece is on Sam (all on the ground?)";
            continue;
        }
        return i;
    }
    if (why) *why = w;
    return -1;
}
// The nearest piece not on a holder within kPickupM whose state the add-to-player request takes: -1 when none. Round 40 (M6
// G51): `any_distance` (dev_cargo 3 1) drops the 10 m limit: a given body bag the game put far from Sam (run
// 20261204-145322: 1262 m away, on no holder) is asked onto him by its id like any other.
inline int PickPickup(const Piece* p, int n, const char** why, bool any_distance = false) noexcept {
    const char* w = "no piece given by dev_cargo is in the game any more";
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (!p[i].use || !p[i].same_item) continue;
        if (p[i].held) {
            w = "every given piece is on a holder (Sam): drop one first";
            continue;
        }
        if (!any_distance && p[i].dist > kPickupM) {
            if (best < 0) w = "no given piece on the ground within 10 m";
            continue;
        }
        if (!PickupTakesState(p[i].use)) {
            if (best < 0) w = "the piece's state (+0x21) is not one the game's add-to-player request takes";
            continue;
        }
        if (best < 0 || p[i].dist < p[best].dist) best = i;
    }
    if (best < 0 && why) *why = w;
    return best;
}

}  // namespace st::devcargo
