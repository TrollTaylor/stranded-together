// Per-body fit rows (native/mod/body_fit.hpp, docs/real-partner-body.md section 48): Fragile's rows bit-identical to the four
// Fragile-only checks they replace, the derived defaults of every other body, the head cover. No game.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "body_fit.hpp"
#include "body_table.hpp"
#include "gear_odra.hpp"

using namespace st;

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

bodyfit::Fit FitOf(const char* key) {
    const bodies::Body* b = bodies::FindByKey(key);
    return b ? bodyfit::For(b->id, b->flags) : bodyfit::Fit{};
}

// The values real_body.cpp's kHeadgearRows held for ids 3 and 16 before 2026-12-08 (runs 20261118-105952, 20261120-024449).
void TestFragileUnchanged() {
    const std::int16_t was[8][3] = {{0, -4, 11}, {0, -4, 11}, {0, -4, 11}, {0, -4, 11}, {0, -12, 42}, {0, -12, 35}, {0, -12, 40}, {0, -12, 38}};
    for (const char* key : {"fragile", "fragile_suit"}) {
        const bodyfit::Fit f = FitOf(key);
        CHECK(f.head_row && !f.derived);
        CHECK(std::memcmp(f.head, was, sizeof(was)) == 0);
        // g_own_hoodless / g_own_fragile were "key starts with fragile": no hood, the Odradek on the chest
        CHECK(f.hoodless && f.odra == bodyfit::kOdraChest);
        CHECK(f.cover == 0);
    }
    // IsHerSuit was "key == fragile_suit": only her porter suit wears her own boots
    CHECK(FitOf("fragile_suit").feet == bodyfit::kFeetOwn);
    CHECK(FitOf("fragile").feet == bodyfit::kFeetScaled);
    // every body whose key starts with "fragile" keeps the old hood and Odradek answers; no other body has them
    for (std::size_t i = 0; i < bodies::Count(); ++i) {
        const bodies::Body& b = bodies::At(i);
        const bool was_fragile = std::strncmp(b.key, "fragile", 7) == 0;
        const bodyfit::Fit f = bodyfit::For(b.id, b.flags);
        CHECK(f.hoodless == was_fragile);
        if (was_fragile) CHECK(f.odra == bodyfit::kOdraChest && f.head_row);
        CHECK((f.feet == bodyfit::kFeetOwn) == (std::strcmp(b.key, "fragile_suit") == 0));
    }
}

void TestDerived() {
    // Sam's Skeleton object: the shoulder, no offsets, nothing covered
    const bodyfit::Fit sam = FitOf("sam");
    CHECK(sam.derived && !sam.head_row && sam.cover == 0 && sam.odra == bodyfit::kOdraShoulder && !sam.hoodless);
    const bodyfit::Fit guard = FitOf("guard");
    CHECK(guard.odra == bodyfit::kOdraShoulder && !guard.head_row);
    // an own skeleton copy: the chest (Fragile's rule; Mama's own HLP_Odradek is on joint 5), the head lift (no row)
    const bodyfit::Fit mama = FitOf("mama");
    CHECK(mama.derived && mama.odra == bodyfit::kOdraChest && !mama.head_row && !mama.hoodless);
    CHECK(FitOf("diehardman").odra == bodyfit::kOdraChest);  // default_male_v01: not Sam's object
    // every table body: Sam's skeleton -> shoulder unless a row says otherwise
    for (std::size_t i = 0; i < bodies::Count(); ++i) {
        const bodies::Body& b = bodies::At(i);
        const bodyfit::Fit f = bodyfit::For(b.id, b.flags);
        CHECK(f.body_id == b.id);
        if (f.derived) CHECK(f.odra == ((b.flags & bodies::kSamSkeleton) ? bodyfit::kOdraShoulder : bodyfit::kOdraChest));
        CHECK(f.odra == bodyfit::kOdraShoulder || f.odra == bodyfit::kOdraChest);
        // a tuned head row only where the self fit runs (an own skeleton copy)
        if (f.head_row) CHECK(!(b.flags & bodies::kSamSkeleton));
    }
    // no body / an unknown id: Sam's defaults
    const bodyfit::Fit none = bodyfit::For(0, bodyfit::kFlagSamSkeleton);
    CHECK(none.odra == bodyfit::kOdraShoulder && none.cover == 0);
    static_assert(bodyfit::kFlagSamSkeleton == bodies::kSamSkeleton, "body_fit.hpp repeats the table flag");
    // every row names a table body
    for (std::size_t i = 0; i < bodyfit::kRowCount; ++i) CHECK(bodies::FindById(bodyfit::kRows[i].body_id) != nullptr);
    // the anchor joint as partner_gear asks for it
    CHECK(gearodra::AnchorJointFor(FitOf("mama").odra, -1) == gearodra::kJointSpine5);
    CHECK(gearodra::AnchorJointFor(FitOf("porter").odra, -1) == gearodra::kJointShoulderL);
    CHECK(gearodra::AnchorJointFor(FitOf("mama").odra, 35) == 35);  // `gear 40 4 <j>` wins
    CHECK(gearodra::AnchorJointFor(0, -1) == gearodra::kJointShoulderL);
    CHECK(gearodra::AnchorJointFor(bodyfit::kOdraChest, -1) == gearodra::AnchorJoint(true, -1));
    CHECK(gearodra::AnchorJointFor(bodyfit::kOdraShoulder, -1) == gearodra::AnchorJoint(false, -1));
}

