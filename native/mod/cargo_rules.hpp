// The carried cargo on the other screen, the pure part (docs/real-partner-body.md section 39): which carried pieces the
// sender sends and with which model value, and what the receiver draws for that value. No game memory, no Windows:
// unit-tested in tests/cargo_rules_tests.cpp. The game side is partner_gear.cpp (ReadItems, PropForKind) and
// bag_model.cpp (the exact model).
//
// Background (round 14, the user's "fragile still cargo is invisible on host screen. its visible on her own screen"):
// the two hip crates the game draws on Sam's waist slots (carrier slot types 4 / 5) were read and dropped since v0.8. The
// left hip carries a weapon case (case type 2: the game's wsm0 / wmd0 / wla0 weapon case, a dark caged crate), the right
// hip the folding ladder (case type 12: flad, the brown folded ladder). Neither has a cutscene prop; v0.8 drew a white
// delivery case at the hip, which the player never wears, and was taken out. The game draws a carried piece with one of
// the 31 SkinnedModelResources of its baggage config (DSBaggage2Config.ModelResources, EDSBaggage2Model order); round 14
// draws exactly that model on the partner (bag_model.cpp).
//
// The wire: STC1 cargo items keep their model byte. 0..30 is EDSBaggage2Model drawn with a cutscene case prop (unchanged since
// v0.7); kExact | m (0x80..0x9E) is "the baggage config's own model m". A receiver older than round 14 maps any model of
// 31 or more but 0xFF to no prop, so it draws nothing for these (never a white case at the hip).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace st::cargorules {

inline constexpr std::uint8_t kNone = 0xFF;   // no model: not drawn
inline constexpr std::uint8_t kExact = 0x80;  // model byte flag: the baggage config's own model (low bits: EDSBaggage2Model)
inline constexpr unsigned kModels = 31;       // EDSBaggage2Model 0..30 (the baggage config's ModelResources)
// Round 40 (M6 G51): the body bag. The game's chooser draws a case 6 (BodyBag) piece with the config's own
// DeadBodyBagModelResources[0] (DSBaggage2Config +0x258, the branch at 0x142C5AE80), not one of the 31: on the wire it is the
// exact model 31 (kExact | 31 = 0x9F). A receiver before this round maps 0x9F to Draw::none (nothing drawn, as before).
inline constexpr unsigned kBodyBag = 31;
inline constexpr unsigned kDrawModels = 32;   // the exact models a receiver may name: 0..30 and the body bag (31)

// The carrier's slot types the hips hold (left / right waist).
inline bool IsWaist(std::uint8_t slot_type) { return slot_type == 4 || slot_type == 5; }

// The list item's attribute, case type and volume -> EDSBaggage2Model, the v0.7 cutscene-case value (an approximation of
// GameModel below: attribute 1 for personal, volume 3+ clamped to L), kNone when unknown. Round 40 (M6 G54): case 13
// (Delicate) maps like Normal, as the game's chooser does (before, delicate cargo was invisible on the partner).
inline std::uint8_t ModelFromCase(std::uint8_t attr, std::uint8_t kase, std::uint8_t vol) {
    const std::uint8_t size = vol > 2 ? 2 : vol;  // S, M, L (LL: L)
    switch (kase) {
        case 0:                                                                  // Normal (Personal: 4..6)
        case 13: return static_cast<std::uint8_t>((attr == 1 ? 4 : 1) + size);  // Delicate: drawn as Normal (round 40)
        case 1: return 13;                                                       // LiquidOnly: barrel
        case 2: return static_cast<std::uint8_t>(15 + size);                     // Weapon cases wsm0 / wmd0 / wla0
        case 9: return static_cast<std::uint8_t>(vol >= 3 ? 21 : 18 + size);     // Material
        case 10: return 11;                                                      // Cart
        case 12: return 14;                                                      // Ladder (flad)
        case 17: return 27;                                                      // SmallDelicate
        case 18: return 30;                                                      // ToxicGas
        default: return kNone;
    }
}

// Deliveries (Normal, LiquidOnly, Material, Delicate, SmallDelicate, ToxicGas): drawn anywhere with a cutscene case prop.
inline bool DeliveryCase(std::uint8_t kase) {
    switch (kase) {
        case 0: case 1: case 9: case 13: case 17: case 18: return true;
        default: return false;
    }
}

// What the game draws at a hip, for the exact model: the weapon case (case 2) and the folding ladder (case 12). Equipment
// (case 4) and anything else at the hip: kNone (no model known).
inline std::uint8_t WaistModel(std::uint8_t kase, std::uint8_t vol) {
    if (kase != 2 && kase != 12) return kNone;
    return ModelFromCase(0, kase, vol);
}

// The model byte the sender puts in the STC1 cargo item for a carried piece (kNone: not sent). `waist_on`: session.ini
// waist_cargo (default on since round 15, section 39.6), the switch of every exact model. `any_slot`: session.ini
// cargo_cases_any_slot (round 20, F2; default on): a weapon case or folding ladder stacked on the back (slot type 1) is sent as
// well (the game draws it stacked there; before, only the hip pieces were sent and a piece the game re-stacked onto the back
// vanished on the partner). The arms (2 / 3) and hands (6 / 7) stay unsent until a run has seen them drawn (round 20 review:
// a ladder in a hand would also be drawn as the held_items ladder clone). Equipment (case 4) and the rest stay unsent.
inline std::uint8_t SendModel(std::uint8_t slot_type, std::uint8_t attr, std::uint8_t kase, std::uint8_t vol, bool waist_on, bool any_slot = false) {
    if (DeliveryCase(kase)) return ModelFromCase(attr, kase, vol);
    if (!waist_on || !(IsWaist(slot_type) || (any_slot && slot_type == 1))) return kNone;
    const std::uint8_t m = WaistModel(kase, vol);
    return m == kNone ? kNone : static_cast<std::uint8_t>(kExact | m);
}

// The receiver: the exact model a cargo item names (0..30, or 31 the body bag since round 40 G51), or -1 (a cutscene-prop
// model, or none).
inline int ExactModel(std::uint8_t model) {
    if (model == kNone || !(model & kExact)) return -1;
    const unsigned m = model & 0x7Fu;
    return m < kDrawModels ? static_cast<int>(m) : -1;
}

