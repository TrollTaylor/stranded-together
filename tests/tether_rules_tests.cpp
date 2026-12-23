// REALLY STRANDED TOGETHER (native/mod/tether_rules.hpp): what the rope does to its players. No game.
//
// The second half plays it: two to eight players, each with his own frame rate, who see each other the way the mod does (30 state
// frames a second, 100 ms of interpolation, no guessing ahead) over a network with delay, jitter and loss, on flat ground, on
// slopes and at the edge of a cliff. The states go through the real STF1 codec. What the game does with a player who is held back
// is not known, so his legs come in three kinds (Legs).
//
//   st_tether_rules_tests -v          prints the numbers of every play
//   st_tether_rules_tests -s <n>      another run of luck on the network
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "fun_rules.hpp"
#include "tether_rules.hpp"

using namespace st::tetherrules;

namespace {
int g_checks = 0, g_fail = 0;
bool g_verbose = false;
unsigned g_seed = 1234;  // of the network's bad luck
std::string g_name;  // the play that runs now
#define CHECK(c)                                                                              \
    do {                                                                                      \
        ++g_checks;                                                                           \
        if (!(c)) {                                                                           \
            std::printf("FAIL %s:%d: %s  [%s]\n", __FILE__, __LINE__, #c, g_name.c_str());    \
            ++g_fail;                                                                         \
        }                                                                                     \
    } while (0)
bool Near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }
constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

// ================================================================ the pieces
void TestTune() {
    g_name = "tune";
    const Tune n = Preset(1, 6.0f);
    CHECK(n.length == 6.0f && Near(n.band, 1.5, 1e-6));
    for (int s = 0; s < 3; ++s)
        for (float len : {3.0f, 4.0f, 6.0f, 10.0f, 15.0f}) {
            const Tune t = Preset(s, len);
            CHECK(t.length == len && t.band >= 1.0f && t.cbrace > t.cdrive && t.cdrive > t.chold && t.chold > t.cmove);
            CHECK(TowSpeed(t, t.cdrive * 100.0f, t.chold * 100.0f, 100.0f) > 1.0f);  // one can pull another of his weight
        }
    CHECK(Preset(-1, 6).chold == Preset(0, 6).chold && Preset(9, 6).chold == Preset(2, 6).chold);
    const auto tow = [](int s) { const Tune t = Preset(s, 6); return TowSpeed(t, t.cdrive * 100.0f, t.chold * 100.0f, 100.0f); };
    CHECK(tow(0) < tow(1) && tow(1) < tow(2));

    Tune t = n;
    CHECK(ApplyDevTune(t, "") && ApplyDevTune(t, "band:2.25") && Near(t.band, 2.25, 1e-5));
    CHECK(ApplyDevTune(t, "vslip:4,chold:.5,lower_max:20") && t.vslip == 4.0f && Near(t.chold, 0.5, 1e-6) && t.lower_max == 20.0f);
    for (const char* bad : {"band", "band:", "band:x", "nope:1", "band:1,", "band:1;vcap:2", "band:-1", "band:1e3", "band:99", "ban:1", ":1", "band:.", "vcap:1,band:0", "band:nan"}) {
        const Tune was = t;
        CHECK(!ApplyDevTune(t, bad) && std::memcmp(&was, &t, sizeof(t)) == 0);
    }
    CHECK(!ApplyDevTune(t, nullptr));
}

void TestSmall() {
    g_name = "small";
    CHECK(KgOut(0) == 0 && KgOut(-5) == 0 && KgOut(kNan) == 0 && KgOut(100.04f) == 1000 && KgOut(1e9f) == 65535 && Near(KgIn(1234), 123.4, 1e-3));
    CHECK(CmOut(6.0f) == 600 && CmOut(-1) == 0 && CmOut(kInf) == 65535 && Near(CmIn(733), 7.33, 1e-4));
    CHECK(FracOut(0) == 0 && FracOut(1) == 255 && FracOut(7) == 255 && FracOut(-1) == 0 && FracIn(255) == 1.0f);
    CHECK(MassOf(40, 0) == 120.0f && MassOf(-1, 0.5f) == 140.0f && MassOf(1000, 0) == kMaxMass && MassOf(-1, -3) == 80.0f && MassOf(kInf, 0) == kSamMass);
    CHECK(WeightRule(1) == 1.0f && WeightRule(1.4f) == 1.0f && Near(3.0f * WeightRule(3.0f), 1.5, 1e-6) && Near(0.2f * WeightRule(0.2f), 0.6, 1e-6) && WeightRule(0) == 1.0f);

    Side s;
    Aim(s, {0, 0, 0}, {3, 4, 0}, nullptr);
    CHECK(Near(s.d, 5, 1e-6) && Near(s.n[0], 0.6, 1e-6) && Near(s.n[1], 0.8, 1e-6) && Near(s.h, 1, 1e-6) && s.rise == 0.0f && s.edge < 0.0f);
    Aim(s, {0, 0, 0}, {3, 0, 4}, nullptr);
    CHECK(Near(s.d, 5, 1e-6) && Near(s.h, 0.6, 1e-6) && Near(s.rise, 0.8, 1e-6));
    Aim(s, {0, 0, 0}, {0, 0, 4}, nullptr);  // right above: no direction on the ground
    CHECK(Near(s.d, 4, 1e-6) && s.n[0] == 0.0f && s.n[1] == 0.0f && s.h == 0.0f);
    Aim(s, {1, 1, 1}, {1, 1, 1}, nullptr);
    CHECK(s.d == 0.0f && s.h == 0.0f && s.rise == 0.0f);
    const double bend[3] = {4, 0, 0};
    Aim(s, {0, 0, 0}, {4, 0, -3}, bend);
    CHECK(Near(s.d, 7, 1e-6) && Near(s.n[0], 1, 1e-6) && Near(s.edge, 4, 1e-6) && s.rise == 0.0f && Near(s.h, 1, 1e-6));
}

Side East(float d, float len = 6.0f) {  // a partner of 100 kg, `d` to the east
    Side s;
    s.on = true, s.d = d, s.n[0] = 1.0f, s.h = 1.0f, s.len = len, s.mass = 100.0f, s.resist = 70.0f;
    return s;
}
void TestSolve() {
    g_name = "solve";
    const Tune t = Preset(1, 6.0f);
    Me me;
    me.mass = 100.0f;
    // slack: not one bit of the speed changes
    {
        Side s[2] = {East(5.9f), {}};
        me.stick[0] = -1.0f;
        s[0].exert = 160.0f;
        SolveState st;
        float v[2] = {-4.987654f, 0.1234567f};
        const float was[2] = {v[0], v[1]};
        CHECK(!Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, v) && std::memcmp(v, was, sizeof(v)) == 0 && !Clip(t, s, 1 / 60.0f, v));
        s[0].on = false, st.pull[0] = 2.0f;  // let go: the pull is gone in the same update
        CHECK(!Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, v) && st.pull[0] == 0.0f && std::memcmp(v, was, sizeof(v)) == 0);
    }
    // bad numbers and bad times: nothing happens
    for (int bad = 0; bad < 9; ++bad) {
        Side s[2] = {East(7.4f), {}};
        s[0].exert = 160.0f;
        me = Me{};
        me.mass = 100.0f;
        float v[2] = {-3.0f, 0.0f}, dt = 1 / 60.0f;
        SolveState st;
        if (bad == 0) v[0] = kNan;
        if (bad == 1) s[0].d = kNan;
        if (bad == 2) s[0].exert = kInf;
        if (bad == 3) me.stick[1] = kNan;
        if (bad == 4) s[0].vel[0] = kInf;
        if (bad == 5) dt = 0.0f;
        if (bad == 6) dt = 0.11f;
        if (bad == 7) dt = kNan;
        if (bad == 8) me.mass = kNan;
        float was[2];
        std::memcpy(was, v, sizeof(v));
        CHECK(!Solve(t, me, s, Weigh(t, me, s), dt, st, v) && std::memcmp(v, was, sizeof(v)) == 0 && st.pull[0] == 0.0f);
        if (bad == 0 || bad == 1 || (bad >= 5 && bad <= 7)) CHECK(!Clip(t, s, dt, v) && std::memcmp(v, was, sizeof(v)) == 0);
    }
    // the clip only ever takes away, whatever comes
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    for (int i = 0; i < 20000; ++i) {
        Side s[2] = {East(7.0f + U(rng)), East(7.0f + U(rng))};
        for (Side& a : s) {
            const float ang = 3.2f * U(rng);
            a.n[0] = std::cos(ang), a.n[1] = std::sin(ang), a.h = 0.5f + 0.5f * U(rng), a.on = U(rng) > -0.5f;
        }
        float v[2] = {8 * U(rng), 8 * U(rng)};
        const float was = std::hypot(v[0], v[1]);
        const bool cut = Clip(t, s, 1 / 60.0f, v);
        ++g_checks;
        if (std::hypot(v[0], v[1]) > was + 1e-4f || (!cut && std::hypot(v[0], v[1]) != was)) ++g_fail, std::printf("FAIL the clip added speed (%d)\n", i);
    }
    // the wall: one update takes him just to it, sideways stays free
    {
        Side s[2] = {East(7.45f), {}};
        float v[2] = {-6.0f, 2.0f};
        CHECK(Clip(t, s, 1 / 60.0f, v) && Near(v[0], -0.05 * 60, 1e-3) && v[1] == 2.0f);
        s[0].d = 9.0f, v[0] = -6.0f;
        CHECK(Clip(t, s, 1 / 60.0f, v) && v[0] == 0.0f && v[1] == 2.0f);
        v[0] = 3.0f;  // toward him: free
        CHECK(!Clip(t, s, 1 / 60.0f, v) && v[0] == 3.0f);
    }
    // both ends of a tow work out the same speed, for any weights
    for (float ma : {80.0f, 100.0f, 140.0f, 200.0f})
        for (float mb : {80.0f, 100.0f, 140.0f, 200.0f}) {
            Me a, b;
            a.mass = ma, b.mass = mb, a.stick[0] = 1.0f;
            Side sa[2] = {{}, {}}, sb[2] = {{}, {}};
            sa[0] = East(7.274f), sa[0].n[0] = -1.0f, sa[0].mass = mb;
            sb[1] = East(7.274f), sb[1].mass = ma;
            Loads la = Weigh(t, a, sa), lb = Weigh(t, b, sb);
            sa[0].resist = lb.resist[1], sb[1].exert = la.exert[0];
            la = Weigh(t, a, sa), lb = Weigh(t, b, sb);
            SolveState xa, xb;
            float va[2] = {5, 0}, vb[2] = {0, 0};
            xa.free = 5;
            for (int i = 0; i < 60; ++i) va[0] = 5, vb[0] = 0, Solve(t, a, sa, la, 1 / 60.0f, xa, va), Solve(t, b, sb, lb, 1 / 60.0f, xb, vb);
            CHECK(Near(va[0], vb[0], 0.02));
            if (ma == mb) CHECK(Near(va[0], 1.98, 0.02));
            if (ma < mb && mb == 200.0f) CHECK(va[0] < 1.3f);
        }
    // his own walk toward the puller is not added to the pull: it is at least the pull, so it cannot run away
    {
        Side s[2] = {East(7.5f), {}};
        s[0].exert = 160.0f;
        me = Me{};
        me.mass = 100.0f;
        SolveState st;
        float v[2] = {0, 0};
        for (int i = 0; i < 600; ++i) Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, v);  // the last speed comes back as his own
        CHECK(v[0] > 1.5f && v[0] <= t.vcap + 0.01f);
        me.swim = true;
        float w[2] = {0, 0};
        for (int i = 0; i < 60; ++i) w[0] = 0, Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, w);
        CHECK(Near(w[0], 0.99, 0.02));
        me.swim = false, me.braced = true;
        for (int i = 0; i < 60; ++i) w[0] = 0, Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, w);
        CHECK(w[0] == 0.0f);
    }
    // his partner's weight takes him to the edge, not over it
    {
        Side s[2] = {East(7.5f), {}};
        s[0].exert = 100.0f, s[0].resist = 100.0f, s[0].hung = true, s[0].edge = 3.0f;
        me = Me{};
        me.mass = 100.0f;
        SolveState st;
        for (int i = 0; i < 1200; ++i) {
            float v[2] = {0, 0};
            Solve(t, me, s, Weigh(t, me, s), 1 / 60.0f, st, v);
            s[0].edge -= v[0] / 60.0f;
        }
        CHECK(s[0].edge > 0.58f && s[0].edge < 0.75f);
    }
    // in the middle: what one side pulls goes through to the other, less his grip; what drags behind him counts for the front
    {
        Side s[2] = {East(7.5f), East(7.5f)};
        s[0].n[0] = -1.0f, s[1].exert = 160.0f, s[0].resist = 70.0f;
        me = Me{};
        me.mass = 100.0f;
        const Loads L = Weigh(t, me, s);
        CHECK(Near(L.exert[0], 90, 0.01) && L.exert[1] == 0.0f && Near(L.resist[1], 140, 0.01));
        s[0].n[0] = 1.0f;  // both on the same side of him: nothing goes through
        const Loads M = Weigh(t, me, s);
        CHECK(M.exert[0] == 0.0f && Near(M.resist[1], 70, 0.01));
        const Loads H = Weigh(t, me, s, 0);
        CHECK(H.exert[0] == 100.0f && H.resist[0] == 100.0f && H.exert[1] == 0.0f);
        s[1].hung = true, s[1].exert = 80.0f;
        CHECK(Near(Weigh(t, me, s, 0).exert[0], 180, 0.01));
    }
}

