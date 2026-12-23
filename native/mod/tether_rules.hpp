// REALLY STRANDED TOGETHER, the pure part: what the rope between two players does (tether.hpp). No game memory, no Windows:
// unit-tested in tests/tether_rules_tests.cpp, which also plays two to eight players over a bad network.
//
// Each game moves only its own Sam. It sees a neighbour where he is drawn, 100 ms and the network late, and knows from his STF1
// how hard he pulls (exert), what it takes to move him (resist), his weight and the rope's length. The rope has no spring and keeps
// no momentum: from the length `len` on, a band of a metre or two turns the pull up from nothing to all of it, and then comes a wall.
//
// Both ends work out the SAME speed for a tow (TowSpeed): the one who is dragged gets it as his pull, the one who pulls may not
// walk away faster. So they move together at any delay, and the wall is only touched when both run apart. The puller's own legs do
// not decide how hard he pulls, the stick does: the game may well let the walk fade while he is held back. For the same reason a
// tow lifts his speed up to the common one when his legs fell below it.
//
// The order in the game's move (tether.cpp): Solve or HangPre before the game's own step, Clip or HangClip after it. The first two
// may add; the clips only ever take away.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::tetherrules {

// ---------------------------------------------------------------- the numbers
struct Tune {
    float length = 6.0f;     // the rope, m
    float band = 1.5f;       // from the first pull to the wall, m
    float full = 0.85f;      // this much of the band and the pull is all there, so a tow settles just before the wall
    float vslip = 2.2f;      // drag speed per unit of overload (pull less grip, x own weight), m/s
    float vcap = 2.5f;       // the fastest drag, m/s
    float cdrive = 1.6f;     // the pull of a player who runs with all he has, x own weight
    float chold = 0.7f;      // grip standing, x own weight
    float cmove = 0.35f;     // grip while walking
    float cbrace = 2.0f;     // grip braced
    float cslope = 0.6f;     // how much a slope helps the lower one and hurts the upper one, x own weight x the slope
    float krec = 3.0f;       // back inside the wall: 1/s
    float vrec = 2.0f;       // and at most, m/s
    float slew = 12.0f;      // change of the pull, m/s^2
    float wall = 15.0f;      // nobody runs into the wall: before it he is slowed this hard, m/s^2
    float ease = 1.5f;       // the pull of a rope that goes slack fades this fast, 1/s (he who pulls says at once when he stops)
    float reel = 1.0f;       // a rope longer than its length comes in this fast, m/s
    float hangfrac = 0.6f;   // where in the band a hanging player comes to rest
    float khang = 6.0f;      // hauling: 1/s
    float vhang = 3.0f;      // and at most, m/s
    float abrake = 25.0f;    // a fall is braked this hard, m/s^2
    float vlower = 1.5f;     // being let down, m/s
    float lower_max = 40.0f; // let down this far without ground: the rescue
    float yank = 6.0f;       // the rope snapped tight at this speed: a yank, m/s (a run is 4 to 4.7 and a jump off an edge up to 5.9: neither
                             // may trip the one who has to hold; two who run apart make 7.5 to 8.8)
};

inline constexpr float kMinMass = 60.0f, kMaxMass = 400.0f, kSamMass = 80.0f;
inline constexpr float kMaxDt = 0.1f;  // a longer frame is a hitch, not a move
inline constexpr double kHipM = 1.0;  // the rope is tied this far above the feet
inline constexpr double kLinkMaxM = 60.0;  // a rope is not tied over a longer way

inline Tune Preset(int strength, float length_m) noexcept {
    Tune t;
    t.length = std::clamp(length_m, 1.0f, 60.0f);
    if (strength <= 0) {  // soft
        t.band = std::max(1.5f, 0.40f * t.length);
        t.vslip = 1.7f, t.vcap = 1.5f, t.cdrive = 1.5f, t.chold = 0.8f, t.cmove = 0.45f, t.cbrace = 2.2f, t.krec = 2.0f, t.vrec = 1.5f;
    } else if (strength == 1) {
        t.band = std::max(1.0f, 0.25f * t.length);
    } else {  // strict
        t.band = std::max(1.0f, 0.18f * t.length);
        t.vslip = 3.0f, t.vcap = 3.5f, t.cdrive = 1.7f, t.chold = 0.6f, t.cmove = 0.3f, t.cbrace = 1.8f, t.vrec = 2.5f, t.slew = 16.0f;
    }
    return t;
}

// fun_dev_tune: "<name>:<value>[,...]" over the preset. False: something was not understood, and nothing is changed.
inline bool ApplyDevTune(Tune& t, const char* text) noexcept {
    struct Field { const char* name; float Tune::*at; float lo, hi; };
    static constexpr Field kFields[] = {
        {"length", &Tune::length, 1.0f, 60.0f}, {"band", &Tune::band, 0.3f, 10.0f}, {"full", &Tune::full, 0.3f, 1.0f}, {"vslip", &Tune::vslip, 0.0f, 10.0f},
        {"vcap", &Tune::vcap, 0.0f, 8.0f}, {"cdrive", &Tune::cdrive, 0.0f, 5.0f}, {"chold", &Tune::chold, 0.0f, 5.0f}, {"cmove", &Tune::cmove, 0.0f, 5.0f},
        {"cbrace", &Tune::cbrace, 0.0f, 10.0f}, {"cslope", &Tune::cslope, 0.0f, 2.0f}, {"krec", &Tune::krec, 0.0f, 10.0f}, {"vrec", &Tune::vrec, 0.0f, 6.0f},
        {"slew", &Tune::slew, 1.0f, 100.0f}, {"wall", &Tune::wall, 1.0f, 200.0f}, {"ease", &Tune::ease, 0.1f, 100.0f}, {"reel", &Tune::reel, 0.0f, 5.0f},
        {"hangfrac", &Tune::hangfrac, 0.1f, 1.0f}, {"khang", &Tune::khang, 0.0f, 20.0f}, {"vhang", &Tune::vhang, 0.0f, 6.0f}, {"abrake", &Tune::abrake, 5.0f, 200.0f}, {"vlower", &Tune::vlower, 0.2f, 5.0f},
        {"lower_max", &Tune::lower_max, 5.0f, 200.0f}, {"yank", &Tune::yank, 0.5f, 20.0f},
    };
    if (!text) return false;
    Tune r = t;
    while (*text) {
        const char* const colon = std::strchr(text, ':');
        if (!colon) return false;
        const std::size_t n = static_cast<std::size_t>(colon - text);
        const Field* f = nullptr;
        for (const Field& x : kFields)
            if (std::strlen(x.name) == n && std::strncmp(x.name, text, n) == 0) f = &x;
        const char* p = colon + 1;
        float v = 0.0f, scale = 1.0f;
        int digits = 0;
        for (; *p >= '0' && *p <= '9' && digits < 6; ++p, ++digits) v = v * 10.0f + static_cast<float>(*p - '0');
        if (*p == '.')
            for (++p; *p >= '0' && *p <= '9' && digits < 9; ++p, ++digits) scale *= 0.1f, v += scale * static_cast<float>(*p - '0');
        if (!f || digits == 0 || (*p != ',' && *p != 0) || v < f->lo || v > f->hi) return false;
        r.*(f->at) = v;
        if (*p == ',' && *++p == 0) return false;
        text = p;
    }
    t = r;
    return true;
}

