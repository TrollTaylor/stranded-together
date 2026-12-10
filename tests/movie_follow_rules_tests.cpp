// GitHub issue #2 extra D3 (native/mod/movie_follow_rules.hpp): the flashback follow's pure part: the GGUUID text parse, the 25-row
// table and its lookups, the MOVIE codec (SCN1 type 21) and its refusals, the host's track (begin, resend, end, skipped), the
// guest's decision (every refusal and wait in its order) and the watch after her play fact. No game.
#include <cstdio>
#include <cstring>

#include "movie_follow_rules.hpp"

using namespace st::moviefollow;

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

void TestGuid() {
    // the text order is scenerules::GuidText's: the first three groups little-endian
    constexpr Guid g = ParseGuid("16668af9-aee2-e64d-bb5f-f4f6e5901e74");
    static_assert(g.b[0] == 0xF9 && g.b[3] == 0x16 && g.b[4] == 0xE2 && g.b[5] == 0xAE && g.b[6] == 0x4D && g.b[7] == 0xE6 && g.b[8] == 0xBB &&
                      g.b[15] == 0x74,
                  "GGUUID byte order");
    char t[40];
    st::scenerules::GuidText(g.b, t, sizeof(t));
    CHECK(std::strcmp(t, "16668af9-aee2-e64d-bb5f-f4f6e5901e74") == 0);
    st::scenerules::GuidText(kNetGuid.b, t, sizeof(t));
    CHECK(std::strcmp(t, "f9c98f94-da5e-3341-bf83-efae56a6ffb3") == 0);
    st::scenerules::GuidText(kEnumFactGuid.b, t, sizeof(t));
    CHECK(std::strcmp(t, "06f50e4a-798b-d546-83ff-d38a909ed3a8") == 0);
    CHECK(ParseGuid("16668AF9-AEE2-E64D-BB5F-F4F6E5901E74").b[0] == 0xF9);  // upper case
    CHECK(Zero(ParseGuid("16668af9-aee2-e64d-bb5f-f4f6e5901e7")));           // one digit short
    CHECK(Zero(ParseGuid("16668af9-aee2-e64d-bb5f-f4f6e5901e741")));         // one digit over
    CHECK(Zero(ParseGuid("16668af9-aee2-e64d-bb5f-f4f6e5901eZ4")));          // not hex
    CHECK(Zero(ParseGuid("")));
    CHECK(!Zero(kPlayFactGuid) && !Zero(kCliffFactGuid) && !Zero(kEnumDefGuid));
}

void TestTable() {
    static_assert(kFlashbackCount == 25, "the table");
    for (int i = 0; i < kFlashbackCount; ++i) {
        const Flashback& f = kFlashbacks[i];
        CHECK(!Zero(f.entry) && !Zero(f.movie) && f.frames > 0);
        CHECK(FindByMovie(f.movie.b) == i);
        CHECK(FindByEntry(f.entry.b) == i);
        CHECK(FindByName(f.name) == i);
        for (int j = i + 1; j < kFlashbackCount; ++j) CHECK(!Same(f.movie.b, kFlashbacks[j].movie) && !Same(f.entry.b, kFlashbacks[j].entry));
    }
    const int s = FindByName("req_sq_cs01_s00750");
    CHECK(s == 1 && kFlashbacks[s].frames == 480 && MovieMs(s) == 8000.0);
    CHECK(FindByMovie(ParseGuid("ad8f4a88-63fb-8843-9c0f-923ca3b79bd2").b) == s);
    // the entries without a movie sequence are not in the table
    CHECK(FindByName("req_sq_cs10_s00300") < 0 && FindByName("req_flashback_random") < 0 && FindByName("req_flashback_null") < 0);
    CHECK(FindByEntry(ParseGuid("b1e80f21-7242-f944-a0c6-6ec6b330bd2a").b) < 0);  // req_flashback_random
    CHECK(FindByMovie(nullptr) < 0 && FindByEntry(nullptr) < 0 && FindByName(nullptr) < 0);
    CHECK(!FlashbackAt(-1) && !FlashbackAt(25) && FlashbackAt(24) && MovieMs(-1) == 0);
    CHECK(FindByName("req_sq_cs80_s00100_c007") == 24);
}

