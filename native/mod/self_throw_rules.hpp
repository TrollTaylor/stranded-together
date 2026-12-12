// Round 13 (Discord: "the guest is flying in the air infinitely even after reloading save"; docs/real-partner-body.md "The
// self body throws Sam"): the self view's throw guard, the pure part. No game memory, no Windows: unit-tested in
// tests/self_throw_rules_tests.cpp. The game side: real_body.cpp (ThrowSample in Sam's update, ThrowWatch in the self stats).
//
// The reporter's guest played the cinematic Cliff body (cliff_fbk) as her self view. Her own Sam's world moved 20-60 cm per
// record at about 190 fps, the step reversing every few frames, he was thrown off the slope south of the spawn and died 21-25 m
// lower; every reload re-spawned the same body at Sam and it began again. The old tour run 20261209-092405 threw a standing
// Sam the same way with cliff_fbk and security_v02/v02b/v03/v04 (not with cliff_tar, cliff_naked or security_v01).
//
// The guard watches Sam's world in his own update while a self body is live, in windows of about a second, and judges each:
//   shake: the path is fast (kShakeSpeed m/s and over) and the step jerks kShakeJerks times or more: a step that differs from
//          the one before by more than 0.75 of it and by more than 25 cm (follow mode 4's consistency gate, self_predict.hpp
//          StepConsistent), AND whose velocity differs from the one before by more than 0.75 of it and by more than 7.5 m/s
//          (25 cm at 30 fps). Only between evenly timed samples: the step is judged when this sample's and the two before's
//          frame times are within kUnevenRatio of each other (self_predict's Decide applies its gate only when span2_ms <=
//          2.5 frame_ms). The fixer's review of round 13: on raw steps alone one frame hitch made two jerks (a sprint at 8 m/s,
//          190 fps, a 40 ms hitch: 4 cm -> 32 cm -> 4 cm), so two hitches a second for two seconds tripped the guard. Nothing
//          Sam does on foot looks like a shake: a walk's steps change by millimetres, a fall's by about 1 cm a frame, a hard
//          landing jerks once. Run 20261212-001655 (cliff_fbk, 30 fps): 14 of 31 steps jerked in a second, the path 16-18 m/s;
//          the controls 0. The reversals (over 120 degrees) are logged, not judged: that run's throws had none;
//   drag:  his path across the ground is kDragSpeed m/s or faster (a run is 3-6 m/s, the speed skeleton's under 9). Run
//          20261212-001655 with follow mode 2 (the body at his world, no prediction): cliff_fbk dragged him 13-17 m/s, smoothly;
//   lift:  he rose kLiftM or more within the window and is still that high at its end (on foot he climbs about 1 m/s).
// A window with Sam seated (a vehicle), carried, his own capsule out of the world (a ladder, a zipline, a scripted
// sequence: partner_collision's check), teleported (a step over kTeleportM), in a load, a cutscene or a menu is not judged
// (excluded) and breaks a run of bad windows. kTripWindows bad windows in a row trip the guard.
#pragma once
#include <cmath>
#include <cstdint>

