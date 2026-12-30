// Story tools' pure part (native/mod/story_rules.hpp): the episode names and labels, the episode hash (CRC-32C as the game's
// crc32 instruction computes it), the episode from the two facts, the mission states, the summary line and its state fold,
// the story-point load rule for every session kind, and the [Slot] text of a checkpoint.dat. No game.
#include <cstdio>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string>

#include "story_catalogue.hpp"
#include "scene_rules.hpp"
#include "story_rules.hpp"

using namespace st::storyrules;
using st::devrules::Route;
using st::devrules::Session;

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

Session S(bool enabled, bool redirected, int role, bool host_save) {
    Session s;
    s.enabled = enabled;
    s.saves_redirected = redirected;
    s.role = role;
    s.host_save = host_save;
    return s;
}

void TestEpisodes() {
    CHECK(std::strcmp(EpisodeName(0), "Prologue: Porter") == 0);
    CHECK(std::strcmp(EpisodeName(2), "Amelie") == 0);
    CHECK(std::strcmp(EpisodeName(15), "Tomorrow is in Your Hands") == 0);
    CHECK(std::strcmp(EpisodeName(16), "?") == 0 && std::strcmp(EpisodeName(-1), "?") == 0);
    char b[24];
    EpisodeLabel(0, b, sizeof(b));
    CHECK(std::strcmp(b, "Prologue") == 0);
    EpisodeLabel(9, b, sizeof(b));
    CHECK(std::strcmp(b, "Episode 9") == 0);
    EpisodeLabel(-1, b, sizeof(b));
    CHECK(std::strcmp(b, "episode unknown") == 0);
}

void TestCrc() {
    // the CRC-32C check value: "123456789" with the usual start ~0 and final inversion is 0xE3069283
    std::uint32_t c = 0xFFFFFFFFu;
    for (const char* p = "123456789"; *p; ++p) c = Crc32cByte(c, static_cast<std::uint8_t>(*p));
    CHECK((c ^ 0xFFFFFFFFu) == 0xE3069283u);
    // the qword step is the eight bytes little-endian (as the crc32 r64 instruction)
    const std::uint64_t v = 0x0807060504030201ull;
    std::uint32_t b = 0x12345678u;
    for (int i = 1; i <= 8; ++i) b = Crc32cByte(b, static_cast<std::uint8_t>(i));
    CHECK(Crc32cU64(0x12345678u, v) == b);
    CHECK(Crc32cU64(0, 0) == 0);  // start 0, no inversion: zero stays zero
    CHECK(EpisodeHash(1, 2) == Crc32cU64(Crc32cU64(0, 1), 2));
    CHECK(EpisodeHash(1, 2) != EpisodeHash(2, 1));
}

void TestResolve() {
    const std::uint32_t h[4] = {0x11u, 0x22u, 0x33u, 0x44u};
    CHECK(ResolveEpisode(3, 0x11u, h, 4) == 3);    // the index fact wins when it holds 0..15
    CHECK(ResolveEpisode(0, 0, h, 4) == 0);
    CHECK(ResolveEpisode(-2, 0x33u, h, 4) == 2);   // -2: SetEpisode / ClearEpisode left it; the hash decides
    CHECK(ResolveEpisode(-2, 0x99u, h, 4) == -1);  // an unknown hash
    CHECK(ResolveEpisode(-2, 0, h, 4) == -1);      // ClearEpisode: hash 0
    CHECK(ResolveEpisode(16, 0x44u, h, 4) == 3);   // out of range index: the hash
    CHECK(ResolveEpisode(-2, 0x44u, nullptr, 4) == -1);
    CHECK(ResolveEpisode(-2, 0x44u, h, 3) == -1);  // only the first `count` hashes count
}

void TestStates() {
    CHECK(std::strcmp(MissionStateName(4), "in progress") == 0);
    CHECK(std::strcmp(MissionStateName(16), "done") == 0);
    CHECK(std::strcmp(MissionStateName(64), "not available") == 0);
    CHECK(std::strcmp(MissionStateName(3), "?") == 0);
    static_assert(kStateProgress == 4 && kStateSuccess == 16, "EDSMissionState Progress / Success");
}

void TestSummary() {
    Summary s;
    char line[320];
    FormatSummary(s, line, sizeof(line));
    CHECK(std::strcmp(line, "no story state (not in a world)") == 0);
    s.valid = true;
    s.episode = 2;
    s.main_total = 48, s.main_done = 4, s.sub_total = 34, s.sub_done = 1, s.highest_done_order = 4, s.main_started = 1;
    AddProgress(s, 60, 5, true);
    AddProgress(s, 65, 6, false);
    s.crc = 0xABCDEF01u;
    FormatSummary(s, line, sizeof(line));
    CHECK(std::strcmp(line, "Episode 2 \"Amelie\" | in progress: Order 5 (main, id 60), Order 6 (sub, id 65) | main done 4/48 (highest Order 4, "
                            "1 started), sub done 1/34 | crc 0xABCDEF01") == 0);
    char small[16];
    CHECK(FormatSummary(s, small, sizeof(small)) == 15);  // truncated, terminated
    for (int i = 0; i < 10; ++i) AddProgress(s, 100 + i, 10 + i, true);
    CHECK(s.progress_count == Summary::kMaxProgress);
    Summary t = s;
    CHECK(SameStory(s, t));
    t.crc ^= 1;
    CHECK(!SameStory(s, t));
    t = s;
    t.main_started = 2;
    CHECK(!SameStory(s, t));
    // the fold: order and values matter (the order state and the attempt's state both)
    CHECK(FoldState(FoldState(0, 10, 4, 16), 20, 2, 4) != FoldState(FoldState(0, 20, 2, 4), 10, 4, 16));
    CHECK(FoldState(0, 10, 4, 16) != FoldState(0, 10, 4, 4));
    CHECK(FoldState(0, 10, 4, 0) != FoldState(0, 10, 2, 0));
    CHECK(std::strcmp(OrderStateName(kOrderCompleted), "completed") == 0 && std::strcmp(OrderStateName(kOrderNotCompleted), "started") == 0);
    CHECK(std::strcmp(OrderStateName(kOrderNotStarted), "not started") == 0 && std::strcmp(OrderStateName(9), "?") == 0);
    Summary p;
    p.valid = true;
    p.episode = 0;
    FormatSummary(p, line, sizeof(line));
    CHECK(std::strncmp(line, "Prologue \"Prologue: Porter\" | in progress: none |", 49) == 0);
}

void TestLoadRule() {
    // the dev tools off: refused with the launcher hint
    CHECK(!DecideLoad(S(false, true, 0, false)).ok());
    CHECK(std::strcmp(DecideLoad(S(false, true, 0, false)).why, st::devrules::kOffReason) == 0);
    // a real save (solo, the online host with host_save=1, a host_save=0 host or guest): refused with the reason
    for (const Session& s : {S(true, false, 0, false), S(true, false, 1, true), S(true, false, 1, false), S(true, false, 2, false)}) {
        const auto v = DecideLoad(s);
        CHECK(!v.ok() && std::strcmp(v.why, kLoadRealReason) == 0);
    }
    // the host-held save session's guest: never (its world is the host's), even sandboxed
    CHECK(std::strcmp(DecideLoad(S(true, true, 2, true)).why, kLoadGuestReason) == 0);
    CHECK(std::strcmp(DecideLoad(S(true, false, 2, true)).why, kLoadGuestReason) == 0);
    // sandboxed: solo / a host_save=0 pair (this world only), the sandboxed host of a host-held save session (the guest follows)
    CHECK(DecideLoad(S(true, true, 0, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 2, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 1, false)).route == Route::local_only);
    CHECK(DecideLoad(S(true, true, 1, true)).route == Route::local);
    CHECK(std::strstr(kLoadRealReason, "real save") != nullptr);
    // slots
    CHECK(ValidLoadSlot(0) && ValidLoadSlot(10) && ValidLoadSlot(22));
    CHECK(!ValidLoadSlot(-1) && !ValidLoadSlot(23));
    static_assert(kPackFirstSlot + kPackSlots - 1 <= kMaxManualSlot, "the library's slots are manual slots");
    static_assert(kPackFirstSlot > 6, "never M1's guest slots 5 / 6");
}

void TestJumpRule() {
    // off, real save, guest of a host-held session: the load's refusals, in the jump's words
    CHECK(std::strcmp(DecideJump(S(false, true, 0, false), JumpTier::sandbox, true).why, st::devrules::kOffReason) == 0);
    for (const Session& s : {S(true, false, 0, false), S(true, false, 1, true), S(true, false, 1, false), S(true, false, 2, false)}) {
        for (JumpTier t : {JumpTier::sandbox, JumpTier::lab}) {
            const auto v = DecideJump(s, t, true);
            CHECK(!v.ok() && std::strcmp(v.why, kJumpRealReason) == 0);
        }
    }
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::sandbox, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 2, true), JumpTier::lab, true).why, kJumpGuestReason) == 0);
    // sandboxed: the sandbox tier always, the lab tier only with lab_ok
    CHECK(DecideJump(S(true, true, 0, false), JumpTier::sandbox, false).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 1, true), JumpTier::sandbox, false).route == Route::local);
    {
        const auto v = DecideJump(S(true, true, 0, false), JumpTier::lab, false);
        CHECK(!v.ok() && std::strcmp(v.why, kJumpLabReason) == 0);
    }
    CHECK(DecideJump(S(true, true, 0, false), JumpTier::lab, true).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 1, true), JumpTier::lab, true).route == Route::local);
    // the real save beats the lab reason (the stronger refusal shows)
    CHECK(std::strcmp(DecideJump(S(true, false, 0, false), JumpTier::lab, false).why, kJumpRealReason) == 0);
    CHECK(JumpIsHostOnly(S(true, true, 1, true)) && !JumpIsHostOnly(S(true, true, 1, false)) && !JumpIsHostOnly(S(true, true, 0, true)));
    // round 39 G41: the guest lock's stand-in (story_order 2 on the guest): only the lab tier, only on her sandboxed copy, only
    // with guest_lock_test; the sandbox tier and every other session keep their refusals
    CHECK(DecideJump(S(true, true, 2, true), JumpTier::lab, true, true).route == Route::local_only);
    CHECK(DecideJump(S(true, true, 2, true), JumpTier::lab, false, true).route == Route::local_only);
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::lab, true, false).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, true, 2, true), JumpTier::sandbox, true, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 2, true), JumpTier::lab, true, true).why, kJumpGuestReason) == 0);
    CHECK(std::strcmp(DecideJump(S(false, true, 2, true), JumpTier::lab, true, true).why, st::devrules::kOffReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, false, 1, true), JumpTier::lab, true, true).why, kJumpRealReason) == 0);
    CHECK(std::strcmp(DecideJump(S(true, true, 0, false), JumpTier::lab, false, true).why, kJumpLabReason) == 0);
}

// Round 39 (M5 G41): the guest lock's bits, the kinds it refuses, the session.ini value and the banners.
void TestGuestLock() {
    static_assert(kLockDefault == 3 && kLockMain == 1 && kLockSub == 2, "the bits");
    // the kind: kind 0..1 with an Order No.; category 0 main, any other sub; standard orders (kind 2+) and no Order No.: none
    CHECK(LockKindOf(0, 0, 5) == LockKind::main && LockKindOf(1, 0, 1) == LockKind::main);
    CHECK(LockKindOf(0, 1, 6) == LockKind::sub && LockKindOf(1, 3, 12) == LockKind::sub);
    CHECK(LockKindOf(2, 0, 5) == LockKind::none && LockKindOf(0xFF, 0, 5) == LockKind::none);
    CHECK(LockKindOf(0, 0, 0) == LockKind::none && LockKindOf(0, 1, -1) == LockKind::none);
    CHECK(std::strcmp(LockKindName(LockKind::main), "main") == 0 && std::strcmp(LockKindName(LockKind::sub), "sub") == 0);
    // every bit pattern against every kind
    for (int bits = 0; bits <= 3; ++bits) {
        CHECK(LockRefusesSuccess(bits, LockKind::main) == ((bits & 1) != 0));
        CHECK(LockRefusesSuccess(bits, LockKind::sub) == ((bits & 2) != 0));
        CHECK(!LockRefusesSuccess(bits, LockKind::none));
        CHECK(LockRefusesStart(bits, LockKind::main) == ((bits & 1) != 0));
        CHECK(!LockRefusesStart(bits, LockKind::sub) && !LockRefusesStart(bits, LockKind::none));
    }
    // session.ini: 0..3, the words; anything else malformed (the default stays)
    CHECK(ParseLockBits("0") == 0 && ParseLockBits("1") == 1 && ParseLockBits("2") == 2 && ParseLockBits("3") == 3);
    CHECK(ParseLockBits("true") == 3 && ParseLockBits("on") == 3 && ParseLockBits("yes") == 3);
    CHECK(ParseLockBits("false") == 0 && ParseLockBits("off") == 0 && ParseLockBits("no") == 0);
    CHECK(ParseLockBits("4") == -1 && ParseLockBits("") == -1 && ParseLockBits("13") == -1 && ParseLockBits("-1") == -1 && ParseLockBits(nullptr) == -1);
    CHECK(std::strcmp(LockBitsText(3), "main and sub orders") == 0 && std::strcmp(LockBitsText(1), "main orders") == 0);
    CHECK(std::strcmp(LockBitsText(2), "sub orders") == 0 && std::strcmp(LockBitsText(0), "nothing") == 0);
    // banners
    char b[160];
    CHECK(LockBanner(LockNote::delivery, "Sam", b, sizeof(b)) && std::strcmp(b, "Deliveries count on Sam's game; relay comes later") == 0);
    CHECK(LockBanner(LockNote::delivery, "", b, sizeof(b)) && std::strcmp(b, "Deliveries count on the host's game; relay comes later") == 0);
    CHECK(LockBanner(LockNote::start, "Sam", b, sizeof(b)) && std::strcmp(b, "Orders start in Sam's game: Sam leads the story") == 0);
    CHECK(LockBanner(LockNote::terminal, nullptr, b, sizeof(b)) && std::strstr(b, "the host's game; relay comes later") != nullptr);
    CHECK(LockBanner(LockNote::none, "Sam", b, sizeof(b)) == 0 && b[0] == 0);
    CHECK(LockBanner(LockNote::delivery, "Sam", b, 8) == 7);  // cut, terminated
    CHECK(LockNoteOf(true) == LockNote::delivery && LockNoteOf(false) == LockNote::start);
}

