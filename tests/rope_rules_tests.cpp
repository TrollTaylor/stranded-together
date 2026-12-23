// The drawn rope (native/mod/rope_rules.hpp): the players' waists, the rope's motion, the model's joints on the curve, when it is
// drawn. No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "rope_rules.hpp"

using namespace st::roperules;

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

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
const Body kNoBody;

double Dist(const V& a, const V& b) { return Len(a - b); }
// A standing player: hips 1 m up, facing `yaw` (0: +Y).
Waist Stand(double x, double y, double z, double yaw) {
    const V f{-std::sin(yaw), std::cos(yaw), 0}, r{std::cos(yaw), std::sin(yaw), 0}, hips{x, y, z + 1.0};
    Waist w;
    CHECK(MakeWaist(hips, hips + V{0, 0, 0.3}, hips + r * 0.09, hips - r * 0.09, 0.06, &w));
    CHECK(Dist(w.fwd, f) < 1e-9 && Dist(w.right, r) < 1e-9);
    return w;
}
void Flat(Rope& r, double z) {
    for (double& g : r.ground) g = z;
}
void Run(Rope& r, const V& a, const V& b, double len, double seconds, double fps, double ground) {
    for (int i = 0; i < static_cast<int>(seconds * fps); ++i) {
        Flat(r, ground);
        Step(r, a, b, len, 1.0 / fps, kNoBody, kNoBody);
    }
}

void TestWaist() {
    Waist w;
    CHECK(!MakeWaist(V{}, V{0, 0, 0}, V{0.1, 0, 0}, V{-0.1, 0, 0}, 0, &w));  // no spine
    CHECK(!MakeWaist(V{}, V{0, 0, 0.3}, V{0, 0, 0}, V{0, 0, 0}, 0, &w));     // no legs
    CHECK(!MakeWaist(V{}, V{0, 0, 0.3}, V{0, 0, 0.1}, V{0, 0, -0.1}, 0, &w));  // the legs in the spine's line
    CHECK(!MakeWaist(V{kNan, 0, 0}, V{0, 0, 0.3}, V{0.1, 0, 0}, V{-0.1, 0, 0}, 0, &w));
    CHECK(!MakeWaist(V{}, V{0, 0, 5}, V{0.1, 0, 0}, V{-0.1, 0, 0}, 0, &w));
    const Look k;
    w = Stand(0, 0, 0, 0.7);
    // the knot is on the side that looks at the other one, from all around
    for (int i = 0; i < 36; ++i) {
        const double a = i * kPi / 18;
        const V to = w.c + V{std::cos(a), std::sin(a), 0.2} * 5.0;
        const double t = AimAngle(w, k, to, 9.0);
        const V at = TiePoint(w, k, t), out = BeltOut(w, k, t);
        CHECK(std::isfinite(t) && Dot(out, V{std::cos(a), std::sin(a), 0}) > 0.999);
        CHECK(Dist(at, to) < Dist(w.c, to) && Dist(at, w.c) > std::min(k.side, k.front) && Dist(at, w.c) < std::max(k.side, k.front) + k.out + 1e-6);
    }
    CHECK(AimAngle(w, k, w.c + V{0, 0, 4}, 1.25) == 1.25);  // straight above: it stays where it is
    CHECK(AimAngle(w, k, V{kNan, 0, 0}, 1.25) == 1.25);
    // the knot turns the short way round, at a bounded speed, and arrives
    double t = 3.0;
    for (int i = 0; i < 240; ++i) {
        const double n = TurnTo(t, -3.0, 1.0 / 60);
        CHECK(std::fabs(WrapAngle(n - t)) <= 5.0 / 60 + 1e-9 && std::fabs(WrapAngle(n)) > 2.9);
        t = n;
    }
    CHECK(std::fabs(WrapAngle(t + 3.0)) < 0.01);
}