// ---------------------------------------------------------------- small things
inline bool Finite(const float* v, int n) noexcept {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}
inline bool Finite(const double* v, int n) noexcept {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}
inline double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}
// The weight on the wire (STF1): 0.1 kg.
inline std::uint16_t KgOut(float kg) noexcept { return kg > 0.0f ? static_cast<std::uint16_t>(std::min(kg * 10.0f + 0.5f, 65535.0f)) : std::uint16_t{0}; }
inline float KgIn(std::uint16_t w) noexcept { return static_cast<float>(w) * 0.1f; }
inline std::uint16_t CmOut(float m) noexcept { return m > 0.0f ? static_cast<std::uint16_t>(std::min(m * 100.0f + 0.5f, 65535.0f)) : std::uint16_t{0}; }
inline float CmIn(std::uint16_t w) noexcept { return static_cast<float>(w) * 0.01f; }
inline std::uint8_t FracOut(float e) noexcept { return static_cast<std::uint8_t>(std::clamp(e, 0.0f, 1.0f) * 255.0f + 0.5f); }
inline float FracIn(std::uint8_t w) noexcept { return static_cast<float>(w) / 255.0f; }

// A player's weight: Sam and what he carries. `cargo_kg` below 0: unknown, then the balance code's load rate (0..1) stands in.
inline float MassOf(float cargo_kg, float load_rate) noexcept {
    const float cargo = cargo_kg >= 0.0f ? cargo_kg : 120.0f * std::clamp(load_rate, 0.0f, 1.0f);
    const float m = kSamMass + cargo;
    return std::isfinite(m) ? std::clamp(m, kMinMass, kMaxMass) : kSamMass;
}
// Somebody `ratio` times as heavy pulls so many times as hard as his own weight says: nobody is a feather, nobody a truck.
inline float WeightRule(float ratio) noexcept { return ratio > 0.0f ? std::clamp(ratio, 0.6f, 1.5f) / ratio : 1.0f; }

// ---------------------------------------------------------------- one player and his two neighbours
struct Me {
    float mass = kSamMass;
    float stick[2] = {};    // the walk he asks for, in the world (Z up), length 0..1; 0 while the game does not listen to it
    bool braced = false;
    bool swim = false;
    float pull[2] = {};     // SolveState's: the drag he is under now, m/s ...
    float tight[2] = {};    // ... and how taut each rope was a moment ago
};
struct Side {               // toward one neighbour: 0 the previous player in the line, 1 the next
    bool on = false;
    float d = 0.0f;         // the way to him along the rope, m
    float n[2] = {};        // toward him (or the edge the rope bends over), horizontal, length 1 or 0
    float h = 0.0f;         // how much of the rope's direction is horizontal, 0..1
    float rise = 0.0f;      // the rope's slope: above 0 he is higher
    float edge = -1.0f;     // the horizontal way to that edge; below 0: no bend
    float len = 0.0f;       // the rope's length now (LinkSide)
    float exert = 0.0f, resist = 0.0f;  // his STF1 side toward us, kg
    float mass = 0.0f;
    float e = 0.0f;         // how taut he sees it
    float vel[2] = {};      // his speed as seen, smoothed; 0 when unknown
    bool hung = false;      // he hangs on us
};
// `bend`: the edge the rope lies over, or nullptr for the straight way.
inline void Aim(Side& s, const double (&me)[3], const double (&him)[3], const double* bend) noexcept {
    double to[3] = {him[0], him[1], him[2]}, rest = 0.0;
    if (bend) {
        to[0] = bend[0], to[1] = bend[1], to[2] = bend[2];
        rest = Dist(to, him);
    }
    const double x = to[0] - me[0], y = to[1] - me[1], z = to[2] - me[2], flat = std::sqrt(x * x + y * y), leg = std::sqrt(flat * flat + z * z);
    s.d = static_cast<float>(leg + rest);
    const bool dir = flat > 0.05;
    s.n[0] = dir ? static_cast<float>(x / flat) : 0.0f;
    s.n[1] = dir ? static_cast<float>(y / flat) : 0.0f;
    s.h = dir && leg > 0.0 ? static_cast<float>(flat / leg) : 0.0f;
    s.rise = !bend && leg > 0.0 ? static_cast<float>(z / leg) : 0.0f;
    s.edge = bend ? static_cast<float>(flat) : -1.0f;
}

