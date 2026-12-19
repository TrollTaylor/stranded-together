// The partner's presence, the pure part (native/mod/presence_rules.hpp; round 48 M14 G121 / G122 / G129). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "pose_wire.hpp"
#include "presence_rules.hpp"

using namespace st;
using namespace st::presence;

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

void TestActivityWire() {
    using wire::Activity;
    // the dominance order: system pause, pause menu, the cuff map, a terminal, the cargo menu, photo mode, the weapon selector, radio
    CHECK(wire::ActivityOf(0, 0, false) == Activity::none);
    CHECK(wire::ActivityOf(1ull << 28, 0, true) == Activity::photo);  // photo mode holds SystemPause (run 20261206-144444)
    CHECK(wire::ActivityOf(1ull << 28, 1ull << 2, false) == Activity::system_pause);
    CHECK(wire::ActivityOf(1ull << 2, 1ull << 5, false) == Activity::pause_menu);
    CHECK(wire::ActivityOf(0, 1ull << 5, false) == Activity::map);  // requested counts
    CHECK(wire::ActivityOf(1ull << 0, 1ull << 4, false) == Activity::terminal);
    CHECK(wire::ActivityOf(1ull << 1, 0, false) == Activity::terminal);  // TerminalOperationSimple
    CHECK(wire::ActivityOf(1ull << 4, 0, false) == Activity::cargo);
    CHECK(wire::ActivityOf(1ull << 7, 0, true) == Activity::photo);
    CHECK(wire::ActivityOf(1ull << 7, 1ull << 27, false) == Activity::weapon);
    CHECK(wire::ActivityOf(1ull << 27, 0, false) == Activity::radio);
    CHECK(wire::ActivityOf(1ull << 6, 0, false) == Activity::none);  // a cutscene is the hidden poses' business
    // the bits: 8..11, beside the older flags, which they never touch
    const std::uint32_t f = wire::kPoseValid | wire::kPoseStopped | wire::kPoseInVehicle;
    for (unsigned a = 0; a < wire::kActivityCount; ++a) {
        const std::uint32_t g = wire::WithActivity(f, static_cast<Activity>(a));
        CHECK((g & ~wire::kPoseActivityMask) == f);
        CHECK(wire::PoseActivity(g) == static_cast<Activity>(a));
        CHECK(std::strlen(wire::ActivityName(static_cast<Activity>(a))) > 0);
    }
    CHECK(wire::PoseActivity(wire::WithActivity(f, Activity::map) | 0) == Activity::map);
    CHECK(wire::PoseActivity(0xFu << 8) == Activity::none);  // a later build's code reads as playing
    CHECK(wire::PoseActivity(f) == Activity::none);          // an older sender: no code
    static_assert((wire::kPoseActivityMask & (wire::kPoseValid | wire::kPoseInVehicle | wire::kPosePassenger | wire::kPoseHidden |
                                              wire::kPoseAsleep | wire::kPoseRoom | wire::kPoseStopped)) == 0,
                  "the activity bits are free");
    CHECK(wire::WithActivity(wire::WithActivity(f, Activity::photo), Activity::none) == f);
}

void TestTagGates() {
    CHECK(TagHideWhy(0, false) == nullptr);
    CHECK(TagHideWhy(0, true) != nullptr && std::strcmp(TagHideWhy(0, true), "photo mode") == 0);
    CHECK(std::strcmp(TagHideWhy(1ull << 7, false), "the weapon selector") == 0);
    CHECK(TagHideWhy(1ull << 44, false) != nullptr);
    CHECK(TagHideWhy(1ull << 45, false) != nullptr);
    CHECK(TagHideWhy((1ull << 6) | (1ull << 2) | (1ull << 31), false) == nullptr);  // the stopping mask's own business, and Night
}

// GitHub issue #1 (host side): no body instead of the hologram while a known partner's game is in a system pause (a load)
void TestNoBodyWhileLoading() {
    using wire::Activity;
    ActivityWatch w;
    CHECK(!NoBodyWhileLoading(w, 0, true));  // playing
    OnActivity(w, Activity::system_pause, 133531);
    CHECK(NoBodyWhileLoading(w, 133600, true));
    CHECK(!NoBodyWhileLoading(w, 133600, false));  // her character not known yet: the hologram as before
    CHECK(NoBodyWhileLoading(w, 133531 + wire::kStopFreshMs, true));
    CHECK(!NoBodyWhileLoading(w, 133531 + wire::kStopFreshMs + 1, true));  // no pose with it for 1.5 s: aged out
    OnActivity(w, Activity::system_pause, 140000);
    CHECK(NoBodyWhileLoading(w, 140100, true));
    OnActivity(w, Activity::none, 155297);  // playing again
    CHECK(!NoBodyWhileLoading(w, 155300, true));
    OnActivity(w, Activity::pause_menu, 160000);  // the pause menu: she stands still, her body stays (no gliding)
    CHECK(!NoBodyWhileLoading(w, 160100, true));
    OnActivity(w, Activity::map, 161000);
    CHECK(!NoBodyWhileLoading(w, 161100, true));
}