void TestSlack() {
    for (double fps : {30.0, 60.0, 144.0})
        for (double len : {4.0, 6.0, 15.0})
            for (double part : {0.3, 0.6, 0.9}) {
                Rope r;
                const V a{100000, -5000, 51}, b{100000 + len * part, -5000, 51.2};
                Step(r, a, b, len, 1 / fps, kNoBody, kNoBody);
                CHECK(r.live && r.resets == 1);
                Run(r, a, b, len, 4, fps, 50);
                CHECK(Dist(r.p[0], a) < 1e-9 && Dist(r.p[kNodes - 1], b) < 1e-9);
                const double l = Length(r);
                if (std::fabs(l - len) > 0.03 * len) std::printf("slack fps %.0f len %.0f part %.1f: %.3f m\n", fps, len, part, l);
                CHECK(std::fabs(l - len) <= 0.03 * len);
                double low = 1e9, fast = 0;
                for (int i = 0; i < kNodes; ++i) low = std::min(low, r.p[i].z), fast = std::max(fast, Len(r.v[i]));
                CHECK(low >= 50 + kRopeRadius - 1e-9);
                if (len * (1 - part) > 1.7) CHECK(low < 50.05);  // enough of it to reach the ground: it lies there
                // and it lies still
                const Rope before = r;
                Run(r, a, b, len, 0.5, fps, 50);
                double moved = 0;
                for (int i = 0; i < kNodes; ++i) moved = std::max(moved, Dist(before.p[i], r.p[i]));
                if (moved > 0.03) std::printf("slack fps %.0f len %.0f part %.1f: moved %.3f m\n", fps, len, part, moved);
                CHECK(moved <= 0.03);
            }
}
void TestTaut() {
    for (double fps : {30.0, 60.0, 144.0})
        for (double gap : {6.0, 7.4, 20.0}) {
            Rope r;
            const V a{0, 0, 1}, b{gap * 0.6, gap * 0.8, 1};
            Step(r, a, b, 6, 1 / fps, kNoBody, kNoBody);
            Run(r, a, b, 6, 3, fps, 0);
            double off = 0;
            for (int i = 0; i < kNodes; ++i) off = std::max(off, Dist(r.p[i], Mix(a, b, i / (kNodes - 1.0))));
            if (off > 0.3) std::printf("taut fps %.0f gap %.1f: off the line %.3f m\n", fps, gap, off);
            CHECK(off < 0.03 * gap);
            CHECK(std::fabs(Length(r) - gap) < 0.01 * gap);
        }
    // over a ridge: it goes over it, not through it
    Rope r;
    const V a{0, 0, 1}, b{8, 0, 1};
    for (int i = 0; i < 240; ++i) {
        for (int k = 0; k < kNodes; ++k) r.ground[k] = std::fabs(r.p[k].x - 4) < 1 ? 2.0 : 0.0;
        Step(r, a, b, 6, 1.0 / 60, kNoBody, kNoBody);
    }
    for (int k = 0; k < kNodes; ++k) CHECK(std::fabs(r.p[k].x - 4) >= 1 || r.p[k].z > 1.99);
}
// A cliff at x = 0: the ground is 50 m high before it and 38 m behind it.
double Cliff(const V& p) { return p.x < 0 ? 50.0 : 38.0; }
void Rays(Rope& r) {
    for (int i = 0; i < kNodes; ++i) r.ground[i] = r.p[i].z > Cliff(r.p[i]) - 1.0 ? Cliff(r.p[i]) : kNoGround;
}
double ToCurve(const Rope& r, const V& at) {
    double best = 1e9;
    for (int i = 1; i < kNodes; ++i) {
        const V d = r.p[i] - r.p[i - 1];
        const double u = std::min(1.0, std::max(0.0, Dot(at - r.p[i - 1], d) / std::max(1e-12, Dot(d, d))));
        best = std::min(best, Dist(Mix(r.p[i - 1], r.p[i], u), at));
    }
    return best;
}
void TestUnder() {
    const V up{-2, 0, 51}, edge{0.1, 0, 50.1};
    CHECK(Under(up, V{0.4, 0, 45}, edge, false) && Under(V{0.4, 0, 45}, up, edge, false));  // he hangs
    CHECK(!Under(up, V{4, 0, 51}, edge, true));                                             // both on top of something
    CHECK(!Under(up, V{0.4, 0, 50.9}, edge, false));                                        // he only just jumped
    CHECK(Under(up, V{-0.3, 0, 45}, edge, false));                                          // he swung in under the edge
    CHECK(Under(V{0.1, 0, 51}, V{0.1, 0, 45}, edge, false));                                // straight above him
    CHECK(!Under(V{-2, 0, 45}, V{2, 0, 44}, edge, true));                                   // both below it: it is not theirs
    CHECK(!Under(up, V{kNan, 0, 45}, edge, true) && !Under(up, V{0.4, 0, 45}, V{0, kNan, 0}, true));
    const V bend{0.4, 0, 50.1}, on = DrawnEdge(bend, up);
    CHECK(std::fabs(on.x - 0.08) < 1e-9 && on.z == bend.z && Dist(DrawnEdge(bend, V{0.3, 0, 51}), V{0.3, 0, 50.1}) < 1e-9);
}
void TestOverEdge() {
    const V edge{0.1, 0, 50.1};
    for (double fps : {30.0, 60.0, 144.0}) {
        // He walks off the edge, falls, hangs, is hauled up and stands on top again; the partner goes back 4 m for it.
        Rope r;
        Edge e;
        double shown = 0, biggest = 0, away = 0, under = 0;
        unsigned came = 0, went = 0, hung = 0;
        const double len = 6, dt = 1.0 / fps;
        V before[kNodes];
        for (int i = 0; i < static_cast<int>(16 * fps); ++i) {
            const double t = i * dt;
            V a{-2, 0, 51}, b{-1, 0, 51};
            if (t > 2) b.x = std::min(0.4, -1 + 3 * (t - 2));
            const double fall = t - 2.6, want_z = fall > 0 ? std::max(51 - 4.9 * fall * fall, 46.0) : 51.0;
            b.z = want_z;
            if (t > 6) a.x = std::max(-6.6, -2 - 1.0 * (t - 6)), b.z = std::min(51.0, 46 + 1.0 * (t - 6));
            if (b.z >= 50.95 && t > 6) b.x = std::max(-1.0, 0.4 - 1.0 * (t - 11));
            const bool was = e.on;
            StepEdge(e, &edge, r, a, b, shown, dt);
            came += !was && e.on, went += was && !e.on;
            const double path = Path(e, a, b);
            StepLen(shown, len, path, true, dt);
            Step(r, a, b, shown, dt, kNoBody, kNoBody, e);
            Rays(r);
            CHECK(r.resets == 1);
            if (e.on) {
                away = std::max(away, Dist(e.at, edge) < 1e-9 ? ToCurve(r, edge) : 0.0);  // (it was glided to)
                // nothing of the upper part goes into the ground behind the edge
                for (int k = 0; k < kNodes; ++k)
                    if (r.p[k].x < 0 && k < e.node - 1) under = std::max(under, 50.0 - r.p[k].z);
                hung += t > 4 && t < 6 && std::fabs(Length(r) - std::max(shown, path)) < 0.05 * len;
                // tight, the part he hangs on is a straight line
                if (t > 4 && t < 6)
                    for (int k = static_cast<int>(e.node) + 2; k < kNodes; ++k) {
                        const V d = b - edge, q = r.p[k] - edge;
                        CHECK(Len(q - d * (Dot(q, d) / Dot(d, d))) < 0.12);
                    }
            }
            if (i > 0)
                for (int k = 0; k < kNodes; ++k) biggest = std::max(biggest, Dist(before[k], r.p[k]) / dt);
            std::memcpy(before, r.p, sizeof(before));
        }
        if (came != 1 || went != 1 || away > 0.08 || under > 0.35 || biggest > 20)
            std::printf("edge fps %.0f: came %u went %u, off the edge %.3f m, in the ground %.3f m, fastest %.1f m/s\n", fps, came, went, away, under, biggest);
        CHECK(came == 1 && went == 1);  // no coming and going
        CHECK(away <= 0.08 && under <= 0.35);  // (a point that slides in from below is lifted out in a moment)
        CHECK(biggest <= 20);  // the fall itself is 10 m/s: nothing jumps
        CHECK(hung > fps);
    }
    // a place of the edge that moves, or is lost, is followed without a jump; tight, it comes back to the straight line
    Rope r;
    Edge e;
    const V a{-2, 0, 51}, b{0.4, 0, 45}, moved{0.1, 1.5, 50.1};
    for (int i = 0; i < 120; ++i) StepEdge(e, &edge, r, a, b, 5, 1.0 / 60), Step(r, a, b, 5, 1.0 / 60, kNoBody, kNoBody, e);
    CHECK(e.on && Dist(e.at, edge) < 1e-9);
    for (const V* want : {&moved, static_cast<const V*>(nullptr)}) {
        for (int i = 0; i < 120; ++i) {
            const V at = e.at;
            const bool on = e.on;
            StepEdge(e, want, r, a, b, 5, 1.0 / 60);
            if (on && e.on) CHECK(Dist(at, e.at) <= 6.0 / 60 + 1e-9);
            if (on && !e.on) CHECK(Len(Cross(at - a, b - a)) / Len(b - a) < 0.12);  // it left from the straight line
            Step(r, a, b, 5, 1.0 / 60, kNoBody, kNoBody, e);
        }
        CHECK(e.on == (want != nullptr) && (!want || Dist(e.at, moved) < 1e-9));
    }
    // he hung and is put beside the one on top, at once or in a few steps as another game sees it: the rope lies between the two in
    // the next frame, and does not run out to the edge and back
    for (const int steps : {1, 2, 6}) {
        Rope p;
        Edge g;
        const V up{-6.6, 0, 51}, hang{0.4, 0, 49.5}, beside{-5.2, 0, 51};
        for (int i = 0; i < 120; ++i) StepEdge(g, &edge, p, up, hang, 7.2, 1.0 / 60), Step(p, up, hang, 7.2, 1.0 / 60, kNoBody, kNoBody, g);
        CHECK(g.on);
        for (int i = 1; i <= steps; ++i) {
            const V now = Mix(hang, beside, static_cast<double>(i) / steps);
            StepEdge(g, &edge, p, up, now, 7.2, 1.0 / 60), Step(p, up, now, 7.2, 1.0 / 60, kNoBody, kNoBody, g);
        }
        CHECK(!g.on);
        for (int i = 0; i < 12; ++i) StepEdge(g, &edge, p, up, beside, 7.2, 1.0 / 60), Step(p, up, beside, 7.2, 1.0 / 60, kNoBody, kNoBody, g), Rays(p);
        double far = -100;
        for (const V& q : p.p) far = std::max(far, q.x);
        CHECK(!g.on && far < -2.0);
    }
    // a slack rope stays on the edge while they both stand, the loose part with the upper one
    Rope s;
    Edge f;
    const V low{3, 0, 39};
    double shown = 0;
    for (int i = 0; i < 600; ++i) {
        StepEdge(f, &edge, s, a, low, shown, 1.0 / 60);
        StepLen(shown, 18, Path(f, a, low), true, 1.0 / 60);
        Step(s, a, low, shown, 1.0 / 60, kNoBody, kNoBody, f);
        Rays(s);
    }
    CHECK(f.on && f.top > 0.99 && ToCurve(s, edge) < 0.08 && std::fabs(shown - 18) < 1e-9);
    double on_top = 0;
    for (int k = 1; k < static_cast<int>(f.node); ++k) {
        on_top += Dist(s.p[k], s.p[k - 1]);
        CHECK(s.p[k].z > 49.99);
    }
    CHECK(on_top > 5);
    // what is not a number changes nothing
    const Edge was = f;
    StepEdge(f, &edge, s, V{kNan, 0, 0}, low, 18, 0.016);
    StepEdge(f, &edge, s, a, low, 18, kNan);
    CHECK(std::memcmp(&was, &f, sizeof(f)) == 0);
    // a bone of the model reaches over the edge, and the ends that moved on leave the edge alone
    Shape sh;
    for (int i = 0; i < kNodes; ++i) sh.p[i] = r.p[i];
    sh.edge = 20;
    sh.a = Stand(-2, 0, 50, 0), sh.b = Stand(0.4, 0, 44, 0);
    const V at = sh.p[20];
    MoveEnds(sh, Stand(-2.1, 0, 50, 0), Stand(0.4, 0, 43.8, 0));
    CHECK(Dist(sh.p[20], at) < 1e-9);
}
void TestLen() {
    double now = 0;
    StepLen(now, 6, 3, true, 0.016);
    CHECK(now == 6);  // the first time at once
    // at rest it is given out as he walks away, at 3 m/s at most, and is never tight for long
    for (int i = 0; i < 600; ++i) {
        const double was = now, path = 3 + i * 0.02;
        StepLen(now, 6, path, false, 0.016);
        CHECK(now >= was - 1e-12 && now - was <= 3 * 0.016 + 1e-9 && now >= std::min(path + 0.1, 1e9));
    }
    // tied again: it comes in, to the pull's word
    for (int i = 0; i < 600; ++i) {
        const double was = now;
        StepLen(now, 6, 5, true, 0.016);
        CHECK(was - now <= 3 * 0.016 + 1e-9);
    }
    CHECK(std::fabs(now - 6) < 1e-9);
    StepLen(now, kNan, 5, true, 0.016);
    StepLen(now, 6, kNan, false, 0.016);
    CHECK(std::fabs(now - 6) < 1e-9);
}
void TestMoving() {
    // two players run about: the ends are always held, the rope never stretches much and never leaves for the sky
    for (double fps : {30.0, 60.0, 144.0}) {
        Rope r;
        for (int i = 0; i < static_cast<int>(12 * fps); ++i) {
            const double t = i / fps;
            const V a{5 * std::sin(t), 3 * std::cos(1.7 * t), 1 + 0.05 * std::sin(9 * t)}, b{-2 * std::cos(1.3 * t), 2 * std::sin(0.9 * t), 1.1};
            Body ba, bb;
            ba.on = bb.on = true, ba.c = a, bb.c = b, ba.top = a.z, bb.top = b.z;
            Flat(r, 0);
            Step(r, a, b, 9, 1 / fps, ba, bb);
            CHECK(Dist(r.p[0], a) < 1e-9 && Dist(r.p[kNodes - 1], b) < 1e-9);
            const double l = Length(r);
            CHECK(l < 9 * 1.12);
            for (const V& p : r.p) CHECK(Finite(p) && p.z > -0.01 && p.z < 2.5);
        }
        CHECK(r.resets == 1);
    }
    // an end that jumps starts it anew; what is not a number changes nothing
    Rope r;
    Step(r, V{0, 0, 1}, V{3, 0, 1}, 6, 0.016, kNoBody, kNoBody);
    Step(r, V{0, 0, 1}, V{3.5, 0, 1}, 6, 0.016, kNoBody, kNoBody);
    CHECK(r.resets == 1);
    Step(r, V{0, 0, 1}, V{50, 0, 1}, 6, 0.016, kNoBody, kNoBody);
    CHECK(r.resets == 2 && Dist(r.p[kNodes - 1], V{50, 0, 1}) < 1e-9);
    const Rope before = r;
    Step(r, V{kNan, 0, 1}, V{50, 0, 1}, 6, 0.016, kNoBody, kNoBody);
    Step(r, V{0, 0, 1}, V{50, 0, 1}, kNan, 0.016, kNoBody, kNoBody);
    Step(r, V{0, 0, 1}, V{50, 0, 1}, 6, kNan, kNoBody, kNoBody);
    CHECK(std::memcmp(&before, &r, sizeof(r)) == 0);
    // both ends in one place, and no time at all
    Rope e;
    for (int i = 0; i < 200; ++i) Step(e, V{1, 1, 1}, V{1, 1, 1}, 6, i % 7 ? 0.016 : 0.0, kNoBody, kNoBody);
    for (const V& p : e.p) CHECK(Finite(p));
    // it does not lie in a body
    Rope c;
    Body ba;
    ba.on = true, ba.c = V{0, 0, 1}, ba.top = 1.0;
    for (int i = 0; i < 300; ++i) {
        Flat(c, 0);
        Step(c, V{0.2, 0, 1}, V{-3, 0, 1}, 6, 1.0 / 60, ba, kNoBody);
    }
    for (int i = 1; i < kNodes - 1; ++i) CHECK(c.p[i].z > ba.top || std::hypot(c.p[i].x, c.p[i].y) > ba.r - 1e-6);
}