struct Loads {
    float e[2] = {};       // how taut, 0..1 of the band: for the wire
    float tight[2] = {};   // how much of the pull is there
    float away[2] = {};    // how much of the stick goes away from him
    float load[2] = {};    // what he pulls us with, kg
    float exert[2] = {};   // what we pull him with, kg: for the wire
    float resist[2] = {};  // what it takes to move us toward him, kg: for the wire
    float line = 0.0f;     // 1: we stand between the two in a straight line, 0: both pull from the same side
};
// A drag's speed from its overload. Both ends of a rope use this one line.
inline float TowSpeed(const Tune& t, float pull_kg, float resist_kg, float mass) noexcept {
    return mass > 0.0f ? std::min(t.vcap, t.vslip * std::max(0.0f, pull_kg - resist_kg) / mass) : 0.0f;
}
// What runs through this player. `hung_on`: the side that holds him while he hangs (-1: he stands). A load goes only from one side
// to the other, never back, so a line of players has no loop.
inline Loads Weigh(const Tune& t, const Me& me, const Side (&s)[2], int hung_on = -1) noexcept {
    Loads L;
    const float m = std::clamp(me.mass, kMinMass, kMaxMass);
    const float stick = std::sqrt(me.stick[0] * me.stick[0] + me.stick[1] * me.stick[1]);
    const float grip = me.braced ? t.cbrace : stick > 0.15f ? t.cmove : t.chold;
    float hold[2] = {}, drive[2] = {};
    for (int i = 0; i < 2; ++i) {
        const Side& a = s[i];
        if (!a.on) continue;
        L.e[i] = std::clamp((a.d - a.len) / t.band, 0.0f, 1.0f);
        if (a.hung) {
            // All of his weight a little before the place where he comes to rest: were it only there, a few centimetres up would let a
            // runner's legs through and he would creep away with one who is too heavy for him.
            L.tight[i] = std::clamp(L.e[i] / (0.9f * t.hangfrac), 0.0f, 1.0f);
        } else {
            // In a tow the two do not see the same distance: each sees the other where he was. The one behind sees the rope less taut
            // than the one in front, by twice the delay, and would be dragged ever slower the worse the network is. So he takes the
            // other's word for it, as long as the rope is nearly straight for him too. The faster he is dragged, the closer he sees the
            // one in front.
            const float reach = 0.8f * std::max(0.0f, me.pull[0] * a.n[0] + me.pull[1] * a.n[1]);
            const float word = std::clamp((a.d - a.len + reach) / 0.75f + 1.0f, 0.0f, 1.0f) * std::clamp(a.e, 0.0f, 1.0f);
            L.tight[i] = std::min(1.0f, std::max(L.e[i], word) / t.full);
        }
        L.away[i] = std::clamp(-(me.stick[0] * a.n[0] + me.stick[1] * a.n[1]), 0.0f, 1.0f);
        if (a.hung) L.away[i] = std::min(1.0f, 1.5f * L.away[i]);  // a walk is enough to haul him
        const float slope = t.cslope * std::clamp(a.rise, -0.5f, 0.5f);
        drive[i] = std::max(0.0f, t.cdrive + slope) * L.away[i];
        hold[i] = std::max(std::max(0.15f, grip + slope), drive[i]);
        L.load[i] = std::max(L.tight[i], std::clamp(me.tight[i], 0.0f, 1.0f)) * a.h * a.exert * WeightRule(a.mass > 0.0f ? a.mass / m : 1.0f);
    }
    // the two ropes of a player who is not in a straight line with his neighbours pass on less of each other
    const float line = L.line = std::clamp(-(s[0].n[0] * s[1].n[0] + s[0].n[1] * s[1].n[1]), 0.0f, 1.0f);
    for (int i = 0; i < 2; ++i) {
        const int o = 1 - i;
        if (hung_on >= 0) {  // his whole weight, and who hangs on him in turn; his other neighbour gets nothing from him
            const float more = s[o].on && s[o].hung ? L.load[o] : 0.0f;
            L.exert[i] = i == hung_on ? m + more : 0.0f;
            L.resist[i] = m + more;
            continue;
        }
        if (!s[i].on) continue;
        const float hold_o = s[o].on ? hold[o] : grip;
        L.exert[i] = drive[i] * m + std::max(0.0f, line * L.load[o] - hold_o * (1.0f - L.away[i]) * m);
        // What drags behind him counts too, less what he pulls of it himself by walking this way.
        L.resist[i] = s[o].on ? std::max(0.0f, hold[i] * m + line * (L.tight[o] * s[o].resist - drive[o] * m)) : hold[i] * m;
    }
    return L;
}

// In the last part before the wall one goes a little slower than the one who comes behind: a late frame of his must not run us into it.
inline float BeforeTheWall(const Tune& t, float e) noexcept {
    return e > t.full && t.full < 1.0f ? 1.0f - 0.2f * (e - t.full) / (1.0f - t.full) : 1.0f;
}

struct SolveState {
    float pull[2] = {};
    float tight[2] = {};  // how taut each side was: at once up, slowly down (Weigh)
    float go[2] = {};     // his own way out against each rope, m/s
    float free = 3.0f;    // how fast his legs go when nothing holds them, m/s
};

