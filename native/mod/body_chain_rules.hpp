// Round 13 (Discord: "the guest appears as the hologram object and not a character"; docs/real-partner-body.md "The body
// chain climbs back"): the partner body chain's recovery and its load clocks, the pure part. No game memory, no Windows:
// unit-tested in tests/body_chain_rules_tests.cpp. The game side: player_sync.cpp (ClimbToReal, the arms), real_body.cpp and
// partner_holo.cpp (the held load clocks).
//
// The user's session (host log 20261211-230305): the host's own pause menu stalled a partner body load; the 20 s / 15 s load
// timeouts counted the paused time; one timeout refused the real body on the partner slot for the session, two the hologram
// item, so the chain fell to the marker prop and nothing climbed back for 38 minutes (until the host's F9 Respawn partner).
#pragma once
#include <cstdint>

namespace st::bodychain {

// ---------------------------------------------------------------- the climb back to the real body (body_recover=1)
// After any fallback below 'real' that ReturnToReal does not own (a load timeout, a refusal, a hologram rejection), the chain
// tries the real body again while the partner's joint frames flow: 60 s after the fallback, then 120 s, then every 300 s, at
// most kClimbMaxTries per world, so a body that truly cannot load does not flap the marker. A new world, a new link session,
// the end of this game's stop and a new character from the partner arm it again at once (2 s, the count back to 0).
inline constexpr unsigned kClimbMaxTries = 5;
inline constexpr double kClimbArmMs = 2000;
inline constexpr double kJointsFreshMs = 500;
inline constexpr double ClimbDelay(unsigned tries) noexcept { return tries == 0 ? 60000.0 : tries == 1 ? 120000.0 : 300000.0; }

struct Climb {
    unsigned tries = 0;  // climbs since the last arm (this world)
    double next_ms = 0;  // when the next climb may run; 0 = not armed
    unsigned total = 0;  // every climb this process (the status line)
};
// A fallback below 'real': the next climb after the backoff (an earlier, already armed time stays).
inline void OnFallBack(Climb& c, double now) noexcept {
    const double at = now + ClimbDelay(c.tries);
    if (c.next_ms <= 0 || c.next_ms < now || c.next_ms > at) c.next_ms = at;
}
// A new world, a new link session, the end of our stop, a new character: try again in 2 s with a fresh count.
inline void Arm(Climb& c, double now) noexcept {
    c.tries = 0;
    c.next_ms = now + kClimbArmMs;
}
// The end of this game's stop: the next climb in 2 s, the count kept (opening and closing the map must not lift the cap).
inline void ArmSoon(Climb& c, double now) noexcept {
    if (c.tries < kClimbMaxTries && (c.next_ms <= 0 || c.next_ms > now + kClimbArmMs)) c.next_ms = now + kClimbArmMs;
}
// The real body is live again: no climb pending, the count starts over.
inline void Reached(Climb& c) noexcept {
    c.tries = 0;
    c.next_ms = 0;
}
inline bool Due(const Climb& c, double now) noexcept { return c.next_ms > 0 && now >= c.next_ms && c.tries < kClimbMaxTries; }
// A climb ran: the next one (if this one falls back again) after the next step of the backoff.
inline void Tried(Climb& c, double now) noexcept {
    ++c.tries, ++c.total;
    c.next_ms = c.tries < kClimbMaxTries ? now + ClimbDelay(c.tries) : 0;
}

struct ClimbIn {
    bool recover = false;       // session.ini body_recover
    bool body_real = false;     // the chain is at 'real' already
    bool starved = false;       // a starvation fallback: ReturnToReal owns it
    bool known = false;         // the partner's character is known (an STJ1 frame this link session)
    double joints_age_ms = 1e9; // since the newest playable STJ1 frame
    bool local_stop = false;    // this game is paused / loading (no load would finish)
    bool local_active = false;  // our Sam is awake
    bool available = false;     // realbody::Available()
    bool loading = false;       // a partner body load is in flight
};
// nullptr: the climb may run now (when Due); else why not (the status line).
inline const char* ClimbBlock(const ClimbIn& in) noexcept {
    if (!in.recover) return "body_recover=0";
    if (in.body_real) return "the body is real";
    if (in.starved) return "a starvation fallback (ReturnToReal brings it back)";
    if (!in.available) return "the real body is unavailable";
    if (!in.known) return "the partner's character is not known yet";
    if (in.joints_age_ms > kJointsFreshMs) return "no fresh joint frames";
    if (in.local_stop) return "this game is stopped";
    if (!in.local_active) return "our Sam is asleep";
    if (in.loading) return "a body load is in flight";
    return nullptr;
}

// ---------------------------------------------------------------- a body load that failed (real_body.cpp LoadFailed)
// A load that ended without saying anything about the body (the 20 s timeout, the game's cancel, a stall).
//   the self slot: tried again up to body_load_tries times, then refused until a new world loads (issue #1);
//   a partner slot (the first or the second partner), body_recover=0: refused for the session at once (as before round 13);
//   a partner slot, body_recover=1: refused at once, but only until a new world, a new link session or the climb back
//     (ForgetLoadRefusals). The fixer's review of round 13: the builder's first version retried the partner slots too (up to
//     body_load_tries, 20 s each), so each climb at a body that still could not load (and a genuinely stalled first load) left
//     the host with no partner body for about a minute where it used to show the hologram after 20 s, and the second
//     partner, with player_sync's 30 s backoff on top, about 94 s before the Sam fallback. The paused clock is body_pause_defer's
//     job; the way back is the climb's.
enum class LoadFail : std::uint8_t { retry, refuse_world, refuse_session };
inline LoadFail OnLoadFailed(bool self_slot, bool recover, bool tries_used_up) noexcept {
    if (self_slot) return tries_used_up ? LoadFail::refuse_world : LoadFail::retry;
    return recover ? LoadFail::refuse_world : LoadFail::refuse_session;
}

// ---------------------------------------------------------------- the load clocks held while this game is stopped
// (body_pause_defer=1) A partner body load already in flight when this game's pause opens: its start time moves forward by the
// stopped time, so the 20 s (real) / 15 s (hologram) timeout counts only the time the game ran. Called on every poll of the
// load: last_poll_ms is the previous poll (0: the first), held_ms sums the time held (the timeout line says it).
struct LoadClock {
    double started_ms = 0;
    double last_poll_ms = 0;
    double held_ms = 0;
};
inline void ClockStart(LoadClock& c, double now) noexcept { c.started_ms = now, c.last_poll_ms = now, c.held_ms = 0; }
// One poll; returns true when this poll held the clock (the first held poll of a load logs).
inline bool ClockPoll(LoadClock& c, double now, bool hold) noexcept {
    bool held = false;
    if (hold && c.last_poll_ms > 0 && now > c.last_poll_ms) {
        const double d = now - c.last_poll_ms;
        c.started_ms += d;
        c.held_ms += d;
        held = true;
    }
    c.last_poll_ms = now;
    return held;
}
inline double ClockElapsed(const LoadClock& c, double now) noexcept { return now - c.started_ms; }

}  // namespace st::bodychain