// What the receiver draws for a cargo item's model byte (partner_gear.cpp PropForKind). `waist_on`: session.ini waist_cargo.
enum class Draw : std::uint8_t {
    none,       // nothing: waist_cargo off for an exact model, or a value no receiver knows (31..0xFE but an exact model)
    cutscene,   // 0..30: the cutscene case prop of that EDSBaggage2Model (v0.7)
    unknown,    // kNone: the sender knew no model: the generic M case (v0.7)
    exact,      // kExact | m: the baggage config's own model m (bag_model.cpp)
};
inline Draw ReceiverDraw(std::uint8_t model, bool waist_on) {
    if (ExactModel(model) >= 0) return waist_on ? Draw::exact : Draw::none;
    if (model < kModels) return Draw::cutscene;
    return model == kNone ? Draw::unknown : Draw::none;
}

// A short name of an EDSBaggage2Model for the log (the enum's own names, table 0x143DD0D50; the hip crates with their mesh).
inline const char* ModelName(unsigned m) {
    switch (m) {
        case 0: return "None";
        case 1: return "NormalSmall";
        case 2: return "NormalMiddle";
        case 3: return "NormalLarge";
        case 4: return "PersonalSmall";
        case 5: return "PersonalMiddle";
        case 6: return "PersonalLarge";
        case 7: return "PostBuilder";
        case 8: return "ZiplineBuilder";
        case 9: return "BridgeBuilder";
        case 10: return "MuleBaggage";
        case 11: return "Cart";
        case 12: return "OpenedCart";
        case 13: return "Barrel";
        case 14: return "folding ladder (flad)";
        case 15: return "weapon case S (wsm0)";
        case 16: return "weapon case M (wmd0)";
        case 17: return "weapon case L (wla0)";
        case 18: return "MaterialSmall";
        case 19: return "MaterialMiddle";
        case 20: return "MaterialLarge";
        case 21: return "MaterialBarrel";
        case 22: return "BombBarrel";
        case 23: return "ArmShield";
        case 24: return "WaistShield";
        case 25: return "LeftShieldLv2";
        case 26: return "RightShieldLv2";
        case 27: return "SmallDelicate";
        case 28: return "HeatParts";
        case 29: return "HalfLifeCube";
        case 30: return "PoisonGas";
        case kBodyBag: return "DeadBodyBag";  // round 40 (G51): DeadBodyBagModelResources[0]
        default: return "?";
    }
}

// ---------------------------------------------------------------- round 40 (M6 G54): every piece with the game's own model
// The game picks a carried piece's model in FUN_142C5AD70(config, list item, personal) (wrapper FUN_142C5ACC0, which first
// looks the NameCode up in a per-code override table of the baggage manager, +0x46DFB0 count / +0x46DFB8 data, and returns
// that entry's model resource when set; the override is not mirrored here). `personal` is the DSBaggage2's flags +0x204
// bit 5 (read at 0x142C4A21F before the call at 0x142C4A235). The list item gives the NameCode (+0x34), the case type
// (+0x3B), the contents byte (+0x3C: 3 a bomb) and the volume (+0x3E). GameModel is that chooser, branch for branch, as an
// EDSBaggage2Model; case 6 BodyBag: kBodyBag (31, the config's DeadBodyBagModelResources[0], round 40 G51); kNone for a case
// type the game does not have.
inline bool SmallMaterialCode(std::uint32_t c) {
    return c == 0x093F5C71u || c == 0x7B54DF72u || c == 0x68042C86u || c == 0x1A6FAF85u || c == 0x4EA5CB6Eu || c == 0x3CCE486Du;
}
inline bool HalfLifeCode(std::uint32_t c) {
    return c == 0x03E867FCu || c == 0x7183E4FFu || c == 0x62D3170Bu || c == 0x10B89408u || c == 0x4472F0E3u || c == 0x361973E0u;
}
inline bool NeverPersonalCode(std::uint32_t c) { return c == 0x1A8B69F4u || c == 0x4E410D1Fu || c == 0x3C2A8E1Cu; }

inline std::uint8_t GameModel(std::uint8_t kase, std::uint8_t vol, std::uint8_t contents, bool personal, std::uint32_t name_code) {
    if (SmallMaterialCode(name_code)) return 18;  // MaterialSmall
    if (HalfLifeCode(name_code)) return 29;       // HalfLifeCube
    if (kase == 18) return 30;                    // ToxicGas: PoisonGas
    if (vol == 3) {
        if (kase == 9) return 21;      // MaterialBarrel
        if (contents == 3) return 22;  // BombBarrel
        return 13;                     // Barrel
    }
    switch (kase) {
        case 1: return 13;                                                              // LiquidOnly: Barrel
        case 2: return static_cast<std::uint8_t>(vol == 0 ? 15 : vol == 1 ? 16 : 17);  // Weapon cases
        case 6: return static_cast<std::uint8_t>(kBodyBag);                             // BodyBag: DeadBodyBagModelResources[0] (G51)
        case 9:
            if (vol <= 2) return static_cast<std::uint8_t>(18 + vol);  // MaterialSmall / Middle / Large
            break;
        case 10: return 11;  // Cart
        case 11: return 7;   // ConstractionMachine: PostBuilder
        case 12: return 14;  // Ladder (flad)
        case 17:
            if (vol == 0) return 27;  // SmallDelicate
            break;
        default: break;
    }
    if (kase > 18) return kNone;  // a case type the game does not have
    // the default branch: Normal (0), Delicate (13), LivingThing (16), a Material / SmallDelicate of another volume
    const bool p = personal && !NeverPersonalCode(name_code);
    if (vol == 1) return p ? 5 : 2;
    if (vol == 2) return p ? 6 : 3;
    return p ? 4 : 1;
}

// The carrier's slot types a piece is sent from with the exact model: the back (1), the arms (2 / 3), the hips (4 / 5), the
// hands (6 / 7) (partner_gear.cpp BuildFrame anchors each).
inline bool CarrySlot(std::uint8_t slot_type) { return slot_type >= 1 && slot_type <= 7; }
inline bool IsArm(std::uint8_t slot_type) { return slot_type == 2 || slot_type == 3; }
inline bool IsHand(std::uint8_t slot_type) { return slot_type == 6 || slot_type == 7; }

