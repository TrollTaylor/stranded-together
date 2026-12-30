// The scene presence, the pure part (native/mod/scene_rules.hpp, round 32 B): the kind from the game state, the SCN1 codecs
// (strict: exact sizes, version, pads), Linked, the guest hold (and its releases), the banner and GUID text; round 32 C: MaySkip,
// the cutscene_guest_skip value, the PAUSE / RESUME / SKIP decisions (the pause mirror), SkipLanded; round 33 S3: CUTPLAN, the
// follow's linked window, its gate, start window, teleport and catch-up seek.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "scene_rules.hpp"

using namespace st::scenerules;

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

namespace ro = st::roomoutfit;

void TestKind() {
    CHECK(KindOf(0) == kNone);
    CHECK(KindOf(ro::kGsCutscene) == kCutscene);
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom) == kCutscene);                    // the bed close-ups
    CHECK(KindOf(ro::kGsCutscene | ro::kGsPrivateRoom | ro::kGsStayRoom) == kNone);      // the playable room
    CHECK(KindOf(ro::kGsInGameCut) == kInGameCut);
    CHECK(KindOf(ro::kGsInGameCut | ro::kGsCutscene) == kInGameCut);
    CHECK(KindOf(ro::kGsMovie | ro::kGsInGameCut) == kMovie);
    CHECK(KindOf(ro::kGsPrivateRoom | ro::kGsStayRoom | ro::kGsMovie) == kMovie);
    CHECK(KindOf(0x1) == kNone);
    CHECK(FlagsOf(ro::kGsPrivateRoom, true) == (kFlagBound | kFlagInRoom));
    CHECK(FlagsOf(0, false) == 0);
    CHECK(std::strcmp(KindName(kMovie), "movie") == 0 && std::strcmp(KindName(9), "?") == 0);
}

void TestHello() {
    std::uint8_t b[kScnMax];
    HelloMsg m;
    m.caps = kCapCut;
    m.role = 2;
    const std::size_t n = EncodeHello(7, m, b, sizeof(b));
    CHECK(n == kScnHelloSize);
    CHECK(std::memcmp(b, "SCN1", 4) == 0 && b[4] == 1 && b[5] == kScnHello && b[6] == 7 && b[7] == 0);
    HelloMsg r;
    CHECK(DecodeHello(b, n, r) && r.caps == kCapCut && r.role == 2);
    CHECK(!DecodeHello(b, n - 1, r));
    b[11] = 1;  // the pad
    CHECK(!DecodeHello(b, n, r));
    b[11] = 0;
    b[4] = 2;  // a version this build does not know
    CHECK(!DecodeHello(b, n, r));
    b[4] = 1;
    b[10] = 3;  // role
    CHECK(!DecodeHello(b, n, r));
    m.role = 0;
    CHECK(EncodeHello(1, m, b, sizeof(b)) == 0);
    m.role = 1;
    CHECK(EncodeHello(1, m, b, kScnHelloSize - 1) == 0);
    CHECK(!LooksLikeScn(reinterpret_cast<const std::uint8_t*>("BTS1xxxx"), 8));
}

// Round 42 (the Hey relay): CAPS, the caps after the full u16 of the HELLO.
void TestCaps() {
    std::uint8_t b[kScnMax];
    const std::size_t n = EncodeCaps(9, kCap2Hey | 0x80000000u, b, sizeof(b));
    CHECK(n == kScnCapsSize && n == 16);
    CHECK(std::memcmp(b, "SCN1", 4) == 0 && b[4] == 1 && b[5] == kScnCaps && b[6] == 9);
    ScnHeader h;
    CHECK(DecodeScnHeader(b, n, h) && h.type == kScnCaps && h.seq == 9);
    std::uint32_t c = 0;
    CHECK(DecodeCaps(b, n, c) && c == (kCap2Hey | 0x80000000u));  // a newer partner's bits are kept
    CHECK(!DecodeCaps(b, n - 1, c));
    b[12] = 1;  // the reserved u32
    CHECK(!DecodeCaps(b, n, c));
    b[12] = 0;
    CHECK(EncodeCaps(1, kCap2Hey, b, kScnCapsSize - 1) == 0);
    CHECK(EncodeCaps(1, 0, b, sizeof(b)) == kScnCapsSize && DecodeCaps(b, kScnCapsSize, c) && c == 0);
    // a HELLO is not CAPS and CAPS is not a HELLO
    HelloMsg hm;
    hm.caps = kCapBb;
    hm.role = 1;
    const std::size_t hn = EncodeHello(2, hm, b, sizeof(b));
    CHECK(!DecodeCaps(b, hn, c));
    EncodeCaps(3, kCap2Hey, b, sizeof(b));
    HelloMsg hr;
    CHECK(!DecodeHello(b, kScnCapsSize, hr));
    CHECK(ScnSizeOf(kScnCaps) == kScnCapsSize && ScnSizeOf(kScnLike) == kScnLikeSize && ScnSizeOf(kScnLook) == kScnLookSize && ScnSizeOf(kScnSets) == kScnSetsSize && ScnSizeOf(kScnFun) == 32 && ScnSizeOf(63) == 0);
    static_assert(kCap2Known == (kCap2Hey | kCap2WorldCargo | kCap2Handover | kCap2Delivery | kCap2VehicleCargo | kCap2MuleTheft | kCap2Bots |
                                 kCap2Carriers | kCap2VehicleBattery | kCap2Garage | kCap2OnlineVehicles | kCap2WorldPods | kCap2Roads | kCap2EnemyIdtab |
                                 kCap2EnemyCorpse | kCap2EnemyCarry | kCap2EnemyMelee | kCap2EnemyAlert | kCap2TruckRam | kCap2Throw | kCap2BtSense |
                                 kCap2CatcherLink | kCap2LinkCensus | kCap2TitanLink | kCap2WarShells | kCap2BtHunt | kCap2Time | kCap2Like | kCap2Look |
                                 kCap2Settings | kCap2NewGameTogether | kCap2CutRelay),
                  "the caps2 this build knows");
    static_assert(kCap2Bots == 64 && (kCap2Bots & (kCap2Hey | kCap2WorldCargo | kCap2Handover | kCap2Delivery | kCap2VehicleCargo | kCap2MuleTheft)) == 0,
                  "round 44 (G75): the bots' bit");
    static_assert(kCap2MuleTheft == 32 && (kCap2MuleTheft & (kCap2Hey | kCap2WorldCargo | kCap2Handover | kCap2Delivery | kCap2VehicleCargo)) == 0,
                  "round 43 (G73): the MULE theft's bit");
    static_assert((kCap2Hey & kCap2WorldCargo) == 0 && (kCap2Handover & (kCap2Hey | kCap2WorldCargo)) == 0, "distinct caps2 bits");
    static_assert(kCap2Handover == 4, "round 43 (G69): the hand-over's bit");
    static_assert(kCap2Delivery == 8 && (kCap2Delivery & (kCap2Hey | kCap2WorldCargo | kCap2Handover)) == 0, "round 43 (G67): the delivery's bit");
    static_assert(kCap2VehicleCargo == 16 && (kCap2VehicleCargo & (kCap2Hey | kCap2WorldCargo | kCap2Handover | kCap2Delivery)) == 0,
                  "round 43 (G71): the vehicle cargo's bit");
    static_assert(kCap2Carriers == 128 && kCap2VehicleBattery == 256, "round 44 (G76 / G83): the carriers' and the battery's bits");
    static_assert(kCap2Garage == 512 && kCap2OnlineVehicles == 1024, "round 44 (G82 / G85): the garage's and the online vehicles' bits");
    static_assert(kCap2WorldPods == 2048, "round 44 (G77): the landed cargo pods' bit");
    static_assert(kCap2Roads == 4096, "round 45 (G80 phase B): the road devotes' bit");
    static_assert(kCap2EnemyIdtab == 8192, "round 45 (M11 G87): the enemy id table's bit");
    static_assert(kCap2EnemyCorpse == 16384, "round 45 (M11 G90): the corpses' bit");
    static_assert(kCap2EnemyCarry == 32768, "round 45 (M11 G100): the carried down MULEs' bit");
    static_assert(kCap2EnemyMelee == 0x10000, "round 45 (M11 G93): the PHIT relay's more strikes' bit (the first above the u16)");
    static_assert(kCap2EnemyAlert == 0x20000, "round 45 (M11 G95): the camp alert relay's bit");
    static_assert(kCap2TruckRam == 0x40000, "round 45 (M11 G99): the MULE truck rams' bit");
    static_assert(kCap2Throw == 0x80000, "round 46 (M12 G101): the throws' bit");
    static_assert(kCap2BtSense == 0x100000, "round 46 (M12 G103 / G104): the host's gazers near her (HGZ)");
    static_assert(kCap2CatcherLink == 0x200000, "round 46 (M12 G105): the catcher link (BHT1 catcher / quad, measured)");
    static_assert(kCap2LinkCensus == 0x400000, "round 47 (M13 G106): the catcher census in BST1");
    static_assert(kCap2TitanLink == 0x800000, "round 47 (M13 G108): the Titan link");
    static_assert(kCap2WarShells == 0x1000000, "round 47 (M13 G111): the war sections' shells (THR1 Kind::war_shell)");
    static_assert(kCap2BtHunt == 0x2000000, "round 47 (M13 D3): HGZ's kHfHunt (a hunt the host's world started from her body)");
    static_assert(kCap2Time == 0x4000000, "round 48 (M14 G115): the host's clock of day (WXCLK)");
    static_assert(kCap2Like == 0x8000000, "round 48 (M14 G123): the guest's likes (LIKE, SCN1 type 12)");
    static_assert(kCap2Look == 0x10000000, "round 48 (M14 G120 / G128): the partner's look (LOOK, SCN1 type 13)");
    static_assert(kCap2Settings == 0x20000000, "round 48 (M14 G126): the partner's settings (SETS, SCN1 type 14)");
    static_assert(kCap2CutRelay == 0x80000000u, "GitHub issue #2: the cut relay (CUTASK / CUTANS, SCN1 types 15 / 16)");
    static_assert(kCap2NewGameTogether == 0x40000000, "GitHub issue #3: New Game together (STX1 kind 10 NGT)");
    static_assert(kCap2Known == 0xFFFFFFFFu, "caps2 0xFFFFFFFF since GitHub issue #3: every bit is taken");
    {
        // an older peer's decoder takes the new bit (unknown bits are carried, never a refusal)
        std::uint32_t got = 0;
        const std::size_t cn = EncodeCaps(4, kCap2Known, b, sizeof(b));
        CHECK(cn == kScnCapsSize && DecodeCaps(b, cn, got) && got == 0xFFFFFFFFu && (got & kCap2NewGameTogether) && (got & kCap2CutRelay) && (got & kCap2Settings) && (got & kCap2Look) && (got & kCap2Like) && (got & kCap2Time) && (got & kCap2BtHunt) && (got & kCap2WarShells) && (got & kCap2TitanLink) && (got & kCap2LinkCensus) && (got & kCap2CatcherLink) && (got & kCap2BtSense) && (got & kCap2Throw) && (got & kCap2TruckRam) && (got & kCap2EnemyCorpse) && (got & kCap2EnemyCarry) && (got & kCap2EnemyMelee) &&
              (got & kCap2EnemyAlert));
    }
}

void TestCut() {
    std::uint8_t b[kScnMax];
    CutMsg m;
    m.kind = kInGameCut;
    m.flags = kFlagBound;
    for (int i = 0; i < 16; ++i) m.guid[i] = static_cast<std::uint8_t>(0x10 + i);
    m.frame = 1234;
    m.stop = 0xFFFFFFFFu;
    m.cut_no = 5;
    m.kind_ms = 4100;
    m.guid_ms = 3900;
    const std::size_t n = EncodeCut(0x1234, m, b, sizeof(b));
    CHECK(n == kScnCutSize && n == 46);
    ScnHeader h;
    CHECK(DecodeScnHeader(b, n, h) && h.type == kScnCut && h.seq == 0x1234);
    CutMsg r;
    CHECK(DecodeCut(b, n, r));
    CHECK(r.kind == kInGameCut && r.flags == kFlagBound && GuidEq(r.guid, m.guid) && r.frame == 1234 && r.stop == 0xFFFFFFFFu &&
          r.cut_no == 5 && r.kind_ms == 4100 && r.guid_ms == 3900);
    CHECK(!CutChanged(m, r));
    r.frame = 99;
    CHECK(!CutChanged(m, r));  // frame alone: the 2 Hz repeat
    r.guid[3] ^= 1;
    CHECK(CutChanged(m, r));
    CHECK(!DecodeCut(b, n + 1, r));
    HelloMsg hm;
    CHECK(!DecodeHello(b, n, hm));  // a CUT is not a HELLO
    b[8] = 4;  // kind out of range
    CHECK(!DecodeCut(b, n, r));
    b[8] = kCutscene;
    b[9] = kFlagPaused | kFlagHeld;  // Stage C's flags
    CHECK(DecodeCut(b, n, r) && r.flags == (kFlagPaused | kFlagHeld));
    b[9] = 16;  // unknown flag
    CHECK(!DecodeCut(b, n, r));
    m.kind = 4;
    CHECK(EncodeCut(1, m, b, sizeof(b)) == 0);
}

// GitHub issue #2 A: the prologue's rain (host.log of the report): the cut began at 234.53 s (an in-game cutscene), the decision
// "no CUTPLAN" at 236.531, the demo state (kind 2 -> 1, the same cut) at 243.25, the play fact watch at 243.438.
void TestPlanReopen() {
    PlanReopenIn in;
    in.decided = true;
    in.cut_on = true;
    in.seg_no = 5;
    in.decided_seg = 5;
    in.decided_ms = 236531;
    in.begin_ms = 234530;
    CHECK(PlanReopen(in).why == Reopen::none);  // nothing new since the decision
    // (a) the in-game cutscene runs on into its demo: a new segment
    in.seg_no = 6;
    in.seg_ms = 243250;
    PlanReopenOut o = PlanReopen(in);
    CHECK(o.why == Reopen::segment && o.begin_ms == 243250 && std::fabs(o.after_s - 8.72) < 0.01);
    // its play fact (0.19 s later) is inside the re-opened window; the 8.9 s late fact was outside the cut's own
    PlanCand pc[1] = {{243438, kPlanFact, 1, true}};
    CHECK(PickPlanStart(pc, 1, o.begin_ms).index == 0);
    CHECK(PickPlanStart(pc, 1, 234530).index == -1);
    // at most one re-open per segment
    in.reopened = true;
    in.reopen_seg = 6;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.fact_at = 243438;  // not even for a fact in the same segment
    CHECK(PlanReopen(in).why == Reopen::none);
    in.seg_no = 7;  // a later segment opens again
    in.seg_ms = 250000;
    CHECK(PlanReopen(in).why == Reopen::segment);
    // (b) a catalogued play fact start after the decision, no kind change seen (yet)
    in = PlanReopenIn{};
    in.decided = true;
    in.cut_on = true;
    in.seg_no = in.decided_seg = 5;
    in.decided_ms = 236531;
    in.fact_at = 243438;
    o = PlanReopen(in);
    CHECK(o.why == Reopen::fact && o.begin_ms == 243438 && std::fabs(o.after_s - 6.907) < 0.01);
    CHECK(PickPlanStart(pc, 1, o.begin_ms).index == 0);
    in.fact_at = 236000;  // a fact before the decision: the decision saw it
    CHECK(PlanReopen(in).why == Reopen::none);
    in.fact_at = 0;  // a GUID change inside the demo is no segment and no fact: nothing
    CHECK(PlanReopen(in).why == Reopen::none);
    // a cut that already has its plan, a cut that ended, an open decision: never
    in.fact_at = 243438;
    in.plan_sent = true;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.plan_sent = false;
    in.cut_on = false;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.cut_on = true;
    in.decided = false;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.decided = true;
    // (c) one retry of a plan the link refused, at the same begin
    in.fact_at = 0;
    in.begin_ms = 234530;
    in.send_failed = true;
    o = PlanReopen(in);
    CHECK(o.why == Reopen::retry && o.begin_ms == 234530);
    in.retried = true;
    CHECK(PlanReopen(in).why == Reopen::none);
    CHECK(std::strcmp(ReopenName(Reopen::segment), "a demo segment began") == 0);
}

// v1.5.3 (cut_plan_late), a split screen report's own timings (ms of the host's log): the cut 132047, its demo segment 136000
// (re-opened, decided 138016 with no plan), the play facts of cs01_s00300 at 138422, cs01_s00400 at 158610.
void TestPlanReopenLate() {
    PlanReopenIn in;
    in.decided = in.cut_on = in.reopened = true;
    in.seg_no = in.decided_seg = in.reopen_seg = 1;
    in.seg_ms = in.begin_ms = 136000;
    in.decided_ms = 138016;
    in.fact_at = 138422;
    CHECK(PlanReopen(in).why == Reopen::none);  // cut_plan_late=0: v1.5.2, never planned
    in.late_fact = true;
    const PlanReopenOut o = PlanReopen(in);
    CHECK(o.why == Reopen::fact && o.begin_ms == 138422);
    PlanCand pc[1] = {{138422, kPlanFact, 7, true}};
    CHECK(PickPlanStart(pc, 1, 136000).index == -1);  // outside the segment's window: the fact's own begin takes it
    CHECK(PickPlanStart(pc, 1, o.begin_ms).index == 0);
    in.decided_ms = 138430;  // decided after it: never again for the same fact (no loop)
    CHECK(PlanReopen(in).why == Reopen::none);
    in.fact_at = 0;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.plan_sent = true;  // the chain's next demo: 3e as before
    in.fact_at = 158610;
    CHECK(PlanReopen(in).why == Reopen::none);
    in.fact_new_net = true;
    CHECK(PlanReopen(in).why == Reopen::fact);
    in.cut_on = false;
    CHECK(PlanReopen(in).why == Reopen::none);
}

// v1.5.3 (cut_void_back): the same report: she stood at 1694 1056 135.7, her lead-in left her at 0 0 0, falling
void TestVoidBack() {
    const double origin[3] = {-0.14, -0.24, 0}, deep[3] = {0, 99.13, -15.23}, ground[3] = {10, 10, 150}, lift[3] = {1710.7, 1079.4, 105.8};
    CHECK(VoidPlace(origin) && VoidPlace(deep) && !VoidPlace(ground) && !VoidPlace(lift));
    const double bad[3] = {std::numeric_limits<double>::quiet_NaN(), 0, 0};
    CHECK(!VoidPlace(bad));
    CHECK(VoidFell(135.7, 120) && !VoidFell(135.7, 134) && !VoidFell(135.7, 140) && !VoidFell(135.7, bad[0]));
    VoidBackIn in;
    in.on = in.playing = in.pos_ok = in.have_last = true;
    in.pos[2] = -12.57;
    in.last[0] = 1694.2, in.last[1] = 1056.5, in.last[2] = 135.7;
    in.void_ms = 500;
    CHECK(VoidBack(in) == VoidStep::wait);  // the chain's next demo may still take her
    in.void_ms = kVoidStayMs;
    CHECK(VoidBack(in) == VoidStep::place);
    in.tries = kVoidTriesMax;
    CHECK(VoidBack(in) == VoidStep::give_up);
    in.tries = 0;
    in.playing = false;  // a cutscene, a load, a menu: the game has her
    CHECK(VoidBack(in) == VoidStep::none);
    in.playing = true;
    in.have_last = false;  // no known place in this world
    CHECK(VoidBack(in) == VoidStep::none);
    in.have_last = true;
    in.last[0] = in.last[1] = 50;  // she came from near there: not a jump
    CHECK(VoidBack(in) == VoidStep::none);
    in.last[0] = 1694.2;
    in.on = false;
    CHECK(VoidBack(in) == VoidStep::none);
}

