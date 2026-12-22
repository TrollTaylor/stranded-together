// Round 17 (R3): the mod's own cost line, the actor index's numbers and the alone gates, the pure part (native/mod/perf_rules.hpp).
#include <cstdio>
#include <cstring>
#include <regex>
#include <string>

#include "perf_rules.hpp"

using namespace st::perfrules;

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

void TestWindow() {
    Window w;
    CHECK(!w.Due(1e9));  // no tick yet
    w.Reset(1000);
    CHECK(!w.Due(1000 + kWindowMs - 1));
    CHECK(w.Due(1000 + kWindowMs));
    w.AddTick(500);    // 0.5 ms
    w.AddTick(2500);   // over 2
    w.AddTick(4500);   // over 2, 4
    w.AddTick(9000);   // over 2, 4, 8
    w.AddTick(-1);     // ignored
    CHECK(w.ticks == 4);
    CHECK(w.over[0] == 3 && w.over[1] == 2 && w.over[2] == 1);
    CHECK(w.tick_max_us == 9000);
    CHECK(w.TickMeanMs() > 4.12 && w.TickMeanMs() < 4.13);
    w.AddFrame(16.7);
    w.AddFrame(21);
    w.AddFrame(40);
    w.AddFrame(0);       // not a frame
    w.AddFrame(20000);   // a load, not a frame
    CHECK(w.frames == 3);
    CHECK(w.fover[0] == 2 && w.fover[1] == 1);
    CHECK(w.frame_max_ms == 40);
    w.Reset(5);
    CHECK(w.ticks == 0 && w.over[2] == 0 && w.frames == 0 && w.start_ms == 5);
}

void TestSpread() {
    Window w;
    CHECK(w.tick_spread.At(0.5, kTickBinMs) == 0);
    for (int i = 0; i < 98; ++i) w.AddTick(440), w.AddFrame(16.6);
    w.AddTick(2010), w.AddTick(90000), w.AddFrame(33.4), w.AddFrame(900);
    char out[200];
    FormatSpread(w, out, sizeof(out));
    CHECK(std::string(out) == "mod tick p50 0.5 p95 0.5 p99 2.1 ms; frame p50 17.0 p95 17.0 p99 33.5 ms (100 frames)");
    CHECK(w.tick_spread.At(1, kTickBinMs) > 25.5);  // the last bin
    w.Reset(1);
    CHECK(w.tick_spread.At(0.5, kTickBinMs) == 0);
}

void TestModule() {
    Module m;
    m.name = "etarget::Tick";
    m.Add(100);
    m.Add(9000);
    m.Add(2001);
    CHECK(m.calls == 3 && m.slow == 2);
    CHECK(m.max_us == 9000);
    CHECK(m.MeanUs() > 3700 && m.MeanUs() < 3701);
    m.Reset();
    CHECK(m.calls == 0 && m.slow == 0 && m.max_us == 0);
}

