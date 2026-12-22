// The carried cargo on the other screen, the pure part (native/mod/cargo_rules.hpp): which carried pieces are sent with which
// model byte, and what the receiver draws for it (docs/real-partner-body.md section 39). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "cargo_rules.hpp"
#include "story_rules.hpp"

using namespace st::cargorules;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void TestModels() {
    // v0.7's mapping, unchanged
    CHECK(ModelFromCase(0, 0, 0) == 1);
    CHECK(ModelFromCase(1, 0, 2) == 6);
    CHECK(ModelFromCase(0, 0, 5) == 3);
    CHECK(ModelFromCase(0, 1, 0) == 13);
    CHECK(ModelFromCase(1, 2, 0) == 15);
    CHECK(ModelFromCase(1, 2, 1) == 16);
    CHECK(ModelFromCase(1, 2, 3) == 17);
    CHECK(ModelFromCase(0, 9, 3) == 21);
    CHECK(ModelFromCase(0, 12, 0) == 14);
    CHECK(ModelFromCase(0, 17, 0) == 27);
    CHECK(ModelFromCase(0, 18, 0) == 30);
    CHECK(ModelFromCase(1, 4, 0) == kNone);
    // round 40 (M6 G54): case 13 (Delicate) is drawn as Normal by size (it was kNone: invisible)
    CHECK(ModelFromCase(0, 13, 0) == 1);
    CHECK(ModelFromCase(0, 13, 1) == 2);
    CHECK(ModelFromCase(0, 13, 2) == 3);
    CHECK(ModelFromCase(1, 13, 1) == 5);
    CHECK(SendModel(1, 0, 13, 1, true) == 2 && SendModel(6, 0, 13, 0, false) == 1);
    CHECK(DeliveryCase(0) && DeliveryCase(1) && DeliveryCase(9) && DeliveryCase(13) && DeliveryCase(17) && DeliveryCase(18));
    CHECK(!DeliveryCase(2) && !DeliveryCase(4) && !DeliveryCase(12) && !DeliveryCase(10));
}

void TestSend() {
    // the user's complete-100 waist: slot type 4 a weapon case (case 2, volume 0), slot type 5 the ladder (case 12)
    CHECK(SendModel(4, 1, 2, 0, true) == (kExact | 15));
    CHECK(SendModel(5, 1, 12, 0, true) == (kExact | 14));
    CHECK(SendModel(5, 1, 2, 1, true) == (kExact | 16));
    CHECK(SendModel(4, 1, 2, 2, true) == (kExact | 17));
    // off: the waist is not sent (v0.28)
    CHECK(SendModel(4, 1, 2, 0, false) == kNone);
    CHECK(SendModel(5, 1, 12, 0, false) == kNone);
    // the same pieces on the back or the arms: not sent (the game keeps them in the backpack's pouches)
    CHECK(SendModel(1, 1, 2, 0, true) == kNone);
    CHECK(SendModel(2, 1, 4, 0, true) == kNone);
    CHECK(SendModel(1, 1, 4, 0, true) == kNone);
    // equipment at the hip: no model known, not sent
    CHECK(SendModel(4, 1, 4, 0, true) == kNone);
    // round 20 F2 (cargo_cases_any_slot): the weapon cases and the ladder on the back (slot type 1); the arms (2 / 3) and the
    // hands (6 / 7) stay unsent (round 20 review: never seen drawn; a held ladder is also the held_items clone)
    CHECK(SendModel(1, 1, 2, 0, true, true) == (kExact | 15));   // complete-100's back: weapon case S
    CHECK(SendModel(1, 1, 2, 1, true, true) == (kExact | 16));   // and M
    CHECK(SendModel(1, 1, 12, 0, true, true) == (kExact | 14));  // a ladder on the back
    CHECK(SendModel(2, 1, 12, 0, true, true) == kNone);          // a ladder on an arm: not sent
    CHECK(SendModel(3, 1, 2, 1, true, true) == kNone);
    CHECK(SendModel(6, 1, 12, 0, true, true) == kNone);          // a ladder in a hand: not sent (the held_items clone draws it)
    CHECK(SendModel(7, 1, 2, 3, true, true) == kNone);
    CHECK(SendModel(4, 1, 2, 0, true, true) == (kExact | 15));   // the hips unchanged
    CHECK(SendModel(1, 1, 2, 0, false, true) == kNone);           // waist_cargo stays the switch of every exact model
    CHECK(SendModel(1, 1, 4, 0, true, true) == kNone);            // equipment: no model known
    CHECK(SendModel(3, 1, 11, 0, true, true) == kNone);
    CHECK(SendModel(1, 1, 10, 0, true, true) == kNone);           // the cart: not this item
    CHECK(SendModel(0, 1, 2, 0, true, true) == kNone);            // other slot types: not sent
    CHECK(SendModel(8, 1, 2, 0, true, true) == kNone);
    CHECK(SendModel(1, 0, 0, 1, true, true) == 2);                // deliveries unchanged
    CHECK(ReceiverDraw(SendModel(1, 1, 2, 1, true, true), true) == Draw::exact && ExactModel(SendModel(1, 1, 2, 1, true, true)) == 16);
    // deliveries: their cutscene prop model, anywhere, with the setting on or off
    CHECK(SendModel(1, 0, 0, 1, true) == 2);
    CHECK(SendModel(4, 0, 0, 1, true) == 2);
    CHECK(SendModel(6, 0, 9, 0, false) == 18);
    CHECK(SendModel(1, 0, 1, 0, true) == 13);
}