void TestSceneDiff() {
    // the wide lock: every kind refused, start and success, whatever the bits; off: the bits as before
    for (int bits = 0; bits <= 3; ++bits)
        for (LockKind k : {LockKind::none, LockKind::main, LockKind::sub}) {
            CHECK(LockRefusesSuccessIn(bits, k, true) && LockRefusesStartIn(bits, k, true));
            CHECK(LockRefusesSuccessIn(bits, k, false) == LockRefusesSuccess(bits, k));
            CHECK(LockRefusesStartIn(bits, k, false) == LockRefusesStart(bits, k));
        }
    CHECK(std::strcmp(LockKindLabel(LockKind::none), "other") == 0 && std::strcmp(LockKindLabel(LockKind::sub), "sub") == 0);
    // the snapshot from a summary
    Summary s;
    s.valid = true;
    s.episode = 2;
    s.done_crc = 0xD841EB8A;
    s.crc = 0x11112222;
    s.completed_count = 12;
    s.main_started = 1;
    s.available = 3;
    AddProgress(s, 60, 5, true);
    AddProgress(s, 65, 6, false);
    SceneSnap a;
    a.world = 4;
    SnapStory(a, s);
    CHECK(a.valid && a.episode == 2 && a.done_crc == 0xD841EB8A && a.state_crc == 0x11112222 && a.completed == 12);
    CHECK(a.progress_count == 2 && a.progress_id[1] == 65 && a.progress_order[0] == 5 && a.progress_main[0] && !a.progress_main[1]);
    SceneSnap unread;
    SnapStory(unread, Summary{});
    CHECK(!unread.valid);
    // the held pieces' CRC: order-free, never 0, the order counts
    const std::uint32_t h1 = HeldPieceHash(0x1234, 60), h2 = HeldPieceHash(0x5678, 0);
    CHECK(h1 != 0 && h2 != 0 && h1 != h2 && HeldPieceHash(0x1234, 61) != h1 && HeldPieceHash(0x1234, 60) == h1);
    CHECK(h1 + h2 == h2 + h1);
    a.held_read = true;
    a.held = 2;
    a.order_pieces = 1;
    a.held_crc = h1 + h2;
    a.crystals_read = true;
    a.crystals = 120;
    // the same: unchanged
    SceneSnap b = a;
    SceneDiff d = DiffScenes(a, b);
    CHECK(d.compared && d.moved == 0 && d.started_n == 0 && d.ended_n == 0);
    char t[600];
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "unchanged (progress and done crc unchanged") == t);
    // not compared: unread, a reload in between
    d = DiffScenes(unread, b);
    CHECK(!d.compared && std::strstr(d.why, "before") != nullptr);
    d = DiffScenes(a, unread);
    CHECK(!d.compared && std::strstr(d.why, "now") != nullptr);
    b.world = 5;
    d = DiffScenes(a, b);
    CHECK(!d.compared && std::strstr(d.why, "loaded in between") != nullptr);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "not compared: a save of the host's") == t);
    b.world = a.world;
    // each part alone
    b.episode = 3;
    CHECK(DiffScenes(a, b).moved == kMoveEpisode);
    b = a;
    b.done_crc ^= 1;
    CHECK(DiffScenes(a, b).moved == kMoveDone);
    b = a;
    b.completed = 13;
    CHECK(DiffScenes(a, b).moved == kMoveDone);
    b = a;
    b.state_crc ^= 1;
    CHECK(DiffScenes(a, b).moved == kMoveState);
    b = a;
    b.available = 4;
    CHECK(DiffScenes(a, b).moved == kMoveAvailable);
    b = a;
    b.held = 3;
    CHECK(DiffScenes(a, b).moved == kMoveHeld);
    b = a;
    b.held_crc ^= 4;
    CHECK(DiffScenes(a, b).moved == kMoveHeld);
    b.held_read = false;  // not read on one side: not counted
    CHECK(DiffScenes(a, b).moved == 0);
    b = a;
    b.crystals = 150;
    d = DiffScenes(a, b);
    CHECK(d.moved == kMoveCrystals && (d.moved & kMoveStory) == 0);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "MOVED (not her story: progress and done crc unchanged): chiral crystals 120 -> 150") == t);
    b.crystals_read = false;
    CHECK(DiffScenes(a, b).moved == 0);
    b = a;
    b.main_started = 2;
    CHECK(DiffScenes(a, b).moved == kMoveProgress);
    // orders in progress: one new, one gone (order-free)
    b = a;
    b.progress_id[0] = 65;
    b.progress_id[1] = 61;
    d = DiffScenes(a, b);
    CHECK(d.moved == kMoveProgress && d.started_n == 1 && d.started[0] == 61 && d.ended_n == 1 && d.ended[0] == 60);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "MOVED (her story): orders in progress (2 -> 2, main started 1 -> 1): + id 61 - id 60") == t);
    CHECK(t[std::strlen(t) - 1] != ';');
    b = a;
    b.progress_id[0] = 65;
    b.progress_id[1] = 60;
    CHECK(DiffScenes(a, b).moved == 0);  // the same orders in another order
    b = a;
    b.progress_count = 3;
    b.progress_id[2] = 70;
    b.done_crc = 7;
    d = DiffScenes(a, b);
    CHECK(d.moved == (kMoveProgress | kMoveDone) && d.started_n == 1 && d.started[0] == 70 && d.ended_n == 0);
    CHECK(FormatSceneDiff(d, a, b, t, sizeof(t)) > 0 && std::strstr(t, "done crc 0xD841EB8A -> 0x00000007 (12 -> 12 completed)") != nullptr);
    CHECK(FormatSceneDiff(d, a, b, t, 20) == 19 && std::strlen(t) == 19);  // cut, terminated
    // the snapshot line
    CHECK(FormatSceneSnap(a, t, sizeof(t)) > 0);
    CHECK(std::strstr(t, "Episode 2, done crc 0xD841EB8A (12 completed), in progress: Order 5 (main, id 60), Order 6 (sub, id 65), 1 main started, 3 available") == t);
    CHECK(std::strstr(t, "Sam holds 2 (1 order pieces, crc 0x") != nullptr && std::strstr(t, "chiral crystals 120") != nullptr);
    a.held_read = a.crystals_read = false;
    CHECK(FormatSceneSnap(a, t, sizeof(t)) > 0 && std::strstr(t, "Sam's baggage not read; chiral crystals not read") != nullptr);
    CHECK(FormatSceneSnap(unread, t, sizeof(t)) > 0 && std::strcmp(t, "story not read") == 0);
    // the wide lock's window and its one extension
    CHECK(SceneLockUntil(1000, 30) == 31000 && SceneLockUntil(1000, 0) == 0);
    d = DiffScenes(a, a);
    CHECK(!SceneLockExtends(d, false));
    SceneSnap c = a;
    c.available = 9;
    d = DiffScenes(a, c);
    CHECK(SceneLockExtends(d, false) && !SceneLockExtends(d, true));
    c.world = 99;
    CHECK(!SceneLockExtends(DiffScenes(a, c), false));  // not compared: no extension
    static_assert(kSceneDiffAfterMs == 30000 && kSceneLockDefaultS == 30, "the 30 s");
}

void TestAreas() {
    int known = 0;
    for (int a = -5; a <= 2000; ++a) known += KnownArea(a) ? 1 : 0;
    CHECK(known == kAreaCount);
    CHECK(ValidJumpArea(500) && ValidJumpArea(0) && ValidJumpArea(1400) && !ValidJumpArea(300) && !ValidJumpArea(800) && !ValidJumpArea(-1));
    CHECK(std::strcmp(AreaName(500), "WW1") == 0 && std::strcmp(AreaName(520), "Vietnam") == 0 && std::strcmp(AreaName(700), "Frange") == 0);
    CHECK(std::strcmp(AreaWorld(510), "_l510_warrior02") == 0 && std::strcmp(AreaName(9), "?") == 0);
    for (std::uint16_t a : kAreas) CHECK(std::strcmp(AreaName(a), "?") != 0 && std::strcmp(AreaWorld(a), "?") != 0);
    CHECK(AreaJumpRefusal(500, 200) == nullptr);
    CHECK(std::strcmp(AreaJumpRefusal(500, 500), "same area") == 0);
    CHECK(std::strcmp(AreaJumpRefusal(123, 200), "not a known area") == 0);
    {
        ArrivalPose ap{};
        for (int a : {500, 510, 520, 600}) {
            CHECK(ArrivalPoint(a, &ap));
            CHECK(ap.pos[2] > 80.0 && ap.locator != nullptr);
            const float det = ap.rot[0] * (ap.rot[4] * ap.rot[8] - ap.rot[5] * ap.rot[7]) - ap.rot[3] * (ap.rot[1] * ap.rot[8] - ap.rot[2] * ap.rot[7]) +
                              ap.rot[6] * (ap.rot[1] * ap.rot[5] - ap.rot[2] * ap.rot[4]);
            CHECK(det > 0.99f && det < 1.01f);  // a rotation, not a scale
        }
        CHECK(!ArrivalPoint(200, &ap) && !ArrivalPoint(100, &ap) && !ArrivalPoint(-1, &ap));
        CHECK(ArrivalFell(87.4, 80.0) && !ArrivalFell(87.4, 87.6) && !ArrivalFell(87.4, 85.0));
    }
    CHECK(std::strstr(AreaJumpRefusal(300, 200), "stub") != nullptr);
}

void TestOrderStart() {
    char why[200];
    OrderStartIn in;
    in.order_no = 4;
    in.id = 50;
    in.order_state = kOrderNotStarted;
    in.attempt = 1;
    in.start_area = 100;
    in.current_area = 100;
    CHECK(OrderStartCheck(in, why, sizeof(why)) && why[0] == 0);
    // completed: never restarted
    OrderStartIn c = in;
    c.order_state = kOrderCompleted;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 is completed in this save; load an earlier story point") == 0);
    // running already
    c = in;
    c.attempt = kStateProgress;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 is already running (attempt state 4)") == 0);
    // another main order in progress: refused, unless the order is one of the linear ones
    c = in;
    c.other_running_order = 5;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 5 is in progress; complete it or load a point") == 0);
    c.id = 320;
    c.start_area = 500;
    CHECK(OrderStartCheck(c, why, sizeof(why)));  // m320 (Order 39) skips the capacity and the area checks
    // area mismatch
    c = in;
    c.start_area = 200;
    CHECK(!OrderStartCheck(c, why, sizeof(why)) && std::strcmp(why, "Order 4 starts in area 200; story_area 200 first") == 0);
    c.id = 650;
    CHECK(OrderStartCheck(c, why, sizeof(why)));  // m650 skips the area check only
    c.other_running_order = 7;
    CHECK(!OrderStartCheck(c, why, sizeof(why)));
    // round 35 S2, story_order_id: ops 0 / 1 / 5 only (never 2 complete, 4 fail), a whole id 1 .. 2^32 - 1
    CHECK(OrderIdOpOk(0) && OrderIdOpOk(1) && OrderIdOpOk(5));
    CHECK(!OrderIdOpOk(2) && !OrderIdOpOk(3) && !OrderIdOpOk(4) && !OrderIdOpOk(-1) && !OrderIdOpOk(6));
    CHECK(OrderIdOk(20615) && OrderIdOk(1) && OrderIdOk(4294967295.0));
    CHECK(!OrderIdOk(0) && !OrderIdOk(-5) && !OrderIdOk(20615.5) && !OrderIdOk(4294967296.0));
    // round 35 rematch, story_scene: ops 0 log / 1 on / 2 off; 1 and 2 write
    CHECK(SceneOpOk(0) && SceneOpOk(1) && SceneOpOk(2) && !SceneOpOk(3) && !SceneOpOk(-1) && !SceneOpOk(4) && !SceneOpOk(5));
    CHECK(!SceneOpWrites(0) && SceneOpWrites(1) && SceneOpWrites(2));
    {  // review: the ids 1 / 2 may write and the state they need (the order running, its area, BossBattle; off never under a fight)
        CHECK(SceneWriteArea(20615) == 600 && SceneWriteArea(615) == 600 && SceneWriteArea(20610) == 1400);
        CHECK(SceneWriteArea(25610) == -1 && SceneWriteArea(25615) == -1 && SceneWriteArea(610) == -1 && SceneWriteArea(0) == -1);
        SceneWriteIn on;
        on.op = 1, on.id = 20615, on.info_ok = true, on.attempt = 4, on.current_area = 600, on.boss_battle = true;
        CHECK(SceneWriteRefusal(on) == nullptr);
        SceneWriteIn x = on;
        x.attempt = 0x800;
        CHECK(SceneWriteRefusal(x) == nullptr);
        x = on, x.attempt = 1;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "not running"));
        x = on, x.attempt = 0;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = on, x.current_area = 200;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "(600)"));
        x = on, x.boss_battle = false;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "BossBattle"));
        x = on, x.info_ok = false;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = on, x.id = 25610;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "ranking"));
        x = on, x.id = 20610, x.current_area = 1400;
        CHECK(SceneWriteRefusal(x) == nullptr);
        SceneWriteIn off;
        off.op = 2, off.id = 20615, off.info_ok = true, off.attempt = 1, off.current_area = 600;
        CHECK(SceneWriteRefusal(off) == nullptr);
        x = off, x.attempt = 4;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "running"));
        x = off, x.boss_battle = true;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = off, x.higgs_fight = true;
        CHECK(SceneWriteRefusal(x) && std::strstr(SceneWriteRefusal(x), "HiggsFight"));
        x = off, x.info_ok = false;
        CHECK(SceneWriteRefusal(x) != nullptr);
        x = off, x.op = 0;
        CHECK(SceneWriteRefusal(x) != nullptr);
    }
    {  // the mission GUID table in memory order, and its text form (the ds/mission data's GUID strings)
        std::uint8_t g[16] = {};
        char t[40];
        CHECK(MissionGuidOf(20615, g) && g[0] == 0xC2 && g[3] == 0xD2 && g[15] == 0x50);
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "d2dc90c2-d7c8-6a4e-b170-12f286b9ad50") == 0);
        CHECK(MissionGuidOf(615, g));
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "8043b3b9-8b87-d543-82ae-8977a0c80d7b") == 0);
        CHECK(MissionGuidOf(20610, g));
        GuidText(g, t, sizeof(t));
        CHECK(std::strcmp(t, "5ac2a802-ddcd-e842-ba55-761c68e6625c") == 0);
        CHECK(!MissionGuidOf(610, g) && !MissionGuidOf(25610, g) && !MissionGuidOf(0, g));
        // the DSMissionSceneContext GUID bytes story_jump checks at 0x144DD95F0 read as the data's 182b9aef-6257-af4d-9840-...
        const std::uint8_t ctx[16] = {0xEF, 0x9A, 0x2B, 0x18, 0x57, 0x62, 0x4D, 0xAF, 0x98, 0x40, 0xE1, 0xF4, 0x26, 0xC1, 0xA1, 0xC2};
        GuidText(ctx, t, sizeof(t));
        CHECK(std::strcmp(t, "182b9aef-6257-af4d-9840-e1f426c1a1c2") == 0);
    }
    {  // story_area's arrival presets: b01 on the Beach only; none keeps ArrivalPoint
        CHECK(ArrivalPresetId("b01") == 1 && ArrivalPresetId("none") == 0 && ArrivalPresetId("0") == 0);
        CHECK(ArrivalPresetId("B01") == -1 && ArrivalPresetId("b02") == -1 && ArrivalPresetId("") == -1 && ArrivalPresetId(nullptr) == -1);
        CHECK(std::strcmp(ArrivalPresetName(1), "b01") == 0 && std::strcmp(ArrivalPresetName(0), "none") == 0);
        ArrivalPose p{};
        const char* w = nullptr;
        CHECK(ArrivalPresetPoint(600, 1, &p, &w) && !w);
        CHECK(std::strcmp(p.locator, "ch_area_locator_b01_from_04_m00610") == 0);
        CHECK(p.pos[0] == -694.44 && p.pos[1] == 165.39 && p.pos[2] > 103.97 && p.pos[2] < 103.99);
        CHECK(p.rot[0] < -0.99f && p.rot[1] < -0.06f && p.rot[1] > -0.062f && p.rot[8] == 1.0f);
        const double len0 = static_cast<double>(p.rot[0]) * p.rot[0] + static_cast<double>(p.rot[1]) * p.rot[1];
        CHECK(len0 > 0.9999 && len0 < 1.0001);  // Col0 unit length
        CHECK(p.rot[3] == -p.rot[1] && p.rot[4] == p.rot[0]);  // Col1 = Col0 turned +90 degrees
        // ~133 m (horizontal) from the cs07_00800 origin (-596, 75), inside its 250 m radius
        const double dx = p.pos[0] - -596.0, dy = p.pos[1] - 75.0;
        CHECK(dx * dx + dy * dy > 125.0 * 125.0 && dx * dx + dy * dy < 140.0 * 140.0);
        CHECK(!ArrivalPresetPoint(500, 1, &p, &w) && w && std::strstr(w, "area 600 only"));
        CHECK(!ArrivalPresetPoint(600, 2, &p, &w) && w && std::strstr(w, "unknown"));
        CHECK(!ArrivalPresetPoint(600, 0, &p, &w) && w);  // 0 is "none": not a preset pose (AreaCmd uses ArrivalPoint then)
        ArrivalPose a{};
        CHECK(ArrivalPoint(600, &a) && std::strcmp(a.locator, "locator_00650_knot_space_sam_position") == 0);  // unchanged without a preset
    }
    // a mission not in the Order list (order_no -1): its own start checks as story_order 1's
    OrderStartIn x;
    x.order_no = -1;
    x.id = 20615;
    x.order_state = kOrderCompleted;
    CHECK(!OrderStartCheck(x, why, sizeof(why)));
    x.order_state = kOrderNotStarted;
    CHECK(OrderStartCheck(x, why, sizeof(why)));
    // an unknown start area is not a refusal
    c = in;
    c.start_area = -1;
    CHECK(OrderStartCheck(c, nullptr, 0));
    CHECK(OrderSkipsCapacity(500) && OrderSkipsCapacity(615) && OrderSkipsCapacity(630) && !OrderSkipsCapacity(650) && OrderSkipsArea(650));
    CHECK(AttemptRunning(4) && AttemptRunning(0x800) && !AttemptRunning(16) && !AttemptRunning(1));
}

// G29 (round 37): "Order N" is the running record, else the story order, never a nightmare rematch that shares its Order No.
OrderCandidate Cand(std::uint64_t id, bool order_record, bool has_info, std::uint16_t attempt) {
    OrderCandidate c;
    c.id = id;
    c.order_record = order_record;
    c.has_info = has_info;
    c.attempt = attempt;
    return c;
}
void TestOrderPick() {
    CHECK(NightmareMissionId(25320) && NightmareMissionId(20615) && NightmareMissionId(25130) && !NightmareMissionId(20) && !NightmareMissionId(615) &&
          !NightmareMissionId(19999) && !NightmareMissionId(30000));
    CHECK(PickOrderRecord(nullptr, 0) == -1);
    // point 11 (probe run 20261203-204052): 25320 first in the list, 20 in progress -> 20
    const OrderCandidate p11[] = {Cand(25320, false, true, 1), Cand(20, true, true, 4)};
    CHECK(PickOrderRecord(p11, 2) == 1);
    // the same when the nightmare record reads as an order record too (its RTTI is not known before the run)
    const OrderCandidate p11b[] = {Cand(25320, true, true, 1), Cand(20, true, true, 4)};
    CHECK(PickOrderRecord(p11b, 2) == 1);
    // point 12 before story_order 1 4: nothing runs -> the story order (40), not 25500
    const OrderCandidate p12[] = {Cand(25500, true, true, 1), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12, 2) == 1);
    // a nightmare record that runs (the old lab start of 25500) is what 'story 0' lists: picked while it runs
    const OrderCandidate p12r[] = {Cand(25500, true, true, 4), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12r, 2) == 0);
    const OrderCandidate p12c[] = {Cand(25500, true, true, 0x800), Cand(40, true, true, 1)};
    CHECK(PickOrderRecord(p12c, 2) == 0);
    // both run: the story order
    const OrderCandidate both[] = {Cand(25500, true, true, 4), Cand(40, true, true, 4)};
    CHECK(PickOrderRecord(both, 2) == 1);
    // no info: the attempt is not read, so not running
    const OrderCandidate noinfo[] = {Cand(40, true, false, 4), Cand(41, true, true, 1)};
    CHECK(PickOrderRecord(noinfo, 2) == 1);
    // a story order record beats another story-range record of another type; ties keep the list's order
    const OrderCandidate kinds[] = {Cand(70, false, true, 1), Cand(71, true, true, 1), Cand(72, true, true, 1)};
    CHECK(PickOrderRecord(kinds, 3) == 1);
    // one record (a sub order): itself, whatever it reads
    const OrderCandidate sub[] = {Cand(65, true, true, 4)};
    CHECK(PickOrderRecord(sub, 1) == 0);
    const OrderCandidate lone[] = {Cand(25610, false, false, 0)};
    CHECK(PickOrderRecord(lone, 1) == 0);
}