void TestActivityWatch() {
    using wire::Activity;
    ActivityWatch w;
    CHECK(OnActivity(w, Activity::none, 100) == ActEv::none);
    CHECK(OnActivity(w, Activity::map, 200) == ActEv::changed);
    CHECK(w.changes == 1 && w.shown == Activity::map);
    CHECK(OnActivity(w, Activity::map, 600) == ActEv::none);
    // fresh for kStopFreshMs after the last pose with it
    CHECK(ActivityTick(w, 600 + wire::kStopFreshMs - 1, false) == ActEv::none);
    CHECK(ActivityTick(w, 600 + wire::kStopFreshMs + 1, false) == ActEv::changed);
    CHECK(w.shown == Activity::none && w.changes == 2);
    // the notice: once, after 30 s of one activity, only when on
    Reset(w);
    double t = 1000;
    OnActivity(w, Activity::terminal, t);
    unsigned notices = 0;
    for (; t < 1000 + kActivityNoticeMs + 5000; t += 500) {
        OnActivity(w, Activity::terminal, t);
        if (ActivityTick(w, t, true) == ActEv::notice) ++notices;
    }
    CHECK(notices == 1 && w.notices == 1);
    // off: never
    Reset(w);
    t = 1000;
    OnActivity(w, Activity::pause_menu, t);
    for (; t < 1000 + 2 * kActivityNoticeMs; t += 500) {
        OnActivity(w, Activity::pause_menu, t);
        CHECK(ActivityTick(w, t, false) == ActEv::none);
    }
    // the weapon selector and a radio call never get a notice
    for (const Activity a : {Activity::weapon, Activity::radio}) {
        Reset(w);
        t = 0;
        OnActivity(w, a, 1);
        bool any = false;
        for (t = 1; t < 2 * kActivityNoticeMs; t += 500) {
            OnActivity(w, a, t);
            any |= ActivityTick(w, t, true) == ActEv::notice;
        }
        CHECK(!any);
    }
    // a change restarts the clock and the notice
    Reset(w);
    OnActivity(w, Activity::map, 0);
    OnActivity(w, Activity::cargo, kActivityNoticeMs - 100);
    CHECK(ActivityTick(w, kActivityNoticeMs + 50, true) == ActEv::none);
    // the text: the name, or "Your partner"
    char line[96];
    ActivityNoticeText("Bob", Activity::map, line, sizeof(line), loc::kEnglish);
    CHECK(std::strcmp(line, "Bob is in the map") == 0);
    ActivityNoticeText("", Activity::terminal, line, sizeof(line), loc::kEnglish);
    CHECK(std::strcmp(line, "Your partner is at a terminal") == 0);
    ActivityNoticeText("Bob", Activity::photo, line, sizeof(line), loc::kFrench);  // no French table: English
    CHECK(std::strcmp(line, "Bob is in photo mode") == 0);
    ActivityNoticeText("Bob", Activity::map, line, sizeof(line), loc::kJapanese);
    CHECK(std::strncmp(line, "Bob", 3) == 0 && std::strcmp(line, "Bob is in the map") != 0);
    ActivityNoticeText("Bob", Activity::map, line, 4, loc::kEnglish);  // cut, terminated
    CHECK(std::strlen(line) == 3);
}