void TestGs() {
    const std::uint64_t room = kGsPrivateRoom, movie = kGsMovie;
    CHECK(HostFlashback(true, room | movie, 3));
    CHECK(!HostFlashback(false, room | movie, 3));
    CHECK(!HostFlashback(true, movie, 3));       // not his room: a mission movie
    CHECK(!HostFlashback(true, room, 3));        // no Movie state
    CHECK(!HostFlashback(true, room | movie, -1));  // not one of the table's movies
    CHECK(!HostFlashback(true, room | movie, 25));
    static_assert(kGsMovie == 0x40000ull && kGsPrivateRoom == 0x8ull, "the game state bits");
}

void TestCodec() {
    static_assert(st::scenerules::kScnMovie == 21 && st::scenerules::kScnMovieSize == 52, "MOVIE type and size");
    static_assert((st::scenerules::kCap3Known & st::scenerules::kCap3MovieFollow) != 0 && st::scenerules::kCap3MovieFollow == 8, "the cap bit");
    CHECK(st::scenerules::ScnSizeOf(st::scenerules::kScnMovie) == 52);
    std::uint8_t b[64] = {};
    MovieMsg m = MakeMovie(MovieOp::begin, 1, kCliffTrue, 7, 1234, false);
    const std::size_t n = EncodeMovie(9, m, b, sizeof(b));
    CHECK(n == 52 && b[5] == 21 && b[8] == 1 && b[9] == 1 && b[10] == 1 && b[11] == 0 && b[12] == 7);
    MovieMsg r;
    CHECK(DecodeMovie(b, n, r) && r.op == MovieOp::begin && r.index == 1 && r.cliff == kCliffTrue && r.serial == 7 && r.elapsed_ms == 1234);
    CHECK(Same(r.entry, kFlashbacks[1].entry) && Same(r.movie, kFlashbacks[1].movie));
    st::scenerules::ScnHeader h;
    CHECK(st::scenerules::DecodeScnHeader(b, n, h) && h.type == 21 && h.seq == 9);
    CHECK(!DecodeMovie(b, n - 1, r) && !DecodeMovie(b, n + 1, r));  // one fixed size
    CHECK(EncodeMovie(9, m, b, 51) == 0);
    // refusals: the end with the skip flag is fine, the begin with it is not; a GUID of another row; serial 0; a bad op / cliff / flag
    MovieMsg e = MakeMovie(MovieOp::end, 24, kCliffUnknown, 8, 60000, true);
    CHECK(EncodeMovie(1, e, b, sizeof(b)) == 52 && DecodeMovie(b, 52, r) && r.op == MovieOp::end && (r.flags & kMovieSkipped) && r.index == 24);
    MovieMsg x = MakeMovie(MovieOp::begin, 1, kCliffFalse, 7, 0, true);
    CHECK(!MovieValid(x) && EncodeMovie(1, x, b, sizeof(b)) == 0);
    x = MakeMovie(MovieOp::begin, 1, kCliffFalse, 0, 0, false);
    CHECK(!MovieValid(x));
    x = MakeMovie(MovieOp::begin, -1, kCliffFalse, 7, 0, false);
    CHECK(!MovieValid(x));
    x = MakeMovie(MovieOp::begin, 1, 3, 7, 0, false);
    CHECK(!MovieValid(x));
    x = MakeMovie(MovieOp::begin, 1, kCliffFalse, 7, 0, false);
    x.flags = 2;
    CHECK(!MovieValid(x));
    x = MakeMovie(MovieOp::begin, 1, kCliffFalse, 7, 0, false);
    std::memcpy(x.movie, kFlashbacks[2].movie.b, 16);  // another row's movie
    CHECK(!MovieValid(x));
    // a wire byte flipped: the op, the index (its GUIDs then do not match), a GUID byte
    EncodeMovie(1, m, b, sizeof(b));
    b[8] = 3;
    CHECK(!DecodeMovie(b, 52, r));
    EncodeMovie(1, m, b, sizeof(b));
    b[9] = 2;
    CHECK(!DecodeMovie(b, 52, r));
    EncodeMovie(1, m, b, sizeof(b));
    b[51] ^= 1;
    CHECK(!DecodeMovie(b, 52, r));
    EncodeMovie(1, m, b, sizeof(b));
    b[5] = 20;  // another type
    CHECK(!DecodeMovie(b, 52, r));
}