Shape MakeShape(const Rope& r, const Waist& a, const Waist& b, double len) {
    Shape s;
    for (int i = 0; i < kNodes; ++i) s.p[i] = r.p[i];
    s.len = len, s.a = a, s.b = b;
    s.angle_a = AimAngle(a, s.look, b.c, 0), s.angle_b = AimAngle(b, s.look, a.c, 0);
    s.span = SpanBones(len, s.look, 0);
    return s;
}
struct Mat {
    double m[4][4];  // rows: the bone's x, y, z axes (scaled), then its place
};
V Row(const Mat& m, int r) { return V{m.m[r][0], m.m[r][1], m.m[r][2]}; }
// The game's own step (ds.exe 0x141D8AA20): scale * rotation * place * the joint before, in float.
void Compose(const Local (&l)[kJoints], Mat (&out)[kJoints]) {
    float par[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
    for (unsigned j = 0; j < kJoints; ++j) {
        const float X = l[j].q[0], Y = l[j].q[1], Z = l[j].q[2], W = l[j].q[3], s = l[j].s;
        const float a[4][3] = {{(1 - 2 * (Y * Y + Z * Z)) * s, 2 * (X * Y + Z * W) * s, 2 * (X * Z - Y * W) * s},
                               {2 * (X * Y - Z * W) * s, (1 - 2 * (X * X + Z * Z)) * s, 2 * (Y * Z + X * W) * s},
                               {2 * (X * Z + Y * W) * s, 2 * (Y * Z - X * W) * s, (1 - 2 * (X * X + Y * Y)) * s},
                               {l[j].t[0], l[j].t[1], l[j].t[2]}};
        float n[4][3];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 3; ++c) n[r][c] = a[r][0] * par[0][c] + a[r][1] * par[1][c] + a[r][2] * par[2][c] + (r == 3 ? par[3][c] : 0);
        std::memcpy(par, n, sizeof(par));
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) out[j].m[r][c] = c < 3 ? n[r][c] : r == 3;
    }
}