void TestReceive() {
    CHECK(ExactModel(kExact | 15) == 15);
    CHECK(ExactModel(kExact | 14) == 14);
    CHECK(ExactModel(kExact | 0) == 0);
    CHECK(ExactModel(kExact | 30) == 30);
    CHECK(ExactModel(kExact | 31) == 31);  // round 40 (M6 G51): the body bag (DeadBodyBagModelResources[0])
    CHECK(ExactModel(kExact | 32) == -1);
    CHECK(ExactModel(0xFE) == -1);
    CHECK(ExactModel(kNone) == -1);
    CHECK(ExactModel(15) == -1);
    CHECK(ExactModel(0) == -1);
    CHECK(ExactModel(30) == -1);
    // every sent waist value round-trips, and is >= 31 (an older receiver's "no prop")
    for (std::uint8_t k : {std::uint8_t{2}, std::uint8_t{12}})
        for (std::uint8_t v = 0; v < 6; ++v) {
            const std::uint8_t m = SendModel(4, 1, k, v, true);
            CHECK(m != kNone && m >= 31);
            CHECK(ExactModel(m) == WaistModel(k, v));
        }
    // what the receiver draws (PropForKind): an exact model only with waist_cargo on; v0.7's cutscene cases and the
    // unknown case unchanged either way; any other value nothing
    CHECK(ReceiverDraw(kExact | 15, true) == Draw::exact);
    CHECK(ReceiverDraw(kExact | 14, true) == Draw::exact);
    CHECK(ReceiverDraw(kExact | 15, false) == Draw::none);
    CHECK(ReceiverDraw(kExact | 14, false) == Draw::none);
    for (bool on : {false, true}) {
        CHECK(ReceiverDraw(0, on) == Draw::cutscene);
        CHECK(ReceiverDraw(15, on) == Draw::cutscene);
        CHECK(ReceiverDraw(30, on) == Draw::cutscene);
        CHECK(ReceiverDraw(kNone, on) == Draw::unknown);
        CHECK(ReceiverDraw(31, on) == Draw::none);
        CHECK(ReceiverDraw(0x7F, on) == Draw::none);
        CHECK(ReceiverDraw(kExact | 31, on) == (on ? Draw::exact : Draw::none));  // the body bag (an older receiver: none)
        CHECK(ReceiverDraw(kExact | 32, on) == Draw::none);
        CHECK(ReceiverDraw(0xFE, on) == Draw::none);
    }
    // a sender's waist piece is drawn only by a receiver with waist_cargo on; a delivery by any
    CHECK(ReceiverDraw(SendModel(5, 0, 12, 0, true), true) == Draw::exact);
    CHECK(ReceiverDraw(SendModel(5, 0, 12, 0, true), false) == Draw::none);
    CHECK(ReceiverDraw(SendModel(5, 0, 0, 1, true), false) == Draw::cutscene);
}

void TestNames() {
    CHECK(std::strcmp(ModelName(15), "weapon case S (wsm0)") == 0);
    CHECK(std::strcmp(ModelName(14), "folding ladder (flad)") == 0);
    CHECK(std::strcmp(ModelName(99), "?") == 0);
    CHECK(IsWaist(4) && IsWaist(5) && !IsWaist(1) && !IsWaist(6));
}
void TestGameModel() {
    // round 40 (M6 G54): the game's chooser FUN_142C5AD70, branch for branch
    // Normal / Delicate / LivingThing: by size, personal 4..6
    for (std::uint8_t k : {std::uint8_t{0}, std::uint8_t{13}, std::uint8_t{16}}) {
        CHECK(GameModel(k, 0, 0, false, 1) == 1);
        CHECK(GameModel(k, 1, 0, false, 1) == 2);
        CHECK(GameModel(k, 2, 0, false, 1) == 3);
        CHECK(GameModel(k, 0, 0, true, 1) == 4);
        CHECK(GameModel(k, 1, 0, true, 1) == 5);
        CHECK(GameModel(k, 2, 0, true, 1) == 6);
        CHECK(GameModel(k, 5, 0, false, 1) == 1);  // an unknown volume: small
        CHECK(GameModel(k, 3, 0, true, 1) == 13);  // volume 3: the barrel
    }
    // volume 3: Material -> MaterialBarrel, a bomb -> BombBarrel, else Barrel
    CHECK(GameModel(9, 3, 0, false, 1) == 21);
    CHECK(GameModel(0, 3, 3, false, 1) == 22);
    CHECK(GameModel(2, 3, 3, false, 1) == 22);
    CHECK(GameModel(2, 3, 0, false, 1) == 13);
    // ToxicGas: PoisonGas at any volume (before the volume-3 branch)
    CHECK(GameModel(18, 0, 0, false, 1) == 30 && GameModel(18, 3, 3, false, 1) == 30);
    CHECK(GameModel(1, 0, 0, false, 1) == 13 && GameModel(1, 2, 0, true, 1) == 13);  // LiquidOnly
    CHECK(GameModel(2, 0, 0, false, 1) == 15 && GameModel(2, 1, 0, false, 1) == 16 && GameModel(2, 2, 0, false, 1) == 17 && GameModel(2, 4, 0, false, 1) == 17);
    CHECK(GameModel(9, 0, 0, false, 1) == 18 && GameModel(9, 1, 0, false, 1) == 19 && GameModel(9, 2, 0, false, 1) == 20);
    CHECK(GameModel(9, 4, 0, true, 1) == 4);  // Material of another volume: the default branch
    CHECK(GameModel(10, 0, 0, false, 1) == 11);
    CHECK(GameModel(11, 0, 0, false, 1) == 7);
    CHECK(GameModel(12, 0, 0, false, 1) == 14 && GameModel(12, 2, 0, false, 1) == 14);
    CHECK(GameModel(17, 0, 0, false, 1) == 27);
    CHECK(GameModel(17, 1, 0, false, 1) == 2);  // SmallDelicate of another volume: the default branch
    CHECK(GameModel(6, 0, 0, false, 1) == kBodyBag && GameModel(6, 4, 0, false, 506360244u) == kBodyBag);  // BodyBag: DeadBodyBagModelResources[0]
    CHECK(std::strcmp(ModelName(kBodyBag), "DeadBodyBag") == 0);
    CHECK(GameModel(19, 0, 0, false, 1) == kNone && GameModel(200, 1, 0, false, 1) == kNone);
    // the NameCode branches come first: small material, half-life cube; never-personal codes
    CHECK(GameModel(0, 2, 0, true, 0x093F5C71u) == 18 && GameModel(18, 0, 0, false, 0x3CCE486Du) == 18);
    CHECK(GameModel(0, 3, 3, false, 0x03E867FCu) == 29 && GameModel(9, 0, 0, false, 0x361973E0u) == 29);
    CHECK(GameModel(0, 1, 0, true, 0x1A8B69F4u) == 2 && GameModel(13, 2, 0, true, 0x3C2A8E1Cu) == 3);
    // every model it returns is one of the 31 and named
    for (unsigned k = 0; k < 20; ++k)
        for (unsigned v = 0; v < 6; ++v)
            for (bool p : {false, true}) {
                const std::uint8_t m = GameModel(static_cast<std::uint8_t>(k), static_cast<std::uint8_t>(v), 0, p, 1);
                CHECK(m == kNone || ((m < kModels || m == kBodyBag) && std::strcmp(ModelName(m), "?") != 0));
            }
    // the v0.7 approximation agrees with the game for Normal / Delicate S..L
    for (std::uint8_t k : {std::uint8_t{0}, std::uint8_t{13}})
        for (std::uint8_t v = 0; v < 3; ++v) CHECK(ModelFromCase(0, k, v) == GameModel(k, v, 0, false, 1));
}