void TestCover() {
    // the porter (the launcher's Recommended row): Sam's hats and glasses hidden on him (the user's decision 2026-12-08)
    const bodyfit::Fit porter = FitOf("porter");
    CHECK(porter.cover == bodyfit::kCoverAll);
    for (int i = 0; i < bodyfit::kItems; ++i) CHECK(bodyfit::Covers(porter, i));
    CHECK(!bodyfit::Covers(porter, -1) && !bodyfit::Covers(porter, 8));
    // hats only: items 4..7 covered, the glasses 0..3 not
    bodyfit::Fit hats;
    hats.cover = bodyfit::kCoverHats;
    for (int i = 0; i < bodyfit::kFirstCap; ++i) CHECK(!bodyfit::Covers(hats, i));
    for (int i = bodyfit::kFirstCap; i < bodyfit::kItems; ++i) CHECK(bodyfit::Covers(hats, i));
    bodyfit::Fit glasses;
    glasses.cover = bodyfit::kCoverGlasses;
    for (int i = 0; i < bodyfit::kFirstCap; ++i) CHECK(bodyfit::Covers(glasses, i));
    for (int i = bodyfit::kFirstCap; i < bodyfit::kItems; ++i) CHECK(!bodyfit::Covers(glasses, i));
    // the helmeted bodies from run 20261209-092405 cover; bareheaded ones (bridges, doctors, prepper) do not
    for (const char* key : {"soldier_ww1", "soldier_ww2_v04", "soldier_afghan", "security", "guard_fbk", "demens", "porter_v01"})
        CHECK(FitOf(key).cover == bodyfit::kCoverAll);
    for (const char* key : {"bridges_member", "doctor", "prepper", "deadman", "amelie", "bridget"}) CHECK(FitOf(key).cover == 0);
    // review fix: the older bodies from run 20261209-190200: Die-Hardman's mask and Higgs' hood cover; the plain porter, the
    // guard, the drivers and Cliff wear Sam's cap
    for (const char* key : {"diehardman", "higgs"}) CHECK(FitOf(key).cover == bodyfit::kCoverAll);
    for (const char* key : {"porter_plain", "guard", "cliff", "medic", "bridges_driver", "bridges_driver_ntm"}) CHECK(FitOf(key).cover == 0);
    CHECK(FitOf("diehardman").odra == bodyfit::kOdraChest && FitOf("higgs").odra == bodyfit::kOdraChest);  // own skeletons: derived
    // every row names a real body, once
    for (std::size_t i = 0; i < bodyfit::kRowCount; ++i) {
        CHECK(bodies::FindById(bodyfit::kRows[i].body_id) != nullptr);
        for (std::size_t j = i + 1; j < bodyfit::kRowCount; ++j) CHECK(bodyfit::kRows[i].body_id != bodyfit::kRows[j].body_id);
    }
    // Sam and Fragile never cover
    CHECK(FitOf("sam").cover == 0 && FitOf("fragile_suit").cover == 0);
    // a covering body never also draws the hat in the rain (hoodless): the two would fight
    for (std::size_t i = 0; i < bodies::Count(); ++i) {
        const bodies::Body& b = bodies::At(i);
        const bodyfit::Fit f = bodyfit::For(b.id, b.flags);
        CHECK(!(f.hoodless && (f.cover & bodyfit::kCoverHats)));
    }
}