// The pieces drawn with the exact model: every delivery (DeliveryCase), LivingThing (16), the weapon cases (2), the
// construction machine (11), the folding ladder (12) and (round 40 G51) the body bag (6, model kBodyBag). Equipment (4) and
// the rest stay unsent; the cart (10) is towed.
inline bool ExactCase(std::uint8_t kase) { return DeliveryCase(kase) || kase == 2 || kase == 6 || kase == 11 || kase == 12 || kase == 16; }

// One carried piece as the sender reads it (partner_gear.cpp ReadItems).
struct Piece {
    std::uint8_t slot_type = 0;   // carrier slot type (1 back, 2 / 3 arms, 4 / 5 hips, 6 / 7 hands)
    std::uint8_t attr = 0;        // list item +0x3A
    std::uint8_t kase = 0;        // list item +0x3B
    std::uint8_t vol = 0;         // list item +0x3E
    std::uint8_t contents = 0;    // list item +0x3C
    bool personal = false;        // DSBaggage2 +0x204 bit 5 (unread: attribute 1)
    std::uint32_t name_code = 0;  // list item +0x34
};

// The model byte the sender puts in the STC1 cargo item (kNone: not sent). `partner_exact`: the partner's newest frame
// carries wire::kGearCargoExactCap. Without it (a build before round 40, or the partner's waist_cargo / cargo_exact off) the
// value is v0.7's / round 20's (SendModel), so an older receiver gets exactly what it always did. With it: kExact | GameModel
// for every ExactCase piece on any CarrySlot, the arms and hands too, but a ladder in a hand (the held_items clone draws it,
// round 20 review). Our own waist_cargo stays the switch of every exact model.
inline std::uint8_t SendModelFor(const Piece& p, bool waist_on, bool any_slot, bool partner_exact) {
    if (!partner_exact || !waist_on) return SendModel(p.slot_type, p.attr, p.kase, p.vol, waist_on, any_slot);
    if (!CarrySlot(p.slot_type) || !ExactCase(p.kase)) return kNone;
    if (IsHand(p.slot_type) && p.kase == 12) return kNone;
    const std::uint8_t m = GameModel(p.kase, p.vol, p.contents, p.personal, p.name_code);
    return m >= kDrawModels ? kNone : static_cast<std::uint8_t>(kExact | m);
}

// The receiver's fallback when a cargo item's exact model cannot be drawn (bag_model.cpp not available, or the model refused
// for the session: no mesh): the cutscene-case value of the same model (v0.7's prop where one exists); kNone for anything
// else and for the hip crates (the weapon cases 15-17 and the ladder 14: a white delivery case at the hip is what round 14
// took out) and the body bag (no case prop is a body: round 40 G51).
inline std::uint8_t CutsceneFallback(std::uint8_t model) {
    const int m = ExactModel(model);
    return m < 0 || m >= static_cast<int>(kModels) || (m >= 14 && m <= 17) ? kNone : static_cast<std::uint8_t>(m);
}

// ---------------------------------------------------------------- round 40 (M6 G51-G53): story cargo
// What kind of story cargo a list item is, from its case (+0x3B) and contents byte (+0x3C) as the cargo catalogue reads them
// (run 20261204-135740: case 6 BodyBag, 10 items of volume 4+, e.g. 506360244 45 kg; case 16 LivingThing, 7 items of volume
// 2 with contents 6, e.g. 1382690150 28 kg); the contents byte 3 is the game's bomb (its chooser draws a volume 3 piece with
// it as 22 BombBarrel). All three are DSBaggage2 pieces with a list item (not attached entities): drawn on the partner with
// GameModel's model (the body bag kBodyBag, a bomb barrel 22, living cargo by size) and covered by Classify.
enum class Story : std::uint8_t { none = 0, body_bag = 1, bomb = 2, living = 3 };
inline constexpr std::uint8_t kContentsBomb = 3, kContentsLiving = 6;
inline Story StoryOf(std::uint8_t kase, std::uint8_t contents) noexcept {
    if (kase == 6) return Story::body_bag;
    if (kase == 16) return Story::living;
    if (contents == kContentsBomb) return Story::bomb;
    return Story::none;
}
inline const char* StoryName(Story s) noexcept {
    switch (s) {
        case Story::none: return "-";
        case Story::body_bag: return "body bag";
        case Story::bomb: return "bomb";
        case Story::living: return "living cargo";
    }
    return "?";
}
// A duplicate of one of these in her world is a second necrosis or a second timer (M6's goal: never): the host's even
// without an order link (Classify's hazard).
inline bool Hazard(Story s) noexcept { return s == Story::body_bag || s == Story::bomb; }

// ---------------------------------------------------------------- round 40 (M6 G50): her copy of the host's order cargo
// The guest loads the host's save, so her Sam carries a copy of every piece his carried at save time, the order cargo too
// (probe R2: identical carriers). The user's cargo model: she keeps her own pack (equipment, materials, her non-order cargo);
// only ORDER cargo is the host's, so her copies of it are stripped after each load (cargo_strip.cpp, the game's own
// DeleteBaggage), or locked when a strip would break her copy of the order. A piece is read from the baggage manager's array
// (+0x80 == 1 held by Sam, +0xB0 the order) and its DSGameBaggageListItem (+0x3A attribute, +0x3B case, +0x3E volume).

// What a held piece is.
enum class Verdict : std::uint8_t {
    personal,   // list item attribute not 0 (Personal and the like): her own gear, kept
    gear,       // a gear case (weapon case 2, equipment 4, cart 10, folding ladder 12): kept even with an order link
    no_order,   // no order link (+0xB0 0 or not an order id): her non-order cargo, kept
    order,      // attribute 0 and an order link: the host's order cargo
    hazard,     // round 40 (G51 / G52): attribute 0, no order link, but a body bag or a bomb (StoryOf / Hazard): the host's too
};
inline bool GearCase(std::uint8_t kase) noexcept { return kase == 2 || kase == 4 || kase == 10 || kase == 12; }
// The +0xB0 value as an order id: a small non-zero id (the story ids: 20 for Order 2, 60 for Order 5), else 0.
inline std::uint32_t OrderIdOf(std::uint64_t mission_raw) noexcept {
    return mission_raw != 0 && mission_raw <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(mission_raw) : 0;
}
// `contents`: the list item's contents byte (+0x3C; round 40 G52: 3 a bomb). The body bag (case 6), a bomb and living cargo
// (case 16) with an order link are order cargo like any other piece; a body bag or bomb without one is a hazard.
inline Verdict Classify(std::uint8_t attr, std::uint8_t kase, std::uint64_t mission_raw, std::uint8_t contents = 0) noexcept {
    if (attr != 0) return Verdict::personal;
    if (GearCase(kase)) return Verdict::gear;
    if (!OrderIdOf(mission_raw)) return Hazard(StoryOf(kase, contents)) ? Verdict::hazard : Verdict::no_order;
    return Verdict::order;
}
// The host's pieces (her copies are stripped or locked): order cargo and hazards.
inline bool HostOwned(Verdict v) noexcept { return v == Verdict::order || v == Verdict::hazard; }
inline const char* VerdictName(Verdict v) noexcept {
    switch (v) {
        case Verdict::personal: return "personal (kept)";
        case Verdict::gear: return "gear case (kept)";
        case Verdict::no_order: return "no order (kept)";
        case Verdict::order: return "order cargo";
        case Verdict::hazard: return "body bag / bomb, no order (the host's)";
    }
    return "?";
}