void TestCutRelayWire() {
    std::uint8_t b[kScnMax];
    CutAskMsg m;
    m.ask_no = 3;
    m.row = 1;
    m.area = 0;
    for (int i = 0; i < 16; ++i) m.net[i] = static_cast<std::uint8_t>(0x37 + i), m.play[i] = static_cast<std::uint8_t>(0xE8 - i);
    m.pos[0] = 200.5f, m.pos[1] = 169.0f, m.pos[2] = 189.25f;
    const std::size_t n = EncodeCutAsk(4, m, b, sizeof(b));
    CHECK(n == kScnCutAskSize && n == 60 && b[5] == kScnCutAsk && b[5] == 15);
    CutAskMsg r;
    CHECK(DecodeCutAsk(b, n, r) && r.ask_no == 3 && r.row == 1 && r.area == 0 && std::memcmp(r.net, m.net, 16) == 0 && std::memcmp(r.play, m.play, 16) == 0 &&
          r.pos[0] == 200.5f && r.pos[2] == 189.25f);
    CHECK(!DecodeCutAsk(b, n - 1, r));
    CutAnsMsg not_ans;
    CHECK(!DecodeCutAns(b, n, not_ans));  // the types do not cross
    m.ask_no = 0;  // ask numbers start at 1
    CHECK(EncodeCutAsk(1, m, b, sizeof(b)) == 0);
    m.ask_no = 3;
    m.row = -1;
    CHECK(EncodeCutAsk(1, m, b, sizeof(b)) == 0);
    m.row = 1;
    std::memset(m.play, 0, 16);  // a relayed trigger is a play fact one
    CHECK(EncodeCutAsk(1, m, b, sizeof(b)) == 0);
    m.play[0] = 1;
    m.pos[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(EncodeCutAsk(1, m, b, sizeof(b)) == 0);
    m.pos[1] = 0;
    CHECK(EncodeCutAsk(1, m, b, kScnCutAskSize - 1) == 0);
    // CUTANS
    CutAnsMsg a;
    a.ask_no = 3;
    a.verdict = kAnsRefused;
    a.reason = kAnsWhyPlayed;
    a.here = 2;
    const std::size_t an = EncodeCutAns(5, a, b, sizeof(b));
    CHECK(an == kScnCutAnsSize && an == 16 && b[5] == kScnCutAns && b[5] == 16);
    CutAnsMsg ar;
    CHECK(DecodeCutAns(b, an, ar) && ar.ask_no == 3 && ar.verdict == kAnsRefused && ar.reason == kAnsWhyPlayed && ar.here == 2);
    CutAskMsg wrong;
    CHECK(!DecodeCutAsk(b, an, wrong));  // the types do not cross
    b[15] = 1;  // the pad
    CHECK(!DecodeCutAns(b, an, ar));
    b[15] = 0;
    b[12] = 3;  // an unknown verdict
    CHECK(!DecodeCutAns(b, an, ar));
    b[12] = kAnsWait;
    b[14] = 4;  // an unknown here-state
    CHECK(!DecodeCutAns(b, an, ar));
    a.verdict = 0;
    CHECK(EncodeCutAns(1, a, b, sizeof(b)) == 0);
    a.verdict = kAnsWait;
    a.ask_no = 0;
    CHECK(EncodeCutAns(1, a, b, sizeof(b)) == 0);
    CHECK(ScnSizeOf(kScnCutAsk) == 60 && ScnSizeOf(kScnCutAns) == 16 && ScnSizeOf(63) == 0);
    // the cap: the last free caps2 bit (bit 30 is another fix's), and the CAPS message still carries it
    static_assert(kCap2CutRelay == 0x80000000u && (kCap2Known & kCap2CutRelay) != 0, "the cut relay's caps2 bit");
    std::uint32_t c = 0;
    CHECK(EncodeCaps(1, kCap2Hey | kCap2CutRelay, b, sizeof(b)) == kScnCapsSize && DecodeCaps(b, kScnCapsSize, c) && c == (kCap2Hey | kCap2CutRelay));
    CHECK(std::strcmp(CutHereName(0), "present") == 0 && std::strcmp(CutHereName(2), "never") == 0 && std::strcmp(CutHereName(9), "unknown") == 0);
}

void TestCutRelayRules() {
    // the guest's hold gate
    CutRelayHoldIn h;
    h.enabled = h.local_guest = h.session = h.link_up = h.peer_cap = h.in_world = true;
    CHECK(CutRelayHoldGate(h).step == CutFollowStep::start);
    h.following = true;
    CHECK(CutRelayHoldGate(h).step == CutFollowStep::held && std::strcmp(CutRelayHoldGate(h).why, "a followed cutscene runs") == 0);
    h.following = false;
    h.area_change = true;
    CHECK(CutRelayHoldGate(h).step == CutFollowStep::held);
    h.area_change = false;
    h.in_world = false;
    CHECK(std::strcmp(CutRelayHoldGate(h).why, "not in the world") == 0);
    h.in_world = true;
    h.peer_cap = false;  // an older host: she plays her trigger alone
    CHECK(CutRelayHoldGate(h).step == CutFollowStep::held && std::strncmp(CutRelayHoldGate(h).why, "the host does not take CUTASK", 29) == 0);
    h.peer_cap = true;
    h.link_up = false;
    CHECK(std::strcmp(CutRelayHoldGate(h).why, "no link") == 0);
    h.link_up = true;
    h.session = false;
    CHECK(std::strcmp(CutRelayHoldGate(h).why, "the co-op save session is off") == 0);
    h.session = true;
    h.fact_ok = false;
    CHECK(CutRelayHoldGate(h).step == CutFollowStep::held);
    h.fact_ok = true;
    h.local_guest = false;
    CHECK(std::strcmp(CutRelayHoldGate(h).why, "not a guest") == 0);
    h.enabled = false;
    CHECK(std::strcmp(CutRelayHoldGate(h).why, "cut_relay is off") == 0);
    // the release
    CutRelayReleaseIn r;
    r.held_at = 1000;
    r.now = 1000 + 119000;
    r.host_area = r.local_area = 0;
    CHECK(CutRelayRelease(r).act == RelayAct::keep);
    r.now = 1000 + 120001;  // cut_relay_wait_s
    CHECK(CutRelayRelease(r).act == RelayAct::replay && std::strcmp(CutRelayRelease(r).why, "the host did not reach it within cut_relay_wait_s") == 0);
    r.wait_s = 0;  // no timeout
    CHECK(CutRelayRelease(r).act == RelayAct::keep);
    r.host_area = 500;
    CHECK(CutRelayRelease(r).act == RelayAct::replay && std::strcmp(CutRelayRelease(r).why, "the host is in another area") == 0);
    r.host_area = -1;  // unknown: no area check
    CHECK(CutRelayRelease(r).act == RelayAct::keep);
    r.host_down = true;
    CHECK(CutRelayRelease(r).act == RelayAct::replay && std::strcmp(CutRelayRelease(r).why, "the host is down") == 0);
    r.host_down = false;
    r.refused = true;
    CHECK(CutRelayRelease(r).act == RelayAct::replay && std::strcmp(CutRelayRelease(r).why, "the host refused") == 0);
    r.link_up = false;
    CHECK(CutRelayRelease(r).act == RelayAct::replay && std::strcmp(CutRelayRelease(r).why, "the link is down") == 0);
    // her world gone under the hold: dropped, before any replay reason
    r.session = false;
    CHECK(CutRelayRelease(r).act == RelayAct::drop && std::strcmp(CutRelayRelease(r).why, "the co-op save session ended") == 0);
    r.host_save_coming = true;
    CHECK(CutRelayRelease(r).act == RelayAct::drop && std::strncmp(CutRelayRelease(r).why, "the host's save is on its way", 29) == 0);
    r.world_changed = true;
    CHECK(CutRelayRelease(r).act == RelayAct::drop && std::strncmp(CutRelayRelease(r).why, "her world changed", 17) == 0);
    // the host's answer (read only)
    CutAskIn a;
    a.enabled = true;
    a.row = 1;
    a.here = CutNetHere::absent;  // his scene is not streamed in: he leads, she waits
    a.host_area = a.ask_area = 0;
    CutAnsMsg v = CutAskVerdict(a, 7);
    CHECK(v.ask_no == 7 && v.verdict == kAnsWait && v.reason == kAnsWhyNone && v.here == 1);
    a.here = CutNetHere::present;  // his copy waits for his own trigger
    CHECK(CutAskVerdict(a, 7).verdict == kAnsWait);
    a.here = CutNetHere::never;  // his copy has played (or runs): it cannot be for both
    v = CutAskVerdict(a, 7);
    CHECK(v.verdict == kAnsRefused && v.reason == kAnsWhyPlayed && v.here == 2);
    a.here = CutNetHere::present;
    a.host_area = 500;
    CHECK(CutAskVerdict(a, 7).reason == kAnsWhyArea);
    a.host_area = -1;
    CHECK(CutAskVerdict(a, 7).verdict == kAnsWait);
    a.boss = true;
    CHECK(CutAskVerdict(a, 7).reason == kAnsWhyBoss);
    a.boss = false;
    a.row = -1;
    CHECK(CutAskVerdict(a, 7).reason == kAnsWhyRow);
    a.row = 1;
    a.enabled = false;
    CHECK(CutAskVerdict(a, 7).verdict == kAnsRefused && CutAskVerdict(a, 7).reason == kAnsWhyOff);
    CHECK(std::strcmp(CutAnsReasonText(kAnsWhyNone), "his copy is not played yet: he leads") == 0);
}

void TestReserved() {
    std::uint8_t b[kScnMax];
    {
        PauseMsg m{77, 3, kPauseHeld};
        const std::size_t n = EncodePause(1, m, b, sizeof(b));
        PauseMsg r;
        CHECK(n == kScnPauseSize && DecodePause(b, n, r) && r.cut_no == 77 && r.kind == 3 && r.flags == kPauseHeld);
        CHECK(b[12] == 3 && b[13] == kPauseHeld);
        b[14] = 1;
        CHECK(!DecodePause(b, n, r));
        b[14] = 0;
        b[12] = 5;  // page kind out of range
        CHECK(!DecodePause(b, n, r));
        b[12] = 4;
        b[13] = 2;  // unknown flag
        CHECK(!DecodePause(b, n, r));
        m.kind = 5;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
        m.kind = 0;
        m.flags = 2;
        CHECK(EncodePause(1, m, b, sizeof(b)) == 0);
    }
    {
        ResumeMsg m{78, kPauseHeld};
        const std::size_t n = EncodeResume(2, m, b, sizeof(b));
        ResumeMsg r;
        CHECK(n == kScnResumeSize && n == 16 && DecodeResume(b, n, r) && r.cut_no == 78 && r.flags == kPauseHeld);
        PauseMsg p;
        CHECK(!DecodePause(b, n, p));  // a RESUME is not a PAUSE (the same size, another type)
        b[15] = 1;
        CHECK(!DecodeResume(b, n, r));
        b[15] = 0;
        b[12] = 2;
        CHECK(!DecodeResume(b, n, r));
        CHECK(!DecodeResume(b, 12, r));  // round 32 B's 12-byte RESUME
    }
    {
        SkipMsg m;
        m.cut_no = 79;
        m.guid[0] = 0xAB;
        m.guid[15] = 0xCD;
        const std::size_t n = EncodeSkip(3, m, b, sizeof(b));
        SkipMsg r;
        CHECK(n == kScnSkipSize && DecodeSkip(b, n, r) && r.cut_no == 79 && r.guid[0] == 0xAB && r.guid[15] == 0xCD);
        CHECK(!DecodeSkip(b, n - 2, r));
    }
    {  // Stage E: AREA (no longer reserved)
        AreaMsg m;
        m.area = 500;
        m.prev = 100;
        m.pending = kNoArea;
        m.phase = kSecIn;
        m.section = 500;
        m.section_no = 7;
        m.gs = kGsWW1 | kGsNight;
        const std::size_t n = EncodeArea(4, m, b, sizeof(b));
        AreaMsg r;
        CHECK(n == kScnAreaSize && n == 30 && DecodeArea(b, n, r) && r.area == 500 && r.prev == 100 && r.pending == kNoArea && r.phase == kSecIn &&
              r.section == 500 && r.section_no == 7 && r.gs == (kGsWW1 | kGsNight));
        CHECK(!AreaChanged(m, r));
        CHECK(!DecodeArea(b, n - 1, r));
        b[15] = 1;  // the pad
        CHECK(!DecodeArea(b, n, r));
        b[15] = 0;
        b[14] = 4;  // phase out of range
        CHECK(!DecodeArea(b, n, r));
        b[14] = kSecIn;
        CHECK(DecodeArea(b, n, r));
        AreaMsg bad = m;
        bad.section = 0;  // in a section without one
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.section = 100;  // not a linear area
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.phase = kSecOpen;  // open with a section
        CHECK(!AreaMsgOk(bad));
        bad = m;
        bad.gs |= 1ull << 3;  // a bit outside kAreaGsMask
        CHECK(!AreaMsgOk(bad));
        AreaMsg moved = m;
        moved.section_no = 8;
        CHECK(AreaChanged(m, moved));
        moved = m;
        moved.prev = 200;  // prev alone is no change
        CHECK(!AreaChanged(m, moved));
    }
    {
        StoryTagMsg m;
        m.episode = 3;
        m.main_done = 41;
        m.sub_done = 300;
        m.highest_order = 1234;
        m.done_crc = 0xDEADBEEFu;
        const std::size_t n = EncodeStoryTag(5, m, b, sizeof(b));
        StoryTagMsg r;
        CHECK(n == kScnStoryTagSize && DecodeStoryTag(b, n, r) && r.episode == 3 && r.main_done == 41 && r.sub_done == 300 &&
              r.highest_order == 1234 && r.done_crc == 0xDEADBEEFu);
        b[9] = 1;
        CHECK(!DecodeStoryTag(b, n, r));
    }
    // an unknown type
    std::uint8_t u[12] = {'S', 'C', 'N', '1', 1, 23, 0, 0, 0, 0, 0, 0};  // (22 is FHIT since friendly fire)
    ScnHeader h;
    CHECK(!DecodeScnHeader(u, sizeof(u), h) && ScnSizeOf(63) == 0);
    u[5] = kScnCaps3;  // type 17 is CAPS3 since issue #2 r5 stage 3: a 12-byte one is not a CAPS3
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    u[5] = kScnCutAsk;  // type 15 is CUTASK since GitHub issue #2: a 12-byte one is not a CUTASK
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    // type 13 is LOOK since round 48: a 12-byte one is not a LOOK
    u[5] = kScnLook;
    CHECK(!DecodeScnHeader(u, sizeof(u), h) && ScnSizeOf(kScnLook) == kScnLookSize);
    // type 14 is SETS since round 48 (M14 G126): a 12-byte one is not a SETS
    u[5] = kScnSets;
    CHECK(!DecodeScnHeader(u, sizeof(u), h) && ScnSizeOf(kScnSets) == kScnSetsSize);
    for (std::uint8_t t = 0; t <= kScnSets; ++t) CHECK(ScnSizeOf(t) >= kScnHeader && ScnSizeOf(t) <= kScnMax);
}

// Round 39 G45: NODE (type 9, 28 B), one of the host's mission graph steps; strict.
void TestNodeMsg() {
    std::uint8_t b[kScnMax] = {};
    static_assert(kScnNodeSize == 28 && kScnNodeSize <= kScnMax, "28 B");
    CHECK(ScnSizeOf(kScnNode) == kScnNodeSize);
    NodeMsg m;
    m.mission = 60, m.msg = 0xA1B2C3D4u, m.count = 3, m.world = 7, m.order_no = 5, m.flags = kNodeMain, m.total = 12;
    std::size_t n = EncodeNode(4, m, b, sizeof(b));
    CHECK(n == kScnNodeSize && b[5] == kScnNode && b[8] == 60 && b[12] == 0xD4 && b[15] == 0xA1);
    NodeMsg r;
    CHECK(DecodeNode(b, n, r) && r.mission == 60 && r.msg == 0xA1B2C3D4u && r.count == 3 && r.world == 7 && r.order_no == 5 &&
          r.flags == kNodeMain && r.total == 12);
    DownMsg other;
    CHECK(!DecodeNode(b, n - 1, r) && !DecodeDown(b, n, other));  // a short one; another type's decoder refuses it
    b[25] = 1;                                                     // the pad
    CHECK(!DecodeNode(b, n, r));
    b[25] = 0;
    b[24] = 4;  // an unknown flag
    CHECK(!DecodeNode(b, n, r));
    // a reset: a world's announcement, no step
    NodeMsg reset;
    reset.flags = kNodeReset, reset.world = 8, reset.total = 0;
    n = EncodeNode(5, reset, b, sizeof(b));
    CHECK(n == kScnNodeSize && DecodeNode(b, n, r) && r.flags == kNodeReset && r.world == 8 && !r.mission);
    NodeMsg bad = reset;
    bad.mission = 60;
    CHECK(!NodeMsgOk(bad) && EncodeNode(1, bad, b, sizeof(b)) == 0);
    bad = reset, bad.flags = kNodeReset | kNodeMain;
    CHECK(!NodeMsgOk(bad));
    bad = m, bad.mission = 0;
    CHECK(!NodeMsgOk(bad));
    bad = m, bad.count = 0;
    CHECK(!NodeMsgOk(bad));
    CHECK(EncodeNode(1, m, b, kScnNodeSize - 1) == 0);
}

// Round 38 G31: DOWN (type 8, 20 B), the guest's down state and her ask for the host's newest save; strict.
void TestDownMsg() {
    std::uint8_t b[kScnMax] = {};
    static_assert(kScnDownSize == 20 && kScnDownSize <= kScnMax, "20 B");
    CHECK(ScnSizeOf(kScnDown) == kScnDownSize);
    DownMsg m;
    m.code = kDownSeam, m.flags = kDownWantsSave, m.area = 100, m.down_ms = 6500, m.request_no = 2;
    std::size_t n = EncodeDown(9, m, b, sizeof(b));
    CHECK(n == kScnDownSize && b[5] == kScnDown && b[8] == kDownSeam && b[9] == 1 && b[10] == 100 && b[11] == 0);
    DownMsg r;
    CHECK(DecodeDown(b, n, r) && r.code == kDownSeam && r.flags == kDownWantsSave && r.area == 100 && r.down_ms == 6500 && r.request_no == 2);
    CutPlanMsg other;
    CHECK(!DecodeDown(b, n - 1, r) && !DecodeCutPlan(b, n, other));  // a short one; another type's decoder refuses it
    b[9] = 2;  // an unknown flag
    CHECK(!DecodeDown(b, n, r));
    b[9] = 1, b[8] = 5;  // an unknown code
    CHECK(!DecodeDown(b, n, r));
    // an ask without its number, a number without the ask, an "up" with anything else: refused both ways
    DownMsg bad = m;
    bad.request_no = 0;
    CHECK(!DownMsgOk(bad) && EncodeDown(1, bad, b, sizeof(b)) == 0);
    bad = m, bad.flags = 0;
    CHECK(!DownMsgOk(bad));
    bad = DownMsg{}, bad.down_ms = 5;
    CHECK(!DownMsgOk(bad));
    CHECK(DownMsgOk(DownMsg{}));
    {
        // review fix (issue #2): an up DOWN names her area (the host's pull gate); valid, decoded, and a change is a change
        DownMsg up;
        up.area = 300;
        CHECK(DownMsgOk(up));
        std::uint8_t ub[kScnDownSize];
        DownMsg ur;
        const std::size_t un = EncodeDown(3, up, ub, sizeof(ub));
        CHECK(un == kScnDownSize && DecodeDown(ub, un, ur) && ur.code == kDownUp && ur.area == 300);
        DownMsg up2 = up;
        up2.area = 200;
        CHECK(DownChanged(up, up2) && !DownChanged(up, up));
    }
    DownMsg plain;
    plain.code = kDownDied, plain.down_ms = 100;
    CHECK(DownMsgOk(plain));
    CHECK(EncodeDown(1, m, b, kScnDownSize - 1) == 0);
    // the code from the game state bits: the Seam first, then Game Over, then the death
    CHECK(DownCodeOf(0) == kDownUp && DownCodeOf(1ull << 42) == kDownDied && DownCodeOf((1ull << 42) | (1ull << 9)) == kDownSeam);
    CHECK(DownCodeOf((1ull << 13) | (1ull << 42)) == kDownGameOver && DownCodeOf(1ull << 8) == kDownUp);
    CHECK(std::strcmp(DownCodeName(kDownSeam), "in the Seam") == 0 && std::strcmp(DownCodeName(9), "?") == 0);
    // round 38 (G35): the faint code: no ask with it; only to a host that takes it; a down's own code first
    DownMsg fm;
    fm.code = kDownFaint, fm.down_ms = 1500, fm.area = 200;
    CHECK(DownMsgOk(fm));
    std::uint8_t fb[kScnDownSize];
    DownMsg fr;
    CHECK(EncodeDown(3, fm, fb, sizeof(fb)) == kScnDownSize && DecodeDown(fb, kScnDownSize, fr) && fr.code == kDownFaint && fr.down_ms == 1500);
    fm.flags = kDownWantsSave, fm.request_no = 1;
    CHECK(!DownMsgOk(fm));
    CHECK(DownCodeFor(kDownUp, true, true) == kDownFaint && DownCodeFor(kDownUp, true, false) == kDownUp && DownCodeFor(kDownUp, false, true) == kDownUp);
    CHECK(DownCodeFor(kDownDied, true, true) == kDownDied && DownCodeFor(kDownSeam, false, false) == kDownSeam);
    CHECK(DownCodeOf(1ull << 14) == kDownUp);  // a faint is no down for the rescue rules
    CHECK(std::strcmp(DownCodeName(kDownFaint), "fainted") == 0);
    // worth sending at once: the code, the ask, the area; not the time alone
    DownMsg a = m, c = m;
    c.down_ms += 1000;
    CHECK(!DownChanged(a, c));
    c.request_no = 3;
    CHECK(DownChanged(a, c));
}

// Round 33 S3: CUTPLAN (type 7, 60 B), strict like the others; an older build's decoder refuses the type (rx_bad).
void TestCutPlan() {
    std::uint8_t b[kScnMax];
    CutPlanMsg m;
    m.cut_no = 12;
    m.kind = kPlanIdle;
    m.area = 0x1F4;
    for (int i = 0; i < 16; ++i) m.net[i] = static_cast<std::uint8_t>(0x10 + i);
    m.pos[0] = -1234.5f;
    m.pos[1] = 88.25f;
    m.pos[2] = 7.0f;
    static_assert(kScnCutPlanSize == 60 && kScnCutPlanSize <= kScnMax, "60 B");
    CHECK(ScnSizeOf(kScnCutPlan) == kScnCutPlanSize);
    std::size_t n = EncodeCutPlan(5, m, b, sizeof(b));
    CHECK(n == kScnCutPlanSize);
    CHECK(b[5] == kScnCutPlan && b[12] == kPlanIdle && b[13] == 0 && b[16] == 0x10 && b[31] == 0x1F);
    CutPlanMsg r;
    CHECK(DecodeCutPlan(b, n, r) && r.cut_no == 12 && r.kind == kPlanIdle && r.area == 0x1F4 && std::memcmp(r.net, m.net, 16) == 0 &&
          GuidZero(r.play) && r.pos[0] == -1234.5f && r.pos[1] == 88.25f && r.pos[2] == 7.0f);
    CHECK(!DecodeCutPlan(b, n - 1, r));  // exact size
    b[13] = 1;                           // the pad
    CHECK(!DecodeCutPlan(b, n, r));
    b[13] = 0;
    b[12] = 3;  // an unknown kind
    CHECK(!DecodeCutPlan(b, n, r));
    b[12] = kPlanFact;  // a play fact plan without its fact
    CHECK(!DecodeCutPlan(b, n, r));
    b[12] = kPlanIdle;
    b[40] = 1;  // an idle start with a play fact
    CHECK(!DecodeCutPlan(b, n, r));
    b[40] = 0;
    CHECK(DecodeCutPlan(b, n, r));
    // the play fact kind
    m.kind = kPlanFact;
    CHECK(EncodeCutPlan(5, m, b, sizeof(b)) == 0);  // no play fact
    m.play[0] = 0xAA;
    n = EncodeCutPlan(6, m, b, sizeof(b));
    CHECK(n == kScnCutPlanSize && DecodeCutPlan(b, n, r) && r.kind == kPlanFact && r.play[0] == 0xAA);
    // refused to encode: no network, a position not finite or far off, a small buffer
    CutPlanMsg z = m;
    std::memset(z.net, 0, 16);
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;
    z.pos[1] = std::nanf("");
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;
    z.pos[2] = 2.0e6f;
    CHECK(EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z = m;  // review fix: all zero is no position (the host's Sam was not read)
    z.pos[0] = z.pos[1] = z.pos[2] = 0.0f;
    CHECK(!CutPlanOk(z) && EncodeCutPlan(1, z, b, sizeof(b)) == 0);
    z.pos[2] = 0.5f;  // one axis off zero is a position
    CHECK(CutPlanOk(z));
    CHECK(EncodeCutPlan(1, m, b, kScnCutPlanSize - 1) == 0);
    // another type's bytes are not a CUTPLAN
    CutMsg c;
    const std::size_t cn = EncodeCut(1, c, b, sizeof(b));
    CHECK(cn > 0 && !DecodeCutPlan(b, cn, r));
    // the HELLO cap
    static_assert(kCapCutPlan == 0x20 && (kCapCutPlan & (kCapCut | kCapPause | kCapSkip | kCapArea | kCapStoryTag)) == 0, "a new HELLO bit");
    CHECK(std::strcmp(PlanKindName(kPlanIdle), "idle start") == 0 && std::strcmp(PlanKindName(kPlanFact), "play fact") == 0 &&
          std::strcmp(PlanKindName(0), "?") == 0);
}

void TestLinked() {
    std::uint8_t a[16] = {1, 2, 3}, b[16] = {1, 2, 3}, z[16] = {}, c[16] = {9};
    CHECK(Linked(a, 1000, b, 1000));
    CHECK(Linked(a, 1000, b, 6000));
    CHECK(!Linked(a, 1000, b, 6001));
    CHECK(Linked(a, 6000, b, 1000));
    CHECK(!Linked(z, 1000, z, 1000));
    CHECK(!Linked(a, 1000, c, 1000));
    // round 33 S3: a followed cutscene links within kFollowLinkWindowMs (the guest starts it after the plan, a teleport, a stream-in)
    static_assert(kFollowLinkWindowMs == 30000, "30 s");
    CHECK(!Linked(a, 1000, b, 12000));
    CHECK(Linked(a, 1000, b, 12000, kFollowLinkWindowMs));
    CHECK(Linked(a, 31000, b, 1000, kFollowLinkWindowMs));
    CHECK(!Linked(a, 1000, b, 31001, kFollowLinkWindowMs));
    CHECK(!Linked(a, 1000, c, 1000, kFollowLinkWindowMs));
}

// Round 33 S3: the cut follow's rules.
void TestBossFightCut() {
    CHECK(BossFightCutMission("ldfn_00615_demo_playing_Cs07s00800") == 615);
    CHECK(BossFightCutMission("ldfp_00615_demo_playing_Cs07s00850") == 615);
    CHECK(BossFightCutMission("ldfn_20615_x") == 20615);
    CHECK(BossFightCutMission("ldfp_20610_x") == 20610);
    CHECK(BossFightCutMission("ldfn_00060_Cs02S00850_play") == 0);   // another mission
    CHECK(BossFightCutMission("ldfn_00610_x") == 0);                 // the mission before (not a fight)
    CHECK(BossFightCutMission("ldfx_00615_x") == 0);                 // not ldfn_ / ldfp_
    CHECK(BossFightCutMission("ldfn_0615_x") == 0);                  // four digits
    CHECK(BossFightCutMission("ldfn_00615") == 0);                   // no '_' after the id
    CHECK(BossFightCutMission("") == 0 && BossFightCutMission(nullptr) == 0);
    char t[160];
    BossFightCutText("cs07_00800", 615, t, sizeof(t));
    CHECK(std::strcmp(t, "cs07_00800 is mission 615's boss-fight cutscene (never followed on the guest)") == 0);
    BossFightCutText(nullptr, 20615, t, sizeof(t));
    CHECK(std::strcmp(t, "? is mission 20615's boss-fight cutscene (never followed on the guest)") == 0);
}

void TestCutFollow() {
    // the start names the cutscene that begins up to 10 s after it, or 2 s before it
    CHECK(PlanStartMatches(1000, 1000));
    CHECK(PlanStartMatches(1000, 11000));
    CHECK(!PlanStartMatches(1000, 11001));
    CHECK(PlanStartMatches(3000, 1000));
    CHECK(!PlanStartMatches(3001, 1000));
    CHECK(!PlanStartMatches(0, 1000));
    CHECK(!PlanStartMatches(1000, 0));
    // review fix: which start names the cutscene (begin at 20000)
    PlanCand pc[4];
    CHECK(PickPlanStart(pc, 0, 20000).index == -1 && std::strcmp(PickPlanStart(pc, 0, 20000).why, "no catalogued network start at its begin") == 0);
    pc[0] = {11000, kPlanFact, 16, true};  // story_cut's play fact, 9 s before
    pc[1] = {19500, kPlanIdle, 3, true};   // an idle catalogued network streaming in later
    PlanPick pp = PickPlanStart(pc, 2, 20000);
    CHECK(pp.index == 0 && std::strcmp(pp.why, "a play fact start") == 0);  // the fact start wins over a later idle start
    pc[0] = {19000, kPlanIdle, -1, true};  // an idle start of a network outside the catalogue (ambient, gameplay)
    pp = PickPlanStart(pc, 1, 20000);
    CHECK(pp.index == -1 && std::strncmp(pp.why, "only starts of networks outside", 31) == 0);
    pc[1] = {19500, kPlanIdle, 3, true};
    CHECK(PickPlanStart(pc, 2, 20000).index == 1);
    pc[1].at = 17999;  // an idle start more than 2 s before the begin: not this cutscene's
    CHECK(PickPlanStart(pc, 2, 20000).index == -1);
    pc[1].at = 22000;  // 2 s after: still
    CHECK(PickPlanStart(pc, 2, 20000).index == 1);
    pc[1].at = 19500;
    pc[1].running = false;  // its network no longer runs (idle again, or gone)
    CHECK(PickPlanStart(pc, 2, 20000).index == -1);
    pc[1].running = true;
    pc[2] = {19800, kPlanIdle, 7, true};  // two catalogued networks at the begin: it cannot be told which
    pp = PickPlanStart(pc, 3, 20000);
    CHECK(pp.index == -1 && std::strncmp(pp.why, "more than one catalogued network", 32) == 0);
    pc[2].row = 3;  // the same network twice: the latest
    CHECK(PickPlanStart(pc, 3, 20000).index == 2);
    pc[3] = {9000, kPlanFact, 16, true};  // a fact start more than 10 s before: not this cutscene's
    CHECK(PickPlanStart(pc + 3, 1, 20000).index == -1);
    // the guest's gate
    CutFollowIn in;
    in.local_guest = in.host_save = in.session = in.in_world = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.host_area = in.local_area = 500;
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.local_area = 510;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "the host is in another area") == 0);
    in.local_area = -1;  // unknown: no area check
    CHECK(CutFollowGate(in).step == CutFollowStep::start);
    in.local_cut = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "this game plays a cutscene of its own") == 0);
    in.area_change = true;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "an area change is under way") == 0);
    in.in_world = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::wait && std::strcmp(CutFollowGate(in).why, "not in the world") == 0);
    in.catalogued = false;  // review fix: a network no demo scene of the catalogue has: never started
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strncmp(CutFollowGate(in).why, "its network is not a catalogued", 31) == 0);
    in.catalogued = true;
    in.session = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "the co-op save session is off") == 0);
    in.host_save = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "host_save=0") == 0);
    in.local_guest = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "not a guest") == 0);
    in.enabled = false;
    CHECK(CutFollowGate(in).step == CutFollowStep::held && std::strcmp(CutFollowGate(in).why, "cut_follow=0") == 0);
    // 3 s from the plan, or from a teleport after it
    CHECK(!CutFollowExpired(1000, 0, 4000));
    CHECK(CutFollowExpired(1000, 0, 4001));
    CHECK(!CutFollowExpired(1000, 2500, 5500));
    CHECK(CutFollowExpired(1000, 2500, 5501));
    CHECK(CutFollowExpired(1000, 500, 4001));  // a teleport before the plan does not count
    // review fix: the registry first; the teleport only for a network that must stream in, to its scene's origin
    CutGoIn g;
    g.here = CutNetHere::present;
    g.dist_m = 5000;  // far, but the network is here: no teleport
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.here = CutNetHere::never;  // it runs, it has played: held, nothing moved
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.here = CutNetHere::unknown;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.here = CutNetHere::absent;
    g.scene_known = false;  // not here, its scene not in this world: held, nothing moved
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.scene_known = true;
    g.radius_m = 400;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    // GitHub issue #27: a short row's teleport (and a guarded one) is held, never made; its other steps are unchanged
    g.short_cut = true;
    CHECK(CutFollowNext(g).go == CutGo::hold && CutFollowNext(g).why == kWhyShortNoTeleport);
    g.short_cut = false;
    g.guard = "this game left its private room under 10 s ago (move_room_guard)";
    CHECK(CutFollowNext(g).go == CutGo::hold && CutFollowNext(g).why == g.guard);
    g.guard = nullptr;
    // review fix (#27): cut_follow_max_m (0 = no limit, the default: a long row follows from any distance)
    CHECK(g.max_m == 0 && CutFollowNext(g).go == CutGo::teleport);
    g.max_m = g.dist_m + 1;  // within the cap: teleported
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.max_m = g.dist_m - 1;  // farther: held, never made
    CHECK(CutFollowNext(g).go == CutGo::hold && CutFollowNext(g).why == kWhyFarNoTeleport);
    g.max_m = 0;
    g.guard = "this game left its private room under 10 s ago (move_room_guard)";
    g.here = CutNetHere::present;  // its network is here: it starts, nothing is moved for it
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.short_cut = true;
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.short_cut = false;
    g.guard = nullptr;
    g.here = CutNetHere::absent;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.dist_m = 400;  // within its radius: it streams in by itself
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.short_cut = true;  // a wait is no teleport: unchanged
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.short_cut = false;
    g.radius_m = 10;  // a small radius: at least 40 m
    g.dist_m = 40;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.dist_m = 40.5;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.tried = true;  // once per plan
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.tried = false;
    g.dist_m = -1;  // Sam's position unknown: no teleport
    CHECK(CutFollowNext(g).go == CutGo::wait);
    // issue #2: the row's mission not in progress here: no teleport to a scene that would never start it (held); in progress
    // or not known (-1): as before
    g.dist_m = 5000;
    g.mission = 0;
    CHECK(CutFollowNext(g).go == CutGo::hold && std::strstr(CutFollowNext(g).why, "mission is not in progress"));
    g.mission = 1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.mission = -1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.mission = 0;
    g.here = CutNetHere::present;  // the network is here: started whatever the summary says
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.here = CutNetHere::absent;
    g.tried = true;  // after a teleport made already: wait for the stream-in as before
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.tried = false;
    g.mission = -1;
    // the host's frame, extrapolated at 30 a second while it plays, at most kPartnerStaleMs on
    CHECK(HostFrameNow(100, 1000, 1000, false) == 100);
    CHECK(HostFrameNow(100, 1000, 2000, false) == 130);
    CHECK(HostFrameNow(100, 1000, 2000, true) == 100);
    CHECK(HostFrameNow(100, 1000, 900, false) == 100);
    CHECK(HostFrameNow(100, 1000, 60000, false) == 190);  // 3 s at most
    CHECK(HostFrameNow(0xFFFFFFF0u, 1000, 4000, false) == 0xFFFFFFFFu);
    // the catch-up seek
    CatchUpIn c;
    c.linked = c.partner_fresh = true;
    c.now = 10000;
    c.linked_ms = 5000;
    c.local_frame = 100;
    c.local_stop = 2000;
    c.host_frame = 131;
    CatchUpOut o = CatchUp(c);
    CHECK(o.seek && o.target == 131 && o.behind == 31 && std::strcmp(o.why, "behind the host") == 0);
    c.host_frame = 130;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "within 30 frames") == 0);
    c.host_frame = 50;  // ahead of the host: never seeked back
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "not behind (never seeked back)") == 0);
    c.host_frame = 100;
    CHECK(!CatchUp(c).seek);
    c.host_frame = 500;
    c.last_seek_ms = 8001;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "seeked less than 2 s ago") == 0);
    c.last_seek_ms = 8000;
    CHECK(CatchUp(c).seek);
    c.host_frame = 5000;  // past the guest's stop frame: to its last frame
    o = CatchUp(c);
    CHECK(o.seek && o.target == 1999);
    c.local_stop = 0xFFFFFFFFu;  // unknown stop: the host's frame
    o = CatchUp(c);
    CHECK(o.seek && o.target == 5000);
    c.local_stop = 101;
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "at its end") == 0);
    c.local_stop = 2000;
    c.now = 5999;  // linked less than 1 s ago
    o = CatchUp(c);
    CHECK(!o.seek && std::strcmp(o.why, "just started") == 0);
    c.now = 10000;
    c.paused = true;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "a pause is open") == 0);
    c.paused = false;
    c.partner_fresh = false;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "no fresh CUT from the host") == 0);
    c.partner_fresh = true;
    c.linked = false;
    CHECK(!CatchUp(c).seek && std::strcmp(CatchUp(c).why, "not linked") == 0);
}

HoldIn GuestIn() {
    HoldIn h;
    h.sync_on = h.hold_on = h.local_guest = h.host_save = h.session = h.in_world = h.link_up = true;
    h.partner_kind = kCutscene;
    return h;
}

void TestHoldRoom() {  // v1.5.3 (cut_room_own)
    HoldIn h = GuestIn();
    CHECK(HoldGuest(h).what == Hold::hold);
    h.room = true;
    CHECK(HoldGuest(h).what == Hold::banner && !HoldGuest(h).keep);
    h.linked = true;
    CHECK(HoldGuest(h).what == Hold::none);
}

void TestHold() {
    HoldIn h = GuestIn();
    CHECK(HoldGuest(h).what == Hold::hold);
    h.host_save = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "host_save=0") == 0);
    h = GuestIn();
    h.hold_on = false;
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "cutscene_hold=0") == 0);
    h = GuestIn();
    h.session = false;
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.in_world = false;  // the guest at the title screen or in a load: never held
    CHECK(HoldGuest(h).what == Hold::banner && std::strcmp(HoldGuest(h).why, "not in the world") == 0);
    h = GuestIn();
    h.local_guest = false;  // the host is never held
    CHECK(HoldGuest(h).what == Hold::banner);
    h = GuestIn();
    h.linked = true;
    CHECK(HoldGuest(h).what == Hold::none && std::strcmp(HoldGuest(h).why, "linked") == 0);
    h = GuestIn();
    h.partner_ms = kHoldCapMs;
    CHECK(HoldGuest(h).what == Hold::banner);
    h.partner_ms = kHoldCapMs - 1;
    CHECK(HoldGuest(h).what == Hold::hold);
    h = GuestIn();
    h.link_up = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.sync_on = false;
    CHECK(HoldGuest(h).what == Hold::none);
    h = GuestIn();
    h.partner_kind = kNone;
    CHECK(HoldGuest(h).what == Hold::none);
}

// Round 38 (M4 G33): 'Keep playing' on a cutscene hold the guest cannot follow: the player's choice, or cutscene_hold_max_s.
void TestHoldKeep() {
    HoldIn h = GuestIn();
    h.release_ms = 60000;
    h.partner_ms = 59999;
    HoldOut d = HoldGuest(h);
    CHECK(d.what == Hold::hold && !d.keep);
    h.partner_ms = 60000;
    d = HoldGuest(h);
    CHECK(d.what == Hold::banner && d.keep && std::strcmp(d.why, "Keep playing (cutscene_hold_max_s)") == 0);
    h.release_ms = 0;  // cutscene_hold_max_s=0: only the 10 min cap
    CHECK(HoldGuest(h).what == Hold::hold);
    h.partner_ms = kHoldCapMs;
    CHECK(HoldGuest(h).what == Hold::banner && !HoldGuest(h).keep);
    h = GuestIn();
    h.keep = true;  // the F9 menu's Keep playing
    d = HoldGuest(h);
    CHECK(d.what == Hold::banner && d.keep && std::strcmp(d.why, "Keep playing (the player's choice)") == 0);
    h.linked = true;  // a linked scene holds nobody anyway
    CHECK(HoldGuest(h).what == Hold::none && !HoldGuest(h).keep);
    h = GuestIn();
    h.keep = true;
    h.in_world = false;  // the earlier reasons keep their own why
    CHECK(HoldGuest(h).what == Hold::banner && !HoldGuest(h).keep);
    // the episode: the choice lasts this cutscene only
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.h.release_ms = 60000;
    in.now = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_since = 1000;
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && !e.kept);
    e.keep = true;  // the caller's Keep playing
    in.now = 5000;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !o.end && !e.held && e.kept && e.ever_held && o.decision.keep);
    in.now = 6000;
    o = StepEpisode(e, in);
    CHECK(!o.hold_on && !e.held && e.kept);
    in.partner_cut = false;  // over
    in.now = 7000;
    o = StepEpisode(e, in);
    CHECK(o.end && !o.hold_off && !e.keep && !e.kept);
    in.partner_cut = true;  // the next cutscene holds again
    in.now = 8000;
    in.partner_since = 8000;
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && !e.kept);
    in.now = 8000 + 60000;  // ... until cutscene_hold_max_s
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !e.held && e.kept && std::strcmp(o.decision.why, "Keep playing (cutscene_hold_max_s)") == 0);
    // session.ini cutscene_hold_max_s
    CHECK(ParseHoldMaxS("60") == 60 && ParseHoldMaxS("0") == 0 && ParseHoldMaxS("10") == 10 && ParseHoldMaxS("600") == 600);
    CHECK(ParseHoldMaxS("9") == -1 && ParseHoldMaxS("601") == -1 && ParseHoldMaxS("-5") == -1 && ParseHoldMaxS("x") == -1);
    CHECK(ParseHoldMaxS("60s") == -1 && ParseHoldMaxS("") == -1 && ParseHoldMaxS(nullptr) == -1);
    static_assert(kHoldMaxDefaultS == 60, "cutscene_hold_max_s default");
}