namespace st::selfthrow {

inline constexpr double kShakeSpeed = 6.0;     // m/s along the path
inline constexpr unsigned kShakeJerks = 3;     // jerks in the window
inline constexpr double kJerkFloorM = 0.25;    // a jerk: the step changed by more than this (self_predict.hpp kGateFloorM)
inline constexpr double kJerkRatio = 0.75;     // ... and by more than this share of the step before (kGateRatio)
inline constexpr double kJerkFloorMps = 7.5;   // ... and the velocity changed by more than this (and kJerkRatio of the one before)
inline constexpr double kUnevenRatio = 2.5;    // frame times further apart than this: the steps around them are not compared
inline constexpr unsigned kSteadySteps = 2;    // ... this many evenly timed steps in a row before a step is compared again
inline constexpr double kRevStepM = 0.04;      // both steps of a reversal at least this long (logged only)
inline constexpr double kRevCos = -0.5;        // the angle between them over 120 degrees
inline constexpr double kDragSpeed = 11.0;     // m/s along the path across the ground (x, y)
inline constexpr double kLiftM = 2.5;          // risen within the window
inline constexpr double kLiftKeepM = 2.0;      // ... and still this much above the window's start at its end
inline constexpr double kTeleportM = 3.0;      // a single step this long is a teleport: the window is not judged
inline constexpr double kMinGapMs = 1.5;       // samples closer than this are the same frame (a second update)
inline constexpr unsigned kMinSamples = 10;    // fewer samples: not judged
inline constexpr double kMinSecs = 0.5;        // a shorter window: not judged
inline constexpr unsigned kTripWindows = 2;    // bad windows in a row

// Session.ini self_throw_guard: 0 off, 1 watch and log only, 2 watch and act (the body torn down for this world, then for the
// session on a second trip).
inline constexpr int kGuardOff = 0, kGuardLog = 1, kGuardAct = 2;
inline int ClampGuard(int v) noexcept { return v < kGuardOff ? kGuardOff : v > kGuardAct ? kGuardAct : v; }

struct Window {
    // continuity across windows (kept by Reset)
    bool have_prev = false, have_dp = false;
    double prev[3] = {}, prev_dp[3] = {}, prev_ms = 0;
    double prev_dt = 0;   // the step before's frame time (s); 0 none
    unsigned steady = 0;  // evenly timed steps in a row (kUnevenRatio)
    // this window
    unsigned n = 0, revs = 0, jerks = 0, seated = 0, teleports = 0, uneven = 0;
    double path = 0, hpath = 0, secs = 0;
    bool have_first = false;
    double first[3] = {}, last[3] = {};
    double z_min = 0, z_max = 0, run_min = 0, rise = 0;
};

inline double Len3(const double (&d)[3]) noexcept { return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); }

// A new window; the last sample stays the reference for the next step.
inline void Reset(Window& w) noexcept {
    Window nw;
    nw.have_prev = w.have_prev, nw.have_dp = w.have_dp, nw.prev_ms = w.prev_ms, nw.prev_dt = w.prev_dt, nw.steady = w.steady;
    for (int i = 0; i < 3; ++i) nw.prev[i] = w.prev[i], nw.prev_dp[i] = w.prev_dp[i];
    w = nw;
}
// Forget the reference too (a new body, a new player entity).
inline void Clear(Window& w) noexcept { w = Window{}; }

// One sample of Sam's world (metres) at `ms`. `ride`: seated, carried or his capsule out of the world now.
inline void Add(Window& w, const double (&p)[3], double ms, bool ride) noexcept {
    for (double v : p)
        if (!std::isfinite(v)) return;
    if (!std::isfinite(ms)) return;
    if (w.have_prev && ms - w.prev_ms < kMinGapMs && ms >= w.prev_ms) return;  // the same frame's second update
    if (!w.have_first) {
        w.have_first = true;
        for (int i = 0; i < 3; ++i) w.first[i] = p[i];
        w.z_min = w.z_max = w.run_min = p[2];
    }
    if (ride) ++w.seated;
    if (w.have_prev) {
        const double dt = (ms - w.prev_ms) / 1000.0;
        double dp[3];
        for (int i = 0; i < 3; ++i) dp[i] = p[i] - w.prev[i];
        const double len = Len3(dp);
        if (len > kTeleportM || !(dt > 0) || dt > 0.5) {
            if (len > kTeleportM) ++w.teleports;
            w.have_dp = false;
            w.prev_dt = 0;
            w.steady = 0;
        } else {
            ++w.n;
            w.path += len;
            w.hpath += std::sqrt(dp[0] * dp[0] + dp[1] * dp[1]);
            w.secs += dt;
            // evenly timed: this frame time within kUnevenRatio of the one before (a hitch, or the step after it, is not)
            const bool even = w.prev_dt > 0 && dt <= w.prev_dt * kUnevenRatio && dt * kUnevenRatio >= w.prev_dt;
            if (even) ++w.steady;
            else w.steady = 0, w.uneven += w.prev_dt > 0 ? 1u : 0u;
            if (w.have_dp) {
                const double lp = Len3(w.prev_dp);
                if (len >= kRevStepM && lp >= kRevStepM) {
                    const double c = (dp[0] * w.prev_dp[0] + dp[1] * w.prev_dp[1] + dp[2] * w.prev_dp[2]) / (len * lp);
                    if (c < kRevCos) ++w.revs;
                }
                if (w.steady >= kSteadySteps) {
                    // the step (follow mode 4's gate) and the velocity both jerk
                    const double dd[3] = {dp[0] - w.prev_dp[0], dp[1] - w.prev_dp[1], dp[2] - w.prev_dp[2]};
                    const double lim = kJerkRatio * lp > kJerkFloorM ? kJerkRatio * lp : kJerkFloorM;
                    double dv[3];
                    for (int i = 0; i < 3; ++i) dv[i] = dp[i] / dt - w.prev_dp[i] / w.prev_dt;
                    const double pv = lp / w.prev_dt;
                    const double vlim = kJerkRatio * pv > kJerkFloorMps ? kJerkRatio * pv : kJerkFloorMps;
                    if (Len3(dd) > lim && Len3(dv) > vlim) ++w.jerks;
                }
            }
            for (int i = 0; i < 3; ++i) w.prev_dp[i] = dp[i];
            w.have_dp = true;
            w.prev_dt = dt;
        }
    }
    if (p[2] < w.z_min) w.z_min = p[2];
    if (p[2] > w.z_max) w.z_max = p[2];
    if (p[2] < w.run_min) w.run_min = p[2];
    if (p[2] - w.run_min > w.rise) w.rise = p[2] - w.run_min;
    for (int i = 0; i < 3; ++i) w.prev[i] = p[i], w.last[i] = p[i];
    w.prev_ms = ms;
    w.have_prev = true;
}

