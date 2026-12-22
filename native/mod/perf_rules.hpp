// Round 17 (R3, one tester's stutter while hosting): the mod's own per-frame cost, the pure part. No game memory, no Windows:
// unit-tested in tests/perf_rules_tests.cpp. The game side: perf_cost.cpp (the QPC timers around player_sync's per-frame Tick and
// its module calls, the [perf] lines), actor_index.cpp (one shared registry index read a slice per frame), and the alone gates in
// enemy_target.cpp (the MULE table's registration), carrier_share.cpp (the no-carts walk cadence) and partner_gear.cpp (our gear
// read rate).
//
// Every mod read of game memory is a ReadProcessMemory call (a kernel transition), whose cost is a property of the machine: the
// tester's PC reads about 2.7x slower than the test PC, so a full walk of the game's actor registry (about 12,100 actors in every
// world) that takes 9 ms here takes about 23 ms there, a dropped frame at a 60 fps cap. The fixes spread that work over frames
// and skip it when nothing uses it (no partner); this file holds their numbers.
//
// The user's native-UI rule: nothing here is shown; the [perf] lines go to the mod's own log only.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace st::perfrules {

// ---------------------------------------------------------------- the cost line (perf_cost.cpp, key perf_log)
inline constexpr double kWindowMs = 60000;         // one '[perf] 60 s:' line a minute while in the world
inline constexpr double kTickOverMs[3] = {2, 4, 8};  // the mod tick's own time
inline constexpr double kFrameOverMs[2] = {20, 33};  // the gap between ticks (the game's frame) while Sam is awake in the world
inline constexpr double kSlowCallMs = 2;          // a module call over this is "slow" (listed by name)
inline constexpr double kQpcSlowUs = 0.5;         // a QPC call over this (a hypervisor's timer): the per-module timers stay off
inline constexpr double kBenchAfterMs = 5000;     // the machine line: after 5 s awake in the world (not during a load)
inline constexpr unsigned kBenchCalls = 2000;
inline constexpr unsigned kSlowListed = 6;        // at most this many modules named in one line

// The per-module timers are worth their cost only on a machine whose timer is cheap (a QPC call well under a microsecond).
inline bool ModuleTimersOn(double qpc_us_per_call) noexcept { return qpc_us_per_call >= 0 && qpc_us_per_call <= kQpcSlowUs; }

// How the window's values are spread, for the load gate (tools/testenv/scenarios/players-load-8.txt): a hidden run's frame rate is
// capped and shared by several games, so medians and p99 say more than a mean. Fixed bins: nothing is kept per frame.
struct Spread {
    static constexpr unsigned kBins = 256;
    std::uint32_t bin[kBins] = {};
    void Add(double v, double width) noexcept {
        const double b = v / width;
        ++bin[b >= kBins ? kBins - 1 : static_cast<unsigned>(b)];
    }
    // The value `share` (0..1) of them are at or under: the upper edge of its bin (the last bin holds everything above).
    double At(double share, double width) const noexcept {
        std::uint64_t all = 0, sum = 0;
        for (const std::uint32_t n : bin) all += n;
        if (!all) return 0;
        for (unsigned i = 0; i < kBins; ++i)
            if (sum += bin[i]; static_cast<double>(sum) >= share * static_cast<double>(all)) return (i + 1) * width;
        return kBins * width;
    }
};
inline constexpr double kTickBinMs = 0.1, kFrameBinMs = 0.5;  // up to 25.6 ms and 128 ms

struct Window {
    Spread tick_spread, frame_spread;
    unsigned ticks = 0, over[3] = {0, 0, 0};
    double tick_sum_us = 0, tick_max_us = 0;
    unsigned frames = 0, fover[2] = {0, 0};
    double frame_sum_ms = 0, frame_max_ms = 0;
    double start_ms = -1;  // the window's first tick (-1: none yet)

    void AddTick(double us) noexcept {
        if (!(us >= 0) || !std::isfinite(us)) return;
        ++ticks, tick_sum_us += us;
        if (us > tick_max_us) tick_max_us = us;
        tick_spread.Add(us / 1000.0, kTickBinMs);
        for (int i = 0; i < 3; ++i)
            if (us > kTickOverMs[i] * 1000.0) ++over[i];
    }
    void AddFrame(double ms) noexcept {
        if (!(ms > 0) || !std::isfinite(ms) || ms > 10000) return;  // a gap over 10 s is not a frame (a load, a debugger)
        ++frames, frame_sum_ms += ms;
        if (ms > frame_max_ms) frame_max_ms = ms;
        frame_spread.Add(ms, kFrameBinMs);
        for (int i = 0; i < 2; ++i)
            if (ms > kFrameOverMs[i]) ++fover[i];
    }
    double TickMeanMs() const noexcept { return ticks ? tick_sum_us / ticks / 1000.0 : 0.0; }
    double FrameMeanMs() const noexcept { return frames ? frame_sum_ms / frames : 0.0; }
    void Reset(double now_ms) noexcept { *this = Window{}, start_ms = now_ms; }
    // the window is due for its line (kWindowMs since its first tick)
    bool Due(double now_ms) const noexcept { return start_ms >= 0 && now_ms - start_ms >= kWindowMs; }
};