void TestCatalogue() {
    using namespace st::storycat;
    // GitHub issue #2 stage 0: the scan appended 144 demo rows after the 51 hand-kept ones and the root table (4697 roots); r5
    // stage 0 g appended the two X2 rows (195 cs76_s02450, 196 cs07_s00500)
    static_assert(kCutCount == 611 && kDemoCount == 197 && kMovieCount == 54 && kRootCount == 4697, "catalogue sizes");
    static_assert(kLegacyDemoCount == 51, "the hand-kept rows");
    // cs00_s00200: "9dc1f9f5-26c7-b543-987e-978839d9041d" (Windows text), the raw bytes are its bytes_le
    const std::uint8_t g[16] = {0xf5, 0xf9, 0xc1, 0x9d, 0xc7, 0x26, 0x43, 0xb5, 0x98, 0x7e, 0x97, 0x88, 0x39, 0xd9, 0x04, 0x1d};
    CHECK(CutName(g) && std::strcmp(CutName(g), "cs00_s00200") == 0);
    const int r = FindCut(g);
    CHECK(r >= 0 && std::strcmp(Cut(r)->orders, "1") == 0 && std::strcmp(Cut(r)->episode, "0") == 0);
    std::uint8_t z[16] = {};
    CHECK(FindCut(z) == -1 && FindDemo(z) == -1 && CutName(nullptr) == nullptr);  // the two demo rows with no GUID never match
    CHECK(!Cut(-1) && !Cut(kCutCount) && Demo(0) && !Movie(kMovieCount));
    const int m = FindName(kMovies, "sq_cs02_s00400");
    CHECK(m >= 0 && FindMovie(Movie(m)->guid) == m);
    const int d = FindName(kDemos, "cs00_s00100");
    CHECK(d == 0 && Demo(d)->order == 1 && Demo(d)->area == 0 && FindDemo(Demo(d)->guid) == 0);
    for (int i = 0; i < kDemoCount; ++i) CHECK(st::storyrules::KnownArea(kDemos[i].area));
    // the root sequence network (round 32): cs02_s00850's is 2a5c9947-c960-9948-bbfa-4797e798a102 (bytes_le); 49 of 51 rows have one
    const int r16 = FindName(kDemos, "cs02_s00850");
    const std::uint8_t n16[16] = {0x47, 0x99, 0x5c, 0x2a, 0x60, 0xc9, 0x48, 0x99, 0xbb, 0xfa, 0x47, 0x97, 0xe7, 0x98, 0xa1, 0x02};
    CHECK(r16 == 16 && std::memcmp(Demo(r16)->net, n16, 16) == 0);
    int with_net = 0;  // the hand-kept rows' counts (the scan's rows all have a network)
    for (int i = 0; i < kLegacyDemoCount; ++i) with_net += GuidZero(kDemos[i].net) ? 0 : 1;
    CHECK(with_net == 49);
    // the play fact (round 32): ldfn_00060_Cs02S00850_play, 25cf7359-105c-5344-ac80-1b6b480f7929, Global, not persistent
    const std::uint8_t p16[16] = {0x59, 0x73, 0xcf, 0x25, 0x5c, 0x10, 0x44, 0x53, 0xac, 0x80, 0x1b, 0x6b, 0x48, 0x0f, 0x79, 0x29};
    CHECK(std::memcmp(Demo(r16)->play, p16, 16) == 0 && std::strcmp(Demo(r16)->play_name, "ldfn_00060_Cs02S00850_play") == 0 && Demo(r16)->play_persistent == 0);
    int with_play = 0, persistent = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        if (i < kLegacyDemoCount) with_play += GuidZero(kDemos[i].play) ? 0 : 1;
        if (i < kLegacyDemoCount) persistent += kDemos[i].play_persistent;
        CHECK(GuidZero(kDemos[i].play) == (kDemos[i].play_name[0] == 0));  // a GUID has its name
    }
    CHECK(with_play == 49);
    CHECK(persistent == 8);  // ldf_00010_Cs00S00300_play and seven ldfp_: story_cut puts their value back
    // round 33 review fix (the cut follow's binding): a demo scene's root network, with its play fact or without one
    for (const int rows : {kRowsLegacy, kRowsFollowable}) {
        CHECK(FindDemoNet(n16, nullptr, rows) == 16 && FindDemoNet(n16, z, rows) == 16 && FindDemoNet(n16, p16, rows) == 16);
        CHECK(FindDemoNet(n16, n16, rows) == -1);  // another play fact: not that row's
        CHECK(FindDemoNet(z, nullptr, rows) == -1 && FindDemoNet(nullptr, p16, rows) == -1 && FindDemoNet(p16, nullptr, rows) == -1);
    }
    CHECK(FindDemoNet(n16, nullptr, kRowsNone) == -1 && FindDemoNet(n16, p16, kRowsNone) == -1);  // cut_rows=0: nothing is bound
    // every row's GUID is unique in its list
    for (int i = 0; i < kMovieCount; ++i) CHECK(FindMovie(kMovies[i].guid) == i);
    // issue #2 stage 2: cut_rows=1 binds the hand-kept rows only (v1.0.3); cut_rows=2 every followable row (and the boss rows,
    // for their refusal): each bound row's own network and play fact find it (or an earlier bound row with the same pair)
    for (int i = 0; i < kDemoCount; ++i) {
        const DemoRow& row = kDemos[i];
        if (GuidZero(row.net)) continue;
        const int legacy = FindDemoNet(row.net, row.play, kRowsLegacy);
        CHECK(legacy < kLegacyDemoCount);
        if (i < kLegacyDemoCount) CHECK(legacy >= 0 && legacy <= i);
        const int all = FindDemoNet(row.net, row.play, kRowsFollowable);
        if (DemoInRows(i, kRowsFollowable)) CHECK(all >= 0 && all <= i && std::memcmp(kDemos[all].play, row.play, 16) == 0);
        if (all >= 0) CHECK(DemoInRows(all, kRowsFollowable));
        CHECK(FindDemoNet(row.net, row.play, kRowsNone) == -1);
    }
}

// "23495c0d-5b58-8944-af95-bf5f4c2ce41b" (Windows text, as tools/testenv/cut-roots.txt and the logs write it) to its bytes_le
void GuidLe(const char* t, std::uint8_t (&g)[16]) {
    std::uint8_t be[16] = {};
    int k = 0;
    for (const char* c = t; *c && k < 32; ++c) {
        if (*c == '-') continue;
        const int v = (*c >= '0' && *c <= '9') ? *c - '0' : (*c | 0x20) - 'a' + 10;
        be[k / 2] = static_cast<std::uint8_t>(be[k / 2] | (k % 2 ? v : v << 4));
        ++k;
    }
    const int order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; ++i) g[i] = be[order[i]];
}

