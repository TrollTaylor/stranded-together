// The partner body chain's recovery and load clocks, the pure part (native/mod/body_chain_rules.hpp; round 13), and the
// first-joint wait while the partner's game is stopped (presence_rules.hpp WaitFirstJoints). No game.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "body_chain_rules.hpp"
#include "pose_wire.hpp"
#include "presence_rules.hpp"

using namespace st;
using namespace st::bodychain;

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

void TestClimbBackoff() {
    Climb c;
    CHECK(!Due(c, 0));
    CHECK(!Due(c, 1e9));  // never armed
    OnFallBack(c, 1000);
    CHECK(c.next_ms == 61000);
    CHECK(!Due(c, 60999));
    CHECK(Due(c, 61000));
    Tried(c, 61000);
    CHECK(c.tries == 1 && c.total == 1 && c.next_ms == 181000);  // 120 s after the first try
    OnFallBack(c, 62000);                                          // that try fell back: the armed time stays
    CHECK(c.next_ms == 181000);
    Tried(c, 181000);
    CHECK(c.next_ms == 481000);  // 300 s
    Tried(c, 481000);
    Tried(c, 781000);
    CHECK(c.tries == 4 && c.next_ms == 1081000);
    Tried(c, 1081000);
    CHECK(c.tries == kClimbMaxTries && c.next_ms == 0 && !Due(c, 1e12));  // at most 5 per world
    OnFallBack(c, 2e6);
    CHECK(!Due(c, 3e6));  // the cap holds until an arm
    Arm(c, 5000000);
    CHECK(c.tries == 0 && c.next_ms == 5002000 && Due(c, 5002000) && c.total == 5);
    Reached(c);
    CHECK(c.next_ms == 0 && c.tries == 0 && !Due(c, 1e12));
    // an armed (sooner) time is not pushed back by a fallback
    Climb d;
    Arm(d, 100);
    OnFallBack(d, 200);
    CHECK(d.next_ms == 2100);
    // the end of our stop: soon, the count kept; never past the cap
    Climb f;
    OnFallBack(f, 0);
    Tried(f, 60000);
    ArmSoon(f, 70000);
    CHECK(f.tries == 1 && f.next_ms == 72000);
    ArmSoon(f, 71000);  // a sooner time is not pushed back
    CHECK(f.next_ms == 72000);
    f.tries = kClimbMaxTries, f.next_ms = 0;
    ArmSoon(f, 80000);
    CHECK(f.next_ms == 0 && !Due(f, 1e9));
    Climb g;  // not armed before: armed now
    ArmSoon(g, 10);
    CHECK(g.next_ms == 2010 && g.tries == 0);
    // a stale time in the past is replaced by the backoff
    Climb e;
    e.next_ms = 50;
    OnFallBack(e, 1000);
    CHECK(e.next_ms == 61000);
}

void TestClimbBlock() {
    ClimbIn in;
    in.recover = true, in.known = true, in.joints_age_ms = 100, in.local_active = true, in.available = true;
    CHECK(ClimbBlock(in) == nullptr);
    ClimbIn t = in;
    t.recover = false;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.body_real = true;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.starved = true;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.known = false;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.joints_age_ms = 600;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.joints_age_ms = 500;
    CHECK(ClimbBlock(t) == nullptr);
    t = in, t.local_stop = true;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.local_active = false;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.available = false;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.loading = true;
    CHECK(ClimbBlock(t) != nullptr);
    t = in, t.local_ui = true;  // round 17 (body_ui_hold=1): a terminal / the cargo menu, or up under 1 s
    CHECK(ClimbBlock(t) != nullptr && std::strstr(ClimbBlock(t), "terminal") != nullptr);
}

// Round 17 (R1): Validate's "Sam's skeleton not available" is a state of this game (our Sam asleep at the realize), never a
// refusal; every other reason stays a session refusal. F1b: a new link session forgets every refusal (body_recover=1), the
// climb forgets them once per world.
void TestRealizeWhileAsleep() {
    CHECK(ValidateIsLocalState(kValidateNoSam));
    CHECK(ValidateIsLocalState("Sam's skeleton not available"));  // the text, not only the pointer
    CHECK(!ValidateIsLocalState(nullptr));
    for (const char* r : {"entity type unknown", "a Humanoid / player entity", "entity resource GUID differs from the requested body",
                          "carries AI / controller components", "no SkinnedModel at +0xB8 (vtable / back pointer)",
                          "body skeleton is not a 77-joint skeleton", "body skeleton layout is not BE39C83F",
                          "joint names do not match Sam's skeleton", "Sam's skeleton", ""}) {
        CHECK(!ValidateIsLocalState(r));
        CHECK(OnValidateFailed(r, false, 0) == ValidateFail::refuse_session);
        CHECK(OnValidateFailed(r, true, 0) == ValidateFail::refuse_session);
    }
    // round 17 review (finding 4): bounded. Asleep at the realize: kLocalRetryAsleepMax in a row; up at the realize (no skeleton
    // published while awake): kLocalRetryAwakeMax, then the session refusal
    static_assert(kLocalRetryAsleepMax == 8 && kLocalRetryAwakeMax == 2);
    CHECK(OnValidateFailed(kValidateNoSam, false, 0) == ValidateFail::retry_local);
    CHECK(OnValidateFailed(kValidateNoSam, false, kLocalRetryAsleepMax - 1) == ValidateFail::retry_local);
    CHECK(OnValidateFailed(kValidateNoSam, false, kLocalRetryAsleepMax) == ValidateFail::refuse_session);
    CHECK(OnValidateFailed(kValidateNoSam, true, 0) == ValidateFail::retry_local);
    CHECK(OnValidateFailed(kValidateNoSam, true, kLocalRetryAwakeMax - 1) == ValidateFail::retry_local);
    CHECK(OnValidateFailed(kValidateNoSam, true, kLocalRetryAwakeMax) == ValidateFail::refuse_session);
    CHECK(OnValidateFailed(nullptr, false, 0) == ValidateFail::refuse_session);
    // Sam's skeleton read but not 77 joints (the menu figure): a property, not a state; its own reason, a session refusal
    CHECK(!ValidateIsLocalState(kValidateSamNot77));
    CHECK(OnValidateFailed(kValidateSamNot77, false, 0) == ValidateFail::refuse_session);

    selfload::BodyBits refused, transient;
    refused.Set(1), refused.Set(17), refused.Set(200);  // 1: Validate's, 17 and 200: load failures (transient)
    transient.Set(17), transient.Set(200);
    const selfload::BodyBits all = RefusedAfterNewSession(true, refused, transient);
    CHECK(!all.Any());  // body_recover=1: every refusal forgotten
    const selfload::BodyBits old = RefusedAfterNewSession(false, refused, transient);
    CHECK(old.Has(1) && !old.Has(17) && !old.Has(200));  // body_recover=0: the round-13 rule (transient only)

    bool once = false;
    CHECK(ForgetAllOnceInWorld(once) && once);
    CHECK(!ForgetAllOnceInWorld(once));  // at most once per world
    CHECK(!ForgetAllOnceInWorld(once));
    once = false;                        // a new world
    CHECK(ForgetAllOnceInWorld(once));
}