// session.ini strip_order_cargo: 0 off (the duplicate is logged only: the control), 1 strip (default), 2 lock.
enum class StripMode : int { off = 0, strip = 1, lock = 2 };
inline StripMode StripModeOf(int v) noexcept { return v == 0 ? StripMode::off : v == 2 ? StripMode::lock : StripMode::strip; }
inline const char* StripModeName(StripMode m) noexcept {
    return m == StripMode::off ? "off (logged only)" : m == StripMode::lock ? "lock" : "strip";
}

// The game's delete request (DeleteBaggage 0x142CD1460, a type 2 request) is consumed only for a piece whose +0x21 is 1, 2
// or 8 (the consumer 0x142C95B54, the same test as the add-to-player request): any other state would be dropped silently.
inline bool DeleteTakesState(std::uint8_t use) noexcept { return use == 1 || use == 2 || use == 8; }

// What the after-load pass does with one held piece.
enum class Act : std::uint8_t {
    keep,      // not order cargo
    logged,    // order cargo, strip_order_cargo=0: left (the duplicate the control run shows)
    strip,     // order cargo: deleted with the game's DeleteBaggage
    lock,      // order cargo left on her Sam: the lock mode, the delete unavailable, or a strip broke this order before
};
// `broken`: a strip took her copy of this piece's order out of progress before (this session). `delete_ok`: the byte checks
// of the delete path passed. `use`: the piece's +0x21. `why` (optional) says why a piece is locked instead of stripped.
inline Act Decide(Verdict v, StripMode mode, bool broken, bool delete_ok, std::uint8_t use, const char** why = nullptr) noexcept {
    const char* w = nullptr;
    Act a = Act::strip;
    if (!HostOwned(v)) a = Act::keep;
    else if (mode == StripMode::off) a = Act::logged, w = "strip_order_cargo=0";
    else if (mode == StripMode::lock) a = Act::lock, w = "strip_order_cargo=2";
    else if (broken) a = Act::lock, w = "a strip broke her copy of this order before";
    else if (!delete_ok) a = Act::lock, w = "the delete path's byte checks failed";
    else if (!DeleteTakesState(use)) a = Act::lock, w = "the piece's state (+0x21) is not one the delete request takes";
    if (why) *why = w;
    return a;
}
inline const char* ActName(Act a) noexcept {
    switch (a) {
        case Act::keep: return "kept";
        case Act::logged: return "LEFT (the duplicate)";
        case Act::strip: return "stripped";
        case Act::lock: return "locked";
    }
    return "?";
}

// Her copy of an order after a strip: running before (the attempt state 4 in progress, or 0x800 the automation's complete)
// and no longer now = the strip broke it (the order failed, was cancelled or reset in her world).
inline bool OrderRunning(std::uint16_t state) noexcept { return state == 4 || state == 0x800; }
inline bool StripBroke(std::uint16_t before, std::uint16_t now) noexcept { return OrderRunning(before) && !OrderRunning(now); }

// GitHub issue #37 (session.ini order_cargo_once, a host_save=1 guest): the order cargo exists once, on whoever picked it up.
// Between loads (G50 runs after each load) a piece of an order the HOST has in progress (his ORD1: in progress, not done) that
// shows up on her Sam (her own accept of that order, his main order's start mirrored into her world, a copy she picked up and
// the host did not grant) is her world's second copy: after kOnceGraceMs on her Sam (a pick-up's grant comes well before:
// then it is her proxy, kept) it is deleted with the game's own DeleteBaggage. A proxy (G69) is hers while the grant lasts;
// an order whose strip broke her copy of it is locked (kept, logged). Review fix (round 12): an order she accepted FIRST (its cargo
// on her Sam for kOnceFirstMs while the host's fresh ORD1 did not have that order; `hers_first`) keeps its cargo when he accepts
// the same order later: the earlier accept is never undone (her copy of the order would break). Pure.
inline constexpr double kOnceGraceMs = 5000;
inline constexpr double kOnceFirstMs = 10000;  // her cargo of an order on her Sam this long while the host did not have that order: hers first
// Her cargo of `order` on her Sam since `since_ms` with the host's fresh ORD1 never listing that order: she accepted it first.
inline bool OnceHersFirst(bool host_has, double since_ms, double now_ms) noexcept { return !host_has && now_ms - since_ms >= kOnceFirstMs; }
enum class OnceAct : std::uint8_t { keep = 0, wait, remove, locked };
inline const char* OnceActName(OnceAct a) noexcept {
    switch (a) {
        case OnceAct::keep: return "kept";
        case OnceAct::wait: return "waits (a grant may still come)";
        case OnceAct::remove: return "deleted (DeleteBaggage)";
        case OnceAct::locked: return "locked (kept)";
    }
    return "?";
}
// `host_has`: its order is in the host's ORD1 (fresh) in progress and not done. `on_ms`: how long it is on her Sam.
inline OnceAct OnceDecide(Verdict v, std::uint32_t order, bool proxy, bool host_has, bool broken, bool delete_ok, std::uint8_t use, double on_ms,
                          const char** why = nullptr, bool hers_first = false) noexcept {
    const char* w = nullptr;
    OnceAct a = OnceAct::remove;
    if (v != Verdict::order || !order || proxy || !host_has) a = OnceAct::keep, w = proxy ? "her proxy of the host's piece (G69)" : nullptr;
    else if (hers_first) a = OnceAct::keep, w = "she accepted this order before the host did: her cargo stays hers";
    else if (on_ms < kOnceGraceMs) a = OnceAct::wait;
    else if (broken) a = OnceAct::locked, w = "a strip broke her copy of this order before";
    else if (!delete_ok) a = OnceAct::locked, w = "the delete path's byte checks failed";
    else if (!DeleteTakesState(use)) a = OnceAct::locked, w = "the piece's state (+0x21) is not one the delete request takes";
    if (why) *why = w;
    return a;
}