void TestFeel() {
    g_name = "feel";
    const Tune t = Preset(1, 6.0f);
    {   // a friend who runs off first (4.7 m/s) or jumps off an edge (5.9) trips nobody; two who run apart do (measured)
        YankWatch run, jump, apart;
        CHECK(!run.Step(t, 0.0f, 0, 0, 10) && !run.Step(t, 0.3f, 4.7f, 4.7f, 110) && !jump.Step(t, 0.0f, 0, 0, 10) && !jump.Step(t, 0.3f, 5.9f, 5.5f, 110));
        CHECK(!apart.Step(t, 0.0f, 0, 0, 10) && apart.Step(t, 0.3f, 7.6f, 3.5f, 110));
    }
    YankWatch y;
    CHECK(!y.Step(t, 0.5f, 9, 9, 0));  // never seen slack
    CHECK(!y.Step(t, 0.0f, 9, 9, 10) && !y.Step(t, 0.1f, 9, 9, 60) && y.Step(t, 0.3f, 7, 7, 110) && !y.Step(t, 0.5f, 7, 7, 120));
    CHECK(!y.Step(t, 0.0f, 0, 0, 1000) && !y.Step(t, 0.4f, 9, 9, 1100));                                   // 4 s have not passed
    CHECK(!y.Step(t, 0.0f, 0, 0, 5000) && !y.Step(t, 0.4f, 3, 3, 5100) && !y.Step(t, 0.5f, 9, 9, 5120));      // slow; one look only
    CHECK(!y.Step(t, 0.0f, 0, 0, 6000) && !y.Step(t, 0.1f, 9, 9, 6100) && !y.Step(t, 0.3f, 9, 9, 6300));      // it took too long
    CHECK(!y.Step(t, 0.0f, 0, 0, 7000) && y.Step(t, 0.4f, 9, 9, 7100));
    CHECK(!y.Step(t, 0.0f, 0, 0, 12000) && !y.Step(t, 0.4f, 9, 1, 12100));  // our own run into the end of the rope

    {   // it counts a tenth of a second later, unless the rope rests by then: he was put there (his teleport), and nobody is tripped
        YankWatch ran, put;
        CHECK(!ran.Step(t, 0.0f, 0, 0, 10) && !ran.Due(10) && ran.Step(t, 0.4f, 9, 9, 100) && !ran.Due(100) && !ran.Step(t, 0.6f, 9, 9, 199) && !ran.Due(199) && ran.Due(201) && !ran.Due(250));
        CHECK(!put.Step(t, 0.0f, 0, 0, 10) && put.Step(t, 0.4f, 9, 9, 100));
        put.Reset();
        CHECK(!put.Due(300) && !put.Step(t, 0.0f, 0, 0, 900) && put.Step(t, 0.4f, 9, 9, 1000) && put.Due(1100));  // and the real one after it counts
    }
    for (const float hz : {30.0f, 60.0f, 144.0f, 240.0f}) {  // his teleport over 5 m is one at any speed of our game; a run and a long fall are none
        const float dt = 1.0f / hz;
        Leap tele, runs, falls;
        float most = 0, r = 0, f = 0;
        for (float s = 0; s < 0.0333f; s += dt) most = std::max(most, tele.Step(5.0f * std::min(1.0f, dt / 0.0333f), dt));
        for (float s = 0; s < 1.0f; s += dt) r = std::max(r, runs.Step(9.0f * dt, dt)), f = std::max(f, falls.Step(40.0f * dt, dt));
        CHECK(most > 3.0f && r < 0.7f && f < 3.0f);
    }

    Steady b(150, 0);
    CHECK(!b.Step(true, 1000) && !b.Step(true, 1149) && b.Step(true, 1160) && !b.Step(false, 1161) && !b.Step(true, 1170));
    Steady air(150, 60);
    air.Step(false, 0);
    for (int i = 1; i < 40; ++i) CHECK(!air.Step(i % 4 != 0, i * 40.0));  // flickers on a slope
    air.Step(true, 1600);
    CHECK(air.Step(true, 1800) && air.Step(false, 1830) && !air.Step(false, 1890));
}

void TestEdge() {
    g_name = "edge";
    double w[3] = {};
    int rays = 0;
    for (double cliff = 0.3; cliff < 5.0; cliff += 0.17) {
        const auto ground = [&](double x, double, double* z) { return ++rays, *z = x < cliff ? 10.0 : 2.0, true; };
        rays = 0;
        CHECK(FindEdge({0, 0, 11}, {5, 0, 7}, 10, ground, w) && rays <= 8 && Near(w[0], cliff + 0.35, 0.36) && w[0] > cliff - 0.01 && Near(w[2], 10.1, 1e-9));
    }
    const auto flat = [](double, double, double* z) { return *z = 10.0, true; };
    CHECK(!FindEdge({0, 0, 11}, {5, 0, 7}, 10, flat, w));   // he is in a hole the rays do not see: straight
    CHECK(!FindEdge({0, 0, 11}, {5, 0, 10}, 10, flat, w));  // not below
    const auto blind = [](double, double, double*) { return false; };
    CHECK(FindEdge({0, 0, 11}, {5, 0, 7}, 10, blind, w) && w[0] <= 0.41);  // no ground known: the edge is at his feet
    CHECK(FindEdge({0, 0, 11}, {0, 0, 7}, 10, blind, w) && w[0] == 0.0);
    CHECK(!FindEdge({0, 0, 11}, {500, 0, 7}, 10, blind, w));
    // The bend stays where it was found while he swings; it is looked for again when the one on top has walked, and glides there.
    Bend b;
    const double up[3] = {0, 0, 11}, near_up[3] = {0.4, 0, 11}, far_up[3] = {0, 3, 11}, one[3] = {4, 0, 10}, two[3] = {4, 2, 10};
    CHECK(b.Wants(up) && !b.At(0.1f));
    b.Look(false, one, up);
    CHECK(b.Wants(up) && !b.At(0.1f));
    b.Look(true, one, up);
    CHECK(!b.Wants(up) && !b.Wants(near_up) && b.Wants(far_up) && b.At(0.1f) && Near(b.At(0.1f)[1], 0.0, 1e-9));
    b.Look(true, two, far_up);
    CHECK(!b.Wants(far_up) && b.Wants(up) && Near(b.At(0.1f)[1], 0.1, 1e-6));
    b.Reset();
    CHECK(b.Wants(far_up) && !b.At(0.1f));
}