void TestLoadClock() {
    LoadClock c;
    ClockStart(c, 1000);
    CHECK(!ClockPoll(c, 1100, false));
    CHECK(ClockElapsed(c, 1100) == 100);
    // 5 s stopped: the clock holds (the elapsed time stays at 100 ms)
    CHECK(ClockPoll(c, 3100, true));
    CHECK(ClockPoll(c, 6100, true));
    CHECK(ClockElapsed(c, 6100) == 100 && c.held_ms == 5000);
    // running again: it counts again from there
    CHECK(!ClockPoll(c, 6200, false));
    CHECK(ClockElapsed(c, 6200) == 200);
    // the 20 s timeout after 20 s of running time, whatever the pause
    CHECK(ClockElapsed(c, 26000) == 20000);
    // a first poll never holds (nothing to measure from)
    LoadClock z;
    CHECK(!ClockPoll(z, 500, true));
    CHECK(z.last_poll_ms == 500);
    // time going backwards holds nothing
    LoadClock b;
    ClockStart(b, 1000);
    CHECK(!ClockPoll(b, 900, true));
}

void TestWaitFirstJoints() {
    using wire::Activity;
    presence::ActivityWatch w;
    // playing, no stop pose: the 3 s first-joint wait runs (the hologram may stand in after it)
    CHECK(!presence::WaitFirstJoints(w, 0, 10000));
    // a fresh stop pose (her pause menu, map, a system pause): wait, no hologram
    CHECK(presence::WaitFirstJoints(w, 9000, 10000));
    CHECK(presence::WaitFirstJoints(w, 8500, 10000));  // 1.5 s is still fresh
    CHECK(!presence::WaitFirstJoints(w, 8400, 10000));  // aged out
    // her activity code alone: a fresh system pause or pause menu waits too
    presence::OnActivity(w, Activity::system_pause, 9800);
    CHECK(presence::WaitFirstJoints(w, 0, 10000));
    CHECK(!presence::WaitFirstJoints(w, 0, 11400));  // aged out (no pose with it for 1.5 s)
    presence::OnActivity(w, Activity::pause_menu, 12000);
    CHECK(presence::WaitFirstJoints(w, 0, 12100));
    // the map or a terminal without a stop pose: not a wait (her Sam animates there)
    presence::OnActivity(w, Activity::map, 13000);
    CHECK(!presence::WaitFirstJoints(w, 0, 13100));
    presence::OnActivity(w, Activity::terminal, 14000);
    CHECK(!presence::WaitFirstJoints(w, 0, 14100));
    // ... but the map with its stop pose waits
    CHECK(presence::WaitFirstJoints(w, 14050, 14100));
    // the issue #1 rule is unchanged: it needs a known character
    presence::ActivityWatch s;
    presence::OnActivity(s, Activity::system_pause, 1000);
    CHECK(!presence::NoBodyWhileLoading(s, 1100, false));
    CHECK(presence::NoBodyWhileLoading(s, 1100, true));
}
}  // namespace

// The fixer's review: a partner slot's failed load falls back at once (body_recover only makes the refusal transient); the self
// slot keeps its body_load_tries.
void TestLoadFailed() {
    CHECK(OnLoadFailed(true, false, false) == LoadFail::retry);
    CHECK(OnLoadFailed(true, true, false) == LoadFail::retry);
    CHECK(OnLoadFailed(true, true, true) == LoadFail::refuse_world);
    CHECK(OnLoadFailed(true, false, true) == LoadFail::refuse_world);
    CHECK(OnLoadFailed(false, false, false) == LoadFail::refuse_session);  // body_recover=0: as before round 13
    CHECK(OnLoadFailed(false, false, true) == LoadFail::refuse_session);
    CHECK(OnLoadFailed(false, true, false) == LoadFail::refuse_world);     // the first failure, never a retry of the same body
    CHECK(OnLoadFailed(false, true, true) == LoadFail::refuse_world);
}

int main() {
    TestLoadFailed();
    TestClimbBackoff();
    TestClimbBlock();
    TestRealizeWhileAsleep();
    TestLoadClock();
    TestWaitFirstJoints();
    std::printf("body_chain_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
