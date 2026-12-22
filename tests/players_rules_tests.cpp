// More than two players, stage 1, the pure part (native/mod/players_rules.hpp): which of the host's scene messages go to every
// guest, which a late second guest gets again, and when the second partner's body shows. No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "players_rules.hpp"
#include "scene_rules.hpp"

using namespace st::players;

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

// The wire numbers here are scene_rules.hpp's.
namespace R = st::scenerules;
static_assert(kScnHello == R::kScnHello && kScnCut == R::kScnCut && kScnPause == R::kScnPause && kScnResume == R::kScnResume, "players_rules.hpp keeps scene_rules.hpp's wire numbers");
static_assert(kScnSkip == R::kScnSkip && kScnArea == R::kScnArea && kScnStoryTag == R::kScnStoryTag && kScnCutPlan == R::kScnCutPlan, "players_rules.hpp keeps scene_rules.hpp's wire numbers");
static_assert(kScnDown == R::kScnDown && kScnNode == R::kScnNode && kScnFast == R::kScnFast && kScnCaps == R::kScnCaps, "players_rules.hpp keeps scene_rules.hpp's wire numbers");
static_assert(kScnLike == R::kScnLike && kScnLook == R::kScnLook && kScnSets == R::kScnSets && kScnCutAsk == R::kScnCutAsk, "players_rules.hpp keeps scene_rules.hpp's wire numbers");
static_assert(kScnCutAns == R::kScnCutAns && kScnCaps3 == R::kScnCaps3 && kScnFacts == R::kScnFacts && kScnFactReq == R::kScnFactReq, "players_rules.hpp keeps scene_rules.hpp's wire numbers");
static_assert(kScnResync == R::kScnResync && kScnMovie == R::kScnMovie && kScnFhit == R::kScnFhit && kScnFun == R::kScnFun, "players_rules.hpp keeps scene_rules.hpp's wire numbers");

void TestSceneType() {
    std::uint8_t b[12] = {'S', 'C', 'N', '1', 1, 7, 0, 0};
    CHECK(SceneType(b, sizeof(b)) == 7);
    CHECK(SceneType(b, 7) == -1);  // shorter than the header
    b[4] = 2;
    CHECK(SceneType(b, sizeof(b)) == -1);  // another version
    b[4] = 1;
    b[3] = '2';
    CHECK(SceneType(b, sizeof(b)) == -1);  // not SCN1 (another channel 6 message)
    CHECK(SceneType(nullptr, 12) == -1);
    const std::uint8_t bts[8] = {'B', 'T', 'S', '1', 1, 0, 0, 0};
    CHECK(SceneType(bts, sizeof(bts)) == -1);
}

void TestToEveryGuest() {
    // the host's follow: to both guests
    for (int t : {kScnHello, kScnCut, kScnPause, kScnResume, kScnSkip, kScnArea, kScnStoryTag, kScnCutPlan, kScnNode, kScnFast, kScnCaps,
                  kScnSets, kScnCaps3, kScnFacts, kScnMovie, kScnFun})
        CHECK(ToEveryGuest(t));
    // the first guest's only, or a guest's own
    for (int t : {kScnDown, kScnLike, kScnLook, kScnCutAsk, kScnCutAns, kScnFactReq, kScnResync, kScnFhit}) CHECK(!ToEveryGuest(t));
    CHECK(!ToEveryGuest(-1) && !ToEveryGuest(99));
}

void TestKept() {
    CHECK(KeptForLateGuest(kScnHello) && KeptForLateGuest(kScnCaps) && KeptForLateGuest(kScnCaps3) && KeptForLateGuest(kScnFun));
    CHECK(!KeptForLateGuest(kScnCut) && !KeptForLateGuest(kScnArea));
    CHECK(KeptIndex(kScnHello) == 0 && KeptIndex(kScnCaps) == 1 && KeptIndex(kScnCaps3) == 2 && KeptIndex(kScnFun) == 3 && KeptIndex(kScnCut) == -1);
    for (int t = 0; t < 32; ++t)
        if (KeptForLateGuest(t)) CHECK(ToEveryGuest(t) && KeptIndex(t) >= 0 && KeptIndex(t) < static_cast<int>(kKeptTypes));
}