void TestMoon() {
    // the game's fall: its own speed, new each update, whatever we made of the last one
    const auto fall = [](float share, double fps, double drop) {
        MoonFall m;
        double z = 0, t = 0;
        float game = 0, v = 0;
        const float dt = static_cast<float>(1 / fps);
        while (z < drop && t < 60) game -= kGameFall * dt, v = m.Step(game, share, dt), z -= v * dt, t += dt;
        return t;
    };
    for (double fps : {30., 60., 144.}) {
        // the first update already has a whole step of the game's gravity in it, so few pictures a second make the fall a little shorter
        CHECK(Near(fall(1.0f, fps, 12.5), 0.80, 0.05));
        CHECK(Near(fall(0.4f, fps, 12.5), 1.26, 0.09) && Near(fall(0.2f, fps, 12.5), 1.79, 0.17));
    }
    MoonFall m;
    CHECK(m.Step(2.0f, 0.4f, 0.01f) == 2.0f && m.Step(0.0f, 0.4f, 0.01f) == 0.0f);  // on the way up, nothing
    CHECK(m.Step(-5.0f, 0.4f, 0.01f) == -5.0f);                                    // it starts at the speed he has
    const float v = m.Step(-5.4f, 0.4f, 0.01f);
    CHECK(v > -5.4f && v < -5.0f && m.Step(-0.3f, 0.4f, 0.01f) == -0.3f);  // never faster than the game
    m.Step(-10.0f, 0.4f, 0.01f);
    m.Reset();
    CHECK(m.Step(-20.0f, 0.4f, 0.01f) == -20.0f && m.Step(-20.3f, 1.0f, 0.01f) == -20.3f);
    CHECK(m.Step(-30.0f, 0.4f, 0.0f) == -30.0f && std::isnan(m.Step(NAN, 0.4f, 0.01f)));
}
void TestHangSteps() {
    g_name = "hang steps";
    const Tune t = Preset(1, 6.0f);
    HangRope r;
    r.hold[2] = 10, r.rest = 2, r.len = 6;  // comes to rest 6.9 along the rope: z 5.1
    const float dt = 1 / 60.0f;
    float v[3] = {0, 0, -3};
    CHECK(!HangPre(t, r, {0, 0, 9}, dt, v) && v[2] == -3.0f);  // loose
    v[2] = -12;
    CHECK(HangPre(t, r, {0, 0, 5.6}, dt, v) && Near(v[2], -5, 0.01));
    v[2] = -0.163f;
    CHECK(HangPre(t, r, {0, 0, 5.1}, dt, v) && Near(v[2], 0, 1e-2));
    v[2] = -0.163f;
    CHECK(HangPre(t, r, {0, 0, 4.6}, dt, v) && Near(v[2], 3, 1e-4));  // too low: up, at most 3 m/s
    r.rest = 9, v[2] = -0.163f;
    CHECK(HangPre(t, r, {0, 0, 9.6}, dt, v) && Near(v[2], 0, 1e-4));  // at the edge: held, no higher
    r.rest = 2;
    {   // what the game does to him there (measured): 1.8 m/s along the ground, its way turning once in 12 s. He comes to rest below
        // the edge all the same; without HangSwing he goes round a wide circle.
        double far_off[2] = {};
        for (const bool ours : {false, true}) {
            HangRope q = r;
            q.bent = true;
            HangSwing swing;
            double me[3] = {2.0, 0.0, 5.4};
            for (int i = 0; i < 60 * 24; ++i) {
                const float a = i * dt * 0.5236f;
                float w[3] = {1.8f * std::cos(a), 1.8f * std::sin(a), -0.65f};
                if (ours) swing.Step(q, me, dt, w);
                HangPre(t, q, me, dt, w), HangClip(t, q, me, dt, w);
                for (int k = 0; k < 3; ++k) me[k] += w[k] * dt;
                if (i > 60 * 8) far_off[ours] = std::max(far_off[ours], std::hypot(me[0], me[1]));
            }
        }
        CHECK(far_off[0] > 2.0 && far_off[1] < 0.2);
        // loose: his fall is his own. Tight: no jerk, and with no edge he only slows down.
        HangSwing swing;
        float w[3] = {5, 1, -9};
        swing.Step(r, {0, 0, 9}, dt, w);
        CHECK(w[0] == 5.0f && w[1] == 1.0f && w[2] == -9.0f);
        swing.Step(r, {0, 0, 5.2}, dt, w);
        CHECK(w[0] < 5.0f && w[0] > 4.7f && w[2] == -9.0f);
        float bad[3] = {kNan, 0, 0};
        swing.Step(r, {0, 0, 5.2}, dt, bad);
        CHECK(std::isnan(bad[0]));
    }
    // the clip never adds, the first step never pushes away
    std::mt19937 rng(9);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    for (int i = 0; i < 20000; ++i) {
        const double me[3] = {2.0 * U(rng), 2.0 * U(rng), 6.0 + 3.5 * U(rng)};
        float a[3] = {9 * U(rng), 9 * U(rng), 12 * U(rng)}, b[3];
        std::memcpy(b, a, sizeof(a));
        const float was = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        HangClip(t, r, me, dt, a);
        HangPre(t, r, me, dt, b);
        const double leg = Dist(r.hold, me);
        double before = 0, after = 0;
        for (int k = 0; k < 3; ++k) before += b[k] * (r.hold[k] - me[k]) / leg;
        float c[3];
        std::memcpy(c, b, sizeof(b));
        HangPre(t, r, me, dt, c);  // twice is the same as once
        for (int k = 0; k < 3; ++k) after += c[k] * (r.hold[k] - me[k]) / leg;
        ++g_checks;
        if (std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) > was + 1e-3f || std::fabs(after - before) > 1e-3) ++g_fail, std::printf("FAIL a hang step (%d)\n", i);
    }
    for (int bad = 0; bad < 5; ++bad) {
        HangRope q = r;
        double me[3] = {0, 0, 4};
        float w[3] = {0, 0, -5}, d = dt;
        if (bad == 0) q.len = kNan;
        if (bad == 1) q.hold[1] = std::numeric_limits<double>::infinity();
        if (bad == 2) me[0] = std::numeric_limits<double>::quiet_NaN();
        if (bad == 3) d = 0;
        if (bad == 4) d = 0.2f;
        CHECK(!HangPre(t, q, me, d, w) && !HangClip(t, q, me, d, w) && w[2] == -5.0f);
    }
}