void TestFormat() {
    Window w;
    w.Reset(0);
    for (int i = 0; i < 100; ++i) w.AddTick(300);
    w.AddTick(9000);
    w.AddTick(8500);
    for (int i = 0; i < 100; ++i) w.AddFrame(16.7);
    w.AddFrame(35);
    Module mods[4];
    mods[0].name = "esync::Tick", mods[1].name = "etarget::Tick", mods[2].name = "gear::Tick", mods[3].name = "bosssync::Tick";
    mods[0].Add(50);
    mods[1].Add(9000), mods[1].Add(100);
    mods[2].Add(700);
    mods[3].Add(4600);
    char out[1400];
    const int n = FormatWindow(w, mods, 4, true, out, sizeof(out));
    CHECK(n > 0 && static_cast<std::size_t>(n) < sizeof(out));
    const std::string s(out);
    // the scenarios' regexes read one count each
    CHECK(std::regex_search(s, std::regex("over 8 ms: [0-2];")));
    CHECK(std::regex_search(s, std::regex("ticks over 2 ms: 2, over 4 ms: 2, over 8 ms: 2;")));
    CHECK(std::regex_search(s, std::regex("frames over 20 ms: 1, over 33 ms: 1 ")));
    // the slow ones, the largest max first; a module with no slow call not named
    const std::size_t a = s.find("etarget::Tick (1 calls over 2 ms"), b = s.find("bosssync::Tick (1 calls over 2 ms");
    CHECK(a != std::string::npos && b != std::string::npos && a < b);
    CHECK(s.find("esync::Tick") == std::string::npos && s.find("gear::Tick") == std::string::npos);
    CHECK(s.find("max 9.0 ms") != std::string::npos);
    // none slow
    Module quiet[1];
    quiet[0].name = "scene::Tick", quiet[0].Add(30);
    FormatWindow(w, quiet, 1, true, out, sizeof(out));
    CHECK(std::strstr(out, "slow modules: none") != nullptr);
    // timers off
    FormatWindow(w, mods, 4, false, out, sizeof(out));
    CHECK(std::strstr(out, "slow modules: not timed") != nullptr && std::strstr(out, "etarget") == nullptr);
    // at most kSlowListed named
    Module many[10];
    const char* names[10] = {"a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "a8", "a9"};
    for (int i = 0; i < 10; ++i) many[i].name = names[i], many[i].Add(3000 + 100 * i);
    FormatWindow(w, many, 10, true, out, sizeof(out));
    const std::string m(out);
    CHECK(m.find("a9 (") != std::string::npos && m.find("a4 (") != std::string::npos && m.find("a3 (") == std::string::npos);
    CHECK(m.find("a9 (") < m.find("a8 ("));
    // a small buffer never overflows
    char tiny[40];
    FormatWindow(w, many, 10, true, tiny, sizeof(tiny));
    CHECK(std::strlen(tiny) < sizeof(tiny));
}

void TestTimers() {
    CHECK(ModuleTimersOn(0.02));
    CHECK(ModuleTimersOn(0.5));
    CHECK(!ModuleTimersOn(0.51));  // a hypervisor's timer: the per-module timers off
    CHECK(!ModuleTimersOn(-1));
}

void TestIndex() {
    // 12,150 actors over 500 ms at 60 fps: about 406 header reads a frame
    CHECK(IndexBudget(12150, 16.7, 500) == 406);
    // alone (2 s): 102 at 60 fps -> the minimum 128
    CHECK(IndexBudget(12150, 16.7, 2000) == kIndexMinReads);
    // a hitch never asks for a whole pass: dt clamped to 50 ms
    CHECK(IndexBudget(12150, 5000, 500) == 1215);
    // a fast frame clamped to 4 ms
    CHECK(IndexBudget(12150, 1, 500) == 128);
    CHECK(IndexBudget(100000, 50, 500) == kIndexMaxReads);
    CHECK(IndexBudget(0, 16.7, 500) == kIndexMinReads);  // the first pass
    CHECK(IndexBudget(12150, 16.7, 0) == kIndexMaxReads);
    CHECK(IndexPeriodMs(true) == 500 && IndexPeriodMs(false) == 2000);
    // the age: the period, the overrun, 500 ms; the game-call consumers at most 1 s with a partner
    CHECK(IndexMaxAgeMs(2000, 0) == 2500);
    CHECK(IndexMaxAgeMs(500, 300) == 1300);
    CHECK(IndexMaxAgeMs(500, -5) == 1000);
    CHECK(IndexCallAgeMs(1300, true) == 1000);
    CHECK(IndexCallAgeMs(900, true) == 900);
    CHECK(IndexCallAgeMs(2500, false) == 2500);
    // restart only when the registry or its group array moved
    CHECK(!IndexRestart(0x1000, 0x1000, 0x2000, 0x2000));
    CHECK(IndexRestart(0x1000, 0x1100, 0x2000, 0x2000));
    CHECK(IndexRestart(0x1000, 0x1000, 0x2000, 0x2100));
    // a group that grew mid-visit: on from the same slot, clamped
    CHECK(IndexContinueSlot(300, 1024) == 300);
    CHECK(IndexContinueSlot(300, 200) == 200);
    CHECK(IndexContinueSlot(-3, 200) == 0);
    CHECK(IndexContinueSlot(5, -1) == 0);
    CHECK(GroupCountOk(1) && GroupCountOk(8192) && !GroupCountOk(0) && !GroupCountOk(8193));
    CHECK(GroupsOk(1) && GroupsOk(512) && !GroupsOk(0) && !GroupsOk(513));
    // round 17 review (finding 5): one missed pass keeps a registered MULE the manager still lists; two in a row, or gone from the
    // manager, drop it
    static_assert(kIndexMissGrace == 1);
    CHECK(IndexMissKeeps(true, 0) && !IndexMissKeeps(true, 1) && !IndexMissKeeps(false, 0) && !IndexMissKeeps(false, 1));
}

void TestAlone() {
    // the MULE table registers only with a partner (perf_alone=1); 0: always
    CHECK(!RegisterWanted(true, false));
    CHECK(RegisterWanted(true, true));
    CHECK(RegisterWanted(false, false));
    // retired after 5 s alone with a table
    CHECK(!RetireTable(true, false, 1000, 5999, true));
    CHECK(RetireTable(true, false, 1000, 6000, true));
    CHECK(!RetireTable(true, true, 1000, 60000, true));
    CHECK(!RetireTable(true, false, 1000, 60000, false));
    CHECK(!RetireTable(false, false, 1000, 60000, true));
    CHECK(!RetireTable(true, false, -1, 60000, true));
    // the gear read: 1 s with no partner and no self view
    CHECK(GearReadSlow(true, false, false));
    CHECK(!GearReadSlow(true, true, false));
    CHECK(!GearReadSlow(true, false, true));
    CHECK(!GearReadSlow(false, false, false));
    CHECK(GearReadEveryMs(true) == 1000 && GearReadEveryMs(false) == 100);
    // the carriers' full walk: 10 s always; 2 s with no carts known (10 s without a fresh index, perf_alone=1)
    CHECK(CartFullWalkDue(10000, true, false, true));
    CHECK(!CartFullWalkDue(9999, true, true, true));
    CHECK(CartFullWalkDue(2000, false, true, true));     // the index: the 2 s cadence kept
    CHECK(!CartFullWalkDue(2000, false, false, true));   // no index: 10 s
    CHECK(CartFullWalkDue(10000, false, false, true));
    CHECK(CartFullWalkDue(2000, false, false, false));   // perf_alone=0: v1.0.12
    CHECK(!CartFullWalkDue(1999, false, true, false));
}
}  // namespace

int main() {
    TestWindow();
    TestSpread();
    TestModule();
    TestFormat();
    TestTimers();
    TestIndex();
    TestAlone();
    std::printf("perf_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
