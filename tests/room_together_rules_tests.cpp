// GitHub issue #2 extra D1 (native/mod/room_together_rules.hpp): the private room together's pure part: the episode column, the
// pending row, the guest's entry decision (every refusal and wait in its order), the room point pick, the watch after the
// Wakeup command (playable, the stall, no start), the way back, the link window and the fact mirror's owner hold. No game.
#include <cstdio>
#include <cstring>

#include "room_together_rules.hpp"

using namespace st::roomtogether;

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

void TestMode() {
    CHECK(ClampMode(0) == kModeOff);
    CHECK(ClampMode(1) == kModeWakeup);
    CHECK(ClampMode(2) == -1);
    CHECK(ClampMode(-1) == -1);
}

void TestEpisode() {
    CHECK(EpisodeIn("2", 2));
    CHECK(!EpisodeIn("2", 3));
    CHECK(EpisodeIn("11-12", 11));
    CHECK(EpisodeIn("11-12", 12));
    CHECK(!EpisodeIn("11-12", 10));
    CHECK(!EpisodeIn("11-12", 13));
    CHECK(EpisodeIn("", 5));       // unknown column: any
    CHECK(EpisodeIn(nullptr, 5));
    CHECK(EpisodeIn("7", -1));     // her episode unknown: any
    CHECK(EpisodeIn("x", 4));      // not a number: any
}

void TestPending() {
    RowIn r;
    CHECK(RowPendingWhy(r, 100, 2) != nullptr);  // not a story room row
    r.sync = true;
    r.area = 100;
    r.episode = "2";
    CHECK(RowPendingWhy(r, 100, 2) == nullptr);
    CHECK(std::strstr(RowPendingWhy(r, 200, 2), "area") != nullptr);
    CHECK(std::strstr(RowPendingWhy(r, 100, 3), "episode") != nullptr);
    r.already = 1;
    CHECK(std::strstr(RowPendingWhy(r, 100, 2), "AlreadyPlaying") != nullptr);
    r.already = 0;
    CHECK(RowPendingWhy(r, 100, 2) == nullptr);
    r.already = -1;  // unknown: pending
    CHECK(RowPendingWhy(r, 100, 2) == nullptr);
    r.area = -1;  // its area unknown: any
    CHECK(RowPendingWhy(r, 400, 2) == nullptr);
}

EntryIn Ready() {
    EntryIn e;
    e.mode = kModeWakeup;
    e.guest = true;
    e.calls_ok = true;
    e.host_in_room = true;
    e.visit_age_ms = 2000;
    e.visit = 1;
    e.pending = 2;
    e.world_ready = true;
    e.flow_idle = 1;
    e.point = true;
    return e;
}

void TestEntry() {
    CHECK(EntryDecide(Ready()).go == EntryGo::go);
    {
        EntryIn e = Ready();
        e.mode = kModeOff;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "cut_room_together=0"));
    }
    {
        EntryIn e = Ready();
        e.guest = false;
        CHECK(EntryDecide(e).go == EntryGo::no);
    }
    {
        EntryIn e = Ready();
        e.calls_ok = false;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "byte check"));
    }
    {
        EntryIn e = Ready();
        e.off = "the room entry STALLED";
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "STALLED"));
    }
    {
        EntryIn e = Ready();
        e.host_in_room = false;
        CHECK(EntryDecide(e).go == EntryGo::no);
    }
    {
        EntryIn e = Ready();
        e.entered_visit = 1;  // this visit's entry was made
        CHECK(EntryDecide(e).go == EntryGo::no);
        e.visit = 2;  // a new visit of his
        CHECK(EntryDecide(e).go == EntryGo::go);
    }
    {
        EntryIn e = Ready();
        e.visit_age_ms = kEntryWindowMs + 1;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "60 s"));
        e.visit_age_ms = kEntryWindowMs;
        CHECK(EntryDecide(e).go == EntryGo::go);
        e.visit_age_ms = -1;
        CHECK(EntryDecide(e).go == EntryGo::no);
    }
    {
        EntryIn e = Ready();
        e.since_last_ms = kEntryGapMs - 1;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "120 s"));
    }
    {
        EntryIn e = Ready();
        e.world_ready = false;
        CHECK(EntryDecide(e).go == EntryGo::wait);
    }
    {
        EntryIn e = Ready();
        e.incoming = "a host save is being received";
        CHECK(EntryDecide(e).go == EntryGo::wait);
    }
    {
        EntryIn e = Ready();
        e.pending = -1;
        CHECK(EntryDecide(e).go == EntryGo::wait);
        e.pending = 0;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "no story room row"));
    }
    {
        EntryIn e = Ready();
        e.clean = "Cutscene";
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strcmp(EntryDecide(e).why, "Cutscene") == 0);
        e.clean = "combat";
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strcmp(EntryDecide(e).why, "combat") == 0);
    }
    {
        EntryIn e = Ready();
        e.in_vehicle = true;
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strstr(EntryDecide(e).why, "vehicle"));
    }
    {
        EntryIn e = Ready();
        e.carried = true;
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strstr(EntryDecide(e).why, "carried"));
    }
    {
        EntryIn e = Ready();
        e.flow_idle = 0;
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strstr(EntryDecide(e).why, "running"));
        e.flow_idle = -1;
        CHECK(EntryDecide(e).go == EntryGo::wait && std::strstr(EntryDecide(e).why, "unreadable"));
    }
    {
        EntryIn e = Ready();
        e.point = false;
        CHECK(EntryDecide(e).go == EntryGo::no && std::strstr(EntryDecide(e).why, "construction point"));
    }
    {
        // the order: the key and the session before anything of hers; a stall's off before the visit
        EntryIn e;
        CHECK(std::strstr(EntryDecide(e).why, "cut_room_together=0"));
        e.mode = kModeWakeup;
        CHECK(std::strstr(EntryDecide(e).why, "guest"));
    }
}