void TestSendExact() {
    // round 40 (M6 G54): to a partner whose frames carry kGearCargoExactCap every piece is its own model, any carrier slot
    Piece p;
    p.kase = 0, p.vol = 1;
    for (std::uint8_t slot = 1; slot <= 7; ++slot) {
        p.slot_type = slot;
        CHECK(SendModelFor(p, true, true, true) == (kExact | 2));
    }
    p.slot_type = 0;
    CHECK(SendModelFor(p, true, true, true) == kNone);
    p.slot_type = 8;
    CHECK(SendModelFor(p, true, true, true) == kNone);
    // the arms and hands: a Delicate piece, a weapon case; a ladder in a hand is the held_items clone's (not sent), on an arm sent
    p = Piece{};
    p.slot_type = 2, p.kase = 13, p.vol = 0;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 1));
    p.slot_type = 7, p.kase = 2, p.vol = 1;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 16));
    p.slot_type = 6, p.kase = 12, p.vol = 0;
    CHECK(SendModelFor(p, true, true, true) == kNone);
    p.slot_type = 3;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 14));
    // personal (the piece's bit, not the attribute), contents, NameCode
    p = Piece{};
    p.slot_type = 1, p.kase = 0, p.vol = 2, p.attr = 0, p.personal = true;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 6));
    p.vol = 3, p.contents = 3;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 22));
    p.vol = 0, p.contents = 0, p.name_code = 0x10B89408u;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 29));
    // the special cases: SmallDelicate, ToxicGas, LiquidOnly, Material, LivingThing, the construction machine
    p = Piece{};
    p.slot_type = 1;
    p.kase = 17;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 27));
    p.kase = 18;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 30));
    p.kase = 1;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 13));
    p.kase = 9, p.vol = 2;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 20));
    p.kase = 16, p.vol = 1;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 2));
    p.kase = 11, p.vol = 0;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 7));
    // round 40 (M6 G51): the body bag, its own model (31)
    p.kase = 6, p.vol = 4;
    CHECK(SendModelFor(p, true, true, true) == (kExact | kBodyBag));
    CHECK(SendModelFor(p, true, true, false) == SendModel(p.slot_type, p.attr, 6, 4, true, true));  // an older partner: as before
    // a bomb (contents 3) of volume 3: 22 BombBarrel (the nuke, 00270)
    p.kase = 0, p.vol = 3, p.contents = kContentsBomb;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 22));
    CHECK(std::strcmp(ModelName(22), "BombBarrel") == 0);
    // living cargo (case 16, volume 2, contents 6): NormalLarge like any case 16 of volume 2
    p.kase = 16, p.vol = 2, p.contents = 6;
    CHECK(SendModelFor(p, true, true, true) == (kExact | 3));
    p.contents = 0;
    // not sent: equipment, the cart, the other cases
    for (std::uint8_t k : {std::uint8_t{3}, std::uint8_t{4}, std::uint8_t{5}, std::uint8_t{7}, std::uint8_t{8}, std::uint8_t{10},
                           std::uint8_t{14}, std::uint8_t{15}, std::uint8_t{19}}) {
        p.kase = k;
        CHECK(SendModelFor(p, true, true, true) == kNone);
    }
    // without the partner's flag (a build before round 40, or its cargo_exact / waist_cargo off): exactly SendModel's values
    for (std::uint8_t slot = 0; slot <= 8; ++slot)
        for (std::uint8_t k = 0; k <= 19; ++k)
            for (std::uint8_t v = 0; v <= 4; ++v)
                for (int w = 0; w < 2; ++w)
                    for (int a = 0; a < 2; ++a) {
                        Piece q;
                        q.slot_type = slot, q.kase = k, q.vol = v, q.attr = 1, q.personal = true, q.contents = 3, q.name_code = 0x03E867FCu;
                        CHECK(SendModelFor(q, w != 0, a != 0, false) == SendModel(slot, 1, k, v, w != 0, a != 0));
                    }
    // our own waist_cargo off: the old values even to a partner with the flag (never an exact model)
    p = Piece{};
    p.slot_type = 2, p.kase = 0, p.vol = 1;
    CHECK(SendModelFor(p, false, true, true) == 2);
    p.kase = 2;
    CHECK(SendModelFor(p, false, true, true) == kNone);
    // every exact value round-trips to the receiver
    for (std::uint8_t slot = 1; slot <= 7; ++slot)
        for (std::uint8_t k = 0; k <= 18; ++k)
            for (std::uint8_t v = 0; v <= 3; ++v) {
                Piece q;
                q.slot_type = slot, q.kase = k, q.vol = v;
                const std::uint8_t m = SendModelFor(q, true, true, true);
                if (m == kNone) continue;
                CHECK(ReceiverDraw(m, true) == Draw::exact);
                CHECK(ExactModel(m) == GameModel(k, v, 0, false, 0));
            }
}

void TestFallback() {
    // a refused / unavailable baggage model: the cutscene case of the same model, never a case at the hip for the hip crates
    CHECK(CutsceneFallback(kExact | 2) == 2);
    CHECK(CutsceneFallback(kExact | 27) == 27);
    CHECK(CutsceneFallback(kExact | 30) == 30);
    CHECK(CutsceneFallback(kExact | 13) == 13);
    CHECK(CutsceneFallback(kExact | 14) == kNone);
    CHECK(CutsceneFallback(kExact | 15) == kNone && CutsceneFallback(kExact | 16) == kNone && CutsceneFallback(kExact | 17) == kNone);
    CHECK(CutsceneFallback(2) == kNone && CutsceneFallback(kNone) == kNone && CutsceneFallback(kExact | 31) == kNone);
    CHECK(std::strcmp(ModelName(27), "SmallDelicate") == 0 && std::strcmp(ModelName(30), "PoisonGas") == 0 && std::strcmp(ModelName(2), "NormalMiddle") == 0);
    CHECK(CarrySlot(1) && CarrySlot(7) && !CarrySlot(0) && !CarrySlot(8) && IsArm(2) && IsArm(3) && !IsArm(4) && IsHand(6) && IsHand(7) && !IsHand(5));
}

