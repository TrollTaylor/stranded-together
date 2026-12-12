// The self view's throw guard, the pure part (native/mod/self_throw_rules.hpp; round 13, the guest "flying in the air
// infinitely"). No game.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "self_throw_rules.hpp"

using namespace st::selfthrow;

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

// A second of samples at `fps`; `f(i, p)` sets sample i's position.
template <class F>
Window Second(double fps, F f, bool ride = false, double t0 = 0) {
    Window w;
    const int n = static_cast<int>(fps);
    for (int i = 0; i <= n; ++i) {
        double p[3] = {};
        f(i, p);
        Add(w, p, t0 + i * 1000.0 / fps, ride);
    }
    return w;
}

void TestStandingAndWalking() {
    // standing still at 60 fps
    Window w = Second(60, [](int, double (&p)[3]) { p[0] = 10, p[1] = 20, p[2] = 30; });
    Verdict v = Judge(w, false);
    CHECK(v.kind == Kind::calm);
    CHECK(v.speed == 0 && v.revs == 0);
    // a run at 6 m/s, 60 fps and 190 fps
    for (double fps : {60.0, 190.0}) {
        w = Second(fps, [fps](int i, double (&p)[3]) { p[0] = 6.0 * i / fps, p[1] = 0, p[2] = 100; });
        v = Judge(w, false);
        CHECK(v.kind == Kind::calm);
        CHECK(std::fabs(v.speed - 6.0) < 0.01);
        CHECK(std::fabs(v.net - 6.0) < 0.01);
    }
    // a sprint with the speed skeleton, 9 m/s: not a drag
    w = Second(60, [](int i, double (&p)[3]) { p[0] = 9.0 * i / 60, p[1] = 0, p[2] = 100; });
    CHECK(Judge(w, false).kind == Kind::calm);
    // a fall at 25 m/s: fast but straight
    w = Second(60, [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = 200 - 25.0 * i / 60; });
    v = Judge(w, false);
    CHECK(v.kind == Kind::calm);
    CHECK(v.speed > 24);
    // a walk with a 1 cm jitter that reverses every frame: the steps are too short to count
    w = Second(60, [](int i, double (&p)[3]) { p[0] = 1.5 * i / 60 + ((i & 1) ? 0.01 : 0), p[1] = 0, p[2] = 0; });
    v = Judge(w, false);
    CHECK(v.kind == Kind::calm);
    CHECK(v.revs == 0 && v.jerks == 0);
    // a hard landing at 30 fps: a 20 m/s fall stops in one frame (one jerk), then standing
    w = Second(30, [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = i < 15 ? 100 - 20.0 * i / 30 : 90; });
    v = Judge(w, false);
    CHECK(v.jerks == 1);
    CHECK(v.kind == Kind::calm);
}

void TestShake() {
    // the reporter's guest: 20-30 cm per record at 190 fps, reversing every few frames, little net travel
    Window w = Second(190, [](int i, double (&p)[3]) {
        const int ph = i % 6;  // up 3 frames, down 3 frames
        const double off = ph < 3 ? 0.25 * ph : 0.25 * (6 - ph);
        p[0] = 0.02 * i, p[1] = 0, p[2] = 180 + off;
    });
    Verdict v = Judge(w, false);
    CHECK(v.kind == Kind::shake);
    CHECK(v.speed > 20);
    CHECK(v.jerks >= kShakeJerks);
    CHECK(v.bad());
    // run 20261212-001655's cliff_fbk at 30 fps: about 37 cm per frame along y, every other step 25-40 cm off the one before
    w = Second(30, [](int i, double (&p)[3]) {
        p[0] = (i & 1) ? 0.06 : 0, p[1] = 0.37 * i - ((i & 1) ? 0.3 : 0), p[2] = 338 + 0.1 * i;
    });
    v = Judge(w, false);
    CHECK(v.kind == Kind::shake);
    CHECK(v.revs == 0);
    CHECK(v.jerks >= kShakeJerks);
    // the tour's standing Sam at 60 fps: 46-79 cm per frame with some reversals, 17 m net in a second
    w = Second(60, [](int i, double (&p)[3]) {
        p[0] = 0.3 * i + ((i % 5 == 0) ? 0.5 : 0), p[1] = 0, p[2] = 0;
    });
    v = Judge(w, false);
    CHECK(v.kind == Kind::shake);
}

