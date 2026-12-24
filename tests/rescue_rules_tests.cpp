// Round 35 S0 (native/mod/rescue_rules.hpp): the fall track, dev_goto's ground check and fall watch, the guest's fall rescue, the
// down timeout and the death guard's verdict. No game.
#include <cmath>
#include <cstdio>
#include <limits>

#include "rescue_rules.hpp"

using namespace st::rescue::rules;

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

const double kNan = std::numeric_limits<double>::quiet_NaN();

void TestFall() {
    FallTrack t;
    CHECK(FallStep(t, 100.0, 0) == 0);  // the first sample
    CHECK(FallStep(t, 100.0, 16) == 0);  // still
    // walking downhill at 2 m/s: never falling
    double z = 100.0, ms = 16;
    for (int i = 0; i < 120; ++i) {
        z -= 2.0 * 0.016, ms += 16;
        CHECK(FallStep(t, z, ms) == 0);
    }
    // a free fall: 10 m/s
    FallTrack f;
    FallStep(f, 50.0, 0);
    double fz = 50.0, fms = 0, len = 0;
    for (int i = 0; i < 100; ++i) fz -= 10.0 * 0.016, fms += 16, len = FallStep(f, fz, fms);
    CHECK(len >= 1590 && len <= 1610);
    CHECK(std::fabs(FallDrop(f) - 16.0) < 0.01);
    // a frame hitch (one still sample) keeps it, a pause longer than kFallGapMs ends it
    const double before = FallStep(f, fz, fms + 16);
    CHECK(before > 0);
    fz -= 0.16, fms += 32;
    CHECK(FallStep(f, fz, fms) > before);
    FallStep(f, fz, fms + 100);
    FallStep(f, fz, fms + 200);
    CHECK(FallStep(f, fz, fms + 300) == 0);
    CHECK(FallDrop(f) == 0);
    // a teleport (a placement 400 m away) restarts the track
    FallTrack g;
    FallStep(g, 145.0, 0);
    CHECK(FallStep(g, 145.0 - 0.2, 16) > 0);
    CHECK(FallStep(g, -255.0, 32) == 0);
    // the same tick twice, NaN
    FallTrack h;
    FallStep(h, 10.0, 0);
    const double a = FallStep(h, 9.8, 16);
    CHECK(a > 0 && FallStep(h, 9.7, 16) == a);
    CHECK(FallStep(h, kNan, 32) == 0 && !h.have);
}

void TestSettleGround() {
    // ground under his feet (a slope: 1 m below, 0.5 m above)
    CHECK(SettleGround(1, 144.0, 145.0, 145.02) == Ground::under);
    CHECK(SettleGround(2, 145.5, 145.0, 145.02) == Ground::under);
    // the run's case: hanging at the placement height (z + 0.5), nothing under him
    CHECK(SettleGround(0, kNan, 145.02, 145.02) == Ground::none);
    // hanging, the ground 60 m below: placed again on it
    CHECK(SettleGround(1, 85.0, 145.02, 145.02) == Ground::below);
    // he moved off the placement height (pushed onto a roof the static ray does not see): settled, noted
    CHECK(SettleGround(0, kNan, 147.3, 145.02) == Ground::unseen);
    CHECK(SettleGround(1, 120.0, 147.3, 145.02) == Ground::unseen);
    // the snap (mode 2): no hang test
    CHECK(SettleGround(0, kNan, 300.0, kNan) == Ground::unseen);
    // the ray not cast
    CHECK(SettleGround(-3, kNan, 145.0, 145.02) == Ground::unchecked);
    CHECK(SettleGround(-1, kNan, 145.0, 145.02) == Ground::unchecked);
    CHECK(SettleGround(1, 140.0, kNan, 145.02) == Ground::unchecked);
    // a hit above him while hanging (inside a ceiling): not "below"
    CHECK(SettleGround(1, 146.5, 145.02, 145.02) == Ground::unseen);
    CHECK(GroundName(Ground::none)[0] == 'n');
    // the start's ground (enemy_look -13)
    CHECK(StartGround(1, 143.9, 144.52));
    CHECK(StartGround(1, 160.0, 144.52));
    CHECK(!StartGround(1, 170.0, 144.52));
    CHECK(StartGround(1, -50.0, 144.52));
    CHECK(!StartGround(1, -60.0, 144.52));
    CHECK(!StartGround(0, 143.9, 144.52) && !StartGround(-3, 143.9, 144.52) && !StartGround(1, kNan, 144.52));
}