void TestHost() {
    HostTrack t;
    HostIn in;
    in.gs_ok = true;
    in.gs = kGsPrivateRoom | kGsMovie;
    in.index = 1;  // 8 s
    in.now = 1000;
    HostOut o = HostStep(t, in);
    CHECK(o.ev == HostEv::begin && t.on && t.serial == 1 && t.index == 1);
    in.now = 2000;
    CHECK(HostStep(t, in).ev == HostEv::none);
    in.now = 3000;
    o = HostStep(t, in);
    CHECK(o.ev == HostEv::resend && o.elapsed_ms == 2000);
    in.now = 3500;
    CHECK(HostStep(t, in).ev == HostEv::none);
    // an unreadable tick changes nothing
    HostIn bad = in;
    bad.gs_ok = false;
    bad.now = 9000;
    CHECK(HostStep(t, bad).ev == HostEv::none && t.on);
    // no resend after the late window
    in.now = 1000 + kLateMs + 1;
    t.last_send = 0;
    CHECK(HostStep(t, in).ev == HostEv::none);
    // the end after its whole length: not skipped
    in.gs = kGsPrivateRoom;
    in.index = -1;
    in.now = 1000 + 8100;
    o = HostStep(t, in);
    CHECK(o.ev == HostEv::end && !o.skipped && !t.on);
    // a new flashback: serial 2; ended at 5 s of an 8 s movie: skipped
    in.gs = kGsPrivateRoom | kGsMovie;
    in.index = 1;
    in.now = 50000;
    CHECK(HostStep(t, in).ev == HostEv::begin && t.serial == 2);
    in.gs = kGsPrivateRoom;
    in.now = 55000;
    o = HostStep(t, in);
    CHECK(o.ev == HostEv::end && o.skipped && o.elapsed_ms == 5000);
    // 6.5 s of 8 s: within the slack, its whole length
    in.gs = kGsPrivateRoom | kGsMovie;
    in.now = 56000;
    CHECK(HostStep(t, in).ev == HostEv::begin);
    in.gs = kGsPrivateRoom;
    in.now = 62500;
    o = HostStep(t, in);
    CHECK(o.ev == HostEv::end && !o.skipped);
    // another movie index while on: the end first, the next tick its begin
    in.gs = kGsPrivateRoom | kGsMovie;
    in.index = 3;
    in.now = 70000;
    CHECK(HostStep(t, in).ev == HostEv::begin && t.serial == 4);
    in.index = 4;
    in.now = 71000;
    CHECK(HostStep(t, in).ev == HostEv::end);
    in.now = 71100;
    CHECK(HostStep(t, in).ev == HostEv::begin && t.serial == 5 && t.index == 4);
    // a movie outside his room is never a flashback
    HostTrack t2;
    in.gs = kGsMovie;
    CHECK(HostStep(t2, in).ev == HostEv::none && !t2.on);
}