// ================================================================ the rope's states, one step at a time
struct Rig {
    Tune t = Preset(1, 6.0f);
    LinkSide side;
    LinkIn in;
    LinkOut out;
    Rig() {
        in.dt = 0.05f, in.rule = in.neighbour = in.fresh = in.my_gate = in.his_gate = in.supports = true, in.d = 4.0f, in.hang = HangMode::full;
        in.rope.hold[2] = 10.0, in.me[2] = 10.0;
    }
    Link Run(double ms) {
        for (double u = 0; u < ms - 1e-6; u += 50) in.now_ms += 50, out = side.Step(t, in);
        return out.state;
    }
    // over the edge, the rope 2 m behind it, held at the end
    void Hang() {
        Run(700);
        in.airborne = true, in.vz = -5, in.drop = 1.2f, in.rope.rest = 2.0f, in.me[2] = 8.0, in.d = 4.0f;
        Run(50);
        in.me[2] = 5.1, in.d = 6.9f, in.vz = 0;
        Run(100);
    }
};
void TestLink() {
    g_name = "link";
    {  // tied after half a second of open gates, at the length or the distance, whichever is longer
        Rig r;
        CHECK(r.Run(50) == Link::wait && r.out.changed && !r.out.pull && r.out.len == 0.0f);
        CHECK(r.Run(400) == Link::wait && r.Run(150) == Link::slack && r.out.pull && r.out.len == 6.0f);
        r.in.d = 6.5f;
        CHECK(r.Run(50) == Link::taut && r.out.changed);
        CHECK(r.Run(50) == Link::taut && !r.out.changed);
        r.in.d = 5.0f;
        CHECK(r.Run(50) == Link::slack);
        r.in.rule = false;
        CHECK(r.Run(50) == Link::off && !r.out.pull);
        r.in.rule = true, r.in.neighbour = false;
        CHECK(r.Run(1000) == Link::off);
    }
    // each reason to rest: at once, and half a second after it is over the rope is back
    for (int why = 0; why < 7; ++why) {
        Rig r;
        r.Run(700);
        const LinkIn good = r.in;
        if (why == 0) r.in.fresh = false;
        if (why == 1) r.in.my_gate = false;
        if (why == 2) r.in.his_gate = false;
        if (why == 3) r.in.cut = true;
        if (why == 4) r.in.my_step = 3.5f;
        if (why == 5) r.in.his_step = 3.5f;
        if (why == 6) r.in.d = 15.5f;
        CHECK(r.Run(50) == Link::suspended && !r.out.pull && r.out.len == 0.0f && r.out.why[0] != 0);
        const double t = r.in.now_ms;
        r.in = good, r.in.now_ms = t, r.in.d = 9.0f;
        CHECK(r.Run(400) == Link::suspended && Tied(r.Run(200)) && r.out.len > 8.8f && r.out.len <= 9.0f);  // tied at 9 m, coming in
    }
    {  // 3 m in a long frame at a run is not a teleport
        Rig r;
        r.Run(700);
        r.in.dt = 0.3f, r.in.my_step = 3.2f, r.in.my_speed = 10.0f;
        CHECK(r.Run(50) == Link::slack);
    }
    {  // too far to tie; together again within the length and 10 m
        Rig r;
        r.in.d = 70.0f;
        CHECK(r.Run(50) == Link::parted && r.Run(2000) == Link::parted);
        r.in.d = 17.0f;
        CHECK(r.Run(1000) == Link::parted);
        r.in.d = 15.0f;
        CHECK(r.Run(50) == Link::slack && r.out.len == 15.0f);
        // a long rope comes in at 1 m/s and never pulls by itself
        for (int i = 0; i < 400; ++i) {
            const float was = r.out.len;
            r.Run(50);
            CHECK(r.out.len <= was && was - r.out.len <= 0.0501f && r.in.d - r.out.len <= 0.5f * r.t.band + 1e-4f);
            if (i > 200) r.in.d = std::max(4.0f, r.in.d - 0.1f);
        }
        CHECK(r.out.len == 6.0f);
        r.in.his_len = 8.0f;  // his end is longer: that counts
        r.Run(50);
        CHECK(r.out.len == 8.0f);
        CHECK(r.out.own == 6.0f);  // but ours is what we tell him
        r.in.his_len = 0, r.t = Preset(1, 10.0f);  // the host made it longer
        r.Run(50);
        CHECK(r.out.len == 10.0f);
    }
    {  // two ends that hear each other late: tied over a long way, the rope still comes in to its length
        Rig a, b;
        a.in.d = b.in.d = 12.0f;
        std::deque<float> to_a, to_b;
        float longest = 0;
        for (int i = 0; i < 400; ++i) {
            if (i > 40) a.in.d = b.in.d = std::max(4.0f, a.in.d - 0.1f);
            a.Run(50), b.Run(50);
            to_a.push_back(b.out.own), to_b.push_back(a.out.own);
            if (to_a.size() > 5) a.in.his_len = to_a.front(), b.in.his_len = to_b.front(), to_a.pop_front(), to_b.pop_front();
            longest = std::max(longest, a.out.len);
        }
        CHECK(longest >= 11.9f && a.out.len == 6.0f && b.out.len == 6.0f);
    }
    {  // a jump on level ground is nothing; two who fall together have no rope
        Rig r;
        r.Run(700);
        r.in.airborne = true, r.in.vz = -3, r.in.drop = 0.1f, r.in.d = 7.0f;
        CHECK(r.Run(300) == Link::taut);
        r.in.supports = false, r.in.drop = 0.3f;
        r.Run(800);
        r.in.drop = 2.0f;
        CHECK(r.Run(50) == Link::suspended);
        r.in.supports = true;
        CHECK(r.Run(2000) == Link::suspended);  // not tied in the air
        r.in.airborne = false;
        CHECK(r.Run(600) == Link::taut && r.out.len > 6.8f);
    }
    {  // no hold for the falling one: the rope rests; only let down: it lets him down at once
        Rig r;
        r.in.hang = HangMode::none;
        r.Hang();
        CHECK(r.out.state == Link::suspended && !r.out.hang);
        Rig q;
        q.in.hang = HangMode::lower;
        q.Hang();
        CHECK(q.out.state == Link::lower && q.out.hang && q.out.held && q.side.OnRope());
    }
    {  // the hang itself: loose while he falls, then held; back on the ground the rope is tied anew
        Rig r;
        r.Run(700);
        r.in.airborne = true, r.in.vz = -5, r.in.drop = 1.2f, r.in.me[2] = 8.0;
        CHECK(r.Run(50) == Link::hang && r.out.hang && !r.out.held && !r.out.pull && r.side.OnRope());
        r.in.me[2] = 3.9;
        CHECK(r.Run(50) == Link::hang && r.out.held);
        r.in.airborne = false;
        CHECK(r.Run(50) == Link::suspended && !r.out.held && r.Run(550) == Link::slack);
    }
    // Whatever happens at the other end, he is not dropped: he is let down from the place the rope had.
    for (int why = 0; why < 8; ++why) {
        Rig r;
        r.Hang();
        CHECK(r.out.state == Link::hang && r.out.held);
        const HangRope at = r.out.rope;
        if (why == 0) r.in.fresh = false;
        if (why == 1) r.in.my_gate = false;
        if (why == 2) r.in.his_gate = false;
        if (why == 3) r.in.his_step = 200.0f, r.in.d = 200.0f;
        if (why == 4) r.in.rule = false;
        if (why == 5) r.in.neighbour = false;
        if (why == 6) r.in.supports = false;
        if (why == 7) r.in.hang = HangMode::lower;
        r.in.rope.hold[0] = 77.0, r.in.rope.rest = 30.0f;  // where he is now does not matter
        if (why == 6) CHECK(r.Run(500) == Link::hang && r.out.rope.hold[0] == 0.0);  // a hop of his is forgiven
        r.Run(why == 6 ? 300 : 50);
        CHECK(r.out.state == Link::lower && r.out.held && r.out.hang && r.out.rope.hold[0] == at.hold[0] && r.out.rope.hold[2] == at.hold[2] && r.out.rope.rest == at.rest);
        const float len = r.out.len;
        r.in.me[2] -= 1.0;
        r.Run(500);
        CHECK(r.out.state == Link::lower && r.out.len > len + 0.5f);
        r.in.cut = true;  // only a load or a teleport of ours ends it at once
        CHECK(r.Run(50) == Link::suspended && !r.out.hang);
    }
    {  // his end fails while we are still falling and the rope is loose: it still catches us
        Rig r;
        r.Run(700);
        r.in.airborne = true, r.in.vz = -2, r.in.drop = 0.2f, r.in.me[2] = 9.8;
        CHECK(r.Run(50) == Link::slack);
        r.in.fresh = false;
        CHECK(r.Run(50) == Link::lower && r.out.hang && !r.out.held && r.out.len == 6.0f);
    }
    {  // A ladder, a climbing rope, a ride down a zipline: far below, for a minute, and nobody is held, let down or put anywhere
        Rig r;
        r.Run(700);
        r.in.airborne = true, r.in.vz = -2, r.in.taken = true, r.in.my_gate = false;
        for (int i = 0; i < 600; ++i) {
            r.in.drop += 0.1f, r.in.me[2] -= 0.1, r.in.d += 0.1f;
            CHECK(r.Run(50) == Link::suspended && !r.out.hang && !r.out.rescue && !r.out.pull);
        }
        r.in.taken = r.in.airborne = false, r.in.my_gate = true, r.in.drop = 0, r.in.d = 12.0f, r.in.vz = 0;
        CHECK(r.Run(400) == Link::suspended && Tied(r.Run(200)) && r.out.len > 11.2f);
    }
    {  // in the air, but not falling (a ladder the mod does not know): no hang; and when his gate closes there, no let-down either
        Rig r;
        r.Run(700);
        r.in.airborne = true, r.in.vz = -1, r.in.falling = false, r.in.drop = 3.0f, r.in.d = 5.0f;
        CHECK(r.Run(500) == Link::slack && !r.out.hang);
        r.in.his_gate = false;
        CHECK(r.Run(50) == Link::suspended && !r.out.hang);
    }
    {  // A scene begins while he hangs: the rope rests. It leaves him where he hung: he is let down, not dropped.
        Rig r;
        r.Hang();
        const HangRope at = r.out.rope;
        r.in.taken = true, r.in.my_gate = false;
        CHECK(r.Run(50) == Link::suspended && !r.out.hang && !r.out.rescue && r.Run(60000) == Link::suspended);
        r.in.taken = false;
        CHECK(r.Run(50) == Link::lower && r.out.hang && r.out.rope.hold[2] == at.hold[2]);
        // It was short and the cliff is high: he falls out of it fifteen metres further down. Let down from there, no jerk back up.
        Rig f;
        f.Hang();
        f.in.taken = true;
        f.Run(800);
        f.in.taken = false, f.in.me[2] -= 15.0, f.in.vz = -30;
        CHECK(f.Run(50) == Link::lower && f.out.hang && f.out.len >= static_cast<float>(Dist(f.out.rope.hold, f.in.me)) + f.out.rope.rest - 0.1f);
        // It leaves him on the ground: tied anew, and a later fall is a fall like any other.
        Rig q;
        q.Hang();
        q.in.taken = true;
        q.Run(3000);
        q.in.taken = false, q.in.airborne = false, q.in.vz = 0;
        CHECK(q.Run(450) == Link::suspended && q.Run(150) != Link::lower && Tied(q.out.state));
        q.in.airborne = true, q.in.drop = 0.1f;
        CHECK(!q.side.OnRope() && q.Run(50) != Link::lower);
        // Or it takes him somewhere else.
        Rig p;
        p.Hang();
        p.in.taken = true;
        p.Run(3000);
        p.in.taken = false, p.in.me[0] += 40.0;
        CHECK(p.Run(500) == Link::suspended && !p.out.hang);
    }
    {  // He hangs and opens his map for a minute: his game stands still, and so do the hang's clocks
        Rig r;
        r.Hang();
        CHECK(r.Run(20000) == Link::hang);
        r.in.triggers = true;
        r.Run(500);
        const float len = r.out.len;
        r.in.now_ms += 60000, r.side.Stood(60000);
        CHECK(r.Run(400) == Link::hang && !r.out.rescue && r.out.len == len);
        CHECK(r.Run(300) == Link::lower);  // the second of holding both triggers goes on where it was
        Rig q;
        q.Hang();
        q.Run(20000);
        q.in.now_ms += 60000, q.side.Stood(60000);
        CHECK(q.Run(4000) == Link::hang && q.Run(3000) == Link::lower);  // 25 s on the rope, without the menu's minute
        q.in.me[2] -= 0.5;
        q.Run(50);
        q.in.now_ms += 60000, q.side.Stood(60000);
        CHECK(q.Run(50) == Link::lower && !q.out.rescue);  // nor is he stuck or let down for too long
    }
    {  // He hangs with a menu open, and his partner loads or fast travels meanwhile: nobody saw the step, but the way says it. He is let
       // down from the last good place, and never put beside a partner who is far away.
        Rig r;
        r.Hang();
        const double z = r.out.rope.hold[2];
        r.in.now_ms += 60000, r.side.Stood(60000);
        r.in.his_step = 0, r.in.dt = 0, r.in.rope.hold[0] = 300.0, r.in.d = 300.0f;
        CHECK(r.Run(50) == Link::lower && std::strstr(r.out.why, "too far") && !r.out.rescue && r.out.rope.hold[0] == 0.0 && r.out.rope.hold[2] == z);
        r.in.dt = 0.05f;
        CHECK(r.Run(4000) == Link::lower && r.out.rope.hold[0] == 0.0);
        Rig q;  // he only walked a few steps: the hang goes on
        q.Hang();
        q.in.now_ms += 60000, q.side.Stood(60000);
        q.in.d += 3.5f;
        CHECK(q.Run(1000) == Link::hang);
    }
    {  // Let me down: both triggers, but not those he held already when he fell
        Rig r;
        r.in.triggers = true;
        r.Hang();
        CHECK(r.Run(5000) == Link::hang);
        r.in.triggers = false;
        r.Run(50);
        r.in.triggers = true;
        CHECK(r.Run(950) == Link::hang);
        r.in.triggers = false;  // too short
        r.Run(50);
        r.in.triggers = true;
        CHECK(r.Run(1000) == Link::hang && r.Run(100) == Link::lower && std::strstr(r.out.why, "asked") != nullptr);
    }
    {  // 25 s without coming up, then down; coming up starts the time over
        Rig r;
        r.Hang();
        CHECK(r.Run(20000) == Link::hang);
        r.in.me[2] += 0.5;
        CHECK(r.Run(24000) == Link::hang && r.Run(1500) == Link::lower);
        // no ground: after 40 m he is put beside the partner; the rope never drops him before that
        double z = r.in.me[2];
        bool rescue = false;
        for (int i = 0; i < 4000 && !rescue; ++i) {
            z = r.out.rope.hold[2] - (r.out.len + 0.9 - r.out.rope.rest);
            r.in.me[2] = z;
            CHECK(r.Run(50) == Link::lower);
            rescue = r.out.rescue;
        }
        CHECK(rescue && z < -25.0);
        r.in.cut = true;
        CHECK(r.Run(50) == Link::suspended && !r.out.rescue);
    }
    {  // let down onto a lip: he does not move, the rope is loose: the rescue
        Rig r;
        r.Hang();
        r.in.fresh = false;
        CHECK(r.Run(2500) == Link::lower && !r.out.rescue);
        CHECK(r.Run(1500) == Link::lower && r.out.rescue && r.out.len < 8.5f);
    }
    {  // pulled up to the edge: beside the partner; pulled and caught under it: the same
        Rig r;
        r.Hang();
        r.in.me[2] = 9.2;
        CHECK(r.Run(1000) == Link::hang && !r.out.rescue && r.Run(700) == Link::hang && r.out.rescue);
        Rig q;
        q.Hang();
        q.in.rope.rest = 4.0f;
        CHECK(q.Run(2500) == Link::hang && !q.out.rescue && q.Run(1000) == Link::hang && q.out.rescue);
    }
    {  // numbers that are none
        Rig r;
        r.Hang();
        r.in.me[2] = std::numeric_limits<double>::quiet_NaN();
        CHECK(r.Run(50) == Link::suspended && !r.out.hang);
    }
    for (int i = 0; i <= kLinkMax; ++i) CHECK(LinkName(static_cast<Link>(i))[0] != '?');
    CHECK(LinkName(static_cast<Link>(99))[0] == '?');
}