void TestGotoWatch() {
    CHECK(GotoWatchStep(1000, 0, 0, 2000) == Watch::watching);
    CHECK(GotoWatchStep(1000, 900, 9.0, 2000) == Watch::watching);   // not long enough
    CHECK(GotoWatchStep(1000, 1200, 5.0, 2000) == Watch::watching);  // not far enough
    CHECK(GotoWatchStep(1000, 1200, 9.0, 2000) == Watch::falling);
    CHECK(GotoWatchStep(1000, 0, 0, 1000 + kGotoWatchMs) == Watch::done);
    // a fall that began inside the window is followed past it
    CHECK(GotoWatchStep(1000, 500, 3.0, 1000 + kGotoWatchMs + 100) == Watch::watching);
    CHECK(GotoWatchStep(1000, 1500, 12.0, 1000 + kGotoWatchMs + 600) == Watch::falling);
}

void TestRescue() {
    RescueIn in;
    in.on = true, in.in_section = true, in.z = 100, in.now = 50000;
    in.fall_ms = 3000;
    CHECK(RescueDecide(in) == Rescue::to_safe);  // no host pose: the game's safe position
    in.host_ok = true, in.host_z = 145;
    CHECK(RescueDecide(in) == Rescue::to_host);
    in.host_riding = true;
    CHECK(RescueDecide(in) == Rescue::to_safe);
    in.host_riding = false;
    // a short fall: only far below the host or over no ground
    in.fall_ms = 1000, in.z = 130;
    CHECK(RescueDecide(in) == Rescue::none);
    in.z = 110;
    CHECK(RescueDecide(in) == Rescue::to_host);
    in.z = 130, in.no_ground = true;
    CHECK(RescueDecide(in) == Rescue::to_host);
    in.fall_ms = 500;
    CHECK(RescueDecide(in) == Rescue::none);
    in.fall_ms = 3000, in.no_ground = false;
    // never: off, outside a section, riding, not falling, within the gap
    RescueIn o = in;
    o.on = false;
    CHECK(RescueDecide(o) == Rescue::none);
    o = in, o.in_section = false;
    CHECK(RescueDecide(o) == Rescue::none);
    o = in, o.riding = true;
    CHECK(RescueDecide(o) == Rescue::none);
    o = in, o.fall_ms = 0;
    CHECK(RescueDecide(o) == Rescue::none);
    o = in, o.last_ms = in.now - 4000;
    CHECK(RescueDecide(o) == Rescue::none);
    o.last_ms = in.now - kRescueGapMs;
    CHECK(RescueDecide(o) == Rescue::to_host);
    // review fix: a refused try waits kRescueRetryMs; refused to the host kHostRefusalsMax times: the safe position
    o = in, o.refused_ms = in.now - 100;
    CHECK(RescueDecide(o) == Rescue::none);
    o.refused_ms = in.now - kRescueRetryMs;
    CHECK(RescueDecide(o) == Rescue::to_host);
    o.host_refusals = kHostRefusalsMax - 1;
    CHECK(RescueDecide(o) == Rescue::to_host);
    o.host_refusals = kHostRefusalsMax;
    CHECK(RescueDecide(o) == Rescue::to_safe);
    o.host_ok = false;
    CHECK(RescueDecide(o) == Rescue::to_safe);
}