GuestIn Good() {
    GuestIn in;
    in.key = in.guest = in.calls_ok = in.have = true;
    in.since_begin_ms = 1500;
    in.age_ms = 500;
    in.world_ready = true;
    in.gs_ok = true;
    in.gs = kGsPrivateRoom | kGsStayRoom;  // run 20261208-103230: her playable room was 0x8000000008
    in.net = true;
    return in;
}
void TestGuest() {
    CHECK(GuestDecide(Good()).go == Go::go);
    GuestIn in;
    in = Good(), in.key = false;
    CHECK(GuestDecide(in).go == Go::no && std::strcmp(GuestDecide(in).why, "cut_movie_follow=0") == 0);
    in = Good(), in.guest = false;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.calls_ok = false;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.off = "the enum set faulted";
    CHECK(GuestDecide(in).go == Go::no && std::strcmp(GuestDecide(in).why, "the enum set faulted") == 0);
    in = Good(), in.have = false;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.handled = true;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.busy = true;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.since_begin_ms = kLateMs + 1;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.since_begin_ms = kLateMs;
    CHECK(GuestDecide(in).go == Go::go);
    in = Good(), in.age_ms = kFreshMs + 1;
    CHECK(GuestDecide(in).go == Go::no);
    in = Good(), in.world_ready = false;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.incoming = true;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs_ok = false;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs |= kGsLoading;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs |= kGsSetup;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs |= kGsAreaChanging;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs = 0;  // the open world: she waits (her room may come up within the late window; D1 has no way in yet)
    CHECK(GuestDecide(in).go == Go::wait && std::strstr(GuestDecide(in).why, "private room is not up"));
    in = Good(), in.gs |= kGsMovie;  // her own flashback (or another movie) plays: never two
    CHECK(GuestDecide(in).go == Go::no);
    // review fix: the playable room's usual state PrivateRoom|Cutscene|StayPrivateRoom (0x8000000048, after a lift entry, a room
    // cutscene or a flashback: 156 status lines of the hidden runs) is no cutscene here (roomoutfit::CutsceneState's rule)
    in = Good(), in.gs |= kGsCutscene;
    CHECK(in.gs == 0x8000000048ull && GuestDecide(in).go == Go::go);
    in = Good(), in.gs = kGsPrivateRoom | kGsCutscene;  // the bed close-up before the room load: a cutscene
    CHECK(GuestDecide(in).go == Go::wait && std::strstr(GuestDecide(in).why, "cutscene"));
    in = Good(), in.gs |= kGsInGameCut;  // an in-game cutscene in the room: always waits
    CHECK(GuestDecide(in).go == Go::wait && std::strstr(GuestDecide(in).why, "cutscene"));
    // review fix (run 20261208-111900): no set in the room's after-flashback flow (both games crashed at the second's end)
    in = Good(), in.gs |= kGsCutscene, in.since_end_ms = 2500;
    CHECK(GuestDecide(in).go == Go::wait && GuestDecide(in).why == kWhyAfterFlashback);
    in.since_end_ms = kAfterFlashbackMs - 1;
    CHECK(GuestDecide(in).go == Go::wait);
    in.since_end_ms = kAfterFlashbackMs;
    CHECK(GuestDecide(in).go == Go::go);
    in.since_end_ms = -1;  // none this session
    CHECK(GuestDecide(in).go == Go::go);
    in = Good(), in.since_end_ms = 1000, in.since_begin_ms = kLateMs + 1;  // the late refusal still first
    CHECK(GuestDecide(in).go == Go::no);
    // RoomBlock is the same gate the fact sets re-read
    CHECK(RoomBlock(0x8000000008ull) == nullptr && RoomBlock(0x8000000048ull) == nullptr);
    CHECK(RoomBlock(0x8000000048ull | kGsAreaChanging) && std::strstr(RoomBlock(0x8000000048ull | kGsAreaChanging), "loads"));
    CHECK(RoomBlock(0x8000000048ull | (1ull << 0)) && std::strstr(RoomBlock(0x8000000048ull | (1ull << 0)), "menu"));
    CHECK(RoomBlock(0x8000000048ull | kGsMovie) == kWhyMovieHere);
    CHECK(RoomBlock(0x48ull) && std::strstr(RoomBlock(0x48ull), "cutscene"));
    CHECK(RoomBlock(0) && std::strstr(RoomBlock(0), "not up"));
    in = Good(), in.net = false;
    CHECK(GuestDecide(in).go == Go::wait);
    in = Good(), in.gs = kGsPrivateRoom;  // entering: not playable yet
    CHECK(GuestDecide(in).go == Go::wait && std::strstr(GuestDecide(in).why, "StayPrivateRoom"));
    CHECK(Good().gs == 0x8000000008ull);
    const int menus[] = {0, 1, 2, 4, 5, 21, 27, 28};
    for (int b : menus) {
        in = Good(), in.gs |= 1ull << b;
        CHECK(GuestDecide(in).go == Go::wait && std::strstr(GuestDecide(in).why, "menu"));
    }
    // the order: the late refusal before the waits
    in = Good(), in.since_begin_ms = kLateMs + 1, in.gs = 0, in.world_ready = false;
    CHECK(GuestDecide(in).go == Go::no);
    // a lone wait reason does not hide a refusal before it
    in = Good(), in.busy = true, in.handled = true;
    CHECK(GuestDecide(in).go == Go::no);
    // the set gate (the crash of run 20261208-111900, ds.exe+0x282D327): her Sam bound to a sequence (the room's exit tail
    // runs in the playable room's 0x8000000048 too) or her own exit running: she waits; unreadable: she waits too
    in = Good(), in.gs |= kGsCutscene, in.sam_bound = 1;
    CHECK(in.gs == 0x8000000048ull && GuestDecide(in).go == Go::wait && GuestDecide(in).why == kWhySamBound);
    in = Good(), in.sam_bound = -1;
    CHECK(GuestDecide(in).go == Go::wait && GuestDecide(in).why == kWhySamUnread);
    in = Good(), in.exit_runs = 1;
    CHECK(GuestDecide(in).go == Go::wait && GuestDecide(in).why == kWhyExitRuns);
    in = Good(), in.exit_runs = -1;  // unread exit facts (networks not here): no exit can run
    CHECK(GuestDecide(in).go == Go::go);
    // the late refusal still comes first
    in = Good(), in.sam_bound = 1, in.since_begin_ms = kLateMs + 1;
    CHECK(GuestDecide(in).go == Go::no);
}