void TestPick() {
    Cp cps[5];
    cps[0].id = 10, cps[0].area = 100, cps[0].room = 7, cps[0].pos[0] = 100, cps[0].pos[1] = 0;
    cps[1].id = 11, cps[1].area = 100, cps[1].room = kNoRoom, cps[1].pos[0] = 1, cps[1].pos[1] = 1;  // no room
    cps[2].id = 12, cps[2].area = 200, cps[2].room = 3, cps[2].pos[0] = 2, cps[2].pos[1] = 2;        // another area
    cps[3].id = 13, cps[3].area = 100, cps[3].room = 4, cps[3].pos[0] = -50, cps[3].pos[1] = 0;
    cps[4].id = 14, cps[4].area = 100, cps[4].room = 0, cps[4].pos[0] = 3, cps[4].pos[1] = 3;        // room 0: none
    const double here[3] = {0, 0, 0};
    CHECK(PickPoint(cps, 5, 100, here) == 3);
    const double there[3] = {90, 0, 0};
    CHECK(PickPoint(cps, 5, 100, there) == 0);
    CHECK(PickPoint(cps, 5, 200, here) == 2);
    CHECK(PickPoint(cps, 5, 400, here) == -1);
    CHECK(PickPoint(cps, 0, 100, here) == -1);
    Cp z;
    z.id = 1, z.area = 100, z.room = 2;  // position (0, 0): unread
    CHECK(!CpHasRoom(z));
    z.pos[0] = 5;
    CHECK(CpHasRoom(z));
    z.id = 0;
    CHECK(!CpHasRoom(z));
}

WatchIn At(double now, std::uint64_t gs, bool load = false, bool cut = false) {
    WatchIn in;
    in.now = now;
    in.gs_ok = true;
    in.gs = gs;
    in.load = load;
    in.cut = cut;
    return in;
}