// GitHub issue #2 stage 0 / 1: the runtime root table (FindRoot names every root the runs logged) and the demo table's rules.
void TestRootTable() {
    using namespace st::storycat;
    // sorted by memcmp (FindRoot bisects), unique, and each finds itself
    for (int i = 1; i < kRootCount; ++i) CHECK(std::memcmp(kRoots[i - 1].guid, kRoots[i].guid, 16) < 0);
    for (int i = 0; i < kRootCount; ++i) CHECK(FindRoot(kRoots[i].guid) == i);
    for (int i = 0; i < kRootCount; ++i) CHECK(kRoots[i].row == -1 || (kRoots[i].row >= 0 && kRoots[i].row < kDemoCount));
    std::uint8_t z[16] = {};
    CHECK(FindRoot(z) == -1 && FindRoot(nullptr) == -1 && !Root(-1) && !Root(kRootCount));
    // the 19 non-zero roots the runs logged (cutguids.txt, rounds 32-48): name, class, demo row
    struct Logged {
        const char* guid;
        const char* name;
        int cls, row;
    };
    const Logged logged[] = {
        {"23495c0d-5b58-8944-af95-bf5f4c2ce41b", "sqCs00S00200", kRootStory, 1},
        {"f2e066dc-b421-3d49-aa92-fafc4119e020", "sqCs00S00220", kRootStory, 51},
        {"d28a86f5-14bb-1045-8e37-da71b369104d", "sqCs04S00310", kRootStory, 78},
        {"c1882621-b4b5-a042-8d96-878fe842ad65", "BindPlayerForSettingShaderVariables_Sequence", kRootRoom, -1},
        {"e3f62619-e5a4-5b48-b323-f827e218e8d8", "sqCs71S00720_02", kRootRoom, -1},
        {"2cb4bc21-6b66-3b40-a45c-ae8c17d6e28a", "sqCs50S00812", kRootCutin, -1},
        {"709edcce-46de-a849-8ec3-6b82602c67c1", "sqCs50S00810", kRootCutin, -1},
        {"f10ef6d6-61c3-0d42-927a-aafbf62d68fd", "sqCs02S00850", kRootStory, 16},
        {"65f031e1-c65f-ea40-8c09-d98424c9a56c", "sqCs71S00725", kRootRoom, -1},
        {"0bf1cb8f-329f-2f4f-8bd5-fd654fa93cbc", "sqCs99S00200", kRootDeath, -1},
        {"c8706a5b-5fb1-0a4f-b5ab-fc5b26460cdd", "sqCs50S00811", kRootCutin, -1},
        {"67bc410b-640a-9643-8015-7835e9387a86", "sqCs00S00110", kRootStory, 0},  // r5 stage 0 e: an X1 sub-root of row 0's network
        {"54d65d18-4b79-7b48-ad73-6a130cffc499", "c320", kRootDeath, -1},
        {"542f0dc8-d67b-ec4f-a7a2-84155a5af00d", "sqCs50S01041", kRootCutin, -1},
        {"19e88f01-65ef-e54f-a1c5-d575528e3b17", "c300_02", kRootDeath, -1},
        {"0b6f2523-06ed-b94e-9d1d-7e11e021009e", "c100", kRootDeath, -1},
        {"8ca1c55f-81ae-f94d-9983-eb5a046741e7", "c300", kRootDeath, -1},
        {"6853f570-5bc0-9f4e-b900-37537d1e466b", "c330", kRootDeath, -1},
        {"54b74742-c771-d547-92c1-7b7efe4a640d", "c100", kRootDeath, -1},
    };
    for (const Logged& l : logged) {
        std::uint8_t g[16];
        GuidLe(l.guid, g);
        const RootRow* r = Root(FindRoot(g));
        CHECK(r && std::strcmp(r->name, l.name) == 0 && r->cls == l.cls && r->row == l.row);
        // only the story roots are ever shared (the cut-ins stay per player while kCutinsShared is false)
        CHECK(r && RootClassShared(r->cls) == (l.cls == kRootStory));
    }
    CHECK(!kCutinsShared && !RootClassShared(kRootCutin) && RootClassShared(kRootStory) && !RootClassShared(kRootDeath) && !RootClassShared(kRootRoom));
    // a story root always names its demo row; any root with a row (a demo network's other roots: its helpers, death cut-ins)
    // is in that demo's mission
    for (int i = 0; i < kRootCount; ++i) {
        if (kRoots[i].cls == kRootStory) CHECK(kRoots[i].row >= 0);
        if (kRoots[i].row >= 0) CHECK(Demo(kRoots[i].row)->mission == kRoots[i].mission);
    }
    // the log text
    char t[160];
    std::uint8_t g[16];
    GuidLe("23495c0d-5b58-8944-af95-bf5f4c2ce41b", g);
    RootText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "sqCs00S00200 (story, mission 10, row 1 cs00_s00200)") == 0);
    GuidLe("0bf1cb8f-329f-2f4f-8bd5-fd654fa93cbc", g);
    RootText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "sqCs99S00200 (death)") == 0);
    GuidLe("8ca1c55f-81ae-f94d-9983-eb5a046741e7", g);
    RootText(g, t, sizeof(t));
    CHECK(std::strcmp(t, "c300 (death, mission 10)") == 0);
    RootText(z, t, sizeof(t));
    CHECK(std::strcmp(t, "not in the root table") == 0);
    RootText(g, t, 6);  // truncated, still terminated
    CHECK(std::strlen(t) == 5);
    // the demo table's rules: a followable row has its Scene GUID and its play fact; a chained demo is never positional;
    // a hand-kept row is reviewed a boss fight's exactly when its play fact names one (the boss column DemoBoss replaced
    // round 35's name parse BossFightCutMission in stage 2: the two agree on every hand-kept row)
    int followable = 0, armable = 0, bound = 0, legacy_followable = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        const DemoRow& d = kDemos[i];
        if (DemoFollowable(d) && DemoSinceOk(d, kRowsAll)) {  // as cut_rows 1-3 see it (r5 stage 0's data counts from 4)
            ++followable;
            if (i < kLegacyDemoCount) ++legacy_followable;
            CHECK(!GuidZero(d.guid) && !GuidZero(d.play) && d.cls == kDemoStory && d.mission > 0 && d.review == kReviewOk);
        }
        if (d.chain) CHECK(!DemoPositional(d));
        if (GuidZero(d.guid)) CHECK(!DemoFollowable(d));
        CHECK(d.review >= kReviewNone && d.review <= kReviewRoom);
        CHECK(d.cls >= kDemoStory && d.cls <= kDemoOther && d.trig >= kTrigNone && d.trig <= kTrigNode);
        CHECK(d.setter >= kSetUnknown && d.setter <= kSetMixed);
        if (d.review == kReviewNone) CHECK(!DemoFollowable(d) && !DemoInRows(i, kRowsFollowable));  // unreviewed: never followed
        if (d.review == kReviewRoom) CHECK(!DemoFollowable(d) && !DemoInRows(i, kRowsFollowable));  // the private room: per player
        if (i < kLegacyDemoCount && !GuidZero(d.play)) {
            CHECK((d.review == kReviewBoss) == (st::scenerules::BossFightCutMission(d.play_name) != 0));
            CHECK(DemoBoss(d) == (st::scenerules::BossFightCutMission(d.play_name) != 0));
            if (DemoBoss(d)) CHECK(d.mission == st::scenerules::BossFightCutMission(d.play_name));  // the refusal's text
        }
        // the bound sets: cut_rows=3 is the followable rows and the boss rows; cut_rows=2 the same but a scanned row only with
        // its mission graph as the play fact's setter, and the hand-kept story rows as v1.0.3 bound them (with or without a
        // Scene GUID); cut_rows=1 the hand-kept rows; 0 none
        if (i < kLegacyDemoCount) CHECK(DemoInRows(i, kRowsFollowable) == (DemoLegacyStory(i) || DemoBoss(d)));
        else CHECK(DemoInRows(i, kRowsFollowable) == (DemoSinceOk(d, kRowsFollowable) && ((DemoFollowable(d) && d.setter == kSetGraph) || DemoBoss(d))));
        if (i < kLegacyDemoCount) CHECK(DemoInRows(i, kRowsAll) == DemoInRows(i, kRowsFollowable));
        else CHECK(DemoInRows(i, kRowsAll) == (DemoSinceOk(d, kRowsAll) && (DemoFollowable(d) || DemoBoss(d))));
        if (DemoInRows(i, kRowsFollowable)) CHECK(DemoInRows(i, kRowsAll));
        // every hand-kept row v1.0.3 bound stays bound by the default, but the death and the mission-0 rows (29, 50)
        if (i < kLegacyDemoCount && i != 29 && i != 50) CHECK(DemoInRows(i, kRowsFollowable));
        CHECK(DemoInRows(i, kRowsLegacy) == (i < kLegacyDemoCount));
        CHECK(!DemoInRows(i, kRowsNone));
        bound += DemoInRows(i, kRowsFollowable) ? 1 : 0;
        // the arming filter: bound, a play fact, never a boss row; a scanned row only with its mission graph as the setter
        if (DemoArmable(i, kRowsFollowable)) {
            ++armable;
            CHECK(DemoInRows(i, kRowsFollowable) && !DemoBoss(d) && !GuidZero(d.play));
            if (i >= kLegacyDemoCount) CHECK(d.setter == kSetGraph && DemoFollowable(d));
        }
        // cut_rows=3 binds more rows but arms the same ones (a scanned row only with the graph as its setter)
        CHECK(DemoArmable(i, kRowsAll) == DemoArmable(i, kRowsFollowable));
        if (i >= kLegacyDemoCount && d.setter != kSetGraph)
            CHECK(!DemoArmable(i, kRowsFollowable) && !DemoArmable(i, kRowsLegacy) && !DemoArmable(i, kRowsAll));
        if (DemoBoss(d)) CHECK(!DemoArmable(i, kRowsFollowable) && !DemoArmable(i, kRowsLegacy));
        // cut_rows=1 arms as v1.0.3 did: every hand-kept row with a play fact that is not a boss fight's
        CHECK(DemoArmable(i, kRowsLegacy) == (i < kLegacyDemoCount && !GuidZero(d.play) && st::scenerules::BossFightCutMission(d.play_name) == 0));
        CHECK(!DemoArmable(i, kRowsNone));
    }
    // v1.5.3 (cut_room_own): the private room's rows are never held (story_jump's armed table), the open world's still are
    {
        const auto own = [](const char* n) {
            for (int i = 0; i < kDemoCount; ++i)
                if (std::strcmp(kDemos[i].name, n) == 0) return DemoRoomOwn(i);
            CHECK(false);
            return false;
        };
        CHECK(own("cs02_s00320") && own("cs02_s00500") && own("cs02_s01200") && own("cs02_s01300"));
        CHECK(!own("cs00_s00200") && !own("cs01_s00300") && !own("cs01_s00700") && !own("cs02_s00850") && !own("cs02_s01910"));
        CHECK(!DemoRoomOwn(-1) && !DemoRoomOwn(kDemoCount));
    }
    // the demo-review.txt counts as stage 0 left them: 130 ok, 14 boss; 126 ok rows are followable (4 story rows lack a Scene
    // GUID); 44 of them are hand-kept. The default binds 46 hand-kept story rows (44 and the two without a Scene GUID), the
    // scanned graph-set followable rows and the 14 boss rows
    int graph_scanned = 0, all_bound = 0;
    for (int i = kLegacyDemoCount; i < kDemoCount; ++i)
        graph_scanned += DemoFollowable(kDemos[i]) && DemoSinceOk(kDemos[i], kRowsAll) && kDemos[i].setter == kSetGraph ? 1 : 0;
    for (int i = 0; i < kDemoCount; ++i) all_bound += DemoInRows(i, kRowsAll) ? 1 : 0;
    CHECK(followable == 126 && legacy_followable == 44 && all_bound == 142);  // 140 and the two hand-kept rows without a Scene GUID
    CHECK(graph_scanned >= 1 && bound == 46 + graph_scanned + 14);
    CHECK(armable >= legacy_followable && armable <= legacy_followable + 2 + 3);
    CHECK(DemoFollowable(kDemos[1]) && DemoArmable(1, kRowsFollowable));  // cs00_s00200: mission 10's graph sets its play fact
    // the two hand-kept rows without a Scene GUID (cs02_s03610, cs03_s00150) are not followable (no teleport to their scene),
    // but stay bound and armed by the default as in v1.0.3 (the follow starts them when her network is here). r5 stage 0 f found
    // their Scenes: those count from cut_rows=4 only (DemoSceneAt)
    for (const char* n : {"cs02_s03610", "cs03_s00150"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= 0 && r < kLegacyDemoCount && GuidZero(DemoSceneAt(kDemos[r], kRowsAll)) && DemoLegacyStory(r));
        CHECK(r >= 0 && kDemos[r].since == kRowsReviewed && !GuidZero(DemoSceneAt(kDemos[r], kRowsReviewed)) && !DemoSinceOk(kDemos[r], kRowsAll));
        CHECK(DemoInRows(r, kRowsFollowable) && DemoInRows(r, kRowsAll) && DemoInRows(r, kRowsLegacy));
        CHECK(DemoArmable(r, kRowsFollowable) == DemoArmable(r, kRowsLegacy) && DemoArmable(r, kRowsFollowable));
        CHECK(FindDemoNet(kDemos[r].net, kDemos[r].play, kRowsFollowable) == r && FindDemoNet(kDemos[r].net, kDemos[r].play, kRowsLegacy) == r);
    }
    // a scanned followable row whose play fact a network sets: bound only by cut_rows=3 (the follow would set that fact itself)
    {
        int net_row = -1;
        for (int i = kLegacyDemoCount; i < kDemoCount && net_row < 0; ++i)
            if (DemoFollowable(kDemos[i]) && kDemos[i].setter == kSetNetwork) net_row = i;
        CHECK(net_row >= 0 && !DemoInRows(net_row, kRowsFollowable) && DemoInRows(net_row, kRowsAll));
        CHECK(FindDemoNet(kDemos[net_row].net, kDemos[net_row].play, kRowsFollowable) != net_row);
    }
    // the default is 3 (run 20261207-220921): every followable row, whatever its setter; its proof row cs02_s01910 (setter
    // script) is bound by it and found by its network and play fact, and is not armable (the hold stays graph-set only)
    {
        static_assert(kRowsDefault == kRowsAll, "cut_rows defaults to 3");
        int proof = -1;
        for (int i = kLegacyDemoCount; i < kDemoCount && proof < 0; ++i)
            if (std::strcmp(kDemos[i].name, "cs02_s01910") == 0) proof = i;
        CHECK(proof >= 0 && kDemos[proof].setter == kSetScript && DemoFollowable(kDemos[proof]));
        CHECK(proof >= 0 && DemoInRows(proof, kRowsDefault) && !DemoInRows(proof, kRowsFollowable) && !DemoArmable(proof, kRowsDefault));
        CHECK(proof >= 0 && FindDemoNet(kDemos[proof].net, kDemos[proof].play, kRowsDefault) == proof);
    }
    // a second row of a network is never armable by the default nor by 3: OnPlan's repeat test drops a second CUTPLAN of the same
    // network in one cut, so a held set of it would get no merge (a data change that arms one needs OnPlan made row-exact)
    for (int i = 0; i < kDemoCount; ++i) {
        if (GuidZero(kDemos[i].net)) continue;
        for (const int rows : {kRowsFollowable, kRowsAll}) {
            int lst[16];
            const int k = DemoRowsOfNet(kDemos[i].net, rows, lst, 16);
            for (int a = 1; a < k && a < 16; ++a) CHECK(!DemoArmable(lst[a], rows));
        }
    }
    // a boss row stays bound (the refusal names it) but is never followable nor armed: cs07_00800 (mission 615)
    const int b36 = FindName(kDemos, "cs07_00800");
    CHECK(b36 == 36 && DemoBoss(kDemos[b36]) && !DemoFollowable(kDemos[b36]) && DemoInRows(b36, kRowsFollowable));
    CHECK(FindDemoNet(kDemos[b36].net, kDemos[b36].play, kRowsFollowable) == b36 && !DemoArmable(b36, kRowsFollowable));
    // a scanned boss row (no 615 in its play fact's name) is bound by its review: cs08_s01090 (mission 640)
    const int b135 = FindName(kDemos, "cs08_s01090");
    CHECK(b135 >= kLegacyDemoCount && DemoBoss(kDemos[b135]) && st::scenerules::BossFightCutMission(kDemos[b135].play_name) == 0);
    CHECK(FindDemoNet(kDemos[b135].net, kDemos[b135].play, kRowsFollowable) == b135 && FindDemoNet(kDemos[b135].net, kDemos[b135].play, kRowsLegacy) == -1);
    // the watch's rows of one network instance: 37abf773 holds cs00_s00200 (row 1, play e894e017) and cs00_s00220 (row 51)
    std::uint8_t net37[16], play200[16];
    GuidLe("37abf773-e1d8-7746-87a8-33417173ef24", net37);
    GuidLe("e894e017-9696-f944-a2bd-8142b7f10f7e", play200);
    CHECK(std::memcmp(kDemos[1].net, net37, 16) == 0 && std::memcmp(kDemos[1].play, play200, 16) == 0);
    int wr[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    CHECK(DemoRowsOfNet(net37, kRowsAll, wr, 8) == 2 && wr[0] == 1 && wr[1] == 51 && std::strcmp(kDemos[51].name, "cs00_s00220") == 0);
    CHECK(DemoInRows(51, kRowsAll) && !DemoArmable(51, kRowsAll));  // its play fact's setter is not the graph: watched, not armed
    CHECK(FindDemoNet(net37, kDemos[51].play, kRowsAll) == 51 && FindDemoNet(net37, nullptr, kRowsAll) == 1);
    // by the default only cs00_s00200 (its setter is the graph; cs00_s00220's is not)
    CHECK(DemoRowsOfNet(net37, kRowsFollowable, wr, 8) == 1 && wr[0] == 1 && !DemoInRows(51, kRowsFollowable));
    CHECK(DemoRowsOfNet(net37, kRowsLegacy, wr, 8) == 1 && wr[0] == 1);
    CHECK(DemoRowsOfNet(net37, kRowsNone, wr, 8) == 0 && DemoRowsOfNet(z, kRowsFollowable, wr, 8) == 0 && DemoRowsOfNet(nullptr, kRowsFollowable, wr, 8) == 0);
    CHECK(DemoRowsOfNet(net37, kRowsAll, nullptr, 0) == 2);  // counted without an out array
    wr[1] = -7;
    CHECK(DemoRowsOfNet(net37, kRowsAll, wr, 1) == 2 && wr[0] == 1 && wr[1] == -7);  // at most cap written
    // cs03_s00100 and its _parent row share their network and their play fact: one watch entry (the first row)
    const int r22 = FindName(kDemos, "cs03_s00100");
    CHECK(r22 == 22 && DemoRowsOfNet(kDemos[r22].net, kRowsLegacy, wr, 8) == 1 && wr[0] == 22);
    // every multi-row network of the table: each row's watch list holds only rows of that network, each play fact once
    for (int i = 0; i < kDemoCount; ++i) {
        if (GuidZero(kDemos[i].net)) continue;
        int lst[16];
        const int k = DemoRowsOfNet(kDemos[i].net, kRowsAll, lst, 16);
        CHECK(k <= 8);  // story_jump's per-instance array
        for (int a = 0; a < k && a < 16; ++a) {
            CHECK(std::memcmp(kDemos[lst[a]].net, kDemos[i].net, 16) == 0 && DemoInRows(lst[a], kRowsAll));
            for (int c = 0; c < a; ++c) CHECK(std::memcmp(kDemos[lst[a]].play, kDemos[lst[c]].play, 16) != 0);
        }
        if (DemoInRows(i, kRowsAll) && !GuidZero(kDemos[i].play)) {
            bool in = false;
            for (int a = 0; a < k && a < 16; ++a) in = in || std::memcmp(kDemos[lst[a]].play, kDemos[i].play, 16) == 0;
            CHECK(in);
        }
    }
    DemoRow chained = kDemos[1];
    chained.chain = 1;
    CHECK(!DemoPositional(chained));
    chained.chain = 0;
    chained.trig = kTrigNode;
    CHECK(!DemoPositional(chained));
    DemoRow noscene = kDemos[1];
    std::memset(noscene.guid, 0, 16);
    CHECK(!DemoFollowable(noscene));
    // the mission beats (cs5x-cs7x in a mission folder with a play fact): story, never pulled
    for (const char* n : {"cs50_s01010", "cs56_s50110", "cs56_s50130", "cs53_s12010", "cs53_s00300", "cs50_s56000", "cs76s02550"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= 0 && DemoBeat(kDemos[r]));
    }
    for (const char* n : {"cs00_s00200", "cs02_s00850", "cs04_s00310", "cs07_00800", "cs99_s00100", "cs03_s01000"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= 0 && !DemoBeat(kDemos[r]));
    }
    DemoRow beat0 = kDemos[FindName(kDemos, "cs56_s50130")];
    beat0.mission = 0;  // not in a mission folder: not a beat (a resident cut-in's)
    CHECK(!DemoBeat(beat0));
    beat0.name = "cs4";
    CHECK(!DemoBeat(beat0));
}

