// Round 17 (R3): one shared index of the actor registry, read a slice per frame (actor_index.hpp; the pure part perf_rules.hpp).
// Only reads (mem::Read / mem::Rd: ReadProcessMemory, never a fault the game's VEH could see), on the game thread.
#include "actor_index.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "enemy_census.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "perf_cost.hpp"
#include "perf_rules.hpp"

namespace st::actidx {
namespace {
namespace P = perfrules;
namespace mem = partner::mem;

// the registry's layout, as every walker reads it (enemy_census.cpp's byte-checked registry): +0x440 the group count, +0x448 the
// group array; a group +0x40 its slot count, +0x48 its slot (actor) array; an actor +0 vtable, +0x08 id, +0x20 in use
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kGrpCount = 0x40, kGrpActors = 0x48;
constexpr std::size_t kHead = 0x28, kHeadId = 0x08, kHeadInUse = 0x20;
constexpr int kSliceCap = 1024;  // slot pointers read in one mem::Read

bool g_on = true;
double g_now = 0;

// the pass under way
struct Pass {
    bool active = false;
    std::uintptr_t reg = 0, garr = 0;
    std::int32_t gi = 0, slot = 0;
    std::uintptr_t g = 0, arr = 0;  // the group being visited (as read on the last tick)
    std::int32_t count = 0;
    bool moved = false;  // a group's array moved / grew mid-visit (duplicates possible)
    double t0 = 0;
} g_pass;
std::vector<Entry> g_next, g_cur;
bool g_cur_ok = false;     // the current generation is valid (cleared by a reset: stale)
std::uintptr_t g_cur_reg = 0, g_cur_garr = 0;  // the registry and group array it was read from
double g_cur_at = -1e18;   // when it finished
std::uint32_t g_gen = 0;
unsigned g_last_total = 0;  // the last finished pass's actors (the budget)
double g_last_pass_ms = 0, g_last_overrun_ms = 0, g_period_ms = P::kIndexPeriodAloneMs;
double g_last_tick_ms = -1;
bool g_partner = false;
std::uintptr_t g_slice[kSliceCap];
std::vector<std::uintptr_t> g_seen;  // the duplicate filter (open addressing on the object pointer), reused

// the window's counters (the minute line)
unsigned g_w_gens = 0, g_w_ticks = 0, g_w_reads_max = 0, g_w_resets = 0;
double g_w_reads_sum = 0, g_w_pass_max_ms = 0, g_w_cost_sum_us = 0, g_w_cost_max_us = 0;
unsigned g_uses[static_cast<int>(Use::count)] = {}, g_falls[static_cast<int>(Use::count)] = {};
bool g_use_logged[static_cast<int>(Use::count)] = {};
const char* const kUseName[] = {"etarget", "esync", "esync camps", "census", "carriers", "bots"};
const char* g_last_reset = "none yet";

void Reset(const char* why) noexcept {
    if (g_cur_ok || g_pass.active) ++g_w_resets, g_last_reset = why;
    g_cur_ok = false;
    g_pass = Pass{};
    g_next.clear();
}

// keeps the first of each object (registry order). Round 17 review (finding 5): after every pass, not only one in which a group
// moved mid-visit: an actor removed and another added in one group between two ticks (same count, same array) shifts the slots
// without any visible move, so one actor can be listed twice (an O(n) hash over ~12k entries, once a pass)
void Dedupe(std::vector<Entry>& v) noexcept {
    std::size_t cap = 1;
    while (cap < v.size() * 2 + 16) cap <<= 1;
    if (g_seen.size() < cap) g_seen.assign(cap, 0);
    else std::fill(g_seen.begin(), g_seen.begin() + static_cast<std::ptrdiff_t>(cap), 0);
    const std::size_t mask = cap - 1;
    std::size_t w = 0;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const std::uintptr_t o = v[i].o;
        std::size_t h = static_cast<std::size_t>((o >> 4) * 0x9E3779B97F4A7C15ull) & mask;
        bool dup = false;
        while (g_seen[h]) {
            if (g_seen[h] == o) {
                dup = true;
                break;
            }
            h = (h + 1) & mask;
        }
        if (dup) continue;
        g_seen[h] = o;
        v[w++] = v[i];
    }
    v.resize(w);
}

void Finish(double now) noexcept {
    Dedupe(g_next);  // round 17 review (finding 5): always
    g_cur.swap(g_next);
    g_next.clear();
    g_cur_ok = true, g_cur_at = now, ++g_gen, ++g_w_gens;
    g_cur_reg = g_pass.reg, g_cur_garr = g_pass.garr;
    g_last_total = static_cast<unsigned>(g_cur.size());
    g_last_pass_ms = now - g_pass.t0;
    g_last_overrun_ms = g_last_pass_ms > g_period_ms ? g_last_pass_ms - g_period_ms : 0;
    if (g_last_pass_ms > g_w_pass_max_ms) g_w_pass_max_ms = g_last_pass_ms;
    static bool logged = false;
    if (!logged) {
        logged = true;
        Log("[actidx] first pass: %u actors in %.0f ms (period %.0f ms, %s); the registry walks of enemy target / enemy sync / the boss census / "
            "the carriers / the bots read it",
            g_last_total, g_last_pass_ms, g_period_ms, g_partner ? "a partner" : "alone");
    }
    g_pass.active = false;
}
}  // namespace