void TestLiftHold() {
    LiftHold h;
    CHECK(LiftStep(h, 0, true, 0, 0, 0) == LiftEnd::none);  // off: nothing
    LiftStart(h, 1000);
    CHECK(h.on && h.holds == 1);
    // rising 1 m/s for 6 s: held throughout
    double t = 1000;
    LiftEnd e = LiftEnd::none;
    for (; t <= 7000 && e == LiftEnd::none; t += 100) e = LiftStep(h, t, true, 10, 20, -10 + (t - 1000) / 1000.0);
    CHECK(e == LiftEnd::none && h.on);
    CHECK(h.risen_m > 5.5 && h.risen_m < 6.5);
    // then still: ends kLiftStillMs later
    const double stop = t;
    for (; e == LiftEnd::none && t < stop + 2000; t += 100) e = LiftStep(h, t, true, 10, 20, -4);
    CHECK(e == LiftEnd::still && !h.on);
    CHECK(t - stop >= kLiftStillMs - 100 && t - stop <= kLiftStillMs + 200);
    // walking off ends it at once
    LiftStart(h, 0);
    LiftStep(h, 0, true, 0, 0, 0);
    LiftStep(h, 100, true, 0, 0, 0.2);
    CHECK(LiftStep(h, 200, true, 2.0, 0, 0.4) == LiftEnd::moved);
    // a hold that starts still: ends after kLiftStillMs
    LiftStart(h, 0);
    e = LiftEnd::none;
    for (t = 0; e == LiftEnd::none && t < 5000; t += 50) e = LiftStep(h, t, true, 0, 0, 0);
    CHECK(e == LiftEnd::still && t <= kLiftStillMs + 100);
    // no positions: the still timer (nothing rises) ends it, never runs forever
    LiftStart(h, 0);
    e = LiftEnd::none;
    for (t = 0; e == LiftEnd::none && t < 20000; t += 100) e = LiftStep(h, t, false, 0, 0, 0);
    CHECK(e == LiftEnd::still);
    // rising forever: the 15 s limit
    LiftStart(h, 0);
    e = LiftEnd::none;
    for (t = 0; e == LiftEnd::none && t < 30000; t += 100) e = LiftStep(h, t, true, 0, 0, t / 1000.0);
    CHECK(e == LiftEnd::max && t >= kLiftMaxMs && t <= kLiftMaxMs + 200);
    CHECK(h.holds == 5);
    CHECK(std::strcmp(LiftEndName(LiftEnd::still), "-") != 0);
}