// GitHub issue #2 r5 stage 0 (catalogue data and review): the columns room_parent / force_safe / allowed_parent / since, the
// X1 sub-roots, the X2 rows, the L Scene GUIDs, the reviewed class I rows (cut_rows=4) and the mirror allow-list.
void TestStage0Catalogue() {
    using namespace st::storycat;
    // cut_rows 1-3 bind and arm exactly what they did before stage 0 (snapshot of the bound lists, taken with the pre-stage-0
    // header and .inc)
    const int bound1[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50};
    const int armed1[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33, 34, 35, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49};
    const int bound2[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 60, 61, 82, 117, 122, 123, 135, 136, 137, 146, 147, 148};
    const int armed2[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33, 34, 35, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 82};
    const int bound3[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 51, 52, 59, 60, 61, 62, 65, 66, 67, 68, 69, 72, 73, 74, 75, 76, 77, 78, 79, 82, 83, 84, 85, 86, 87, 88, 89, 94, 95, 96, 97, 98, 99, 101, 102, 103, 104, 105, 106, 109, 111, 117, 119, 122, 123, 128, 129, 130, 131, 132, 135, 136, 137, 138, 139, 142, 143, 144, 145, 146, 147, 148, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161, 162, 163, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 189, 190, 191, 192, 193, 194};
    const int armed3[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33, 34, 35, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 82};
    auto in = [](const int* a, int n, int v) {
        for (int k = 0; k < n; ++k)
            if (a[k] == v) return true;
        return false;
    };
#define ST_N(a) static_cast<int>(sizeof(a) / sizeof(a[0]))
    for (int i = 0; i < kDemoCount; ++i) {
        CHECK(DemoInRows(i, kRowsLegacy) == in(bound1, ST_N(bound1), i) && DemoArmable(i, kRowsLegacy) == in(armed1, ST_N(armed1), i));
        CHECK(DemoInRows(i, kRowsFollowable) == in(bound2, ST_N(bound2), i) && DemoArmable(i, kRowsFollowable) == in(armed2, ST_N(armed2), i));
        CHECK(DemoInRows(i, kRowsAll) == in(bound3, ST_N(bound3), i) && DemoArmable(i, kRowsAll) == in(armed3, ST_N(armed3), i));
    }
    // cut_rows=4 (kRowsReviewed) adds exactly the rows stage 0 gave data (L Scene GUIDs 64 110 133, the class I review 112 113
    // 118 126 164 165 166 187 ok4 and 120 149 150 151 boss4, the X2 rows 195 196); arms nothing new
    const int added4[] = {64, 110, 112, 113, 118, 120, 126, 133, 149, 150, 151, 164, 165, 166, 187, 195, 196};
    for (int i = 0; i < kDemoCount; ++i) {
        CHECK(DemoInRows(i, kRowsReviewed) == (DemoInRows(i, kRowsAll) || in(added4, ST_N(added4), i)));
        CHECK(DemoArmable(i, kRowsReviewed) == DemoArmable(i, kRowsAll));
        CHECK(kDemos[i].since == 0 || kDemos[i].since == kRowsReviewed);
        if (kDemos[i].since == 0) CHECK(std::memcmp(DemoSceneAt(kDemos[i], kRowsLegacy), kDemos[i].guid, 16) == 0);
    }
    static_assert(kRowsMax == 4 && kRowsDefault == kRowsAll, "cut_rows 0..4, default 3");
    for (const int r : {120, 149, 150, 151, 196}) CHECK(DemoBoss(kDemos[r]) && DemoInRows(r, kRowsReviewed) && !DemoArmable(r, kRowsReviewed));
    // stage 0 f: the L rows' Scene GUIDs (the network's own folder, else its parent's; of two, the one its play fact gates):
    // visible from cut_rows=4 only; cs53_s12010 has none in the data
    for (const char* n : {"cs02_s03610", "cs03_s00150", "cs76_s00420", "cs08_s01000", "cs06_s00900"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= 0 && !GuidZero(kDemos[r].guid) && kDemos[r].since == kRowsReviewed);
        CHECK(r >= 0 && GuidZero(DemoSceneAt(kDemos[r], kRowsAll)) && !GuidZero(DemoSceneAt(kDemos[r], kRowsReviewed)));
    }
    CHECK(GuidZero(kDemos[FindName(kDemos, "cs53_s12010")].guid));
    // stage 0 g: the X2 rows: no play fact, self-starting, found by their network (no play fact) from cut_rows=4 only
    for (const int r : {195, 196}) {
        const DemoRow& d = kDemos[r];
        CHECK(DemoSelfStart(d) && GuidZero(d.play) && !GuidZero(d.guid) && d.since == kRowsReviewed && d.cls == kDemoStory && d.mission > 0);
        CHECK(FindDemoNet(d.net, nullptr, kRowsAll) == -1 && !DemoArmable(r, kRowsReviewed));
    }
    CHECK(std::strcmp(kDemos[195].name, "cs76_s02450") == 0 && std::strcmp(kDemos[196].name, "cs07_s00500") == 0);
    CHECK(FindDemoNet(kDemos[195].net, nullptr, kRowsReviewed) == 195 && !kDemos[195].force_safe);  // a result screen
    CHECK(DemoBoss(kDemos[196]));  // spawns the Titan catcher: boss4
    // stage 0 a: room_parent (scn_private_room_instances an ancestor): the 12 rows not reviewed room, and every room-reviewed
    // row it holds; a room_parent row is never force_safe
    const char* room12[] = {"cs01_s00100", "cs02_s00320", "cs02_s00500", "cs02_s01200", "cs02_s01250", "cs03_s00200",
                            "cs03_s00400", "cs03_s00500", "cs05_s01470", "cs07_s00700", "cs08_s00100", "cs11_s00100"};
    int rp = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        const DemoRow& d = kDemos[i];
        CHECK(d.room_parent == 0 || d.room_parent == 1);
        CHECK(d.force_safe == 0 || d.force_safe == 1);
        if (d.room_parent) CHECK(!d.force_safe);
        if (d.room_parent && d.review != kReviewRoom) {
            ++rp;
            bool named = false;
            for (const char* n : room12) named = named || std::strcmp(n, d.name) == 0;
            CHECK(named);
        }
        // stage 0 b: force_safe only for a story row of a mission with its Scene GUID, never boss / room reviewed
        if (d.force_safe) CHECK(d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.guid) && !DemoBoss(d) && d.review != kReviewRoom);
        if (d.force_safe) CHECK(st::scenerules::BossFightCutMission(d.play_name) == 0);
    }
    CHECK(rp == 12);
    CHECK(kDemos[6].room_parent && kDemos[17].room_parent && !kDemos[16].room_parent && !kDemos[40].room_parent);
    // known not force_safe: the boss rows (36-38 Higgs, 60/61 catcher, 117 Titan), result screens / fact pauses (49, 64, 67,
    // 159-161), the multi-network Scenes (30/78 cs04_s00300 ACT pair, 70, 91/92, 176/179 cs10_s00200/00350), the beach walk 164
    // (its parent reads ldfp_00650_is_in_sam_beach), room parents 6 / 17
    for (const int r : {36, 37, 38, 60, 61, 117, 49, 64, 67, 159, 160, 161, 30, 78, 70, 91, 92, 176, 179, 164, 6, 17})
        CHECK(!kDemos[r].force_safe);
    // and the stage 1 / 5 probe rows that are: 40 cs50_s01010, 44 cs56_s50120, 62 cs02_s03600, 16 cs02_s00850
    for (const int r : {40, 44, 62, 16}) CHECK(kDemos[r].force_safe);
    // stage 0 c: only cs03_s00100 and its _parent row may override an ancestor, the demo's own parent Scene 9d94444c
    std::uint8_t parent22[16];
    GuidLe("9d94444c-a5a5-4343-be5f-b1b9dcc36c13", parent22);
    for (int i = 0; i < kDemoCount; ++i)
        CHECK(GuidZero(kDemos[i].allowed_parent) == (i != 22 && i != 23));
    CHECK(std::memcmp(kDemos[22].allowed_parent, parent22, 16) == 0 && std::memcmp(kDemos[23].allowed_parent, parent22, 16) == 0);
    // stage 0 e: the X1 sub-roots map to their network's row (the kind 1 pull no longer calls them a mission's helper sequence)
    struct Sub {
        const char* guid_name;
        const char* row;
    };
    const Sub subs[] = {{"sqCs04S00150", "cs04_s00200"}, {"sqCs05S00915", "cs05_s00910"}, {"sqCs05S00916", "cs05_s00910"},
                        {"sqCs05S00917_02", "cs05_s00910"}, {"sqCs07S00090", "cs07_s00100"}, {"sqCs07S00710", "cs07_s00700"},
                        {"sqCs09S00440_SequenceNode_Sequence_02", "cs09_s00435"}, {"sqCs10S00395_02", "cs10_s00390"},
                        {"sqCs10S00395_03", "cs10_s00390"}, {"sqCs10S00510_SequenceNode_Sequence", "cs10_s00700"},
                        {"sqCs10S90000_SequenceNode_Sequence", "cs10_s00700"}, {"sqCs56S50125", "cs56_s50130"},
                        {"sqCs56S50145", "cs56_s50150"}, {"sq_cs03_s00490_SequenceNode_Sequence", "cs03_s00500"},
                        {"sqCs00S00110", "cs00_s00100"}, {"sqCs07S00490", "cs07_s00500"}, {"sqCs76S02450_Sequence", "cs76_s02450"}};
    for (const Sub& s : subs) {
        const int ri = FindName(kRoots, s.guid_name);
        const int dr = FindName(kDemos, s.row);
        CHECK(ri >= 0 && dr >= 0 && kRoots[ri].row == dr && kRoots[ri].cls == kRootStory && kRoots[ri].mission == kDemos[dr].mission);
    }
    // stage 0 d: the mirror allow-list. Its crc is the generator's (the FACTS message carries it) and stable
    static_assert(kMFactCount >= 60 && kMFactCount <= 184, "one FACTS page holds 184 bools");
    CHECK(MirrorListCrc() == kMirrorListCrc);
    static_assert(kMirrorListCrc == 0x9e75c079u, "the mirror list changed: a new crc (both games must run the same build)");
    int ints = 0;
    for (int f = 0; f < kMFactCount; ++f) {
        const MFactRow& m = kMirrorFacts[f];
        CHECK(FindMFact(m.guid) == f && !GuidZero(m.guid));
        CHECK(m.kind == kMFactBool || m.kind == kMFactInt);
        CHECK((m.kind == kMFactInt) == (m.cls == kMFactG));  // G is exactly the int facts
        CHECK(m.rising == (m.cls == kMFactC ? 0 : 1));        // C both ways, P / F / G rising only
        ints += m.kind == kMFactInt;
        // never a play fact (the CUTPLAN owns them)
        for (int i = 0; i < kDemoCount; ++i) CHECK(GuidZero(kDemos[i].play) || std::memcmp(kDemos[i].play, m.guid, 16) != 0);
        // never per player (T), debug or difficulty
        for (const char* bad : {"privateroom", "_terminal_", "is_in_", "is_near", "check_mission_scene_active", "debug", "Nightmare",
                                "ranking", "difficulty"})
            CHECK(std::strstr(m.name, bad) == nullptr);
    }
    CHECK(ints == 1 && kMirrorFacts[FindName(kMirrorFacts, "ldf_story_progression_int")].kind == kMFactInt);
    // the network fact-node facts stay out (a network's wait loop reads them: a mirror set would start or branch it), but a row's
    // own AlreadyPlaying (stage 4: it stops her copy replaying a demo she missed; the F class sets it only once that demo is over)
    {
        const int ap = FindName(kMirrorFacts, "ldf_00010_Cs00S00200_AlreadyPlaying");
        const int r1 = FindName(kDemos, "cs00_s00200");
        CHECK(ap >= 0 && r1 >= 0 && kMirrorFacts[ap].cls == kMFactF && kMirrorFacts[ap].rising == 1 && MFactOwnedBy(ap, r1) && MFactReadBy(ap, r1));
        const int end = FindName(kMirrorFacts, "ldfp_00060_Cs02S01300_end");
        CHECK(end == 38 && kMirrorFacts[end].cls == kMFactF);  // the scenarios' story_fact index
    }
    for (const char* n : {"ldfp_00060_bb_addiction", "ldfp_00320_start", "ldfp_00430_progress",
                          "ldfn_00430_play_Cs04S01600", "ldfp_00650_is_in_sam_beach", "ldf_scene_active_privateroom"})
        CHECK(FindName(kMirrorFacts, n) == -1);
    // owner / reader pairs: grouped by fact, in range; a row's AlreadyPlaying fact, when listed, is owned by it
    for (int k = 0; k < kMFactOwnerCount; ++k) {
        CHECK(kMFactOwners[k].fact >= 0 && kMFactOwners[k].fact < kMFactCount && kMFactOwners[k].row >= 0 && kMFactOwners[k].row < kDemoCount);
        if (k) CHECK(kMFactOwners[k - 1].fact <= kMFactOwners[k].fact);
    }
    for (int k = 0; k < kMFactReaderCount; ++k) {
        CHECK(kMFactReaders[k].fact >= 0 && kMFactReaders[k].fact < kMFactCount && kMFactReaders[k].row >= 0 && kMFactReaders[k].row < kDemoCount);
        if (k) CHECK(kMFactReaders[k - 1].fact <= kMFactReaders[k].fact);
    }
    for (int i = 0; i < kDemoCount; ++i) {
        const int f = FindMFact(kDemos[i].already);
        if (f >= 0) CHECK(MFactOwnedBy(f, i) && kMirrorFacts[f].cls == kMFactF);
    }
    // the probe rows' facts: row 40's gate ldfp_00060_Cs02S01300_end is row 17's ForceUnload and cs02_s01300's end flag (owners
    // 17, 58), read by rows 18 and 40; ldfp_00130_demo_finished_Cs02s03600 is row 62's, read by row 20
    const int g40 = FindName(kMirrorFacts, "ldfp_00060_Cs02S01300_end");
    CHECK(g40 >= 0 && kMirrorFacts[g40].cls == kMFactF && kMirrorFacts[g40].rising && kMirrorFacts[g40].persistent);
    CHECK(MFactOwnedBy(g40, 17) && MFactOwnedBy(g40, 58) && !MFactOwnedBy(g40, 40) && MFactReadBy(g40, 18) && MFactReadBy(g40, 40));
    const int g62 = FindName(kMirrorFacts, "ldfp_00130_demo_finished_Cs02s03600");
    CHECK(g62 >= 0 && MFactOwnedBy(g62, 62) && MFactReadBy(g62, 20));
    const int gc = FindName(kMirrorFacts, "ldfp_00140_activating_scn_cs03S00200");
    CHECK(gc >= 0 && kMirrorFacts[gc].cls == kMFactC && !kMirrorFacts[gc].rising && MFactReadBy(gc, 25));
    CHECK(!MFact(-1) && !MFact(kMFactCount) && FindMFact(nullptr) == -1);
    CHECK(std::strcmp(MFactClassName(kMFactP), "P order state") == 0 && std::strcmp(MFactClassName(9), "?") == 0);
#undef ST_N
}

std::string Checkpoint(const std::string& ini, bool pad_garbage) {
    char sizes[24] = {};
    std::snprintf(sizes, 8, "%zu", ini.size());
    if (pad_garbage) sizes[5] = 'x';  // seen in real saves: bytes after the digits are not always NUL
    std::snprintf(sizes + 8, 8, "%d", 4);
    std::snprintf(sizes + 16, 8, "%d", 8);
    return std::string(sizes, 24) + ini + "\x89PNG" + std::string("\x1D\x1E\x39\xC0rest", 8);
}

void TestSlotText() {
    const std::string ini =
        "[Slot]\r\nTitle                           = Order In Progress: No. 5 %22Rare Metal Delivery%22 - 02:34:08\r\n"
        "Detail                          = Head west!%0A%0AWaystation West of Capital Knot City\r\nUserParam = #004356D3\r\n"
        "ModificationTime                = 63787658560000000\r\n";
    const std::string f = Checkpoint(ini, false);
    SlotText t;
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), f.size(), &t));
    CHECK(std::strcmp(t.title, "Order In Progress: No. 5 \"Rare Metal Delivery\" - 02:34:08") == 0);
    CHECK(std::strcmp(t.detail, "Head west! / Waystation West of Capital Knot City") == 0);
    const std::string g = Checkpoint(ini, true);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(g.data()), g.size(), &t));
    // a leading %0A gives no separator; '+' is a space; a bad escape stays literal
    const std::string h = Checkpoint("[Slot]\nTitle = a+b%zz\nDetail = %0A%0ACapital Knot City\n", false);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(h.data()), h.size(), &t));
    CHECK(std::strcmp(t.title, "a b%zz") == 0);
    CHECK(std::strcmp(t.detail, "Capital Knot City") == 0);
    // not a checkpoint: no sizes, no [Slot], too short, no title
    const std::string bad1 = "garbage that is long enough to be checked for a header";
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad1.data()), bad1.size(), &t));
    const std::string bad2 = Checkpoint("[Nope]\nTitle = x\n", false);
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad2.data()), bad2.size(), &t));
    const std::string bad3 = Checkpoint("[Slot]\nDetail = x\n", false);
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(bad3.data()), bad3.size(), &t));
    CHECK(!ParseSlotText(nullptr, 100, &t));
    CHECK(!ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), 20, &t));
    // a header cut short (only the first bytes read): the title comes out (cut where the bytes end)
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(f.data()), 24 + 100, &t));
    // long values are cut, terminated
    const std::string longt = Checkpoint("[Slot]\nTitle = " + std::string(400, 'A') + "\n", false);
    CHECK(ParseSlotText(reinterpret_cast<const std::uint8_t*>(longt.data()), longt.size(), &t));
    CHECK(std::strlen(t.title) == sizeof(t.title) - 1);
}

// Round 39 (M5 G44): the world progress (the connection levels, the Q-pid units): its CRC (order-free), the summary, the line,
// the story key's mix, the sandbox level raise's pick.
void TestProgress() {
    using st::storyrules::ProgressItem;
    using st::storyrules::ProgressKind;
    ProgressItem a[4] = {
        {ProgressKind::household, 101, 300, 2, 0}, {ProgressKind::household, 102, 0, 0, 0},
        {ProgressKind::qpid, 7, 3, 4, 0},          {ProgressKind::qpid, 8, 1, 0, 0},
    };
    ProgressItem b[4] = {a[3], a[1], a[0], a[2]};   // another table order
    const std::uint32_t ca = ProgressCrc(a, 4), cb = ProgressCrc(b, 4);
    CHECK(ca != 0 && ca == cb);
    CHECK(ProgressCrc(a, 0) == 0 && ProgressCrc(nullptr, 3) == 0);
    // Every field counts: a level, points, the delivered flag, a Q-pid state, its bandwidth, the kind.
    auto changed = [&](void (*f)(ProgressItem*)) {
        ProgressItem c[4];
        for (int i = 0; i < 4; ++i) c[i] = a[i];
        f(c);
        return ProgressCrc(c, 4) != ca;
    };
    CHECK(changed([](ProgressItem* c) { c[0].b = 3; }));
    CHECK(changed([](ProgressItem* c) { c[0].a = 301; }));
    CHECK(changed([](ProgressItem* c) { c[1].c = 1; }));
    CHECK(changed([](ProgressItem* c) { c[3].a = 2; }));
    CHECK(changed([](ProgressItem* c) { c[2].b = 5; }));
    CHECK(changed([](ProgressItem* c) { c[3].kind = ProgressKind::household; }));
    CHECK(changed([](ProgressItem* c) { c[1].id = 103; }));
    // The summary.
    Progress p;
    SummarizeProgress(a, 4, true, true, false, p);
    CHECK(p.valid && p.places == 2 && p.connected == 1 && p.stars == 2 && p.points == 300);
    CHECK(p.units == 2 && p.joined == 1 && p.uca == 1 && !p.cut && p.crc == ProgressCrc(b, 4));
    Progress q;
    SummarizeProgress(b, 4, true, true, false, q);
    CHECK(SameProgress(p, q));
    Progress none;
    SummarizeProgress(a, 4, false, false, false, none);
    CHECK(!none.valid && !SameProgress(p, none));
    char line[200];
    FormatProgress(none, line, sizeof(line));
    CHECK(std::strcmp(line, "not read") == 0);
    FormatProgress(p, line, sizeof(line));
    CHECK(std::strstr(line, "stars 2 at 2 places (1 connected), points 300") && std::strstr(line, "Q-pid 2 units, 1 joined (1 UCA)"));
    Progress half;
    SummarizeProgress(a, 2, true, false, true, half);
    FormatProgress(half, line, sizeof(line));
    CHECK(half.valid && std::strstr(line, "Q-pid not read") && std::strstr(line, "(cut)"));
    char tiny[8];
    CHECK(FormatProgress(p, tiny, sizeof(tiny)) == 7);
    // The key's mix: nothing read keeps the key; anything read moves it (never to 0), and differently per CRC.
    CHECK(ProgressMix(0) == 0 && ProgressMix(1) != 0 && ProgressMix(ca) != 0 && ProgressMix(ca) != ProgressMix(ca ^ 1));
    // The level raise's pick (story 5 n).
    const int lv[5] = {-1, 0, 5, 3, 1};
    const char* why = nullptr;
    CHECK(PickRaise(lv, 5, 0, &why) == 3 && why && !*why);   // the first connected one below 5 (level 0 is not connected)
    CHECK(PickRaise(lv, 5, 4, &why) == 3);
    CHECK(PickRaise(lv, 5, 5, &why) == 4);
    CHECK(PickRaise(lv, 5, 1, &why) < 0 && std::strstr(why, "no friendship entry"));
    CHECK(PickRaise(lv, 5, 3, &why) < 0 && std::strstr(why, "level 5 already"));
    CHECK(PickRaise(lv, 5, 6, &why) < 0 && std::strstr(why, "no such household"));
    CHECK(PickRaise(lv, 5, 2, &why) == 1);   // by its number: level 0 -> 1 is allowed
    const int top[2] = {5, 0};
    CHECK(PickRaise(top, 2, 0, &why) < 0 && std::strstr(why, "no connected household"));
    CHECK(PickRaise(nullptr, 0, 0, &why) < 0 && std::strstr(why, "residents"));
}

// GitHub issue #37 (order_cargo_once): her start of an order the host has in progress.
void TestOnceStart() {
    CHECK(OnceRefusesStart(true, true, false));
    CHECK(!OnceRefusesStart(false, true, false));
    CHECK(!OnceRefusesStart(true, false, false));
    CHECK(!OnceRefusesStart(true, true, true));  // her own New Game opening
    char b[96];
    CHECK(LockBanner(LockNote::host_has, "Sam", b, sizeof(b)) > 0 && std::strcmp(b, "Sam has that order: its cargo is Sam's") == 0);
    CHECK(LockBanner(LockNote::host_has, nullptr, b, sizeof(b)) > 0 && std::strstr(b, "the host has that order"));
}

}  // namespace

// Round 35 puppet phase 2: the cut follow's boss-fight refusal (scenerules::BossFightCutMission) holds for every catalogued row of
// mission 615 (Higgs: cs07_00800 / 00850 / 00900) and for no other row.
void TestBossFightRows() {
    int n = 0;
    for (int i = 0; i < st::storycat::kLegacyDemoCount; ++i) {  // the hand-kept rows (the scan's rows: below)
        const st::storycat::DemoRow* d = st::storycat::Demo(i);
        const int m = st::scenerules::BossFightCutMission(d->play_name);
        if (!m) continue;
        ++n;
        CHECK(m == 615 && d->order == 65 && d->area == 600 && std::strncmp(d->name, "cs07_00", 7) == 0);
    }
    CHECK(n == 3);
    // GitHub issue #2 stage 0: no row whose play fact names a boss fight is ever followable: its story rows are reviewed a
    // boss fight's (demo-review.txt), its death / Knot Space rows stay unreviewed (per player whatever the review)
    for (int i = 0; i < st::storycat::kDemoCount; ++i) {
        const st::storycat::DemoRow* d = st::storycat::Demo(i);
        if (!st::scenerules::BossFightCutMission(d->play_name) && d->mission != 615) continue;
        CHECK(!st::storycat::DemoFollowable(*d) && d->review != st::storycat::kReviewOk);
        if (d->cls == st::storycat::kDemoStory) CHECK(d->review == st::storycat::kReviewBoss);
    }
}