void TestDrag() {
    // run 20261212-001655, follow 2: cliff_fbk dragged Sam 13 m/s, smooth steps
    Window w = Second(30, [](int i, double (&p)[3]) { p[0] = 13.0 * i / 30, p[1] = 0.5 * i / 30, p[2] = 340 - 0.05 * i; });
    Verdict v = Judge(w, false);
    CHECK(v.kind == Kind::drag);
    CHECK(v.hspeed > 12.9 && v.hspeed < 13.2);
    CHECK(v.jerks == 0);
    CHECK(v.bad());
}

void TestLift() {
    // rising 3 m in a second at a steady 3 m/s ("flying in the air")
    Window w = Second(60, [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = 50 + 3.0 * i / 60; });
    Verdict v = Judge(w, false);
    CHECK(v.kind == Kind::lift);
    CHECK(std::fabs(v.rise - 3.0) < 0.01);
    CHECK(std::fabs(v.z_max - 53.0) < 0.01 && std::fabs(v.z_min - 50.0) < 0.01);
    // up 3 m and back down: not lifted at the end
    w = Second(60, [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = 50 + (i < 30 ? 0.1 * i : 0.1 * (60 - i)); });
    v = Judge(w, false);
    CHECK(v.kind == Kind::calm);
    // a ladder at 1 m/s
    w = Second(60, [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = 50 + 1.0 * i / 60; });
    CHECK(Judge(w, false).kind == Kind::calm);
}

void TestExclusions() {
    auto shake = [](int i, double (&p)[3]) { p[0] = 0, p[1] = 0, p[2] = (i & 1) ? 0.3 : 0; };
    Window w = Second(60, shake);
    CHECK(Judge(w, false).kind == Kind::shake);
    CHECK(Judge(w, true).kind == Kind::excluded);  // a load / cutscene / menu
    w = Second(60, shake, true);                   // seated or carried
    CHECK(Judge(w, false).kind == Kind::excluded);
    // a teleport inside the window
    w = Second(60, [](int i, double (&p)[3]) { p[0] = i < 30 ? 0 : 100, p[1] = 0, p[2] = (i & 1) ? 0.3 : 0; });
    CHECK(Judge(w, false).kind == Kind::excluded);
    // too few samples
    Window t;
    for (int i = 0; i < 5; ++i) {
        const double p[3] = {0, 0, (i & 1) ? 0.3 : 0.0};
        Add(t, p, i * 16.7, false);
    }
    CHECK(Judge(t, false).kind == Kind::thin);
    // the same frame's second update is one sample
    Window s;
    const double a[3] = {0, 0, 0}, b[3] = {1, 0, 0};
    Add(s, a, 0, false);
    Add(s, b, 16.7, false);
    Add(s, b, 17.0, false);
    CHECK(s.n == 1);
    // non-finite input is ignored
    const double bad[3] = {NAN, 0, 0};
    Add(s, bad, 40, false);
    CHECK(s.n == 1);
}

void TestResetKeepsTheReference() {
    Window w;
    const double a[3] = {0, 0, 0}, b[3] = {0.1, 0, 0};
    Add(w, a, 0, false);
    Add(w, b, 16.7, false);
    Reset(w);
    CHECK(w.n == 0 && w.have_prev && w.have_dp);
    const double c[3] = {0.2, 0, 0};
    Add(w, c, 33.4, false);
    CHECK(w.n == 1);
    CHECK(std::fabs(w.path - 0.1) < 1e-9);
    Clear(w);
    CHECK(!w.have_prev && w.n == 0);
}

// The fixer's review of round 13: uneven frame times must not make jerks. Samples at `base_ms` frames with a `hitch_ms` frame
// every `every` frames; `model` says how the game moves Sam over a frame: 0 by the wall time (dt), 1 clamped to the base frame
// (the hitch frame moves him one base frame), 2 by the frame before's time (a one-frame lag).
Window Timed(double secs, double t0, double base_ms, double hitch_ms, int every, int model, const double (&v)[3]) {
    Window w;
    double t = t0, p[3] = {10, 20, 300}, last_dt = base_ms;
    Add(w, p, t, false);
    for (int i = 1; t - t0 < secs * 1000.0; ++i) {
        const double dt = (every > 0 && i % every == 0) ? hitch_ms : base_ms;
        const double move_ms = model == 0 ? dt : model == 1 ? base_ms : last_dt;
        for (int k = 0; k < 3; ++k) p[k] += v[k] * move_ms / 1000.0;
        t += dt;
        last_dt = dt;
        Add(w, p, t, false);
    }
    return w;
}