void TestSetGate() {
    // the faulting branch's own predicate: +0x50 set and +0x78 0
    CHECK(SamBound(true, 0x12345678ull, 0) == 1);
    CHECK(SamBound(true, 0x12345678ull, 1) == 0);
    CHECK(SamBound(true, 0, 0) == 0);
    CHECK(SamBound(false, 0x12345678ull, 0) == -1);
    CHECK(SetBlock(0, 0) == nullptr && SetBlock(0, -1) == nullptr);
    CHECK(SetBlock(1, 0) == kWhySamBound && SetBlock(1, 1) == kWhySamBound);
    CHECK(SetBlock(-1, 0) == kWhySamUnread);
    CHECK(SetBlock(0, 1) == kWhyExitRuns);
    // the exit data's GUIDs (scratchpad r8: ldf_privateroom, ldf_common_privateroom, ldf_common_term, the two networks)
    char t[40];
    st::scenerules::GuidText(kPlayExitGuid.b, t, sizeof(t));
    CHECK(std::strcmp(t, "92f58456-3a24-ca4d-9edf-530c51a46e09") == 0);
    st::scenerules::GuidText(kTermExitGuid.b, t, sizeof(t));
    CHECK(std::strcmp(t, "43628587-8c3e-634f-af69-50329ca5fc0b") == 0);
    CHECK(!Zero(kSpecifiedGuid) && !Zero(kCcNetGuid) && !Zero(kTermNetGuid));
    static_assert(kExitStartMs > kStartMs && kAfterFlashbackMs >= 45000, "the exit path's start window, the after-flashback window");
}