// Round 41 (M7 G58): the facilities the region follow lands at, and Frange's arrival.
void TestFacilities() {
    double d = 0;
    const Facility* f = FacilityNear(100, 1431.92, 701.45, &d);  // the ckc place (tools/testenv/places.txt)
    CHECK(f && std::strcmp(f->name, "Capital Knot City") == 0 && f->game_arrival && d > 11 && d < 13);
    f = FacilityNear(200, 2580, 2010, &d);
    CHECK(f && std::strcmp(f->name, "Lake Knot City") == 0 && d < 6);
    f = FacilityNear(400, -600, 160);
    CHECK(f && std::strcmp(f->name, "Edge Knot City") == 0);
    f = FacilityNear(400, -190, 900);
    CHECK(f && std::strcmp(f->name, "Distribution Center North of Edge Knot City") == 0);
    CHECK(!FacilityNear(300, 0, 0, &d) && d == -1);  // the stub: none
    CHECK(!FacilityNear(600, 0, 0) && !FacilityNear(700, 0, 0) && !FacilityNear(1100, 0, 0) && !FacilityNear(1200, 0, 0) &&
          !FacilityNear(1400, 0, 0));  // the linear areas: their arrival, never a facility
    CHECK(FacilityDefault(100) && std::strcmp(FacilityDefault(100)->name, "Port Knot City") == 0);
    CHECK(FacilityDefault(200) && std::strcmp(FacilityDefault(200)->name, "Lake Knot City") == 0);
    CHECK(FacilityDefault(400) && std::strcmp(FacilityDefault(400)->name, "Edge Knot City") == 0);
    CHECK(FacilityDefault(0) && !FacilityDefault(300) && !FacilityDefault(1100) && !FacilityDefault(-1));
    int n[5] = {};
    for (const Facility& x : kFacilities) {  // every row: an open region, a name, a sane point
        CHECK(x.area == 0 || x.area == 100 || x.area == 200 || x.area == 400);
        CHECK(x.name && x.name[0] && x.pos[2] > 50 && x.pos[2] < 900);
        n[x.area / 100]++;
    }
    CHECK(n[1] >= 2 && n[2] >= 2 && n[4] >= 2 && kFacilityCount == n[0] + n[1] + n[2] + n[4]);
    ArrivalPose a{};
    FacilityArrival(*FacilityDefault(200), &a);
    CHECK(a.pos[0] == 2584.62 && a.pos[2] == 208.63 + 1.0 && a.rot[0] == 1 && a.rot[4] == 1 && a.rot[8] == 1 &&
          std::strcmp(a.locator, "Lake Knot City") == 0);
    CHECK(FrangeArrival(&a) && std::strcmp(a.locator, "firing_entrance_start") == 0 && a.pos[0] == 1455.38 &&
          a.pos[2] == 182.00 + 1.0 && a.rot[1] == 1 && a.rot[3] == -1);
    CHECK(!ArrivalPoint(700, &a) && !ArrivalPoint(1100, &a) && !ArrivalPoint(1200, &a) && !ArrivalPoint(1400, &a));  // unchanged
}

// GitHub issue #2 stage 3: the kind 1 pull's gate fed from the root table (storycat::RootPull), on the roots the runs logged
st::scenerules::CutPullVerdict PullForRoot(const char* text, int rows, bool guest, int mission_here, bool played, bool plan_for_cut = true,
                                           double age_ms = 0, bool beats = false) {
    namespace R = st::scenerules;
    R::CutPullIn in;
    in.enabled = in.session = in.link_up = in.place_ok = true;
    in.partner_kind = 1;
    in.dist_m = 112;
    in.kind1 = true;
    in.guest = guest;
    std::uint8_t g[16];
    GuidLe(text, g);
    in.root_zero = false;
    const st::storycat::RootPullFacts f = st::storycat::RootPull(g, rows);
    in.root_found = f.found;
    in.root_cls = f.cls;
    in.root_shared = f.shared;
    in.root_story = f.story;
    in.root_positional = f.positional;
    in.root_boss = f.boss;
    in.root_reviewed = f.reviewed;
    in.root_followable = f.followable;
    in.root_beat = f.beat;
    in.beats = beats;  // issue #2 extra D4: cut_pull_beats
    in.mission = mission_here;
    in.played_here = played;
    in.plan_for_cut = plan_for_cut;
    in.age_ms = age_ms;
    return R::CutPullGate(in);
}
void TestRootPull() {
    using namespace st::storycat;
    namespace R = st::scenerules;
    // the class texts follow RootClass's order
    CHECK(std::strstr(R::PullRootClassWhy(kRootDeath), "death") && std::strstr(R::PullRootClassWhy(kRootRoom), "private room") &&
          std::strstr(R::PullRootClassWhy(kRootCutin), "cut-in") && std::strstr(R::PullRootClassWhy(kRootBB), "radio") &&
          std::strstr(R::PullRootClassWhy(kRootSpecial), "Knot Space") && std::strstr(R::PullRootClassWhy(kRootMission), "helper") &&
          std::strstr(R::PullRootClassWhy(kRootOther), "no shared class"));
    const char* kDeath = "0bf1cb8f-329f-2f4f-8bd5-fd654fa93cbc";   // sqCs99S00200 (her death while the host is up)
    const char* kCutin = "709edcce-46de-a849-8ec3-6b82602c67c1";   // sqCs50S00810 (a terminal cut-in)
    const char* kRoom = "e3f62619-e5a4-5b48-b323-f827e218e8d8";    // sqCs71S00720_02 (the private room)
    const char* kCs00 = "23495c0d-5b58-8944-af95-bf5f4c2ce41b";    // sqCs00S00200 (row 1, walk-in, mission 10)
    const char* kChain = "d28a86f5-14bb-1045-8e37-da71b369104d";   // sqCs04S00310 (row 78, chained)
    const char* kCs02 = "f10ef6d6-61c3-0d42-927a-aafbf62d68fd";    // sqCs02S00850 (row 16, walk-in, mission 60: H1)
    CHECK(PullForRoot(kDeath, kRowsFollowable, false, 1, false).step == R::PullStep::no &&
          std::strcmp(PullForRoot(kDeath, kRowsFollowable, false, 1, false).why, R::PullRootClassWhy(kRootDeath)) == 0);
    CHECK(PullForRoot(kCutin, kRowsFollowable, true, 1, false).step == R::PullStep::no &&
          std::strcmp(PullForRoot(kCutin, kRowsFollowable, true, 1, false).why, R::PullRootClassWhy(kRootCutin)) == 0);
    CHECK(PullForRoot(kRoom, kRowsFollowable, false, 1, false).step == R::PullStep::no);
    // cs00_s00200 with mission 10 in progress: the host pulls; the guest defers to the host's plan while the row is bound
    CHECK(PullForRoot(kCs00, kRowsFollowable, false, 1, false).step == R::PullStep::go);
    CHECK(PullForRoot(kCs00, kRowsFollowable, true, 1, false).step == R::PullStep::no);
    CHECK(PullForRoot(kCs00, kRowsLegacy, true, 1, false).step == R::PullStep::no);  // a hand-kept row: bound by cut_rows=1 too
    CHECK(PullForRoot(kCs00, kRowsNone, true, 1, false).step == R::PullStep::go);    // cut_rows=0: no plan, the pull links them
    CHECK(PullForRoot(kCs00, kRowsFollowable, false, 0, false).step == R::PullStep::no);  // mission 10 not in progress here
    CHECK(PullForRoot(kCs00, kRowsFollowable, false, 1, true).step == R::PullStep::no);   // played here in this world
    // a chained demo begins where the previous one left Sam: never pulled
    CHECK(PullForRoot(kChain, kRowsFollowable, false, 1, false).step == R::PullStep::no &&
          std::strstr(PullForRoot(kChain, kRowsFollowable, false, 1, false).why, "no walk-in or area trigger"));
    // H1's row: the host pulls; the guest only when the plan does not bind it (H2 runs cut_rows=0)
    CHECK(PullForRoot(kCs02, kRowsFollowable, false, 1, false).step == R::PullStep::go);
    CHECK(PullForRoot(kCs02, kRowsFollowable, true, 1, false).step == R::PullStep::no);
    CHECK(PullForRoot(kCs02, kRowsNone, true, 1, false).step == R::PullStep::go);
    // the guest, a followable row, and no CUTPLAN of the host's for that cut: wait for it up to kCutPlanLateMs + 1 s, then pull
    CHECK(PullForRoot(kCs00, kRowsFollowable, true, 1, false, false, 1500).step == R::PullStep::wait);
    CHECK(PullForRoot(kCs00, kRowsFollowable, true, 1, false, false, R::kCutPlanLateMs + 1001).step == R::PullStep::go);
    // a mission beat (cs56_s50130, row 45, walk-in): never pulled, on either side, whatever the plan
    const int r45 = FindName(kDemos, "cs56_s50130");
    CHECK(r45 == 45 && DemoPositional(kDemos[r45]));
    int root45 = -1;
    for (int i = 0; i < kRootCount && root45 < 0; ++i)
        if (kRoots[i].row == r45 && kRoots[i].cls == kRootStory) root45 = i;
    CHECK(root45 >= 0);
    if (root45 >= 0) {
        char t45[40];
        R::GuidText(kRoots[root45].guid, t45, sizeof(t45));
        for (const bool guest : {false, true}) {
            const R::CutPullVerdict v = PullForRoot(t45, kRowsFollowable, guest, 1, false, false, 5000);
            CHECK(v.step == R::PullStep::no && std::strstr(v.why, "mission beat"));
        }
        // issue #2 extra D4 (cut_pull_beats=1): pulled both ways like a main story cut. The host pulls for her beat; the guest
        // pulls for his where the plan does not bind it (cut_rows 2: a script-set row) and defers to his plan where it does (3)
        CHECK(PullForRoot(t45, kRowsFollowable, false, 1, false, false, 5000, true).step == R::PullStep::go);
        CHECK(PullForRoot(t45, kRowsAll, false, 1, false, false, 5000, true).step == R::PullStep::go);
        CHECK(PullForRoot(t45, kRowsFollowable, true, 1, false, false, 5000, true).step == R::PullStep::go);
        CHECK(PullForRoot(t45, kRowsAll, true, 1, false, true, 500, true).step == R::PullStep::no);
        CHECK(PullForRoot(t45, kRowsAll, true, 1, false, false, 500, true).step == R::PullStep::wait);
        CHECK(PullForRoot(t45, kRowsAll, false, 0, false, false, 5000, true).step == R::PullStep::no);  // mission 820 not in progress
        CHECK(PullForRoot(t45, kRowsAll, false, 1, true, false, 5000, true).step == R::PullStep::no);   // played here already
    }
    // the hidden run's row: cs50_s01010 (row 40, area trigger, mission 75), a beat; its root pulls the host with the key only
    const int r40 = FindName(kDemos, "cs50_s01010");
    CHECK(r40 == 40 && DemoBeat(kDemos[r40]) && DemoPositional(kDemos[r40]) && DemoFollowable(kDemos[r40]));
    int root40 = -1;
    for (int i = 0; i < kRootCount && root40 < 0; ++i)
        if (kRoots[i].row == r40 && kRoots[i].cls == kRootStory) root40 = i;
    CHECK(root40 >= 0);
    if (root40 >= 0) {
        char t40[40];
        R::GuidText(kRoots[root40].guid, t40, sizeof(t40));
        const RootPullFacts f40 = RootPull(kRoots[root40].guid, kRowsAll);
        CHECK(f40.found && f40.beat && f40.story && f40.shared && f40.positional && f40.reviewed && f40.followable && !f40.boss && f40.mission == 75);
        CHECK(PullForRoot(t40, kRowsAll, false, 1, false, false, 1000).step == R::PullStep::no);
        CHECK(PullForRoot(t40, kRowsAll, false, 1, false, false, 1000, true).step == R::PullStep::go);
        CHECK(PullForRoot(t40, kRowsAll, false, -1, false, false, 1000, true).step == R::PullStep::go);
    }
    // cs53_s12010 (row 63, area, no Scene GUID: not followable): a beat, never pulled on the guest either
    const int r63 = FindName(kDemos, "cs53_s12010");
    int root63 = -1;
    for (int i = 0; i < kRootCount && root63 < 0; ++i)
        if (kRoots[i].row == r63 && kRoots[i].cls == kRootStory) root63 = i;
    if (root63 >= 0) {
        char t63[40];
        R::GuidText(kRoots[root63].guid, t63, sizeof(t63));
        CHECK(PullForRoot(t63, kRowsFollowable, true, 1, false, false, 5000).step == R::PullStep::no);
    }
    // a story root whose demo row is reviewed the private room's is a private room root (its refusal's text)
    int roomroot = -1;
    for (int i = 0; i < kRootCount && roomroot < 0; ++i)
        if (kRoots[i].cls == kRootStory && Demo(kRoots[i].row) && Demo(kRoots[i].row)->review == kReviewRoom) roomroot = i;
    CHECK(roomroot >= 0);
    if (roomroot >= 0) {
        CHECK(RootClassOf(kRoots[roomroot]) == kRootRoom);
        const RootPullFacts rf = RootPull(kRoots[roomroot].guid, kRowsFollowable);
        CHECK(rf.cls == kRootRoom && !rf.shared && !rf.story);
        char trm[40];
        R::GuidText(kRoots[roomroot].guid, trm, sizeof(trm));
        CHECK(std::strcmp(PullForRoot(trm, kRowsFollowable, false, 1, false).why, R::PullRootClassWhy(kRootRoom)) == 0);
        char txt[160];
        RootText(kRoots[roomroot].guid, txt, sizeof(txt));
        CHECK(std::strstr(txt, "private room") != nullptr);
    }
    // the kind 2 pull's root veto: the per-player classes, never story / mission / other / an unknown root
    CHECK(RootVetoesKind2(true, kRootDeath) && RootVetoesKind2(true, kRootRoom) && RootVetoesKind2(true, kRootBB) &&
          RootVetoesKind2(true, kRootSpecial) && RootVetoesKind2(true, kRootCutin) == !kCutinsShared);
    CHECK(!RootVetoesKind2(true, kRootStory) && !RootVetoesKind2(true, kRootMission) && !RootVetoesKind2(true, kRootOther) &&
          !RootVetoesKind2(false, kRootDeath) && !RootVetoesKind2(false, -1));
    // a root not in the table
    CHECK(PullForRoot("01234567-89ab-cdef-0123-456789abcdef", kRowsFollowable, false, 1, false).step == R::PullStep::no);
    // RootPull's facts
    std::uint8_t g[16];
    GuidLe(kCs00, g);
    RootPullFacts f = RootPull(g, kRowsFollowable);
    CHECK(f.found && f.story && f.shared && f.positional && f.reviewed && !f.boss && f.followable && f.mission == 10 && f.row == 1);
    f = RootPull(g, kRowsNone);
    CHECK(f.found && !f.followable);
    GuidLe(kChain, g);
    f = RootPull(g, kRowsFollowable);
    CHECK(f.found && f.story && !f.positional && f.row == 78 && f.mission == 320);
    f = RootPull(g, kRowsLegacy);
    CHECK(!f.followable);  // row 78 is a scanned row: not bound by cut_rows=1
    std::uint8_t z[16] = {};
    f = RootPull(z, kRowsFollowable);
    CHECK(!f.found && f.cls == -1 && f.row == -1);
    // every story root's facts agree with its row; no boss row's root is ever pulled
    for (int i = 0; i < kRootCount; ++i) {
        const RootPullFacts h = RootPull(kRoots[i].guid, kRowsFollowable);
        CHECK(h.found && h.cls == RootClassOf(kRoots[i]) && h.row == kRoots[i].row);
        if (h.boss) CHECK(!h.followable);
        if (const DemoRow* d = Demo(kRoots[i].row)) CHECK(h.positional == DemoPositional(*d) && (!d->chain || !h.positional));
    }
}

// GitHub issue #2 r5 stage 3: the resync window (the wide lock and the stats block until the host's save loads, or its cap).
void TestResyncWindow() {
    CHECK(ClampResyncLockS(0) == kResyncLockMinS && ClampResyncLockS(299) == 300 && ClampResyncLockS(450) == 450 && ClampResyncLockS(5000) == kResyncLockMaxS);
    static_assert(kResyncLockMinS == 300, "never less than the host's follow save wait (coop_rules kFollowSaveMaxMs, 300 s)");
    ResyncWindow w;
    CHECK(ResyncWindowTick(w, 1000, 5) == ResyncWindowEnd::none && ResyncWindowUntil(w) == 0);
    ResyncWindowOpen(w, 10000, 7, 3, 120);   // a cap below the minimum is raised
    CHECK(w.on && w.cut_no == 7 && w.world == 3 && w.lock_s == 300 && ResyncWindowUntil(w) == 310000);
    CHECK(ResyncWindowTick(w, 200000, 3) == ResyncWindowEnd::none);
    // the load of the host's save ends it (her world serial moved), whatever the time
    CHECK(ResyncWindowTick(w, 11000, 4) == ResyncWindowEnd::loaded);
    // the cap
    CHECK(ResyncWindowTick(w, 309999, 3) == ResyncWindowEnd::none && ResyncWindowTick(w, 310000, 3) == ResyncWindowEnd::cap);
    // his cut's end later than the ask: the cap counts from it; an earlier one changes nothing
    ResyncWindowHostEnd(w, 8000);
    CHECK(ResyncWindowUntil(w) == 310000);
    ResyncWindowHostEnd(w, 25000);
    CHECK(ResyncWindowUntil(w) == 325000 && ResyncWindowTick(w, 320000, 3) == ResyncWindowEnd::none);
    // the relays' tail after the diverged copy's end
    static_assert(kResyncRelayTailMs == 10000, "the relays' tail");
}