// v1.5.3 (cutscene_terminal_free): the host's terminal and delivery cut-ins hold nobody, nor is a guest held at her own terminal.
void TestHoldTerminal() {
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.terminal_free = true;
    in.now = in.partner_since = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_terminal = true;  // his terminal opens: no root yet
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && !o.hold_on && !e.held && std::strcmp(o.decision.why, "the host's own terminal or delivery") == 0);
    in.partner_terminal = false;  // his activity runs out in the cutscene (hidden poses): remembered
    in.now = 4000;
    o = StepEpisode(e, in);
    CHECK(!o.hold_on && !e.held);
    in.known = CutKnown::cutin;
    in.now = 9000;
    CHECK(!StepEpisode(e, in).hold_on);
    in.known = CutKnown::other;  // the delivery's story cutscene: held, also while its root reads zero again
    in.now = 10000;
    CHECK(StepEpisode(e, in).hold_on && e.held);
    in.known = CutKnown::none;
    in.now = 11000;
    o = StepEpisode(e, in);
    CHECK(!o.hold_off && e.held);
    in.h.local_terminal = true;  // she is at a terminal of her own: her screen stays hers, held again when she leaves
    in.now = 12000;
    CHECK(StepEpisode(e, in).hold_off && !e.held);
    in.h.local_terminal = false;
    in.now = 13000;
    CHECK(StepEpisode(e, in).hold_on && e.held);
    in.partner_cut = false;
    in.now = 14000;
    CHECK(StepEpisode(e, in).end);
    // the next cutscene remembers nothing: no terminal, no root: held
    in.partner_cut = true;
    in.now = in.partner_since = 15000;
    CHECK(StepEpisode(e, in).hold_on);
    // his activity a moment late: released
    in.partner_terminal = true;
    in.now = 15200;
    CHECK(StepEpisode(e, in).hold_off);
    // off: as before
    e = Episode{};
    in.terminal_free = false;
    in.known = CutKnown::cutin;
    in.h.local_terminal = true;
    CHECK(StepEpisode(e, in).hold_on);
    CHECK(OwnCutin(CutKnown::none, true, kCutscene) && !OwnCutin(CutKnown::none, true, kMovie) && !OwnCutin(CutKnown::none, false, kCutscene));
    CHECK(OwnCutin(CutKnown::cutin, false, kCutscene) && !OwnCutin(CutKnown::other, true, kCutscene));
}

// Round 38 review fix (G33): the host's death in the open world: his cutscenes meanwhile (kind 1, the GUID zero at first; run
// 20261204-025829 held her 13 s for his death's and again for his wake-up's) are a banner only; in a linear section they hold.
void TestHoldHostDown() {
    HoldIn h = GuestIn();
    h.host_down = true;
    HoldOut d = HoldGuest(h);
    CHECK(d.what == Hold::banner && !d.keep && std::strcmp(d.why, "the host is down in the open world") == 0);
    h.linear = true;  // his section, or hers: the section's rules (held)
    CHECK(HoldGuest(h).what == Hold::hold);
    h.linear = false;
    h.in_world = false;  // the earlier reasons keep their own why
    CHECK(std::strcmp(HoldGuest(h).why, "not in the world") == 0);
    h = GuestIn();
    h.host_down = true;
    h.linked = true;
    CHECK(HoldGuest(h).what == Hold::none);
    // the episode: his down latches for the cutscene (his wake-up's goes on after his down tracker ends)
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.h.host_down = true;
    in.now = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_since = 1000;
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && !o.hold_on && !e.held && e.down && e.what == Hold::banner);
    in.h.host_down = false;  // he is back: the same cutscene goes on, a new GUID
    in.guid[0] = 0x19;
    in.now = 3000;
    o = StepEpisode(e, in);
    CHECK(o.guid_changed && !o.hold_on && !e.held && e.down);
    in.partner_cut = false;
    in.now = 4000;
    o = StepEpisode(e, in);
    CHECK(o.end && !o.hold_off && !e.down);
    in.partner_cut = true;  // the next cutscene, his down over: held as before
    in.now = 5000;
    in.partner_since = 5000;
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && !e.down);
    in.h.host_down = true;  // a down in the middle of a held cutscene releases it (a banner only)
    in.now = 6000;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !e.held && e.down);
    in.h.linear = true;  // ... unless in a section
    in.now = 7000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on && e.held);
}

void TestEpisode() {
    Episode e;
    StepIn in;
    in.h = GuestIn();
    in.now = 1000;
    in.partner_cut = true;
    in.kind = kCutscene;
    in.partner_since = 900;
    in.guid[0] = 7;
    StepOut o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held && e.since == 900 && o.decision.what == Hold::hold);
    in.now = 2000;
    o = StepEpisode(e, in);
    CHECK(!o.begin && !o.hold_on && !o.hold_off && e.held);
    // the cap: released, banner kept
    in.now = 900 + kHoldCapMs;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !e.held && e.on && o.decision.what == Hold::banner);
    // over
    in.partner_cut = false;
    in.now += 500;
    o = StepEpisode(e, in);
    CHECK(o.end && !o.hold_off && !e.on && o.lasted_ms == kHoldCapMs + 500);
    // a hold ended by the host's end
    in.partner_cut = true;
    in.now = 10000;
    in.partner_since = 0;  // unknown: now
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.since == 10000);
    in.partner_cut = false;  // the link went down / the partner's cutscene is over / stale
    in.now = 12500;
    o = StepEpisode(e, in);
    CHECK(o.end && o.hold_off && o.lasted_ms == 2500);
    // linked after the start: released at once, logged once
    in.partner_cut = true;
    in.now = 20000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on);
    in.now = 21000;
    in.linked = true;
    o = StepEpisode(e, in);
    CHECK(o.linked && o.hold_off && !e.held && o.decision.what == Hold::none);
    in.now = 21500;
    o = StepEpisode(e, in);
    CHECK(!o.linked && !o.hold_off);
    // host_save=0: banner only, never a hold
    e = Episode{};
    in.linked = false;
    in.h.host_save = false;
    o = StepEpisode(e, in);
    CHECK(o.begin && !o.hold_on && o.decision.what == Hold::banner);
    // a new GUID inside the same episode
    in.guid[0] = 8;
    o = StepEpisode(e, in);
    CHECK(o.guid_changed && !o.begin);
    // the guest leaves the world (the title, a load) mid-hold: released, banner kept; back in the world: held again
    e = Episode{};
    in.h = GuestIn();
    in.now = 30000;
    in.partner_since = 0;
    o = StepEpisode(e, in);
    CHECK(o.begin && o.hold_on && e.held);
    in.h.in_world = false;
    in.now = 31000;
    o = StepEpisode(e, in);
    CHECK(o.hold_off && !o.end && !e.held && e.on && o.decision.what == Hold::banner);
    in.h.in_world = true;
    in.now = 32000;
    o = StepEpisode(e, in);
    CHECK(o.hold_on && !o.begin && e.held);
}

void TestSkip() {
    CHECK(GuestMaySkip(GuestSkip::never, false, true));  // the host always may
    CHECK(!GuestMaySkip(GuestSkip::never, true, false));
    CHECK(GuestMaySkip(GuestSkip::solo, true, false));
    CHECK(!GuestMaySkip(GuestSkip::solo, true, true));
    // MaySkip: the reasons, host_save=0 (cosmetic only: never refused), linked before never
    CHECK(MaySkip(GuestSkip::never, false, true, true).act && std::strcmp(MaySkip(GuestSkip::never, false, true, true).why, "host") == 0);
    CHECK(MaySkip(GuestSkip::never, true, false, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, false, true).why, "host_save=0") == 0);
    CHECK(!MaySkip(GuestSkip::solo, true, true, true).act);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, true).why, "linked to the host's cutscene") == 0);
    CHECK(std::strcmp(MaySkip(GuestSkip::never, true, true, false).why, "cutscene_guest_skip=never") == 0);
    CHECK(MaySkip(GuestSkip::solo, true, true, false).act && std::strcmp(MaySkip(GuestSkip::solo, true, true, false).why, "solo cutscene") == 0);
    // the ini value
    CHECK(ParseGuestSkip("never") == 0 && ParseGuestSkip("0") == 0 && ParseGuestSkip("solo") == 1 && ParseGuestSkip("1") == 1);
    CHECK(ParseGuestSkip("always") == -1 && ParseGuestSkip("") == -1 && ParseGuestSkip(nullptr) == -1);
    CHECK(std::strcmp(GuestSkipName(0), "never") == 0 && std::strcmp(GuestSkipName(1), "solo") == 0 && std::strcmp(GuestSkipName(7), "?") == 0);
    // the host's SKIP on the guest: the same non-zero root GUID only
    std::uint8_t g[16] = {};
    SkipMsg m;
    m.cut_no = 4;
    CHECK(!RemoteSkipApplies(true, true, true, g, m).act && std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "no root GUID here") == 0);
    g[0] = 0x21;
    m.guid[0] = 0x21;
    CHECK(RemoteSkipApplies(true, true, true, g, m).act);
    CHECK(std::strcmp(RemoteSkipApplies(true, true, false, g, m).why, "no cutscene here") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(true, false, true, g, m).why, "host_save=0") == 0);
    CHECK(std::strcmp(RemoteSkipApplies(false, true, true, g, m).why, "not a guest") == 0);
    m.guid[15] = 1;
    CHECK(std::strcmp(RemoteSkipApplies(true, true, true, g, m).why, "a different cutscene") == 0);
    // did the skip land: the cutscene over, a new cut number, or another GUID
    std::uint8_t g2[16] = {};
    g2[0] = 0x21;
    CHECK(!SkipLanded(3, g, kCutscene, 3, g2));
    CHECK(SkipLanded(3, g, kNone, 3, g2));
    CHECK(SkipLanded(3, g, kCutscene, 4, g2));
    g2[1] = 9;  // the next scene (e3f62619 after the bed scene) under the same cut number
    CHECK(SkipLanded(3, g, kCutscene, 3, g2));
}

void TestPauseMirror() {
    MirrorIn in;
    in.pause_sync = true;
    in.host_save = true;
    in.partner = true;
    in.local_cut = true;
    in.local_cut_no = 7;
    // the gate
    {
        MirrorIn x = in;
        x.pause_sync = false;
        CHECK(!LocalOpenSends(x, false).act && std::strcmp(LocalOpenSends(x, false).why, "cutscene_pause_sync=0") == 0);
        x = in;
        x.host_save = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "host_save=0") == 0);
        CHECK(!RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).act);
        CHECK(HeldPress(x, false) == Press::none);
        x = in;
        x.partner = false;
        CHECK(std::strcmp(LocalOpenSends(x, false).why, "no partner with the pause mirror") == 0);
    }
    // the host in its cutscene, the guest held behind it
    MirrorIn host = in;
    host.partner_held = true;
    CHECK(LocalOpenSends(host, false).act);
    CHECK(!LocalOpenSends(host, true).act && std::strcmp(LocalOpenSends(host, true).why, "our echo of the partner's pause") == 0);
    host.partner_held = false;
    CHECK(!LocalOpenSends(host, false).act && std::strcmp(LocalOpenSends(host, false).why, "the partner is not in this cutscene") == 0);
    {   // more than two players: the host's pause goes out for the others in a cutscene of his own, never as an echo, and closes again
        MirrorIn x = host;
        x.others = true;
        CHECK(LocalOpenSends(x, false).act && !LocalOpenSends(x, true).act && LocalCloseSends(x, false, false).act && !LocalCloseSends(x, false, true).act &&
              !LocalCloseSends(x, true, false).act);
        x.partner_held = true;
        CHECK(LocalOpenSends(x, false).act);
        x.partner_held = false;
        x.local_cut = false;
        CHECK(!LocalOpenSends(x, false).act);
    }
    host.partner_held = true;
    // the held guest's PAUSE names our cut number
    CHECK(RemotePauseOpens(host, PauseMsg{7, 0, kPauseHeld}).act);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{6, 0, kPauseHeld}).why, "a stale request (another cut number)") == 0);
    CHECK(std::strcmp(RemotePauseOpens(host, PauseMsg{7, 3, 0}).why, "not linked") == 0);  // not held, not linked
    {
        MirrorIn x = host;
        x.pause_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "the pause is already open") == 0);
        x.pause_open = false;
        x.menu_open = true;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "a menu is open") == 0);
        x.menu_open = false;
        x.local_cut = false;
        CHECK(std::strcmp(RemotePauseOpens(x, PauseMsg{7, 0, kPauseHeld}).why, "no cutscene here") == 0);
    }
    // RESUME closes only an open pause, of our cutscene
    CHECK(std::strcmp(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).why, "no pause open here") == 0);
    host.pause_open = true;
    CHECK(RemoteResumeCloses(host, ResumeMsg{7, kPauseHeld}).act);
    CHECK(!RemoteResumeCloses(host, ResumeMsg{8, kPauseHeld}).act);
    // our close: RESUME unless a skip or an echo
    CHECK(LocalCloseSends(host, false, false).act);
    CHECK(std::strcmp(LocalCloseSends(host, false, true).why, "a skip") == 0);
    CHECK(std::strcmp(LocalCloseSends(host, true, false).why, "our echo of the partner's resume") == 0);
    {
        MirrorIn x = host;
        x.partner_held = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "the partner is not in this cutscene") == 0);
        x.local_cut = false;
        CHECK(std::strcmp(LocalCloseSends(x, false, false).why, "no cutscene here") == 0);
    }
    // the held guest: no cutscene of its own; START toggles by the host's paused flag
    MirrorIn guest = in;
    guest.local_cut = false;
    guest.local_cut_no = 0;
    guest.held = true;
    guest.partner_cut = true;
    guest.partner_cut_no = 7;
    CHECK(HeldPress(guest, false) == Press::pause);
    CHECK(HeldPress(guest, true) == Press::resume);
    {
        MirrorIn x = guest;
        x.held = false;
        CHECK(HeldPress(x, false) == Press::none);
        x = guest;
        x.partner_cut = false;
        CHECK(HeldPress(x, false) == Press::none);
    }
    // the host's own PAUSE reaches a held guest: nothing to open there
    CHECK(std::strcmp(RemotePauseOpens(guest, PauseMsg{7, 3, 0}).why, "no cutscene here") == 0);
    CHECK(!LocalOpenSends(guest, false).act);
    // linked: both in cut #7 / #3; the PAUSE names the sender's own cut number
    MirrorIn a = in;
    a.linked = true;
    a.partner_cut = true;
    a.partner_cut_no = 3;
    CHECK(LocalOpenSends(a, false).act && std::strcmp(LocalOpenSends(a, false).why, "linked") == 0);
    CHECK(RemotePauseOpens(a, PauseMsg{3, 3, 0}).act);
    CHECK(std::strcmp(RemotePauseOpens(a, PauseMsg{2, 3, 0}).why, "a stale request (another cut number)") == 0);
    a.pause_open = true;
    CHECK(RemoteResumeCloses(a, ResumeMsg{3, 0}).act);
    CHECK(!RemoteResumeCloses(a, ResumeMsg{2, 0}).act);
    // no loop: our echo open / close never sends back
    CHECK(!LocalOpenSends(a, true).act && !LocalCloseSends(a, true, false).act);
}

void TestText() {
    std::uint8_t g[16] = {0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x07, 0x06, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    char t[40];
    GuidText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "00010203-0405-0607-0809-0a0b0c0d0e0f") == 0);
    char b[120];
    BannerText("Sam", 12.4, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Sam is in a cutscene (12 s)") == 0);
    BannerText(nullptr, 3, true, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene: you wait until it ends (3 s)") == 0);
    BannerText("", -5, false, b, sizeof(b));
    CHECK(std::strcmp(b, "Your partner is in a cutscene (0 s)") == 0);
    BannerText("Sam", 8, true, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused): you wait until it ends (8 s)") == 0);
    // round 38 (G33): the hold's time left, and Keep playing
    BannerText("Sam", 12, true, b, sizeof(b), false, 48);
    CHECK(std::strcmp(b, "Sam is in a cutscene: you wait until it ends (12 s; you go on in 48 s)") == 0);
    BannerText("Sam", 12, true, b, sizeof(b), false, 47.2);
    CHECK(std::strcmp(b, "Sam is in a cutscene: you wait until it ends (12 s; you go on in 48 s)") == 0);
    BannerText("Sam", 75, false, b, sizeof(b), false, -1, true);
    CHECK(std::strcmp(b, "Sam is in a cutscene: you keep playing (75 s)") == 0);
    BannerText("Sam", 75, false, b, sizeof(b), false, 30, false);  // not held: no time left shown
    CHECK(std::strcmp(b, "Sam is in a cutscene (75 s)") == 0);
    BannerText("Sam", 8, false, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Sam is in a cutscene (paused) (8 s)") == 0);
    PausedByText("Fragile", b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by Fragile") == 0);
    PausedByText(nullptr, b, sizeof(b));
    CHECK(std::strcmp(b, "Paused by your partner") == 0);
}

}  // namespace

// Stage E: the host's area tracker (StepSection) and its timings.
SectionIn Rd(double now, std::uint16_t area, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.ok = true;
    in.area = area;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Off(double now, bool changing = false, std::uint16_t pending = kNoArea) {
    SectionIn in;
    in.now = now;
    in.changing = changing;
    in.pending = pending;
    return in;
}
SectionIn Ld(double now) {
    SectionIn in;
    in.now = now;
    in.loading = true;
    return in;
}

void TestSection() {
    CHECK(LinearArea(500) && LinearArea(510) && LinearArea(520) && LinearArea(600) && LinearArea(700) && LinearArea(1100) && LinearArea(1200) &&
          LinearArea(1400));
    CHECK(!LinearArea(0) && !LinearArea(100) && !LinearArea(1300) && !LinearArea(kNoArea));
    CHECK(OpenArea(0) && OpenArea(100) && OpenArea(400) && !OpenArea(500) && !OpenArea(kNoArea));
    // the game's save refusal 0x40 (0x142630260): the three flashbacks only
    CHECK(NoSaveArea(500) && NoSaveArea(510) && NoSaveArea(520) && !NoSaveArea(600) && !NoSaveArea(700) && !NoSaveArea(1100) && !NoSaveArea(200));
    {  // an announced area change in and out (the area jump: AreaChanging with the pending area, a load, the arrival)
        SectionState s;
        SectionOut o = StepSection(s, Rd(0, 100));
        CHECK(o.edge == SectionEdge::none && o.first && s.have && s.phase == kSecOpen);
        o = StepSection(s, Off(100, true, 500));  // the area unreadable during the change: the announcement still counts
        CHECK(o.edge == SectionEdge::none && s.announced == 500);
        StepSection(s, Ld(200));
        o = StepSection(s, Rd(300, 500));
        CHECK(o.edge == SectionEdge::start && o.story && o.section == 500 && o.from == 100 && o.to == 500 && !o.first);
        CHECK(s.phase == kSecIn && s.section == 500 && s.no == 1 && s.announced == kNoArea && s.prev == 100);
        o = StepSection(s, Rd(400, 500));
        CHECK(o.edge == SectionEdge::none);
        o = StepSection(s, Rd(1000, 500, true, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecLeaving);
        StepSection(s, Off(1050, true, 100));
        StepSection(s, Ld(1100));
        o = StepSection(s, Rd(1200, 100));
        CHECK(o.edge == SectionEdge::end && o.story && !o.cancelled && o.section == 500 && o.lasted_ms == 900);
        CHECK(s.phase == kSecOpen && s.section == 0);
        // a save load into a section: not announced, so not the section's (its own offer carries it)
        StepSection(s, Ld(2000));
        o = StepSection(s, Rd(2100, 510));
        CHECK(o.edge == SectionEdge::start && !o.story && o.section == 510 && s.no == 2);
        // another linear area without a load: moved
        o = StepSection(s, Rd(3000, 520));
        CHECK(o.edge == SectionEdge::moved && o.story && o.section == 520 && s.no == 3 && s.section == 520);
        // and out by a load (unannounced): an end, not followed
        StepSection(s, Ld(4000));
        o = StepSection(s, Rd(4100, 0));
        CHECK(o.edge == SectionEdge::end && !o.story && o.lasted_ms == 1100);
    }
    {  // entering: the change seen with the area still readable; it does not come within 3 s: cancelled
        SectionState s;
        StepSection(s, Rd(10, 100));
        SectionOut o = StepSection(s, Rd(20, 100, true, 500));
        CHECK(o.edge == SectionEdge::start && o.story && s.phase == kSecEntering && s.section == 500);
        o = StepSection(s, Rd(30, 100, true, 500));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40, 100));  // the change is no longer under way
        CHECK(o.edge == SectionEdge::none && s.odd_since == 40);
        o = StepSection(s, Rd(40 + kSectionSettleMs - 1, 100));
        CHECK(o.edge == SectionEdge::none && s.phase == kSecEntering);
        o = StepSection(s, Rd(40 + kSectionSettleMs, 100));
        CHECK(o.edge == SectionEdge::end && o.cancelled && !o.story && o.section == 500 && s.phase == kSecOpen);
    }
    {  // entering, then the arrival: no second edge
        SectionState s;
        StepSection(s, Rd(10, 100));
        CHECK(StepSection(s, Rd(20, 100, true, 600)).edge == SectionEdge::start);
        StepSection(s, Off(30, true, 600));
        StepSection(s, Ld(40));
        const SectionOut o = StepSection(s, Rd(50, 600));
        CHECK(o.edge == SectionEdge::none && o.area_changed && s.phase == kSecIn && s.section == 600 && s.no == 1);
    }
    {  // a leave that does not come: back in after 3 s, no edge
        SectionState s;
        StepSection(s, Rd(1, 500));
        StepSection(s, Rd(100, 500, true, 100));
        CHECK(s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs - 1, 500)).edge == SectionEdge::none && s.phase == kSecLeaving);
        CHECK(StepSection(s, Rd(200 + kSectionSettleMs, 500)).edge == SectionEdge::none && s.phase == kSecIn);
    }
    {  // the first reading in a section: a start, never story follow (the session's own load carries it)
        SectionState s;
        const SectionOut o = StepSection(s, Rd(1, 500));
        CHECK(o.edge == SectionEdge::start && o.first && !o.story && o.section == 500 && o.from == kNoArea);
    }
    {  // the pending area unreadable (its byte check): AreaChanging alone makes the load's arrival count
        SectionState s;
        StepSection(s, Rd(1, 100));
        SectionIn c = Off(10, true, kNoArea);
        c.pending_ok = false;
        StepSection(s, c);
        CHECK(s.change_seen);
        StepSection(s, Ld(20));
        const SectionOut o = StepSection(s, Rd(30, 600));
        CHECK(o.edge == SectionEdge::start && o.story && !s.change_seen);
    }
    {  // a load and the area unreadable: nothing changes
        SectionState s;
        StepSection(s, Rd(1, 100));
        CHECK(StepSection(s, Ld(10)).edge == SectionEdge::none && s.load_gap);
        CHECK(StepSection(s, Off(20)).edge == SectionEdge::none && s.load_gap && s.area == 100);
        CHECK(StepSection(s, Rd(30, 100)).edge == SectionEdge::none && !s.load_gap);
    }
    {  // AreaOf
        SectionState s;
        StepSection(s, Rd(1, 100));
        StepSection(s, Rd(10, 500));
        AreaMsg m = AreaOf(s, 0x1234, kGsWW1 | (1ull << 3));
        CHECK(m.area == 500 && m.prev == 100 && m.pending == kNoArea && m.phase == kSecIn && m.section == 500 && m.section_no == 1 && m.gs == kGsWW1);
        CHECK(AreaMsgOk(m));
        m = AreaOf(s, 100, kGsAreaChanging);
        CHECK(m.pending == 100 && AreaMsgOk(m));
        const SectionState none;
        m = AreaOf(none, kNoArea, 0);
        CHECK(m.area == kNoArea && m.phase == kSecOpen && m.section == 0 && AreaMsgOk(m));
    }
}

SectionHoldIn HoldBase() {
    SectionHoldIn in;
    in.local_guest = true;
    in.host_save = true;
    in.session = true;
    in.in_world = true;
    in.link_up = true;
    in.fresh = true;
    in.partner.area = 500;
    in.partner.prev = 100;
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    in.partner.section_no = 1;
    in.local_ok = true;
    in.local_area = 100;
    in.now = 50000;
    return in;
}

void TestSectionHold() {
    SectionHoldIn in = HoldBase();
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && std::strcmp(o.why, "held") == 0);
    in.local_area = 500;  // followed by the host's save there
    o = SectionHold(in);
    CHECK(o.what == Hold::none && std::strcmp(o.why, "this game is in the same section") == 0);
    in = HoldBase();
    in.local_ok = false;  // this game loading: still the section's
    CHECK(SectionHold(in).what == Hold::hold);
    in = HoldBase();
    in.host_save = false;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && std::strcmp(o.why, "host_save=0") == 0);
    in = HoldBase();
    in.hold_on = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "section_hold=0") == 0);
    in = HoldBase();
    in.local_guest = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "host (never held)") == 0);
    in = HoldBase();
    in.session = false;
    CHECK(SectionHold(in).what == Hold::banner);
    in = HoldBase();
    in.in_world = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "not in the world") == 0);
    in = HoldBase();
    in.held_ms = kHoldCapMs - 1;
    CHECK(SectionHold(in).what == Hold::hold);
    in.held_ms = kHoldCapMs;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    in = HoldBase();
    in.fresh = false;
    CHECK(SectionHold(in).what == Hold::none && SectionHold(in).text == SecText::none);
    in = HoldBase();
    in.link_up = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.follow_on = false;
    CHECK(SectionHold(in).what == Hold::none);
    in = HoldBase();
    in.partner.phase = kSecEntering;  // the host's change under way
    CHECK(SectionHold(in).what == Hold::hold);
    // the host back in the open world
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 100;
    o = SectionHold(in);
    CHECK(o.what == Hold::none && o.text == SecText::none);
    in.local_area = 500;  // this game still in the section: held until the host's next save
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.section == 500);
    in.host_save = false;  // host_save=0: this game's own linear areas are its own
    CHECK(SectionHold(in).what == Hold::none);
    // held through the whole section (no save inside): a 10 s countdown after its end
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.held_at_end = true;
    in.end_ms = 40000;
    in.now = 40000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == kSectionCountdownMs);
    in.now = 46000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown && o.left_ms == 4000);
    in.now = 40000 + kSectionCountdownMs - 1;
    CHECK(SectionHold(in).text == SecText::countdown);
    in.now = 40000 + kSectionCountdownMs;
    CHECK(SectionHold(in).what == Hold::none);
    in.now = 46000;
    in.held_at_end = false;
    CHECK(SectionHold(in).what == Hold::none);
    // the moments: round 38 (G33): in the open world Game Over and Knot Space are a banner only; the staff roll holds;
    // Subspace and a boss battle are a banner
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsGameOver;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomGameOver && o.section == 0);
    CHECK(std::strcmp(o.why, "the host is in the open world (a banner only: the input stays free)") == 0);
    in.partner.gs = kGsKnotSpace;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomKnotSpace);
    in.local_ok = false;  // this game's area unread (a load): still the open world's banner
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomKnotSpace);
    in.local_ok = true;
    in.partner.gs = kGsStaffRoll;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomStaffRoll);
    in.partner.gs = kGsSubspace;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in.partner.gs = kGsBossBattle;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomBoss);
    in.host_save = false;
    in.partner.gs = kGsGameOver;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).moment == kMomGameOver);
    in = HoldBase();
    in.partner.gs = kGsKnotSpace;  // a moment over a section: held (the section's rules decide where she goes)
    CHECK(SectionHold(in).text == SecText::moment && SectionHold(in).what == Hold::hold);
    in.partner.gs = kGsGameOver;
    CHECK(SectionHold(in).text == SecText::moment && SectionHold(in).what == Hold::hold && SectionHold(in).moment == kMomGameOver);
    in.local_area = 500;  // the guest in the same section: the host's Game Over there still holds her
    CHECK(SectionHold(in).text == SecText::moment && SectionHold(in).what == Hold::hold);
    in.partner.phase = kSecEntering;  // the host entering a section
    in.local_area = 100;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::moment);
    // round 38: the host in the open world, this game still in a linear area (left): the moment holds as before
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsKnotSpace;
    in.local_area = 600;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::moment && o.moment == kMomKnotSpace);
    in.held_ms = kHoldCapMs;  // the cap still applies
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    // round 38: the open world's moment never shortens the countdown hold after a section held through
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsKnotSpace;
    in.held_at_end = true;
    in.end_ms = 45000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown);
    // round 38: another open region with the follow on: the region's banner, never held
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 200;
    in.partner.gs = kGsGameOver;
    in.follow = FollowStage::running;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::region);
    CHECK(!MomentHoldsIn(kMomGameOver, false) && !MomentHoldsIn(kMomKnotSpace, false) && MomentHoldsIn(kMomStaffRoll, false));
    CHECK(MomentHoldsIn(kMomGameOver, true) && MomentHoldsIn(kMomKnotSpace, true) && !MomentHoldsIn(kMomBoss, true) && !MomentHoldsIn(kMomNone, true));
    // review fix: a moment that does not hold never releases a section, left or countdown hold
    in = HoldBase();
    in.partner.gs = kGsBossBattle;  // Cliff inside WW1, the guest not there yet
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.section == 500 && o.moment == kMomBoss);
    in.partner.gs = kGsSubspace | kGsStaySubspace;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::in_section);
    in.local_area = 500;  // the guest is there: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomSubspace && std::strcmp(o.why, "a banner only") == 0);
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.gs = kGsBossBattle;
    in.local_area = 500;  // left: the guest still in the section
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::left && o.moment == kMomBoss);
    in.local_area = 100;
    in.held_at_end = true;  // the countdown
    in.end_ms = 45000;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::countdown);
    in.held_at_end = false;  // nothing else: the boss banner
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.section == 0);
    in.host_save = false;  // host_save=0, the host in a section: the section banner, not the moment's
    in.partner.phase = kSecIn;
    in.partner.section = 500;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section);
    CHECK(MomentOf(kGsGameOver | kGsKnotSpace) == kMomGameOver && MomentOf(kGsKnotSpace | kGsStaffRoll) == kMomKnotSpace);
    CHECK(MomentOf(kGsStaySubspace) == kMomSubspace && MomentOf(kGsBossBattle | kGsSubspace) == kMomSubspace);
    CHECK(MomentOf(kGsWW1 | kGsNight | kGsAreaChanging) == kMomNone);
    CHECK(MomentHolds(kMomGameOver) && MomentHolds(kMomStaffRoll) && !MomentHolds(kMomSubspace) && !MomentHolds(kMomBoss));
    // round 35: the boss battle's banner is dropped only while the guest is in the same synced fight; no other moment is
    CHECK(MomentBannerShows(kMomBoss, false) && !MomentBannerShows(kMomBoss, true));
    CHECK(MomentBannerShows(kMomGameOver, true) && MomentBannerShows(kMomSubspace, true) && MomentBannerShows(kMomKnotSpace, true));
    CHECK(!MomentBannerShows(kMomNone, false));
}