void TestWatch() {
    Watch w;
    WatchIn in;
    in.gs_ok = true;
    CHECK(WatchStep(w, in) == WatchEv::none);  // off
    WatchStart(w, 1, 1000);
    CHECK(w.on && w.index == 1 && !w.started);
    in.now = 2000;
    in.gs = kGsPrivateRoom;
    CHECK(WatchStep(w, in) == WatchEv::none);
    in.now = 2500;
    in.gs = kGsPrivateRoom | kGsMovie;
    CHECK(WatchStep(w, in) == WatchEv::started && w.started && w.start_ms == 2500);
    in.now = 3000;
    in.her_index = 1;
    CHECK(WatchStep(w, in) == WatchEv::none);
    in.her_index = 4;
    CHECK(WatchStep(w, in) == WatchEv::mismatch);
    CHECK(WatchStep(w, in) == WatchEv::none);  // told once
    // the host's skip: after the grace once
    in.host_ended = true, in.host_skipped = true, in.host_end_ms = 3000;
    in.now = 4000;
    CHECK(WatchStep(w, in) == WatchEv::none);
    in.now = 4600;
    CHECK(WatchStep(w, in) == WatchEv::skip && w.skip_tried);
    in.now = 5000;
    CHECK(WatchStep(w, in) == WatchEv::none);
    // an unreadable tick does not end it
    in.gs_ok = false;
    in.gs = 0;
    CHECK(WatchStep(w, in) == WatchEv::none && w.on);
    in.gs_ok = true;
    CHECK(WatchStep(w, in) == WatchEv::ended && !w.on);
    // a host end without a skip: no skip here
    WatchStart(w, 1, 0);
    in = WatchIn{};
    in.gs_ok = true, in.gs = kGsMovie, in.now = 100;
    CHECK(WatchStep(w, in) == WatchEv::started);
    in.host_ended = true, in.host_skipped = false, in.host_end_ms = 100, in.now = 9000;
    CHECK(WatchStep(w, in) == WatchEv::none);
    in.now = 100 + kCapMs + 1;
    CHECK(WatchStep(w, in) == WatchEv::too_long && !w.on);
    // no start within kStartMs
    WatchStart(w, 2, 0);
    in = WatchIn{};
    in.gs_ok = true, in.gs = kGsPrivateRoom, in.now = kStartMs;
    CHECK(WatchStep(w, in) == WatchEv::none);
    in.now = kStartMs + 1;
    CHECK(WatchStep(w, in) == WatchEv::no_start && !w.on);
    // the exit path (dev_flashback <row> <cliff> 1): the suit change first, so the start may take kExitStartMs
    WatchStart(w, 5, 0, kExitStartMs);
    in.now = kStartMs + 1;
    CHECK(WatchStep(w, in) == WatchEv::none && w.on);
    in.now = kExitStartMs - 1, in.gs = kGsPrivateRoom | kGsMovie;
    CHECK(WatchStep(w, in) == WatchEv::started);
    WatchStart(w, 5, 0, kExitStartMs);
    in.gs = kGsPrivateRoom, in.now = kExitStartMs + 1;
    CHECK(WatchStep(w, in) == WatchEv::no_start && !w.on);
}

}  // namespace

// review fix: the host's serials are per process; a new link session clears what she handled
void TestRx() {
    Rx r;
    CHECK(!RxPending(r));
    const MovieMsg b1 = MakeMovie(MovieOp::begin, 5, kCliffFalse, 1, 0, false);
    CHECK(RxBegin(r, b1, 100) && RxPending(r) && r.first_ms == 100);
    CHECK(!RxBegin(r, b1, 2100) && r.rx_ms == 2100 && r.first_ms == 100);  // a resend
    r.handled = 1;                                                          // played
    CHECK(!RxPending(r));
    const MovieMsg e1 = MakeMovie(MovieOp::end, 5, kCliffFalse, 1, 5000, true);
    CHECK(RxEnd(r, e1, 5100) && r.ended && r.skipped && !RxEnd(r, e1, 5200));
    // the same host process: serial 2 is new, the handled serial kept
    const MovieMsg b2 = MakeMovie(MovieOp::begin, 6, kCliffFalse, 2, 0, false);
    CHECK(RxBegin(r, b2, 9000) && RxPending(r) && r.handled == 1 && !r.ended);
    r.handled = 2;
    // a resend of a handled serial never plays again (so, without the reset, a restarted host's serial that equals the
    // handled one would never play)
    CHECK(!RxBegin(r, b2, 9500) && !RxPending(r));
    // the host's game restarts: a new link session; his first flashback is serial 1 again and plays
    RxNewLink(r);
    CHECK(!r.have && r.handled == 0 && !RxPending(r));
    CHECK(RxBegin(r, b1, 20000) && RxPending(r));
    // an end for another serial is not taken
    const MovieMsg e9 = MakeMovie(MovieOp::end, 5, kCliffFalse, 9, 5000, false);
    CHECK(!RxEnd(r, e9, 20100) && !r.ended);
}

int main() {
    TestGuid();
    TestTable();
    TestGs();
    TestCodec();
    TestHost();
    TestGuest();
    TestSetGate();
    TestWatch();
    TestRx();
    std::printf("movie_follow_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