void TestStrip() {
    // round 40 (M6 G50): her copy of the host's order cargo
    CHECK(GearCase(2) && GearCase(4) && GearCase(10) && GearCase(12));
    CHECK(!GearCase(0) && !GearCase(1) && !GearCase(9) && !GearCase(13));
    CHECK(OrderIdOf(0) == 0 && OrderIdOf(20) == 20 && OrderIdOf(0x100000000ull) == 0 && OrderIdOf(0xFFFFFFFFull) == 0xFFFFFFFFu);
    // Order 2's morphine: attribute 0, case 0, order 20
    CHECK(Classify(0, 0, 20) == Verdict::order);
    CHECK(Classify(1, 0, 20) == Verdict::personal);   // Personal
    CHECK(Classify(0, 4, 20) == Verdict::gear);       // an equipment case is never stripped
    CHECK(Classify(0, 0, 0) == Verdict::no_order);    // a lost piece or her own pickup
    CHECK(Classify(0, 0, 0x7FF600001234ull) == Verdict::no_order);  // a pointer-like value is no order id
    CHECK(std::strcmp(VerdictName(Verdict::order), "order cargo") == 0);
    // round 40 (M6 G51-G53): the story cargo. A body bag or a bomb is the host's even with no order link (her copy would
    // be a second corpse timer / a second bomb in her world); living cargo with no order is her own like any piece.
    CHECK(StoryOf(6, 0) == Story::body_bag && StoryOf(16, 6) == Story::living && StoryOf(0, kContentsBomb) == Story::bomb);
    CHECK(StoryOf(13, 3) == Story::bomb && StoryOf(16, 0) == Story::living && StoryOf(0, 0) == Story::none && StoryOf(0, 6) == Story::none);
    CHECK(StoryOf(6, 3) == Story::body_bag);  // the case decides first
    CHECK(Hazard(Story::body_bag) && Hazard(Story::bomb) && !Hazard(Story::living) && !Hazard(Story::none));
    CHECK(std::strcmp(StoryName(Story::body_bag), "body bag") == 0 && std::strcmp(StoryName(Story::bomb), "bomb") == 0 &&
          std::strcmp(StoryName(Story::living), "living cargo") == 0);
    CHECK(Classify(0, 6, 30) == Verdict::order);            // Ep1 Order 3's body bag (mission 30): order cargo
    CHECK(Classify(0, 6, 0) == Verdict::hazard);            // a body bag with no order link: still the host's
    CHECK(Classify(0, 0, 0, kContentsBomb) == Verdict::hazard);   // a bomb with no order link
    CHECK(Classify(0, 0, 270, kContentsBomb) == Verdict::order);  // the nuke (mission 00270)
    CHECK(Classify(0, 16, 0, kContentsLiving) == Verdict::no_order);   // living cargo, no order: hers
    CHECK(Classify(0, 16, 430, kContentsLiving) == Verdict::order);    // Mama's (00430)
    CHECK(Classify(1, 6, 0) == Verdict::personal && Classify(0, 4, 0, kContentsBomb) == Verdict::gear);
    CHECK(HostOwned(Verdict::order) && HostOwned(Verdict::hazard) && !HostOwned(Verdict::no_order) && !HostOwned(Verdict::gear) &&
          !HostOwned(Verdict::personal));
    {
        const char* why = nullptr;
        CHECK(Decide(Verdict::hazard, StripMode::strip, false, true, 1, &why) == Act::strip && why == nullptr);
        CHECK(Decide(Verdict::hazard, StripMode::lock, false, true, 1) == Act::lock);
        CHECK(Decide(Verdict::hazard, StripMode::off, false, true, 1) == Act::logged);
        CHECK(Decide(Verdict::hazard, StripMode::strip, false, false, 1) == Act::lock);  // bytes off: locked, never deleted blind
    }
    CHECK(StripModeOf(0) == StripMode::off && StripModeOf(1) == StripMode::strip && StripModeOf(2) == StripMode::lock);
    CHECK(StripModeOf(7) == StripMode::strip);
    CHECK(DeleteTakesState(1) && DeleteTakesState(2) && DeleteTakesState(8));
    CHECK(!DeleteTakesState(0) && !DeleteTakesState(3) && !DeleteTakesState(4));
    const char* why = "x";
    CHECK(Decide(Verdict::personal, StripMode::strip, false, true, 1, &why) == Act::keep && why == nullptr);
    CHECK(Decide(Verdict::gear, StripMode::strip, true, false, 0) == Act::keep);
    CHECK(Decide(Verdict::no_order, StripMode::lock, false, true, 1) == Act::keep);
    CHECK(Decide(Verdict::order, StripMode::strip, false, true, 1, &why) == Act::strip && why == nullptr);
    CHECK(Decide(Verdict::order, StripMode::strip, false, true, 8) == Act::strip);
    CHECK(Decide(Verdict::order, StripMode::off, false, true, 1, &why) == Act::logged && why);
    CHECK(Decide(Verdict::order, StripMode::lock, false, true, 1, &why) == Act::lock && why);
    CHECK(Decide(Verdict::order, StripMode::strip, true, true, 1, &why) == Act::lock && why);    // broke before
    CHECK(Decide(Verdict::order, StripMode::strip, false, false, 1, &why) == Act::lock && why);  // bytes off
    CHECK(Decide(Verdict::order, StripMode::strip, false, true, 4, &why) == Act::lock && why);   // state the request drops
    CHECK(std::strcmp(ActName(Act::strip), "stripped") == 0);
    // the order after a strip
    CHECK(OrderRunning(4) && OrderRunning(0x800) && !OrderRunning(0) && !OrderRunning(8));
    CHECK(StripBroke(4, 0) && StripBroke(4, 8) && StripBroke(0x800, 2));
    CHECK(!StripBroke(4, 4) && !StripBroke(4, 0x800) && !StripBroke(0, 0) && !StripBroke(2, 0));
    // the pass: once per load, after the world settles
    {
        LoadWatch w;
        CHECK(!LoadPassDue(w, false, 0, 0, 4000));
        CHECK(!LoadPassDue(w, true, 0, 1000, 4000));   // ready from 1000
        CHECK(!LoadPassDue(w, true, 0, 4999, 4000));
        CHECK(LoadPassDue(w, true, 0, 5000, 4000));     // first world, serial 0
        CHECK(!LoadPassDue(w, true, 0, 9000, 4000));    // once
        CHECK(!LoadPassDue(w, false, 0, 9500, 4000));   // a load starts
        CHECK(!LoadPassDue(w, true, 1, 10000, 4000));   // the next serial
        CHECK(!LoadPassDue(w, false, 1, 11000, 4000));  // not ready again: the wait restarts
        CHECK(!LoadPassDue(w, true, 1, 12000, 4000));
        CHECK(!LoadPassDue(w, true, 1, 15999, 4000));
        CHECK(LoadPassDue(w, true, 1, 16000, 4000));
        CHECK(!LoadPassDue(w, true, 1, 30000, 4000));
        CHECK(!LoadPassDue(w, true, 2, 30000, 4000));   // serial changes while ready (a quick reload)
        CHECK(LoadPassDue(w, true, 2, 34000, 4000));
    }
    char b[96];
    StripNotice("Fragile", 1, 0, b, sizeof b);
    CHECK(std::strcmp(b, "Fragile carries the order cargo") == 0);
    StripNotice("", 0, 2, b, sizeof b);
    CHECK(std::strcmp(b, "The host carries the order cargo; your copy is locked") == 0);
    StripNotice(nullptr, 0, 0, b, sizeof b);
    CHECK(b[0] == 0);
    StripNotice("H", 1, 0, b, 4);
    CHECK(std::strlen(b) == 3);
}

