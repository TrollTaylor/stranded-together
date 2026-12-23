// More than two players, stage 1, the pure part (native/mod/players_rules.hpp): which of the host's scene messages go to every
// guest, which a late second guest gets again, and when the second partner's body shows; and for the further guests of a larger
// game: whose body is in which slot (real_body, the destroy guard) and which one loads next, what passes between them and the host,
// what is masked, the thinned relay, and their queues (star_queue.hpp). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>

#include "bt_rules.hpp"
#include "enemy_wire.hpp"
#include "entity_remove_hook.hpp"
#include "hey_rules.hpp"
#include "ledger_rules.hpp"
#include "players_rules.hpp"
#include "scene_rules.hpp"
#include "shot_wire.hpp"
#include "star_queue.hpp"
#include "vehicle_wire.hpp"
#include "world_wire.hpp"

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

// whose body is in which slot of real_body and under which watch slot of the destroy guard: every further player her own, none of
// them the partner's (0) or the self view's (1), whose arrays have two entries
void TestBodySlots() {
    static_assert(kBodySlots == 9 && kMaxPlayers == 8);
    bool slot_used[kBodySlots] = {true, true};
    bool watch_used[st::rmhook::kWatchSlots] = {true, true, true};  // the partner, the stimulus, the puppet
    static_assert(st::rmhook::kWatchBody == 0 && st::rmhook::kWatchStim == 1 && st::rmhook::kWatchPuppet == 2 && st::rmhook::kWatchSlots == 10);
    for (unsigned p = 1; p < kMaxPlayers; ++p) {
        const unsigned s = BodySlotOf(p);
        CHECK(s >= 2 && s < kBodySlots && !slot_used[s] && PlayerOfBodySlot(s) == p);
        slot_used[s] = true;
        const int w = st::rmhook::WatchOfPlayer(p);
        CHECK(w >= 0 && w < st::rmhook::kWatchSlots && !watch_used[w]);
        watch_used[w] = true;
    }
    for (const bool u : slot_used) CHECK(u);
    for (const bool u : watch_used) CHECK(u);
    // the partner's and the self view's slots are nobody's, and there is no slot for the host (every guest's first partner) or a ninth player
    CHECK(PlayerOfBodySlot(kPartnerSlot) == 0 && PlayerOfBodySlot(kSelfSlot) == 0 && PlayerOfBodySlot(kBodySlots) == 0);
    CHECK(BodySlotOf(0) == 0 && BodySlotOf(kMaxPlayers) == 0 && BodySlotOf(~0u) == 0);
    CHECK(st::rmhook::WatchOfPlayer(0) == -1 && st::rmhook::WatchOfPlayer(kMaxPlayers) == -1);
}