// ================================================================ the play
enum class Legs {
    steady,  // they run as the stick says, whatever happens
    fade,    // the game lets the walk fade to the speed he really makes when he is held back
    quit,    // the same, and they do not pick up again while the rope is taut
};
struct Net {
    double ms = 20, jitter = 0, loss = 0;  // one way between the host and a guest; a guest hears a guest over the host
};
struct World {
    double grade = 0;      // of the ground, up toward +x
    double cliff = 1e9;    // the ground ends here (x) ...
    double depth = 0;      // ... and goes on this far below
    double Z(double x) const { return x < cliff ? grade * x : grade * cliff - depth; }
};
struct Packet {
    double sent, at;
    double p[3];
    std::uint8_t stf[st::fun::kStfMax];
};
struct Player {
    // set by a play
    double p[3] = {};
    float mass = 100, stick = 0, stick_y = 0, run = 5;  // run: the speed of a full stick
    bool braced = false, gate = true, triggers = false;
    Legs legs = Legs::steady;
    double fps = 60;
    // the game
    double next = 0, last = 0, before[3] = {};
    float leg[2] = {}, vz = 0, v[2] = {}, ground_z = 0;
    bool in_air = false;
    Steady air{150, 60};
    // the mod
    LinkSide link[2];
    LinkOut lo[2];
    SolveState st;
    Loads L;
    Bend bend[2];
    double look[2] = {};
    double send = 0;
    std::uint16_t seq = 0;
    int hung_on = -1;
    // seen by the play
    int hangs = 0, rescues = 0;
    double peak_g = 0, landed = 0, lowest = 0;
    bool put = false;  // the rescue moved him: the next step says so
    // what he has from each other player
    struct Peer {
        std::deque<Packet> poses;       // arrived or on the way, by time sent
        double seen[3] = {}, vel[2] = {}, news = -1e9;
        bool have = false;
        st::fun::StfFrame f;
        std::uint16_t seq = 0;
    } peer[8];
};
struct Play {
    std::vector<Player> pl;
    Tune t = Preset(1, 6.0f);
    Net net;
    World w;
    HangMode hang = HangMode::full;
    std::function<void(double, Play&)> script;
    std::function<void(double, Play&)> watch;
    double secs = 10;
    std::mt19937 rng{g_seed};
    bool cable = true;  // false: nothing arrives
    // results
    double max_gap = 0;
    std::vector<double> mean, ripple, off;  // of the last 40 %: the speed, its range, the share of the time it is more than 0.15 m/s off