// Round 40 (M6 G55): cargo condition bytes and the receiver's watch of them.
void TestCond() {
    // the piece's float over the list item's durability, as the game's rate getters
    CHECK(CondByte(30000.0f, 30000) == 200 && CondByte(0.0f, 30000) == 0 && CondByte(18000.0f, 30000) == 120);
    CHECK(CondByte(51000.0f, 30000) == 200 && CondByte(-6000.0f, 30000) == 0);  // clamped like the getters
    CHECK(CondByte(50.0f, 0) == kCondUnknown);                                   // no durability: unknown (the getter says 0)
    CHECK(CondByte(std::nanf(""), 100) == kCondUnknown && CondByte(INFINITY, 100) == kCondUnknown);
    CHECK(CondByte(0.75f, 100) == 2 && CondByte(99.0f, 100) == 198);
    CHECK(CondPercent(200) == 100.0 && CondPercent(120) == 60.0 && CondPercent(1) == 0.5 && CondPercent(kCondUnknown) < 0);
    CHECK(!CondMoved(200, 200) && !CondMoved(200, 191) && CondMoved(200, 190) && CondMoved(100, 110));
    CHECK(CondMoved(kCondUnknown, 200) && CondMoved(200, kCondUnknown) && CondMoved(5, 0) && !CondMoved(0, 0));

    CondWatch w;
    const bool cargo[4] = {false, true, true, false};
    const std::uint8_t model[4] = {0, 2, 30, 0};
    std::uint8_t life[4] = {kCondUnknown, 200, 200, kCondUnknown}, coat[4] = {kCondUnknown, 200, kCondUnknown, kCondUnknown};
    CondChange ch[4];
    bool fresh = false;
    int worn = -1;
    // the first frame is the baseline: no changes
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4, &fresh, &worn) == 0 && fresh && worn == 0);
    // a small wear is not reported, a 5 % step is, against the last reported value
    life[1] = 195;
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4, &fresh, &worn) == 0 && !fresh && worn == 1);
    life[1] = 189;
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4, &fresh, &worn) == 1);
    CHECK(ch[0].item == 1 && ch[0].model == 2 && ch[0].life_was == 200 && ch[0].life == 189 && ch[0].coat_was == 200 && ch[0].coat == 200);
    life[1] = 120;
    coat[2] = 100;  // unknown -> known: reported
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4, &fresh, &worn) == 2 && worn == 2);
    CHECK(ch[0].item == 1 && ch[0].life_was == 189 && ch[0].life == 120 && ch[1].item == 2 && ch[1].coat_was == kCondUnknown && ch[1].coat == 100);
    // reaching 0 is always reported
    life[1] = 118;
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4) == 0);
    life[1] = 0;
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 4) == 1 && ch[0].life == 0 && ch[0].life_was == 120);
    // out-of-room changes are counted no further than cap
    life[1] = 200, coat[2] = 200;
    CHECK(w.Step(0x1234, 4, cargo, model, life, coat, ch, 1) == 1 && ch[0].item == 1);
    // another layout or count is a new baseline
    life[1] = 40;
    CHECK(w.Step(0x9999, 4, cargo, model, life, coat, ch, 4, &fresh, &worn) == 0 && fresh && worn == 1);
    CHECK(w.Step(0x9999, 3, cargo, model, life, coat, ch, 4, &fresh) == 0 && fresh);
    w.Reset();
    life[1] = 10;
    CHECK(w.Step(0x9999, 3, cargo, model, life, coat, ch, 4, &fresh) == 0 && fresh);
}
// GitHub issue #2 extra D2 review fix: the order mirror's piece list counts only when every chunk was read
void TestChunkedCount() {
    CHECK(ChunkedCount(3, 2, 2) == 3);
    CHECK(ChunkedCount(0, 2, 2) == 0);
    CHECK(ChunkedCount(3, 1, 2) == -1);  // one chunk unread: not whole, so no piece counts as new (none deleted)
    CHECK(ChunkedCount(0, 0, 2) == -1);
    CHECK(ChunkedCount(0, 0, 0) == -1);
}
// GitHub issue #37 (order_cargo_once): a second copy of the host's order cargo on her Sam between loads.
void TestOnce() {
    const char* why = nullptr;
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, true, 2, kOnceGraceMs) == OnceAct::remove);
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, true, 2, kOnceGraceMs - 1) == OnceAct::wait);  // a grant may still come
    CHECK(OnceDecide(Verdict::order, 20, true, true, false, true, 2, 99999, &why) == OnceAct::keep && why && std::strstr(why, "proxy"));
    CHECK(OnceDecide(Verdict::order, 20, false, false, false, true, 2, 99999) == OnceAct::keep);  // not an order the host has
    CHECK(OnceDecide(Verdict::no_order, 0, false, true, false, true, 2, 99999) == OnceAct::keep);
    CHECK(OnceDecide(Verdict::gear, 20, false, true, false, true, 2, 99999) == OnceAct::keep);
    CHECK(OnceDecide(Verdict::order, 0, false, true, false, true, 2, 99999) == OnceAct::keep);
    CHECK(OnceDecide(Verdict::order, 20, false, true, true, true, 2, 99999, &why) == OnceAct::locked && std::strstr(why, "broke"));
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, false, 2, 99999, &why) == OnceAct::locked && std::strstr(why, "byte checks"));
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, true, 5, 99999, &why) == OnceAct::locked && std::strstr(why, "state"));
    // review fix (round 12): she accepted the order first: its cargo stays hers when the host accepts it later
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, true, 2, 99999, &why, true) == OnceAct::keep && why && std::strstr(why, "before the host"));
    CHECK(OnceDecide(Verdict::order, 20, false, true, false, true, 2, 99999, &why, false) == OnceAct::remove);
    CHECK(OnceHersFirst(false, 1000, 1000 + kOnceFirstMs) && !OnceHersFirst(false, 1000, 1000 + kOnceFirstMs - 1));
    CHECK(!OnceHersFirst(true, 0, 1e9));  // the host has it: never hers first
    CHECK(std::strcmp(OnceActName(OnceAct::remove), "deleted (DeleteBaggage)") == 0);
}