enum class Kind : std::uint8_t { calm, shake, drag, lift, excluded, thin };
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::calm: return "calm";
        case Kind::shake: return "shake";
        case Kind::drag: return "drag";
        case Kind::lift: return "lift";
        case Kind::excluded: return "not judged";
        case Kind::thin: return "too few samples";
    }
    return "?";
}

struct Verdict {
    Kind kind = Kind::thin;
    double speed = 0;  // m/s along the path
    double hspeed = 0; // m/s along the path across the ground
    double net = 0;    // m/s first to last
    double rise = 0, z_min = 0, z_max = 0;
    unsigned revs = 0, jerks = 0, n = 0;
    bool bad() const noexcept { return kind == Kind::shake || kind == Kind::drag || kind == Kind::lift; }
};

// `excluded`: a load, a cutscene, a menu or Sam not in the world at some point of the window (the game side's flag).
inline Verdict Judge(const Window& w, bool excluded) noexcept {
    Verdict v;
    v.n = w.n, v.revs = w.revs, v.jerks = w.jerks, v.rise = w.rise, v.z_min = w.z_min, v.z_max = w.z_max;
    if (w.secs > 0) {
        v.speed = w.path / w.secs;
        v.hspeed = w.hpath / w.secs;
        double d[3];
        for (int i = 0; i < 3; ++i) d[i] = w.last[i] - w.first[i];
        v.net = Len3(d) / w.secs;
    }
    if (excluded || w.seated || w.teleports) return v.kind = Kind::excluded, v;
    if (w.n < kMinSamples || w.secs < kMinSecs) return v.kind = Kind::thin, v;
    if (v.speed >= kShakeSpeed && w.jerks >= kShakeJerks) return v.kind = Kind::shake, v;
    if (v.hspeed >= kDragSpeed) return v.kind = Kind::drag, v;
    if (w.rise >= kLiftM && w.last[2] - w.first[2] >= kLiftKeepM) return v.kind = Kind::lift, v;
    return v.kind = Kind::calm, v;
}

// The run of bad windows. True when this window trips the guard (kTripWindows in a row; the run starts again after a trip).
struct Run {
    unsigned bad = 0;
};
inline bool Step(Run& r, const Verdict& v) noexcept {
    if (!v.bad()) {
        r.bad = 0;
        return false;
    }
    if (++r.bad < kTripWindows) return false;
    r.bad = 0;
    return true;
}

// What a trip does with mode 2: the first trip of a body tears it down for this world (a transient refusal: a new world tries
// it again), the second refuses it for the session.
enum class Act : std::uint8_t { none, log, world, session };
inline Act OnTrip(int mode, unsigned trips_before) noexcept {
    if (mode <= kGuardOff) return Act::none;
    if (mode == kGuardLog) return Act::log;
    return trips_before == 0 ? Act::world : Act::session;
}

}  // namespace st::selfthrow