void Init(const Config& config) noexcept {
    g_on = config.actor_index;
    g_cur.reserve(16384), g_next.reserve(16384);
}
bool On() noexcept { return g_on; }

void TickBody(double now_ms, bool in_world, bool partner) noexcept;
void Tick(double now_ms, bool in_world, bool partner) noexcept {
    g_now = now_ms;
    if (!g_on) return;
    const double t0 = perfcost::NowUs();
    TickBody(now_ms, in_world, partner);
    const double us = perfcost::NowUs() - t0;
    g_w_cost_sum_us += us;
    if (us > g_w_cost_max_us) g_w_cost_max_us = us;
}
void TickBody(double now_ms, bool in_world, bool partner) noexcept {
    const double dt = g_last_tick_ms >= 0 ? now_ms - g_last_tick_ms : 16.7;
    g_last_tick_ms = now_ms;
    g_partner = partner;
    g_period_ms = P::IndexPeriodMs(partner);
    if (!in_world) {
        if (g_cur_ok || g_pass.active) Reset("a load or no world");
        return;
    }
    const std::uintptr_t reg = enemy::CensusRegistry();
    std::int32_t ngroups = 0;
    if (!reg || !mem::Rd(reg + kRegGroupCount, ngroups) || !P::GroupsOk(ngroups)) {
        if (g_cur_ok || g_pass.active) Reset("no registry");
        return;
    }
    const std::uintptr_t garr = mem::Q(reg + kRegGroups);
    if (!garr) {
        if (g_cur_ok || g_pass.active) Reset("no group array");
        return;
    }
    if (g_pass.active && P::IndexRestart(g_pass.reg, reg, g_pass.garr, garr)) Reset("the registry or its group array moved");
    if (g_cur_ok && P::IndexRestart(g_cur_reg, reg, g_cur_garr, garr)) Reset("the registry or its group array moved");
    if (!g_pass.active) {
        g_pass = Pass{};
        g_pass.active = true, g_pass.reg = reg, g_pass.garr = garr, g_pass.t0 = now_ms, g_pass.g = 0;
        g_next.clear();
    }
    const unsigned budget = P::IndexBudget(g_last_total, dt, g_period_ms);
    unsigned reads = 0;
    while (reads < budget && g_pass.gi < ngroups) {
        std::uintptr_t g = 0, arr = 0;
        std::int32_t count = 0;
        if (!mem::Rd(garr + 8ull * static_cast<unsigned>(g_pass.gi), g) || !g || !mem::Rd(g + kGrpCount, count) || !P::GroupCountOk(count) ||
            !mem::Rd(g + kGrpActors, arr) || !arr) {
            ++g_pass.gi, g_pass.slot = 0, g_pass.g = 0;
            continue;
        }
        if (g_pass.g && (g != g_pass.g || arr != g_pass.arr || count != g_pass.count)) {
            // this group moved or grew between ticks: on from the same slot on the new array (perf_rules.hpp IndexContinueSlot)
            g_pass.slot = P::IndexContinueSlot(g_pass.slot, count);
            g_pass.moved = true;
        }
        g_pass.g = g, g_pass.arr = arr, g_pass.count = count;
        const std::int32_t left = count - g_pass.slot;
        if (left <= 0) {
            ++g_pass.gi, g_pass.slot = 0, g_pass.g = 0;
            continue;
        }
        const std::int32_t want = static_cast<std::int32_t>((std::min<unsigned>)(budget - reads, static_cast<unsigned>(kSliceCap)));
        const std::int32_t n = (std::min)(left, (std::max<std::int32_t>)(want, 1));
        if (!mem::Read(arr + 8ull * static_cast<unsigned>(g_pass.slot), g_slice, static_cast<std::size_t>(n) * 8)) {
            ++g_pass.gi, g_pass.slot = 0, g_pass.g = 0;  // as every walker: a group whose array cannot be read is skipped
            continue;
        }
        for (std::int32_t k = 0; k < n; ++k) {
            const std::uintptr_t o = g_slice[k];
            if (!o) continue;
            std::uint8_t head[kHead];
            ++reads;
            if (!mem::Read(o, head, sizeof(head))) continue;
            Entry e;
            e.o = o, e.grp = g, e.slot = g_pass.slot + k, e.gi = static_cast<std::uint16_t>(g_pass.gi);
            std::memcpy(&e.vt, head, 8);
            std::memcpy(&e.id, head + kHeadId, 4);
            e.in_use = head[kHeadInUse];
            g_next.push_back(e);
        }
        g_pass.slot += n;
        if (g_pass.slot >= count) ++g_pass.gi, g_pass.slot = 0, g_pass.g = 0;
    }
    ++g_w_ticks, g_w_reads_sum += reads;
    if (reads > g_w_reads_max) g_w_reads_max = reads;
    if (g_pass.gi >= ngroups) Finish(now_ms);
}