// When the after-load pass runs: once per load of the host's save (coop::LocalWorldSerial changes), `settle_ms` after her
// world is ready (coop::WorldReady) and stays ready (a load in between restarts the wait). Game thread.
struct LoadWatch {
    std::uint32_t done = 0;    // the serial the pass ran for
    std::uint32_t seen = 0;    // the serial the wait is for
    double ready_since = -1;   // < 0: not ready
    bool any = false;          // a pass ran at all (serial 0 can be a first world)
};
inline bool LoadPassDue(LoadWatch& w, bool world_ready, std::uint32_t serial, double now, double settle_ms) noexcept {
    if (!world_ready) {
        w.ready_since = -1;
        return false;
    }
    if (w.any && serial == w.done) return false;
    if (w.ready_since < 0 || w.seen != serial) {
        w.ready_since = now;
        w.seen = serial;
    }
    if (now - w.ready_since < settle_ms) return false;
    w.done = serial;
    w.any = true;
    return true;
}

// The info-log line after a pass that stripped or locked anything (her game's own info log through coop_session's notice
// channel; never a banner a player sees). "" when the pass changed nothing a player should know.
inline void StripNotice(const char* host, int stripped, int locked, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    const char* h = host && host[0] ? host : "The host";
    if (stripped > 0) std::snprintf(out, cap, "%s carries the order cargo", h);
    else if (locked > 0) std::snprintf(out, cap, "%s carries the order cargo; your copy is locked", h);
}

// ---------------------------------------------------------------- round 40 (M6 G55): the partner's cargo condition
// Each carried piece's two wear values as the game's own rate getters compute them (DSBaggage2 exports, byte-checked in
// partner_gear.cpp): GetContentsLifeRate 0x142CD1FE0 = +0x34 / list item ContentsDurability (u32 +0x54), GetCoatingLifeRate
// 0x142CD1F90 = +0x30 / list item CaseDurability (u32 +0x58), each clamped to 0..1 (0 when the durability is 0). On the wire
// (STC1's condition trailer, pose_wire.hpp) each is one byte: 0..kCondFull in half-percent steps, kCondUnknown when not read.
inline constexpr std::uint8_t kCondFull = 200;
inline constexpr std::uint8_t kCondUnknown = 0xFF;
// `value`: the piece's float; `durability`: the list item's u32. Unknown: a durability of 0 (the game's rate is 0 then, but
// nothing wears: no reading) or a value that is not finite.
inline std::uint8_t CondByte(float value, std::uint32_t durability) noexcept {
    if (durability == 0 || !std::isfinite(value)) return kCondUnknown;
    double r = static_cast<double>(value) / static_cast<double>(durability);
    r = r < 0 ? 0 : r > 1 ? 1 : r;
    return static_cast<std::uint8_t>(std::lround(r * kCondFull));
}
// The byte as a percentage (-1: unknown or not a condition byte).
inline double CondPercent(std::uint8_t b) noexcept { return b <= kCondFull ? b * (100.0 / kCondFull) : -1.0; }

// The receiver's watch over the partner's cargo condition (partner_gear.cpp SetPartnerGear): one line per piece when its life
// or coating moved by kCondStep or more since its last reported value, reached 0 or became (un)known. Keyed by the layout hash
// and the item index: a new layout (a piece picked up, dropped, delivered) starts over without lines (its pieces' first
// values are the baseline; `fresh` says so, with how many are worn).
inline constexpr std::uint8_t kCondStep = 10;  // 5 %
inline constexpr unsigned kCondItems = 56;     // wire::kMaxGearItems
struct CondChange {
    unsigned item = 0;
    std::uint8_t model = 0;
    std::uint8_t life_was = kCondUnknown, life = kCondUnknown;
    std::uint8_t coat_was = kCondUnknown, coat = kCondUnknown;
};
inline bool CondMoved(std::uint8_t was, std::uint8_t now) noexcept {
    if (was == now) return false;
    if (was == kCondUnknown || now == kCondUnknown) return true;
    if (now == 0) return true;
    return (was > now ? was - now : now - was) >= kCondStep;
}
struct CondWatch {
    bool have = false;
    std::uint16_t layout = 0;
    unsigned n = 0;
    std::uint8_t life[kCondItems] = {}, coat[kCondItems] = {};
    // `is_cargo[i]`, `model[i]`, `life[i]`, `coat[i]` for the frame's n items. Returns how many changes went to out (at most cap);
    // `fresh`: this frame started a new layout (no changes then), `worn`: its pieces under full life or coating.
    int Step(std::uint16_t lay, unsigned count, const bool* is_cargo, const std::uint8_t* model, const std::uint8_t* l, const std::uint8_t* c,
             CondChange* out, int cap, bool* fresh = nullptr, int* worn = nullptr) noexcept {
        if (count > kCondItems) count = kCondItems;
        const bool restart = !have || lay != layout || count != n;
        if (fresh) *fresh = restart;
        int k = 0, w = 0;
        for (unsigned i = 0; i < count; ++i) {
            if (!is_cargo[i]) {
                life[i] = coat[i] = kCondUnknown;
                continue;
            }
            if ((l[i] != kCondUnknown && l[i] < kCondFull) || (c[i] != kCondUnknown && c[i] < kCondFull)) ++w;
            if (restart) {
                life[i] = l[i], coat[i] = c[i];
                continue;
            }
            const bool ml = CondMoved(life[i], l[i]), mc = CondMoved(coat[i], c[i]);
            if (!ml && !mc) continue;
            if (k < cap && out) {
                CondChange& o = out[k];
                o.item = i, o.model = model[i];
                o.life_was = life[i], o.life = l[i], o.coat_was = coat[i], o.coat = c[i];
            }
            ++k;
            if (ml) life[i] = l[i];
            if (mc) coat[i] = c[i];
        }
        have = true, layout = lay, n = count;
        if (worn) *worn = w;
        return k < cap ? k : cap;
    }
    void Reset() noexcept { have = false, n = 0; }
};