    void Send(int k, double now) {
        Player& me = pl[k];
        st::fun::StfFrame f;
        f.epoch = 1, f.seq = ++me.seq, f.mass = KgOut(me.mass);
        f.state = static_cast<std::uint16_t>((me.in_air ? 0 : st::fun::kStfGrounded) | (me.braced ? st::fun::kStfBraced : 0) | (me.hung_on >= 0 ? st::fun::kStfHung : 0) |
                                             (me.gate ? 0 : st::fun::kStfMenu) | (me.lo[0].held ? st::fun::kStfHeldPrev : 0) | (me.lo[1].held ? st::fun::kStfHeldNext : 0));
        for (int i = 0; i < 2; ++i) {
            st::fun::StfSide& s = i ? f.next : f.prev;
            s.exert = KgOut(me.L.exert[i]), s.resist = KgOut(me.L.resist[i]), s.len_cm = CmOut(me.lo[i].own), s.link = static_cast<std::uint8_t>(me.lo[i].state), s.e = FracOut(me.L.e[i]);
        }
        std::uniform_real_distribution<double> U(0, 1);
        for (int j = 0; j < static_cast<int>(pl.size()); ++j) {
            if (j == k) continue;
            const int hops = j == 0 || k == 0 ? 1 : 2;
            double late = 0;
            bool lost = !cable;
            for (int h = 0; h < hops; ++h) late += net.ms + net.jitter * U(rng), lost = lost || U(rng) < net.loss;
            if (lost) continue;
            Packet q{};
            q.sent = now, q.at = now + late;
            std::memcpy(q.p, me.p, sizeof(q.p));
            if (st::fun::EncodeStf(f, q.stf, sizeof(q.stf)) != st::fun::kStfHeader) CHECK(!"the frame does not fit STF1");
            pl[j].peer[k].poses.push_back(q);
        }
    }
    // Where `me` sees player k now: 100 ms and the network's delay ago, between two poses, never beyond the newest.
    void See(int k, int j, double now, double dt) {
        Player::Peer& p = pl[k].peer[j];
        const double at = now - (j == 0 || k == 0 ? 1 : 2) * net.ms - 100;
        const Packet *a = nullptr, *b = nullptr;
        for (const Packet& q : p.poses) {
            if (q.at > now) continue;
            st::fun::StfFrame f;
            if (q.sent > p.news && st::fun::DecodeStf(q.stf, st::fun::kStfHeader, f)) p.f = f, p.news = q.sent, p.have = true;
            if (q.sent <= at && (!a || q.sent > a->sent)) a = &q;
            if (q.sent > at && (!b || q.sent < b->sent)) b = &q;
        }
        if (!a && !b) return;
        double x[3];
        for (int i = 0; i < 3; ++i) x[i] = a && b ? a->p[i] + (b->p[i] - a->p[i]) * (at - a->sent) / (b->sent - a->sent) : a ? a->p[i] : b->p[i];
        const double c = std::min(1.0, dt / 0.08);
        if (dt > 0)
            for (int i = 0; i < 2; ++i) p.vel[i] += ((x[i] - p.seen[i]) / dt - p.vel[i]) * c;
        std::memcpy(p.seen, x, sizeof(x));
        while (p.poses.size() > 1 && p.poses.front().sent < at - 1500) p.poses.pop_front();
    }
    void Update(int k, double now) {
        Player& me = pl[k];
        const float dt = static_cast<float>((now - me.last) / 1000.0);
        // ---- the mod's tick
        Side s[2];
        LinkIn in[2];
        double from[2][3];
        me.air.Step(me.in_air, now);
        const float step = static_cast<float>(Dist(me.p, me.before));
        std::memcpy(me.before, me.p, sizeof(me.p));
        me.hung_on = -1;
        for (int i = 0; i < 2; ++i) {
            const int j = i ? k + 1 : k - 1;
            LinkIn& a = in[i];
            a.now_ms = now, a.dt = dt, a.rule = true, a.neighbour = j >= 0 && j < static_cast<int>(pl.size());
            std::memcpy(a.me, me.p, sizeof(me.p));
            if (!a.neighbour) {
                me.lo[i] = me.link[i].Step(t, a);
                continue;
            }
            double was[3];
            std::memcpy(was, me.peer[j].seen, sizeof(was));
            See(k, j, now, dt);
            const Player::Peer& p = me.peer[j];
            std::memcpy(from[i], p.seen, sizeof(p.seen));
            const st::fun::StfSide& his = i ? p.f.prev : p.f.next;
            const Link hl = static_cast<Link>(his.link);
            a.fresh = p.have && now - p.news <= 500.0 + net.ms;
            a.my_gate = me.gate, a.his_gate = !(p.f.state & st::fun::kStfMenu) && hl != Link::suspended;
            a.his_step = was[0] == 0 && was[1] == 0 && was[2] == 0 ? 0.0f : static_cast<float>(Dist(was, p.seen));
            a.my_step = step, a.my_speed = std::hypot(std::hypot(me.v[0], me.v[1]), me.vz);
            a.airborne = me.air.Get(), a.drop = me.ground_z - static_cast<float>(me.p[2]), a.vz = me.vz;
            a.supports = (p.f.state & st::fun::kStfGrounded) != 0 || (p.f.state & (i ? st::fun::kStfHeldNext : st::fun::kStfHeldPrev)) != 0;
            a.his_len = Tied(hl) ? CmIn(his.len_cm) : 0.0f;
            a.his_hung = hl == Link::hang || hl == Link::lower;
            a.hang = hang, a.triggers = me.triggers, a.cut = me.put;
            s[i].exert = KgIn(his.exert), s[i].resist = KgIn(his.resist), s[i].mass = KgIn(p.f.mass), s[i].e = FracIn(his.e), s[i].hung = a.his_hung && (p.f.state & st::fun::kStfHung);
            s[i].vel[0] = static_cast<float>(p.vel[0]), s[i].vel[1] = static_cast<float>(p.vel[1]);
            // the bend at the edge, looked for five times a second while one of the two is over it
            const bool over = w.depth > 0 && (me.in_air || a.his_hung);
            if (!over) me.bend[i].Reset(), me.look[i] = 0;
            if (over && now >= me.look[i]) {
                const bool above = me.p[2] > p.seen[2];
                const double(&up)[3] = above ? me.p : p.seen;
                const double(&low)[3] = above ? p.seen : me.p;
                double at[3];
                if (me.bend[i].Wants(up) && FindEdge(up, low, up[2], [&](double x, double, double* z) { return *z = w.Z(x), true; }, at)) me.bend[i].Look(true, at, up), me.look[i] = now + 200;
            }
            const double* const bend = me.bend[i].At(dt);
            Aim(s[i], me.p, p.seen, bend);
            a.d = s[i].d;
            std::memcpy(a.rope.hold, bend ? bend : p.seen, sizeof(a.rope.hold));
            a.rope.rest = bend ? static_cast<float>(Dist(a.rope.hold, p.seen)) : 0.0f;
            const LinkOut o = me.link[i].Step(t, a);
            if (o.changed && g_verbose && w.depth > 0) std::printf("    %7.0f ms p%d %s: %s (len %.2f d %.2f)\n", now, k, LinkName(o.state), o.why, o.len, a.d);
            if (o.changed && o.state == Link::hang) ++me.hangs;
            if (o.held) me.hung_on = i;
            me.lo[i] = o;
            s[i].on = o.pull, s[i].len = o.len;
        }
        me.put = false;
        Me m;
        m.mass = me.mass;
        if (now >= 1000) m.stick[0] = me.stick, m.stick[1] = me.stick_y;  // the rope is tied first
        m.braced = me.braced, m.pull[0] = me.st.pull[0], m.pull[1] = me.st.pull[1], m.tight[0] = me.st.tight[0], m.tight[1] = me.st.tight[1];
        me.L = Weigh(t, m, s, me.hung_on);
        // ---- the game's move
        const float want[2] = {m.stick[0] * me.run, m.stick[1] * me.run};
        const float real = std::hypot(me.v[0], me.v[1]), legs = std::hypot(me.leg[0], me.leg[1]);
        const bool held_back = me.legs != Legs::steady && legs > real + 0.3f && real < 4.0f;
        for (int i = 0; i < 2; ++i) {
            const float to = held_back ? me.leg[i] * real / legs : me.legs == Legs::quit && std::max(me.L.tight[0], me.L.tight[1]) > 0 && std::fabs(want[i]) > 0.1f ? me.leg[i] : want[i];
            me.leg[i] += std::clamp(to - me.leg[i], -15.0f * dt, 15.0f * dt);
        }
        const float vz_was = me.vz;
        if (!me.in_air) {
            float v[2] = {me.leg[0], me.leg[1]};
            Solve(t, m, s, me.L, dt, me.st, v);
            Clip(t, s, dt, v);
            std::memcpy(me.v, v, sizeof(v));
            for (int i = 0; i < 2; ++i) me.p[i] += v[i] * dt;
            const double z = w.Z(me.p[0]);
            if (z < me.p[2] - 0.5) me.in_air = true, me.vz = 0;
            else me.p[2] = z, me.ground_z = static_cast<float>(z);
        } else {
            for (float& l : me.leg) l = 0;
            float v[3] = {me.v[0] * std::max(0.0f, 1 - 4 * dt), me.v[1] * std::max(0.0f, 1 - 4 * dt), me.vz - 9.8f * dt};
            HangRope rope;
            bool on = false;
            for (const LinkOut& o : me.lo)
                if (o.hang) rope = o.rope, on = true;
            if (on) HangPre(t, rope, me.p, dt, v), HangClip(t, rope, me.p, dt, v);
            me.v[0] = v[0], me.v[1] = v[1];
            me.vz = std::min(0.0f, v[2]);  // the game forgets a speed upward
            for (int i = 0; i < 3; ++i) me.p[i] += v[i] * dt;
            if (me.p[0] < w.cliff && me.p[2] < w.Z(w.cliff - 1)) me.p[0] = w.cliff;  // the wall
            if (dt > 0 && vz_was < -1) me.peak_g = std::max<double>(me.peak_g, (v[2] - vz_was) / dt / 9.8);
            if (me.p[2] <= w.Z(me.p[0])) me.landed = me.vz, me.p[2] = w.Z(me.p[0]), me.in_air = false, me.vz = 0;
            me.lowest = std::min(me.lowest, me.p[2]);
            for (int i = 0; i < 2; ++i)
                if (me.lo[i].rescue) {  // beside the partner
                    const double(&to)[3] = me.peer[i ? k + 1 : k - 1].seen;
                    me.p[0] = std::min(to[0] - 0.5, w.cliff - 0.5), me.p[1] = to[1], me.p[2] = w.Z(me.p[0]);
                    me.in_air = false, me.vz = 0, me.ground_z = static_cast<float>(me.p[2]), me.put = true, ++me.rescues;
                    break;
                }
        }
        if (now >= me.send) Send(k, now), me.send = std::max(me.send + 1000.0 / 30.0, now);
        me.last = now;
    }
    void Go(const char* name) {
        g_name = name;
        const std::size_t n = pl.size();
        std::vector<std::vector<double>> tail(n);
        std::uniform_real_distribution<double> U(0, 1);
        for (std::size_t k = 0; k < n; ++k) {
            Player& a = pl[k];
            a.p[2] = w.Z(a.p[0]), a.ground_z = static_cast<float>(a.p[2]);
            std::memcpy(a.before, a.p, sizeof(a.p));
            a.next = a.last = U(rng) * 1000 / a.fps, a.send = a.next;
        }
        for (;;) {
            std::size_t k = 0;
            for (std::size_t i = 1; i < n; ++i)
                if (pl[i].next < pl[k].next) k = i;
            const double now = pl[k].next;
            if (now > secs * 1000) break;
            if (script) script(now, *this);
            Update(static_cast<int>(k), now);
            pl[k].next = now + 1000 / pl[k].fps;
            for (std::size_t i = 0; i + 1 < n; ++i) max_gap = std::max(max_gap, Dist(pl[i].p, pl[i + 1].p));
            if (now > secs * 600) tail[k].push_back(pl[k].v[0]);
            if (watch) watch(now, *this);
        }
        for (const std::vector<double>& t1 : tail) {
            double sum = 0, lo = 1e9, hi = -1e9, bad = 0;
            for (double v : t1) sum += v, lo = std::min(lo, v), hi = std::max(hi, v);
            const double m = sum / static_cast<double>(t1.size());
            for (double v : t1) bad += std::fabs(v - m) > 0.15 ? 1 : 0;
            mean.push_back(m), ripple.push_back(hi - lo), off.push_back(bad / static_cast<double>(t1.size()));
        }
        if (g_verbose) {
            std::printf("%-44s gap %5.2f v", name, max_gap);
            for (double v : mean) std::printf(" %5.2f", v);
            std::printf(" ripple");
            for (double v : ripple) std::printf(" %.2f", v);
            std::printf(" off");
            for (double v : off) std::printf(" %.0f%%", v * 100);
            std::printf("\n");
        }
    }
    // Steady. Without losses: not a tremble. When two or three frames in a row are lost the partner stands still for a moment and then
    // jumps, and whoever pulls him feels that: a short dip, at most a fifth of the time. (A pair that surges is off nearly all the time.)
    bool Calm(double tremble = 0.05, double dips = 0.21) const {
        double o = 0;
        for (double v : off) o = std::max(o, v);
        return net.loss > 0 ? o < dips : Ripple() < tremble;
    }
    double Ripple() const {
        double r = 0;
        for (double v : ripple) r = std::max(r, v);
        return r;
    }
};
// A line of players along x, `apart` metres from each other, each with his stick.
Play Line(std::initializer_list<float> sticks, double apart = 4.0) {
    Play p;
    for (float s : sticks) {
        Player a;
        a.p[0] = 20 + apart * static_cast<double>(p.pl.size()), a.stick = s;
        p.pl.push_back(a);
    }
    return p;
}
std::string Name(const char* what, const Play& p) {
    char b[160];
    std::snprintf(b, sizeof(b), "%s, %.0f ms +%.0f -%.0f%%, %.0f/%.0f fps", what, p.net.ms, p.net.jitter, p.net.loss * 100, p.pl[0].fps, p.pl[1].fps);
    return b;
}