void TestDown() {
    DownTrack t;
    DownIn in;
    in.on = true, in.in_section = true, in.down = true, in.now = 1000;
    CHECK(DownStep(t, in) == DownAct::none && t.since == 1000);
    in.now = 1000 + kDownForceMs - 1;
    CHECK(DownStep(t, in) == DownAct::none);
    in.now = 1000 + kDownForceMs;
    CHECK(DownStep(t, in) == DownAct::wait_host);  // the host in her section: nothing to follow
    in.follow_due = true;
    CHECK(DownStep(t, in) == DownAct::follow && t.forces == 1);
    in.now += 1000;
    CHECK(DownStep(t, in) == DownAct::none);  // the retry gap
    in.now += kDownRetryMs;
    CHECK(DownStep(t, in) == DownAct::follow && t.forces == 2);
    in.follow_busy = true;
    in.now += kDownRetryMs;
    CHECK(DownStep(t, in) == DownAct::none);  // her area change runs
    in.save_here = true;
    CHECK(DownStep(t, in) == DownAct::load_save);  // a save of the host's: loaded (even while a follow runs it waits at its own gate)
    CHECK(DownFor(t, in.now) == in.now - 1000);
    // up again: the track resets; outside a section or off: never
    in.down = false;
    CHECK(DownStep(t, in) == DownAct::none && t.since < 0);
    CHECK(t.forces == 0 && t.last_force < 0);  // review fix: a new down episode starts its tries and retry gap afresh
    CHECK(DownFor(t, in.now) == 0);
    {
        // down again soon after a forced follow: the first force of the new episode is not delayed by the old one's gap
        DownTrack e;
        DownIn d;
        d.on = true, d.in_section = true, d.down = true, d.follow_due = true, d.now = 0;
        DownStep(e, d);
        d.now = kDownForceMs;
        CHECK(DownStep(e, d) == DownAct::follow && e.forces == 1);
        d.down = false, d.now += 1000;
        DownStep(e, d);
        d.down = true;
        DownStep(e, d);
        d.now += kDownForceMs;
        CHECK(DownStep(e, d) == DownAct::follow && e.forces == 1);
    }
    DownTrack u;
    DownIn o = in;
    o.down = true, o.in_section = false, o.now = 1e6;
    CHECK(DownStep(u, o) == DownAct::none && u.since < 0);
    o.in_section = true, o.on = false;
    CHECK(DownStep(u, o) == DownAct::none && u.since < 0);
    // the coop gate's override: only the Seam
    CHECK(StoryLoadWhileDown(true, "KnotSpace", nullptr));
    CHECK(!StoryLoadWhileDown(false, "KnotSpace", nullptr));
    CHECK(!StoryLoadWhileDown(true, "KnotSpaceX", nullptr) && !StoryLoadWhileDown(true, "Knot", nullptr));
    CHECK(!StoryLoadWhileDown(true, "Cutscene", nullptr) && !StoryLoadWhileDown(true, "Loading", nullptr) &&
          !StoryLoadWhileDown(true, "GameOver", nullptr));
    CHECK(!StoryLoadWhileDown(true, nullptr, nullptr));
    // review fix: the Seam reported first while an area change, a load or a setup also runs: held
    CHECK(!StoryLoadWhileDown(true, "KnotSpace", "AreaChanging") && !StoryLoadWhileDown(true, "KnotSpace", "Loading") &&
          !StoryLoadWhileDown(true, "KnotSpace", "Setup"));
}

// Round 38 (G31): the guest down in the open world: after kDownOpenMs a save of the host's loads; with none she asks for his
// newest save from kDownRequestMs, again every kDownRequestRetryMs; a section keeps its own 20 s rule.
void TestDownOpen() {
    DownTrack t;
    DownIn in;
    in.on = true, in.open = true, in.down = true, in.now = 0;
    CHECK(DownForceAfter(true) == kDownOpenMs && DownForceAfter(false) == kDownForceMs);
    CHECK(DownStep(t, in) == DownAct::none && t.since == 0);
    in.now = kDownOpenMs - 1;
    CHECK(DownStep(t, in) == DownAct::none);
    in.now = kDownOpenMs;
    CHECK(DownStep(t, in) == DownAct::none);  // before kDownRequestMs: a host story save arriving soon wins
    in.save_here = true;
    CHECK(DownStep(t, in) == DownAct::load_save);  // a save here: loaded at once
    in.save_here = false;
    in.now = kDownRequestMs;
    in.follow_busy = true;
    CHECK(DownStep(t, in) == DownAct::none);  // a load/area change of hers runs
    in.follow_busy = false;
    in.follow_due = true;  // never a forced follow in the open world
    CHECK(DownStep(t, in) == DownAct::request && t.requests == 1 && t.forces == 0);
    in.now += 1000;
    CHECK(DownStep(t, in) == DownAct::none);  // the retry gap
    in.now = kDownRequestMs + kDownRequestRetryMs;
    CHECK(DownStep(t, in) == DownAct::request && t.requests == 2);
    in.save_here = true;
    CHECK(DownStep(t, in) == DownAct::load_save);
    // up again: a new episode asks afresh
    in.down = false, in.save_here = false;
    CHECK(DownStep(t, in) == DownAct::none && t.since < 0 && t.requests == 0 && t.last_request < 0);
    in.down = true;
    const double t0 = in.now;
    DownStep(t, in);
    in.now = t0 + kDownRequestMs;
    CHECK(DownStep(t, in) == DownAct::request && t.requests == 1);
    // a section wins over the open flag (the section's 20 s rule, no request)
    DownTrack s;
    DownIn d;
    d.on = true, d.open = true, d.in_section = true, d.down = true, d.now = 0;
    DownStep(s, d);
    d.now = kDownRequestMs;
    CHECK(DownStep(s, d) == DownAct::none);
    d.now = kDownForceMs;
    CHECK(DownStep(s, d) == DownAct::wait_host && s.requests == 0);
    // off, or neither open nor a section: never
    DownTrack u;
    DownIn o;
    o.on = false, o.open = true, o.down = true, o.now = 1e6;
    CHECK(DownStep(u, o) == DownAct::none && u.since < 0);
    o.on = true, o.open = false;
    CHECK(DownStep(u, o) == DownAct::none && u.since < 0);
}