// GitHub issue #2 extra D2 review fix (cargostrip::OrderPieces, the order mirror's list of an order's pieces): a list read in
// chunks counts only when every chunk was read; one unreadable chunk could hide a piece her world already had, which a later
// read would then take for the mirrored start's new copy (and delete). -1: not read whole.
inline int ChunkedCount(int n, unsigned chunks_read, unsigned chunks_total) noexcept {
    return chunks_total > 0 && chunks_read == chunks_total ? n : -1;
}

// r16 (B2, cargo_menu_ground; the user's "if the guest drops cargo from the menu it doesnt let the host pick it up"): the cargo
// menu's put-down (a single drop, drop all, a drop from a case or an equipment slot) attaches the piece to the menu carrier set's
// GROUND carrier ([[0x147BF5148] +0x90], EDSBaggage2CarrierType 12, carrier id 0x36000, one Default slot): DSBaggage2 +0x80
// (its holder's carrier type) 0xC, +0x90 that slot (+0 its carrier type 0xC), +0x21 2. Opening the menu adopts every loose
// piece near Sam into the same carrier, and closing it releases them where they lie (+0x80 0, +0x90 0, +0x21 1). The piece lies
// on the ground all along (the game's own pick-up checks accept +0x80 0 or 0xC): with cargo_menu_ground=1 every "on the ground"
// read of world_cargo counts it as lying. `holder_type` +0x80, `slot_carrier` its holder slot's +0 (read only when +0x90 is set).
inline constexpr std::uint8_t kCarGround = 0xC;
inline constexpr bool MenuGround(std::uint8_t holder_type, bool has_slot, bool slot_read, std::uint8_t slot_carrier) noexcept {
    return holder_type == kCarGround && has_slot && slot_read && slot_carrier == kCarGround;
}
// r16 fixer (review: carrier type 12 alone is not shown to be the menu's ground carrier only): when the ground carrier's address
// is known ([[0x147BF5148] +0x90], its global byte-checked), the piece's holder slot's carrier (slot +0x28, docs/world-sync.md
// "The cargo menu's ground carrier") must be that one; `car_known` false (the global not checked or not read): the type test
// alone, as before.
inline constexpr bool MenuGroundCarrier(bool car_known, std::uint64_t slot_car, bool slot_car_read, std::uint64_t ground_car) noexcept {
    return !car_known || (ground_car != 0 && slot_car_read && slot_car == ground_car);
}
// A piece lies on the ground: loose (no holder, not on Sam) or, with cargo_menu_ground, in the cargo menu's ground carrier.
inline constexpr bool Lying(bool has_holder, std::uint8_t holder_type, bool menu_on, bool menu_ground) noexcept {
    return (!has_holder && holder_type != 1) || (menu_on && menu_ground);
}
// The mod's MOVE of a piece in that ground carrier (the game's baggage setter 0x142CB2E00 writes the place and the entity only:
// the piece would stay in the carrier, listed in the open menu's ground column at its new place, and the release at the menu's
// close was not traced for a moved piece) waits until the game releases it. The game's own deletes and pick-ups by id take a
// piece out of that carrier cleanly (DeleteBaggage's type-2 branch and the add-to-player branch both run 0x142C50150 ->
// 0x142CA0490, the menu executor's own slot removal, under the carrier's lock): they do not wait.
// r16 fixer (review): a move NEVER goes ahead on a piece still in the carrier (the earlier give-up did: an untested game state).
// While the menu is open the wait lasts (its close releases the piece); kMenuWaitOpenMs only logs once that it still waits. With
// the menu closed for kMenuWaitClosedMs (a piece the game's overflow paths put there with no menu open: only a menu close would
// release it) the mod calls the game's own release of that carrier (0x142C4FFE0, the close path's call, byte-checked; run
// 20261217-120004 called it with the menu closed), at most kMenuReleaseTries times kMenuReleaseRetryMs apart; then it waits.
inline constexpr double kMenuWaitOpenMs = 600000, kMenuWaitClosedMs = 60000, kMenuReleaseRetryMs = 10000;
inline constexpr unsigned kMenuReleaseTries = 3;
enum class MenuWait : std::uint8_t { go = 0, wait, release };
// `menu_ground` the piece reads in the ground carrier now; `first_ms` its first wait (< 0: none yet); `menu_open` the menu
// carrier set's +0x11B8 bit 0x02 (r20, cargo_hold_menu: not MenuClear below); `tries` the releases called for it so far,
// `last_try_ms` the newest (< 0 none). r20: `clear_ms` how long both menu signals have been clear (the default: not asked, as
// v1.0.15): the release runs only when they were clear for the whole kMenuWaitClosedMs.
inline MenuWait MenuWaitStep(bool menu_on, bool menu_ground, double first_ms, double now, bool menu_open, unsigned tries = 0,
                             double last_try_ms = -1, double clear_ms = 1e18) noexcept {
    if (!menu_on || !menu_ground) return MenuWait::go;
    if (first_ms < 0 || menu_open) return MenuWait::wait;
    if (now - first_ms < kMenuWaitClosedMs || tries >= kMenuReleaseTries) return MenuWait::wait;
    if (!(clear_ms >= kMenuWaitClosedMs)) return MenuWait::wait;
    if (last_try_ms >= 0 && now - last_try_ms < kMenuReleaseRetryMs) return MenuWait::wait;
    return MenuWait::release;
}
// The long wait's one log line (the menu open past kMenuWaitOpenMs).
inline bool MenuWaitLong(double first_ms, double now) noexcept { return first_ms >= 0 && now - first_ms >= kMenuWaitOpenMs; }