struct Module {
    const char* name = nullptr;
    unsigned calls = 0, slow = 0;
    double sum_us = 0, max_us = 0;
    void Add(double us) noexcept {
        if (!(us >= 0) || !std::isfinite(us)) return;
        ++calls, sum_us += us;
        if (us > max_us) max_us = us;
        if (us > kSlowCallMs * 1000.0) ++slow;
    }
    double MeanUs() const noexcept { return calls ? sum_us / calls : 0.0; }
    void Reset() noexcept { calls = 0, slow = 0, sum_us = 0, max_us = 0; }
};

// "mod tick p50 0.4 p95 0.9 p99 1.6 ms; frame p50 16.5 p95 17.0 p99 21.0 ms (3600 frames)"
inline int FormatSpread(const Window& w, char* out, std::size_t cap) noexcept {
    const auto t = [&w](double s) { return w.tick_spread.At(s, kTickBinMs); };
    const auto f = [&w](double s) { return w.frame_spread.At(s, kFrameBinMs); };
    return std::snprintf(out, cap, "mod tick p50 %.1f p95 %.1f p99 %.1f ms; frame p50 %.1f p95 %.1f p99 %.1f ms (%u frames)", t(0.5), t(0.95), t(0.99), f(0.5), f(0.95), f(0.99), w.frames);
}

// The line's body (after its "[perf] <label>: " head): every count carries its own threshold word, so a scenario reads one count
// (`over 8 ms: [0-2];`). The slow modules: those with a call over kSlowCallMs, the largest max first, at most kSlowListed.
// Returns the characters written (snprintf's rule).
inline int FormatWindow(const Window& w, const Module* mods, std::size_t n, bool modules_on, char* out, std::size_t cap) noexcept {
    if (!out || cap == 0) return 0;
    int len = std::snprintf(out, cap,
                            "mod tick mean %.2f ms, max %.1f ms; ticks over 2 ms: %u, over 4 ms: %u, over 8 ms: %u; frames over 20 ms: %u, "
                            "over 33 ms: %u (mean %.1f ms, max %.1f ms); slow modules: ",
                            w.TickMeanMs(), w.tick_max_us / 1000.0, w.over[0], w.over[1], w.over[2], w.fover[0], w.fover[1], w.FrameMeanMs(),
                            w.frame_max_ms);
    auto put = [&](const char* fmt, auto... a) {
        if (len < 0 || static_cast<std::size_t>(len) >= cap) return;
        const int k = std::snprintf(out + len, cap - static_cast<std::size_t>(len), fmt, a...);
        if (k > 0) len += k;
    };
    if (!modules_on) {
        put("%s", "not timed (the per-module timers are off on this machine)");
        return len;
    }
    // the slow ones, the largest max first (a fixed array: no allocation; modules past kModuleCap are not listed)
    constexpr std::size_t kModuleCap = 256;
    const Module* slow[kModuleCap];
    std::size_t ns = 0;
    for (std::size_t i = 0; i < n && ns < kModuleCap; ++i)
        if (mods[i].slow && mods[i].name) slow[ns++] = &mods[i];
    const std::size_t shown = (std::min<std::size_t>)(ns, kSlowListed);
    std::partial_sort(slow, slow + shown, slow + ns, [](const Module* x, const Module* y) { return x->max_us > y->max_us; });
    bool listed_any = false;
    for (std::size_t k = 0; k < shown; ++k) {
        put("%s%s (%u calls over 2 ms, mean %.0f us, max %.1f ms)", listed_any ? ", " : "", slow[k]->name, slow[k]->slow, slow[k]->MeanUs(),
            slow[k]->max_us / 1000.0);
        listed_any = true;
    }
    if (!listed_any) put("%s", "none");
    return len;
}