void TestSectionText() {
    char b[200];
    SectionHoldOut o;
    o.what = Hold::hold;
    o.text = SecText::in_section;
    o.section = 500;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in a flashback (WW1): you follow them in") == 0);   // no save there: the area change
    o.section = 600;
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice is in the Beach: you join at their next save there") == 0);
    o.section = 500;
    o.what = Hold::banner;
    SectionText(nullptr, o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in a flashback (WW1)") == 0);
    o.section = 600;
    SectionText("", o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in the Beach") == 0);
    o.section = 1200;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in a nightmare") == 0);
    o.section = 700;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Frange (the firing range)") == 0);
    o.what = Hold::hold;
    o.text = SecText::left;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you follow at their next save") == 0);
    o.text = SecText::countdown;
    o.left_ms = 5500;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 6 s") == 0);
    o.left_ms = 10000;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you go on in 10 s") == 0);
    o.text = SecText::moment;
    o.moment = kMomGameOver;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo's game is over: you wait for the retry") == 0);
    o.moment = kMomStaffRoll;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo watches the staff roll: you wait until it ends") == 0);
    o.what = Hold::banner;
    o.moment = kMomSubspace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Subspace") == 0);
    o.moment = kMomKnotSpace;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in Knot Space") == 0);
    o.text = SecText::none;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(b[0] == 0);
    CHECK(std::strcmp(SectionName(510), "WW2") == 0 && std::strcmp(SectionName(1400), "nightmare 4") == 0 && std::strcmp(SectionName(100), "?") == 0);
    // round 33 S2: this game follows by its own area change
    o = SectionHoldOut{};
    o.what = Hold::banner;
    o.text = SecText::in_section;
    o.section = 600;
    o.follow = true;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in the Beach: you follow them in") == 0);
    o.what = Hold::hold;  // held while the follow waits: the same text
    o.section = 1100;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in a nightmare: you follow them in") == 0);
    o.text = SecText::left;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is back in the open world: you follow them out") == 0);
    o.what = Hold::banner;
    o.text = SecText::region;
    o.region = 100;
    SectionText("Bo", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Bo is in the East: you follow them there") == 0);
    o.region = 0;
    SectionText(nullptr, o, b, sizeof(b));
    CHECK(std::strcmp(b, "The host is in another region: you follow them there") == 0);
    CHECK(std::strcmp(AreaLabel(600), "the Beach") == 0 && std::strcmp(AreaLabel(200), "Central") == 0 && std::strcmp(AreaLabel(400), "West") == 0 &&
          std::strcmp(AreaLabel(7), "?") == 0);
}

// ---------------------------------------------------------------- round 33 S2: the guest follows the host's area
FollowIn FollowBase(std::uint16_t host_area, std::uint16_t local_area, double now) {
    FollowIn in;
    in.on = true;
    in.fresh = true;
    in.host.area = host_area;
    in.host.prev = 200;
    in.host.phase = LinearArea(host_area) ? kSecIn : kSecOpen;
    in.host.section = LinearArea(host_area) ? host_area : 0;
    in.host.section_no = 1;
    in.local_ok = true;
    in.local_area = local_area;
    in.now = now;
    return in;
}

void TestFollowDecide() {
    // the host into the Beach: 2 s to settle, then follow
    FollowState s;
    FollowOut o = FollowDecide(s, FollowBase(200, 200, 1000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::off && std::strcmp(o.why, "the same area") == 0);
    o = FollowDecide(s, FollowBase(600, 200, 100000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling && o.target == 600);
    o = FollowDecide(s, FollowBase(600, 200, 101999));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling);
    o = FollowDecide(s, FollowBase(600, 200, 102000));
    CHECK(o.act == FollowAct::follow && o.stage == FollowStage::running && o.target == 600);
    // refused (the world gate): waiting, again after 3 s
    FollowRefused(s, 102000);
    o = FollowDecide(s, FollowBase(600, 200, 104000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::waiting);
    o = FollowDecide(s, FollowBase(600, 200, 105000));
    CHECK(o.act == FollowAct::follow);
    // review fix: refused for this game's own Sam (on a bike, a menu): waiting_local (never held), again after 3 s
    FollowRefused(s, 105000, true);
    o = FollowDecide(s, FollowBase(600, 200, 107000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::waiting_local && RefusedStage(true) == FollowStage::waiting_local);
    o = FollowDecide(s, FollowBase(600, 200, 108000));
    CHECK(o.act == FollowAct::follow);
    FollowRequested(s, 105000, 600);
    CHECK(s.awaiting && s.first_ms == 100000);
    // the change runs: running, nothing new
    FollowIn in = FollowBase(600, 200, 106000);
    in.running = true;
    o = FollowDecide(s, in);
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::running && o.target == 600);
    in.local_ok = false;  // loading
    in.now = 110000;
    CHECK(FollowDecide(s, in).stage == FollowStage::running);
    // round 34: the area reads the target during the load and the Accept wait: not landed until this game is out of it
    in = FollowBase(600, 600, 111000);
    in.on = false;  // coop::WorldReady is not "the load is over" (run 211912: true 6.5 s before the Accept)
    in.running = true;
    in.local_loading = true;
    o = FollowDecide(s, in);
    CHECK(!o.landed && s.awaiting && o.stage == FollowStage::running);
    // landed: the line once, then the same area
    in = FollowBase(600, 600, 114000);
    o = FollowDecide(s, in);
    CHECK(o.landed && o.landed_after_ms == 14000 && o.act == FollowAct::none && o.stage == FollowStage::off);
    CHECK(!FollowDecide(s, in).landed);
    // the host moves on at once (600 -> 1100, a "moved"): no new request within 10 s of this game's landing
    o = FollowDecide(s, FollowBase(1100, 600, 115000));
    CHECK(o.stage == FollowStage::settling);
    o = FollowDecide(s, FollowBase(1100, 600, 120000));
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::settling && std::strcmp(o.why, "this game's area changed less than 10 s ago") == 0);
    o = FollowDecide(s, FollowBase(1100, 600, 124000));
    CHECK(o.act == FollowAct::follow && o.target == 1100);
    // the host's change under way: settling (the 2 s start again after it)
    s = FollowState{};
    in = FollowBase(500, 200, 1000);
    in.host.gs = kGsAreaChanging;
    o = FollowDecide(s, in);
    CHECK(o.stage == FollowStage::settling && std::strcmp(o.why, "the host's area change is under way") == 0);
    in = FollowBase(200, 200, 1000);
    in.host.phase = kSecEntering;
    in.host.section = 500;
    in.host.pending = 500;
    o = FollowDecide(s, in);  // entering from this game's area: the follow from the start (a banner, no hold)
    CHECK(o.stage == FollowStage::settling && o.target == 500 && o.act == FollowAct::none);
    in.local_area = 100;
    CHECK(FollowDecide(s, in).stage == FollowStage::settling);
    in.local_area = 500;  // the host comes to this game's area: nothing
    o = FollowDecide(s, in);
    CHECK(o.stage == FollowStage::off && std::strcmp(o.why, "the host comes to this game's area") == 0);
    in = FollowBase(200, 200, 1000);  // entering the Beach with section_follow_area=0: not followed (the old hold)
    in.host.phase = kSecEntering;
    in.host.section = 600;
    in.host.pending = 600;
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    // back out to the open world, and an open region crossing
    s = FollowState{};
    FollowDecide(s, FollowBase(200, 500, 0));
    CHECK(FollowDecide(s, FollowBase(200, 500, 20000)).act == FollowAct::follow);
    s = FollowState{};
    FollowDecide(s, FollowBase(100, 200, 0));
    o = FollowDecide(s, FollowBase(100, 200, 20000));
    CHECK(o.act == FollowAct::follow && o.target == 100);
    // a host save on its way to this game: wait (logged), running (not held)
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.incoming = true;
    o = FollowDecide(s, in);
    CHECK(o.act == FollowAct::wait && o.stage == FollowStage::running);
    // off: no session world, no AREA, the stub, unknown areas
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.on = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(600, 200, 0);
    in.fresh = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(300, 200, 0);
    CHECK(FollowDecide(s, in).stage == FollowStage::off && std::strcmp(FollowDecide(s, in).why, "not an area this game can follow to") == 0);
    in = FollowBase(kNoArea, 200, 0);
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(600, 200, 0);
    in.local_ok = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    // section_follow_area=0: the flashbacks only (in, and out to the open world)
    s = FollowState{};
    in = FollowBase(600, 200, 0);
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off && std::strcmp(FollowDecide(s, in).why, "section_follow_area=0: the flashbacks only") == 0);
    in = FollowBase(100, 200, 0);
    in.all = false;
    CHECK(FollowDecide(s, in).stage == FollowStage::off);
    in = FollowBase(500, 200, 0);
    in.all = false;
    FollowDecide(s, in);
    in.now = 3000;
    CHECK(FollowDecide(s, in).act == FollowAct::follow);
    s = FollowState{};
    in = FollowBase(200, 510, 0);
    in.all = false;
    FollowDecide(s, in);
    in.now = 3000;
    CHECK(FollowDecide(s, in).act == FollowAct::follow);
    CHECK(FollowableArea(0) && FollowableArea(400) && FollowableArea(1400) && !FollowableArea(300) && !FollowableArea(1300));
    CHECK(std::strcmp(FollowStageName(FollowStage::waiting), "waiting") == 0);
    CHECK(std::strcmp(FollowStageName(FollowStage::waiting_local), "waiting for this game's Sam") == 0);
}

// ---------------------------------------------------------------- round 34: the section intro link
// Run 20261128-212618 on the guest's clock (ms): the host's AREA said in at 37282 (its CUT began 37266), her load was over and
// her intro began at 45157; the host's SKIP reached her at 42063, during her load.
IntroIn IntroBase() {
    IntroIn in;
    in.local_guest = true;
    in.host_save = true;
    in.host_section = 500;
    in.host_in_ms = 37282;
    in.host_cut_ms = 37266;
    in.local_area = 500;
    in.local_in_ms = 45157;
    in.local_cut_ms = 45157;
    return in;
}
IntroTrackIn TrackIn(double now, std::uint16_t host_area, std::uint8_t phase, std::uint32_t no, std::uint16_t local, bool loading) {
    IntroTrackIn in;
    in.now = now;
    in.fresh = true;
    in.host.area = host_area;
    in.host.phase = phase;
    in.host.section = phase == kSecOpen ? 0 : 500;
    in.host.section_no = no;
    in.local_ok = true;
    in.local_area = local;
    in.local_loading = loading;
    return in;
}

void TestSectionIntro() {
    // the anchors
    IntroTrack t;
    IntroTrackOut o = StepIntroTrack(t, TrackIn(30000, 100, kSecOpen, 0, 100, false));
    CHECK(!o.host_in && !t.live_no);
    o = StepIntroTrack(t, TrackIn(37282, 500, kSecIn, 1, 100, false));  // the host's start, seen live
    CHECK(o.host_in && t.live_no == 1 && t.section == 500 && t.host_in_ms == 37282 && t.moved && t.local_in_ms == 0);
    o = StepIntroTrack(t, TrackIn(39735, 500, kSecIn, 1, 500, true));  // her area reads 500 in the load
    CHECK(!o.local_in && t.local_in_ms == 0 && t.host_in_ms == 37282);
    o = StepIntroTrack(t, TrackIn(44016, 500, kSecIn, 1, 500, true));  // the Accept wait (Setup)
    CHECK(!o.local_in);
    o = StepIntroTrack(t, TrackIn(45157, 500, kSecIn, 1, 500, false));  // out of the load
    CHECK(o.local_in && t.local_in_ms == 45157);
    o = StepIntroTrack(t, TrackIn(46000, 500, kSecIn, 1, 500, true));  // a later load blip: the anchor stays
    o = StepIntroTrack(t, TrackIn(47000, 500, kSecIn, 1, 500, false));
    CHECK(!o.local_in && t.local_in_ms == 45157);
    IntroTrackIn st = TrackIn(48000, 500, kSecIn, 1, 500, false);  // a stale AREA: nothing changes
    st.fresh = false;
    StepIntroTrack(t, st);
    CHECK(!t.seen && t.live_no == 1 && t.local_in_ms == 45157);
    o = StepIntroTrack(t, TrackIn(60000, 100, kSecOpen, 0, 500, false));  // the host left: reset
    CHECK(!t.live_no && t.host_in_ms == 0 && t.local_in_ms == 0);
    // entering first, then in: the start at entering, host_in at kSecIn
    o = StepIntroTrack(t, TrackIn(70000, 100, kSecEntering, 2, 100, false));
    CHECK(t.live_no == 2 && t.host_in_ms == 0 && !o.host_in);
    o = StepIntroTrack(t, TrackIn(75000, 500, kSecIn, 2, 100, false));
    CHECK(o.host_in && t.host_in_ms == 75000);
    // the first AREA after a stale gap (a link that came up mid-section): not seen live, no anchors
    IntroTrack t2;
    o = StepIntroTrack(t2, TrackIn(1000, 500, kSecIn, 3, 100, false));
    CHECK(!t2.live_no && !o.host_in);
    o = StepIntroTrack(t2, TrackIn(2000, 500, kSecIn, 3, 100, false));
    CHECK(!t2.live_no);
    // already in the section at its start (no load nor another area since): no arrival
    IntroTrack t3;
    StepIntroTrack(t3, TrackIn(1000, 100, kSecOpen, 0, 500, false));
    StepIntroTrack(t3, TrackIn(2000, 500, kSecIn, 1, 500, false));
    o = StepIntroTrack(t3, TrackIn(3000, 500, kSecIn, 1, 500, false));
    CHECK(t3.live_no == 1 && !t3.moved && t3.local_in_ms == 0 && !o.local_in);

    // IntroLinked
    IntroIn in = IntroBase();
    CHECK(HostIntro(in) && IntroLinked(in));
    in.host_guid[0] = 0xD2;  // the host's GUID seen later (d28a86f5...), hers zero
    CHECK(IntroLinked(in));
    in.local_guid[0] = 0xD3;  // both non-zero, different
    CHECK(!IntroLinked(in));
    in.local_guid[0] = 0xD2;  // both non-zero, equal
    CHECK(IntroLinked(in));
    in = IntroBase();
    in.local_guid[0] = 0xD2;  // review fix: the host's GUID 0, hers bound (a story cutscene at her arrival): not the copy
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_guest = false;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.host_save = false;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_area = 100;
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.host_section = 100;  // the open world
    CHECK(!IntroLinked(in) && !HostIntro(in));
    in = IntroBase();
    in.host_in_ms = 20000;  // the host's cutscene 17 s into its section: a mid-section scene
    CHECK(!HostIntro(in) && !IntroLinked(in));
    in = IntroBase();
    in.local_in_ms = 30000;  // her cutscene 15 s after her arrival
    CHECK(!IntroLinked(in));
    in = IntroBase();
    in.local_in_ms = 0;  // her arrival not seen
    CHECK(!IntroLinked(in));
    CHECK(NearArrival(1016, 1000) && NearArrival(4000, 1000) && !NearArrival(4001, 1000) && NearArrival(1000, 11000) &&
          !NearArrival(1000, 11001) && !NearArrival(0, 1000) && !NearArrival(1000, 0));
    in = IntroBase();
    in.local_cut_ms = in.host_cut_ms + 60001;
    in.local_in_ms = in.local_cut_ms;
    CHECK(!IntroLinked(in));
    in.local_cut_ms = in.host_cut_ms + 60000;
    in.local_in_ms = in.local_cut_ms;
    CHECK(IntroLinked(in));
    in = IntroBase();  // run 211912: 13.9 s apart, her intro 1.1 s after her load's end
    in.local_in_ms = in.host_cut_ms + 12800;
    in.local_cut_ms = in.host_cut_ms + 13900;
    CHECK(IntroLinked(in));

    // IntroSkipKeep at the SKIP (rx 42063: her load runs, no arrival, no cutscene)
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    Decision d = IntroSkipKeep(in, true, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's arrival is not seen yet") == 0);
    in.local_area = 100;
    CHECK(IntroSkipKeep(in, true, 1, 1).act);
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "this game does not follow into the section") == 0);
    in.local_area = 500;
    CHECK(IntroSkipKeep(in, false, 1, 1).act);  // in the section (her load): no follow needed
    CHECK(!IntroSkipKeep(in, true, 2, 1).act);
    in.host_section = 100;
    d = IntroSkipKeep(in, true, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "not the host's section intro") == 0);
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    in.local_guest = false;
    CHECK(!IntroSkipKeep(in, true, 1, 1).act);
    in.local_guest = true;
    in.host_save = false;
    CHECK(!IntroSkipKeep(in, true, 1, 1).act);
    // her copy already plays (the host skipped after her intro began)
    in = IntroBase();
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's copy plays") == 0);
    in.local_cut_ms = 60000;  // a cutscene 15 s after her arrival: another one
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(!d.act && std::strcmp(d.why, "this game plays another cutscene") == 0);
    in = IntroBase();  // review fix (b): her cutscene began before her arrival's tick: kept, never dropped on that race
    in.local_in_ms = 0;
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act);
    in = IntroBase();  // arrived, no cutscene yet
    in.local_cut_ms = 0;
    d = IntroSkipKeep(in, false, 1, 1);
    CHECK(d.act && std::strcmp(d.why, "this game's copy has not begun") == 0);

    // IntroSkipDue (kept at 42063)
    const char* why = "";
    in = IntroBase();
    in.local_in_ms = 0;
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 45000, &why) == KeptSkip::wait && std::strcmp(why, "this game's arrival is not seen yet") == 0);
    in.local_cut_ms = 45157;  // the cutscene's tick before the arrival's: waits (review fix b)
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait);
    in = IntroBase();
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait && std::strcmp(why, "this game's copy has not begun") == 0);
    in = IntroBase();
    CHECK(IntroSkipDue(in, 42063, 45157, &why) == KeptSkip::wait && std::strcmp(why, "3 s into the copy") == 0);
    CHECK(IntroSkipDue(in, 42063, 48156, &why) == KeptSkip::wait);
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::run && std::strcmp(why, "the host's section intro") == 0);
    // review fix: a copy that began but had not reached 3 s when the 60 s ran out is not "no copy"
    CHECK(IntroSkipDue(in, 42063, 102064, &why) == KeptSkip::drop &&
          std::strcmp(why, "60 s passed before it could run (this game's cutscene had begun)") == 0);
    in.local_cut_ms = 0;
    CHECK(IntroSkipDue(in, 42063, 102064, &why) == KeptSkip::drop && std::strcmp(why, "no copy began within 60 s") == 0);
    in = IntroBase();
    in.local_guid[0] = 0xD2;  // review fix: the kept host GUID 0, a bound cutscene here: dropped
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::drop && std::strcmp(why, "this game's cutscene is not the host's intro") == 0);
    in = IntroBase();
    in.local_area = 510;  // she is somewhere else when her cutscene plays
    CHECK(IntroSkipDue(in, 42063, 48157, &why) == KeptSkip::drop && std::strcmp(why, "this game's cutscene is not the host's intro") == 0);
    in = IntroBase();
    in.local_cut_ms = 41000;  // a cutscene from before her arrival (3 s lead passed)
    CHECK(IntroSkipDue(in, 42063, 46000, &why) == KeptSkip::drop);
    CHECK(std::strcmp(KeptSkipName(KeptSkip::run), "run") == 0 && std::strcmp(KeptSkipName(KeptSkip::drop), "drop") == 0);

    // unchanged: the linked guest's own skip is refused
    const Decision m = MaySkip(GuestSkip::solo, true, true, true);
    CHECK(!m.act && std::strcmp(m.why, "linked to the host's cutscene") == 0);
}

void TestFollowPose() {
    FollowPoseIn in;
    in.host_ok = true;
    in.host_age_ms = 200;
    in.host_in_area = true;
    in.arrival_ok = true;
    CHECK(ChooseFollowPose(in) == FollowPose::host);
    in.host_age_ms = kFollowPoseMaxMs + 1;  // stale
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.host_age_ms = 200;
    in.host_in_area = false;  // the old area's pose
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.host_in_area = true;
    in.host_riding = true;  // a seat is no floor: round 41 (G58) beside his vehicle instead of waiting
    CHECK(ChooseFollowPose(in) == FollowPose::vehicle);
    in.host_age_ms = kFollowPoseMaxMs + 1;  // a stale riding pose: the arrival point
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.arrival_ok = false;
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    in.origin_ok = true;
    CHECK(ChooseFollowPose(in) == FollowPose::origin);
    in = FollowPoseIn{};
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    CHECK(std::strcmp(FollowPoseText(FollowPose::host), "at the host's position") == 0 && std::strcmp(FollowPoseText(FollowPose::arrival), "at the arrival point") == 0);
    CHECK(!HostPoseInArea(5000, 0) && !HostPoseInArea(5499, 5000) && HostPoseInArea(5500, 5000));
    // the transform: 1 m behind (the forward row), 1 m up, the host's yaw
    const double pos[3] = {10, 20, 30};
    double out[3];
    float rot[9];
    FollowTransform(pos, 0.0f, out, rot);
    CHECK(std::fabs(out[0] - 10) < 1e-9 && std::fabs(out[1] - 19) < 1e-9 && std::fabs(out[2] - 31) < 1e-9);
    CHECK(rot[0] == 1.0f && rot[1] == 0.0f && rot[3] == -0.0f && rot[4] == 1.0f && rot[8] == 1.0f);
    const float yaw36 = 0.6283185f;  // 36 degrees: story_rules' kYaw36 rows
    FollowTransform(pos, yaw36, out, rot);
    CHECK(std::fabs(rot[0] - 0.809017f) < 1e-5f && std::fabs(rot[1] - 0.587785f) < 1e-5f && std::fabs(rot[3] + 0.587785f) < 1e-5f &&
          std::fabs(rot[4] - 0.809017f) < 1e-5f && rot[2] == 0.0f && rot[5] == 0.0f);
    CHECK(std::fabs(out[0] - (10 + 0.587785)) < 1e-5 && std::fabs(out[1] - (20 - 0.809017)) < 1e-5);
    const float rows[3][3] = {{rot[0], rot[1], rot[2]}, {rot[3], rot[4], rot[5]}, {rot[6], rot[7], rot[8]}};
    CHECK(std::fabs(YawOfRows(rows) - yaw36) < 1e-5f);
}

// Round 41 (M7 G58): the vehicle landing, the facility / host_last / default poses, the arrival snap, Frange not followed.
void TestArrivalPoints() {
    // the order: host, vehicle, facility, arrival, host_last, origin, facility_default, none
    FollowPoseIn in;
    in.host_ok = true, in.host_in_area = true, in.host_age_ms = 300;
    in.facility_ok = in.facility_default_ok = in.origin_ok = true;
    CHECK(ChooseFollowPose(in) == FollowPose::host);
    in.host_riding = true;
    CHECK(ChooseFollowPose(in) == FollowPose::vehicle);
    in.host_age_ms = 5000;  // stale, riding or not: the facility nearest his last pose
    CHECK(ChooseFollowPose(in) == FollowPose::facility);
    in.host_riding = false;
    CHECK(ChooseFollowPose(in) == FollowPose::facility);
    in.host_in_area = false;  // his pose is the old area's: no facility near it; the way back, then the default
    CHECK(ChooseFollowPose(in) == FollowPose::origin);
    in.origin_ok = false;
    CHECK(ChooseFollowPose(in) == FollowPose::facility_default);
    in.facility_default_ok = false;
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    // a linear area (a nightmare: no arrival point, no facility): his last on-foot pose there, under 5 min
    in = FollowPoseIn{};
    in.host_ok = true, in.host_in_area = true, in.host_age_ms = 20000, in.linear = true;
    CHECK(ChooseFollowPose(in) == FollowPose::host_last);
    in.host_age_ms = kFollowLastMaxMs + 1;
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    in.host_age_ms = 20000, in.host_riding = true;  // a stale seat: no floor
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    in.host_riding = false, in.host_in_area = false;
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    in.host_in_area = true, in.arrival_ok = true;  // an arrival point wins over his stale pose
    CHECK(ChooseFollowPose(in) == FollowPose::arrival);
    in.host_age_ms = 200;  // fresh: his own position
    CHECK(ChooseFollowPose(in) == FollowPose::host);
    in.linear = false, in.arrival_ok = false, in.host_age_ms = 20000;  // an open region without a facility: never host_last
    CHECK(ChooseFollowPose(in) == FollowPose::none);
    CHECK(std::strcmp(FollowPoseText(FollowPose::vehicle), "beside the host's vehicle") == 0 &&
          std::strcmp(FollowPoseText(FollowPose::facility), "at the facility nearest the host") == 0 &&
          std::strcmp(FollowPoseText(FollowPose::host_last), "at the host's last position") == 0 &&
          std::strcmp(FollowPoseText(FollowPose::facility_default), "at the region's default facility") == 0);
    CHECK(ArrivalSnapAfter(FollowPose::vehicle) && ArrivalSnapAfter(FollowPose::facility) && ArrivalSnapAfter(FollowPose::facility_default) &&
          ArrivalSnapAfter(FollowPose::host_last) && !ArrivalSnapAfter(FollowPose::host) && !ArrivalSnapAfter(FollowPose::arrival) &&
          !ArrivalSnapAfter(FollowPose::origin) && !ArrivalSnapAfter(FollowPose::none));
    // beside the vehicle: 3 m to his left (the right row's negative), 1 m up, his yaw
    const double pos[3] = {10, 20, 30};
    double out[3];
    float rot[9];
    VehicleSideTransform(pos, 0.0f, out, rot);
    CHECK(std::fabs(out[0] - 7) < 1e-9 && std::fabs(out[1] - 20) < 1e-9 && std::fabs(out[2] - 31) < 1e-9);
    CHECK(rot[0] == 1.0f && rot[4] == 1.0f && rot[8] == 1.0f);
    VehicleSideTransform(pos, 1.5707963f, out, rot);  // facing -x (right row +y): his left is -y
    CHECK(std::fabs(out[0] - 10) < 1e-5 && std::fabs(out[1] - 17) < 1e-5);
    const double d = std::sqrt((out[0] - pos[0]) * (out[0] - pos[0]) + (out[1] - pos[1]) * (out[1] - pos[1]));
    CHECK(std::fabs(d - kVehicleSideM) < 1e-6);
    BesideHost(pos, 0.0f, true, out);  // the snap: no lift
    CHECK(std::fabs(out[0] - 7) < 1e-9 && std::fabs(out[2] - 30) < 1e-9);
    BesideHost(pos, 0.0f, false, out);  // on foot: 1 m behind
    CHECK(std::fabs(out[0] - 10) < 1e-9 && std::fabs(out[1] - 19) < 1e-9 && std::fabs(out[2] - 30) < 1e-9);
    // r16 (B1, follow_tp_beside): SideOfHost is 1.5 m to his right, perpendicular to his facing, never behind him
    for (float yaw : {0.0f, 0.7f, 1.5707963f, 3.0f, -2.2f}) {
        SideOfHost(pos, yaw, false, out);
        const double dx = out[0] - pos[0], dy = out[1] - pos[1];
        CHECK(std::fabs(std::sqrt(dx * dx + dy * dy) - kSideM) < 1e-6);
        const double fwd = dx * -std::sin(static_cast<double>(yaw)) + dy * std::cos(static_cast<double>(yaw));  // along his forward row
        CHECK(std::fabs(fwd) < 1e-6);  // perpendicular: neither behind nor ahead
        CHECK(std::fabs(out[2] - 30) < 1e-9);
        const double ang = SideAngleDeg(pos, yaw, out);
        CHECK(ang > 89.9 && ang < 90.1);
        double behind[3];
        BesideHost(pos, yaw, false, behind);
        CHECK(SideAngleDeg(pos, yaw, behind) > 179.0);  // BesideHost on foot is behind him (why the side rule exists)
    }
    SideOfHost(pos, 0.0f, false, out);  // yaw 0: right row +x
    CHECK(std::fabs(out[0] - 11.5) < 1e-9 && std::fabs(out[1] - 20) < 1e-9);
    SideOfHost(pos, 0.0f, true, out);  // riding: the vehicle side, no lift
    CHECK(std::fabs(out[0] - 7) < 1e-9 && std::fabs(out[1] - 20) < 1e-9 && std::fabs(out[2] - 30) < 1e-9);
    CHECK(SideAngleDeg(pos, 0.0f, pos) < 0);
    // r16 fixer: the area follow's on-foot landing and the arrival snap at his side with follow_tp_beside=1
    for (float yaw : {0.0f, 1.1f, -2.6f}) {
        double fp[3];
        float fr[9];
        FollowSideTransform(pos, yaw, fp, fr);
        double side[3];
        SideOfHost(pos, yaw, false, side);
        CHECK(std::fabs(fp[0] - side[0]) < 1e-9 && std::fabs(fp[1] - side[1]) < 1e-9 && std::fabs(fp[2] - (30 + kFollowLiftM)) < 1e-9);
        const double ang = SideAngleDeg(pos, yaw, fp);
        CHECK(ang > 89.9 && ang < 90.1);
        double tp[3];
        float tr[9];
        FollowTransform(pos, yaw, tp, tr);
        for (int i = 0; i < 9; ++i) CHECK(fr[i] == tr[i]);  // turned his way, as before
        double a1[3], a0[3];
        ArrivalPlace(pos, yaw, false, true, a1);
        ArrivalPlace(pos, yaw, false, false, a0);
        CHECK(std::fabs(a1[0] - side[0]) < 1e-9 && std::fabs(a1[1] - side[1]) < 1e-9);
        CHECK(SideAngleDeg(pos, yaw, a0) > 179.0);  // the key off: 1 m behind him, as before
    }
    {
        double a[3], b[3];
        ArrivalPlace(pos, 0.0f, true, true, a);  // riding: beside his vehicle either way
        BesideHost(pos, 0.0f, true, b);
        CHECK(std::fabs(a[0] - b[0]) < 1e-9 && std::fabs(a[1] - b[1]) < 1e-9);
    }
    // the ground: under it by more than 0.5 m, or hanging more than 3 m over it
    CHECK(!GroundOff(100, 100) && !GroundOff(100, 100.5) && GroundOff(100, 100.6) && !GroundOff(100, 97) && GroundOff(100, 96.9));
    // the arrival snap
    ArrivalSnapIn a;
    const char* why = nullptr;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::none);
    a.armed = true, a.landed_ms = 10000, a.now = 11000, a.can = true;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::wait && std::strcmp(why, "the spawn settles") == 0);
    a.now = 11500;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::wait && std::strcmp(why, "no fresh host position in her area yet") == 0);
    a.can = false, a.host_fresh = true, a.gap_m = 45;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::wait && std::strcmp(why, "she cannot be placed now") == 0);
    a.can = true;  // he drove on: beside him again
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::to_host);
    a.ground_off = true;  // the host first when he is far (his pose has its own ground)
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::to_host);
    a.gap_m = 20;  // within 20 m: the ground once
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::ground);
    a.ground_fixed = true;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::done && std::strcmp(why, "within 20 m of the host") == 0);
    {  // after one to_host placement: done, even when he drove on more than 20 m again (no chase every second)
        ArrivalSnapIn b = a;
        b.gap_m = 80, b.placed_host = true;
        CHECK(ArrivalSnapDecide(b, &why) == ArrivalSnap::done && std::strcmp(why, "placed beside the host once already") == 0);
        b.can = false;  // also while she cannot be placed
        CHECK(ArrivalSnapDecide(b, &why) == ArrivalSnap::done);
    }
    a.host_fresh = false, a.gap_m = -1;  // the facility: no fresh pose of his: wait, until the window is over
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::wait);
    a.now = 10000 + kArrivalSnapMs + 1;
    CHECK(ArrivalSnapDecide(a, &why) == ArrivalSnap::done && std::strstr(why, "60 s"));
    CHECK(std::strcmp(ArrivalSnapName(ArrivalSnap::to_host), "to the host") == 0 && std::strcmp(ArrivalSnapName(ArrivalSnap::ground), "to the ground") == 0);
    // Frange (frange_follow=0, the default): never followed, never settling, a banner only ("you stay here")
    FollowState s;
    FollowIn fi = FollowBase(700, 200, 100000);
    FollowOut o = FollowDecide(s, fi);
    CHECK(o.act == FollowAct::none && o.stage == FollowStage::off && o.not_followed && o.target == 700 && std::strstr(o.why, "frange_follow=0"));
    fi.now = 200000;
    o = FollowDecide(s, fi);
    CHECK(o.act == FollowAct::none && o.not_followed);
    fi.host.area = 200, fi.host.pending = 700, fi.host.gs = kGsAreaChanging, fi.host.phase = kSecEntering, fi.host.section = 700;  // his change under way
    o = FollowDecide(s, fi);
    CHECK(o.stage != FollowStage::settling && o.act == FollowAct::none);
    fi = FollowBase(700, 200, 300000);
    fi.frange = true;  // frange_follow=1: followed as any section
    FollowState s2;
    CHECK(FollowDecide(s2, fi).stage == FollowStage::settling);
    fi.now = 302000;
    CHECK(FollowDecide(s2, fi).act == FollowAct::follow && !FollowDecide(s2, fi).not_followed);
    // the nightmares and the open regions are not touched by frange_follow
    FollowState s3;
    fi = FollowBase(1100, 200, 400000);
    CHECK(FollowDecide(s3, fi).stage == FollowStage::settling && !FollowDecide(s3, fi).not_followed);
    // the hold: Frange not followed is a banner only, "you stay here"
    SectionHoldIn h = HoldBase();
    h.partner.area = 700, h.partner.section = 700, h.local_area = 200;
    SectionHoldOut ho = SectionHold(h);
    CHECK(ho.what == Hold::hold);  // without frange_stay: the round 32 hold
    h.frange_stay = true;
    ho = SectionHold(h);
    CHECK(ho.what == Hold::banner && ho.text == SecText::in_section && ho.stay && !ho.follow && ho.section == 700);
    char t[200];
    SectionText("Sam", ho, t, sizeof(t));
    CHECK(std::strcmp(t, "Sam is in Frange (the firing range): you stay here") == 0);
    h.local_area = 700;  // she is there anyway (his save): free
    CHECK(SectionHold(h).what == Hold::none);
    h.local_area = 200, h.partner.area = 600, h.partner.section = 600;  // another section: unchanged
    CHECK(!SectionHold(h).stay && SectionHold(h).what == Hold::hold);
    h.partner.gs = kGsGameOver, h.partner.area = 700, h.partner.section = 700;  // his Game Over in Frange still holds (a linear section)
    CHECK(SectionHold(h).text == SecText::moment);
}