// Round 19 (B1, session.ini bag_edit_gate; docs/coop-session.md "The baggage-edit gate (r19)"): no mod DeleteBaggage while a
// screen that lists cargo slots is up in this game. The terminal's hand-over (delivery) screen (DeviceHandOverMenu: refresh
// 0x143199480 -> 0x1431B7750 -> row binder 0x1431B7B00) keeps raw slot pointers; a slot the mod cleared under it is read on the
// next refresh ([slot+0x28] = 0, then its +0x3E in 0x14319A0C0): the guest's crash at ds.exe+0x319A0C0 (v1.0.14), 0.65 s after
// the after-load strip deleted her copy of the order cargo while a story-follow load had put her back in the host's terminal.
// DSGameState bits of a screen that lists cargo slots: TerminalOperation 0, TerminalOperationSimple 1, PauseMenu 2,
// BaggageSelect 4, HandcuffDevice 5, RelocateBaggage 21.
inline constexpr std::uint64_t kBagMenuGs = (1ull << 0) | (1ull << 1) | (1ull << 2) | (1ull << 4) | (1ull << 5) | (1ull << 21);
// ---- r20 (B1, session.ini cargo_hold_menu; docs/coop-session.md "Cargo menus and held pieces (r20)"): the host's crash at
// ds.exe+0x3124365 in a cargo menu while one of his pieces was held for the guest. The menu's snapshot restore 0x142CA61C0 frees
// every piece of its carriers (+0x90 0), sets the force flag [0x147BF4955] and adds them back one by one through the can-move
// check 0x142CD2390, which always says yes under that flag. The mod's refusal of a held piece ignored it: the restore stopped
// there, that piece and all after it kept no slot while their rows stayed, and 0x143123980 read [[row's piece +0x90] +0x28].
// The menu carrier set's +0x11B8 bit 0x80: set at the end of the menu's open (0x142CFF600), cleared by its close (0x142D14F10,
// & 0x79). Bit 0x02 is set only as the menu ends (the tester's log: 0.26 s, after the menu), so it never said "open".
inline constexpr std::uint8_t kMenuUpBit = 0x80;
// DSGameState bits of the cargo menu alone (BaggageSelect 4, RelocateBaggage 21): the can-move rule's own, narrower test. The
// pause menu, the cuff device and the terminal are left out: a refusal on foot must not change there.
inline constexpr std::uint64_t kBagCargoGs = (1ull << 4) | (1ull << 21);
struct MenuSignals {
    bool ctx_ok = false;     // the menu carrier set's global passed its byte checks
    bool flags_read = false;  // its +0x11B8 read now
    std::uint8_t flags = 0;
    bool gs_read = false;    // DSGameState read (current | requested)
    std::uint64_t gs = 0;
};
// A cargo menu (or another screen that lists cargo slots) is up: either signal. A context that should read and does not: up.
inline bool MenuUp(const MenuSignals& s) noexcept {
    return (s.ctx_ok && (!s.flags_read || (s.flags & kMenuUpBit) != 0)) || (s.gs_read && (s.gs & kBagMenuGs) != 0);
}
// Both signals read and clear: the only state in which the mod may call the game's release of the menu's ground carrier.
inline bool MenuClear(const MenuSignals& s) noexcept {
    return s.ctx_ok && s.flags_read && !(s.flags & kMenuUpBit) && s.gs_read && !(s.gs & kBagMenuGs);
}
inline bool MenuUpNarrow(const MenuSignals& s) noexcept {
    return (s.ctx_ok && (!s.flags_read || (s.flags & kMenuUpBit) != 0)) || (s.gs_read && (s.gs & kBagCargoGs) != 0);
}
// The can-move rule: may the mod's own refusal (a piece held for her; the guest's story lock and MULE suppression) apply to this
// move? Not under the game's force flag, and not for a piece the menu has already taken out of its slot (`any_detached`: +0x90 0
// and +0x80 not 1): a refusal there strands it. On foot, and for the menu's direct take (it asks before it detaches): as before.
inline constexpr bool MayRefuse(bool forced, bool menu_up, bool any_detached) noexcept { return !forced && !(menu_up && any_detached); }
inline constexpr bool Detached(bool read, std::uint8_t holder_type, bool has_slot) noexcept { return !read || (!has_slot && holder_type != 1); }
// The menu-open adoption's list without the pieces that must stay out of the menu (held for her; her keep twins). A list longer
// than `cap` is not filtered (the can-move rule covers it): returns -1; else the pieces kept, `skipped` how many were left out.
// A piece of kind 5 (+0x20) is never left out: the caller has stored that pointer as adopted ([ctx +0xA8]).
inline constexpr unsigned kMenuListMax = 0x101;
inline constexpr std::uint8_t kMenuKindKeep = 5;
template <class Out>
inline int MenuListFilter(const std::uintptr_t* in, int n, std::uintptr_t* out, int cap, unsigned* skipped, Out keep_out) noexcept {
    if (skipped) *skipped = 0;
    if (!in || !out || n < 0 || n > cap) return -1;
    int k = 0;
    for (int i = 0; i < n; ++i) {
        if (in[i] && keep_out(in[i])) {
            if (skipped) ++*skipped;
            continue;
        }
        out[k++] = in[i];
    }
    return k;
}
// The backstop on the menu panel's two readers (0x143123980, 0x14316BA80): a row of type 2 (baggage) whose piece has no slot is
// read through a null pointer there. Such a row is hidden (its type 0) for that call. 0x48 bytes a row, at most kMenuRowsMax.
inline constexpr int kMenuRowsMax = 0x400;
inline constexpr bool MenuRowsOk(bool read, std::int32_t count) noexcept { return read && count > 0 && count <= kMenuRowsMax; }
inline constexpr bool MenuRowStranded(std::uint8_t type, std::uintptr_t bag, bool slot_read, std::uintptr_t slot) noexcept {
    return type == 2 && bag != 0 && slot_read && slot == 0;
}
// The after-load work (the strip pass, its retry, order_cargo_once, the kit pass) also waits for a cutscene, a load, Game Over:
// the same 17 bits as storyrules::kMirrorDeleteGsBlock (tests/cargo_rules_tests.cpp keeps the two equal): the menu bits and
// Cutscene 6, GameOver 13, Faint 14, Annihilation 17, Movie 18, InGameCutscene 19, Loading 22, Setup 26, CallingRadio 27,
// SystemPause 28, AreaChanging 29.
inline constexpr std::uint64_t kBagPassGs = kBagMenuGs | (1ull << 6) | (1ull << 13) | (1ull << 14) | (1ull << 17) | (1ull << 18) | (1ull << 19) |
                                            (1ull << 22) | (1ull << 26) | (1ull << 27) | (1ull << 28) | (1ull << 29);
