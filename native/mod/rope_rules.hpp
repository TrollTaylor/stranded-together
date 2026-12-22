// The rope one can see, the pure part (rope_view.hpp): the curve between two players and the rope model's joints on it. No game
// memory, no Windows: unit-tested in tests/rope_rules_tests.cpp.
//
// The curve is a picture only: what the players feel comes from tether_rules.hpp, so two games never need the same curve. The model
// is the game's own ship rope: 143 joints, of which Root and Hips draw nothing and the 141 rope bones each carry a stiff piece of
// rope, 25 cm long along +Y and 2.8 cm thick. The pieces do not bend, and the game draws them from the pose's local joints, whose
// scale is one number a bone can use (S * R * T * parent; the finished matrices are made anew for the picture, measured in run
// 20261222-161920). So a bone is laid from one point to the next and scaled to reach exactly that far: the closer the points, the
// thinner the rope. In this order: a turn round the first player's waist and the loose tail of its knot, the span, a turn and a tail
// on the second one; what is left over is scaled to nothing inside the last turn. World metres, Z up.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace st::roperules {

// ---------------------------------------------------------------- vectors
struct V {
    double x = 0, y = 0, z = 0;
};
inline V operator+(const V& a, const V& b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V operator-(const V& a, const V& b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V operator*(const V& a, double k) noexcept { return {a.x * k, a.y * k, a.z * k}; }
inline double Dot(const V& a, const V& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V Cross(const V& a, const V& b) noexcept { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double Len(const V& a) noexcept { return std::sqrt(Dot(a, a)); }
inline bool Finite(const V& a) noexcept { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
inline V Unit(const V& a, const V& otherwise) noexcept {
    const double l = Len(a);
    return l > 1e-9 && std::isfinite(l) ? a * (1.0 / l) : otherwise;
}
inline V Mix(const V& a, const V& b, double u) noexcept { return a + (b - a) * u; }

// ---------------------------------------------------------------- the model
inline constexpr unsigned kJoints = 143, kFirstBone = 2, kBones = kJoints - kFirstBone;
inline constexpr double kBoneLen = 0.25;
inline constexpr unsigned kEndPiece = 2;  // the last two bones carry the ship rope's own end piece: never shown
inline constexpr unsigned kBeltBones = 9, kTailBones = 2;
inline constexpr unsigned kMaxSpan = kBones - kEndPiece - 2 * (kBeltBones + kTailBones);
inline constexpr unsigned kMinSpan = 6;
inline constexpr double kGone = 0.002;  // the scale of a bone that is not used: half a millimetre of rope

// How it looks, in metres. Hidden runs change these while looking (rope_view.cpp, the debug action rope).
struct Look {
    double side = 0.235, front = 0.200;  // the turn round the waist: half its width and half its depth
    double up = 0.06;                    // the turn above the hip joint
    double out = 0.02;                   // the knot in front of the turn
    double thick = 0.85;                 // x the model's own 2.8 cm; also how long a bone of the span is (x 25 cm)
    double tail = 0.11;                  // a bone of the loose tail under the knot (0: no tail)
};

// ---------------------------------------------------------------- a player's waist
struct Waist {
    V c;                                         // the middle of the turn
    V right{1, 0, 0}, fwd{0, 1, 0}, up{0, 0, 1};  // the body's axes there
};
// From the hip joint, a spine joint above it and the tops of both legs. False: not a standing body's points.
inline bool MakeWaist(const V& hips, const V& spine, const V& leg_r, const V& leg_l, double up, Waist* out) noexcept {
    const V u = spine - hips, r = leg_r - leg_l;
    if (!Finite(hips) || !Finite(u) || !Finite(r) || Len(u) < 0.05 || Len(u) > 1.0 || Len(r) < 0.03 || Len(r) > 0.8) return false;
    Waist w;
    w.up = Unit(u, w.up);
    const V flat = r - w.up * Dot(r, w.up);
    if (Len(flat) < 0.02) return false;
    w.right = Unit(flat, w.right);
    w.fwd = Cross(w.up, w.right);
    w.c = hips + w.up * up;
    *out = w;
    return true;
}
// The turn's point at `angle` (0 the right side, pi / 2 the front), and the direction away from the body there.
inline V BeltPoint(const Waist& w, const Look& k, double angle) noexcept {
    return w.c + w.right * (k.side * std::cos(angle)) + w.fwd * (k.front * std::sin(angle));
}
inline V BeltOut(const Waist& w, const Look& k, double angle) noexcept {
    return Unit(w.right * (std::cos(angle) / k.side) + w.fwd * (std::sin(angle) / k.front), w.fwd);
}
// Where the knot sits: on the side of the body that looks at the other player, so the rope never crosses the body.
inline V TiePoint(const Waist& w, const Look& k, double angle) noexcept { return BeltPoint(w, k, angle) + BeltOut(w, k, angle) * k.out; }
// The angle whose side looks at `to`; `now` when `to` is straight above or below.
inline double AimAngle(const Waist& w, const Look& k, const V& to, double now) noexcept {
    const V d = to - w.c;
    const double x = Dot(d, w.right), y = Dot(d, w.fwd);
    if (!std::isfinite(x) || !std::isfinite(y) || x * x + y * y < 0.09) return now;
    // the outward normal of the ellipse there points at him
    return std::atan2(y * k.front, x * k.side);
}
inline constexpr double kPi = 3.14159265358979323846;
inline double WrapAngle(double a) noexcept {
    a = std::fmod(a + kPi, 2 * kPi);
    return (a < 0 ? a + 2 * kPi : a) - kPi;
}
// The knot slides round the waist, it does not jump.
inline double TurnTo(double now, double want, double dt) noexcept {
    const double d = WrapAngle(want - now);
    double step = d * (1.0 - std::exp(-6.0 * dt));
    const double most = 5.0 * dt;
    step = step > most ? most : step < -most ? -most : step;
    return WrapAngle(now + step);
}

// ---------------------------------------------------------------- the rope's motion
inline constexpr int kNodes = 40;
inline constexpr double kNoGround = -1e9;
inline constexpr double kGravity = 9.81;
// How high the middle of a lying rope is over the ground the ray finds: its own radius, and what the drawn ground has on top of the
// one that is stood on (gravel, moss, the bumps between two rays).
inline constexpr double kRopeRadius = 0.035;
struct Rope {
    bool live = false;
    V p[kNodes], v[kNodes];
    double ground[kNodes] = {};  // the ground's height under the node, kNoGround: none known
    unsigned resets = 0;
    double seed = 0;             // which way the slack curls
};
// A body the rope does not lie in: an upright cylinder below `top`.
struct Body {
    bool on = false;
    V c;
    double top = 0, r = 0.24;
};
inline double Length(const Rope& r) noexcept {
    double l = 0;
    for (int i = 1; i < kNodes; ++i) l += Len(r.p[i] - r.p[i - 1]);
    return l;
}

namespace detail {
inline void Solve(Rope& r, const V& a, const V& b, double rest, const Body& ba, const Body& bb, int passes) noexcept {
    V* const p = r.p;
    const auto pair = [&](int i) {
        const V d = p[i + 1] - p[i];
        const double l = Len(d);
        if (l < 1e-9) return;
        const double wa = i == 0 ? 0.0 : 1.0, wb = i + 1 == kNodes - 1 ? 0.0 : 1.0;
        if (wa + wb == 0.0) return;
        const V n = d * (1.0 / l);
        const double k = (l - rest) / (wa + wb);
        p[i] = p[i] + n * (k * wa);
        p[i + 1] = p[i + 1] - n * (k * wb);
        if (l < rest * 0.98) {
            // squeezed together: it gives way sideways, in curves, not up and down in a zigzag
            const V side = Unit(V{-n.y, n.x, 0}, V{1, 0, 0}) * ((rest - l) * 0.2 * std::sin(i * 0.42 + r.seed));
            p[i] = p[i] + side * wa;
            p[i + 1] = p[i + 1] + side * wb;
        }
    };
    for (int it = 0; it < passes; ++it) {
        p[0] = a, p[kNodes - 1] = b;
        // both ways in turn: the pull of either end crosses the whole rope in one pass
        if (it & 1)
            for (int i = kNodes - 2; i >= 0; --i) pair(i);
        else
            for (int i = 0; i < kNodes - 1; ++i) pair(i);
        // a rope is stiff: no sharp bend
        for (int n = 2; n <= 4; n += 2) {
            const double least = (n == 2 ? 1.85 : 3.1) * rest;
            for (int i = 0; i + n < kNodes; ++i) {
                const V d = p[i + n] - p[i];
                const double l = Len(d);
                if (l >= least || l < 1e-9) continue;
                const V push = d * (0.25 * (least - l) / l);
                if (i > 0) p[i] = p[i] - push;
                if (i + n < kNodes - 1) p[i + n] = p[i + n] + push;
            }
        }
        // no point is further from an end than the rope between them (a taut rope comes out straight)
        for (int i = 1; i < kNodes - 1; ++i) {
            const V da = p[i] - a;
            const double la = Len(da), ma = rest * i;
            if (la > ma) p[i] = a + da * (ma / la);
            const V db = p[i] - b;
            const double lb = Len(db), mb = rest * (kNodes - 1 - i);
            if (lb > mb) p[i] = b + db * (mb / lb);
        }
    }
    for (int i = 1; i < kNodes - 1; ++i) {
        for (const Body* q : {&ba, &bb}) {
            if (!q->on || p[i].z > q->top) continue;
            const double dx = p[i].x - q->c.x, dy = p[i].y - q->c.y, l = std::sqrt(dx * dx + dy * dy);
            if (l >= q->r || l < 1e-6) continue;
            p[i].x = q->c.x + dx * q->r / l, p[i].y = q->c.y + dy * q->r / l;
        }
        if (r.ground[i] > kNoGround && p[i].z < r.ground[i] + kRopeRadius) p[i].z = r.ground[i] + kRopeRadius;
    }
    p[0] = a, p[kNodes - 1] = b;
}
inline void Sub(Rope& r, const V& a, const V& b, double rest, const Body& ba, const Body& bb, double h, int passes) noexcept {
    V old[kNodes];
    for (int i = 0; i < kNodes; ++i) old[i] = r.p[i];
    const double drag = std::exp(-1.5 * h), grip = std::exp(-14.0 * h);
    for (int i = 1; i < kNodes - 1; ++i) {
        r.v[i].z -= kGravity * h;
        r.v[i] = r.v[i] * drag;
        r.p[i] = r.p[i] + r.v[i] * h;
    }
    Solve(r, a, b, rest, ba, bb, passes);
    for (int i = 1; i < kNodes - 1; ++i) {
        V d = r.p[i] - old[i];
        const bool lies = r.ground[i] > kNoGround && r.p[i].z <= r.ground[i] + kRopeRadius + 0.004;
        if (lies && d.x * d.x + d.y * d.y < 1e-7) {
            // lying still: it stays exactly where it is (no shimmer)
            r.p[i].x = old[i].x, r.p[i].y = old[i].y;
            d.x = d.y = 0;
        }
        r.v[i] = d * (1.0 / h);
        const double s = Len(r.v[i]);
        if (s > 15.0) r.v[i] = r.v[i] * (15.0 / s);
        if (lies) r.v[i].x *= grip, r.v[i].y *= grip, r.v[i].z = std::min(r.v[i].z, 0.0);
    }
    r.v[0] = r.v[kNodes - 1] = V{};
}
}  // namespace detail

// A new start: hanging loosely between the ends, settled for a second.
inline void Reset(Rope& r, const V& a, const V& b, double len, const Body& ba, const Body& bb) noexcept {
    const double d = Len(b - a), l = std::max(len, d);
    const V along = Unit(V{b.x - a.x, b.y - a.y, 0}, V{1, 0, 0}), side{-along.y, along.x, 0};
    const double spare = std::sqrt(std::max(0.0, l * l - d * d)) * 0.35;
    for (int i = 0; i < kNodes; ++i) {
        const double u = static_cast<double>(i) / (kNodes - 1);
        r.p[i] = Mix(a, b, u) + side * (spare * 0.8 * std::sin(2 * kPi * u)) - V{0, 0, 1} * std::min(0.95, spare * 1.5 * std::sin(kPi * u));
        r.v[i] = V{};
        // until a ray says better: the ground is level between the two players' feet
        r.ground[i] = Mix(a, b, u).z - 1.0;
    }
    for (int k = 0; k < 60; ++k) detail::Sub(r, a, b, l / (kNodes - 1), ba, bb, 1.0 / 60.0, 10);
    for (V& v : r.v) v = V{};
    r.live = true;
    ++r.resets;
}

// One frame. `len`: the rope's length now; further apart than that, it is as long as the gap and straight. An end that jumped
// over 2 m (a teleport, a load) starts it anew.
inline void Step(Rope& r, const V& a, const V& b, double len, double dt, const Body& ba, const Body& bb) noexcept {
    if (!Finite(a) || !Finite(b) || !std::isfinite(len) || !std::isfinite(dt)) return;
    if (!r.live || Len(a - r.p[0]) > 2.0 || Len(b - r.p[kNodes - 1]) > 2.0) return Reset(r, a, b, len, ba, bb);
    const V a0 = r.p[0], b0 = r.p[kNodes - 1];
    dt = std::min(std::max(dt, 0.0), 0.05);
    if (dt < 1e-5) {
        r.p[0] = a, r.p[kNodes - 1] = b;
        return;
    }
    const int sub = std::min(6, std::max(1, static_cast<int>(std::ceil(dt * 120.0 - 1e-6))));
    const double h = dt / sub;
    for (int s = 1; s <= sub; ++s) {
        const double u = static_cast<double>(s) / sub;
        const V as = Mix(a0, a, u), bs = Mix(b0, b, u);
        // 0.03 % longer than the gap at least: a rope pulled dead straight would shake with the rounding
        const double l = std::max(len, Len(bs - as) * 1.0003);
        detail::Sub(r, as, bs, l / (kNodes - 1), ba, bb, h, 10);
    }
    for (int i = 0; i < kNodes; ++i)
        if (!Finite(r.p[i])) return Reset(r, a, b, len, ba, bb);
}

// ---------------------------------------------------------------- the model's joints on the curve
struct Shape {
    V p[kNodes];          // the curve; its ends are the two tie points at that moment
    double len = 6;       // the rope's length
    unsigned span = 60;   // bones in the span (SpanBones)
    Waist a, b;
    double angle_a = 0, angle_b = 0;
    Look look;
};
struct Local {
    float q[4], t[3], s;  // rotation, place and scale (all axes alike) in the joint before
};

// How many bones the span gets for the rope's thickness. It changes only when that would be an eighth off, so the bones do not crawl
// along the rope while it is reeled in.
inline unsigned SpanBones(double len, const Look& k, unsigned now) noexcept {
    const double bone = kBoneLen * k.thick, n = std::ceil(len / bone);
    if (now >= kMinSpan && now <= kMaxSpan && len <= now * bone * 1.125 && len >= now * bone * 0.875) return now;
    return n < kMinSpan ? kMinSpan : n > kMaxSpan ? kMaxSpan : static_cast<unsigned>(n);
}

// The curve with its ends where the bodies are at this very moment (they moved on since the tick made it). A slack rope moves only
// near its ends, a taut one as a whole.
inline void MoveEnds(Shape& s, const Waist& a, const Waist& b) noexcept {
    s.a = a, s.b = b;
    const V na = TiePoint(a, s.look, s.angle_a), nb = TiePoint(b, s.look, s.angle_b);
    const V da = na - s.p[0], db = nb - s.p[kNodes - 1];
    const double gap = Len(s.p[kNodes - 1] - s.p[0]);
    const double slack = std::min(1.0, std::max(0.0, (s.len - gap) / std::max(0.1, 0.1 * s.len)));
    const double reach = std::max(1.0, s.len * (1.0 - slack) + 1.2 * slack), node = std::max(gap, s.len) / (kNodes - 1);
    for (int i = 0; i < kNodes; ++i) {
        const double fa = std::max(0.0, 1.0 - i * node / reach), fb = std::max(0.0, 1.0 - (kNodes - 1 - i) * node / reach);
        s.p[i] = s.p[i] + da * fa + db * fb;
    }
    s.p[0] = na, s.p[kNodes - 1] = nb;
}

namespace detail {
inline V Spline(const V& a, const V& b, const V& c, const V& d, double u) noexcept {
    const double u2 = u * u, u3 = u2 * u;
    return (b * 2.0 + (c - a) * u + (a * 2.0 - b * 5.0 + c * 4.0 - d) * u2 + (b * 3.0 - a - c * 3.0 + d) * u3) * 0.5;
}
// `n` + 1 points at equal distances along the curve.
inline void Resample(const V (&p)[kNodes], unsigned n, V* out) noexcept {
    double at[kNodes];
    at[0] = 0;
    for (int i = 1; i < kNodes; ++i) at[i] = at[i - 1] + Len(p[i] - p[i - 1]);
    int i = 0;
    for (unsigned k = 0; k <= n; ++k) {
        const double s = at[kNodes - 1] * k / n;
        while (i < kNodes - 2 && at[i + 1] < s) ++i;
        const double l = at[i + 1] - at[i], u = l > 1e-9 ? std::min(1.0, std::max(0.0, (s - at[i]) / l)) : 0.0;
        out[k] = Spline(p[i > 0 ? i - 1 : 0], p[i], p[i + 1], p[i + 2 < kNodes ? i + 2 : kNodes - 1], u);
        // where it comes down on the ground the smooth curve would swing under it
        out[k].z = std::max(out[k].z, std::min(p[i].z, p[i + 1].z));
    }
    out[0] = p[0], out[n] = p[kNodes - 1];
}
// The points moved along their own line until they are equally far apart in a straight line: a piece across a tight bend would
// otherwise be shorter, and so thinner, than the others.
inline void EvenOut(unsigned n, V* q) noexcept {
    double at[kMaxSpan + 1];
    V was[kMaxSpan + 1];
    for (int pass = 0; pass < 3; ++pass) {
        at[0] = 0, was[0] = q[0];
        for (unsigned k = 1; k <= n; ++k) was[k] = q[k], at[k] = at[k - 1] + Len(q[k] - q[k - 1]);
        unsigned i = 0;
        for (unsigned k = 1; k < n; ++k) {
            const double s = at[n] * k / n;
            while (i + 1 < n && at[i + 1] < s) ++i;
            const double l = at[i + 1] - at[i];
            q[k] = Mix(was[i], was[i + 1], l > 1e-9 ? std::min(1.0, (s - at[i]) / l) : 0.0);
        }
    }
}
}  // namespace detail

// The bone at the start of the span, and the one that begins where it ends, for a reader of the model's joints.
inline constexpr unsigned SpanFirstJoint() noexcept { return kFirstBone + kBeltBones + kTailBones; }
inline constexpr unsigned SpanLastJoint(unsigned span) noexcept { return SpanFirstJoint() + span; }

// Every joint of the model for an entity that stands at `origin` without a rotation. False: the shape is not finite.
inline bool Joints(const Shape& s, const V& origin, Local (&out)[kJoints]) noexcept {
    for (const V& v : s.p)
        if (!Finite(v)) return false;
    const unsigned span = std::min(kMaxSpan, std::max(1u, s.span));
    struct Piece {
        V a, b;
    } piece[kBones];
    unsigned n = 0;
    const V ta = s.p[0], tb = s.p[kNodes - 1];
    const auto turn = [&](const Waist& w, double angle, const V& tie) {
        // from the knot round the body and back to it; the two ends side by side, not in each other
        V at = tie;
        for (unsigned k = 1; k <= kBeltBones; ++k) {
            const double u = static_cast<double>(k) / kBeltBones;
            const V to = k == kBeltBones ? tie : BeltPoint(w, s.look, angle + 2 * kPi * u) + w.up * ((u - 0.5) * 0.02);
            piece[n++] = {at, to};
            at = to;
        }
        // the loose end hangs down from the knot, a little off the body and to one side
        const V out_ = BeltOut(w, s.look, angle), side = Cross(w.up, out_);
        const double l = std::max(s.look.tail, 1e-4);
        at = tie;
        for (unsigned k = 0; k < kTailBones; ++k) {
            const V to = at + Unit(V{0, 0, -1} + out_ * (k ? 0.05 : 0.30) + side * (k ? 0.10 : 0.45), V{0, 0, -1}) * l;
            piece[n++] = {at, to};
            at = to;
        }
    };
    turn(s.a, s.angle_a, ta);
    V q[kMaxSpan + 1];
    detail::Resample(s.p, span, q);
    detail::EvenOut(span, q);
    for (unsigned k = 0; k < span; ++k) piece[n++] = {q[k], q[k + 1]};
    turn(s.b, s.angle_b, tb);
    // the frames are carried along from bone to bone, so the rope does not twist
    for (Local& l : out) l = Local{{0, 0, 0, 1}, {0, 0, 0}, 1};
    V px{1, 0, 0}, py{0, 1, 0}, pz{0, 0, 1}, from = origin, x{0, 0, 1};
    double before = 1;  // the scale of the joint before
    for (unsigned k = 0; k < kBones; ++k) {
        const bool shown = k < n;
        const V a = shown ? piece[k].a : tb, d = shown ? piece[k].b - a : V{};
        if (!Finite(a) || !Finite(d)) return false;
        const V y = Unit(d, py);
        x = Unit(x - y * Dot(x, y), Unit(Cross(y, V{0, 1, 0}), Unit(Cross(y, V{1, 0, 0}), V{0, 0, 1})));
        const V z = Cross(x, y);
        const double scale = std::max(kGone, Len(d) / kBoneLen);
        Local& l = out[kFirstBone + k];
        const V o = (a - from) * (1.0 / before);
        l.t[0] = static_cast<float>(Dot(o, px)), l.t[1] = static_cast<float>(Dot(o, py)), l.t[2] = static_cast<float>(Dot(o, pz));
        l.s = static_cast<float>(scale / before);
        // this bone's axes in the last one's, as rows, and their quaternion (row 0: 1 - 2(yy + zz), 2(xy + zw), 2(xz - yw))
        const double m[3][3] = {{Dot(x, px), Dot(x, py), Dot(x, pz)}, {Dot(y, px), Dot(y, py), Dot(y, pz)}, {Dot(z, px), Dot(z, py), Dot(z, pz)}};
        double w = 1 + m[0][0] + m[1][1] + m[2][2], qx, qy, qz;
        if (w > 1e-3) {
            qx = m[1][2] - m[2][1], qy = m[2][0] - m[0][2], qz = m[0][1] - m[1][0];
        } else if (m[0][0] >= m[1][1] && m[0][0] >= m[2][2]) {
            w = m[1][2] - m[2][1], qx = 1 + m[0][0] - m[1][1] - m[2][2], qy = m[0][1] + m[1][0], qz = m[0][2] + m[2][0];
        } else if (m[1][1] >= m[2][2]) {
            w = m[2][0] - m[0][2], qx = m[0][1] + m[1][0], qy = 1 + m[1][1] - m[0][0] - m[2][2], qz = m[1][2] + m[2][1];
        } else {
            w = m[0][1] - m[1][0], qx = m[0][2] + m[2][0], qy = m[1][2] + m[2][1], qz = 1 + m[2][2] - m[0][0] - m[1][1];
        }
        const double r = std::sqrt(w * w + qx * qx + qy * qy + qz * qz);
        l.q[0] = static_cast<float>(qx / r), l.q[1] = static_cast<float>(qy / r), l.q[2] = static_cast<float>(qz / r), l.q[3] = static_cast<float>(w / r);
        px = x, py = y, pz = z, from = a, before = scale;
    }
    return true;
}

// ---------------------------------------------------------------- when it is there
struct See {
    bool rule = false;        // the host's rule has the rope, and the other player is there under it
    bool world = false;       // our Sam is up: no load, no cutscene, no private room
    bool other = false;       // the other one's body is live here, and he is not in one of those himself
    bool riding = false;      // one of the two drives or rides: the rope is off until he gets off
    double gap = 0, len = 6;  // metres between the two; the rope's length
};
inline constexpr double kPartedOver = 10.0;
// nullptr: drawn; otherwise why not. `drawn`: it is now (a parted pair is tied again a little nearer than it was lost).
inline const char* Hidden(const See& s, bool drawn) noexcept {
    if (!s.rule) return "the rope is not on";
    if (!s.world) return "a load, a cutscene or the private room";
    if (!s.other) return "the partner is not here";
    if (s.riding) return "a vehicle";
    if (!(s.gap <= s.len + (drawn ? kPartedOver : kPartedOver - 2.0))) return "too far apart";
    return nullptr;
}

}  // namespace st::roperules