void TestSectionHoldFollow() {
    // the host in the Beach, this game follows: a banner while it runs, held only while it waits
    SectionHoldIn in = HoldBase();
    in.partner.area = 600;
    in.partner.section = 600;
    in.follow = FollowStage::running;
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && o.follow && o.section == 600 && std::strcmp(o.why, "the follow runs") == 0);
    in.follow = FollowStage::settling;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).follow);
    in.follow = FollowStage::waiting;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.follow && std::strcmp(o.why, "held") == 0);
    in.held_ms = kHoldCapMs;  // the 10 min cap stays
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "the 10 min cap") == 0);
    in.held_ms = 0;
    in.hold_on = false;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "section_hold=0") == 0);
    // review fix: the guest on a bike (the follow refused for its own Sam): a banner only, its input free to get off
    in.hold_on = true;
    in.follow = FollowStage::waiting_local;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::in_section && o.follow && std::strncmp(o.why, "the follow waits for this game's Sam", 36) == 0);
    in = HoldBase();
    in.partner.area = 600;
    in.partner.section = 600;
    in.follow = FollowStage::off;  // no follow: the round 32 hold
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && !o.follow);
    in.local_area = 600;  // there
    in.follow = FollowStage::running;
    CHECK(SectionHold(in).what == Hold::none);
    // the moments keep their rules
    in = HoldBase();
    in.partner.gs = kGsKnotSpace;
    in.follow = FollowStage::running;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::moment);
    // left: back out by the follow
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 200;
    in.local_area = 600;
    in.follow = FollowStage::running;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::left && o.follow && o.section == 600);
    in.follow = FollowStage::waiting;
    CHECK(SectionHold(in).what == Hold::hold && SectionHold(in).text == SecText::left);
    in.follow = FollowStage::waiting_local;  // in a vehicle inside the section: never held
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).text == SecText::left);
    // another open region: a banner only, waiting too
    in = HoldBase();
    in.partner.phase = kSecOpen;
    in.partner.section = 0;
    in.partner.area = 100;
    in.local_area = 200;
    in.follow = FollowStage::running;
    o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::region && o.region == 100 && o.follow);
    in.follow = FollowStage::waiting;
    CHECK(SectionHold(in).what == Hold::banner && SectionHold(in).text == SecText::region);
    in.follow = FollowStage::waiting_local;
    CHECK(SectionHold(in).what == Hold::banner && std::strcmp(SectionHold(in).why, "a banner only (another region; the follow waits)") == 0);
    in.follow = FollowStage::off;
    CHECK(SectionHold(in).what == Hold::none && SectionHold(in).text == SecText::none);
}

// Round 38 (M4 G35): the faint moment, the AREA bit, the faint tracker, the regroup and its offer
void TestFaint() {
    // the moment: after Game Over / Knot Space / the staff roll, before Subspace and a boss battle; never holds
    CHECK(MomentOf(kGsFaint) == kMomFaint && MomentOf(kGsFaint | kGsBossBattle) == kMomFaint && MomentOf(kGsFaint | kGsSubspace) == kMomFaint);
    CHECK(MomentOf(kGsFaint | kGsGameOver) == kMomGameOver && MomentOf(kGsFaint | kGsKnotSpace) == kMomKnotSpace);
    CHECK(!MomentHolds(kMomFaint) && !MomentHoldsIn(kMomFaint, true) && !MomentHoldsIn(kMomFaint, false));
    CHECK(MomentBannerShows(kMomFaint, true) && std::strcmp(MomentName(kMomFaint), "faint") == 0);
    // AREA: the bit is in the mask, sent only to a guest that takes it
    static_assert((kAreaGsMask & kGsFaint) != 0 && kGsFaint == (1ull << 14), "the Faint bit in AREA");
    CHECK(AreaGsFor(kGsFaint | kGsNight | (1ull << 3), true) == (kGsFaint | kGsNight));
    CHECK(AreaGsFor(kGsFaint | kGsNight, false) == kGsNight);
    AreaMsg am;
    am.gs = kGsFaint;
    std::uint8_t ab[kScnAreaSize];
    AreaMsg ar;
    CHECK(EncodeArea(1, am, ab, sizeof(ab)) == kScnAreaSize && DecodeArea(ab, kScnAreaSize, ar) && ar.gs == kGsFaint);
    static_assert((kCapFaint & (kCapCut | kCapPause | kCapSkip | kCapArea | kCapStoryTag | kCapCutPlan | kCapDown)) == 0, "a new cap bit");
    // the guest's section hold: the host's faint is a banner only, in the open world and in a section the section rules win
    SectionHoldIn in = HoldBase();
    in.partner.phase = kSecOpen, in.partner.section = 0, in.partner.area = 100;
    in.partner.gs = kGsFaint;
    SectionHoldOut o = SectionHold(in);
    CHECK(o.what == Hold::banner && o.text == SecText::moment && o.moment == kMomFaint && std::strcmp(o.why, "a banner only") == 0);
    char b[200];
    SectionText("Alice", o, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice fainted (knocked out)") == 0);
    in = HoldBase();
    in.partner.gs = kGsFaint;
    o = SectionHold(in);
    CHECK(o.what == Hold::hold && o.text == SecText::in_section && o.moment == kMomFaint);
    // the tracker: the last position before the faint, the jump 2 s after the bit's end
    FaintTrack t;
    FaintIn fi;
    fi.pos_ok = true, fi.pos[0] = 100, fi.pos[1] = 200, fi.pos[2] = 50, fi.now = 1000;
    CHECK(FaintStep(t, fi).edge == FaintEdge::none && t.have_last);
    fi.faint = true, fi.now = 2000, fi.pos[0] = 101;  // the start: its own position not taken as "before"
    FaintOut fo = FaintStep(t, fi);
    CHECK(fo.edge == FaintEdge::start && t.on && t.count == 1 && t.have_from && t.from[0] == 100);
    fi.now = 6000, fi.pos[0] = 2100;  // the teleport, still fainted
    CHECK(FaintStep(t, fi).edge == FaintEdge::none);
    fi.faint = false, fi.now = 9000;  // the bit's end
    fo = FaintStep(t, fi);
    CHECK(fo.edge == FaintEdge::none && t.on && t.end_ms == 9000 && fo.faint_ms == 7000);
    fi.faint = true, fi.now = 9500;  // a flicker: one faint
    CHECK(FaintStep(t, fi).edge == FaintEdge::none && t.end_ms < 0 && t.count == 1);
    fi.faint = false, fi.now = 10000;
    CHECK(FaintStep(t, fi).edge == FaintEdge::none);
    fi.now = 11999;
    CHECK(FaintStep(t, fi).edge == FaintEdge::none);
    fi.now = 12000;
    fo = FaintStep(t, fi);
    CHECK(fo.edge == FaintEdge::moved && !t.on && fo.jump_m > 1999 && fo.jump_m < 2001 && fo.faint_ms == 8000);
    // a small move: stayed (z ignored)
    fi.now = 13000, fi.pos[2] = 500;
    FaintStep(t, fi);
    fi.faint = true, fi.now = 14000;
    CHECK(FaintStep(t, fi).edge == FaintEdge::start && t.count == 2);
    fi.faint = false, fi.now = 15000, fi.pos[0] = 2150, fi.pos[2] = 0;
    FaintStep(t, fi);
    fi.now = 17000;
    fo = FaintStep(t, fi);
    CHECK(fo.edge == FaintEdge::stayed && fo.jump_m > 49 && fo.jump_m < 51);
    // no position after the end: lost after 20 s; none before the faint: the jump unknown (stayed)
    FaintTrack u;
    FaintIn ui;
    ui.faint = true, ui.now = 0;
    CHECK(FaintStep(u, ui).edge == FaintEdge::start && !u.have_from);
    ui.faint = false, ui.now = 1000;
    FaintStep(u, ui);
    ui.now = 20999;
    CHECK(FaintStep(u, ui).edge == FaintEdge::none);
    ui.now = 21000;
    CHECK(FaintStep(u, ui).edge == FaintEdge::lost && !u.on);
    ui.faint = true, ui.now = 22000;
    FaintStep(u, ui);
    ui.faint = false, ui.now = 23000, ui.pos_ok = true;
    FaintStep(u, ui);
    ui.now = 25000;
    fo = FaintStep(u, ui);
    CHECK(fo.edge == FaintEdge::stayed && fo.jump_m < 0);
    CHECK(std::strcmp(FaintEdgeName(FaintEdge::moved), "moved") == 0 && std::strcmp(FaintEdgeName(FaintEdge::lost), "lost") == 0);
    // the regroup after it
    CHECK(RegroupAfter(true, true, FaintEdge::moved, 2000) == Regroup::teleport);
    CHECK(RegroupAfter(true, false, FaintEdge::moved, 2000) == Regroup::offer);
    CHECK(RegroupAfter(false, false, FaintEdge::moved, 2000) == Regroup::none);
    CHECK(RegroupAfter(true, false, FaintEdge::stayed, 2000) == Regroup::none && RegroupAfter(true, true, FaintEdge::lost, 2000) == Regroup::none);
    CHECK(RegroupAfter(true, false, FaintEdge::moved, kRegroupNearM) == Regroup::none && RegroupAfter(true, true, FaintEdge::moved, -1) == Regroup::none);
    CHECK(std::strcmp(RegroupName(Regroup::offer), "offer") == 0);
    // review fix: a regroup only within one open region (his coordinates in a section or another region are another map's)
    {
        AreaMsg ha;
        ha.area = 200;
        CHECK(RegroupPlace(true, ha, true, 200) == RegroupWhere::ok);
        CHECK(RegroupPlace(false, ha, true, 200) == RegroupWhere::ok);
        AreaMsg sec = ha;
        sec.phase = kSecIn, sec.section = 500, sec.area = 500;
        CHECK(RegroupPlace(true, sec, true, 200) == RegroupWhere::host_section);
        sec.phase = kSecEntering, sec.area = 200;  // entering: still the old area, the section named
        CHECK(RegroupPlace(true, sec, true, 200) == RegroupWhere::host_section);
        CHECK(RegroupPlace(false, sec, true, 200) == RegroupWhere::ok);  // a stale AREA says nothing about him
        CHECK(RegroupPlace(true, ha, true, 600) == RegroupWhere::local_area);  // she is in a section of her own
        CHECK(RegroupPlace(true, ha, false, kNoArea) == RegroupWhere::local_area);
        AreaMsg other = ha;
        other.area = 400;
        CHECK(RegroupPlace(true, other, true, 200) == RegroupWhere::host_region);
        AreaMsg moving = ha;
        moving.pending = 400;  // his area change under way
        CHECK(RegroupPlace(true, moving, true, 200) == RegroupWhere::host_region);
        AreaMsg unread;  // his area not read: only the phase counts
        CHECK(RegroupPlace(true, unread, true, 200) == RegroupWhere::ok);
        CHECK(std::strcmp(RegroupWhereText(RegroupWhere::host_section), "the host is in a section") == 0);
    }
    // the offer: held 800 ms while it may run accepts; a release restarts the hold
    RegroupOffer of;
    OfferIn oi;
    CHECK(OfferStep(of, oi) == OfferAct::none);
    OfferOpen(of, 1000, 2100);
    CHECK(of.open && of.no == 1 && OfferLeftMs(of, 1000) == kRegroupOfferMs && OfferLeftMs(of, 31000) == 30000);
    oi.can = true, oi.gap_m = 2100, oi.pressed = true, oi.now = 2000;
    CHECK(OfferStep(of, oi) == OfferAct::none && of.held_since == 2000);
    oi.pressed = false, oi.now = 2500;
    CHECK(OfferStep(of, oi) == OfferAct::none && of.held_since < 0);
    oi.pressed = true, oi.now = 3000;
    CHECK(OfferStep(of, oi) == OfferAct::none);
    oi.now = 3799;
    CHECK(OfferStep(of, oi) == OfferAct::none);
    oi.now = 3800;
    CHECK(OfferStep(of, oi) == OfferAct::accept && !of.open);
    CHECK(OfferStep(of, oi) == OfferAct::none);  // once
    // pressed while it cannot run: nothing
    OfferOpen(of, 10000, 2100);
    oi.can = false, oi.now = 10000;
    OfferStep(of, oi);
    oi.now = 11000;
    CHECK(OfferStep(of, oi) == OfferAct::none && of.open && of.held_since < 0);
    // near the host, gone, expired
    oi.gap_m = 20;
    CHECK(OfferStep(of, oi) == OfferAct::nearby && !of.open);
    OfferOpen(of, 20000, 2100);
    oi.gap_m = 2000, oi.gone = true;
    CHECK(OfferStep(of, oi) == OfferAct::cancel);
    OfferOpen(of, 20000, 2100);
    oi.gone = false, oi.pressed = false, oi.now = 79999;
    CHECK(OfferStep(of, oi) == OfferAct::none && OfferLeftMs(of, 79999) > 0);
    oi.now = 80000;
    CHECK(OfferStep(of, oi) == OfferAct::expire && OfferLeftMs(of, 80000) == 0 && of.no == 4);
    // the texts
    RegroupText("Alice", 2140, 51200, b, sizeof(b));
    CHECK(std::strcmp(b, "Alice fainted and woke up 2.1 km away: hold F or the pad's X to join them (52 s)") == 0);
    RegroupText(nullptr, 450, 0, b, sizeof(b));
    CHECK(std::strcmp(b, "The host fainted and woke up 450 m away: hold F or the pad's X to join them (0 s)") == 0);
    // round 38 (G34): the host's death, back at his last save's place: the same offer, its own text
    RegroupText("Alice", 3024, 51200, b, sizeof(b), true);
    CHECK(std::strcmp(b, "Alice died and was repatriated 3.0 km away: hold F or the pad's X to join them (52 s)") == 0);
    {
        RegroupOffer ro;
        OfferOpen(ro, 0, 3024, true);
        CHECK(ro.open && ro.repat && ro.jump_m == 3024);
        OfferOpen(ro, 100, 500);
        CHECK(ro.open && !ro.repat);
        CHECK(RegroupAfter(true, false, FaintEdge::moved, 3028) == Regroup::offer);   // the run's numbers: her 3028 m from him
        CHECK(RegroupAfter(true, false, FaintEdge::stayed, 3028) == Regroup::none);   // back in place (a jump of 200 m or less)
    }
    FaintBackText("Bo", 1830, b, sizeof(b));
    CHECK(std::strcmp(b, "You fainted and woke up 1.8 km away: you are taken back to Bo") == 0);
    CHECK(FlatDistM(fi.pos, fi.pos) == 0);
}

// Round 41 (M7 G57): FAST (type 10, 44 B), a fast travel's start / end; the follow's decision, the travel hold, the texts.
void TestFastTravel() {
    static_assert(kScnFastSize == 44 && kScnFastSize <= kScnMax, "44 B");
    static_assert((kCapFast & (kCapCut | kCapPause | kCapSkip | kCapArea | kCapStoryTag | kCapCutPlan | kCapDown | kCapFaint | kCapOrders | kCapNode |
                               kCapSub | kCapCargo)) == 0,
                  "a new cap bit");
    static_assert(kGsFastTravel == 0x1000 && (kAreaGsMask & kGsFastTravel) == 0, "bit 12 is not in AREA (an old decoder refuses it)");
    CHECK(ScnSizeOf(kScnFast) == kScnFastSize);
    std::uint8_t b[kScnMax] = {};
    FastMsg m;
    m.phase = kFastEnd, m.flags = kFastFlagMoved, m.area = 200, m.no = 3;
    m.from[0] = -1448.2f, m.from[1] = 403.1f, m.from[2] = 334.7f;
    m.to[0] = -1741.9f, m.to[1] = 2037.95f, m.to[2] = 226.17f;
    m.jump_m = 1660.5f;
    std::size_t n = EncodeFast(7, m, b, sizeof(b));
    CHECK(n == kScnFastSize && b[5] == kScnFast && b[8] == kFastEnd && b[9] == kFastFlagMoved && b[10] == 200 && b[12] == 3);
    FastMsg r;
    CHECK(DecodeFast(b, n, r) && r.phase == kFastEnd && r.flags == kFastFlagMoved && r.area == 200 && r.no == 3 && r.from[1] == 403.1f &&
          r.to[0] == -1741.9f && r.jump_m == 1660.5f);
    NodeMsg other;
    CHECK(!DecodeFast(b, n - 1, r) && !DecodeNode(b, n, other));  // a short one; another type's decoder refuses it
    b[9] = 4;  // an unknown flag
    CHECK(!DecodeFast(b, n, r));
    b[9] = kFastFlagMoved;
    b[8] = 3;  // an unknown phase
    CHECK(!DecodeFast(b, n, r));
    FastMsg bad = m;
    bad.phase = kFastStart;  // a start never says "moved"
    CHECK(!FastMsgOk(bad) && EncodeFast(1, bad, b, sizeof(b)) == 0);
    bad = m, bad.no = 0;
    CHECK(!FastMsgOk(bad));
    bad = m, bad.to[2] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!FastMsgOk(bad));
    bad = m, bad.jump_m = -2;
    CHECK(!FastMsgOk(bad));
    CHECK(EncodeFast(1, m, b, kScnFastSize - 1) == 0);
    FastMsg start;
    start.phase = kFastStart, start.flags = kFastFlagGuest, start.no = 1;
    n = EncodeFast(8, start, b, sizeof(b));
    CHECK(n == kScnFastSize && DecodeFast(b, n, r) && r.phase == kFastStart && r.flags == kFastFlagGuest && r.jump_m == -1 && r.area == 0xFFFF);
    // the tracker with the fast travel's threshold: 400 m stays, 600 m moves (a faint's 200 m would call both moved)
    const double jumps[] = {400.0, 600.0};
    for (double jump : jumps) {
        FaintTrack t;
        FaintIn fi;
        fi.pos_ok = true, fi.pos[0] = 0, fi.pos[1] = 0, fi.now = 1000;
        FaintStep(t, fi, kFastJumpM);
        fi.pos_ok = false, fi.now = 1100;
        fi.faint = true;
        CHECK(FaintStep(t, fi, kFastJumpM).edge == FaintEdge::start && t.have_from);
        fi.faint = false, fi.now = 6000;
        CHECK(FaintStep(t, fi, kFastJumpM).edge == FaintEdge::none);
        fi.pos_ok = true, fi.pos[0] = jump, fi.now = 8100;
        const FaintOut fo = FaintStep(t, fi, kFastJumpM);
        CHECK(fo.edge == (jump > 500 ? FaintEdge::moved : FaintEdge::stayed) && std::fabs(fo.jump_m - jump) < 0.01);
    }
    // the follow: teleport once his pose is a live one from after the travel, he is on foot, she can be placed
    FastFollowIn in;
    in.on = true, in.host_fresh = true, in.host_to_dest_m = 3, in.can = true, in.gap_m = 1650, in.since_ms = 4000;
    CHECK(FastFollow(in) == FastAct::teleport && std::strcmp(FastWaitText(in), "ready") == 0);
    FastFollowIn w = in;
    w.on = false;
    CHECK(FastFollow(w) == FastAct::off);
    w = in, w.host_fresh = false;
    CHECK(FastFollow(w) == FastAct::wait && std::strcmp(FastWaitText(w), "no live pose of the host yet") == 0);
    w = in, w.host_riding = true;
    CHECK(FastFollow(w) == FastAct::wait && std::strcmp(FastWaitText(w), "the host is in a vehicle") == 0);
    w = in, w.host_to_dest_m = 1600;  // his last pose from before the travel
    CHECK(FastFollow(w) == FastAct::wait);
    w = in, w.host_to_dest_m = -1;
    CHECK(FastFollow(w) == FastAct::wait);
    w = in, w.can = false;
    CHECK(FastFollow(w) == FastAct::wait && std::strcmp(FastWaitText(w), "she cannot be placed now") == 0);
    w = in, w.where_known = false;
    CHECK(FastFollow(w) == FastAct::wait && std::strcmp(FastWaitText(w), "her area unknown") == 0);
    w = in, w.where = RegroupWhere::host_region;
    CHECK(FastFollow(w) == FastAct::elsewhere);
    w = in, w.where = RegroupWhere::host_section;
    CHECK(FastFollow(w) == FastAct::elsewhere);
    w = in, w.gap_m = 20;  // he travelled to her
    CHECK(FastFollow(w) == FastAct::nearby);
    w = in, w.host_fresh = false, w.since_ms = kFastAutoMs;  // 90 s without the conditions: the offer
    CHECK(FastFollow(w) == FastAct::offer && std::strcmp(FastActName(FastAct::offer), "offer") == 0);
    // GitHub issue #27 follow-up (ft_room_offer=1): he sits in his private room (30 s after his FAST end); a quick walk out
    // is no sitting
    CHECK(!FastRoomSat(true, kFastRoomSitMs - 1) && FastRoomSat(true, kFastRoomSitMs) && !FastRoomSat(false, kFastRoomSitMs + 5000));
    // held for it: waits (no 90 s offer while he is in there), the offer once the guard clears (never the teleport), dropped
    // after kFastRoomHoldMaxMs still in there
    w = in, w.host_room = true, w.can = false;
    CHECK(FastFollow(w) == FastAct::wait && std::strstr(FastWaitText(w), "private room") != nullptr);
    w.since_ms = kFastAutoMs + 1000;
    CHECK(FastFollow(w) == FastAct::wait);
    w.since_ms = kFastRoomHoldMaxMs;
    CHECK(FastFollow(w) == FastAct::room_drop && std::strcmp(FastActName(FastAct::room_drop), "room_drop") == 0);
    w = in, w.host_room_held = true;  // the guard cleared, everything ready: the offer, not the teleport
    CHECK(FastFollow(w) == FastAct::offer);
    w = in, w.host_room_held = true, w.gap_m = 20;  // he came out beside her
    CHECK(FastFollow(w) == FastAct::nearby);
    w = in, w.host_room = true, w.where = RegroupWhere::host_section;
    CHECK(FastFollow(w) == FastAct::elsewhere);
    // MoveGuardPartnerRoom: only the partner's room (in it, or out under 10 s), never this game's own
    MoveGuardIn mg;
    mg.on = true, mg.partner_room = true;
    CHECK(MoveGuardPartnerRoom(mg));
    mg.local_room = true;
    CHECK(!MoveGuardPartnerRoom(mg));
    mg = MoveGuardIn{}, mg.on = true, mg.partner_left_ago_ms = 4000;
    CHECK(MoveGuardPartnerRoom(mg));
    mg.partner_left_ago_ms = kMoveRoomAfterMs + 1;
    CHECK(!MoveGuardPartnerRoom(mg));
    mg = MoveGuardIn{}, mg.on = true, mg.passage = true;
    CHECK(!MoveGuardPartnerRoom(mg));
    mg = MoveGuardIn{}, mg.partner_room = true;  // move_room_guard=0
    CHECK(!MoveGuardPartnerRoom(mg));
    // the travel hold: start to end, at most 60 s
    TravelHold th;
    CHECK(!TravelHeld(th, 1000));
    th.start_ms = 1000;
    CHECK(TravelHeld(th, 1000) && TravelHeld(th, 30000) && !TravelHeld(th, 1000 + kFastHoldMaxMs + 1) && !TravelHeld(th, 500));
    th.end_ms = 9000;
    CHECK(!TravelHeld(th, 9500));
    th.start_ms = 20000;  // a second travel after the first's end
    CHECK(TravelHeld(th, 21000));
    // the texts (the info log's lines; the offer's)
    char t[200];
    FastFollowText("Alice", 2140, t, sizeof(t));
    CHECK(std::strcmp(t, "Alice fast-travelled 2.1 km: you are taken to them") == 0);
    FastFollowText(nullptr, 650, t, sizeof(t));
    CHECK(std::strcmp(t, "The host fast-travelled 650 m: you are taken to them") == 0);
    FastAwayText("Bob", 1700, t, sizeof(t));
    CHECK(std::strcmp(t, "Bob fast-travelled 1.7 km away") == 0);
    RegroupText("Alice", 2140, -1, t, sizeof(t), false, true);
    CHECK(std::strcmp(t, "Alice fast-travelled 2.1 km away: hold F or the pad's X to join them") == 0);
    RegroupText("Alice", 2140, 51200, t, sizeof(t), false, true);
    CHECK(std::strcmp(t, "Alice fast-travelled 2.1 km away: hold F or the pad's X to join them (52 s)") == 0);
    RegroupOffer o;
    OfferOpen(o, 0, 2140, false, true);
    CHECK(o.open && o.fast && !o.repat);
    OfferOpen(o, 0, 2140, true, true);  // a repatriation wins
    CHECK(o.repat && !o.fast);
}