void TestJoints() {
    static Mat m[kJoints];
    static Local l[kJoints];
    const Look k;
    for (double len : {3.0, 6.0, 15.0})
        for (double gap : {1.0, 0.6 * len, 1.2 * len}) {
            const Waist a = Stand(70000, 300, 20, 0.4), b = Stand(70000 + gap, 300, 20.5, 2.5);
            Shape s;
            s.angle_a = AimAngle(a, k, b.c, 0), s.angle_b = AimAngle(b, k, a.c, 0);
            const V ta = TiePoint(a, k, s.angle_a), tb = TiePoint(b, k, s.angle_b);
            Rope r;
            for (int i = 0; i < 120; ++i) Step(r, ta, tb, len, 1.0 / 60, kNoBody, kNoBody);
            s = MakeShape(r, a, b, len);
            const V origin{70000, 300, 21};
            CHECK(Joints(s, origin, l));
            Compose(l, m);
            // the span starts at one knot and ends at the other
            const V first = Row(m[SpanFirstJoint()], 3) + origin, last = Row(m[SpanLastJoint(s.span)], 3) + origin;
            CHECK(Dist(first, ta) < 0.005 && Dist(last, tb) < 0.005);
            const unsigned gone = SpanLastJoint(s.span) + kBeltBones + kTailBones;  // the first bone that is not used
            CHECK(gone <= kJoints - kEndPiece);
            V px{};
            double drawn = 0;
            for (unsigned j = kFirstBone; j < kJoints; ++j) {
                const V x = Row(m[j], 0), y = Row(m[j], 1), z = Row(m[j], 2), t = Row(m[j], 3);
                CHECK(Finite(x) && Finite(y) && Finite(z) && Finite(t));
                CHECK(std::fabs(l[j].q[0] * l[j].q[0] + l[j].q[1] * l[j].q[1] + l[j].q[2] * l[j].q[2] + l[j].q[3] * l[j].q[3] - 1) < 1e-4);
                const V ux = Unit(x, V{}), uy = Unit(y, V{}), uz = Unit(z, V{});
                CHECK(std::fabs(Dot(ux, uy)) < 1e-3 && std::fabs(Dot(ux, uz)) < 1e-3 && Dot(Cross(ux, uy), uz) > 0.99);
                CHECK(std::fabs(Len(x) - Len(y)) < 0.01 * Len(y));
                if (j >= gone) {
                    CHECK(Len(y) < 0.003 && Dist(t + origin, tb) < 0.005);  // nothing to see, inside the last turn
                    continue;
                }
                const bool in_span = j >= SpanFirstJoint() && j < SpanLastJoint(s.span);
                if (in_span) {
                    // this piece ends where the next one starts
                    CHECK(Dist(t + y * kBoneLen, Row(m[j + 1], 3)) < 0.003);
                    const double drawn_len = std::max(len, Dist(ta, tb));
                    if (drawn_len > 2) CHECK(Len(y) > 0.7 * k.thick && Len(y) < 1.25 * k.thick);
                    drawn += Len(y) * kBoneLen;
                    // no twist: what turns between two bones is the bend, not the roll about the rope
                    if (j > SpanFirstJoint()) CHECK(Dot(Unit(px - uy * Dot(px, uy), px), ux) > std::cos(30 * kPi / 180));
                }
                px = ux;
            }
            // straight pieces cut the bends a little, most in a short pile of pieces 30 cm long
            CHECK(std::fabs(drawn - std::max(len, Dist(ta, tb))) < (len < 4 ? 0.17 : 0.08) * len + 0.02);
            // the turn goes round the waist and closes
            for (unsigned j = kFirstBone + 1; j < kFirstBone + kBeltBones; ++j) {
                const V d = Row(m[j], 3) + origin - a.c;
                CHECK(std::fabs(Dot(d, a.up)) < 0.5 * kTurns * kTurnRise + 0.003 && Len(d) > 0.9 * std::min(k.side, k.front) && Len(d) < 1.1 * std::max(k.side, k.front) + 0.02);
                CHECK(Dist(Row(m[j - 1], 3) + Row(m[j - 1], 1) * kBoneLen, Row(m[j], 3)) < 0.003);
            }
            const Mat& close = m[kFirstBone + kBeltBones - 1];
            CHECK(Dist(Row(close, 3) + Row(close, 1) * kBoneLen + origin, ta) < 0.005);
        }
    // a shape that is not finite is refused
    Shape bad;
    bad.p[7].x = kNan;
    CHECK(!Joints(bad, V{}, l));
    // all in one point: finite all the same
    Shape one;
    CHECK(Joints(one, V{}, l));
    Compose(l, m);
    for (const Mat& x : m)
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) CHECK(std::isfinite(x.m[r][c]));
}
void TestMoveEnds() {
    const Waist a = Stand(0, 0, 0, 0), b = Stand(5, 0, 0, 0), a2 = Stand(0.08, 0.02, 0.03, 0.05), b2 = Stand(4.95, 0.05, 0, 0);
    const Look k;
    for (double len : {5.0, 12.0}) {
        Rope r;
        Shape s;
        s.angle_a = AimAngle(a, k, b.c, 0), s.angle_b = AimAngle(b, k, a.c, 0);
        for (int i = 0; i < 240; ++i) {
            Flat(r, 0);
            Step(r, TiePoint(a, k, s.angle_a), TiePoint(b, k, s.angle_b), len, 1.0 / 60, kNoBody, kNoBody);
        }
        s = MakeShape(r, a, b, len);
        // no bone of the span is under the ground, also where the rope comes down on it
        static Mat m[kJoints];
        static Local l[kJoints];
        CHECK(Joints(s, V{0, 0, 0}, l));
        Compose(l, m);
        for (unsigned j = SpanFirstJoint(); j <= SpanLastJoint(s.span); ++j) CHECK(m[j].m[3][2] > kRopeRadius - 1e-4);
        const Shape was = s;
        MoveEnds(s, a2, b2);
        CHECK(Dist(s.p[0], TiePoint(a2, k, s.angle_a)) < 1e-9 && Dist(s.p[kNodes - 1], TiePoint(b2, k, s.angle_b)) < 1e-9);
        double kink = 0;
        for (int i = 1; i < kNodes; ++i) kink = std::max(kink, Dist(s.p[i] - was.p[i], s.p[i - 1] - was.p[i - 1]));
        CHECK(kink < 0.05);
        if (len > 10) CHECK(Dist(s.p[kNodes / 2], was.p[kNodes / 2]) < 1e-9);  // what lies on the ground stays there
    }
}
void TestSpan() {
    const Look k;
    CHECK(SpanBones(6, k, 0) == 19 && SpanBones(0.5, k, 0) == kMinSpan && SpanBones(60, k, 0) == kMaxSpan);
    // reeled in from 12 m to 6 m at 1 m/s: only a few changes
    unsigned now = SpanBones(12, k, 0), changes = 0;
    for (double l = 12; l > 6; l -= 1.0 / 60) {
        const unsigned n = SpanBones(l, k, now);
        CHECK(n >= kMinSpan && n <= kMaxSpan);
        changes += n != now, now = n;
    }
    CHECK(changes <= 6);
}
void TestHidden() {
    See s;
    CHECK(Hidden(s, false));
    s.rule = s.world = s.other = true, s.gap = 5;
    CHECK(!Hidden(s, false) && !Hidden(s, true));
    s.riding = true;
    CHECK(Hidden(s, true));
    s.riding = false, s.gap = 15;
    CHECK(Hidden(s, false) && !Hidden(s, true));  // lost at 16 m, tied again at 14 m
    s.gap = 16.1;
    CHECK(Hidden(s, true));
    s.gap = kNan;
    CHECK(Hidden(s, true));
    s.gap = 5, s.world = false;
    CHECK(Hidden(s, true));
    s.world = true, s.other = false;
    CHECK(Hidden(s, true));
    s.other = true, s.rule = false;
    CHECK(Hidden(s, true));
    // the pull's word counts: tied over 30 m it is there, parted it is not, at rest it is there as far as the pull would tie it
    s.rule = true, s.gap = 30;
    CHECK(Hidden(s, true));
    s.pull = See::Pull::tied;
    CHECK(!Hidden(s, true) && !Hidden(s, false));
    s.pull = See::Pull::rests;
    CHECK(!Hidden(s, true));
    s.gap = 60.1;
    CHECK(Hidden(s, true));
    s.pull = See::Pull::parted, s.gap = 5;
    CHECK(Hidden(s, true));
    s.pull = See::Pull::tied, s.riding = true;
    CHECK(Hidden(s, true));
}
}  // namespace

int main() {
    TestWaist();
    TestSlack();
    TestTaut();
    TestUnder();
    TestOverEdge();
    TestLen();
    TestMoving();
    TestJoints();
    TestMoveEnds();
    TestSpan();
    TestHidden();
    std::printf("rope_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