// Round 24 (r24): the story's own Seam (the Prologue's end; run 20261224-092616: the ask 6 s into it brought the scene's checkpoint).
void TestDownStorySeam() {
    const auto run = [](bool after_cut, double host_from_ms, double until_ms) {  // the time of the first ask (-1 none)
        DownTrack t;
        DownIn in;
        in.on = in.open = in.down = true;
        for (double ms = 0; ms <= until_ms; ms += 100) {
            in.now = 1000 + ms;
            in.after_cut = after_cut && ms <= kStorySeamCutMs;
            in.host_too = host_from_ms >= 0 && ms >= host_from_ms;
            if (DownStep(t, in) == DownAct::request) return ms;
        }
        return -1.0;
    };
    CHECK(run(true, 0, 90000) < 0);                      // her Seam ends by itself after about 70 s: never asked
    CHECK(run(true, 4000, 90000) < 0);                   // he gets there a little later
    CHECK(run(true, 0, 200000) == kDownStoryMs);         // still down: then as any other
    CHECK(run(false, 0, 90000) == kDownRequestMs);       // both down, no shared cutscene: a death
    CHECK(run(true, -1, 90000) == kDownRequestMs);       // she alone
    CHECK(run(true, kDownRequestMs, 90000) == kDownRequestMs);   // he only later: asked already
    // a cutscene that comes later in the same down never makes it the story's; a story save of his still loads; up starts over
    DownTrack t;
    DownIn in;
    in.on = in.open = in.down = in.host_too = true;
    DownStep(t, in);
    in.after_cut = true, in.now = 1000;
    DownStep(t, in);
    CHECK(!t.story);
    in.down = false;
    DownStep(t, in);
    in.down = true, in.now = 2000;
    DownStep(t, in);
    CHECK(t.story);
    in.save_here = true, in.now = 2000 + kDownOpenMs;
    CHECK(DownStep(t, in) == DownAct::load_save);
    in.down = false;
    DownStep(t, in);
    CHECK(!t.story && !t.after_cut);
    // a section keeps its own rule
    DownTrack s;
    in.down = in.in_section = true, in.save_here = false, in.now = 0;
    DownStep(s, in);
    CHECK(!s.story);
    in.now = kDownForceMs;
    CHECK(DownStep(s, in) == DownAct::wait_host);
}

void TestDeathGuard() {
    CHECK(DeathGuardBlocks(1000.0f, 0.0f));      // the fatal fall: 1000 -> 0 in one write
    CHECK(DeathGuardBlocks(1000.0f, 0.5f));
    CHECK(DeathGuardBlocks(0.8f, 0.2f));
    CHECK(DeathGuardBlocks(1000.0f, std::numeric_limits<float>::quiet_NaN()));
    CHECK(DeathGuardBlocks(1000.0f, -std::numeric_limits<float>::infinity()));
    CHECK(!DeathGuardBlocks(1000.0f, 400.0f));   // a hit that does not kill
    CHECK(!DeathGuardBlocks(1000.0f, 1.0f));
    CHECK(!DeathGuardBlocks(0.5f, 0.8f));        // a heal from below the floor
    CHECK(!DeathGuardBlocks(0.5f, 0.5f));
}
}  // namespace

int main() {
    TestFall();
    TestSettleGround();
    TestGotoWatch();
    TestRescue();
    TestDown();
    TestDownOpen();
    TestDownStorySeam();
    TestDeathGuard();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