bool Fresh(double max_age_ms) noexcept { return g_on && g_cur_ok && g_now - g_cur_at <= max_age_ms; }
double MaxAgeMs() noexcept { return P::IndexMaxAgeMs(g_period_ms, g_last_overrun_ms); }
double CallMaxAgeMs() noexcept { return P::IndexCallAgeMs(MaxAgeMs(), g_partner); }

bool Take(Use who, double max_age_ms, const char* tag) noexcept {
    if (!g_on) return false;
    const int k = static_cast<int>(who);
    if (k < 0 || k >= static_cast<int>(Use::count)) return false;
    if (!Fresh(max_age_ms)) {
        ++g_falls[k];
        return false;
    }
    ++g_uses[k];
    if (!g_use_logged[k]) {
        g_use_logged[k] = true;
        Log("%s registry walks from the actor index (actor_index=1): generation %u, %zu actors, %.0f ms old", tag ? tag : "[actidx]", g_gen,
            g_cur.size(), g_now - g_cur_at);
    }
    return true;
}
const std::vector<Entry>& Current() noexcept { return g_cur; }
std::uint32_t Generation() noexcept { return g_gen; }
double CurrentAt() noexcept { return g_cur_at; }

void Status(char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    int len = std::snprintf(out, cap,
                            "actor_index=%d; generation %u (%s, %.0f ms old), %u actors; last pass %.0f ms (period %.0f ms, overrun %.0f ms, max age %.0f "
                            "ms); reads per tick mean %.0f, max %u over %u ticks; its tick mean %.0f us, max %.0f us; resets %u (last: %s); uses / fallbacks:",
                            g_on ? 1 : 0, g_gen, g_cur_ok ? "fresh" : "stale", g_cur_ok ? g_now - g_cur_at : 0.0, g_last_total, g_last_pass_ms, g_period_ms,
                            g_last_overrun_ms, MaxAgeMs(), g_w_ticks ? g_w_reads_sum / g_w_ticks : 0.0, g_w_reads_max, g_w_ticks,
                            g_w_ticks ? g_w_cost_sum_us / g_w_ticks : 0.0, g_w_cost_max_us, g_w_resets, g_last_reset);
    for (int k = 0; k < static_cast<int>(Use::count) && len > 0 && static_cast<std::size_t>(len) < cap; ++k) {
        const int w = std::snprintf(out + len, cap - static_cast<std::size_t>(len), "%s %s %u / %u", k ? "," : "", kUseName[k], g_uses[k], g_falls[k]);
        if (w > 0) len += w;
    }
}

void WindowLine(double window_s) noexcept {
    if (!g_on) return;
    char st[600];
    Status(st, sizeof(st));
    Log("[actidx] %.0f s: %u generations; %s", window_s, g_w_gens, st);
    g_w_gens = 0, g_w_ticks = 0, g_w_reads_max = 0, g_w_reads_sum = 0, g_w_pass_max_ms = 0, g_w_resets = 0, g_w_cost_sum_us = 0, g_w_cost_max_us = 0;
    for (int k = 0; k < static_cast<int>(Use::count); ++k) g_uses[k] = 0, g_falls[k] = 0;
}

}  // namespace st::actidx