// one further body loads at a time, a second between them, the nearest player's first
void TestSpawnGate() {
    SpawnWant w[kMaxPlayers];
    SpawnGate g;
    CHECK(g.Next(w, false, 5000) == 0);  // nobody wants
    w[2] = {true, 40};
    CHECK(g.Next(w, false, 5000) == 2);  // the first one at once
    w[2].want = false;
    w[3] = {true, 30}, w[5] = {true, 3}, w[7] = {true, 12};
    CHECK(g.Next(w, true, 5016) == 0 && g.Next(w, true, 9000) == 0);  // 2 loads
    CHECK(g.Next(w, false, 9016) == 0 && g.Next(w, false, 10015) == 0);  // done at 9016: a second of quiet
    CHECK(g.Next(w, false, 10016) == 5);
    // it could not be started: the next tick asks again without a wait, and the caller's own wait takes 5 out
    w[5].want = false;
    CHECK(g.Next(w, false, 10032) == 7);
    CHECK(g.Next(w, true, 10048) == 0);
    w[7].want = false;
    CHECK(g.Next(w, false, 11000) == 0 && g.Next(w, false, 11999) == 0 && g.Next(w, false, 12000) == 3);
    // the same distance: the lower number; entry 0 (the host, never a further player) is not looked at
    SpawnWant e[kMaxPlayers];
    e[0] = {true, 0}, e[4] = {true, 8}, e[6] = {true, 8};
    CHECK(SpawnGate().Next(e, false, 1) == 4);
    // seven at once (after a world load), each half a second to load: one after the other, nearest first, never two
    SpawnWant all[kMaxPlayers];
    for (unsigned p = 1; p < kMaxPlayers; ++p) all[p] = {true, 100.0 - p};
    SpawnGate s;
    double now = 0, done = -1, last = -1e9;
    unsigned expect = 7, started = 0;
    for (; now < 20000; now += 16) {
        const bool loading = done >= 0 && now < done;
        if (const unsigned p = s.Next(all, loading, now)) {
            CHECK(!loading && p == expect && now - last >= (started ? 1500 : 0));
            all[p].want = false;
            last = now, done = now + 500;
            --expect, ++started;
        }
    }
    CHECK(started == 7);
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

// ---------------------------------------------------------------- the further guests' tables
constexpr Open kAll{true, true, true, true};
struct M {
    std::uint8_t d[32] = {};
    M(const char* magic, unsigned type) {
        std::memcpy(d, magic, 4);
        if (std::strcmp(magic, "SCN1") == 0) d[4] = 1, d[5] = static_cast<std::uint8_t>(type);
        else d[4] = static_cast<std::uint8_t>(type), d[5] = 1;
    }
};
bool In(int t, std::initializer_list<int> set) {
    for (int s : set)
        if (s == t) return true;
    return false;
}
const char* const kEveryMagic[] = {"SCN1", "ORD1", "SUB1", "BOT1", "HEY1", "PNG1", "BTS1", "LDG1", "SWS1", "SEH1", "SEN1", "SEP1", "SFX1", "SCB1", "SVM1", "STD1",
                                   "SOD1", "THR1", "BAG1", "VIS1", "BBS1", "BST1", "BHT1", "SBS1", "STT1", "STS1", "SPV1", "CAR1", "STX1", "XYZ1"};

void TestTables() {
    // The wire numbers are the modules'.
    using WM = st::wwire::Msg;
    using VM = st::vwire::MsgType;
    static_assert(static_cast<int>(WM::hello) == 1 && static_cast<int>(WM::snap_req) == 2 && static_cast<int>(WM::bucket_req) == 4 && static_cast<int>(WM::need) == 6 &&
                  static_cast<int>(WM::gbuild) == 8 && static_cast<int>(WM::remreq) == 11 && static_cast<int>(WM::mats) == 12 && static_cast<int>(WM::lost) == 16);
    static_assert(static_cast<int>(VM::snap_req) == 1 && static_cast<int>(VM::rem) == 4 && static_cast<int>(VM::req) == 5 && static_cast<int>(VM::need) == 7 &&
                  static_cast<int>(st::vwire::OwnType::claim) == 16 && st::ewire::kScbHit == 4 && st::ewire::kScbResync == 8 && st::ewire::kScbOutcome == 6 && st::ewire::kScbIdMap == 13 &&
                  st::ewire::kScbCorpse == 14 && st::btrules::kBtsHello == 1 && st::btrules::kBtsWxRow == 9 && st::btrules::kBtsWxBeat == 10 && st::btrules::kBtsClock == 18);
    for (const char* magic : kEveryMagic)
        for (int t = 0; t < 40; ++t) {
            const M m(magic, static_cast<unsigned>(t));
            const auto is = [&](const char* x) { return std::strcmp(magic, x) == 0; };
            for (unsigned ch = 0; ch < 8; ++ch) {
                // guest -> host
                const bool accept = (ch == 0 && is("SEH1")) || (ch == 1 && is("SWS1") && In(t, {1, 2, 4, 6, 8, 11, 12, 16})) ||
                                    (ch == 3 && is("SVM1") && In(t, {1, 4, 5, 7, 16})) || (ch == 6 && is("SCN1") && In(t, {0, 11, 17, 20})) ||
                                    (ch == 6 && is("LDG1") && t == 1) || (ch == 6 && is("SCB1") && In(t, {4, 8}));
                CHECK(AcceptFromLater(ch, m.d, sizeof(m.d), kAll) == accept);
                // as shipped: all of it
                CHECK(AcceptFromLater(ch, m.d, sizeof(m.d)) == accept);
                CHECK(!AcceptFromLater(ch, m.d, sizeof(m.d), Open{}));
                // host -> every guest
                const bool scene = ch == 6 && is("SCN1") && ToEveryGuest(t);
                const bool all = scene || (ch == 0 && (is("SEH1") || is("SEN1") || is("SEP1") || is("SFX1"))) ||
                                 (ch == 6 && (is("ORD1") || is("SUB1") || is("BOT1") || is("HEY1") || is("PNG1"))) || (ch == 6 && is("BTS1") && In(t, {1, 9, 10, 18})) ||
                                 (ch == 6 && is("SCB1") && In(t, {6, 13, 14}));
                CHECK(Broadcast(ch, m.d, sizeof(m.d), kAll) == all);
                CHECK(Broadcast(ch, m.d, sizeof(m.d)) == all && Broadcast(ch, m.d, sizeof(m.d), Open{}) == scene);
            }
        }
    // Each part opens its own messages only.
    const M hello("SCN1", 0), build("SWS1", 8), hit("SCB1", 4), claim("SVM1", 16), spend("LDG1", 1);
    const Open story{true, false, false, false}, world{false, true, false, false}, enemies{false, false, true, false}, vehicles{false, false, false, true};
    CHECK(AcceptFromLater(6, hello.d, 32, story) && !AcceptFromLater(6, hello.d, 32, world) && !AcceptFromLater(1, build.d, 32, story));
    CHECK(AcceptFromLater(1, build.d, 32, world) && AcceptFromLater(6, spend.d, 32, world) && !AcceptFromLater(6, spend.d, 32, enemies));
    CHECK(AcceptFromLater(6, hit.d, 32, enemies) && !AcceptFromLater(6, hit.d, 32, vehicles) && AcceptFromLater(3, claim.d, 32, vehicles) && !AcceptFromLater(3, claim.d, 32, world));
    // Short and missing ones.
    for (std::size_t n = 0; n < 8; ++n)
        for (unsigned ch = 0; ch < 8; ++ch) CHECK(!AcceptFromLater(ch, build.d, n, kAll) && !Broadcast(ch, hello.d, n, kAll));
    CHECK(!AcceptFromLater(1, nullptr, 32, kAll) && !Broadcast(6, nullptr, 32, kAll));
}

void TestMasks() {
    // The open bits, by the modules' names.
    constexpr std::uint32_t c1 = R::kCapCut | R::kCapPause | R::kCapSkip | R::kCapArea | R::kCapStoryTag | R::kCapCutPlan | R::kCapNode | R::kCapFast;
    constexpr Open closed{};
    static_assert(kOpen.story && kOpen.world && kOpen.enemies && kOpen.vehicles);  // what is ready now
    static_assert(LaterCaps(closed) == c1 && LaterCaps(kOpen) == (c1 | R::kCapOrders | R::kCapSub | R::kCapPing | R::kCapLedger) && LaterCaps(kAll) == (c1 | R::kCapOrders | R::kCapSub | R::kCapPing | R::kCapLedger));
    static_assert(!(LaterCaps(kAll) & (R::kCapDown | R::kCapFaint | R::kCapCargo | R::kCapBb)));
    static_assert(LaterCaps2(closed) == R::kCap2Settings && LaterCaps2(kOpen) == (R::kCap2Settings | R::kCap2Hey | R::kCap2Bots | R::kCap2Time | R::kCap2WorldPods | R::kCap2Roads | R::kCap2EnemyIdtab |
                                         R::kCap2EnemyCorpse | R::kCap2OnlineVehicles));
    static_assert(LaterCaps2(kAll) == (R::kCap2Settings | R::kCap2Hey | R::kCap2Bots | R::kCap2Time | R::kCap2WorldPods | R::kCap2Roads | R::kCap2EnemyIdtab |
                                       R::kCap2EnemyCorpse | R::kCap2OnlineVehicles));
    static_assert(!(LaterCaps2(kAll) & R::kCap2CutRelay));  // he drops her CUTASK: she must not wait for the answer
    static_assert(!(LaterCaps2(kAll) & R::kCap2Garage));    // his parking census (PARK) goes to the first guest only
    static_assert(kLaterCaps3 == (R::kCap3FactMirror | R::kCap3Resync | R::kCap3Force | R::kCap3MovieFollow | R::kCap3GuestState) &&
                  (kLaterCaps3 & ~R::Caps3ForSecondGuest(0xFFFFFFFFu)) == 0);
    static_assert(kHeyVoiceSync == st::heyrules::kVoiceSync);
    static_assert(kLaterBeaconClear == (st::shotw::kPartOwn | st::shotw::kPartCamp | st::shotw::kPartRestrain));
    static_assert(kLaterBtCaps == (st::btrules::kCapWx | st::btrules::kCapWxApply));
    static_assert(kMaskedMax >= R::kScnHelloSize && kMaskedMax >= R::kScnCapsSize && kMaskedMax >= R::kScnCaps3Size && kMaskedMax >= R::kScnSetsSize &&
                  kMaskedMax >= st::shotw::kBeaconSize && kMaskedMax >= st::btrules::kBtsHelloSize);
    for (int twice = 0; twice < 2; ++twice) {
        static std::uint8_t caps[16], caps3[16], bt[20];
        std::uint32_t c = 0;
        if (!twice) CHECK(R::EncodeCaps(1, 0xFFFFFFFFu, caps, 16) == 16 && R::EncodeCaps3(2, 0xFFFFFFFFu, caps3, 16) == 16);
        CHECK(MaskForLater(caps, 16) && R::DecodeCaps(caps, 16, c) && c == LaterCaps2(kOpen));
        CHECK(MaskForLater(caps3, 16) && R::DecodeCaps3(caps3, 16, c) && c == kLaterCaps3);
        st::btrules::BtsHello h;
        h.level = 2, h.role = 1, h.caps = 0xFFFF;
        if (!twice) CHECK(st::btrules::EncodeHello(9, h, bt, sizeof(bt)) == sizeof(bt));
        st::btrules::BtsHello d;
        CHECK(MaskForLater(bt, sizeof(bt)) && st::btrules::DecodeHello(bt, sizeof(bt), d) && d.level == 2 && d.role == 1 && d.caps == 0x300);
    }
    M hello("SCN1", kScnHello);
    hello.d[8] = hello.d[9] = 0xFF, hello.d[10] = 1;
    CHECK(MaskForLater(hello.d, 12) && (hello.d[8] | hello.d[9] << 8) == static_cast<int>(LaterCaps(kOpen)) && hello.d[10] == 1);
    M beacon("SEH1", 1);
    beacon.d[5] = 0xFF;
    CHECK(MaskForLater(beacon.d, 24) && beacon.d[5] == (0xFF & ~(8 | 32 | 128)) && beacon.d[4] == 1);
    M hey("HEY1", 1);
    hey.d[4] = 0xF;
    CHECK(MaskForLater(hey.d, 20) && hey.d[4] == 0xB);  // his voice lines (STS1) do not come to her: her game plays the shout itself
    // Everything else goes as it is.
    for (const char* magic : kEveryMagic)
        for (unsigned t = 0; t < 40; ++t) {
            M m(magic, t);
            std::memset(m.d + 8, 0xFF, 24);
            const M was = m;
            const bool masked = MaskForLater(m.d, 32);
            const bool kind = (std::strcmp(magic, "SCN1") == 0 && (t == kScnHello || t == kScnCaps)) || std::strcmp(magic, "SEH1") == 0 || std::strcmp(magic, "HEY1") == 0 ||
                              (std::strcmp(magic, "BTS1") == 0 && t == 1);
            CHECK(masked == kind && (masked || std::memcmp(m.d, was.d, 32) == 0));
        }
    // Kept for who joins later: the scene kinds first, the BT hello once the story part is open.
    CHECK(KeptMessage(hello.d, 12) == 0 && KeptMessage(M("SCN1", kScnCut).d, 32) == -1 && KeptMessage(M("ORD1", 1).d, 32, kAll) == -1);
    CHECK(KeptMessage(M("BTS1", 1).d, 20, closed) == -1 && KeptMessage(M("BTS1", 1).d, 20) == static_cast<int>(kKeptTypes) && KeptMessage(M("BTS1", 1).d, 20, kAll) == static_cast<int>(kKeptTypes) && KeptMessage(M("BTS1", 9).d, 20, kAll) == -1);
    static_assert(kKeptMessages == kKeptTypes + 1);
}

unsigned Relayed(unsigned players, double dist, unsigned frames, RelayThin& t) {
    unsigned n = 0;
    for (unsigned i = 0; i < frames; ++i) n += t.Joints(players, dist) ? 1u : 0u;
    return n;
}
void TestThin() {
    for (unsigned players = 2; players <= 8; ++players)
        for (double m : {-1.0, 0.0, 30.0, 60.0}) {
            RelayThin t;
            CHECK(Relayed(players, m, 160, t) == 160);  // together, or not known: everything
        }
    for (unsigned players = 2; players < kThinPlayers; ++players)
        for (double m : {100.0, 1000.0, 90000.0}) {
            RelayThin t;
            CHECK(Relayed(players, m, 160, t) == 160 && RelayThin::Gear(players, m));  // up to four players: everything
        }
    RelayThin t;
    CHECK(Relayed(5, 100, 160, t) == 40 && Relayed(8, 250, 160, t) == 40 && Relayed(8, 251, 160, t) == 10 && Relayed(8, 5000, 160, t) == 10);
    // the edge: on above 66 m, off at 60 m
    RelayThin e;
    CHECK(Relayed(8, 63, 16, e) == 16 && Relayed(8, 67, 16, e) == 4 && Relayed(8, 63, 16, e) == 4 && Relayed(8, 60, 16, e) == 16 && Relayed(8, 63, 16, e) == 16);
    CHECK(Relayed(8, 67, 16, e) == 4 && Relayed(4, 67, 16, e) == 16);  // somebody left: four players
    CHECK(RelayThin::Gear(8, -1) && RelayThin::Gear(8, 100) && !RelayThin::Gear(8, 101));

    // the playback delay follows the period of the joint frames
    CHECK(ExtraDelayMs(100, 0) == 100 && ExtraDelayMs(100, 33) == 100 && ExtraDelayMs(100, 133) == 199.5 && ExtraDelayMs(100, 533) == 799.5);
    double p = 0;
    for (int i = 0; i < 20; ++i) p = JointPeriod(p, 33);
    CHECK(p == 33);
    p = JointPeriod(p, 66);  // one lost frame does not move the delay
    CHECK(ExtraDelayMs(100, p) == 100);
    CHECK(JointPeriod(p, 5000) == p && JointPeriod(p, -5) == p && JointPeriod(p, 0) == p);  // a pause, a restart
    for (int i = 0; i < 20; ++i) p = JointPeriod(p, 133);
    CHECK(ExtraDelayMs(100, p) > 195 && ExtraDelayMs(100, p) < 200);
    CHECK(SlewDelay(0, 100, 16) == 100 && SlewDelay(100, 100, 16) == 100 && SlewDelay(100, 200, 16) == 104 && SlewDelay(200, 100, 16) == 196);
    CHECK(SlewDelay(100, 101, 16) == 101 && SlewDelay(100, 200, 0) == 100 && SlewDelay(100, 200, -5) == 100);
    double d = 100, play = 0, last = -1;  // play time (now - delay) never goes back while the delay grows
    for (int now = 0; now < 2000; now += 16) {
        d = SlewDelay(d, 800, 16);
        play = now - d;
        CHECK(now == 0 || play > last);
        last = play;
    }
}

// ---------------------------------------------------------------- the further guests' queues (star_queue.hpp)
void TestQueues() {
    namespace Q = st::star;
    const auto in = std::make_unique<Q::InFifo>();
    std::uint8_t out[1200];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    const auto put = [&](unsigned ch, const char* magic, std::uint8_t serial, std::uint64_t now = 0, std::size_t size = 32) {
        std::uint8_t d[1024] = {};
        std::memcpy(d, magic, 4);
        d[8] = serial;
        return in->HasRoom(ch, now) && in->Push(ch, 7, now, d, size);
    };
    const auto get = [&](unsigned ch, std::uint32_t magic) { return in->Pop(ch, magic, out, sizeof(out), n, gen) ? static_cast<int>(out[8]) : -1; };
    constexpr std::uint32_t scn = Q::Magic('S', 'C', 'N', '1'), scb = Q::Magic('S', 'C', 'B', '1'), ldg = Q::Magic('L', 'D', 'G', '1');
    // each kind in its own order, whatever stands before it
    CHECK(put(6, "SCB1", 1) && put(6, "SCN1", 2) && put(6, "SCB1", 3) && put(1, "SWS1", 4) && put(6, "SCN1", 5) && put(3, "SVM1", 6));
    CHECK(get(6, ldg) == -1 && get(6, scn) == 2 && get(6, scn) == 5 && get(6, scn) == -1 && gen == 7 && n == 32);
    CHECK(get(3, 0) == 6 && get(1, 0) == 4 && get(1, 0) == -1 && get(6, scb) == 1 && get(6, scb) == 3 && get(6, scb) == -1);
    // full: per channel; nothing is pushed out
    for (unsigned i = 0; i < 48; ++i) CHECK(put(1, "SWS1", static_cast<std::uint8_t>(i)));
    CHECK(!put(1, "SWS1", 99) && !in->HasRoom(1, 1u << 30) && put(3, "SVM1", 1));  // channel 1 waits for its module as long as it takes
    CHECK(get(1, 0) == 0 && put(1, "SWS1", 48) && !put(1, "SWS1", 49));
    for (int i = 1; i <= 48; ++i) CHECK(get(1, 0) == i);
    // channel 6: a kind nobody reads gives way after 10 s, a hit never does
    for (unsigned i = 0; i < 64; ++i) CHECK(put(6, i % 2 ? "LDG1" : "SCB1", static_cast<std::uint8_t>(i), 1000));
    CHECK(!in->HasRoom(6, 10999) && in->expired() == 0);
    CHECK(put(6, "SCN1", 77, 11000) && in->expired() == 1 && get(6, ldg) == 3 && get(6, scb) == 0 && get(6, scn) == 77);
    in->Clear();
    for (unsigned i = 0; i < 64; ++i) CHECK(put(6, "SCB1", static_cast<std::uint8_t>(i), 1000));
    CHECK(!in->HasRoom(6, 1000000));
    in->Clear();
    CHECK(get(6, scb) == -1 && in->HasRoom(6, 0));
    // one larger than the caller's buffer goes, the next one comes
    CHECK(put(6, "SCN1", 1, 0, 200) && put(6, "SCN1", 2) && in->Pop(6, scn, out, 64, n, gen) && out[8] == 2 && !in->Pop(6, scn, out, 64, n, gen));
    CHECK(!in->HasRoom(2, 0) && !in->HasRoom(4, 0) && !in->HasRoom(0, 0) && !in->Push(5, 1, 0, out, 8));
    // frames: the oldest goes
    for (unsigned i = 0; i < 20; ++i) {
        std::uint8_t d[24] = {'S', 'E', 'H', '1'};
        d[8] = static_cast<std::uint8_t>(i);
        in->PushFrame(3, 0, d, sizeof(d));
    }
    unsigned frames = 0;
    while (in->PopFrame(Q::Magic('S', 'E', 'H', '1'), out, sizeof(out), n, gen)) CHECK(out[8] == 4 + frames++ && gen == 3);
    CHECK(frames == 16);

    const auto of = std::make_unique<Q::OutFifo>();
    const std::uint8_t* d = nullptr;
    CHECK(!of->Front(6, d, n) && !of->Push(2, out, 8) && !of->Push(6, out, 0) && !of->Push(6, out, 1025) && !of->Push(6, nullptr, 8));
    for (unsigned round = 0; round < 3; ++round) {  // round the ring
        for (unsigned i = 0; i < 256; ++i) {
            const std::uint8_t b[2] = {static_cast<std::uint8_t>(i), 6};
            CHECK(of->Push(6, b, 2));
        }
        CHECK(!of->Push(6, out, 8) && of->Push(1, out, 8) && of->size(6) == 256 && of->size(1) == round + 1);
        for (unsigned i = 0; i < 256; ++i) {
            CHECK(of->Front(6, d, n) && n == 2 && d[0] == static_cast<std::uint8_t>(i) && d[1] == 6);
            of->PopFront(6);
        }
        of->PopFront(6);
        CHECK(of->size(6) == 0);
    }
    of->Clear();
    CHECK(of->size(1) == 0 && of->size(9) == 0);
}
}  // namespace

int main() {
    TestSceneType();
    TestMaskCaps3();
    TestMaskSets();
    TestToEveryGuest();
    TestKept();
    TestShow();
    TestBodySlots();
    TestSpawnGate();
    TestPlayTime();
    TestTakeSeq();
    TestTables();
    TestMasks();
    TestThin();
    TestQueues();
    std::printf("players_rules_tests: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
