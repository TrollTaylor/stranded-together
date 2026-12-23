// Round 17 (R3, one tester's stutter while hosting; docs/features.md "Performance"): the mod's own cost on the game thread, always
// measured and logged (key perf_log, default 1; log only, never native UI). The pure part: perf_rules.hpp.
//
//   * player_sync's per-frame Tick is timed as a whole (QPC), and each module call in it (ST_PERF below), so a tester's log names
//     the module behind a hitch; the gap between ticks while Sam is awake in the world is the game's frame time.
//   * '[perf] machine: ...' once at the first world: the CPU brand string, the logical processors, a 2,000-call mem::Rd bench (the
//     cost of one mod read: a kernel call, a property of the machine) and a 2,000-call QPC bench. A timer over 0.5 us per call (a
//     hypervisor's) turns the per-module timers off for the session: the cost line must not become a cost on a slow-kernel machine.
//   * '[perf] 60 s: ...' every minute in the world (perf_rules.hpp FormatWindow), then the actor index's own line.
//   * the debug action `perf`: 0 the current window now ('[perf] now (<s> s): ...'), 1 the benches again, 2 a new window.
// Game thread only.
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::perfcost {

void Init(const Config& config) noexcept;
bool LogOn() noexcept;      // perf_log
bool AloneOn() noexcept;    // perf_alone (the alone gates; read by enemy_target, carrier_share, partner_gear)

// QPC in microseconds (any thread).
double NowUs() noexcept;
// A module call's site, registered once (the name is a string literal, kept).
int Site(const char* name) noexcept;
void AddCall(int site, double us) noexcept;
bool ModulesOn() noexcept;  // perf_log and a cheap timer

struct Scope {
    int site;
    double t0;
    explicit Scope(int s) noexcept : site(s), t0(ModulesOn() ? NowUs() : -1.0) {}
    ~Scope() {
        if (t0 >= 0) AddCall(site, NowUs() - t0);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

// The whole tick: t0_us from NowUs() before it, `in_world` = our Sam awake in the world with no load or post-load setup (the
// frame gap is counted then; the machine bench runs after 5 s of it).
void TickDone(double t0_us, double now_ms, bool in_world) noexcept;

// The debug action `perf` (debug_actions.cpp): 0 the current window now, 1 the benches again, 2 a new window.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::perfcost

// A module call in player_sync's Tick, timed under its own name: ST_PERF("esync::Tick", esync::Tick(ein, now));
#define ST_PERF(name, ...)                                     \
    do {                                                       \
        static const int st_perf_site_ = ::st::perfcost::Site(name); \
        ::st::perfcost::Scope st_perf_scope_(st_perf_site_);   \
        __VA_ARGS__;                                           \
    } while (0)