// GitHub issue #2 extra D4: the cs50 NXT beats 189-194 armed for guest-first in the stage 7 path. Only with `beats`
// (cutfollow::ArmBeats: cut_arm_beats, default 0, with cut_pull_beats) and `script` (cut_arm_script), only where bound (cut_rows 3 / 4: their setters are mixed / script), with the script
// rows' short hold; nothing else moves; never a boss, a private room, a chained row or a row that is not a beat.
void TestBeatArm() {
    using namespace st::storycat;
    const int want[] = {189, 190, 191, 192, 193, 194};
    int k = 0;
    for (const char* n : kBeatArmRows) {
        const int r = FindName(kDemos, n);
        CHECK(k < 6 && r == want[k]);
        ++k;
        if (r < 0) continue;
        const DemoRow& d = kDemos[r];
        CHECK(DemoBeatArm(r) && DemoBeat(d) && DemoShortHold(r) && !DemoScriptArm(r) && r >= kLegacyDemoCount && d.review == kReviewOk && !d.chain &&
              !d.room_parent && !DemoBoss(d) && !GuidZero(d.play) && !GuidZero(d.net) && d.since == 0 && d.cls == kDemoStory);
        CHECK((d.trig == kTrigWalkin && d.setter == kSetMixed) || (d.trig == kTrigNode && d.setter == kSetScript));
        CHECK(d.mission == 1010 || d.mission == 1020 || d.mission == 1030);
        CHECK(DemoInRows(r, kRowsAll) && DemoInRows(r, kRowsReviewed) && !DemoInRows(r, kRowsFollowable));
        // armed with both keys only
        CHECK(!DemoArmable(r, kRowsAll) && !DemoArmable(r, kRowsAll, true) && !DemoArmable(r, kRowsAll, false, true));
        CHECK(DemoArmable(r, kRowsAll, true, true) && DemoArmable(r, kRowsReviewed, true, true));
        CHECK(!DemoArmable(r, kRowsFollowable, true, true) && !DemoArmable(r, kRowsLegacy, true, true) && !DemoArmable(r, kRowsNone, true, true));
        CHECK(FindDemoNet(d.net, d.play, kRowsAll) == r);
    }
    CHECK(k == 6);
    // the walk-ins pull too (positional); the cs50_s56100 copies only through her CUTASK (node trigger)
    CHECK(DemoPositional(kDemos[189]) && DemoPositional(kDemos[191]) && DemoPositional(kDemos[193]));
    CHECK(!DemoPositional(kDemos[190]) && !DemoPositional(kDemos[192]) && !DemoPositional(kDemos[194]));
    // the beats key arms exactly those six more (with cut_arm_script; at cut_rows 3 / 4); never disarms; nothing without the script key
    for (const int rows : {kRowsNone, kRowsLegacy, kRowsFollowable, kRowsAll, kRowsReviewed}) {
        int extra = 0;
        for (int i = 0; i < kDemoCount; ++i) {
            const bool script = DemoArmable(i, rows, true), both = DemoArmable(i, rows, true, true);
            CHECK(DemoArmable(i, rows, false, true) == DemoArmable(i, rows));
            if (both && !script) {
                ++extra;
                CHECK(DemoBeatArm(i) && DemoInRows(i, rows));
            }
            CHECK(!(script && !both));
        }
        CHECK(extra == (rows >= kRowsAll ? 6 : 0));
    }
    for (int i = 0; i < kDemoCount; ++i) {
        const DemoRow& d = kDemos[i];
        if (i < kLegacyDemoCount || !DemoBeat(d) || DemoBoss(d) || d.review != kReviewOk || d.room_parent || d.chain) CHECK(!DemoBeatArm(i));
        CHECK(DemoShortHold(i) == (DemoScriptArm(i) || DemoBeatArm(i)));
    }
    // the other beats: the key does not change their arming (the hand-kept 40-49 keep v1.0.3's, armed; a scanned one stays unarmed)
    for (const char* n : {"cs50_s01010", "cs56_s50100", "cs56_s50130", "cs56_s50150", "cs53_s12010", "cs76s02550", "cs53_s00300"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= 0 && DemoBeat(kDemos[r]) && !DemoBeatArm(r));
        for (const int rows : {kRowsLegacy, kRowsFollowable, kRowsAll, kRowsReviewed})
            CHECK(DemoArmable(r, rows, true, true) == DemoArmable(r, rows, true) && DemoArmable(r, rows, true) == DemoArmable(r, rows));
        if (r < kLegacyDemoCount) CHECK(DemoArmable(r, kRowsLegacy));
        else CHECK(!DemoArmable(r, kRowsReviewed, true, true));
    }
    CHECK(!DemoBeatArm(-1) && !DemoBeatArm(kDemoCount) && !DemoArmable(-1, kRowsAll, true, true));
}

// The private room's story rows (first written for GitHub issue #2 extra D1, the room together, removed for GitHub issue #27).
// The 13 named class G rows (reviewed 'room') and the 12 room_parent rows reviewed ok; never the room-feature intros 54-57, never
// a non-room row, never a boss row (RootClassOf keeps the G rows a private room root: never pulled).
void TestRoomStoryRows() {
    using namespace st::storycat;
    const int want[] = {53, 58, 70, 71, 80, 81, 91, 92, 100, 114, 116, 127, 134};
    int k = 0;
    for (const char* n : kRoomStoryRows) {
        const int r = FindName(kDemos, n);
        CHECK(k < 13 && r == want[k]);
        ++k;
        if (r < 0) continue;
        const DemoRow& d = kDemos[r];
        CHECK(DemoRoomStory(r) && DemoRoomSync(r) && d.review == kReviewRoom && d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.play) &&
              !GuidZero(d.guid) && !DemoBoss(d));
        CHECK(!DemoInRows(r, kRowsAll) && !DemoInRows(r, kRowsReviewed));  // the cut follow does not bind them (no plan, no pull)
    }
    CHECK(k == 13);
    const int parents[] = {6, 14, 15, 17, 18, 25, 26, 28, 101, 119, 126, 187};
    for (const int r : parents) {
        const DemoRow& d = kDemos[r];
        CHECK(DemoRoomSync(r) && !DemoRoomStory(r) && d.room_parent && d.review == kReviewOk && !d.force_safe);
    }
    int n = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        if (!DemoRoomSync(i)) continue;
        ++n;
        const DemoRow& d = kDemos[i];
        CHECK(d.room_parent || d.review == kReviewRoom);
        CHECK(!DemoBoss(d) && d.cls == kDemoStory);
    }
    CHECK(n == 25);
    for (const int r : {54, 55, 56, 57}) CHECK(!DemoRoomSync(r) && kDemos[r].review == kReviewRoom);  // the room-feature intros
    CHECK(!DemoRoomSync(-1) && !DemoRoomSync(kDemoCount) && !DemoRoomStory(-1));
    // every root of a room story row in the root table: a G row's stays a private room root (never pulled or shared)
    int roots = 0;
    for (int i = 0; i < kRootCount; ++i) {
        const RootRow& r = kRoots[i];
        if (!DemoRoomSync(r.row)) continue;
        ++roots;
        if (DemoRoomStory(r.row)) CHECK(RootClassOf(r) == kRootRoom && !RootClassShared(RootClassOf(r)));
    }
    CHECK(roots >= 13);
}

// GitHub issue #2 r5 stage 7: the script-set rows guest first (cut_arm_script, cut_relay_script_s). The arming table: the four
// class D rows (cs02_s01910 59, cs06_s00200 102, cs06_s00500 109, cs10_s00360 180) are armed only with the key, and only where
// bound; nothing else changes with it; never a boss, a private room, a pause row or a beat. The hold's timing: the script rows'
// short hold (never longer than cut_relay_wait_s), its extra time while his cutscene runs, the host's pull's give-up.
void TestScriptArm() {
    using namespace st::storycat;
    namespace sr = st::scenerules;
    // the four rows and their columns
    const int want[] = {59, 102, 109, 180};
    int k = 0;
    for (const char* n : kScriptArmRows) {
        const int r = FindName(kDemos, n);
        CHECK(k < 4 && r == want[k]);
        ++k;
        if (r < 0) continue;
        const DemoRow& d = kDemos[r];
        CHECK(DemoScriptArm(r) && r >= kLegacyDemoCount && d.setter == kSetScript && d.trig == kTrigNode && !d.chain && d.review == kReviewOk &&
              !d.room_parent && !DemoBoss(d) && !DemoBeat(d) && !GuidZero(d.play) && !GuidZero(d.net) && d.since == 0);
        // bound by cut_rows 3 and 4 (any setter), not by 2 (graph-set only): armed with the key at 3 / 4 only
        CHECK(DemoInRows(r, kRowsAll) && DemoInRows(r, kRowsReviewed) && !DemoInRows(r, kRowsFollowable));
        CHECK(!DemoArmable(r, kRowsAll) && !DemoArmable(r, kRowsReviewed) && !DemoArmable(r, kRowsAll, false));
        CHECK(DemoArmable(r, kRowsAll, true) && DemoArmable(r, kRowsReviewed, true));
        CHECK(!DemoArmable(r, kRowsFollowable, true) && !DemoArmable(r, kRowsLegacy, true) && !DemoArmable(r, kRowsNone, true));
        // the first bound row of its network (OnPlan's repeat test: a second row's hold would get no merge)
        int lst[16];
        const int nr = DemoRowsOfNet(d.net, kRowsAll, lst, 16);
        CHECK(nr >= 1 && lst[0] == r);
        CHECK(FindDemoNet(d.net, d.play, kRowsAll) == r);
    }
    CHECK(k == 4);
    // the key arms exactly those four more; nothing else moves
    for (const int rows : {kRowsNone, kRowsLegacy, kRowsFollowable, kRowsAll, kRowsReviewed}) {
        int extra = 0;
        for (int i = 0; i < kDemoCount; ++i) {
            const bool off = DemoArmable(i, rows), on = DemoArmable(i, rows, true);
            CHECK(DemoArmable(i, rows, false) == off);
            if (on && !off) {
                ++extra;
                CHECK(DemoScriptArm(i) && DemoInRows(i, rows));
            }
            CHECK(!(off && !on));  // the key never disarms a row
        }
        CHECK(extra == (rows >= kRowsAll ? 4 : 0));
    }
    // never a boss row, a private room row (reviewed room or under the room's Scene), a pause row (49 64 67 160: scanned ones) or a
    // cs50 NXT beat (decision D4's: 189-194); no hand-kept row is a script row (they keep v1.0.3's arming)
    for (int i = 0; i < kDemoCount; ++i) {
        const DemoRow& d = kDemos[i];
        if (i < kLegacyDemoCount) CHECK(!DemoScriptArm(i));
        if (DemoBoss(d) || d.review == kReviewRoom || d.room_parent || DemoBeat(d) || d.chain || d.trig != kTrigNode)
            CHECK(!DemoScriptArm(i));
        if (i >= kLegacyDemoCount && (DemoBoss(d) || d.review == kReviewRoom || d.room_parent)) CHECK(!DemoArmable(i, kRowsReviewed, true));
    }
    for (const char* n : {"cs76_s00420", "cs53_s00400", "cs09_s00450~ldfn_00650_demo_play_Cs09S00450_wait_icon_sqn", "cs50_s56000", "cs50_s56100",
                          "cs50_s56010", "cs50_s56020", "cs06_s00300", "cs03_s01320"}) {
        const int r = FindName(kDemos, n);
        CHECK(r >= kLegacyDemoCount && !DemoScriptArm(r) && !DemoArmable(r, kRowsReviewed, true) && !DemoArmable(r, kRowsAll, true));
    }
    CHECK(DemoScriptArm(-1) == false && DemoScriptArm(kDemoCount) == false && DemoArmable(-1, kRowsAll, true) == false);
    // the hold: a script row waits cut_relay_script_s (clamped 5..60), never longer than cut_relay_wait_s; other rows as before
    CHECK(sr::kRelayScriptDefaultS == 20 && sr::ClampRelayScriptS(0) == 5 && sr::ClampRelayScriptS(4) == 5 && sr::ClampRelayScriptS(5) == 5 &&
          sr::ClampRelayScriptS(60) == 60 && sr::ClampRelayScriptS(61) == 60 && sr::ClampRelayScriptS(20) == 20);
    CHECK(sr::RelayHoldS(120, 20, false) == 120 && sr::RelayHoldS(0, 20, false) == 0);
    CHECK(sr::RelayHoldS(120, 20, true) == 20 && sr::RelayHoldS(0, 20, true) == 20 && sr::RelayHoldS(10, 20, true) == 10 &&
          sr::RelayHoldS(120, 1, true) == 5 && sr::RelayHoldS(120, 600, true) == 60);
    CHECK(sr::RelayExtraS(120, false) == 60 && sr::RelayExtraS(20, true) == 20 && sr::RelayExtraS(60, true) == 60);
    // the host's pull for a CUTASK gives up before her hold ends (the graph rows' rule unchanged)
    CHECK(sr::AskPullGiveUpMs(120, 20, false) == 105000.0 && sr::AskPullGiveUpMs(20, 20, false) == 10000.0 && sr::AskPullGiveUpMs(0, 20, false) == 60000.0);
    CHECK(sr::AskPullGiveUpMs(120, 20, true) == 15000.0 && sr::AskPullGiveUpMs(120, 5, true) == 5000.0 && sr::AskPullGiveUpMs(120, 60, true) == 55000.0 &&
          sr::AskPullGiveUpMs(0, 20, true) == 15000.0);
    for (const int ws : {0, 10, 20, 120, 600})
        for (const int ss : {5, 10, 20, 60}) CHECK(sr::AskPullGiveUpMs(ws, ss, true) <= sr::RelayHoldS(ws, ss, true) * 1000.0);
    // the release timing of a script row's hold: kept until its hold, then made (she plays it alone), naming cut_relay_script_s
    sr::CutRelayReleaseIn r;
    r.script = true;
    r.wait_s = sr::RelayHoldS(120, 20, true);
    r.extra_s = sr::RelayExtraS(r.wait_s, true);
    r.held_at = 1000;
    r.host_area = r.local_area = 100;
    r.now = 1000 + 19900;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::keep && std::strcmp(sr::CutRelayRelease(r).why, "held") == 0);
    r.now = 1000 + 20001;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::replay &&
          std::strcmp(sr::CutRelayRelease(r).why, "the host did not reach it within cut_relay_script_s (a script-set row's short hold)") == 0);
    // his cutscene runs (the pull put him into his own copy's lead-in): kept the hold's length once more, then made
    r.host_cut = true;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::keep && std::strcmp(sr::CutRelayRelease(r).why, "held: the host's cutscene runs (past cut_relay_script_s)") == 0);
    r.now = 1000 + 40001;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::replay &&
          std::strcmp(sr::CutRelayRelease(r).why, "the host did not reach it within cut_relay_script_s and the extra time his cutscene got") == 0);
    // a graph row's hold is unchanged by it
    r.script = false;
    r.wait_s = sr::RelayHoldS(120, 20, false);
    r.extra_s = sr::RelayExtraS(r.wait_s, false);
    r.host_cut = false;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::keep);
    r.now = 1000 + 120001;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::replay && std::strcmp(sr::CutRelayRelease(r).why, "the host did not reach it within cut_relay_wait_s") == 0);
    // a load drops a script row's hold as any (never made in another world)
    r.script = true;
    r.world_changed = true;
    CHECK(sr::CutRelayRelease(r).act == sr::RelayAct::drop);
    // the run she was released to play alone: the hold gate stays shut from the release to its cutscene's end (its chain plays
    // alone too: cs02_s01910's network sets cs67_s00100's play fact mid-run), 10 s at most for its begin, a load ends it
    sr::AloneRunIn a;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::off);
    a.on = true;
    a.released_ms = 5000;
    a.now = 5000 + 9000;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::wait_begin);
    a.now = 5000 + 10001;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::over);
    a.local_cut = true;  // it began (late is fine: it runs)
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::running);
    a.now = 5000 + 60000;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::running);
    a.local_cut = false;
    a.cut_seen = true;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::over);
    a.now = 5000 + 1000;  // ended before 10 s: over, not waiting for another begin
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::over);
    a.cut_seen = false;
    a.local_cut = true;
    a.world_same = false;
    CHECK(sr::AloneRunStep(a) == sr::AloneStep::over);
    sr::CutRelayHoldIn h;
    h.enabled = h.local_guest = h.session = h.link_up = h.peer_cap = h.in_world = true;
    CHECK(sr::CutRelayHoldGate(h).step == sr::CutFollowStep::start);
    h.alone_run = true;
    CHECK(sr::CutRelayHoldGate(h).step == sr::CutFollowStep::held &&
          std::strcmp(sr::CutRelayHoldGate(h).why, "her released cutscene runs alone (its chain plays alone too)") == 0);
    h.following = true;  // a followed cutscene's reason first
    CHECK(std::strcmp(sr::CutRelayHoldGate(h).why, "a followed cutscene runs") == 0);
}