// r16 (B2, cargo_menu_ground): the cargo menu's ground carrier counts as the ground; the mod's moves of such a piece wait.
void TestMenuGround() {
    CHECK(MenuGround(0xC, true, true, 0xC));
    CHECK(!MenuGround(0xC, true, false, 0xC));  // its slot not read: never
    CHECK(!MenuGround(0xC, false, true, 0xC));  // no holder slot
    CHECK(!MenuGround(0xC, true, true, 1));     // the slot is Sam's
    CHECK(!MenuGround(1, true, true, 0xC));     // on Sam
    CHECK(!MenuGround(0, false, false, 0));     // a loose piece is not the menu's
    // Lying: loose, or in the menu's ground carrier with the key on; never on Sam or in another holder
    CHECK(Lying(false, 0, false, false));
    CHECK(!Lying(false, 1, true, false));  // held with no holder seen: Sam's
    CHECK(!Lying(true, 0xC, false, true));  // cargo_menu_ground=0: today's read exactly
    CHECK(Lying(true, 0xC, true, true));
    CHECK(!Lying(true, 5, true, false));    // a vehicle
    CHECK(!Lying(true, 1, true, false));
    // the move's wait: none with the key off or a loose piece; caps by the menu-open bit
    CHECK(MenuWaitStep(false, true, -1, 0, true) == MenuWait::go);
    CHECK(MenuWaitStep(true, false, 100, 1e9, true) == MenuWait::go);
    CHECK(MenuWaitStep(true, true, -1, 5000, true) == MenuWait::wait);
    // r16 fixer: never a move on a piece still in the carrier: the open menu waits however long; closed, the game's release
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitOpenMs - 1, true) == MenuWait::wait);
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitOpenMs * 10, true) == MenuWait::wait);
    CHECK(!MenuWaitLong(0, kMenuWaitOpenMs - 1) && MenuWaitLong(0, kMenuWaitOpenMs) && !MenuWaitLong(-1, 1e9));
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs - 1, false) == MenuWait::wait);
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs, false) == MenuWait::release);
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs, true) == MenuWait::wait);  // the menu is open: its close releases it
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs + 1, false, 1, kMenuWaitClosedMs) == MenuWait::wait);  // retried 10 s apart
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs + kMenuReleaseRetryMs, false, 1, kMenuWaitClosedMs) == MenuWait::release);
    CHECK(MenuWaitStep(true, true, 0, 1e9, false, kMenuReleaseTries, 0) == MenuWait::wait);  // tries used up: it waits
    // the carrier check: the slot's carrier must be the menu's ground carrier when its address is known
    CHECK(MenuGroundCarrier(false, 0, false, 0));                 // not known: the type test alone
    CHECK(MenuGroundCarrier(true, 0x1000, true, 0x1000));
    CHECK(!MenuGroundCarrier(true, 0x2000, true, 0x1000));        // another carrier of type 12 (the terminal shelf?)
    CHECK(!MenuGroundCarrier(true, 0x1000, false, 0x1000));       // the slot's carrier not read
    CHECK(!MenuGroundCarrier(true, 0, true, 0));                  // the ground carrier not read
    static_assert(kCarGround == 0xC, "the ground carrier type");
}