// ---------------------------------------------------------------- two on level ground
constexpr Legs kLegs[] = {Legs::steady, Legs::fade, Legs::quit};
void PlayTwo() {
    const double tows[3] = {1.19, 1.98, 3.30};  // soft, normal, strict: one of 100 kg runs, the other of 100 kg stands
    for (int str = 0; str < 3; ++str)
        for (int bad = 0; bad < 8; ++bad)
            for (Legs legs : kLegs) {
                static constexpr double kMs[] = {20, 75, 150, 250};
                const double ms = kMs[bad / 2];
                const Net net{ms, ms > 200 ? 40. : 20., bad % 2 ? 0.05 : 0.0};
                char what[64];
                const Tune t = Preset(str, 6);
                const auto run = [&](std::initializer_list<float> sticks, const char* name) {
                    Play p = Line(sticks);
                    p.t = t, p.net = net;
                    for (Player& a : p.pl) a.legs = legs;
                    std::snprintf(what, sizeof(what), "strength %d legs %d %s", str, static_cast<int>(legs), name);
                    p.Go(Name(what, p).c_str());
                    return p;
                };
                const double wall = t.length + t.band;
                // a tow: both at the same, useful speed, whatever the network, and without a tremble
                const Play tow = run({0, 1}, "tow");
                CHECK(Near(tow.mean[0], tows[str], 0.05) && Near(tow.mean[1], tow.mean[0], 0.03) && tow.Calm());
                CHECK(tow.max_gap < wall + 0.05);
                // apart with all they have: both stand; past the wall only by what they ran before the news came
                const Play apart = run({-1, 1}, "apart");
                CHECK(std::fabs(apart.mean[0]) < 0.03 && std::fabs(apart.mean[1]) < 0.03 && apart.Calm());
                CHECK(apart.max_gap < wall + 0.05 + 2 * 5.0 * (ms + 100) / 1000 * 0.35);
                // the same way, one at half the speed: the fast one falls in with the slow one
                const Play same = run({0.5f, 1}, "same way");
                CHECK(same.mean[0] >= 2.45 && same.max_gap < wall + 0.05);
                // Legs that gave up stay a little too slow until the rope hangs loose, and only then run again. With lost frames that
                // comes back again and again: a slow creep of up to 1 m/s, always near the other's walk.
                if (legs == Legs::quit && net.loss > 0) CHECK(Near(same.mean[1], same.mean[0], 0.3) && same.Ripple() < 1.1);
                else CHECK(Near(same.mean[1], same.mean[0], 0.08) && same.Calm(0.1));
                // side by side the rope is not there at all
                const Play both = run({1, 1}, "together");
                CHECK(Near(both.mean[0], 5, 1e-3) && Near(both.mean[1], 5, 1e-3) && both.Ripple() < 1e-3);
            }
    // every frame rate, alike or not; long hitches of one of them
    for (double a : {30., 60., 144.})
        for (double b : {30., 60., 144.}) {
            Play p = Line({0, 1}), q = Line({-1, 1});
            for (Play* x : {&p, &q}) x->net = {60, 20, 0.05}, x->pl[0].fps = a, x->pl[1].fps = b;
            p.Go(Name("tow", p).c_str());
            CHECK(Near(p.mean[0], 1.98, 0.05) && Near(p.mean[1], 1.98, 0.05) && p.Calm() && p.max_gap < 7.5);
            q.Go(Name("apart", q).c_str());
            CHECK(q.Calm() && q.max_gap < 8.1);
        }
    {
        Play p = Line({0, 1});
        p.net = {60, 20, 0.05};
        int n = 0;
        p.script = [&n](double, Play& x) { if (++n % 50 == 0) x.pl[1].next += 90; };
        p.Go("tow, the runner's game hitches");
        CHECK(Near(p.mean[0], 1.98, 0.1) && p.max_gap < 7.8);
    }
    // every length; and a network no one should play on: slower to notice, but it never swings up
    for (int str = 0; str < 3; ++str)
        for (float len : {3.f, 4.f, 10.f, 15.f}) {
            Play p = Line({0, 1}, 2.5), q = Line({-1, 1}, 2.5);
            for (Play* x : {&p, &q}) x->net = {100, 20, 0.05}, x->t = Preset(str, len), x->secs = 15;
            char what[64];
            std::snprintf(what, sizeof(what), "strength %d rope %.0f m", str, len);
            p.Go(what), q.Go(what);
            const double wall = len + p.t.band;
            CHECK(Near(p.mean[0], tows[str], 0.05) && p.Calm() && p.max_gap < wall + 0.05 && q.Calm() && q.max_gap < wall + 0.8);
        }
    for (double ms : {400., 1000.}) {
        Play p = Line({0, 1}), q = Line({-1, 1});
        for (Play* x : {&p, &q}) x->net = {ms, 40, 0.05}, x->secs = 25;
        p.Go(Name("tow", p).c_str()), q.Go(Name("apart", q).c_str());
        CHECK(p.mean[0] > 0.0 && Near(p.mean[1], p.mean[0], 0.4) && p.max_gap < 9.5 && (q.Calm() || (ms > 500 && q.Ripple() < 0.8)) && q.max_gap < 7.5 + 10.0 * (ms + 100) / 1000);
    }
    // braced: the runner comes to a stop, the other does not move
    for (double ms : {20., 250.}) {
        Play p = Line({0, 1});
        p.net = {ms, 20, 0.05}, p.pl[0].braced = true;
        p.Go(Name("braced", p).c_str());
        CHECK(p.pl[0].p[0] == 20.0 && Near(p.mean[1], 0, 0.02) && p.max_gap < 7.55 && p.max_gap > 6.9);
    }
    // round and round a braced one: the rope does not slow him down, and he does not get out
    {
        Play p = Line({0, 0}, 6.0);
        p.pl[0].braced = true;
        double slow = 9;
        p.script = [&slow](double now, Play& x) {
            const double a = std::atan2(x.pl[1].p[1], x.pl[1].p[0] - 20);
            x.pl[1].stick = static_cast<float>(-std::sin(a)), x.pl[1].stick_y = static_cast<float>(std::cos(a));
            if (now > 3000) slow = std::min<double>(slow, std::hypot(x.pl[1].v[0], x.pl[1].v[1]));
        };
        p.Go("around him");
        CHECK(p.max_gap < 7.0 && slow > 4.0);
    }
}

void PlayWeights() {
    const auto tow = [](float a, float b, float sa, float sb, double ms) {
        Play p = Line({sa, sb});
        p.net = {ms, 20, 0.02}, p.pl[0].mass = a, p.pl[1].mass = b;
        char what[64];
        std::snprintf(what, sizeof(what), "%.0f kg (%.0f) and %.0f kg (%.0f)", a, sa, b, sb);
        p.Go(Name(what, p).c_str());
        CHECK(p.Calm() && Near(p.mean[0], p.mean[1], 0.05));
        return p.mean[1];
    };
    for (double ms : {20., 150., 250.}) {
        // the heavier the one who stands, the slower the tow; the heavier the one who runs, the faster
        const double h = tow(200, 100, 0, 1, ms), m = tow(130, 100, 0, 1, ms), e = tow(100, 100, 0, 1, ms), l = tow(100, 200, 0, 1, ms);
        CHECK(h > 0.3 && h + 0.4 < m && m + 0.4 < e && e + 0.3 < l && l <= 2.51);
        // both run apart: the heavier one wins, the more the heavier he is
        const double t1 = tow(120, 100, -1, 1, ms), t2 = tow(200, 100, -1, 1, ms);
        CHECK(t1 < -0.4 && t2 < t1 - 0.5);
    }
}

void PlaySlopes() {
    const auto play = [](double grade, std::initializer_list<float> sticks, double apart, const char* name) {
        Play p = Line(sticks, apart);
        p.w.grade = grade, p.net = {60, 20, 0.02};
        char what[64];
        std::snprintf(what, sizeof(what), "slope %+.1f %s", grade, name);
        p.Go(Name(what, p).c_str());
        CHECK(p.Calm());
        return p;
    };
    for (double g : {0.15, 0.3, 0.6}) {
        const Play up = play(g, {0, 1}, 4, "tow"), down = play(-g, {0, 1}, 4, "tow"), stand = play(g, {0, 0}, 7, "stand"), tug = play(g, {-1, 1}, 4, "apart");
        CHECK(up.mean[0] > 0.1 && up.mean[0] < 1.95 && down.mean[0] > 2.05 && Near(up.mean[0], up.mean[1], 0.05));
        CHECK(up.max_gap < 7.9 && down.max_gap < 8.1);
        CHECK(stand.pl[0].p[0] == 20.0 && stand.pl[1].p[0] == 27.0);  // nobody slides down because there is a rope
        CHECK(tug.mean[0] < -0.1 && tug.mean[0] > -1.0);              // the lower one wins, slowly
    }
}

// ---------------------------------------------------------------- three to eight in a line
void PlayLines() {
    struct Row {
        const char* name;
        std::vector<float> sticks;
        double v;  // at which they all go; 1 as `any`: only bounded
    };
    const Row rows[] = {
        {"3: one drags two", {0, 0, 1}, 0.44},
        {"3: the middle one stands between two", {-1, 0, 1}, 0},
        {"3: two drag one", {0, 1, 1}, 2.5},
        {"4: one cannot drag three", {0, 0, 0, 1}, 0},
        {"4: two drag two", {0, 0, 1, 1}, 2.5},
        {"4: three drag one", {0, 1, 1, 1}, 2.5},
        {"6: all", {1, 1, 1, 1, 1, 1}, 5},
        {"8: four against four", {-1, -1, -1, -1, 1, 1, 1, 1}, 0},
        {"8: five against three", {-1, -1, -1, -1, -1, 1, 1, 1}, -2.5},
        {"8: seven drag one", {0, 1, 1, 1, 1, 1, 1, 1}, 2.5},
        {"8: all", {1, 1, 1, 1, 1, 1, 1, 1}, 5},
    };
    for (const Row& row : rows)
        for (int bad = 0; bad < 8; ++bad)
            for (Legs legs : kLegs) {
                static constexpr double kMs[] = {20, 60, 125, 250};  // to the host; a guest hears a guest twice as late
                const double ms = kMs[bad / 2];
                Play p;
                for (float s : row.sticks) {
                    Player a;
                    a.p[0] = 20 + 5.0 * static_cast<double>(p.pl.size()), a.stick = s, a.legs = legs, a.fps = p.pl.size() % 3 == 0 ? 60 : p.pl.size() % 3 == 1 ? 144 : 30;
                    p.pl.push_back(a);
                }
                p.net = {ms, 20, bad % 2 ? 0.02 : 0.0}, p.secs = 20;
                char what[96];
                std::snprintf(what, sizeof(what), "%s, legs %d", row.name, static_cast<int>(legs));
                p.Go(Name(what, p).c_str());
                const bool far_off = ms > 60 && legs == Legs::quit;  // half a second of delay and legs that give up: it may surge
                for (double v : p.mean) CHECK(Near(v, row.v, far_off ? 0.9 : 0.2));
                if (!far_off) CHECK(p.Calm(0.3) || (ms > 125 && p.pl.size() == 8 && p.Ripple() < 0.8));  // eight at 600 ms from each other take longer to settle
                CHECK(p.max_gap < 7.55 + 2 * 5.0 * (2 * ms + 100) / 1000 * 0.35);
            }
    // Anything at all: eight who run about, stop, brace and open menus, of any weight, in the plane.
    for (unsigned seed = 1; seed <= 12; ++seed) {
        Play p;
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> U(0, 1);
        for (int i = 0; i < 8; ++i) {
            Player a;
            a.p[0] = 20 + 4.0 * i, a.mass = 80 + 150 * U(rng), a.legs = kLegs[seed % 3], a.fps = i % 3 == 0 ? 30 : i % 3 == 1 ? 60 : 144;
            p.pl.push_back(a);
        }
        p.net = {20 + 100.0 * U(rng), 40, 0.05}, p.t = Preset(static_cast<int>(seed % 3), 6), p.secs = 40, p.rng.seed(seed);
        double next = 0, fastest = 0;
        p.script = [&](double now, Play& q) {
            for (const Player& a : q.pl) fastest = std::max<double>(fastest, std::hypot(a.v[0], a.v[1]));
            if (now < next) return;
            next = now + 300;
            Player& a = q.pl[static_cast<std::size_t>(U(rng) * 7.999f)];
            const float ang = 6.2832f * U(rng), size = U(rng) < 0.3f ? 0.0f : 0.3f + 0.7f * U(rng);
            a.stick = size * std::cos(ang), a.stick_y = size * std::sin(ang), a.braced = U(rng) < 0.15f;
            for (Player& b : q.pl) b.gate = true;
            if (seed % 2) a.gate = U(rng) > 0.1f;
        };
        p.Go(Name("eight at random", p).c_str());
        if (seed % 2 == 0) CHECK(p.max_gap < 6 + p.t.band + 2 * 5.0 * (2 * p.net.ms + 180) / 1000);
        CHECK(fastest < 5.0 + p.t.vcap + 2 * p.t.vrec + 0.01);
        for (const Player& a : p.pl) CHECK(std::isfinite(a.p[0]) && std::isfinite(a.p[1]) && std::isfinite(a.p[2]));
    }
}