void TestDoubles() {
    char c[8];
    CHECK(StoryCode("ds/entities/cinematics/demo_fgl_new", c) && std::strcmp(c, "fgl") == 0);
    CHECK(StoryCode("ds/entities/cinematics/demo_fgl_body_suiti", c) && std::strcmp(c, "fgl") == 0);
    CHECK(StoryCode("ds/entities/cinematics/demo_dhm_body_new", c) && std::strcmp(c, "dhm") == 0);
    CHECK(StoryCode("ds/entities/cinematics/demo_fth_father_new02", c) && std::strcmp(c, "fth") == 0);
    CHECK(StoryCode("ds/entities/cinematics/demo_hgs_body_def_new", c) && std::strcmp(c, "hgs") == 0);
    CHECK(!StoryCode("ds/entities/cinematics/demo_sam_clean", c) && c[0] == 0);
    CHECK(!StoryCode("ds/entities/cinematics/demo_sam_body_suitmule_demo_new", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_bdv_body_suits", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_bgs_body_def_v01", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_bme_body_def", c));
    // section 48: the apv / part prefixes skipped, the crowds not story NPCs
    CHECK(StoryCode("ds/entities/cinematics/demo_apv_fth_body_fbk_v00", c) && std::strcmp(c, "fth") == 0);
    CHECK(StoryCode("ds/entities/cinematics/demo_apv_aml_body_def_v01_wet", c) && std::strcmp(c, "aml") == 0);
    CHECK(!StoryCode("ds/entities/cinematics/demo_part_spl_body_def_v00", c) && c[0] == 0);
    CHECK(!StoryCode("ds/entities/cinematics/demo_part_apv_spl_body_def_v01", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_part_sam_body_private_tar_demo_new", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_apv_wwo_body_def_tar_v01", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_bgm_body_captain_new", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_mut_body_def", c));
    CHECK(!StoryCode("ds/entities/cinematics/demo_apv_ppf_body_def_v00", c));
    CHECK(StoryCode("ds/entities/cinematics/demo_bgt_body_fbk", c) && std::strcmp(c, "bgt") == 0);
    CHECK(!StoryCode("demo_apv", c));  // the prefix alone: too short a code
    CHECK(!StoryCode("ds/entities/characters/fragile", c));
    CHECK(!StoryCode(nullptr, c));
    CHECK(!StoryCode("demo_ab", c));  // too short
    CHECK(StoryCode("demo_ABCDEFGHIJ", c) && std::strlen(c) == 7);  // cut to the buffer
    CHECK(LocationMatches("ds/entities/cinematics/demo_fgl_body_suiti", "fgl"));
    CHECK(LocationMatches("ds/characters/fgl/holo_fgl", "fgl"));
    CHECK(LocationMatches("DS/Characters/FGL.core", "fgl"));
    CHECK(!LocationMatches("ds/characters/fglx/holo", "fgl"));
    CHECK(!LocationMatches("ds/characters/afgl/holo", "fgl"));
    CHECK(!LocationMatches("", "fgl"));
    CHECK(!LocationMatches("ds/fgl", ""));
    CHECK(!LocationMatches(nullptr, "fgl"));
    CHECK(LocationMatches("a\\fgl\\b", "fgl"));
    // the guard: on within 30 m, held within 40 m, off after 5 s with none within 40 m
    DoubleGuard g;
    CHECK(!DoubleStep(g, 0, -1) && !g.on);
    CHECK(!DoubleStep(g, 1000, 35) && !g.on);  // 35 m: not near enough to start
    CHECK(DoubleStep(g, 2000, 25) && g.on && g.entries == 1);
    CHECK(!DoubleStep(g, 3000, 38) && g.on);  // within 40 m: held
    CHECK(!DoubleStep(g, 4000, -1) && g.on);  // gone: the clear clock starts
    CHECK(!DoubleStep(g, 8000, 45) && g.on);  // 4 s
    CHECK(!DoubleStep(g, 8500, 39) && g.on);  // back within 40: the clock resets
    CHECK(!DoubleStep(g, 9000, -1) && g.on);
    CHECK(!DoubleStep(g, 13000, -1) && g.on);
    CHECK(DoubleStep(g, 14000, -1) && !g.on);  // 5 s clear
    CHECK(DoubleStep(g, 15000, 0) && g.on && g.entries == 2);
    Reset(g);
    CHECK(!g.on && g.entries == 2);
}
}  // namespace

// Round 17 (R1, body_ui_hold): the UI and menu classes for every activity code, the load gate with its stuck-bit guard, and the
// receiver's hold of the partner's body at its terminal.
void TestUiGates() {
    using wire::Activity;
    struct Row {
        Activity a;
        bool ui, menu;
    };
    constexpr Row rows[] = {{Activity::none, false, false},        {Activity::system_pause, false, false}, {Activity::pause_menu, false, true},
                        {Activity::map, false, true},          {Activity::terminal, true, true},       {Activity::cargo, true, true},
                        {Activity::photo, false, false},       {Activity::weapon, false, false},       {Activity::radio, false, false}};
    static_assert(sizeof(rows) / sizeof(rows[0]) == wire::kActivityCount, "every activity code has a row");
    for (const Row& r : rows) {
        CHECK(wire::UiActivity(r.a) == r.ui);
        CHECK(wire::MenuActivity(r.a) == r.menu);
    }
    // the load gate: awake under 1 s holds, a terminal / cargo menu holds until 10 s awake (the stuck-bit guard)
    CHECK(UiBlocksLoad(0, false));      // asleep
    CHECK(UiBlocksLoad(-5, false));
    CHECK(UiBlocksLoad(500, false));    // a wake-up between screens
    CHECK(UiBlocksLoad(999, false));
    CHECK(!UiBlocksLoad(1000, false));
    CHECK(!UiBlocksLoad(1500, false));
    CHECK(UiBlocksLoad(1500, true));
    CHECK(UiBlocksLoad(5000, true));
    CHECK(UiBlocksLoad(9999, true));
    CHECK(!UiBlocksLoad(10000, true));
    CHECK(!UiBlocksLoad(11000, true));
    CHECK(UiBlocksLoad(500, true));
    CHECK(!UiStuck(5000, true) && UiStuck(11000, true) && !UiStuck(11000, false));
    // the receiver: fresh within kStopFreshMs of the newest terminal / cargo pose, none before the first
    CHECK(!UiHoldsBody(0, 1000));
    CHECK(UiHoldsBody(1000, 1000));
    CHECK(UiHoldsBody(1000, 2499));
    CHECK(!UiHoldsBody(1000, 2500));
    CHECK(!UiHoldsBody(1000, 12000));
}

int main() {
    TestActivityWire();
    TestUiGates();
    TestTagGates();
    TestActivityWatch();
    TestNoBodyWhileLoading();
    TestLiftHold();
    TestDoubles();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