// Before the game's step: the rope's part of this update's horizontal speed `v` (it comes in as the game made it: his legs, river,
// wind). False: not a bit of it is changed.
inline bool Solve(const Tune& t, const Me& me, const Side (&s)[2], const Loads& L, float dt, SolveState& st, float (&v)[2]) noexcept {
    if (!s[0].on && !s[1].on) {
        st.pull[0] = st.pull[1] = st.tight[0] = st.tight[1] = st.go[0] = st.go[1] = 0.0f;  // let go: at once
        return false;
    }
    if (!(dt > 0.0f) || dt > kMaxDt || !Finite(v, 2) || !Finite(me.stick, 2) || !std::isfinite(me.mass)) return false;
    for (const Side& a : s) {
        const float x[] = {a.d, a.n[0], a.n[1], a.h, a.rise, a.edge, a.len, a.exert, a.resist, a.mass, a.e, a.vel[0], a.vel[1]};
        if (a.on && !Finite(x, 13)) return false;
    }
    const float m = std::clamp(me.mass, kMinMass, kMaxMass);
    const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1]), stick = std::sqrt(me.stick[0] * me.stick[0] + me.stick[1] * me.stick[1]);
    if (L.tight[0] <= 0.0f && L.tight[1] <= 0.0f && stick > 0.5f && speed > 0.5f) st.free += (std::min(speed, 8.0f) - st.free) * std::min(1.0f, dt / 0.3f);
    for (int i = 0; i < 2; ++i) st.tight[i] = s[i].on ? std::max(L.tight[i], st.tight[i] - t.ease * dt) : 0.0f;
    float own[2] = {v[0], v[1]}, want[2] = {};
    for (int i = 0; i < 2; ++i) {
        const Side& a = s[i];
        if (!a.on) {
            st.go[i] = 0.0f;
            continue;
        }
        const float tight = L.tight[i];
        // his own way out: down to the speed of the tow, or up to it
        const float out = std::max(0.0f, -(own[0] * a.n[0] + own[1] * a.n[1]));
        float go = out;
        if (tight > 0.0f && (out > 0.0f || L.away[i] > 0.1f)) {
            const float hm = a.mass > 0.0f ? a.mass : m;
            const float tow = std::min(TowSpeed(t, a.h * L.exert[i] * WeightRule(m / hm), a.resist, hm), std::max(1.0f, st.free));
            const float follows = std::max(0.0f, -(a.vel[0] * a.n[0] + a.vel[1] * a.n[1]));  // he comes along by himself: no need to hold back more
            float to = std::max(tow, std::min(follows, out));
            if (to > out) to = out + (to - out) * std::min(1.0f, 2.0f * L.away[i]);
            to *= BeforeTheWall(t, L.e[i]);
            // Up: nearly at once all of it. Were it less on a looser rope, he would go slower when it loosens, and it would loosen
            // more: with a late partner the two then surge.
            go = out + (to > out ? std::min(1.0f, 4.0f * tight) : tight) * (to - out);
            // But never with a jerk: not when he starts to pull or the other lets go (from a stand to the tow in one update), and not
            // at the wall, where Clip would take all of it at once.
            go = std::min(go, st.go[i] + t.slew * dt);
            go = std::min(go, follows + std::sqrt(2.0f * t.wall * a.h * std::max(0.0f, a.len + t.band - a.d)));
            own[0] -= a.n[0] * (go - out);
            own[1] -= a.n[1] * (go - out);
        }
        st.go[i] = go;
        float slip = TowSpeed(t, L.load[i], L.resist[i], m);
        if (me.swim) slip *= 0.5f;
        if (a.hung && a.edge >= 0.0f) slip = std::min(slip, 2.0f * std::max(0.0f, a.edge - 0.6f));  // his weight drags us to the edge, not over it
        if (s[1 - i].on) slip *= BeforeTheWall(t, L.e[1 - i] * L.line);
        const float over = a.d - a.len - t.band;
        if (over > 0.0f) slip += a.h * std::min(t.vrec, t.krec * over);
        want[0] += a.n[0] * slip;
        want[1] += a.n[1] * slip;
    }
    const float dx = want[0] - st.pull[0], dy = want[1] - st.pull[1], dd = std::sqrt(dx * dx + dy * dy), step = t.slew * dt;
    const float part = dd > step ? step / dd : 1.0f;
    st.pull[0] += dx * part;
    st.pull[1] += dy * part;
    const float p = std::sqrt(st.pull[0] * st.pull[0] + st.pull[1] * st.pull[1]);
    if (p > 1e-4f) {
        // Not on top of a walk in the same direction: he goes at least this fast. (Were the game ever to take the drag for his own
        // walk, adding would run away; this does not.)
        const float ux = st.pull[0] / p, uy = st.pull[1] / p, add = std::max(0.0f, p - std::max(0.0f, own[0] * ux + own[1] * uy));
        own[0] += ux * add;
        own[1] += uy * add;
    }
    if (!Finite(own, 2) || (own[0] == v[0] && own[1] == v[1])) return false;
    v[0] = own[0], v[1] = own[1];
    return true;
}

// After the game's step: nobody goes past the wall in this update. Only takes speed away. False: nothing to take.
inline bool Clip(const Tune& t, const Side (&s)[2], float dt, float (&v)[2]) noexcept {
    if (!(dt > 0.0f) || dt > kMaxDt || !Finite(v, 2)) return false;
    bool cut = false;
    for (int pass = 0; pass < 3; ++pass)
        for (const Side& a : s) {
            if (!a.on || !std::isfinite(a.d) || !std::isfinite(a.len) || !Finite(a.n, 2)) continue;
            const float out = -(v[0] * a.n[0] + v[1] * a.n[1]);
            const float room = std::max(0.0f, a.len + t.band - a.d) * std::clamp(a.h, 0.0f, 1.0f) / dt;  // h: on a slope the way is longer than the step
            if (out <= room) continue;
            v[0] += a.n[0] * (out - room);
            v[1] += a.n[1] * (out - room);
            cut = true;
        }
    return cut;
}

// How far he came within about a twentieth of a second, m. His teleport is no step: his picture here crosses the whole way in the time
// between two of his positions, which is several ticks of a fast game, each of them short. Someone who falls 25 m makes 2.2 m of this.
class Leap {
public:
    float Step(float step, float dt) noexcept { return m_ = m_ * std::exp(-dt / 0.05f) + step; }
    void Reset() noexcept { m_ = 0.0f; }

private:
    float m_ = 0.0f;
};