void TestHitches() {
    // the review's case: a sprint with the speed skeleton at 8 m/s, 190 fps (5.26 ms), a 40 ms hitch twice a second; three
    // windows in a row, every frame-time model: never a shake, the guard never trips
    const double run[3] = {8, 0, 0};
    for (int model = 0; model < 3; ++model) {
        Run r;
        for (int s = 0; s < 3; ++s) {
            Window w = Timed(1.0, s * 1000.0, 1000.0 / 190, 40, 80, model, run);
            const Verdict v = Judge(w, false);
            CHECK(v.jerks == 0);
            CHECK(v.kind == Kind::calm);
            CHECK(w.uneven >= 4);
            CHECK(!Step(r, v));
        }
    }
    // more hitches: 6 a second, 30 ms, still a run
    for (int model = 0; model < 3; ++model) {
        Window w = Timed(1.0, 0, 1000.0 / 190, 30, 32, model, run);
        CHECK(Judge(w, false).kind == Kind::calm);
        CHECK(Judge(w, false).jerks == 0);
    }
    // a long fall at 22 m/s (the game's own), 190 fps, 13 ms and 18 ms hitches: calm
    const double fall[3] = {0, 0, -22};
    for (int model = 0; model < 3; ++model)
        for (double h : {13.0, 18.0}) {
            Window w = Timed(1.0, 0, 1000.0 / 190, h, 40, model, fall);
            const Verdict v = Judge(w, false);
            CHECK(v.kind == Kind::calm);
            CHECK(v.jerks == 0);
        }
    // a 60 fps sprint with 50 ms hitches: calm
    for (int model = 0; model < 3; ++model) {
        Window w = Timed(1.0, 0, 1000.0 / 60, 50, 20, model, run);
        CHECK(Judge(w, false).kind == Kind::calm);
    }
    // a real shake still counts with jittery frame times (4-8 ms, all within kUnevenRatio): the reporter's 25 cm reversals
    Window w;
    double t = 0;
    for (int i = 0; i <= 190; ++i) {
        const int ph = i % 6;
        const double off = ph < 3 ? 0.25 * ph : 0.25 * (6 - ph);
        const double p[3] = {0.02 * i, 0, 180 + off};
        Add(w, p, t, false);
        t += (i % 3 == 0) ? 8.0 : (i % 3 == 1) ? 4.0 : 5.5;
    }
    Verdict v = Judge(w, false);
    CHECK(v.kind == Kind::shake);
    CHECK(v.jerks >= kShakeJerks);
    // ... and run 20261212-001655's 30 fps throw with 25-45 ms frames
    w = Window{};
    t = 0;
    for (int i = 0; i <= 30; ++i) {
        const double p[3] = {(i & 1) ? 0.06 : 0, 0.37 * i - ((i & 1) ? 0.3 : 0), 338 + 0.1 * i};
        Add(w, p, t, false);
        t += (i % 2) ? 25.0 : 41.0;
    }
    v = Judge(w, false);
    CHECK(v.kind == Kind::shake);
    // a step right after a hitch is not compared, nor the one after that (the one-frame lag)
    Window s;
    const double a[3] = {0, 0, 0};
    Add(s, a, 0, false);
    double q[3] = {0, 0, 0};
    const double dts[] = {5, 5, 5, 40, 5, 5, 5};
    t = 0;
    for (double d : dts) {
        q[0] += 0.04;
        t += d;
        Add(s, q, t, false);
    }
    CHECK(s.uneven == 2);
    CHECK(s.steady == 2);
}

void TestRunAndActs() {
    Run r;
    Verdict bad;
    bad.kind = Kind::shake;
    Verdict calm;
    calm.kind = Kind::calm;
    Verdict ex;
    ex.kind = Kind::excluded;
    CHECK(!Step(r, bad));
    CHECK(Step(r, bad));   // two in a row
    CHECK(!Step(r, bad));  // the run starts again after a trip
    CHECK(!Step(r, calm));
    CHECK(!Step(r, bad));
    CHECK(!Step(r, ex));   // an excluded window breaks the run
    CHECK(!Step(r, bad));
    CHECK(Step(r, bad));
    CHECK(OnTrip(kGuardOff, 0) == Act::none);
    CHECK(OnTrip(kGuardLog, 0) == Act::log);
    CHECK(OnTrip(kGuardLog, 3) == Act::log);
    CHECK(OnTrip(kGuardAct, 0) == Act::world);
    CHECK(OnTrip(kGuardAct, 1) == Act::session);
    CHECK(ClampGuard(-1) == 0 && ClampGuard(1) == 1 && ClampGuard(9) == 2);
    CHECK(KindName(Kind::lift)[0] == 'l');
}
}  // namespace

int main() {
    TestStandingAndWalking();
    TestShake();
    TestDrag();
    TestLift();
    TestExclusions();
    TestResetKeepsTheReference();
    TestHitches();
    TestRunAndActs();
    std::printf("self_throw_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