// Issue #2, the pull: the demo's mission, the gate, the place, the fallback's link, the watch, the landing, 3a's merge, 3e.
void TestCutPull() {
    // the mission of a demo's play fact (BossFightCutMission refuses 'ldf_'; story_catalogue.inc has 6 such rows)
    CHECK(DemoMissionId("ldf_00010_Cs00S00200_play") == 10);
    CHECK(DemoMissionId("ldfn_00615_demo_playing_Cs07s00800") == 615);
    CHECK(DemoMissionId("ldfp_20615_x") == 20615);
    CHECK(DemoMissionId("") == 0 && DemoMissionId(nullptr) == 0 && DemoMissionId("xyz") == 0 && DemoMissionId("ldfx_00010_a") == 0);
    CHECK(DemoMissionId("ldf_0001_a") == 0 && DemoMissionId("ldf_000100a") == 0);
    CHECK(BossFightCutMission("ldf_00010_Cs00S00200_play") == 0);
    const std::uint64_t ids[3] = {10, 20, 30};
    CHECK(MissionInProgress(10, true, ids, 3, 6) == 1);
    CHECK(MissionInProgress(11, true, ids, 3, 6) == 0);
    CHECK(MissionInProgress(11, true, ids, 6, 6) == -1);  // a full list may have cut it off
    CHECK(MissionInProgress(0, true, ids, 3, 6) == -1 && MissionInProgress(10, false, ids, 3, 6) == -1);

    // the partner's area (review fix): the guest takes the host's AREA; the host a CUTASK's area, else her up DOWN's, else unknown
    CHECK(CutPullPartnerArea(2, 100, false, -1, 200) == 100);
    CHECK(CutPullPartnerArea(2, kNoArea, true, 300, 200) == -1);
    CHECK(CutPullPartnerArea(1, 100, true, 300, 200) == 300);
    CHECK(CutPullPartnerArea(1, 100, true, -1, 200) == 200);   // an ask without an area: her DOWN's
    CHECK(CutPullPartnerArea(1, 100, false, 300, 200) == 200); // her cut's begin: her DOWN's area
    CHECK(CutPullPartnerArea(1, 100, false, -1, kNoArea) == -1); // an older guest while up: unknown, no refusal for it
    {
        // the host moved on (a fast travel) and her kind 2 began in her old area: he is not put at her coordinates in his area
        CutPullIn a;
        a.enabled = a.session = a.link_up = a.place_ok = true;
        a.partner_kind = 2;
        a.dist_m = 112;
        a.local_area = 200;
        a.partner_area = CutPullPartnerArea(1, kNoArea, false, -1, 100);
        CHECK(CutPullGate(a).step == PullStep::no && std::strcmp(CutPullGate(a).why, "the partner is in another area") == 0);
        a.partner_area = CutPullPartnerArea(1, kNoArea, false, -1, 200);
        CHECK(CutPullGate(a).step == PullStep::go);
    }

    // the gate: the host-first prologue (the guest at the spawn ~112 m from the host's trigger, his kind 2 began)
    CutPullIn in;
    in.enabled = in.session = in.link_up = true;
    in.partner_kind = 2;
    in.place_ok = true;
    in.dist_m = 112;
    in.partner_area = in.local_area = 0;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.partner_kind = 3;  // a movie
    CHECK(CutPullGate(in).step == PullStep::no);
    in.partner_kind = 1;  // a cutscene with no lead-in (her death's cut is kind 1 too; run 152803: the demo's runtime root is no catalogue GUID)
    CHECK(CutPullGate(in).step == PullStep::no && std::strncmp(CutPullGate(in).why, "a cutscene with no in-game lead-in", 34) == 0);
    in.partner_kind = 0;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.partner_kind = 2;
    in.partner_follows = true;  // the partner's cut is the follow of ours (run 152803: the guest's pulled cut began 0.16 s after his)
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the partner's cutscene follows this game's own") == 0);
    in.partner_kind = 1;  // her demo segment of the same pulled cut: still a follow of ours (the first reason)
    CHECK(std::strcmp(CutPullGate(in).why, "the partner's cutscene follows this game's own") == 0);
    in.partner_kind = 2;
    in.partner_follows = false;
    in.partner_down = true;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.partner_down = false;
    // GitHub issue #27: a short cutscene, the move guard, the distance cap
    in.short_cut = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strncmp(CutPullGate(in).why, "a short cutscene (under cut_short_s)", 36) == 0);
    in.short_cut = false;
    in.guard = "the partner is in its private room (move_room_guard)";
    CHECK(CutPullGate(in).step == PullStep::no && CutPullGate(in).why == in.guard);
    in.guard = nullptr;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.max_m = 100;  // 112 m: refused
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the place is farther than cut_pull_max_m") == 0);
    in.dist_m = 99;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.dist_m = 112;
    in.max_m = 0;
    CHECK(CutPullGate(in).step == PullStep::go);
    // CutShort: the length known and under the gate; 0 off; a lead-in (-1) never short
    CHECK(CutShort(10, 15) && !CutShort(15, 15) && !CutShort(29.5, 15) && !CutShort(-1, 15) && !CutShort(10, 0) && CutShort(0, 15));
    // GuardedTpStep (review fix: her death / the host's Retry teleport waits for the guard, the story follow's is dropped)
    CHECK(GuardedTpStep(false, false, 0) == GuardedTp::go && GuardedTpStep(false, true, 0) == GuardedTp::go);
    CHECK(GuardedTpStep(true, false, 0) == GuardedTp::drop);
    CHECK(GuardedTpStep(true, true, 0) == GuardedTp::hold && GuardedTpStep(true, true, kGuardHoldMaxMs - 1) == GuardedTp::hold);
    CHECK(GuardedTpStep(true, true, kGuardHoldMaxMs) == GuardedTp::drop);
    CHECK(GuardedTpStep(false, true, kGuardHoldMaxMs + 5000) == GuardedTp::go);  // the guard cleared: goes, however long it waited
    // MoveGuardWhy
    {
        MoveGuardIn m;
        CHECK(MoveGuardWhy(m) == nullptr);
        m.local_room = m.partner_room = m.passage = true;  // off: nothing refused
        CHECK(MoveGuardWhy(m) == nullptr);
        m.on = true;
        CHECK(std::strncmp(MoveGuardWhy(m), "this game is in its private room", 32) == 0);
        m.local_room = false;
        CHECK(std::strncmp(MoveGuardWhy(m), "the partner is in its private room", 34) == 0);
        m.partner_room = false;
        CHECK(std::strncmp(MoveGuardWhy(m), "a private room's lift", 21) == 0);
        m.passage = false;
        CHECK(MoveGuardWhy(m) == nullptr);
        m.local_left_ago_ms = 9999;
        CHECK(std::strncmp(MoveGuardWhy(m), "this game left its private room", 31) == 0);
        m.local_left_ago_ms = 10000;
        CHECK(MoveGuardWhy(m) == nullptr);
        m.partner_left_ago_ms = 0;
        CHECK(std::strncmp(MoveGuardWhy(m), "the partner left its private room", 33) == 0);
        m.partner_left_ago_ms = -1;
        m.passage_ago_ms = 5000;
        CHECK(std::strncmp(MoveGuardWhy(m), "a private room's lift or room cutscene ended", 44) == 0);
        m.passage_ago_ms = 12000;
        CHECK(MoveGuardWhy(m) == nullptr);
    }
    // FastFollowRoomDrop: her room state changed since his FAST, or she is in it now; the guard on only
    CHECK(!FastFollowRoomDrop(true, false, 2, 2) && FastFollowRoomDrop(true, false, 2, 3) && FastFollowRoomDrop(true, true, 2, 2));
    CHECK(!FastFollowRoomDrop(false, true, 2, 5));
    // StoryTpNear: within story_follow_near_m (0: always teleported; unknown distance: teleported)
    CHECK(StoryTpNear(0, 30) && StoryTpNear(30, 30) && !StoryTpNear(30.1, 30) && !StoryTpNear(-1, 30) && !StoryTpNear(5, 0));
    in.partner_boss = true;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.partner_boss = false;
    in.partner_room = true;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.partner_room = false;
    in.partner_area = 100;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the partner is in another area") == 0);
    in.partner_area = -1;  // unknown (the host never knows hers): no refusal
    CHECK(CutPullGate(in).step == PullStep::go);
    in.place_ok = false;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.place_ok = true;
    in.local_cut = true;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.local_cut = false;
    in.relay_held = true;  // she holds a trigger for him (guest-first: his pulled cut begins while she waits)
    CHECK(CutPullGate(in).step == PullStep::no);
    in.relay_held = false;
    in.dist_m = 1.5;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.dist_m = 112;
    in.max_m = 100;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the place is farther than cut_pull_max_m") == 0);
    in.max_m = 0;
    in.placement = 3;
    CHECK(CutPullGate(in).step == PullStep::no);
    // transient: tried again at 1 Hz until the partner's lead-in is over
    in.placement = 1;
    in.age_ms = 3000;
    CHECK(CutPullGate(in).step == PullStep::wait && std::strcmp(CutPullGate(in).why, "Sam cannot be placed yet (a menu, asleep, or a save)") == 0);
    in.age_ms = kCutPullRetryMs + 1;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "Sam cannot be placed yet (a menu, asleep, or a save)") == 0);
    in.age_ms = 0;
    in.placement = 2;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.placement = 0;
    in.carried = true;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.carried = false;
    in.local_down = true;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.local_down = false;
    in.area_change = true;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.area_change = false;
    in.dist_m = -1;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.dist_m = 112;
    in.enabled = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "cut_pull is off") == 0);
    in.enabled = true;
    in.link_up = false;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.link_up = true;
    // the host's fallback (her CUTASK): no partner cut needed; her mission must not be known as not in progress here
    CutPullIn a = in;
    a.from_ask = true;
    a.partner_kind = 0;
    a.mission = 1;
    CHECK(CutPullGate(a).step == PullStep::go);
    a.mission = -1;  // unknown: passes
    CHECK(CutPullGate(a).step == PullStep::go);
    a.mission = 0;
    CHECK(CutPullGate(a).step == PullStep::no);
    a.mission = 1;
    a.released = true;  // her demo began after the ask: she plays it alone
    CHECK(CutPullGate(a).step == PullStep::no && std::strcmp(CutPullGate(a).why, "the partner plays it alone now (its hold ended)") == 0);
    a.released = false;
    // issue #2 extra D4: the fallback never refused a beat (her CUTASK names a row her relay armed: hand-kept beats since v1.0.3,
    // rows 189-194 with cut_arm_beats); a kind 1 root's beat flag does not reach it, with or without cut_pull_beats
    a.root_beat = true;
    CHECK(CutPullGate(a).step == PullStep::go);
    a.beats = true;
    CHECK(CutPullGate(a).step == PullStep::go);
    a.root_beat = a.beats = false;
    a.give_up_ms = 105000;  // cut_relay_wait_s 120 less 15 s
    a.placement = 1;
    a.age_ms = 60000;
    CHECK(CutPullGate(a).step == PullStep::wait);

    // the place: her walk-in samples of run 20261207-110514 (host log): (203.88, 167.28) -> (202.05, 168.73) in 0.9 s
    const double begin[3] = {202.05, 168.73, 188.2}, before[3] = {203.88, 167.28, 188.1};
    CutPullPlaceOut pl = CutPullPlace(begin, before, true, 0.0f, 0.75);
    CHECK(pl.from_move);
    CHECK(std::fabs(pl.face[0] - (-0.7837)) < 0.01 && std::fabs(pl.face[1] - 0.6211) < 0.01);
    CHECK(std::fabs(pl.pos[0] - (202.05 - 0.5878)) < 0.01 && std::fabs(pl.pos[1] - (168.73 + 0.4658)) < 0.01 && pl.pos[2] == 188.2);
    // standing still: her facing (yaw is the right row's angle: right (0, 1) -> forward (-1, 0))
    pl = CutPullPlace(begin, begin, true, static_cast<float>(1.5707963), 1.0);
    CHECK(!pl.from_move && std::fabs(pl.face[0] + 1) < 1e-6 && std::fabs(pl.face[1]) < 1e-6 && std::fabs(pl.pos[0] - 201.05) < 1e-6);
    pl = CutPullPlace(begin, before, false, 0.0f, -2);  // no earlier sample, a bad lead: her facing (right (1, 0): forward (0, 1)), no lead
    CHECK(!pl.from_move && pl.pos[0] == 202.05 && pl.pos[1] == 168.73 && std::fabs(pl.face[1] - 1) < 1e-9);

    // the fallback's link: run 110514's host clock: her cut began 46.250, CUTASK 52.813, her cut over 53.157
    CHECK(CutPullLink(52813, 46250, 0, true));
    CHECK(CutPullLink(52813, 46250, 51500, false));    // ended 1.3 s before the ask
    CHECK(!CutPullLink(52813, 46250, 42813, false));   // ended 10 s before
    CHECK(!CutPullLink(92813, 46250, 0, true));        // began more than 30 s before
    CHECK(!CutPullLink(52813, 0, 0, false) && !CutPullLink(40000, 46250, 0, true));

    // the watch: fired, back after cut_pull_fire_s (+10 s for a far pull), else wait
    CHECK(CutPullWatch(1000, 0, 5, 112, true) == PullWatch::fired);
    CHECK(CutPullWatch(4900, 0, 5, 112, false) == PullWatch::wait);
    CHECK(CutPullWatch(5100, 0, 5, 112, false) == PullWatch::back);
    CHECK(CutPullWatch(5100, 0, 5, 800, false) == PullWatch::wait && CutPullWatch(15100, 0, 5, 800, false) == PullWatch::back);

    // the landing (run 20261207-093814: the snap left her at z 502.59)
    CHECK(LandedOk(188.1, 186.66) && LandedOk(188.1, 193.0) && !LandedOk(187.6, 502.59) && !LandedOk(188.1, std::numeric_limits<double>::quiet_NaN()));

    // 3a: her held set merges into the host's open plan
    CutRelayMergeIn mi;
    mi.plan = mi.same_net = true;
    mi.plan_rx_ms = 84172;
    mi.now = 86000;
    CHECK(CutRelayMerge(mi));
    mi.now = 84172 + 15001;  // older than cut_follow_stream_s
    CHECK(!CutRelayMerge(mi));
    mi.now = 86000;
    mi.started = true;  // its follow runs already (its own set is the mod's)
    CHECK(!CutRelayMerge(mi));
    mi.started = false;
    mi.same_net = false;
    CHECK(!CutRelayMerge(mi));
    mi.same_net = true;
    mi.plan = false;
    CHECK(!CutRelayMerge(mi));

    // the start window: 3 s, or cut_follow_stream_s while her own copy's lead-in runs
    CHECK(CutFollowExpired(1000, 0, 4001) && !CutFollowExpired(1000, 0, 4001, 15000) && CutFollowExpired(1000, 0, 16001, 15000));

    // 3e: one plan per network per cut: after a sent plan, only a fact start of another network re-opens
    PlanReopenIn r;
    r.decided = r.cut_on = r.plan_sent = true;
    r.decided_ms = 84172;
    r.fact_at = 150000;
    CHECK(PlanReopen(r).why == Reopen::none);  // the same network again (fact_new_net false)
    r.fact_new_net = true;
    PlanReopenOut ro = PlanReopen(r);
    CHECK(ro.why == Reopen::fact && ro.begin_ms == 150000);
    r.reopened = true;  // a re-open in the same segment does not block it (each network is planned once)
    r.reopen_seg = r.seg_no;
    CHECK(PlanReopen(r).why == Reopen::fact);
    r.fact_at = 80000;  // before the decision
    CHECK(PlanReopen(r).why == Reopen::none);
    r.fact_at = 150000;
    r.cut_on = false;
    CHECK(PlanReopen(r).why == Reopen::none);
}

// issue #2, 3b / 3c / 3d: the host leads a network his own cut runs for; the hold kept while his cut runs; a followed network's
// later set dropped.
// GitHub issue #2 stage 2: the guest's armed table (story_jump PublishArmed) takes up to kArmedMax distinct play facts from the
// watch's up to kPlayWatchMax entries; the rest is counted (logged once when it starts), never dropped silently.
void TestArmFill() {
    static_assert(kArmedMax == 64 && kPlayWatchMax == 96 && kArmedMax <= kPlayWatchMax, "the stage 2 table sizes");
    std::uintptr_t facts[kPlayWatchMax] = {};
    std::uintptr_t out[kArmedMax] = {};
    for (int i = 0; i < 70; ++i) facts[i] = 0x1000 + 0x10 * static_cast<std::uintptr_t>(i);
    ArmFill f = FillArmed(facts, 70, out, kArmedMax);  // 70 eligible: 64 armed, 6 left out
    CHECK(f.written == 64 && f.dropped == 6 && out[0] == 0x1000 && out[63] == 0x1000 + 0x10 * 63);
    f = FillArmed(facts, 64, out, kArmedMax);  // exactly full: nothing left out
    CHECK(f.written == 64 && f.dropped == 0);
    // the same fact twice (two instances of one network hold the same Global fact) takes one slot; zero is never armed
    const std::uintptr_t dup[6] = {0x20, 0, 0x30, 0x20, 0x30, 0x40};
    std::uintptr_t o3[3] = {};
    f = FillArmed(dup, 6, o3, 3);
    CHECK(f.written == 3 && f.dropped == 0 && o3[0] == 0x20 && o3[1] == 0x30 && o3[2] == 0x40);
    std::uintptr_t o2[2] = {};
    f = FillArmed(dup, 6, o2, 2);
    CHECK(f.written == 2 && f.dropped == 1 && o2[1] == 0x30);
    f = FillArmed(nullptr, 5, out, kArmedMax);
    CHECK(f.written == 0 && f.dropped == 0);
    f = FillArmed(facts, 0, out, kArmedMax);
    CHECK(f.written == 0 && f.dropped == 0);
    // the watch at its 96 entries, every one eligible and distinct: 64 armed, 32 left out
    for (int i = 0; i < kPlayWatchMax; ++i) facts[i] = 0x9000 + static_cast<std::uintptr_t>(i);
    f = FillArmed(facts, kPlayWatchMax, out, kArmedMax);
    CHECK(f.written == kArmedMax && f.dropped == kPlayWatchMax - kArmedMax);
}

void TestCutRelayLead() {
    // 3b: his copy runs ('never') for his own cut: 'wait (he leads)', never 'refused (his copy runs)'
    CutAskIn a;
    a.enabled = true;
    a.row = 1;
    a.host_area = a.ask_area = 0;
    a.here = CutNetHere::never;
    CHECK(CutAskVerdict(a, 3).verdict == kAnsRefused && CutAskVerdict(a, 3).reason == kAnsWhyPlayed);
    a.leads = true;
    CutAnsMsg v = CutAskVerdict(a, 3);
    CHECK(v.verdict == kAnsWait && v.reason == kAnsWhyLeads && v.here == 2);
    a.here = CutNetHere::absent;  // the pull put him in his lead-in: his network not made yet
    CHECK(CutAskVerdict(a, 3).reason == kAnsWhyLeads);
    // the refusals before it still win: another area, a boss row, not catalogued, off
    a.host_area = 500;
    CHECK(CutAskVerdict(a, 3).reason == kAnsWhyArea);
    a.host_area = 0;
    a.boss = true;
    CHECK(CutAskVerdict(a, 3).reason == kAnsWhyBoss);
    a.boss = false;
    a.enabled = false;
    CHECK(CutAskVerdict(a, 3).reason == kAnsWhyOff);
    // the wire takes the new reason, and nothing past it
    std::uint8_t b[kScnMax];
    v.ask_no = 3;
    CHECK(EncodeCutAns(1, v, b, sizeof(b)) == kScnCutAnsSize);
    CutAnsMsg d;
    CHECK(DecodeCutAns(b, kScnCutAnsSize, d) && d.reason == kAnsWhyLeads && d.verdict == kAnsWait);
    v.reason = kAnsWhyLeads + 1;
    CHECK(EncodeCutAns(1, v, b, sizeof(b)) == 0);
    CHECK(std::strcmp(CutAnsReasonText(kAnsWhyLeads), "his copy runs for his own cutscene: he leads, his plan follows") == 0);

    // 3b on the guest: his plan's cut still runs: merged whatever the plan's age
    CutRelayMergeIn mi;
    mi.plan = mi.same_net = true;
    mi.plan_rx_ms = 50000;
    mi.now = 50000 + 40000;  // 40 s old, past cut_follow_stream_s
    CHECK(!CutRelayMerge(mi));
    mi.plan_cut_on = true;
    CHECK(CutRelayMerge(mi));
    mi.started = true;
    CHECK(!CutRelayMerge(mi));

    // 3c: the timeout waits for the host's running cut, up to extra_s more (run 110514: his kind 2 ran 6.5 s before his plan)
    CutRelayReleaseIn r;
    r.held_at = 1000;
    r.host_area = r.local_area = 0;
    r.now = 1000 + 125000;  // past cut_relay_wait_s (120)
    CHECK(CutRelayRelease(r).act == RelayAct::replay);
    r.host_cut = true;
    RelayOut o = CutRelayRelease(r);
    CHECK(o.act == RelayAct::keep && std::strncmp(o.why, "held: the host's cutscene runs", 30) == 0);
    r.now = 1000 + 180001;  // past wait_s + extra_s
    o = CutRelayRelease(r);
    CHECK(o.act == RelayAct::replay && std::strstr(o.why, "extra time") != nullptr);
    r.extra_s = 0;
    r.now = 1000 + 120001;
    CHECK(CutRelayRelease(r).act == RelayAct::replay);
    r.extra_s = 60;
    r.now = 1000 + 60000;  // inside wait_s: a plain keep
    CHECK(CutRelayRelease(r).act == RelayAct::keep && std::strcmp(CutRelayRelease(r).why, "held") == 0);
    r.host_down = true;  // the other reasons are unchanged
    CHECK(CutRelayRelease(r).act == RelayAct::replay);
    r.host_down = false;

    // 3d: a network she followed in this world is dropped, never made
    r.followed_here = true;
    o = CutRelayRelease(r);
    CHECK(o.act == RelayAct::drop && std::strcmp(o.why, "she already watched it with the host in this world") == 0);
    r.world_changed = true;  // a load first
    CHECK(std::strncmp(CutRelayRelease(r).why, "her world changed", 17) == 0);
    FollowedNets f;
    f.Add(1, 7);
    f.Add(1, 7);
    f.Add(-1, 7);
    CHECK(f.n == 1 && f.Has(1, 7) && !f.Has(1, 8) && !f.Has(2, 7));
    for (int i = 10; i < 20; ++i) f.Add(i, 7);
    CHECK(f.n == FollowedNets::kMax && !f.Has(1, 7) && f.Has(19, 7) && f.Has(12, 7) && !f.Has(11, 7));
}

// GitHub issue #2 stage 3: the kind 1 pull by runtime root (the pure parts; the roots themselves: story_rules_tests.cpp)
void TestCutPullKind1() {
    CutPullIn in;
    in.enabled = in.session = in.link_up = in.place_ok = true;
    in.partner_kind = 1;
    in.dist_m = 112;
    in.partner_area = in.local_area = 0;
    in.kind1 = true;
    // the root has not come: wait until cut_pull_root_ms (3 s), then no
    in.root_zero = true;
    in.age_ms = 2900;
    CHECK(CutPullGate(in).step == PullStep::wait && std::strcmp(CutPullGate(in).why, "its root has not come yet") == 0);
    in.age_ms = 3100;
    CHECK(CutPullGate(in).step == PullStep::no);
    in.root_wait_ms = 5000;
    CHECK(CutPullGate(in).step == PullStep::wait);
    in.root_wait_ms = 3000;
    in.age_ms = 200;
    // a root not in the table
    in.root_zero = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "not in the root table"));
    // a shared story root of a walk-in row, reviewed, its mission in progress: go (the host for her unheld kind 1)
    in.root_found = in.root_shared = in.root_story = in.root_positional = in.root_reviewed = true;
    in.root_cls = 0;
    in.mission = 1;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.mission = -1;  // not known (the summary full): no refusal (cut_follow.cpp logs it once)
    CHECK(CutPullGate(in).step == PullStep::go);
    in.mission = 0;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission is not in progress"));
    in.mission = 1;
    // cut_pull_kind1=0: v1.0.3 (the first reason, before the root)
    in.kind1 = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "cut_pull_kind1=0"));
    in.kind1 = true;
    // a per-player class: no (its own text)
    in.root_shared = false;
    in.root_story = false;
    in.root_cls = 2;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, PullRootClassWhy(2)) == 0);
    in.root_shared = in.root_story = true;
    in.root_cls = 0;
    // a chained or node-started demo: no
    in.root_positional = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "no walk-in or area trigger"));
    in.root_positional = true;
    in.root_boss = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "a boss fight's cutscene") == 0);
    in.root_boss = false;
    in.root_reviewed = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "not reviewed"));
    in.root_reviewed = true;
    // played here in this world already: its trigger fires no more
    in.played_here = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "played that cutscene"));
    in.played_here = false;
    // the guest and a followable row: the host's plan leads it; the host pulls for it
    in.root_followable = true;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.guest = true;
    in.plan_for_cut = true;  // his CUTPLAN for that cut came: no pull
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the host's plan leads it (a followable row)") == 0);
    in.plan_for_cut = false;  // not yet: waited for up to kCutPlanLateMs + 1 s from his begin
    in.age_ms = 2900;
    CHECK(CutPullGate(in).step == PullStep::wait && std::strstr(CutPullGate(in).why, "waiting for his CUTPLAN"));
    in.age_ms = kCutPlanLateMs + 1001;  // none came (his watch full, his start not seen, his rows or relay off): the pull goes
    CHECK(CutPullGate(in).step == PullStep::go);
    in.plan_for_cut = true;
    CHECK(CutPullGate(in).step == PullStep::no);  // a plan that came late still wins at the gate
    in.plan_for_cut = false;
    in.age_ms = 200;
    in.root_followable = false;  // a story row the plan does not bind (cut_rows 0 or 1): the guest pulls
    CHECK(CutPullGate(in).step == PullStep::go);
    // a mission beat (cs5x-cs7x): never pulled, on either side, with cut_pull_beats=0 (round 48)
    in.root_beat = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission beat") && std::strstr(CutPullGate(in).why, "cut_pull_beats=0"));
    in.guest = false;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission beat"));
    // issue #2 extra D4 (cut_pull_beats=1): pulled both ways like a main story cut; every other root check still applies
    in.beats = true;
    CHECK(CutPullGate(in).step == PullStep::go);  // the host, guest first
    in.guest = true;
    CHECK(CutPullGate(in).step == PullStep::go);  // the guest, a beat the plan does not bind
    in.root_followable = true;  // a followable beat: the host's plan still leads it on the guest
    in.plan_for_cut = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the host's plan leads it (a followable row)") == 0);
    in.plan_for_cut = false;
    CHECK(CutPullGate(in).step == PullStep::wait && std::strstr(CutPullGate(in).why, "waiting for his CUTPLAN"));
    in.root_followable = false;
    in.root_positional = false;  // a node / chained beat: still no place to put Sam at
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "no walk-in or area trigger"));
    in.root_positional = true;
    in.root_boss = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "a boss fight's cutscene") == 0);
    in.root_boss = false;
    in.mission = 0;  // the Scene / mission rule
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "not in progress"));
    in.mission = 1;
    in.played_here = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "played that cutscene"));
    in.played_here = false;
    in.beats = false;
    in.root_beat = false;
    in.beats = true;  // the key alone changes nothing for a root that is not a beat
    CHECK(CutPullGate(in).step == PullStep::go);
    in.beats = false;
    // a shared class that is not story (the cut-ins, were their switch flipped): followed or linked, never pulled
    in.root_story = false;
    in.root_cls = 4;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "only story demos are pulled"));
    in.root_story = true;
    in.root_cls = 0;
    CHECK(CutPullGate(in).step == PullStep::go);
    // the shared checks still apply after the root's
    in.local_cut = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "this game plays a cutscene of its own") == 0);
    in.local_cut = false;
    in.partner_follows = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strcmp(CutPullGate(in).why, "the partner's cutscene follows this game's own") == 0);
    in.partner_follows = false;
    // kind 2 is unchanged by the root fields (a kind 2 cut never reads them)
    CutPullIn k2 = in;
    k2.partner_kind = 2;
    k2.root_zero = true;
    k2.root_found = k2.root_shared = false;
    k2.kind1 = false;
    k2.played_here = true;
    k2.root_followable = true;
    CHECK(CutPullGate(k2).step == PullStep::go);
    // the class texts: one per class, never empty
    for (int c = -1; c <= 8; ++c) CHECK(PullRootClassWhy(c) && PullRootClassWhy(c)[0]);

    // the root's binding: the first non-zero root of the same cut number
    std::uint8_t have[16] = {}, a[16] = {0x23, 0x49, 0x5c, 0x0d}, b[16] = {0xf2, 0xe0, 0x66, 0xdc}, z[16] = {};
    CHECK(!PullRootTake(3, 4, have, a));  // a CUT of another cut number
    CHECK(!PullRootTake(0, 0, have, a));  // no cut
    CHECK(!PullRootTake(3, 3, have, z));  // zero (roots go to 0 mid-cut)
    CHECK(PullRootTake(3, 3, have, a));
    std::memcpy(have, a, 16);
    CHECK(!PullRootTake(3, 3, have, b));  // churned (23495c0d, 0, f2e066dc): the first one stays
    CHECK(!PullRootTake(3, 3, have, z));

    // the played roots: per world serial, the newest 32
    PlayedRoots pr;
    pr.Add(7, a);
    CHECK(pr.Has(7, a) && !pr.Has(7, b) && !pr.Has(8, a) && !pr.Has(7, z));
    pr.Add(7, a);  // once
    CHECK(pr.n == 1);
    pr.Add(7, z);  // zero is no root
    CHECK(pr.n == 1);
    pr.Add(8, b);  // another world (a load): the old roots mean nothing
    CHECK(pr.Has(8, b) && !pr.Has(8, a) && pr.n == 1);
    for (int i = 0; i < PlayedRoots::kMax; ++i) {
        std::uint8_t g[16] = {0x55, static_cast<std::uint8_t>(i + 1)};
        pr.Add(8, g);
    }
    CHECK(pr.n == PlayedRoots::kMax && !pr.Has(8, b));  // the oldest went
    std::uint8_t last[16] = {0x55, static_cast<std::uint8_t>(PlayedRoots::kMax)};
    CHECK(pr.Has(8, last));

    // the pull against the plan (the guest): a CUTPLAN for the pull's cut while it is placed waits 1 s, then the follow owns Sam
    CHECK(PullVsPlan(true, 5, 5, 300, false) == PullPlan::wait);
    CHECK(PullVsPlan(true, 5, 5, 300, true) == PullPlan::wait);
    CHECK(PullVsPlan(true, 5, 5, kPullPlanWaitMs + 1, true) == PullPlan::owns);
    // placed, the plan 1.5 s old, its follow not started (it waits on an area change, or was refused and held): the pull is not
    // ended and does not go back (pending); once the follow is held (its plan off) the pull's own watch runs again
    CHECK(PullVsPlan(true, 5, 5, 1500, false) == PullPlan::pending);
    CHECK(PullVsPlan(true, 5, 6, 3000, true) == PullPlan::none);  // a plan for another cut
    CHECK(PullVsPlan(false, 5, 5, 3000, true) == PullPlan::none);  // not placed (gating: the gate refuses for the plan; fired: lead_in)
    CHECK(PullVsPlan(true, 0, 0, 3000, true) == PullPlan::none);
    CutFollowIn fi;
    fi.local_guest = fi.host_save = fi.session = fi.in_world = true;
    fi.pull_placed = true;
    fi.plan_age_ms = 400;
    CHECK(CutFollowGate(fi).step == CutFollowStep::wait && std::strstr(CutFollowGate(fi).why, "the pull placed Sam"));
    fi.plan_age_ms = 1200;
    CHECK(CutFollowGate(fi).step == CutFollowStep::start);
    fi.pull_placed = false;
    fi.plan_age_ms = 400;
    CHECK(CutFollowGate(fi).step == CutFollowStep::start);
}