// ---------------------------------------------------------------- what one feels
// The rope snapped tight: from slack to a fifth of the band within a quarter of a second, the two flying apart, and most of that
// was `his` doing: whoever runs into the end of the rope himself saw it coming. Once per 4 s. It counts a tenth of a second later
// (Due), when it is sure that he ran and was not put there: the caller resets it as soon as the rope rests.
class YankWatch {
public:
    static constexpr double kSureMs = 100.0;
    bool Due(double now_ms) noexcept {
        if (due_ms_ < 0.0 || now_ms < due_ms_) return false;
        due_ms_ = -1.0;
        return true;
    }
    bool Step(const Tune& t, float e, float apart_speed, float his_speed, double now_ms) noexcept {
        if (!(e > 0.0f)) {
            slack_ms_ = now_ms;
            have_ = true;
            return false;
        }
        if (!have_ || e < 0.2f) return false;
        const bool snapped = now_ms - slack_ms_ <= 250.0 && apart_speed > t.yank && his_speed > 0.5f * t.yank && now_ms >= next_ms_;
        have_ = false;  // one look per time the rope goes tight
        if (snapped) next_ms_ = now_ms + 4000.0, due_ms_ = now_ms + kSureMs;
        return snapped;
    }
    void Reset() noexcept {
        if (due_ms_ >= 0.0) next_ms_ = 0.0;  // that was none
        have_ = false, due_ms_ = -1.0;
    }

private:
    bool have_ = false;
    double slack_ms_ = 0.0, next_ms_ = 0.0, due_ms_ = -1.0;
};
// A yes or no that must last before it counts. Braced: 150 ms on, at once off. In the air: 150 ms (a slope flickers), back on the
// ground after 60 ms.
class Steady {
public:
    Steady(double on_ms, double off_ms) noexcept : on_ms_(on_ms), off_ms_(off_ms) {}
    bool Step(bool raw, double now_ms) noexcept {
        if (raw == state_ || since_ms_ < 0.0) since_ms_ = now_ms;
        else if (now_ms - since_ms_ >= (raw ? on_ms_ : off_ms_)) state_ = raw, since_ms_ = now_ms;
        return state_;
    }
    bool Get() const noexcept { return state_; }

private:
    double on_ms_, off_ms_, since_ms_ = -1.0;
    bool state_ = false;
};

// ---------------------------------------------------------------- over an edge
// Look for the edge as soon as one is this much below the other: a bend that comes late makes the way along the rope jump, and that
// is a blow for him.
inline constexpr double kBendDropM = 0.3;
// The edge between a player on top and one below it, for the bend in the rope. `ground(x, y, &z)`: the ground's height there, false
// when unknown (one ray of tether.cpp; at most 8 calls). False: no edge between them, the rope is straight.
template <class Ground>
inline bool FindEdge(const double (&upper)[3], const double (&lower)[3], double upper_ground_z, Ground&& ground, double (&bend)[3]) noexcept {
    const double x = lower[0] - upper[0], y = lower[1] - upper[1], way = std::sqrt(x * x + y * y);
    if (!(upper[2] - lower[2] >= kBendDropM) || !(way < kLinkMaxM)) return false;
    const auto holds = [&](double f, double* z) noexcept { return ground(upper[0] + x * f, upper[1] + y * f, z) && std::fabs(*z - upper_ground_z) <= 1.0; };
    double good = 0.0, bad = 2.0, z = 0.0, edge_z = upper_ground_z;
    for (int i = 1; i <= 5 && bad > 1.0; ++i) {
        if (holds(i / 5.0, &z)) good = i / 5.0, edge_z = z;
        else bad = i / 5.0;
    }
    if (bad > 1.0) return false;  // ground all the way: he is on a slope, or on top as well
    for (int i = 0; i < 3; ++i) {
        const double mid = (good + bad) / 2.0;
        if (holds(mid, &z)) good = mid, edge_z = z;
        else bad = mid;
    }
    // a little outside, so that the hanging one comes up along the wall and not under the edge
    const double f = way > 0.01 ? std::min(1.0, good + 0.4 / way) : 0.0;
    bend[0] = upper[0] + x * f, bend[1] = upper[1] + y * f, bend[2] = edge_z + 0.1;
    return true;
}

// The bend while one of the two is in the air on the rope. A new look at the edge finds it a little elsewhere, and a look may find
// none: the bend glides to the new place and stays when there is none, so the way along the rope never jumps.
//
// Once found, the rope lies where it lies: a new look is only for a partner who walked. The hanging one swings, and a bend that went
// after him along the edge would never let him come to rest (in the game he wandered four metres sideways and under the road).
class Bend {
public:
    bool Wants(const double (&upper)[3]) const noexcept { return !have_ || Dist(upper, from_) > 0.5; }
    void Look(bool found, const double (&at)[3], const double (&upper)[3]) noexcept {
        if (!found || !Finite(at, 3)) return;
        std::memcpy(to_, at, sizeof(to_));
        std::memcpy(from_, upper, sizeof(from_));
        if (!have_) std::memcpy(at_, at, sizeof(at_));
        have_ = true;
    }
    // nullptr: no bend, the rope is straight.
    const double* At(float dt) noexcept {
        if (!have_) return nullptr;
        const double way = Dist(at_, to_), step = dt > 0.0f ? 1.0 * dt : 0.0;
        for (int i = 0; i < 3; ++i) at_[i] = way <= step ? to_[i] : at_[i] + (to_[i] - at_[i]) * step / way;
        return at_;
    }
    void Reset() noexcept { have_ = false; }  // both stand

private:
    bool have_ = false;
    double at_[3] = {}, to_[3] = {}, from_[3] = {};
};