// ---------------------------------------------------------------- the actor index (actor_index.cpp, key actor_index)
// One resumable pass over the registry spread over frames: about `last_total` header reads per `period_ms`, at the measured
// frame gap (clamped to 4..50 ms: a hitch never asks for a whole pass in one frame).
inline constexpr unsigned kIndexMinReads = 128, kIndexMaxReads = 3000;
inline constexpr double kIndexPeriodPartnerMs = 500, kIndexPeriodAloneMs = 2000, kIndexSlackMs = 500, kIndexCallAgeMs = 1000;
inline unsigned IndexBudget(unsigned last_total, double dt_ms, double period_ms) noexcept {
    if (!(period_ms > 0)) return kIndexMaxReads;
    const double dt = std::clamp(std::isfinite(dt_ms) ? dt_ms : 50.0, 4.0, 50.0);
    const double want = std::ceil(static_cast<double>(last_total) * dt / period_ms);
    return static_cast<unsigned>(std::clamp(want, static_cast<double>(kIndexMinReads), static_cast<double>(kIndexMaxReads)));
}
inline double IndexPeriodMs(bool partner) noexcept { return partner ? kIndexPeriodPartnerMs : kIndexPeriodAloneMs; }
// How old a finished pass may be for a consumer: the period, the last pass's overrun past it, and a slack. A consumer that makes a
// game call on a listed actor asks for at most kIndexCallAgeMs with a partner (it re-reads the actor's header before the call).
inline double IndexMaxAgeMs(double period_ms, double last_overrun_ms) noexcept {
    return period_ms + (last_overrun_ms > 0 && std::isfinite(last_overrun_ms) ? last_overrun_ms : 0.0) + kIndexSlackMs;
}
inline double IndexCallAgeMs(double max_age_ms, bool partner) noexcept { return partner ? (std::min)(max_age_ms, kIndexCallAgeMs) : max_age_ms; }
// The pass starts over when the registry object or its group array moved (a new world, a reallocation): nothing read is trusted.
inline bool IndexRestart(std::uintptr_t reg_was, std::uintptr_t reg_now, std::uintptr_t garr_was, std::uintptr_t garr_now) noexcept {
    return reg_was != reg_now || garr_was != garr_now;
}
// The group being visited changed its slot array or its count between ticks (it grew, streaming): the visit goes on from the same
// slot index on the new array, clamped to the new count (a slot read twice is a duplicate dropped at the end; one skipped is found
// by the next pass). A restart here would starve the index in an open world that streams all the time.
inline int IndexContinueSlot(int slot, int new_count) noexcept { return slot < 0 ? 0 : slot > new_count ? (new_count < 0 ? 0 : new_count) : slot; }
// A group's count as every registry walker reads it: 1..8192, else the group is skipped.
inline bool GroupCountOk(std::int32_t n) noexcept { return n > 0 && n <= 8192; }
inline bool GroupsOk(std::int32_t n) noexcept { return n > 0 && n <= 512; }
// Round 17 review (finding 5): a pass spans frames, so one actor can be missed in one generation (another removed and added in
// its group between two ticks shifts the slots with no visible move). The MULE table (enemy_target.cpp Register) drops a
// registered MULE that a pass did not list only when the MULE manager no longer lists its id, or it was missed kIndexMissGrace
// passes in a row: a single miss no longer resets its pick (cur / rule / since), which could flip its target for a second.
inline constexpr unsigned kIndexMissGrace = 1;
inline bool IndexMissKeeps(bool still_member, unsigned misses_before) noexcept { return still_member && misses_before < kIndexMissGrace; }

// ---------------------------------------------------------------- the alone gates (key perf_alone)
// "A partner" is the partner's HELLO on the link (scene::PeerHelloKnown): it drops with the link.
// The MULE table (enemy_target.cpp): registration (a full registry walk a second) only with a partner; a table left from a partner
// who left is retired after kTableRetireMs alone.
inline constexpr double kTableRetireMs = 5000;
inline bool RegisterWanted(bool perf_alone, bool partner) noexcept { return !perf_alone || partner; }
inline bool RetireTable(bool perf_alone, bool partner, double alone_since_ms, double now_ms, bool has_table) noexcept {
    return perf_alone && !partner && has_table && alone_since_ms >= 0 && now_ms - alone_since_ms >= kTableRetireMs;
}
// Our gear read (partner_gear.cpp): nothing uses it with no partner and no self view but the log, so once a second then.
inline constexpr double kGearReadMs = 100, kGearReadAloneMs = 1000;
inline bool GearReadSlow(bool perf_alone, bool partner, bool self_view) noexcept { return perf_alone && !partner && !self_view; }
inline double GearReadEveryMs(bool slow) noexcept { return slow ? kGearReadAloneMs : kGearReadMs; }
// The carriers' full walk (carrier_share.cpp): every 10 s, and every 2 s while the world has no carts known. Without a fresh index
// that 2 s is 10 s too (perf_alone=1; the 20 Hz reads of known cart groups between walks stay, so a deploy into a known group is
// still seen at once); with the index the walk is a filter over it and keeps its cadence.
inline constexpr double kCartFullMs = 10000, kCartNoneMs = 2000;
inline bool CartFullWalkDue(double since_last_ms, bool carts_known, bool index_fresh, bool perf_alone) noexcept {
    if (since_last_ms >= kCartFullMs) return true;
    if (carts_known) return false;
    const double none_ms = (index_fresh || !perf_alone) ? kCartNoneMs : kCartFullMs;
    return since_last_ms >= none_ms;
}

}  // namespace st::perfrules