// r20 (B1, cargo_hold_menu): the host's crash at ds.exe+0x3124365 (a cargo menu's snapshot restore stopped by the mod's refusal).
void TestHoldMenu() {
    // A: the whole truth table: never under the force flag, never for a piece an open menu took out of its slot
    CHECK(MayRefuse(false, false, false));
    CHECK(MayRefuse(false, false, true));   // on foot a loose piece has no slot either: his pick-up is refused as before
    CHECK(MayRefuse(false, true, false));   // the menu's direct take asks before it detaches: refused as before
    CHECK(!MayRefuse(false, true, true));
    CHECK(!MayRefuse(true, false, false) && !MayRefuse(true, false, true) && !MayRefuse(true, true, false) && !MayRefuse(true, true, true));
    CHECK(Detached(true, 0, false) && Detached(true, 0xC, false));
    CHECK(!Detached(true, 0xC, true) && !Detached(true, 1, false) && !Detached(true, 1, true));
    CHECK(Detached(false, 1, true));  // not read: as taken out (a menu's move is left to the game)
    // C: the menu's two signals
    MenuSignals s;
    s.ctx_ok = true, s.flags_read = true, s.gs_read = true;
    CHECK(!MenuUp(s) && MenuClear(s) && !MenuUpNarrow(s));
    s.flags = 0x02;  // the old "open" bit: set only as the menu ends
    CHECK(!MenuUp(s) && MenuClear(s));
    s.flags = 0xA2;  // the tester's log at the menu's end
    CHECK(MenuUp(s) && !MenuClear(s) && MenuUpNarrow(s));
    s.flags = 0x24;
    CHECK(!MenuUp(s) && MenuClear(s));
    for (int b = 0; b < 64; ++b) {
        s.gs = 1ull << b;
        const bool list = b == 0 || b == 1 || b == 2 || b == 4 || b == 5 || b == 21;
        CHECK(MenuUp(s) == list && MenuClear(s) == !list);
        CHECK(MenuUpNarrow(s) == (b == 4 || b == 21));  // the pause menu, the cuff device and the terminal change nothing on foot
    }
    s.gs = 0, s.flags_read = false;  // the context should read and does not: up, never released
    CHECK(MenuUp(s) && !MenuClear(s) && MenuUpNarrow(s));
    s.ctx_ok = false;  // its byte checks failed: the game state alone; never released
    CHECK(!MenuUp(s) && !MenuClear(s) && !MenuUpNarrow(s));
    s.gs = 1ull << 4;
    CHECK(MenuUp(s) && MenuUpNarrow(s));
    s.gs_read = false;
    CHECK(!MenuUp(s) && !MenuClear(s));
    s.ctx_ok = s.flags_read = true, s.flags = 0;
    CHECK(!MenuClear(s));  // the game state not read: never released
    // the release: only with both signals clear for the whole 60 s
    CHECK(MenuWaitStep(true, true, 0, 1e6, false, 0, -1, kMenuWaitClosedMs - 1) == MenuWait::wait);
    CHECK(MenuWaitStep(true, true, 0, 1e6, false, 0, -1, kMenuWaitClosedMs) == MenuWait::release);
    CHECK(MenuWaitStep(true, true, 0, 1e6, true, 0, -1, 1e6) == MenuWait::wait);
    CHECK(MenuWaitStep(true, true, 0, kMenuWaitClosedMs - 1, false, 0, -1, 1e6) == MenuWait::wait);
    CHECK(MenuWaitStep(true, false, 0, 1e6, false, 0, -1, 0) == MenuWait::go);
    // B: the adoption's list without the held pieces
    std::uintptr_t in[kMenuListMax + 1], out[kMenuListMax];
    for (unsigned i = 0; i <= kMenuListMax; ++i) in[i] = 0x1000 + i;
    unsigned sk = 9;
    const int cap = static_cast<int>(kMenuListMax);
    CHECK(MenuListFilter(in, 4, out, cap, &sk, [](std::uintptr_t) { return false; }) == 4 && sk == 0 && out[3] == 0x1003);
    CHECK(MenuListFilter(in, 4, out, cap, &sk, [](std::uintptr_t p) { return p == 0x1001; }) == 3 && sk == 1 && out[0] == 0x1000 && out[1] == 0x1002 && out[2] == 0x1003);
    CHECK(MenuListFilter(in, 4, out, cap, &sk, [](std::uintptr_t) { return true; }) == 0 && sk == 4);
    CHECK(MenuListFilter(in, cap, out, cap, &sk, [](std::uintptr_t) { return false; }) == cap);
    CHECK(MenuListFilter(in, cap + 1, out, cap, &sk, [](std::uintptr_t) { return true; }) == -1 && sk == 0);  // too long: the game's own list
    CHECK(MenuListFilter(nullptr, 1, out, cap, &sk, [](std::uintptr_t) { return true; }) == -1);
    CHECK(MenuListFilter(in, 0, out, cap, &sk, [](std::uintptr_t) { return true; }) == 0);
    in[1] = 0;  // an empty entry is passed on as it is
    CHECK(MenuListFilter(in, 2, out, cap, &sk, [](std::uintptr_t) { return true; }) == 1 && out[0] == 0 && sk == 1);
    static_assert(kMenuKindKeep == 5, "the piece the caller stored as adopted");
    // F: only a baggage row whose piece has no slot
    CHECK(MenuRowStranded(2, 0x1000, true, 0));
    CHECK(!MenuRowStranded(2, 0x1000, true, 0x2000) && !MenuRowStranded(2, 0, true, 0) && !MenuRowStranded(1, 0x1000, true, 0) && !MenuRowStranded(0, 0x1000, true, 0));
    CHECK(!MenuRowStranded(2, 0x1000, false, 0));  // not read: the call as it is
    CHECK(MenuRowsOk(true, 1) && MenuRowsOk(true, kMenuRowsMax));
    CHECK(!MenuRowsOk(true, 0) && !MenuRowsOk(true, -1) && !MenuRowsOk(true, kMenuRowsMax + 1) && !MenuRowsOk(false, 5));
}

// Round 19 (B1, bag_edit_gate): no mod DeleteBaggage under a screen that lists cargo slots (the guest's crash at
// ds.exe+0x319A0C0: the hand-over menu read a slot the after-load strip cleared under it).
void TestBagEdit() {
    const double kOpen = 1e9;  // the menu bits clear for long
    // the shared constant: the after-load work waits for the same 17 bits as the D2 mirror delete
    static_assert(kBagPassGs == st::storyrules::kMirrorDeleteGsBlock, "kBagPassGs == kMirrorDeleteGsBlock");
    static_assert((kBagPassGs & kBagMenuGs) == kBagMenuGs, "the menu bits are in the pass set");
    // each menu bit blocks both sets
    for (int bit : {0, 1, 2, 4, 5, 21}) {
        CHECK(BagEditBlock(true, 1ull << bit, false, kOpen) == BagEdit::menu);
        CHECK(BagEditBlock(true, 1ull << bit, true, kOpen) == BagEdit::menu);
    }
    // the pass-only bits: busy for the after-load work, clear for the callers' deletes
    for (int bit : {6, 13, 14, 17, 18, 19, 22, 26, 27, 28, 29}) {
        CHECK(BagEditBlock(true, 1ull << bit, true, kOpen) == BagEdit::busy);
        CHECK(BagEditBlock(true, 1ull << bit, false, kOpen) == BagEdit::clear);
    }
    // bits of neither: WeaponSelector 7, Subspace 8, KnotSpace 9, Result 11, bit35
    for (int bit : {7, 8, 9, 11, 35}) {
        CHECK(BagEditBlock(true, 1ull << bit, true, kOpen) == BagEdit::clear);
        CHECK(BagEditBlock(true, 1ull << bit, false, kOpen) == BagEdit::clear);
    }
    // the tester's states: TerminalOperation (0x1), TerminalOperation|HandcuffDevice (0x21), +Cutscene (0x61)
    CHECK(BagEditBlock(true, 0x1, true, kOpen) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0x21, false, kOpen) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0x61, false, kOpen) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0x61, true, kOpen) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0x20 | (1ull << 8), false, kOpen) == BagEdit::menu);  // the map over the cargo menu (HandcuffDevice|Subspace)
    // the open world
    CHECK(BagEditBlock(true, 0, true, kOpen) == BagEdit::clear);
    CHECK(BagEditBlock(true, 0, false, kOpen) == BagEdit::clear);
    // critique K1: the playable private room (Cutscene + a room bit, nothing else): clear for both
    for (std::uint64_t room : {1ull << 3, 1ull << 30, 1ull << 39, (1ull << 3) | (1ull << 39)}) {
        CHECK(BagEditBlock(true, 0x40 | room, true, kOpen) == BagEdit::clear);
        CHECK(BagEditBlock(true, 0x40 | room, false, kOpen) == BagEdit::clear);
        CHECK(BagEditBlock(true, 0x40 | room | 0x1, true, kOpen) == BagEdit::menu);   // the room's cargo screen (TerminalOperation)
        CHECK(BagEditBlock(true, 0x40 | room | 0x1, false, kOpen) == BagEdit::menu);
        CHECK(BagEditBlock(true, room | (1ull << 18), true, kOpen) == BagEdit::busy);  // a movie in the room is still one
        CHECK(BagEditBlock(true, room | (1ull << 22), true, kOpen) == BagEdit::busy);  // a load too
    }
    // unread: blocked, whatever was asked (never delete blind)
    CHECK(BagEditBlock(false, 0, false, kOpen) == BagEdit::unread);
    CHECK(BagEditBlock(false, 0, true, kOpen) == BagEdit::unread);
    // critique K2: the settle after the menu bits clear (1.5 s), for both sets
    CHECK(BagEditBlock(true, 0, false, 0) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0, false, kBagClearMs - 1) == BagEdit::menu);
    CHECK(BagEditBlock(true, 0, false, kBagClearMs) == BagEdit::clear);
    CHECK(BagEditBlock(true, 0, true, 100) == BagEdit::menu);
    CHECK(BagEditBlock(true, 1ull << 6, true, 100) == BagEdit::busy);  // a cutscene says busy before the settle
    // the reasons
    CHECK(std::strcmp(BagEditWhy(BagEdit::menu), "a terminal or cargo menu is up in this game") == 0);
    CHECK(std::strcmp(BagEditWhy(BagEdit::busy), "a cutscene, load or Game Over is up in this game") == 0);
    CHECK(std::strcmp(BagEditWhy(BagEdit::unread), "the game state is unreadable") == 0);
    CHECK(std::strcmp(BagEditWhy(BagEdit::clear), "nothing is up in this game") == 0);
}