ShowIn Ready() {
    ShowIn in;
    in.feature = true;
    in.local_active = true;
    in.have_pose = true;
    in.pose_age_ms = 30;
    in.joints_known = true;
    in.since_local_ms = 10000;
    return in;
}

void TestShow() {
    CHECK(ShowDecide(Ready()) == Show::yes);
    ShowIn in = Ready();
    in.feature = false;
    CHECK(ShowDecide(in) == Show::off);
    in = Ready();
    in.local_active = false;
    CHECK(ShowDecide(in) == Show::asleep);
    in = Ready();
    in.local_cut = true;
    CHECK(ShowDecide(in) == Show::cutscene);  // cutscenes always show Sam: no partner body
    in = Ready();
    in.have_pose = false;
    CHECK(ShowDecide(in) == Show::no_pose);
    in = Ready();
    in.pose_age_ms = kStaleMs + 1;
    CHECK(ShowDecide(in) == Show::stale);
    in.pose_age_ms = kStaleMs;
    CHECK(ShowDecide(in) == Show::yes);
    in = Ready();
    in.pose_hidden = true;
    CHECK(ShowDecide(in) == Show::hidden);
    in = Ready();
    in.joints_known = false;
    CHECK(ShowDecide(in) == Show::no_joints);
    in = Ready();
    in.since_local_ms = kSettleMs - 1;
    CHECK(ShowDecide(in) == Show::settling);
    for (int s = 0; s <= static_cast<int>(Show::settling); ++s) CHECK(std::strcmp(ShowText(static_cast<Show>(s)), "?") != 0);
}

void TestPlayTime() {
    // the newest frame 1000 (sender clock) arrived at our 5000; now 5050, delay 100: 1000 + 50 - 100 = 950
    CHECK(PlayTime(1000, 500, 5050, 5000, 100) == 950);
    // never past the newest, never before the oldest
    CHECK(PlayTime(1000, 500, 9000, 5000, 100) == 1000);
    CHECK(PlayTime(1000, 990, 5000, 5000, 100) == 990);
}