// GitHub #34: the raised hood only on the porter-suit bodies (hood_suit_only=1); every other body wears Sam's hat in the rain.
void TestPorterSuit() {
    // the list (body_table.cpp keys): Sam's suits, the porters in the suit, Fragile's porter suit, Higgs' porter disguise
    for (const char* key : {"sam", "porter", "sam_mule", "fragile_suit", "sam_mule_flutter", "higgs_porter", "porter_v01", "porter_v02"}) {
        const bodies::Body* b = bodies::FindByKey(key);
        CHECK(b != nullptr);
        CHECK(FitOf(key).porter_suit);
        CHECK(bodyfit::HoodDrawn(FitOf(key), true) && bodyfit::HoodDrawn(FitOf(key), false));
    }
    for (const char* key : {"mama", "diehardman", "deadman", "fragile", "fragile_v01", "fragile_aged", "fragile_naked", "porter_plain", "prepper",
                            "sam_child", "sam_wear", "sam_private", "sam_naked", "higgs", "guard", "medic", "bridges_member", "soldier_ww1"}) {
        const bodyfit::Fit f = FitOf(key);
        CHECK(!f.porter_suit);
        CHECK(!bodyfit::HoodDrawn(f, true));
        CHECK(bodyfit::HoodDrawn(f, false));  // hood_suit_only=0: v1.0.6, the hood on every body
    }
    // every id in the list names a table body; the count matches the table
    std::size_t n = 0;
    for (std::size_t i = 0; i < bodies::Count(); ++i) {
        const bodies::Body& b = bodies::At(i);
        const bodyfit::Fit f = bodyfit::For(b.id, b.flags);
        CHECK(f.porter_suit == bodyfit::WearsPorterSuit(b.id));
        n += f.porter_suit ? 1u : 0u;
    }
    CHECK(n == sizeof(bodyfit::kPorterSuitIds));
    for (std::uint8_t id : bodyfit::kPorterSuitIds) CHECK(bodies::FindById(id) != nullptr);
    // no body (id 0) and the default Fit: Sam's own model, his own hood
    CHECK(bodyfit::For(0, bodyfit::kFlagSamSkeleton).porter_suit);
    CHECK(bodyfit::Fit{}.porter_suit);
    CHECK(!bodyfit::WearsPorterSuit(0) && !bodyfit::WearsPorterSuit(255));
    // the hat in the rain: with hood_suit_only=0 exactly Fragile's rows (v1.0.6, section 26.8)
    for (std::size_t i = 0; i < bodies::Count(); ++i) {
        const bodies::Body& b = bodies::At(i);
        const bodyfit::Fit f = bodyfit::For(b.id, b.flags);
        CHECK(bodyfit::HatInRain(f, false, true) == f.hoodless);
        CHECK(bodyfit::HatInRain(f, false, false) == f.hoodless);
        // with hood_suit_only=1: every body without a hood drawn, unless its own head covers Sam's hats (head_cover on)
        const bool want = (f.hoodless || !f.porter_suit) && !(f.cover & bodyfit::kCoverHats);
        CHECK(bodyfit::HatInRain(f, true, true) == want);
        CHECK(bodyfit::HatInRain(f, true, false) == (f.hoodless || !f.porter_suit));
    }
    CHECK(bodyfit::HatInRain(FitOf("mama"), true, true));
    CHECK(bodyfit::HatInRain(FitOf("deadman"), true, true));
    CHECK(!bodyfit::HatInRain(FitOf("diehardman"), true, true));  // his mask covers Sam's cap: never worn on him
    CHECK(bodyfit::HatInRain(FitOf("diehardman"), true, false));   // head_cover=0: he wears it, and keeps it in the rain
    CHECK(!bodyfit::HatInRain(FitOf("sam"), true, true));          // his own hood hides it, as in the game
    CHECK(!bodyfit::HatInRain(FitOf("sam_mule"), true, true));
    CHECK(!bodyfit::HatInRain(FitOf("porter"), true, true));
    CHECK(bodyfit::HatInRain(FitOf("fragile_suit"), true, true));  // unchanged: her hood is drawn and hides it (OwnHoodDrawnUp)
    CHECK(bodyfit::HatInRain(FitOf("fragile"), true, true));
    CHECK(!bodyfit::HatInRain(bodyfit::Fit{}, true, true));
}
}  // namespace

int main() {
    TestFragileUnchanged();
    TestDerived();
    TestCover();
    TestPorterSuit();
    std::printf("body_fit_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