// GitHub issue #2 r5 stage 8: the data the stage 8 runs read. Run 20261208-061101-story-cut-force-14 forced row 24
// cs03_s00150's stage 0 Scene b892690c and the row's network a99afbc5 spawned from it (so the GUID pair below is proven in
// game); run 20261208-061304-story-cut-x2-probe showed the X2 row 195's network is spawned by its Scene's script at Order 6's
// delivery, not by its Scene's activation, so the default cut_rows (3) must not bind it. A data change here needs new runs.
void TestCutRows4Proof() {
    using namespace st::storycat;
    static constexpr std::uint8_t scene24[16] = {0x0c, 0x69, 0x92, 0xb8, 0x19, 0xaf, 0x43, 0xed, 0xac, 0x42, 0xb6, 0xa7, 0x36, 0x32, 0xe3, 0x2c};
    static constexpr std::uint8_t net24[16] = {0xc5, 0xfb, 0x9a, 0xa9, 0x47, 0xb9, 0x47, 0xe7, 0xaf, 0xa3, 0xe4, 0xa0, 0x87, 0xdd, 0x46, 0xbe};
    const int r24 = FindName(kDemos, "cs03_s00150");
    CHECK(r24 == 24);
    if (r24 != 24) return;
    const DemoRow& d = kDemos[24];
    CHECK(std::memcmp(d.guid, scene24, 16) == 0 && std::memcmp(d.net, net24, 16) == 0);
    CHECK(d.since == kRowsReviewed && d.force_safe && !d.room_parent && !DemoBoss(d) && d.mission == 140);
    CHECK(FindDemo(scene24) == 24 && std::memcmp(DemoSceneAt(d, kRowsReviewed), scene24, 16) == 0 && GuidZero(DemoSceneAt(d, kRowsDefault)));
    CHECK(DemoInRows(24, kRowsDefault) && DemoInRows(24, kRowsReviewed));  // a hand-kept row: bound either way, its Scene from 4 only
    // row 195 cs76_s02450: bound only at 4 (opt-in), never by the default
    CHECK(std::strcmp(kDemos[195].name, "cs76_s02450") == 0 && DemoSelfStart(kDemos[195]) && kDemos[195].since == kRowsReviewed);
    CHECK(!DemoInRows(195, kRowsDefault) && FindDemoNet(kDemos[195].net, nullptr, kRowsDefault) == -1);
    static_assert(kRowsDefault == kRowsAll, "r5 stage 8: cut_rows stays 3 (runs 2 and 3 could not be made; docs/coop-session.md \"Stage 8\")");
}

// GitHub issue #2 extra D2: the host's main order start mirrored in her world.
OrderMirrorIn MirrorBase() {
    OrderMirrorIn in;
    in.mode = kOrderMirrorStart;
    in.guest = in.host_save = in.lock_on = true;
    in.now_ms = 100000;
    in.ord1_fresh = in.his_main = true;
    in.his_order = 3;
    in.seen_seqs = 2;
    in.seen_ms = 99000;
    in.world_ready = true;
    in.ready_ms = 50000;
    in.story_read = in.listed_here = in.main_here = in.info_here = true;
    in.order_here = 3;
    in.order_state = kOrderNotStarted;
    in.attempt = 1;
    in.order_episode = 1;
    in.her_episode = 1;
    return in;
}
void TestOrderMirror() {
    static_assert(kOrderMirrorDefault == kOrderMirrorStart, "story_guest_order_mirror: 2 since its runs passed (config.hpp)");
    CHECK(ParseOrderMirror("0") == 0 && ParseOrderMirror("1") == 1 && ParseOrderMirror("2") == 2 && ParseOrderMirror("3") == 3);
    CHECK(ParseOrderMirror("4") == -1 && ParseOrderMirror("") == -1 && ParseOrderMirror("22") == -1 && ParseOrderMirror(nullptr) == -1 &&
          ParseOrderMirror("on") == -1);
    CHECK(std::strcmp(OrderMirrorText(0), "off") == 0 && std::strcmp(OrderMirrorText(1), "log only") == 0);
    CHECK(std::strstr(OrderMirrorText(3), "passes the lock") != nullptr && std::strstr(OrderMirrorText(2), "passes") == nullptr);
    // all gates open: go (mode 1: go, logged only)
    OrderMirrorIn in = MirrorBase();
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go && OrderMirrorDecide(in).why[0] == 0);
    in.mode = kOrderMirrorLog;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go && std::strcmp(OrderMirrorDecide(in).why, "log only") == 0);
    in.mode = kOrderMirrorPass;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);
    // the session: off, the host, host_save=0, the lock off: no
    auto is = [](const OrderMirrorIn& x, MirrorGo g, const char* part) {
        const OrderMirrorOut o = OrderMirrorDecide(x);
        return o.go == g && std::strstr(o.why, part) != nullptr;
    };
    in = MirrorBase();
    in.mode = 0;
    CHECK(is(in, MirrorGo::no, "story_guest_order_mirror=0"));
    in = MirrorBase();
    in.guest = false;
    CHECK(is(in, MirrorGo::no, "not a guest"));
    in = MirrorBase();
    in.host_save = false;
    CHECK(is(in, MirrorGo::no, "host_save=0"));
    in = MirrorBase();
    in.lock_on = false;
    CHECK(is(in, MirrorGo::no, "guest lock is off"));
    in = MirrorBase();
    in.new_game_together = true;
    CHECK(is(in, MirrorGo::wait, "New Game together"));
    // his side: no fresh ORD1 waits; a sub order, a completed one: no; the debounce: one ORD1 for less than 2 s waits
    in = MirrorBase();
    in.ord1_fresh = false;
    CHECK(is(in, MirrorGo::wait, "no fresh ORD1"));
    in = MirrorBase();
    in.his_main = false;
    CHECK(is(in, MirrorGo::no, "not a main order"));
    in = MirrorBase();
    in.his_done = true;
    CHECK(is(in, MirrorGo::no, "completed it"));
    in = MirrorBase();
    in.seen_seqs = 1;
    in.seen_ms = in.now_ms - 1500;
    CHECK(is(in, MirrorGo::wait, "one ORD1"));
    in.seen_ms = in.now_ms - 2000;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);  // listed for 2 s
    // her world: not ready, ready < 5 s, busy, the terminal flag: wait
    in = MirrorBase();
    in.world_ready = false;
    CHECK(is(in, MirrorGo::wait, "not ready"));
    in = MirrorBase();
    in.ready_ms = in.now_ms - 4999;
    CHECK(is(in, MirrorGo::wait, "less than 5 s"));
    in.ready_ms = in.now_ms - 5000;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);
    in = MirrorBase();
    in.busy = "TerminalOperation";
    CHECK(is(in, MirrorGo::wait, "TerminalOperation"));
    in.busy = "";
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);  // an empty reason is none
    in = MirrorBase();
    in.terminal_flag = true;
    CHECK(is(in, MirrorGo::wait, "terminal flag"));
    // her copy
    in = MirrorBase();
    in.story_read = false;
    CHECK(is(in, MirrorGo::wait, "not read"));
    in = MirrorBase();
    in.listed_here = false;
    CHECK(is(in, MirrorGo::no, "not in her main / sub list"));
    in = MirrorBase();
    in.main_here = false;
    CHECK(is(in, MirrorGo::no, "not a main order in her world"));
    in = MirrorBase();
    in.order_here = 4;
    CHECK(is(in, MirrorGo::no, "another Order No."));
    in = MirrorBase();
    in.in_progress_here = true;
    CHECK(is(in, MirrorGo::no, "already in progress here"));
    in = MirrorBase();
    in.info_here = false;
    CHECK(is(in, MirrorGo::no, "no mission info"));
    in = MirrorBase();
    in.order_state = kOrderCompleted;
    CHECK(is(in, MirrorGo::no, "completed in her world"));
    in = MirrorBase();
    in.attempt = 2;
    CHECK(is(in, MirrorGo::no, "not startable"));
    in.attempt = 0;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);  // no instance yet: the game's CanStart takes it
    // the episode: never set here; the area: no cross-area start (wait: she may walk there)
    in = MirrorBase();
    in.order_episode = 4;
    in.her_episode = 2;
    CHECK(is(in, MirrorGo::no, "later episode"));
    in.her_episode = -1;
    CHECK(is(in, MirrorGo::wait, "episode is not read"));
    in.order_episode = -1;  // not a DSMainMissionResource episode: not checked
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);
    in = MirrorBase();
    in.order_episode = 1;
    in.her_episode = 3;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);  // an earlier episode's order
    in = MirrorBase();
    in.point_area = 500;
    in.her_area = 1;
    CHECK(is(in, MirrorGo::wait, "another area"));
    in.her_area = 500;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);
    // the rate: 3 tries per id per world, 10 s apart
    in = MirrorBase();
    in.tries = 1;
    in.last_try_ms = in.now_ms - 9000;
    CHECK(is(in, MirrorGo::wait, "less than 10 s"));
    in.last_try_ms = in.now_ms - 10000;
    CHECK(OrderMirrorDecide(in).go == MirrorGo::go);
    in.tries = 3;
    CHECK(is(in, MirrorGo::no, "3 tries"));
    CHECK(std::strcmp(MirrorGoName(MirrorGo::wait), "wait") == 0);
    // option A: mode 3 only, a main order, allow-listed, never a terminal's caller or her terminal state
    for (std::uint64_t t : kTerminalStartReturns) CHECK(TerminalStartReturn(t));
    CHECK(!TerminalStartReturn(0x1433C9C64ull) && !TerminalStartReturn(0x14334BE6Eull) && !TerminalStartReturn(0));
    CHECK(LockPassesHostOrder(3, LockKind::main, true, false, false));
    CHECK(!LockPassesHostOrder(2, LockKind::main, true, false, false) && !LockPassesHostOrder(0, LockKind::main, true, false, false));
    CHECK(!LockPassesHostOrder(3, LockKind::sub, true, false, false) && !LockPassesHostOrder(3, LockKind::none, true, false, false));
    CHECK(!LockPassesHostOrder(3, LockKind::main, false, false, false));
    CHECK(!LockPassesHostOrder(3, LockKind::main, true, true, false) && !LockPassesHostOrder(3, LockKind::main, true, false, true));
    // the cut diff's discount: a mirrored start alone moves nothing; another start, an end, the done crc still count
    Summary s;
    s.valid = true;
    s.episode = 1;
    s.main_started = 1;
    s.available = 3;
    s.crc = 0x1000;
    AddProgress(s, 20, 2, true);
    SceneSnap a;
    a.world = 2;
    SnapStory(a, s);
    Summary s2 = s;
    AddProgress(s2, 30, 3, true);
    s2.main_started = 2;
    s2.available = 2;
    s2.crc = 0x2000;
    SceneSnap b;
    b.world = 2;
    SnapStory(b, s2);
    const std::uint64_t ids[] = {30};
    SceneDiff d = DiffScenes(a, b);
    CHECK(d.compared && (d.moved & kMoveProgress) && (d.moved & kMoveState) && (d.moved & kMoveAvailable) && d.started_n == 1);
    CHECK(MirrorDiscount(d, a, b, ids, 1) == 1 && d.moved == 0 && d.started_n == 0 && !SceneLockExtends(d, false));
    d = DiffScenes(a, b);
    CHECK(MirrorDiscount(d, a, b, nullptr, 0) == 0 && (d.moved & kMoveProgress));  // nothing mirrored: unchanged
    const std::uint64_t other[] = {40};
    CHECK(MirrorDiscount(d, a, b, other, 1) == 0 && d.started_n == 1 && (d.moved & kMoveProgress));
    // her graph started another order too: that one still counts
    Summary s3 = s2;
    AddProgress(s3, 65, 6, false);
    SceneSnap c;
    c.world = 2;
    SnapStory(c, s3);
    d = DiffScenes(a, c);
    CHECK(MirrorDiscount(d, a, c, ids, 1) == 1 && d.started_n == 1 && d.started[0] == 65 && (d.moved & kMoveProgress) && (d.moved & kMoveState));
    // the done crc moved as well: the progress bit goes, the state / available bits stay
    SceneSnap e = b;
    e.done_crc = 0xABCD;
    d = DiffScenes(a, e);
    CHECK(MirrorDiscount(d, a, e, ids, 1) == 1 && !(d.moved & kMoveProgress) && (d.moved & kMoveDone) && (d.moved & kMoveState));
    // an order ended meanwhile: kept
    SceneSnap f = b;
    f.progress_count = 1;
    f.progress_id[0] = 30;
    f.progress_main[0] = true;
    f.main_started = 1;
    d = DiffScenes(a, f);
    CHECK(MirrorDiscount(d, a, f, ids, 1) == 1 && d.ended_n == 1 && (d.moved & kMoveProgress));
    // not compared (a load in between): untouched
    SceneSnap g = b;
    g.world = 3;
    d = DiffScenes(a, g);
    CHECK(!d.compared && MirrorDiscount(d, a, g, ids, 1) == 0);
    // the pieces of the order in her world: one not there at the start request is new (her copy); not read then: never new
    const std::uint32_t before[] = {34, 120};
    CHECK(MirrorPieceNew(4100, before, 2) && !MirrorPieceNew(34, before, 2) && !MirrorPieceNew(120, before, 2));
    CHECK(MirrorPieceNew(34, nullptr, 0) && !MirrorPieceNew(34, before, -1));
}

// D2 review fixes: the copy's delete only for a proven order, and only while her world is clean right before each pass
void TestMirrorDelete() {
    CHECK(MirrorDeleteProven(3) && !MirrorDeleteProven(39) && !MirrorDeleteProven(0) && !MirrorDeleteProven(4));
    auto clean = [] {
        MirrorDeleteIn in;
        in.t_s = 3;
        in.world_ready = true;
        in.same_world = true;
        in.gs_ok = true;
        in.gs = 0;
        return in;
    };
    MirrorDeleteIn in = clean();
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::go);
    in.gs = 1ull << 3;  // PrivateRoom alone (StoryCleanBlock names the room; the state bits leave it to that)
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::go);
    // a load of the host's save that has begun but not ended (the serial still the start request's)
    in = clean();
    in.incoming = "the host's save loads";
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strstr(MirrorDeleteDecide(in).why, "loads"));
    in = clean();
    in.world_ready = false;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strstr(MirrorDeleteDecide(in).why, "not ready"));
    in = clean();
    in.same_world = false;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strstr(MirrorDeleteDecide(in).why, "replaced"));
    for (int bit : {22, 26, 29}) {
        in = clean();
        in.gs = 1ull << bit;
        CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strstr(MirrorDeleteDecide(in).why, "loads"));
    }
    // a terminal (the order's shelf), a menu, a cutscene, a Game Over
    for (int bit : {0, 1, 2, 4, 5, 6, 13, 14, 17, 18, 19, 21, 27, 28}) {
        in = clean();
        in.gs = 1ull << bit;
        CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strstr(MirrorDeleteDecide(in).why, "terminal"));
    }
    in = clean();
    in.clean = "a cutscene";
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait && std::strcmp(MirrorDeleteDecide(in).why, "a cutscene") == 0);
    in = clean();
    in.gs_ok = false;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait);
    // still blocked at +13 s: the pass is dropped (her copy kept); clean at +13 s: it runs
    in = clean();
    in.gs = 1ull << 0;
    in.t_s = 12.9;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::wait);
    in.t_s = kMirrorDeleteLastS;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::drop);
    in.gs = 0;
    CHECK(MirrorDeleteDecide(in).go == MirrorDelGo::go);
}

// GitHub issue #27: the cutscene lengths of the short gate (cut_short_s) and the private room passages of the move guard.
void TestCutLengths() {
    using namespace st::storycat;
    CHECK(std::fabs(DemoRowSeconds(16) - 1771 / 60.0) < 0.01);  // cs02_s00850: 29.5 s (two-games-cutscene-follow-kind1's)
    CHECK(DemoRowSeconds(1) > 200);                             // cs00_s00200, the prologue's long one
    CHECK(DemoRowSeconds(-1) < 0 && DemoRowSeconds(100000) < 0);
    int shorts = 0, known = 0;
    for (int r = 0; r < kDemoCount; ++r) {
        const double s = DemoRowSeconds(r);
        if (s >= 0) ++known;
        if (s >= 0 && s < 15) ++shorts;
    }
    CHECK(known > 150 && shorts > 10 && shorts < 80);  // 40 of 193 rows under 15 s at the time of writing
    bool lift = false, room = false;
    int passages = 0;
    for (int i = 0; i < kRootCount; ++i) {
        const RootRow& r = kRoots[i];
        if (!RootRoomPassage(r.guid)) continue;
        ++passages;
        if (r.name && std::strcmp(r.name, "sqCs50S00914") == 0) lift = true;
        if (RootClassOf(r) == kRootRoom) room = true;
        CHECK(r.row != 16 && r.row != 1);
    }
    CHECK(lift && room && passages > 5);
    const std::uint8_t zero[16] = {};
    CHECK(!RootRoomPassage(zero) && RootSeconds(zero) < 0);
    for (int i = 0; i < kRootCount; ++i)
        if (kRoots[i].row == 16) CHECK(std::fabs(RootSeconds(kRoots[i].guid) - DemoRowSeconds(16)) < 0.01);
}

int main() {
    TestEpisodes();
    TestCrc();
    TestResolve();
    TestStates();
    TestSummary();
    TestLoadRule();
    TestJumpRule();
    TestGuestLock();
    TestSceneDiff();
    TestAreas();
    TestOrderStart();
    TestOrderPick();
    TestCatalogue();
    TestRootTable();
    TestStage0Catalogue();
    TestRootPull();
    TestSlotText();
    TestProgress();
    TestBossFightRows();
    TestFacilities();
    TestResyncWindow();
    TestScriptArm();
    TestBeatArm();
    TestRoomStoryRows();
    TestCutRows4Proof();
    TestOrderMirror();
    TestMirrorDelete();
    TestCutLengths();
    TestOnceStart();
    std::printf("story_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