// (review) the second partner's frame filter: a relayed player's new game (her seq from 0 again) or another player in the slot
// starts the source over; a late datagram is only dropped
void TestTakeSeq() {
    CHECK(TakeSeq(false, 50000, 1, 0) == SeqTake::take);          // nothing taken yet
    CHECK(TakeSeq(true, 100, 101, 0) == SeqTake::take);           // newer
    CHECK(TakeSeq(true, 0xFFFFFFF0u, 5, 0) == SeqTake::take);     // newer across the wrap
    CHECK(TakeSeq(true, 100, 100, 50) == SeqTake::drop);          // a duplicate
    CHECK(TakeSeq(true, 100, 90, 50) == SeqTake::drop);           // a late datagram
    CHECK(TakeSeq(true, 1000, 1000 - kRestartBackSeq, 50) == SeqTake::drop);
    CHECK(TakeSeq(true, 50000, 1, 50) == SeqTake::restart);       // her game restarted: the seq far behind
    CHECK(TakeSeq(true, 1000, 1000 - kRestartBackSeq - 1, 50) == SeqTake::restart);
    CHECK(TakeSeq(true, 100, 3, kRestartQuietMs) == SeqTake::restart);   // a short old run, but nothing taken for 2 s
    CHECK(TakeSeq(true, 100, 3, kRestartQuietMs - 1) == SeqTake::drop);
    CHECK(TakeSeq(true, 100, 200, 60000) == SeqTake::take);       // a newer seq after a quiet spell is just taken
}
// r15 (critique 17): the CAPS3 frame a second guest's slot gets has every bit from 0x8000 up masked (scene_rules.hpp's rule)
void TestMaskCaps3() {
    static_assert(kCaps3SecondGuestKeep == R::Caps3ForSecondGuest(0xFFFFFFFFu), "players_rules.hpp keeps scene_rules.hpp's second-guest mask");
    std::uint8_t b[R::kScnCaps3Size] = {};
    const std::uint32_t full = R::kCap3Known | 0x10000u | 0x400000u;
    CHECK(R::EncodeCaps3(5, full, b, sizeof(b)) == R::kScnCaps3Size);
    CHECK(MaskCaps3ForLaterGuest(b, sizeof(b)));
    std::uint32_t c3 = 0;
    CHECK(R::DecodeCaps3(b, sizeof(b), c3) && c3 == R::Caps3ForSecondGuest(full) && !(c3 & R::kCap3CargoCarry) && (c3 & R::kCap3LostTake));
    CHECK(MaskCaps3ForLaterGuest(b, sizeof(b)) && R::DecodeCaps3(b, sizeof(b), c3) && c3 == R::Caps3ForSecondGuest(full));  // twice: the same
    std::uint8_t caps[R::kScnCapsSize] = {};
    CHECK(R::EncodeCaps(1, 0xFFFFFFFFu, caps, sizeof(caps)) == R::kScnCapsSize);
    CHECK(!MaskCaps3ForLaterGuest(caps, sizeof(caps)));  // a CAPS (caps2) is never touched
    std::uint32_t c2 = 0;
    CHECK(R::DecodeCaps(caps, sizeof(caps), c2) && c2 == 0xFFFFFFFFu);
    CHECK(!MaskCaps3ForLaterGuest(b, sizeof(b) - 1) && !MaskCaps3ForLaterGuest(nullptr, 16));
}
// Round 18 (review fix): the SETS a later guest's slot gets has no language (flag and byte 3), the rest kept as it was
void TestMaskSets() {
    static_assert(kSetsLanguageFlag == R::kSetsLanguage, "players_rules.hpp keeps scene_rules.hpp's SETS language flag");
    R::SetsMsg m;
    m.flags = R::kSetsDifficulty | R::kSetsFollow | R::kSetsLanguage;
    m.difficulty = m.effective = 3;
    m.language = 9;
    m.changes = 0x01020304u;
    std::uint8_t b[R::kScnSetsSize] = {};
    CHECK(R::EncodeSets(7, m, b, sizeof(b)) == R::kScnSetsSize);
    CHECK(MaskSetsForLaterGuest(b, sizeof(b)));
    R::SetsMsg d;
    CHECK(R::DecodeSets(b, sizeof(b), d));
    CHECK(d.flags == (R::kSetsDifficulty | R::kSetsFollow) && d.language == 0 && d.difficulty == 3 && d.effective == 3 && d.changes == 0x01020304u);
    CHECK(MaskSetsForLaterGuest(b, sizeof(b)) && R::DecodeSets(b, sizeof(b), d) && d.language == 0);  // twice: the same
    R::SetsMsg plain;  // no language: untouched
    plain.flags = R::kSetsDifficulty;
    plain.difficulty = plain.effective = 1;
    CHECK(R::EncodeSets(8, plain, b, sizeof(b)) == R::kScnSetsSize && MaskSetsForLaterGuest(b, sizeof(b)) && R::DecodeSets(b, sizeof(b), d) && d == plain);
    std::uint8_t c3[R::kScnCaps3Size] = {};
    CHECK(R::EncodeCaps3(1, R::kCap3Known, c3, sizeof(c3)) == R::kScnCaps3Size && !MaskSetsForLaterGuest(c3, sizeof(c3)));  // not a SETS
    CHECK(!MaskSetsForLaterGuest(b, sizeof(b) - 1) && !MaskSetsForLaterGuest(nullptr, 16));
}
}  // namespace

int main() {
    TestSceneType();
    TestMaskCaps3();
    TestMaskSets();
    TestToEveryGuest();
    TestKept();
    TestShow();
    TestPlayTime();
    TestTakeSeq();
    std::printf("players_rules_tests: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