struct HangRope {
    double hold[3] = {};  // where the rope goes from him: the edge, or his partner
    float rest = 0.0f;    // and from there to the partner, m
    float len = 0.0f;     // the rope's length now
    bool bent = false;    // `hold` is an edge
};
// The game walks whoever "falls" on the rope about: 1.8 m/s, its way turning slowly, and he went round a circle of three metres and
// in under the road. While the rope is tight his way along the ground is ours instead: he comes to rest below the edge.
class HangSwing {
public:
    void Step(const HangRope& r, const double (&me)[3], float dt, float (&v)[3]) noexcept {
        const bool tight = Dist(r.hold, me) + r.rest > r.len;
        if (!Finite(v, 3) || !Finite(me, 3) || !Finite(r.hold, 3) || !(dt > 0.0f) || dt > kMaxDt) return;
        if (!tight && !on_) {
            v_[0] = v[0], v_[1] = v[1];  // the fall is his own
            return;
        }
        on_ = true;
        float to[2] = {};
        if (r.bent) {
            const double x = r.hold[0] - me[0], y = r.hold[1] - me[1], way = std::sqrt(x * x + y * y);
            const double go = std::min(1.5 * way, 1.2);
            if (way > 0.05) to[0] = static_cast<float>(x / way * go), to[1] = static_cast<float>(y / way * go);
        }
        const float dx = to[0] - v_[0], dy = to[1] - v_[1], dd = std::sqrt(dx * dx + dy * dy), step = 10.0f * dt, part = dd > step ? step / dd : 1.0f;
        v_[0] += dx * part, v_[1] += dy * part;
        v[0] = v_[0], v[1] = v_[1];
    }
    void Reset() noexcept { *this = HangSwing{}; }

private:
    bool on_ = false;
    float v_[2] = {};
};
// Before the game's step, all three axes of `v` (gravity is in it): a fall is braked in time, a hanging player stays, and he comes
// up when the partner walks away. Only ever adds toward the hold. The upward speed is not kept by the game: call it every update.
inline bool HangPre(const Tune& t, const HangRope& r, const double (&me)[3], float dt, float (&v)[3]) noexcept {
    if (!(dt > 0.0f) || dt > kMaxDt || !Finite(v, 3) || !Finite(me, 3) || !Finite(r.hold, 3) || !std::isfinite(r.rest) || !std::isfinite(r.len)) return false;
    const double leg = Dist(r.hold, me);
    float u[3] = {0.0f, 0.0f, 1.0f};
    if (leg > 0.05)
        for (int i = 0; i < 3; ++i) u[i] = static_cast<float>((r.hold[i] - me[i]) / leg);
    const float away = -(v[0] * u[0] + v[1] * u[1] + v[2] * u[2]);
    const float room = r.len + t.hangfrac * t.band - static_cast<float>(leg) - r.rest;
    float most;
    if (room > 0.0f) most = std::min(std::sqrt(2.0f * t.abrake * room), room / dt);
    else most = leg > 0.6 ? -std::min(t.vhang, t.khang * -room) : 0.0f;  // at the edge there is nowhere further up to go
    if (away <= most) return false;
    for (int i = 0; i < 3; ++i) v[i] += u[i] * (away - most);
    return true;
}
// After the game's step: the wall in all three axes. Only takes speed away.
inline bool HangClip(const Tune& t, const HangRope& r, const double (&me)[3], float dt, float (&v)[3]) noexcept {
    if (!(dt > 0.0f) || dt > kMaxDt || !Finite(v, 3) || !Finite(me, 3) || !Finite(r.hold, 3) || !std::isfinite(r.rest) || !std::isfinite(r.len)) return false;
    const double leg = Dist(r.hold, me);
    if (leg <= 0.05) return false;
    float u[3];
    for (int i = 0; i < 3; ++i) u[i] = static_cast<float>((r.hold[i] - me[i]) / leg);
    const float away = -(v[0] * u[0] + v[1] * u[1] + v[2] * u[2]);
    const float most = std::max(0.0f, r.len + t.band - static_cast<float>(leg) - r.rest) / dt;
    if (away <= most) return false;
    for (int i = 0; i < 3; ++i) v[i] += u[i] * (away - most);
    return true;
}

// ---------------------------------------------------------------- moon boots
// The fall under a share of the gravity. The game's falls keep their own speed and hand it to the mover new each update (39.2 m/s2,
// four times the earth's), so what is given back in one update is gone in the next: this keeps a fall speed of its own, and the
// slower of the two counts. `in_z`: the game's vertical speed for this update. Only ever makes a fall slower.
inline constexpr float kGameFall = 39.2f;
class MoonFall {
public:
    float Step(float in_z, float share, float dt) noexcept {
        if (!std::isfinite(in_z) || !std::isfinite(share) || !(dt > 0.0f) || dt > kMaxDt || !(in_z < 0.0f)) return on_ = false, in_z;
        z_ = on_ ? std::max(in_z, z_ - std::clamp(share, 0.0f, 1.0f) * kGameFall * dt) : in_z;
        on_ = true;
        return z_;
    }
    void Reset() noexcept { on_ = false; }  // he stands, or something else moves him

private:
    bool on_ = false;
    float z_ = 0.0f;
};

// ---------------------------------------------------------------- one rope, as one of its two players runs it
enum class Link : std::uint8_t {  // on the wire (STF1 link)
    off = 0,        // no rope
    wait = 1,       // about to be tied
    slack = 2,
    taut = 3,
    hang = 4,       // he fell over an edge, and the rope will hold or holds him
    lower = 5,      // he is let down: from a place that no longer moves, whatever becomes of the partner
    suspended = 6,  // resting (a menu, a ladder, a cutscene, no news): no force
    parted = 7,     // too far apart
};
inline constexpr std::uint8_t kLinkMax = 7;
inline const char* LinkName(Link l) noexcept {
    static constexpr const char* kNames[] = {"off", "wait", "slack", "taut", "hang", "lower", "suspended", "parted"};
    return static_cast<std::uint8_t>(l) <= kLinkMax ? kNames[static_cast<std::uint8_t>(l)] : "?";
}
// The rope is tied at this end (its length counts for the other end too).
inline bool Tied(Link l) noexcept { return l == Link::slack || l == Link::taut || l == Link::hang || l == Link::lower; }

enum class HangMode : std::uint8_t {
    none = 0,   // the rope does nothing for a falling player (no save guard, or the shield is not in)
    lower = 1,  // it brakes the fall and lets him down
    full = 2,   // it holds him, and his partner can pull him up
};

struct LinkIn {
    double now_ms = 0.0;
    float dt = 0.0f;         // since the last Step, s
    bool rule = false;       // the host's rule has the rope, and the link session is up
    bool neighbour = false;  // there is somebody at this side
    bool fresh = false;      // his state is young and under our rule
    bool my_gate = false, his_gate = false;
    bool taken = false;      // the game itself moves him: a ladder, a climbing rope, a ride, a scene, a room. The rope keeps its hands off.
    bool cut = false;        // a load, our own teleport, a fault: the one way to lose the rope in the air
    double me[3] = {};
    float d = 0.0f;          // the way to him along the rope, m
    HangRope rope;           // .hold and .rest, as they are now
    float his_len = 0.0f;    // the length his end has, while his end is tied; else 0
    float my_step = 0.0f, his_step = 0.0f;  // the way each moved since the last Step (his: Leap), m
    float my_speed = 0.0f;   // before that step, m/s
    bool his_hung = false;   // he hangs on us
    bool airborne = false;   // steady (Steady)
    bool falling = true;     // in the air: he falls (or jumps). Else something of the game's holds him there, and that is no fall.
    float drop = 0.0f;       // below his last ground, m
    float vz = 0.0f;
    bool supports = false;   // the neighbour stands, or is held from his other side
    HangMode hang = HangMode::none;
    bool triggers = false;   // both held
};
struct LinkOut {
    Link state = Link::off;
    bool changed = false;
    const char* why = "";
    float len = 0.0f;         // the length in effect, for the solver
    float own = 0.0f;         // our own length, for the wire: were it the one in effect, each end would hold the other's old length
                              // up, and a long rope would never come in
    bool pull = false;        // Solve and Clip run with this side
    bool hang = false;        // HangPre and HangClip run with `rope` instead
    bool held = false;        // the rope carries him: his weight goes out, a save waits
    bool rescue = false;      // put him beside `rope.hold` (the partner's ground); stays on until a cut
    HangRope rope;
};