// They let go: they stop, and nothing pulls them back together. No spring.
void PlayRelease() {
    for (double ms : {20., 100., 250.})
        for (int kind = 0; kind < 2; ++kind) {
            Play p = kind ? Line({0, 1}) : Line({-1, 1});
            p.net = {ms, 20, 0.05};
            double at = 0, rest = 1e9;
            p.script = [&](double now, Play& q) {
                if (now < 5000) {
                    at = q.pl[1].p[0] - q.pl[0].p[0];
                    return;
                }
                q.pl[0].stick = q.pl[1].stick = 0;
                rest = std::min(rest, q.pl[1].p[0] - q.pl[0].p[0]);
            };
            p.Go(Name(kind ? "a tow, then he stops" : "apart, then both let go", p).c_str());
            CHECK(p.mean[0] == 0.0 && p.mean[1] == 0.0 && p.Ripple() == 0.0);
            if (g_verbose) std::printf("    from %.2f to %.2f\n", at, rest);
            // What is left is the delay itself: each still feels the other's last pull (2 m/s) until the news comes that he let go.
            CHECK(at > 5.5 && rest > at - (kind ? 0.25 + 2.0 * (ms + 100) / 1000 : 0.15 + 2 * 2.0 * (ms + 40) / 1000));
        }
    // the news stops while they pull: half a second later there is no rope
    Play p = Line({0, 1});
    p.net = {60, 20, 0};
    double gone = 0;
    p.script = [&](double now, Play& q) {
        if (now > 5000) q.cable = false;
        if (!gone && q.pl[0].lo[1].state == Link::suspended && q.pl[1].lo[0].state == Link::suspended && now > 5000) gone = now;
    };
    p.Go("the link goes down");
    CHECK(gone > 5300 && gone < 5800 && p.mean[0] == 0.0 && Near(p.mean[1], 5, 1e-3));
}

// ---------------------------------------------------------------- over the edge of a cliff of 20 m
struct Cliff {
    double ms = 60;
    double back = 1.5;                  // how far from the edge the one on top stands
    float top_kg = 100, low_kg = 100;
    bool braced = true;
    HangMode hang = HangMode::full;
    double fps = 60;
    float haul = 0;                     // from 6 s on he walks away from the edge
    double down = 0, cable = 0, menu = 0;  // when (ms): the hanging one asks to be let down, the link goes, the other opens a menu
    float held = -1;                    // out: how deep he hung at 5.5 s, m
    int state5 = 0;                     // out: his rope's state then
    Play p;
    void Go(const char* name) {
        p = Line({0, 0});
        p.w.cliff = 100, p.w.depth = 20, p.secs = 22, p.hang = hang, p.net = {ms, 20, 0.02};
        Player &a = p.pl[0], &b = p.pl[1];
        a.p[0] = 100 - back, b.p[0] = 98.5, a.p[1] = 0.8, a.mass = top_kg, b.mass = low_kg, a.braced = braced, a.fps = b.fps = fps;
        b.triggers = true;  // he grips both while he slips
        double say = 0;
        p.script = [this, say](double now, Play& q) mutable {
            Player &x = q.pl[0], &y = q.pl[1];
            y.stick = now > 1000 && !y.in_air && y.p[2] > -1 && y.lowest > -0.1 ? 1.0f : 0.0f;
            if (now > 3000) y.triggers = down > 0 && now > down;
            if (haul > 0 && now > 6000) x.braced = false, x.stick = y.rescues ? 0.0f : -haul;
            if (cable > 0 && now > cable) q.cable = false;
            if (menu > 0 && now > menu) x.gate = false;
            if (held < 0 && now > 5500) held = static_cast<float>(-y.p[2]), state5 = static_cast<int>(y.lo[0].state);
            if (g_verbose && now > say) say += 1000, std::printf("    %5.1f s top x %.2f v %.2f | low x %.2f z %.2f\n", now / 1000, x.p[0], x.v[0], y.p[0], y.p[2]);
        };
        p.Go(Name(name, p).c_str());
        if (g_verbose) std::printf("    held at %.2f, peak %.1f g, landed at %.1f m/s, hangs %d, rescues %d, lowest %.2f\n", held, b.peak_g, b.landed, b.hangs, b.rescues, b.lowest);
        CHECK(a.p[2] == 0.0);  // whatever happens, the one on top stays on top
    }
    const Player& Low() const { return p.pl[1]; }
};
void PlayCliff() {
    for (double ms : {20., 60., 150., 250.})
        for (double fps : {30., 60., 144.}) {
            Cliff c;
            c.ms = ms, c.fps = fps;
            c.Go("braced, he hangs");
            CHECK(c.state5 == static_cast<int>(Link::hang) && c.held > 4.5f && c.held < 5.6f && c.Low().peak_g < 6 && c.Low().rescues == 0);
            CHECK(Near(-c.Low().p[2], c.held, 0.05) && c.p.pl[0].p[0] == 98.5);  // for good, and without a tremble
        }
    {  // not braced: slowly to the edge, not over it; the other goes down with it
        Cliff c;
        c.back = 4, c.braced = false;
        c.Go("not braced");
        CHECK(c.state5 == static_cast<int>(Link::hang) && c.p.pl[0].p[0] > 99.0 && c.p.pl[0].p[0] < 100.0 && Near(-c.Low().p[2], 6, 0.6));
        Cliff l;
        l.back = 4, l.braced = false, l.low_kg = 60;
        l.Go("not braced, a light one");
        CHECK(l.p.pl[0].p[0] == 96.0 && l.held > 2.0f && l.held < 3.2f);
    }
    // he walks away from the edge: up he comes, and stands beside him
    for (double ms : {20., 150., 250.})
        for (float haul : {0.7f, 1.0f}) {
            Cliff c;
            c.ms = ms, c.haul = haul;
            c.Go("pulled up");
            CHECK(c.held > 4.5f && c.Low().rescues == 1 && c.Low().p[2] == 0.0 && c.Low().hangs == 1);
        }
    {  // too heavy
        Cliff c;
        c.haul = 1, c.low_kg = 190;
        c.Go("too heavy to pull up");
        CHECK(c.Low().rescues == 0 && c.Low().p[2] < -4.4 && c.p.pl[0].p[0] < 98.6);
    }
    // let down: when he asks, when the link goes, when the other opens a menu, and when holding is not allowed at all
    for (int why = 0; why < 4; ++why) {
        Cliff c;
        if (why == 0) c.down = 6000;
        if (why == 1) c.cable = 6000;
        if (why == 2) c.menu = 6000;
        if (why == 3) c.hang = HangMode::lower;
        static constexpr const char* kWhy[] = {"he asks to be let down", "the link goes", "the other opens a menu", "never held, only let down"};
        c.Go(kWhy[why]);
        CHECK(c.Low().p[2] == -20.0 && c.Low().landed > -2.0 && c.Low().landed < -1.0 && c.Low().peak_g < 6 && c.Low().rescues == 0);
        CHECK((why == 3) == (c.Low().hangs == 0));
    }
    {  // the link goes while he falls, the rope still loose
        Cliff c;
        c.back = 0.5, c.cable = 1400;
        c.Go("the link goes before he falls");
        CHECK(c.Low().landed > -2.0 && c.Low().peak_g < 6);
        Cliff n;
        n.hang = HangMode::none;
        n.Go("no rope for the falling one");
        CHECK(n.Low().landed < -15 && n.Low().hangs == 0 && n.Low().p[2] == -20.0);
    }
    // both over the edge: whoever still stood when the other fell lets him down, and neither hangs on the other for good
    for (double later : {0.6, 3.0}) {
        Play p = Line({1, 1});
        p.pl[0].p[0] = 98.5 - later, p.pl[1].p[0] = 98.5, p.w.cliff = 100, p.w.depth = 20, p.net = {60, 20, 0}, p.secs = 25;
        p.script = [](double, Play& q) {
            for (Player& a : q.pl) a.stick = a.p[2] > -1 ? 1.0f : 0.0f;
        };
        p.Go("both fall");
        if (g_verbose) std::printf("    landed at %.1f and %.1f m/s\n", p.pl[0].landed, p.pl[1].landed);
        CHECK(p.pl[0].p[2] == -20.0 && p.pl[1].p[2] == -20.0 && p.pl[1].landed > -2.0);
        if (later > 1) CHECK(p.pl[0].landed < -15);
    }
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-v") == 0) g_verbose = true;
        if (std::strcmp(argv[i], "-s") == 0 && i + 1 < argc) g_seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
    }
    TestTune();
    TestSmall();
    TestSolve();
    TestFeel();
    TestEdge();
    TestMoon();
    TestHangSteps();
    TestLink();
    PlayTwo();
    PlayWeights();
    PlaySlopes();
    PlayLines();
    PlayRelease();
    PlayCliff();
    std::printf("tether_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