void TestWatch() {
    const std::uint64_t room = st::roomrules::kGsPrivateRoom, stay = st::roomrules::kGsStayRoom, cutg = 1ull << 6;
    {
        // the lift-like run: room requested, its cut, the load, setup, then the playable room
        Watch w;
        CHECK(WatchStep(w, At(0, room)) == WatchEv::none);  // not started: nothing
        WatchStart(w, 1000);
        CHECK(WatchStep(w, At(1100, 0)) == WatchEv::none);
        CHECK(WatchStep(w, At(1500, room | cutg, false, true)) == WatchEv::entered);
        CHECK(WatchStep(w, At(12000, room | cutg | kGsLoading, true, true)) == WatchEv::none);
        CHECK(WatchStep(w, At(20000, room | kGsSetup, true)) == WatchEv::none);
        CHECK(WatchStep(w, At(30000, room | stay | cutg, false, true)) == WatchEv::none);  // a room row plays: not yet
        CHECK(WatchStep(w, At(46000, room | stay)) == WatchEv::playable);
        CHECK(!w.on && w.playable_ms == 46000);
        CHECK(WatchStep(w, At(47000, room | stay)) == WatchEv::none);  // once
    }
    {
        // the FastTravel-like stall: black in setup 45 s
        Watch w;
        WatchStart(w, 0);
        CHECK(WatchStep(w, At(500, room | kGsSetup)) == WatchEv::entered);
        CHECK(WatchStep(w, At(500 + kStallBlackMs - 1, room | kGsSetup)) == WatchEv::none);
        CHECK(WatchStep(w, At(500 + kStallBlackMs, room | kGsSetup)) == WatchEv::stall);
        CHECK(!w.on);
    }
    {
        // a black that clears restarts the stall clock
        Watch w;
        WatchStart(w, 0);
        CHECK(WatchStep(w, At(100, room | kGsLoading)) == WatchEv::entered);
        CHECK(WatchStep(w, At(40000, room | kGsLoading)) == WatchEv::none);
        CHECK(WatchStep(w, At(41000, room | cutg, false, true)) == WatchEv::none);
        CHECK(WatchStep(w, At(80000, room | kGsLoading)) == WatchEv::none);
        CHECK(WatchStep(w, At(80000 + kStallBlackMs, room | kGsLoading)) == WatchEv::stall);
    }
    {
        // the room flag and nothing after it (run 20261208-093321): stalled after kNoProgressMs
        Watch w;
        WatchStart(w, 0);
        CHECK(WatchStep(w, At(30, room)) == WatchEv::entered);
        CHECK(WatchStep(w, At(30 + kNoProgressMs - 1, room)) == WatchEv::none);
        CHECK(WatchStep(w, At(30 + kNoProgressMs, room)) == WatchEv::stall);
        // a cutscene counts as progress: then only the black or the cap
        Watch v;
        WatchStart(v, 0);
        CHECK(WatchStep(v, At(30, room)) == WatchEv::entered);
        CHECK(WatchStep(v, At(5000, room | cutg, false, true)) == WatchEv::none);
        CHECK(WatchStep(v, At(60000, room)) == WatchEv::none);
    }
    {
        // no room flag: not taken
        Watch w;
        WatchStart(w, 0);
        CHECK(WatchStep(w, At(kNoStartMs - 1, 0)) == WatchEv::none);
        CHECK(WatchStep(w, At(kNoStartMs, 0)) == WatchEv::not_started);
        CHECK(!w.on);
    }
    {
        // the cap: not playable for kWatchCapMs outside a cutscene; a cutscene keeps it waiting
        Watch w;
        WatchStart(w, 0);
        CHECK(WatchStep(w, At(100, room)) == WatchEv::entered);
        CHECK(WatchStep(w, At(kWatchCapMs, room | cutg, false, true)) == WatchEv::none);
        CHECK(WatchStep(w, At(kWatchCapMs + 1, room)) == WatchEv::stall);
    }
    {
        // the game state unread: nothing decided
        Watch w;
        WatchStart(w, 0);
        WatchIn in = At(kNoStartMs * 3, 0);
        in.gs_ok = false;
        CHECK(WatchStep(w, in) == WatchEv::none);
        CHECK(w.on);
    }
}

void TestReturn() {
    ReturnIn r;
    CHECK(ReturnDecide(r).go == ReturnGo::no);
    r.enabled = true;
    CHECK(ReturnDecide(r).go == ReturnGo::no);
    r.entered = true;
    r.saved = true;
    r.since_entry_ms = 120000;
    r.out_ms = 0;
    r.same_area = true;
    r.dist_m = 400;
    CHECK(ReturnDecide(r).go == ReturnGo::wait);  // in her room
    r.out_ms = kReturnQuietMs - 1;
    CHECK(ReturnDecide(r).go == ReturnGo::wait);
    r.out_ms = kReturnQuietMs;
    CHECK(ReturnDecide(r).go == ReturnGo::go);
    r.clean = "TerminalOperation";
    CHECK(ReturnDecide(r).go == ReturnGo::wait);
    r.clean = nullptr;
    r.same_area = false;
    CHECK(ReturnDecide(r).go == ReturnGo::done);
    r.same_area = true;
    r.dist_m = kReturnMinM;
    CHECK(ReturnDecide(r).go == ReturnGo::done);
    r.dist_m = 400;
    r.saved = false;
    CHECK(ReturnDecide(r).go == ReturnGo::done);
    r.saved = true;
    r.since_entry_ms = kReturnWindowMs + 1;
    CHECK(ReturnDecide(r).go == ReturnGo::done);
}

void TestLinkAndOwner() {
    CHECK(LinkWindowMs(true, true, true) == kRoomLinkWindowMs);
    CHECK(LinkWindowMs(false, true, true) == 0);
    CHECK(LinkWindowMs(true, false, true) == 0);
    CHECK(LinkWindowMs(true, true, false) == 0);
    static_assert(kRoomLinkWindowMs > 30000, "wider than a followed cut's");
    CHECK(OwnerHeld(true, true, true, 0, false));
    CHECK(OwnerHeld(true, true, true, kOwnerHoldMs - 1, false));
    CHECK(!OwnerHeld(true, true, true, kOwnerHoldMs, false));
    CHECK(!OwnerHeld(true, true, true, 10, true));   // played here: his facts go through
    CHECK(!OwnerHeld(true, true, false, 10, false));  // no entry of hers
    CHECK(!OwnerHeld(true, false, true, 10, false));  // not a story room row
    CHECK(!OwnerHeld(false, true, true, 10, false));
    CHECK(!OwnerHeld(true, true, true, -1, false));
}

}  // namespace

int main() {
    TestMode();
    TestEpisode();
    TestPending();
    TestEntry();
    TestPick();
    TestWatch();
    TestReturn();
    TestLinkAndOwner();
    std::printf("room_together_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