// GitHub issue #2 r5 stage 2: the Scene activation gate (cut_active_gate), the put-back (cut_follow_back), the pull's predicate (C7)
void TestActiveGate() {
    CutGoIn g;
    g.here = CutNetHere::absent;
    g.scene_known = true;
    g.radius_m = 30;
    g.dist_m = 3000;
    // the gate off: exactly the mission rule as before, whatever the activation says
    g.scene_active = 0;
    g.mission = 1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.mission = 0;
    g.scene_active = 1;
    CHECK(CutFollowNext(g).go == CutGo::hold && std::strstr(CutFollowNext(g).why, "mission is not in progress"));
    g.room_parent = true;
    g.mission = -1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.room_parent = false;
    // the gate on: (absent, inactive) -> held, no teleport, whatever the mission
    g.active_gate = true;
    g.scene_active = 0;
    for (int m = -1; m <= 1; ++m) {
        g.mission = m;
        CHECK(CutFollowNext(g).go == CutGo::hold && CutFollowNext(g).why == kWhySceneInactive);
    }
    CHECK(std::strcmp(kWhySceneInactive, "its Scene's condition is false here") == 0);
    g.dist_m = 10;  // within its radius too: an inactive Scene never streams its network in
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.dist_m = 3000;
    // stage 4: the mirror applies the host's facts: wait, not held
    g.mirror_pending_ms = 500;
    CHECK(CutFollowNext(g).go == CutGo::wait && std::strstr(CutFollowNext(g).why, "fact mirror"));
    g.mirror_pending_ms = 0;
    // (absent, active, mission 0) -> teleport (critic C7: the activation is the precise predicate)
    g.scene_active = 1;
    g.mission = 0;
    CHECK(CutFollowNext(g).go == CutGo::teleport && std::strstr(CutFollowNext(g).why, "activated here"));
    g.mission = 1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    g.dist_m = 20;  // within 40 m: it streams in
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.dist_m = -1;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.dist_m = 3000;
    // (unknown) -> today's rule
    g.scene_active = -1;
    g.mission = 0;
    CHECK(CutFollowNext(g).go == CutGo::hold && std::strstr(CutFollowNext(g).why, "mission is not in progress"));
    g.mission = 1;
    CHECK(CutFollowNext(g).go == CutGo::teleport && !std::strstr(CutFollowNext(g).why, "activated here"));
    g.mission = -1;
    CHECK(CutFollowNext(g).go == CutGo::teleport);
    // room_parent: never teleported; followed only when active here and Sam within its radius (or the network here)
    g.room_parent = true;
    for (int a = -1; a <= 1; ++a) {
        g.scene_active = a;
        CHECK(CutFollowNext(g).go == CutGo::hold);
    }
    g.scene_active = 1;
    g.dist_m = 20;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.scene_active = -1;
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.scene_active = 1;
    g.here = CutNetHere::present;
    CHECK(CutFollowNext(g).go == CutGo::start);
    g.here = CutNetHere::absent;
    g.room_parent = false;
    g.dist_m = 3000;
    // after the follow's own teleport: wait for the stream-in as before (no hold on a transient read)
    g.tried = true;
    g.scene_active = 0;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.tried = false;
    // the scene not in this world: held as before
    g.scene_known = false;
    g.scene_active = 1;
    CHECK(CutFollowNext(g).go == CutGo::hold && std::strstr(CutFollowNext(g).why, "not in this world"));

    // the put-back: only after an own teleport, never once her copy started, never a chain plan, never while the pull owns Sam
    CutBackIn b;
    b.enabled = true;
    b.saved = true;
    CHECK(!CutFollowBack(b).back && std::strstr(CutFollowBack(b).why, "did not move"));
    b.teleported = true;
    CHECK(CutFollowBack(b).back);
    b.enabled = false;
    CHECK(!CutFollowBack(b).back && std::strcmp(CutFollowBack(b).why, "cut_follow_back=0") == 0);
    b.enabled = true;
    b.started = true;
    CHECK(!CutFollowBack(b).back);
    b.started = false;
    b.chain = true;
    CHECK(!CutFollowBack(b).back);
    b.chain = false;
    b.pull_owns = true;
    CHECK(!CutFollowBack(b).back && std::strstr(CutFollowBack(b).why, "pull"));
    b.pull_owns = false;
    b.saved = false;  // no pose, or another world (a load)
    CHECK(!CutFollowBack(b).back);
    b.saved = true;
    CHECK(CutFollowBack(b).back);
    static_assert(kCutBackTries == 6 && kCutBackRetryMs == 1000, "the put-back tries the pull's way back's schedule");

    // the pull (C7): the kind 1 root's Scene activation replaces its mission test
    CutPullIn in;
    in.enabled = in.session = in.link_up = in.place_ok = true;
    in.partner_kind = 1;
    in.dist_m = 112;
    in.partner_area = in.local_area = 0;
    in.kind1 = true;
    in.root_zero = false;
    in.root_found = in.root_shared = in.root_story = in.root_positional = in.root_reviewed = true;
    in.root_cls = 0;
    in.age_ms = 200;
    in.mission = 0;
    in.scene_active = 1;  // the gate off: the mission rule
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission is not in progress"));
    in.active_gate = true;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.scene_active = 0;
    in.mission = 1;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "its Scene's condition is false here"));
    in.scene_active = -1;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.mission = 0;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission is not in progress"));
    in.mission = 1;
    in.scene_active = 1;
    in.room_parent = true;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "private room"));
    in.room_parent = false;
    // ... and the host's fallback (her CUTASK's row in his world)
    in.partner_kind = 0;
    in.from_ask = true;
    in.mission = 0;
    in.scene_active = 1;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.scene_active = 0;
    in.mission = 1;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "condition is false"));
    in.active_gate = false;
    CHECK(CutPullGate(in).step == PullStep::go);
    in.mission = 0;
    CHECK(CutPullGate(in).step == PullStep::no && std::strstr(CutPullGate(in).why, "mission is not in progress"));
}

// GitHub issue #2 r5 stage 3: CAPS3 and RESYNC (exact sizes, pads, reasons), the ask's decision table, the stuck-copy escape.
void TestResyncWire() {
    std::uint8_t b[kScnMax];
    // the four r5 types have one fixed size each (critic C1)
    CHECK(ScnSizeOf(kScnCaps3) == 16 && ScnSizeOf(kScnFacts) == 60 && ScnSizeOf(kScnFactReq) == 12 && ScnSizeOf(kScnResync) == 16);
    static_assert(kScnCaps3 == 17 && kScnFacts == 18 && kScnFactReq == 19 && kScnResync == 20 && kScnFactsSize <= kScnMax, "the r5 types");
    for (std::uint8_t t = 0; t <= kScnResync; ++t) CHECK(ScnSizeOf(t) >= kScnHeader && ScnSizeOf(t) <= kScnMax);
    // CAPS3: round trip, unknown bits kept, the reserved word
    std::uint32_t c3 = 0;
    std::size_t n = EncodeCaps3(9, kCap3Resync | 0x100u, b, sizeof(b));
    CHECK(n == kScnCaps3Size && DecodeCaps3(b, n, c3) && c3 == (kCap3Resync | 0x100u));
    CHECK(b[5] == kScnCaps3 && b[8] == kCap3Resync && b[9] == 1);
    ScnHeader h;
    CHECK(DecodeScnHeader(b, n, h) && h.type == kScnCaps3 && h.seq == 9);
    b[12] = 1;
    CHECK(!DecodeCaps3(b, n, c3));
    b[12] = 0;
    CHECK(!DecodeCaps3(b, n - 1, c3) && !DecodeCaps3(b, n + 1, c3));  // truncated / padded: refused by the header's size
    std::uint32_t c2 = 0;
    CHECK(!DecodeCaps(b, n, c2));  // a CAPS3 is no CAPS
    CHECK(EncodeCaps3(1, 0, b, kScnCaps3Size - 1) == 0);
    static_assert(kCap3Known == 0x395BFFF && kCap3SetsLang == 0x800000 && (kCap3Known & 0x600000u) == 0 && kCap3DeliveryGroup == 0x40000 && kCap3OrderRelay == 0x80000 && (kCap3Known & kCap3OrderRelay) == 0 &&
                      Caps3ForSecondGuest(kCap3DeliveryGroup) == 0 && Caps3ForSecondGuest(kCap3OrderRelay) == 0 && kCap3FactMirror == 1 && kCap3Resync == 2 && kCap3Force == 4 && kCap3MovieFollow == 8 &&
                      kCap3FriendlyFireRule == 0x10 && kCap3FriendlyFireOn == 0x20 && kCap3CarrierRide == 0x40 && kCap3VisitLike == 0x80 &&
                      kCap3EnemyVitals == 0x100 && kCap3BtHealth == 0x200 && kCap3CarrierGuard == 0x800 &&
                      kCap3LostTake == 0x400 && kCap3DeliveryLikes == 0x1000 && kCap3GuestState == 0x2000 && kCap3CargoCarry == 0x8000 && kCap3GuestPack == 0x100000 &&
                      kCap3CargoDrop == 0x10000 && kCap3HoldKeep == 0x20000 && (kCap3Known & kCap3HoldKeep) == 0,
                  "the caps3 bits (round 50's shared allocation: 0x4000 orders2 is not in this build yet; r15 B1: 0x8000 CARRY; r15 B4: 0x100000 the guest's pack; "
                  "r15 B2: 0x10000 cargo_drop, 0x20000 hold_keep allocated but not built)");
    // r15 (B2): the cargo_drop bit is masked for a second guest (BAG1 13 / 18-20 are host <-> first guest only)
    static_assert(Caps3ForSecondGuest(kCap3CargoDrop) == 0 && Caps3ForSecondGuest(kCap3HoldKeep) == 0, "the B2 bits are the first guest's");
    static_assert((kCap3Known & 0x4000u) == 0, "0x4000 stays reserved for orders2");
    // r15 (critique 17): a second guest's slot never sees a cargo bit from 0x8000 up; every older bit passes unchanged
    static_assert(Caps3ForSecondGuest(kCap3Known) == (kCap3Known & 0x7FFFu) && Caps3ForSecondGuest(kCap3CargoCarry) == 0, "the second guest's mask");
    CHECK(Caps3ForSecondGuest(0xFFFFFFFFu) == 0x7FFFu);
    CHECK(Caps3ForSecondGuest(kCap3LostTake | kCap3GuestState | kCap3CargoCarry | 0x10000u | 0x400000u) == (kCap3LostTake | kCap3GuestState));
    CHECK(Caps3ForSecondGuest(kCap3Known & 0x7FFFu) == (kCap3Known & 0x7FFFu));
    static_assert((kCap3FirstGuestOnly & kCap3CargoCarry) && !(kCap3FirstGuestOnly & 0x4000u), "the cargo bits are the first guest's");
    // r15 (B4): the pack bit is masked for a second guest too (her pack line is the first guest's only, like every r15 bit)
    static_assert(Caps3ForSecondGuest(kCap3GuestPack) == 0 && (kCap3Known & kCap3GuestPack) && (kCap3GuestPack & 0x7FFFu) == 0, "the pack bit");
    // round 18 (B3b): the SETS language bit, first guest only (a second guest gets no language note)
    static_assert(Caps3ForSecondGuest(kCap3SetsLang) == 0 && (kCap3Known & kCap3SetsLang) && (kCap3SetsLang & kCap3FirstGuestOnly), "the language bit");
    // round 20: both players' damage to a gazer (BTDM) and the Octopus of the catcher link: BTS1 / BHT1, the first guest only
    static_assert(kCap3BtDamage == 0x1000000 && kCap3OctopusLink == 0x2000000 && (kCap3Known & kCap3BtDamage) && (kCap3Known & kCap3OctopusLink) &&
                      Caps3ForSecondGuest(kCap3BtDamage | kCap3OctopusLink) == 0,
                  "the round 20 bits");
    // RESYNC
    ResyncMsg m;
    m.cut_no = 0x01020304u;
    m.reason = ResyncReason::stuck;
    n = EncodeResync(3, m, b, sizeof(b));
    ResyncMsg r;
    CHECK(n == kScnResyncSize && DecodeResync(b, n, r) && r.cut_no == 0x01020304u && r.reason == ResyncReason::stuck);
    CHECK(b[5] == kScnResync && b[8] == 4 && b[11] == 1 && b[12] == 5 && b[13] == 0 && b[14] == 0 && b[15] == 0);
    b[14] = 1;
    CHECK(!DecodeResync(b, n, r));
    b[14] = 0;
    b[12] = 0;
    CHECK(!DecodeResync(b, n, r));  // reason 0
    b[12] = kResyncReasonMax + 1;
    CHECK(!DecodeResync(b, n, r));  // an unknown reason
    b[12] = static_cast<std::uint8_t>(ResyncReason::all);
    CHECK(DecodeResync(b, n, r) && r.reason == ResyncReason::all);
    CHECK(!DecodeResync(b, n - 1, r) && !DecodeResync(b, 12, r));
    m.reason = ResyncReason::none;
    CHECK(EncodeResync(1, m, b, sizeof(b)) == 0);
    m.reason = ResyncReason::forced;
    CHECK(EncodeResync(1, m, b, kScnResyncSize - 1) == 0);
    for (int k = 1; k <= kResyncReasonMax; ++k) CHECK(std::strcmp(ResyncReasonName(static_cast<ResyncReason>(k)), "?") != 0);
    // an older build's view of the new types: unknown to its header decoder (simulated: type 21 has no size here either)
    std::uint8_t u[16] = {'S', 'C', 'N', '1', 1, 21, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    // FACTS / FACTREQ (stage 4's) have their sizes now: a wrong size is refused
    u[5] = kScnFacts;
    CHECK(!DecodeScnHeader(u, sizeof(u), h));
    u[5] = kScnFactReq;
    CHECK(!DecodeScnHeader(u, sizeof(u), h) && DecodeScnHeader(u, 12, h) && h.type == kScnFactReq);
}

// GitHub issue #2 r5 stage 4: FACTS (2 bits per allow-list index, unknowns; the int page) and FACTREQ
void TestFactsWire() {
    FactsMsg m;
    m.crc = 0x9e75c079u;
    m.kind = 0;
    for (int i = 0; i < kFactsPageBools; ++i) FactsSetBool(m, i, static_cast<std::uint8_t>(i % 3));
    std::uint8_t b[kScnFactsSize + 4];
    const std::size_t n = EncodeFacts(7, m, b, sizeof(b));
    CHECK(n == kScnFactsSize);
    FactsMsg r;
    CHECK(DecodeFacts(b, n, r) && r.crc == m.crc && r.kind == 0 && r.page == 0);
    bool all = true;
    for (int i = 0; i < kFactsPageBools; ++i) all = all && FactsBool(r, i) == i % 3;
    CHECK(all);
    CHECK(FactsBool(r, -1) == kFactUnknown && FactsBool(r, kFactsPageBools) == kFactUnknown);
    FactsSetBool(m, 5, kFactTrue);
    FactsSetBool(m, 5, kFactFalse);  // a set replaces both bits
    CHECK(FactsBool(m, 5) == kFactFalse && FactsBool(m, 4) == 4 % 3 && FactsBool(m, 6) == 6 % 3);
    // truncated / wrong type / bad kind
    CHECK(!DecodeFacts(b, n - 1, r));
    b[5] = kScnFactReq;
    CHECK(!DecodeFacts(b, n, r));
    m.kind = 2;
    CHECK(EncodeFacts(1, m, b, sizeof(b)) == 0);
    CHECK(EncodeFacts(1, FactsMsg{}, b, kScnFactsSize - 1) == 0);
    // the int page: n x (u16 index, i32 value), zero padded
    FactsMsg im;
    im.crc = 1;
    im.kind = 1;
    im.n = 2;
    im.idx[0] = 9, im.val[0] = 123456;
    im.idx[1] = 300, im.val[1] = -5;
    CHECK(EncodeFacts(1, im, b, sizeof(b)) == kScnFactsSize);
    CHECK(DecodeFacts(b, kScnFactsSize, r) && r.kind == 1 && r.n == 2 && r.idx[0] == 9 && r.val[0] == 123456 && r.idx[1] == 300 && r.val[1] == -5);
    b[kScnFactsSize - 1] = 1;  // the padding is zero
    CHECK(!DecodeFacts(b, kScnFactsSize, r));
    im.n = kFactsIntsMax + 1;
    CHECK(EncodeFacts(1, im, b, sizeof(b)) == 0);
    im.n = kFactsIntsMax;
    for (int k = 0; k < kFactsIntsMax; ++k) im.idx[k] = static_cast<std::uint16_t>(k), im.val[k] = k * 1000;
    CHECK(EncodeFacts(1, im, b, sizeof(b)) == kScnFactsSize && DecodeFacts(b, kScnFactsSize, r) && r.n == kFactsIntsMax && r.val[6] == 6000);
    b[8 + 4 + 2] = kFactsIntsMax + 1;  // a count past the page
    CHECK(!DecodeFacts(b, kScnFactsSize, r));
    // FACTREQ
    std::uint32_t crc = 0;
    CHECK(EncodeFactReq(3, 0xABCDEF01u, b, sizeof(b)) == kScnFactReqSize && DecodeFactReq(b, kScnFactReqSize, crc) && crc == 0xABCDEF01u);
    CHECK(EncodeFactReq(3, 1, b, kScnFactReqSize - 1) == 0 && !DecodeFactReq(b, kScnFactReqSize - 1, crc));
    // an unknown 2-bit value 3 decodes as is (the guest treats anything but false / true as unknown)
    FactsMsg z;
    z.bits[0] = 0xFF;
    CHECK(FactsBool(z, 0) == 3);
}

void TestResyncDecide() {
    ResyncIn in;
    in.enabled = true;
    in.peer = true;
    // nothing diverged: no ask; the mirror alone converges (critic C8)
    CHECK(ResyncDecide(in).reason == ResyncReason::none && !ResyncDecide(in).send);
    in.mirrored = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::none && std::strstr(ResyncDecide(in).why, "converges"));
    in.mirror_hard = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::mirrored && ResyncDecide(in).send);
    in.mirror_hard = in.mirrored = false;
    in.all = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::all && ResyncDecide(in).send);
    in.diff_moved = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::diff);
    in.teleport_mission_off = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::teleport);
    in.mirror_hard = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::mirrored);
    in.stuck = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::stuck);
    in.forced = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::forced && ResyncDecide(in).send);
    // the gates: once per host cut, the key, the host's caps3
    in.sent = true;
    CHECK(ResyncDecide(in).reason == ResyncReason::forced && !ResyncDecide(in).send && std::strstr(ResyncDecide(in).why, "already"));
    in.sent = false;
    in.enabled = false;
    CHECK(!ResyncDecide(in).send && std::strstr(ResyncDecide(in).why, "cut_resync=0"));
    in.enabled = true;
    in.peer = false;
    CHECK(!ResyncDecide(in).send && std::strstr(ResyncDecide(in).why, "does not take RESYNC"));
}

void TestCutStuck() {
    CutStuckIn in;
    in.stuck_s = 15;
    in.her_running = true;
    in.his_begin_ms = 10000;
    in.her_start_ms = 12500;   // her copy began 2.5 s after his
    in.now = 20000;
    // his cut still on: wait
    CHECK(CutStuck(in) == CutStuckStep::wait);
    in.his_end_ms = 19000;     // he skipped after 9 s
    CHECK(CutStuckDeadline(in) == 19000 + 2500 + 15000);
    in.now = 36000;
    CHECK(CutStuck(in) == CutStuckStep::wait);   // 15 s after his end, but her start lag of 2.5 s still runs (critic C13)
    in.now = 36500;
    CHECK(CutStuck(in) == CutStuckStep::skip);
    // a linked copy is never skipped (a chain's next network linked with his)
    in.linked = true;
    CHECK(CutStuck(in) == CutStuckStep::wait);
    in.linked = false;
    // her copy is over: nothing
    in.her_running = false;
    CHECK(CutStuck(in) == CutStuckStep::none);
    in.her_running = true;
    // her copy began before his (no lag): his end + stuck_s
    in.her_start_ms = 9000;
    CHECK(CutStuckDeadline(in) == 19000 + 15000);
    // his begin unknown: no lag either
    in.his_begin_ms = 0;
    in.her_start_ms = 12500;
    CHECK(CutStuckDeadline(in) == 34000);
    // 0: log only, once (the deadline with the default)
    in.stuck_s = 0;
    in.now = 34000;
    CHECK(CutStuck(in) == CutStuckStep::log_only);
    in.told = true;
    CHECK(CutStuck(in) == CutStuckStep::none);
    in.told = false;
    in.stuck_s = 15;
    // after the skip: still in a cutscene 5 s later -> unskippable, once; never a second skip
    in.skipped = true;
    in.skip_ms = 34000;
    in.now = 38000;
    CHECK(CutStuck(in) == CutStuckStep::none);
    in.now = 39000;
    CHECK(CutStuck(in) == CutStuckStep::unskippable);
    in.told = true;
    CHECK(CutStuck(in) == CutStuckStep::none);
    in.now = 99000;
    CHECK(CutStuck(in) == CutStuckStep::none);
}

// r5 review finding 1: a followed run whose plan was replaced is ended by its own watch (CutOrphan), and a containment whose copy's
// end never came ends on a world change or at its cap (ContainStale)
void TestCutOrphan() {
    CutOrphanIn in;
    CHECK(CutOrphan(in) == CutOrphanStep::none);  // no run
    in.on = true;
    in.her_start_ms = 10000;
    in.now = 20000;
    in.watched = true;
    CHECK(CutOrphan(in) == CutOrphanStep::none);  // GuestPlayTick watches it
    in.watched = false;
    in.her_running = true;
    CHECK(CutOrphan(in) == CutOrphanStep::wait);  // her copy still plays: its end comes later
    in.her_running = false;
    in.idle_since_ms = 19000;
    CHECK(CutOrphan(in) == CutOrphanStep::wait);  // idle 1 s: not yet
    in.now = 21000;
    CHECK(CutOrphan(in) == CutOrphanStep::close); // idle 2 s: ended
    in.idle_since_ms = 0;
    CHECK(CutOrphan(in) == CutOrphanStep::wait);  // not idle
    in.her_running = true;
    in.now = in.her_start_ms + kCutOrphanCapMs;
    CHECK(CutOrphan(in) == CutOrphanStep::close); // the 10 min watch
    in.ended = true;
    CHECK(CutOrphan(in) == CutOrphanStep::none);
    CHECK(!ContainStale(false, false, 1, 2, 0, 1e9));
    CHECK(!ContainStale(true, true, 1, 2, 0, 1e9));
    CHECK(!ContainStale(true, false, 1, 1, 1000, 1000 + kContainCapMs - 1));
    CHECK(ContainStale(true, false, 1, 2, 1000, 1001));                 // her world was replaced
    CHECK(ContainStale(true, false, 1, 1, 1000, 1000 + kContainCapMs)); // its cap
}

// Round 18 (B1, cut_dead_escape): the dead copy (her followed copy died with no sequence and her game kept a Cutscene request)
void TestCutDead() {
    CutDeadIn in;
    in.on = true;
    CHECK(CutDead(in) == CutDeadStep::none);  // no copy
    // the report-3 timeline: her copy started 55.0 s, its watch ended 55.28 s (bound no, frames 0, no root), gs 0x40 for good
    in.copy = true;
    in.gs_cut = true;
    in.leaked = true;
    in.watch_ended = true;
    in.end_ms = 55280;
    in.now = 56000;
    CHECK(CutDead(in) == CutDeadStep::wait);  // 0.7 s quiet: not yet
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::none);
    in.now = 57300;
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::quiet);
    CHECK(CutDead(in) == CutDeadStep::act);   // 2.0 s quiet: the drop
    // after the act: cleared -> done; still raised 3 s after it -> the fallback, once
    in.acted = true;
    in.act_ms = 57300;
    in.now = 58000;
    CHECK(CutDead(in) == CutDeadStep::wait);
    in.leaked = false;                        // the ids are gone but gs stays: the fallback still comes
    in.now = 57300 + kCutDeadClearMs;
    CHECK(CutDead(in) == CutDeadStep::quit);
    in.quit_done = true;
    CHECK(CutDead(in) == CutDeadStep::wait);  // never twice
    in.gs_cut = false;
    CHECK(CutDead(in) == CutDeadStep::done);
    // a copy that bound and ended cleanly: gs clear -> none
    CutDeadIn ok;
    ok.on = true;
    ok.copy = true;
    ok.bound_ever = true;
    ok.root_ever = true;
    ok.frame_max = 1771;
    ok.watch_ended = true;
    ok.end_ms = 1000;
    ok.now = 9000;
    ok.leaked = true;
    CHECK(CutDead(ok) == CutDeadStep::none);
    // a played copy (a chain) with a leaked id: never the 2 s quiet; acted on the host's skip / the stuck deadline / the cap
    ok.gs_cut = true;
    CHECK(CutDeadPlayed(ok));
    CHECK(CutDead(ok) == CutDeadStep::wait);
    ok.host_skip = true;
    CHECK(CutDeadTriggerOf(ok) == CutDeadTrigger::host_skip);
    CHECK(CutDead(ok) == CutDeadStep::act);
    ok.host_skip = false;
    ok.stuck_due = true;
    CHECK(CutDeadTriggerOf(ok) == CutDeadTrigger::stuck);
    CHECK(CutDead(ok) == CutDeadStep::act);
    ok.stuck_due = false;
    ok.cap_due = true;
    CHECK(CutDeadTriggerOf(ok) == CutDeadTrigger::cap);
    CHECK(CutDead(ok) == CutDeadStep::act);
    // ... but with a root (or Sam bound) THIS tick: never touched, whatever the owner walk says
    ok.root_now = true;
    CHECK(CutDead(ok) == CutDeadStep::none);
    ok.root_now = false;
    // a played copy whose set holds only ids a live network owns: nothing of hers (the stuck-copy escape's own LocalSkip)
    ok.leaked = false;
    CHECK(CutDead(ok) == CutDeadStep::wait);
    // a never-played copy whose network is still registered (no watch end): waits for the host's skip / stuck / cap
    CutDeadIn reg;
    reg.on = true;
    reg.copy = true;
    reg.gs_cut = true;
    reg.leaked = true;
    reg.now = 600000;
    CHECK(CutDead(reg) == CutDeadStep::wait);
    reg.host_skip = true;
    CHECK(CutDead(reg) == CutDeadStep::act);
    reg.host_skip = false;
    reg.stuck_due = true;
    CHECK(CutDead(reg) == CutDeadStep::act);
    reg.stuck_due = false;
    reg.cap_due = true;
    CHECK(CutDead(reg) == CutDeadStep::act);
    // a terminal (or any excluded state): wait
    reg.excluded = true;
    CHECK(CutDead(reg) == CutDeadStep::wait);
    CHECK(CutDeadExcluded(1ull << 0) && CutDeadExcluded(1ull << 1) && CutDeadExcluded(1ull << 3) && CutDeadExcluded(1ull << 30) && CutDeadExcluded(1ull << 39));
    CHECK(CutDeadExcluded(1ull << 18) && CutDeadExcluded(1ull << 22) && CutDeadExcluded(1ull << 26) && CutDeadExcluded(1ull << 29));
    CHECK(CutDeadExcluded(1ull << 9) && CutDeadExcluded(1ull << 13) && CutDeadExcluded(1ull << 14) && CutDeadExcluded(1ull << 17));
    CHECK(!CutDeadExcluded(0x40) && !CutDeadExcluded(1ull << 19) && !CutDeadExcluded(1ull << 35));
    CHECK(CutDeadGsCut(0x40) && CutDeadGsCut(1ull << 19) && !CutDeadGsCut(1ull << 18) && !CutDeadGsCut(0));
    reg.excluded = false;
    // cut_dead_escape=0: the log-only line once
    reg.on = false;
    CHECK(CutDead(reg) == CutDeadStep::log_only);
    reg.told = true;
    CHECK(CutDead(reg) == CutDeadStep::wait);
    CHECK(std::strcmp(CutDeadTriggerName(CutDeadTrigger::quiet), "quiet 2 s") == 0);
    CHECK(std::strcmp(CutDeadTriggerName(CutDeadTrigger::host_skip), "the host's skip") == 0);
    // review fix: while a chain may go on (a plan of the same host cut waits to start here, or the host is in it with no root yet)
    // the quiet trigger waits kCutDeadChainHoldMs instead of 2 s; the strong triggers are not held
    CutDeadIn ch;
    ch.on = true;
    ch.copy = true;
    ch.gs_cut = true;
    ch.leaked = true;
    ch.watch_ended = true;
    ch.end_ms = 10000;
    ch.chain_wait = true;
    ch.now = 10000 + kCutDeadQuietMs;
    CHECK(CutDeadTriggerOf(ch) == CutDeadTrigger::none && CutDead(ch) == CutDeadStep::wait);
    ch.now = 10000 + kCutDeadChainHoldMs - 1;
    CHECK(CutDead(ch) == CutDeadStep::wait);
    ch.now = 10000 + kCutDeadChainHoldMs;
    CHECK(CutDeadTriggerOf(ch) == CutDeadTrigger::quiet_chain && CutDead(ch) == CutDeadStep::act);  // a plan that never starts: the drop still comes
    CHECK(std::strncmp(CutDeadTriggerName(CutDeadTrigger::quiet_chain), "quiet 15 s", 10) == 0);
    ch.now = 10000 + kCutDeadQuietMs;
    ch.host_skip = true;
    CHECK(CutDead(ch) == CutDeadStep::act);
    ch.host_skip = false;
    ch.chain_wait = false;
    CHECK(CutDead(ch) == CutDeadStep::act);  // nothing pending: the 2 s quiet as before
    static_assert(kCutDeadChainHoldMs > kCutDeadQuietMs, "the chain hold is longer than the quiet");
}