// The deferred deletes' queue (G3): one entry per index, full at kDeferMax, dropped only on a new world (review fix: never aged
// out while the screen stays up).
void TestDefer() {
    DeferQueue q;
    CHECK(q.Count() == 0);
    Deferred d;
    d.kind = DeferKind::proxy, d.idx = 36, d.code = 0x33490454u, d.serial = 5, d.t = 1000;
    CHECK(q.Add(d));
    CHECK(q.Count() == 1);
    CHECK(q.Pending(36, 0x33490454u));
    CHECK(!q.Pending(36, 0x11111111u));  // another NameCode in that slot: not this entry
    CHECK(!q.Pending(37, 0x33490454u));
    // dedupe by index: a newer request for slot 36 replaces the older (one call per slot)
    Deferred d2 = d;
    d2.kind = DeferKind::kit, d2.code = 0x22222222u, d2.t = 2000;
    CHECK(q.Add(d2));
    CHECK(q.Count() == 1);
    CHECK(q.Pending(36, 0x22222222u));
    CHECK(!q.Pending(36, 0x33490454u));
    // full: kDeferMax distinct indices, the next refused
    DeferQueue f;
    for (int i = 0; i < kDeferMax; ++i) {
        Deferred x = d;
        x.idx = static_cast<std::uint32_t>(100 + i);
        CHECK(f.Add(x));
    }
    CHECK(f.Count() == kDeferMax);
    Deferred y = d;
    y.idx = 999;
    CHECK(!f.Add(y));
    Deferred same = d;
    same.idx = 100;  // an index already queued still fits (replaced)
    CHECK(f.Add(same));
    CHECK(f.Count() == kDeferMax);
    // the drain's steps
    CHECK(DeferDecide(d, false, 5) == DeferStep::wait);       // the screen still up
    CHECK(DeferDecide(d, true, 5) == DeferStep::go);          // closed: made
    CHECK(DeferDecide(d, true, 6) == DeferStep::drop_world);  // a load replaced the world
    CHECK(DeferDecide(d, false, 6) == DeferStep::drop_world);
    // review fix: the host in his terminal (or she in her map) for 5 minutes: the entry still waits, then is made (no drop)
    CHECK(DeferDecide(d, false, 5) == DeferStep::wait);
    CHECK(!DeferLong(d, 1000 + kDeferLongMs - 1));
    CHECK(DeferLong(d, 1000 + kDeferLongMs));  // the long-wait line once
    Deferred told = d;
    told.told = true;
    CHECK(!DeferLong(told, 1000 + 300000));
    CHECK(DeferDecide(told, true, 5) == DeferStep::go);
    CHECK(std::strcmp(DeferStepText(DeferStep::drop_world), "a load replaced the world") == 0);
    // review fix: the drain's gate: the menu bits and their settle, then no load / area change / Game Over / faint / movie /
    // in-game cutscene; a cutscene alone (6) and the private room do not hold it
    const double kOpen = kBagClearMs + 1;
    CHECK(BagDrainBlock(true, 0, kOpen) == BagEdit::clear);
    CHECK(BagDrainBlock(true, 1ull << 6, kOpen) == BagEdit::clear);
    CHECK(BagDrainBlock(true, (1ull << 6) | (1ull << 3), kOpen) == BagEdit::clear);
    for (int bit : {13, 14, 17, 18, 19, 22, 26, 27, 28, 29}) CHECK(BagDrainBlock(true, 1ull << bit, kOpen) == BagEdit::busy);
    CHECK(BagDrainBlock(true, (1ull << 0) | (1ull << 29), kOpen) == BagEdit::menu);  // the terminal closing into an area change
    CHECK(BagDrainBlock(true, 1ull << 29, kOpen) == BagEdit::busy);                  // ... its menu bit gone: still waits
    CHECK(BagDrainBlock(true, 0, kBagClearMs - 1) == BagEdit::menu);                 // the settle
    CHECK(BagDrainBlock(false, 0, kOpen) == BagEdit::unread);
    static_assert((kBagDrainGs & kBagMenuGs) == 0 && (kBagDrainGs & (1ull << 6)) == 0, "the drain set: no menu bit, no Cutscene");
    // review fix: only a real screen defers; an unreadable state refuses (never a reported-but-unmade delete)
    CHECK(BagEditDefers(BagEdit::menu));
    CHECK(!BagEditDefers(BagEdit::unread));
    CHECK(!BagEditDefers(BagEdit::busy));
    CHECK(!BagEditDefers(BagEdit::clear));
    // the proxy re-check: a slot that became a granted proxy since it was queued is refused; one that was is kept as asked
    CHECK(DeferProxyOk(false, false));
    CHECK(!DeferProxyOk(false, true));
    CHECK(DeferProxyOk(true, true));
    CHECK(DeferProxyOk(true, false));
}

}  // namespace

int main() {
    TestBagEdit();
    TestDefer();
    TestMenuGround();
    TestHoldMenu();
    TestModels();
    TestSend();
    TestReceive();
    TestNames();
    TestGameModel();
    TestSendExact();
    TestFallback();
    TestStrip();
    TestCond();
    TestChunkedCount();
    TestOnce();
    std::printf("cargo_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