class LinkSide {
public:
    Link State() const noexcept { return state_; }
    // In the air on the rope: no save is taken now.
    bool OnRope() const noexcept { return state_ == Link::hang || state_ == Link::lower; }
    // The game stood still for him this long (a menu of his own while he hangs): that is no time on the rope.
    void Stood(double ms) noexcept {
        if (!(ms > 0.0)) return;
        for (double* t : {&open_ms_, &support_ms_, &up_ms_, &still_ms_, &lower_ms_}) *t += ms;
        for (double* t : {&asked_ms_, &rise_ms_})
            if (*t >= 0.0) *t += ms;
    }

    LinkOut Step(const Tune& t, const LinkIn& in) noexcept {
        const Link was = state_;
        rescue_ = false;
        const float dt = in.dt > 0.0f && std::isfinite(in.dt) ? std::min(in.dt, 1.0f) : 0.0f;
        const float eff = std::max(len_, in.his_len);
        // Someone put us elsewhere. The speed counts too: a hitch in a fall is not a teleport.
        const bool moved = in.my_step > 3.0f + 1.5f * std::fabs(in.my_speed) * dt;
        const bool bad = !std::isfinite(in.d) || !Finite(in.me, 3) || !Finite(in.rope.hold, 3) || !std::isfinite(in.rope.rest);
        if (in.cut || moved || bad) {
            if (Tied(state_)) Go(Link::suspended, in, in.cut ? "a load or a teleport" : moved ? "we were moved" : "a bad place");
            open_ms_ = in.now_ms;  // the half second starts over
            again_ = false;
        } else if (in.taken) {
            // Neither held nor let down nor put anywhere while the game has him, however long that takes and wherever it brings him.
            if (OnRope()) {
                again_ = true;
                std::memcpy(again_at_, in.me, sizeof(again_at_));
            }
            if (Tied(state_)) Go(Link::suspended, in, "the game moves him");
            else Standing(t, in, dt, eff);
            open_ms_ = in.now_ms;
        } else if (again_ && in.airborne && in.falling && std::hypot(in.me[0] - again_at_[0], in.me[1] - again_at_[1]) < 3.0 && in.me[2] < again_at_[2] + 3.0) {
            // A scene began while he hung, and it left him in the air there: let down, not dropped. (The game lets him fall behind the
            // scene, without harm, and mostly he stands below by then: 21 m in under 2 s. So the rope is as long as he is deep.)
            again_ = false;
            len_ = std::max(len_, static_cast<float>(Dist(rope_.hold, in.me)) + rope_.rest);
            Fall(Link::lower, in, "he is in the air again where he hung");
        } else if (OnRope()) {
            Hanging(t, in, dt);
        } else {
            if (in.now_ms - open_ms_ >= 400.0) again_ = false;
            Standing(t, in, dt, eff);
        }
        LinkOut o;
        o.state = state_;
        o.changed = state_ != was;
        o.why = why_;
        o.len = Tied(state_) ? std::max(len_, OnRope() ? 0.0f : in.his_len) : 0.0f;
        o.own = Tied(state_) ? len_ : 0.0f;
        o.pull = state_ == Link::slack || state_ == Link::taut;
        o.hang = OnRope();
        o.held = OnRope() && held_;
        o.rescue = rescue_;
        o.rope = rope_;
        o.rope.len = o.len;
        return o;
    }

private:
    void Go(Link s, const LinkIn& in, const char* why) noexcept {
        if (state_ == s) return;
        state_ = s;
        why_ = why;
        open_ms_ = in.now_ms;
    }
    void Fall(Link s, const LinkIn& in, const char* why) noexcept {
        if (!OnRope()) held_ = false, released_ = false, asked_ms_ = -1.0, up_ms_ = still_ms_ = in.now_ms, up_z_ = still_z_ = in.me[2];
        lowered_ = 0.0f;
        lower_ms_ = in.now_ms;
        rise_ms_ = -1.0;
        Go(s, in, why);
    }
    // off, wait, suspended, parted, slack, taut
    void Standing(const Tune& t, const LinkIn& in, float dt, float eff) noexcept {
        const bool there = in.rule && in.neighbour;
        const bool open = there && in.fresh && in.my_gate && in.his_gate && !in.taken;
        if (Tied(state_)) {
            const char* why = !in.rule ? "the rope is off" : !in.neighbour ? "he left" : !in.fresh ? "no news from him" : !in.my_gate ? "our gate" : !in.his_gate ? "his gate"
                              : in.his_step > 3.0f ? "he was moved" : in.d > 2.0f * (eff + t.band) ? "too far at once" : nullptr;
            if (why) {
                if (in.airborne && in.falling && Supported(in) && in.hang != HangMode::none) {
                    // Whoever falls does not lose the rope to a hiccup at the other end: from the last good place he is let down.
                    len_ = eff_;
                    Fall(Link::lower, in, why);
                    return;
                }
                Go(there ? Link::suspended : Link::off, in, why);
                return;
            }
            const bool holds = Supported(in);
            if (in.supports || !holds) rope_ = in.rope;  // else: where he last stood
            eff_ = eff;
            if (in.airborne && in.falling && in.vz < -0.5f && (in.drop > 1.0f || (in.d > eff && in.drop > 0.4f))) {
                len_ = eff;
                // Two who fall together do not hold each other. (Within half a second they do not know it yet: then each is let
                // down from where the other last stood.) Either way the rope is tied anew on the ground.
                if (!holds || in.hang == HangMode::none) Go(Link::suspended, in, holds ? "a fall, and no holding now" : "a fall with nobody to hold us");
                else if (in.hang == HangMode::full) Fall(Link::hang, in, "over an edge, the rope holds");
                else Fall(Link::lower, in, "over an edge, the rope lets us down");
                return;
            }
            // A long rope (after a ladder, a ride, a load) comes in, but never so far that it pulls by itself.
            if (len_ < t.length) len_ = t.length;  // the host made it longer
            if (len_ > t.length && !in.his_hung) len_ = std::max(t.length, std::min(len_, std::max(len_ - t.reel * dt, in.d - 0.5f * t.band)));
            const float now = std::max(len_, in.his_len);
            eff_ = now;
            if (in.d > now) Go(Link::taut, in, "taut");
            else Go(Link::slack, in, "slack");
            return;
        }
        if (!there) return Go(Link::off, in, !in.rule ? "the rope is off" : "nobody there");
        if (state_ == Link::off) Go(Link::wait, in, "a partner is there");
        if (!open || in.airborne || in.his_step > 3.0f) open_ms_ = in.now_ms;
        if (!open) return;
        if (state_ == Link::parted) {
            if (in.d <= t.length + 10.0f && in.now_ms - open_ms_ >= 500.0) Tie(t, in, "together again");
        } else if (in.d > static_cast<float>(kLinkMaxM)) {
            Go(Link::parted, in, "too far apart");
        } else if (in.now_ms - open_ms_ >= 500.0) {
            Tie(t, in, "tied");
        }
    }
    void Tie(const Tune& t, const LinkIn& in, const char* why) noexcept {
        len_ = eff_ = std::max(t.length, in.d);
        rope_ = in.rope;
        supported_ = false;
        Supported(in);
        Go(Link::slack, in, why);
    }
    // He holds us, or did a moment ago: a hop of his is not the end of the rope.
    bool Supported(const LinkIn& in) noexcept {
        if (in.supports) supported_ = true, support_ms_ = in.now_ms;
        else if (in.now_ms - support_ms_ > 700.0) supported_ = false;
        return supported_;
    }
    // hang, lower
    void Hanging(const Tune& t, const LinkIn& in, float dt) noexcept {
        if (!in.airborne) return Go(Link::suspended, in, state_ == Link::hang ? "back on the ground" : "let down to the ground");
        if (state_ == Link::hang) {
            // (The way to him counts besides his step: what he did while a menu of ours stood still is no step.)
            const char* why = !in.rule ? "the rope is off" : !in.neighbour ? "he left" : !in.fresh ? "no news from him" : !in.my_gate ? "our gate" : !in.his_gate ? "his gate"
                              : in.his_step > 3.0f ? "he was moved" : in.d > 2.0f * (len_ + t.band) ? "too far at once" : !Supported(in) ? "he lost his own footing" : in.hang != HangMode::full ? "no holding now" : nullptr;
            if (why) return Fall(Link::lower, in, why);  // from the last good place
            if (in.supports) rope_ = in.rope;
        }
        const float leg = static_cast<float>(Dist(rope_.hold, in.me)), path = leg + rope_.rest;
        if (!held_ && path > len_) {
            held_ = true;
            up_ms_ = still_ms_ = in.now_ms;
            up_z_ = still_z_ = in.me[2];
        }
        if (!held_) return;  // still falling, the rope loose
        if (std::fabs(in.me[2] - still_z_) > 0.2) still_z_ = in.me[2], still_ms_ = in.now_ms;
        const bool stuck = in.now_ms - still_ms_ > 3000.0;
        const float room = len_ + t.hangfrac * t.band - path;
        if (state_ == Link::hang) {
            if (in.me[2] > up_z_ + 0.3) up_z_ = in.me[2], up_ms_ = in.now_ms;
            // Holding both triggers is also how one keeps his balance, and he may hold them already. So they count as "let me down"
            // only after he let go of them once on the rope.
            if (!in.triggers) released_ = true, asked_ms_ = -1.0;
            else if (released_ && asked_ms_ < 0.0) asked_ms_ = in.now_ms;
            if (asked_ms_ >= 0.0 && in.now_ms - asked_ms_ >= 1000.0) return Fall(Link::lower, in, "he asked to be let down");
            const bool top = leg < 1.0f;
            if (!top) rise_ms_ = -1.0;
            else if (rise_ms_ < 0.0) rise_ms_ = in.now_ms;
            // up at the edge, or pulled and caught under it
            rescue_ = (top && in.now_ms - rise_ms_ > 1500.0) || (stuck && room < -0.4f * t.band);
            if (!rescue_ && in.now_ms - up_ms_ > 25000.0) Fall(Link::lower, in, "he hung too long");
            return;
        }
        // The rope runs out under him without end: there is no place where it drops him.
        if (room < 0.5f) len_ += t.vlower * dt, lowered_ += t.vlower * dt;
        rescue_ = lowered_ > t.lower_max || in.now_ms - lower_ms_ > 40000.0 || (stuck && room > 0.25f);
    }

    Link state_ = Link::off;
    const char* why_ = "";
    double open_ms_ = 0.0;
    float len_ = 0.0f, eff_ = 0.0f;  // our own length; the longer of the two, when we last had news
    HangRope rope_;                  // the last good place of the hold
    bool supported_ = false;
    double support_ms_ = 0.0;
    // on the rope
    bool held_ = false, released_ = false, rescue_ = false;
    double asked_ms_ = -1.0, up_ms_ = 0.0, up_z_ = 0.0, still_ms_ = 0.0, still_z_ = 0.0, rise_ms_ = -1.0, lower_ms_ = 0.0;
    float lowered_ = 0.0f;
    // the game took him off the rope in the air, and where
    bool again_ = false;
    double again_at_[3] = {};
};

}  // namespace st::tetherrules