// Round 19 (B2, cut_stall_rescue): the chained-sequence stall (the tester's host cut #2: her refused Order 3 completion at the end of
// her own s00810, then 150 s rootless and black), the soft triggers, the window, the re-open, the cleared line
void TestCutStall() {
    // the stall's ticks (critique K7): rootless in a cutscene state, never excluded, never a results screen
    CHECK(CutStallCounts(true, false, 0x40));
    CHECK(!CutStallCounts(false, false, 0));                        // no cutscene state
    CHECK(!CutStallCounts(true, true, 0x40));                       // a root or Sam bound
    CHECK(!CutStallCounts(true, false, 0x40 | (1ull << 18)));       // a movie (her s00900)
    CHECK(!CutStallCounts(true, false, 0x40 | (1ull << 22)));       // her 0.6 s Loading at 815.89
    CHECK(!CutStallCounts(true, false, 0x40 | 0x8 | (1ull << 39))); // the playable private room
    CHECK(!CutStallCounts(true, false, 0x40 | kGsResult));          // a results screen draws something
    // review fix (r19): the game's own in-game cutscene (rootless, unbound by design: the tester's 0x800080000 at 683.4 s) is
    // never a stall, alone or with Cutscene: no soft trigger can end it
    CHECK(!CutStallCounts(true, false, 0x800080000ull));
    CHECK(!CutStallCounts(true, false, 1ull << 19));
    CHECK(!CutStallCounts(true, false, 0x40 | (1ull << 19)));
    CHECK(CutStallCounts(true, false, 0x40 | (1ull << 35)));        // bit 35 alone with Cutscene still counts
    {
        // ... so its rootless_since stays 0 through a 60 s in-game cutscene, and no soft trigger is due on it
        double since = 0;
        for (double t = 683437; t < 743437; t += 250) since = CutStallSince(since, CutStallCounts(true, false, 0x800080000ull), t);
        CHECK(since == 0);
        CutStallIn ig;
        ig.run_open = true;
        ig.rootless_since = since;
        ig.refused_seen = true;
        ig.refused_ms = 690000;
        ig.now = 743437;
        CHECK(!CutStallRefusedDue(ig));
        ig.plan_waits = ig.plan_here = true;
        CHECK(!CutStallNextDue(ig));
        CHECK(!CutStallHostMovedDue(true, true, true, since, 743437));
    }
    CHECK(CutStallSince(0, true, 816530) == 816530);
    CHECK(CutStallSince(816530, true, 820000) == 816530);
    CHECK(CutStallSince(816530, false, 820000) == 0);
    // the tester's timeline: rootless from 816.53 (after her load), the refusal 816.765 -> due 824.765 (8 s after the refusal)
    CutStallIn si;
    si.run_open = true;
    si.rootless_since = 816530;
    si.refused_seen = true;
    si.refused_ms = 816765;
    si.now = 824700;
    CHECK(!CutStallRefusedDue(si));
    si.now = 824765;
    CHECK(CutStallRefusedDue(si));
    si.run_open = false;
    CHECK(!CutStallRefusedDue(si));  // no run of hers open
    si.run_open = true;
    si.rootless_since = 0;
    CHECK(!CutStallRefusedDue(si));  // a root appeared (a legit next network): never due while it plays
    si.rootless_since = 830000;      // ... and its rootless gap later counts from its own start
    si.now = 837999;
    CHECK(!CutStallRefusedDue(si));
    si.now = 838000;
    CHECK(CutStallRefusedDue(si));
    // a refusal 40 s before the stall began is not this stall's (K8)
    si.rootless_since = 900000;
    si.refused_ms = 860000;
    si.now = 990000;
    CHECK(!CutStallRefusedDue(si));
    si.refused_ms = 900000 - kCutStallRefusedBeforeMs;  // exactly 30 s before: counts (the stall's start + 8 s)
    si.now = 908000;
    CHECK(CutStallRefusedDue(si));
    si.refused_seen = false;
    CHECK(!CutStallRefusedDue(si));  // no refusal in this copy
    static_assert(kCutStallRefusedMs > 5900, "longer than the longest legit rootless streaming measured (r18: 5.9 s)");
    // S4: the host's next plan meets the stall (3 s), its network waiting in her registry
    CutStallIn ni;
    ni.run_open = true;
    ni.rootless_since = 816530;
    ni.plan_waits = true;
    ni.plan_here = true;
    ni.now = 816530 + kCutStallNextMs - 1;
    CHECK(!CutStallNextDue(ni));
    ni.now = 835800;  // the tester's row 12 plan
    CHECK(CutStallNextDue(ni));
    ni.plan_here = false;  // absent / unknown / her own chain plays it (never): not due
    CHECK(!CutStallNextDue(ni));
    ni.plan_here = true;
    ni.plan_waits = false;
    CHECK(!CutStallNextDue(ni));
    ni.plan_waits = true;
    ni.rootless_since = 0;
    CHECK(!CutStallNextDue(ni));
    // run 20261220-123045: row 59's rootless network (never played) met by the host's row 48 plan 14.2 s in: never due
    ni.rootless_since = 47656;
    ni.now = 61859;
    ni.played = false;
    ni.watch_running = true;
    CHECK(!CutStallNextDue(ni));
    ni.played = true;  // a played copy whose watch still runs (wait point c): 15 s, not 3 s
    CHECK(!CutStallNextDue(ni));
    ni.now = 47656 + kCutDeadChainHoldMs;
    CHECK(CutStallNextDue(ni));
    ni.watch_running = false;  // her watch over (wait points a / b): 3 s
    ni.now = 47656 + kCutStallNextMs;
    CHECK(CutStallNextDue(ni));
    ni.played = false;
    CHECK(!CutStallNextDue(ni));
    // review fix (r19): a chain plan (the next network of the cut she follows) waits 15 s even with her watch over: a helper
    // network of her own chain may hold a rootless request while that network still waits in its loop
    ni.played = true;
    ni.chain = true;
    ni.now = 47656 + kCutStallNextMs;
    CHECK(!CutStallNextDue(ni));
    ni.now = 47656 + kCutDeadChainHoldMs - 1;
    CHECK(!CutStallNextDue(ni));
    ni.now = 47656 + kCutDeadChainHoldMs;
    CHECK(CutStallNextDue(ni));
    ni.chain = false;
    // S4 with no plan: the host's root moved on (a level test) and she is stalled 15 s (K13)
    CHECK(!CutStallHostMovedDue(true, true, true, 100000, 100000 + 3000));
    CHECK(!CutStallHostMovedDue(true, true, true, 100000, 100000 + kCutDeadChainHoldMs - 1));
    CHECK(CutStallHostMovedDue(true, true, true, 100000, 100000 + kCutDeadChainHoldMs));
    CHECK(!CutStallHostMovedDue(true, true, false, 100000, 200000));
    CHECK(!CutStallHostMovedDue(false, true, true, 100000, 200000));
    CHECK(!CutStallHostMovedDue(true, false, true, 100000, 200000));  // never played (row 59's rootless network): r18's
    // the start window (K11): 15 s for a chain plan or a stall; a non-chain plan during her own real cutscene keeps 3 s
    CHECK(CutStallWindowMs(true, true, false, kCutFollowStartMs, 15) == 15000);
    CHECK(CutStallWindowMs(true, false, true, kCutFollowStartMs, 15) == 15000);
    CHECK(CutStallWindowMs(true, false, false, kCutFollowStartMs, 15) == kCutFollowStartMs);
    CHECK(CutStallWindowMs(false, true, true, kCutFollowStartMs, 15) == kCutFollowStartMs);  // cut_stall_rescue=0: as v1.0.14
    CHECK(CutStallWindowMs(true, true, true, kForceNetMs, 15) == kForceNetMs);              // the other windows unchanged
    CHECK(CutStallWindowMs(true, true, true, kCutFollowStartMs, 2) == kCutFollowStartMs);   // never shorter
    // the soft triggers in CutDead: a played copy (row 11 bound, 4546 frames), stalled; refused -> act
    CutDeadIn in;
    in.on = true;
    in.soft_on = true;
    in.copy = true;
    in.root_ever = in.bound_ever = true;
    in.frame_max = 4546;
    in.gs_cut = true;
    in.leaked = true;
    in.droppable = true;
    in.now = 824765;
    CHECK(CutDead(in) == CutDeadStep::wait);  // no trigger yet: a played copy never takes the quiet ones
    in.refused_due = true;
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::refused && CutDeadSoft(CutDeadTrigger::refused));
    CHECK(CutDead(in) == CutDeadStep::act);
    CHECK(std::strcmp(CutDeadTriggerName(CutDeadTrigger::refused), "her game's refused order completion") == 0);
    CHECK(std::strcmp(CutDeadTriggerName(CutDeadTrigger::next_plan), "the host's next cutscene") == 0);
    // the guards stay first: a root this tick, an excluded state (a movie), nothing of hers
    in.root_now = true;
    CHECK(CutDead(in) == CutDeadStep::none);
    in.root_now = false;
    in.excluded = true;
    CHECK(CutDead(in) == CutDeadStep::wait);
    in.excluded = false;
    in.leaked = false;
    CHECK(CutDead(in) == CutDeadStep::wait);
    in.leaked = true;
    // K9a: nothing droppable (maps unread, > 4 ids, all owned): no act, its own step (the caller spends the soft triggers)
    in.droppable = false;
    CHECK(CutDead(in) == CutDeadStep::soft_none);
    in.soft_spent = true;
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::none && CutDead(in) == CutDeadStep::wait);
    in.soft_spent = false;
    in.droppable = true;
    // cut_stall_rescue=0 (or cut_dead_escape=0): logged once
    in.soft_on = false;
    CHECK(CutDead(in) == CutDeadStep::log_only);
    in.told = true;
    CHECK(CutDead(in) == CutDeadStep::wait);
    in.told = false;
    in.soft_on = true;
    in.on = false;
    CHECK(CutDead(in) == CutDeadStep::log_only);
    in.on = true;
    // next_plan after refused; the strong triggers first
    in.refused_due = false;
    in.next_due = true;
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::next_plan && CutDead(in) == CutDeadStep::act);
    in.stuck_due = true;
    CHECK(CutDeadTriggerOf(in) == CutDeadTrigger::stuck && !CutDeadSoft(CutDeadTrigger::stuck));
    in.stuck_due = false;
    // K9b: a soft act that does not clear: soft_failed (never quit) 3 s after
    in.acted = true;
    in.soft_act = true;
    in.act_ms = 824765;
    in.now = 824765 + kCutDeadClearMs - 1;
    CHECK(CutDead(in) == CutDeadStep::wait);
    in.now = 824765 + kCutDeadClearMs;
    CHECK(CutDead(in) == CutDeadStep::soft_failed);
    // ... the caller resets the act and spends the soft triggers; then the stuck trigger acts and may quit as before
    in.acted = false;
    in.soft_act = false;
    in.soft_spent = true;
    CHECK(CutDead(in) == CutDeadStep::wait);  // next_due spent: nothing
    in.stuck_due = true;
    in.droppable = false;                     // the strong triggers never need the soft pre-check
    CHECK(CutDead(in) == CutDeadStep::act);
    in.acted = true;
    in.act_ms = 990000;
    in.now = 990000 + kCutDeadClearMs;
    CHECK(CutDead(in) == CutDeadStep::quit);
    in.gs_cut = false;
    CHECK(CutDead(in) == CutDeadStep::done);
    // S5: the re-open of a plan held at a wait point
    CutReopenIn ri;
    CHECK(CutReopen(ri) == CutReopenStep::none);  // nothing held
    ri.held = true;
    ri.on = true;
    ri.world_same = ri.plan_newest = ri.his_cut_on = true;
    ri.held_ms = 838890;
    ri.now = 845000;
    CHECK(CutReopen(ri) == CutReopenStep::none);  // not freed yet
    ri.freed = true;
    CHECK(CutReopen(ri) == CutReopenStep::reopen);
    ri.now = 838890 + kCutReopenMs;
    CHECK(CutReopen(ri) == CutReopenStep::reopen);
    ri.now = 838890 + kCutReopenMs + 1;
    CHECK(CutReopen(ri) == CutReopenStep::too_old);
    ri.now = 845000;
    ri.world_same = false;  // a load replaced her world
    CHECK(CutReopen(ri) == CutReopenStep::drop);
    ri.world_same = true;
    ri.plan_newest = false;  // a newer plan came
    CHECK(CutReopen(ri) == CutReopenStep::drop);
    ri.plan_newest = true;
    ri.his_cut_on = false;  // his cut is over
    CHECK(CutReopen(ri) == CutReopenStep::drop);
    ri.his_cut_on = true;
    ri.on = false;  // cut_stall_rescue=0: no re-open
    CHECK(CutReopen(ri) == CutReopenStep::drop);
    ri.on = true;
    ri.followed = true;  // review fix (r19): another path started it meanwhile (she watched it): never a second start
    CHECK(CutReopen(ri) == CutReopenStep::drop);
    ri.followed = false;
    CHECK(CutReopen(ri) == CutReopenStep::reopen);
    // review fix (r19): only a hold at a wait point while her copy was stalled (or rescued) is remembered
    CHECK(CutHoldRemembered(true, true, true, false));
    CHECK(CutHoldRemembered(true, true, false, true));
    CHECK(!CutHoldRemembered(true, true, false, false));  // held behind a real cutscene of her own: not S5's
    CHECK(!CutHoldRemembered(true, false, true, true));   // not at a wait point
    CHECK(!CutHoldRemembered(false, true, true, true));   // cut_stall_rescue=0
    // S6: her native cleared line
    CHECK(CutDeadLineSkip(CutDeadTrigger::host_skip, true) == nullptr);
    CHECK(CutDeadLineSkip(CutDeadTrigger::stuck, false) != nullptr);  // 966.63: posted 18 s after his end
    CHECK(CutDeadLineSkip(CutDeadTrigger::refused, true) != nullptr);
    CHECK(CutDeadLineSkip(CutDeadTrigger::next_plan, true) != nullptr);
}

// Round 18 (B2c, cut_black_lift): a black screen with no cutscene here (report 2): detected, logged once per spell, lifted only
// when her followed copy ended within 30 s or a cut relay hold of hers is active (critique C10)
void TestBlackLift() {
    BlackLiftIn in;
    in.on = true;
    in.fade = 2;
    in.now = 100000;
    in.black_since = 99000;
    CHECK(!BlackDetect(in));                       // nothing of the host's or hers: a game fade of her own
    CHECK(BlackLift(in) == BlackLiftStep::none);
    // her followed copy ended 3 s ago and the screen went black 1 s ago: wait for 5 s of black
    in.copy_recent = true;
    CHECK(BlackDetect(in));
    CHECK(BlackLift(in) == BlackLiftStep::wait);
    in.now = 104000;                               // 5.0 s black
    CHECK(BlackLift(in) == BlackLiftStep::lift);
    in.fade = 1;                                   // fading out for 5 s counts too
    CHECK(BlackLift(in) == BlackLiftStep::lift);
    in.fade = 3;                                   // fading in: nothing to lift
    CHECK(!BlackDetect(in) && BlackLift(in) == BlackLiftStep::none);
    in.fade = 0;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.fade = -1;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.fade = 2;
    // never in her own cutscene, an excluded state or while a cover of ours runs; no spell start: none
    in.kind = 1;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.kind = 0;
    in.excluded = true;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.excluded = false;
    in.cover = true;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.cover = false;
    in.black_since = 0;
    CHECK(BlackLift(in) == BlackLiftStep::none);
    in.black_since = 99000;
    // once per spell; at most one lift per 30 s
    in.told = true;
    CHECK(BlackLift(in) == BlackLiftStep::wait);
    in.told = false;
    in.last_lift = 90000;
    CHECK(BlackLift(in) == BlackLiftStep::seen);   // 14 s after the last lift: logged only
    in.last_lift = 74000;
    CHECK(BlackLift(in) == BlackLiftStep::lift);   // 30 s after it
    // a cut relay hold of hers acts too; the host in a cut / she held with nothing of hers pending: logged only
    in.copy_recent = false;
    in.relay_hold = true;
    CHECK(BlackLift(in) == BlackLiftStep::lift);
    in.relay_hold = false;
    in.host_cut = true;
    CHECK(BlackDetect(in) && !BlackActs(in));
    CHECK(BlackLift(in) == BlackLiftStep::seen);
    in.host_cut = false;
    in.held = true;
    CHECK(BlackLift(in) == BlackLiftStep::seen);
    // cut_black_lift=0: logged only, even in the acting shapes
    in.on = false;
    in.copy_recent = true;
    CHECK(BlackLift(in) == BlackLiftStep::seen);
    static_assert(kBlackLiftMs == 5000 && kBlackRecentMs == 30000 && kBlackLiftGapMs == 30000, "the black-screen lift windows");
    // review fix: a plan of the host's waiting to start here keeps the black (its copy owns the fade): wait (no line, the spell not
    // told), then lifted once that plan started or is older than kBlackPlanWaitMs (the caller clears plan_wait)
    BlackLiftIn pw;
    pw.on = true;
    pw.fade = 2;
    pw.copy_recent = true;
    pw.black_since = 1000;
    pw.now = 1000 + kBlackLiftMs;
    pw.plan_wait = true;
    CHECK(BlackDetect(pw) && BlackActs(pw) && BlackLift(pw) == BlackLiftStep::wait);
    pw.copy_recent = false;
    pw.relay_hold = true;
    CHECK(BlackLift(pw) == BlackLiftStep::wait);
    pw.plan_wait = false;
    CHECK(BlackLift(pw) == BlackLiftStep::lift);
    pw.plan_wait = true;
    pw.on = false;                                 // cut_black_lift=0: logged only (nothing would be lifted anyway)
    CHECK(BlackLift(pw) == BlackLiftStep::seen);
    static_assert(kBlackPlanWaitMs == 15000, "the plan wait of the black-screen lift");
}

// GitHub issue #2 r5 stage 5: route R2 in the follow (cut_force): the route's gate, CutGo::force ordering (teleport -> landed ->
// force -> stream window), the end of the override (critic C11) and its caches after it
void TestForceFollow() {
    CutForceIn f;
    f.enabled = true;
    f.calls_ok = true;
    f.resync = true;
    f.scene_active = 0;
    f.force_safe = true;
    CHECK(CutForceRoute(f) == nullptr);
    auto why = [](const CutForceIn& x, const char* w) {
        const char* r = CutForceRoute(x);
        if (!r || !std::strstr(r, w)) std::printf("  force route: %s (want '%s')\n", r ? r : "(applies)", w);
        return r && std::strstr(r, w) != nullptr;
    };
    CutForceIn t = f;
    t.enabled = false;
    CHECK(why(t, "cut_force=0"));
    t = f;
    t.scene_active = 1;
    CHECK(why(t, "activated here"));
    t.scene_active = -1;
    CHECK(why(t, "not known"));
    t = f;
    t.room_parent = true;
    CHECK(why(t, "private room"));
    t = f;
    t.boss = true;
    CHECK(why(t, "boss"));
    t = f;
    t.force_safe = false;
    CHECK(why(t, "force_safe"));
    t = f;
    t.mirror_pending_ms = 300;  // the mirror goes first (stage 4)
    CHECK(why(t, "fact mirror"));
    t = f;
    t.calls_ok = false;
    CHECK(why(t, "override is off"));
    t = f;
    t.resync = false;  // nothing would replace the override afterwards
    CHECK(why(t, "resync"));
    t = f;
    t.refused = true;
    CHECK(why(t, "refused"));

    // CutGo::force: an inactive Scene with the route on is forced instead of held
    CutGoIn g;
    g.here = CutNetHere::absent;
    g.scene_known = true;
    g.radius_m = 30;
    g.active_gate = true;
    g.scene_active = 0;
    g.force = true;
    g.dist_m = 3000;  // far: the teleport first
    CHECK(CutFollowNext(g).go == CutGo::teleport && std::strstr(CutFollowNext(g).why, "forced active here"));
    g.tried = true;  // after it: wait for the landing and the stream state (or 3 s)
    CHECK(CutFollowNext(g).go == CutGo::wait && std::strstr(CutFollowNext(g).why, "before the override"));
    g.settled = true;
    CHECK(CutFollowNext(g).go == CutGo::force && CutFollowNext(g).why == kWhyForce);
    g.forced = true;  // forced: its network streams in, never a second teleport or override
    CHECK(CutFollowNext(g).go == CutGo::wait && std::strstr(CutFollowNext(g).why, "forced active"));
    g.scene_active = 1;  // activated by the override: still the stream wait (not the activated path's teleport)
    g.tried = false;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.here = CutNetHere::present;  // the network registered: the existing start
    CHECK(CutFollowNext(g).go == CutGo::start);
    g = CutGoIn{};
    g.here = CutNetHere::absent;
    g.scene_known = true;
    g.radius_m = 30;
    g.active_gate = true;
    g.scene_active = 0;
    g.force = true;
    g.dist_m = 20;  // within its radius: forced at once
    CHECK(CutFollowNext(g).go == CutGo::force);
    g.dist_m = -1;
    CHECK(CutFollowNext(g).go == CutGo::wait);
    g.dist_m = 20;
    g.mirror_pending_ms = 100;  // the mirror moves its facts: wait for it, not forced
    CHECK(CutFollowNext(g).go == CutGo::wait && std::strstr(CutFollowNext(g).why, "fact mirror"));
    g.mirror_pending_ms = 0;
    g.room_parent = true;  // never (even if the caller passed force)
    CHECK(CutFollowNext(g).go == CutGo::hold);
    g.room_parent = false;
    g.force = false;  // the route off: stage 2's hold
    CHECK(CutFollowNext(g).go == CutGo::hold && CutFollowNext(g).why == kWhySceneInactive);
    g.active_gate = false;  // the gate off: the force never applies (the mission rule)
    g.force = true;
    g.mission = 1;
    CHECK(CutFollowNext(g).go == CutGo::wait);  // within its radius: it streams in
    g.dist_m = 3000;
    CHECK(CutFollowNext(g).go == CutGo::teleport && !std::strstr(CutFollowNext(g).why, "forced"));
    g.active_gate = true;
    g.scene_active = -1;  // unknown: never forced
    CHECK(CutFollowNext(g).go == CutGo::teleport && !std::strstr(CutFollowNext(g).why, "forced"));
    g.scene_active = 1;
    CHECK(CutFollowNext(g).go == CutGo::teleport && std::strstr(CutFollowNext(g).why, "activated here"));

    // the end (critic C11): only once her chain and his are over, the Scene's other networks idle, her gs 0x40 clear 1 s
    ForceEndIn e;
    e.her_quiet_ms = 5000;
    e.forced_ago_ms = 60000;
    CHECK(ForceEnd(e) == ForceEndStep::end);
    e.her_follow = true;
    CHECK(ForceEnd(e) == ForceEndStep::keep);
    e.her_follow = false;
    e.her_cut = true;
    CHECK(ForceEnd(e) == ForceEndStep::keep);
    e.her_cut = false;
    e.his_cut = true;  // his chain for the cut goes on (the next link starts in the same Scene)
    CHECK(ForceEnd(e) == ForceEndStep::keep);
    e.his_cut = false;
    e.scene_busy = true;
    CHECK(ForceEnd(e) == ForceEndStep::keep);
    e.scene_busy = false;
    e.her_quiet_ms = 400;  // gs 0x40 drops between the links of a chain
    CHECK(ForceEnd(e) == ForceEndStep::keep);
    e.her_quiet_ms = kForceQuietMs;
    CHECK(ForceEnd(e) == ForceEndStep::end);
    e.her_follow = true;
    e.forced_ago_ms = kForceCapMs;
    CHECK(ForceEnd(e) == ForceEndStep::cap);

    // the caches after the end: the resync's load replaces them; back only without a resync or when it gave up
    ForceCachesIn c;
    CHECK(ForceCaches(c) == ForceCachesStep::wait);  // her ask not decided yet
    c.decided = true;
    CHECK(ForceCaches(c) == ForceCachesStep::restore);  // no RESYNC sent
    c.sent = true;
    c.pending = true;
    CHECK(ForceCaches(c) == ForceCachesStep::wait);
    c.pending = false;
    CHECK(ForceCaches(c) == ForceCachesStep::restore);  // the window closed without a load
    c.world_changed = true;
    CHECK(ForceCaches(c) == ForceCachesStep::forget);
    c.decided = false;
    CHECK(ForceCaches(c) == ForceCachesStep::forget);
    static_assert(kForceNetMs == 30000 && kForceSettleMs == 3000 && kForceCapMs == 240000, "the plan's force timings");
    static_assert((kCap3Force & kCap3Known) == kCap3Force && kCap3Force != kCap3FactMirror && kCap3Force != kCap3Resync, "kCap3Force is its own bit");
}

// ---------------------------------------------------------------- GitHub issue #2 r5 stage 6: area-arrival cuts
void TestAreaArrival() {
    // the gate marks its two area waits (and only those)
    CutFollowIn in;
    in.local_guest = true;
    in.host_save = true;
    in.session = true;
    in.in_world = true;
    in.area_change = true;
    CutFollowVerdict v = CutFollowGate(in);
    CHECK(v.step == CutFollowStep::wait && v.area && std::strcmp(v.why, "an area change is under way") == 0);
    in.area_change = false;
    in.host_area = 100;
    in.local_area = 500;
    v = CutFollowGate(in);
    CHECK(v.step == CutFollowStep::wait && v.area && std::strcmp(v.why, "the host is in another area") == 0);
    in.local_area = 100;
    in.local_cut = true;
    v = CutFollowGate(in);
    CHECK(v.step == CutFollowStep::wait && !v.area);
    in.local_cut = false;
    in.in_world = false;
    CHECK(!CutFollowGate(in).area);
    // cut_follow_area_s=0: as before (the 3 s from the plan)
    CutAreaIn a;
    a.area_s = 0;
    a.area_wait = true;
    a.his_cut_on = true;
    a.rx_ms = 1000;
    a.now = 30000;
    CutAreaOut o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::off && o.from_ms == 1000 && o.window_ms == kCutFollowStartMs);
    // 60 s: an area wait keeps the plan open while his cut runs
    a.area_s = 60;
    a.now = 3500;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::wait && o.window_ms == 60000);
    a.now = 30000;
    CHECK(CutAreaWindow(a).step == CutAreaStep::wait);
    a.now = 61000;
    CHECK(CutAreaWindow(a).step == CutAreaStep::wait);
    // expiry at the window
    a.now = 61001;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::expired && std::strncmp(o.why, "not in his area", 15) == 0);
    // his CUT trails his plan: the first 3 s are open without it
    a.his_cut_on = false;
    a.now = 4000;
    CHECK(CutAreaWindow(a).step == CutAreaStep::wait);
    // closes when his CUT for the plan ends
    a.now = 4001;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::ended && o.window_ms == kCutFollowStartMs);
    a.now = 20000;
    CHECK(CutAreaWindow(a).step == CutAreaStep::ended);
    // she arrived while his cut runs: the follow's windows count from her arrival
    a.area_wait = false;
    a.area_seen = true;
    a.his_cut_on = true;
    a.arrived_ms = 25000;
    a.now = 26000;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::arrived && o.from_ms == 25000);
    CHECK(!CutFollowExpired(o.from_ms, 0, 26000) && CutFollowExpired(1000, 0, 26000));
    CHECK(!CutFollowExpired(o.from_ms, 0, 28000) && CutFollowExpired(o.from_ms, 0, 28001));
    // ...and a cut that ended before her arrival is not started
    a.his_cut_on = false;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::ended && std::strstr(o.why, "before she arrived") != nullptr);
    // no area wait for this plan: off (from the plan's arrival)
    a.area_seen = false;
    a.arrived_ms = 0;
    a.his_cut_on = true;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::off && o.from_ms == 1000);
    // a window below 3 s is never shorter than today's
    a.area_s = 1;
    a.area_wait = true;
    a.now = 2500;
    o = CutAreaWindow(a);
    CHECK(o.step == CutAreaStep::wait && o.window_ms == kCutFollowStartMs);
    // the key's range and the late link window
    CHECK(ClampCutAreaS(-5) == 0 && ClampCutAreaS(60) == 60 && ClampCutAreaS(999) == kCutAreaMaxS && kCutAreaMaxS == 180);
    CHECK(kCutAreaDefaultS == 60 && ClampCutAreaS(kCutAreaDefaultS) == kCutAreaDefaultS);  // the default since its hidden run
    CHECK(FollowLinkWindowMs(0) == kFollowLinkWindowMs && FollowLinkWindowMs(60) == kFollowLinkWindowMs + 60000);
    std::uint8_t g[16] = {1, 2, 3};
    CHECK(!Linked(g, 1000, g, 1000 + kFollowLinkWindowMs + 1, kFollowLinkWindowMs) &&
          Linked(g, 1000, g, 1000 + kFollowLinkWindowMs + 1, FollowLinkWindowMs(60)));

    // the early section follow: at the host's area-change begin into a section with an arrival point
    FollowState s;
    FollowIn f = FollowBase(200, 200, 1000);
    f.host.phase = kSecEntering;
    f.host.section = 500;
    f.host.pending = 500;
    f.host.gs = kGsAreaChanging;
    FollowOut fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::none && fo.stage == FollowStage::settling && fo.target == 500 && !fo.early);  // the key off: as before
    f.early = true;
    fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::follow && fo.early && fo.target == 500 && fo.stage == FollowStage::running);
    FollowRequested(s, 1000, 500);
    CHECK(s.awaiting && s.first_ms == 1000);
    f.running = true;
    f.now = 2000;
    CHECK(FollowDecide(s, f).stage == FollowStage::running);
    // landed once both are there
    f = FollowBase(500, 500, 15000);
    fo = FollowDecide(s, f);
    CHECK(fo.landed && fo.landed_after_ms == 14000);
    // Frange and the nightmares (no arrival point) keep the settle
    s = FollowState{};
    f = FollowBase(200, 200, 1000);
    f.host.phase = kSecEntering;
    f.host.section = 1100;
    f.host.pending = 1100;
    f.early = true;
    fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::none && fo.stage == FollowStage::settling && !fo.early);
    // an open region keeps the settle (she lands at his position) ...
    s = FollowState{};
    f = FollowBase(200, 200, 1000);
    f.host.gs = kGsAreaChanging;
    f.host.pending = 100;
    f.early = true;
    fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::none && fo.stage == FollowStage::settling);
    // ... except the way back to the area of her pose before her last follow
    s = FollowState{};
    f = FollowBase(500, 500, 1000);
    f.host.gs = kGsAreaChanging;
    f.host.pending = 100;
    f.host.phase = kSecLeaving;
    f.early = true;
    f.origin_area = 100;
    fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::follow && fo.early && fo.target == 100);
    // the early follow keeps the 10 s landing guard, a host save on its way and the retry after a refusal
    s = FollowState{};
    s.local = 500;
    s.landed_ms = 0;
    f.now = 5000;
    fo = FollowDecide(s, f);
    CHECK(fo.act == FollowAct::none && std::strcmp(fo.why, "this game's area changed less than 10 s ago") == 0);
    f.now = 10000;
    f.incoming = true;
    CHECK(FollowDecide(s, f).act == FollowAct::wait);
    f.incoming = false;
    CHECK(FollowDecide(s, f).act == FollowAct::follow);
    FollowRefused(s, 10000);
    f.now = 12000;
    CHECK(FollowDecide(s, f).stage == FollowStage::waiting);
    f.now = 13000;
    CHECK(FollowDecide(s, f).act == FollowAct::follow);
    CHECK(EarlyFollowArea(500) && EarlyFollowArea(510) && EarlyFollowArea(520) && EarlyFollowArea(600) && !EarlyFollowArea(700) &&
          !EarlyFollowArea(1100) && !EarlyFollowArea(100));
}

int main() {
    TestKind();
    TestHello();
    TestCaps();
    TestCut();
    TestReserved();
    TestCutPlan();
    TestDownMsg();
    TestNodeMsg();
    TestLinked();
    TestCutFollow();
    TestBossFightCut();
    TestHold();
    TestHoldRoom();
    TestPlanReopenLate();
    TestVoidBack();
    TestHoldKeep();
    TestHoldHostDown();
    TestHoldTerminal();
    TestEpisode();
    TestSkip();
    TestPauseMirror();
    TestText();
    TestSection();
    TestSectionHold();
    TestSectionText();
    TestFollowDecide();
    TestSectionIntro();
    TestFollowPose();
    TestArrivalPoints();
    TestSectionHoldFollow();
    TestFaint();
    TestFastTravel();
    TestPlanReopen();
    TestCutRelayWire();
    TestCutRelayRules();
    TestCutPull();
    TestCutPullKind1();
    TestActiveGate();
    TestCutRelayLead();
    TestArmFill();
    TestResyncWire();
    TestFactsWire();
    TestResyncDecide();
    TestCutStuck();
    TestCutOrphan();
    TestCutDead();
    TestCutStall();
    TestBlackLift();
    TestForceFollow();
    TestAreaArrival();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