// The playable private room (PrivateRoom 3, DirectIntoPrivateRoom 30, StayPrivateRoom 39) raises Cutscene 6 too: not a
// cutscene for the after-load work (as roomoutfit::CutsceneState; a follow load of a host save made in his room would hold the
// strip for her whole stay). The room's own cargo screens raise TerminalOperation: the menu bits still block those.
inline constexpr std::uint64_t kBagRoomGs = (1ull << 3) | (1ull << 30) | (1ull << 39);
// The screen object may outlive its game-state bit by its close animation: an edit waits this long after the menu bits clear
// (a guess: the hand-over's teardown was never measured).
inline constexpr double kBagClearMs = 1500;
enum class BagEdit : std::uint8_t { clear = 0, menu, busy, unread };
// `gs_ok` the DSGameState read worked; `gs` current | requested; `pass` the after-load work's wider set (else the menu bits
// only); `clear_ms` how long the menu bits have been clear. Never edits blind (an unreadable state blocks).
inline BagEdit BagEditBlock(bool gs_ok, std::uint64_t gs, bool pass, double clear_ms) noexcept {
    if (!gs_ok) return BagEdit::unread;
    if (gs & kBagMenuGs) return BagEdit::menu;
    if (pass) {
        std::uint64_t m = kBagPassGs;
        if (gs & kBagRoomGs) m &= ~(1ull << 6);
        if (gs & m) return BagEdit::busy;
    }
    if (clear_ms < kBagClearMs) return BagEdit::menu;
    return BagEdit::clear;
}
// Review fix (r19, the drain's state): a deferred delete is made later, in a state no caller checked. Besides the menu bits and
// their settle it also waits while a load, an area change, Game Over, a faint, a movie or an in-game cutscene is up (the pass set
// minus Cutscene 6: the callers' own deletes ran in a cutscene before r19, and her stalled cutscene state or the private room
// raise it for long). Waits (never drops) while blocked.
inline constexpr std::uint64_t kBagDrainGs = kBagPassGs & ~kBagMenuGs & ~(1ull << 6);
inline BagEdit BagDrainBlock(bool gs_ok, std::uint64_t gs, double clear_ms) noexcept {
    const BagEdit b = BagEditBlock(gs_ok, gs, false, clear_ms);
    if (b != BagEdit::clear) return b;
    return (gs & kBagDrainGs) ? BagEdit::busy : BagEdit::clear;
}
// Review fix (r19): a delete asked under a screen is deferred only for a real screen (menu); an unreadable state refuses it (the
// caller keeps its not-removed path) instead of reporting a delete that may never be made.
inline bool BagEditDefers(BagEdit b) noexcept { return b == BagEdit::menu; }
inline const char* BagEditWhy(BagEdit b) noexcept {
    switch (b) {
        case BagEdit::clear: return "nothing is up in this game";
        case BagEdit::menu: return "a terminal or cargo menu is up in this game";
        case BagEdit::busy: return "a cutscene, load or Game Over is up in this game";
        case BagEdit::unread: return "the game state is unreadable";
    }
    return "?";
}
// The deferred deletes: ProxyDelete / KitDelete / CarrierDelete under a cargo screen validate the piece, queue it here and
// report it removed; the queue is drained once the screen is closed and no load / area change / Game Over is up (BagDrainBlock;
// each slot re-checked by its caller's own checks right before the call). An entry is dropped only when a load replaced the world
// (another serial): review fix (r19): never aged out while the screen stays up (the callers already reported the piece removed:
// a dropped entry left it duplicated); a wait past kDeferLongMs is logged once. Indices and NameCodes only (a carrier's address
// only as a value compared with the slot's holder), never a pointer read later.
enum class DeferKind : std::uint8_t { kit = 1, proxy = 2, carrier = 3 };
struct Deferred {
    bool used = false;
    DeferKind kind = DeferKind::proxy;
    bool proxy_then = false;   // a granted proxy (G69) when queued: the drain refuses a slot that became one since
    bool mirroring = false;    // queued inside gate::ScopeMirroring: the drain's call is made inside one too
    std::uint32_t idx = 0, code = 0, serial = 0;
    std::uint64_t carrier = 0;
    double t = 0;
    bool told = false;         // its long-wait line is out
};
inline constexpr int kDeferMax = 32;
inline constexpr double kDeferLongMs = 120000;  // the long-wait line (no drop)
struct DeferQueue {
    Deferred e[kDeferMax];
    // One entry per baggage index (a newer request for the same index replaces the older); false when full.
    bool Add(const Deferred& d) noexcept {
        int free_at = -1;
        for (int i = 0; i < kDeferMax; ++i) {
            if (e[i].used && e[i].idx == d.idx) {
                e[i] = d;
                e[i].used = true;
                return true;
            }
            if (!e[i].used && free_at < 0) free_at = i;
        }
        if (free_at < 0) return false;
        e[free_at] = d;
        e[free_at].used = true;
        return true;
    }
    bool Pending(std::uint32_t idx, std::uint32_t code) const noexcept {
        for (const Deferred& d : e)
            if (d.used && d.idx == idx && d.code == code) return true;
        return false;
    }
    int Count() const noexcept {
        int n = 0;
        for (const Deferred& d : e) n += d.used ? 1 : 0;
        return n;
    }
};
enum class DeferStep : std::uint8_t { wait = 0, go, drop_world };
inline DeferStep DeferDecide(const Deferred& d, bool clear, std::uint32_t serial) noexcept {
    if (d.serial != serial) return DeferStep::drop_world;
    return clear ? DeferStep::go : DeferStep::wait;
}
// The long-wait line, once per entry.
inline bool DeferLong(const Deferred& d, double now) noexcept { return !d.told && now - d.t >= kDeferLongMs; }
inline const char* DeferStepText(DeferStep s) noexcept {
    switch (s) {
        case DeferStep::wait: return "waits";
        case DeferStep::go: return "made";
        case DeferStep::drop_world: return "a load replaced the world";
    }
    return "?";
}
// The proxy re-check at the drain: a slot that became a granted proxy since it was queued (a new grant reused it) is not the
// piece the caller meant.
inline bool DeferProxyOk(bool proxy_then, bool proxy_now) noexcept { return proxy_then || !proxy_now; }

}  // namespace st::cargorules
