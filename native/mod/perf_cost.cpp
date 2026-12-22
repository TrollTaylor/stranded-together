// Round 17 (R3): the mod's own per-frame cost (perf_cost.hpp; the pure part perf_rules.hpp). Game thread only.
#include "perf_cost.hpp"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "actor_index.hpp"
#include "automation.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "perf_rules.hpp"

namespace st::perfcost {
namespace {
namespace P = perfrules;
namespace mem = partner::mem;

bool g_log = true, g_alone = true;
double g_qpc_per_us = 0;   // QPC ticks per microsecond
bool g_modules = true;     // per-module timers (off: perf_log=0, or a slow timer)
bool g_bench_done = false;
double g_world_since_ms = -1;
double g_last_tick_us = -1;  // the previous tick's start (the frame gap)
bool g_last_in_world = false;

constexpr int kSiteCap = 160;
P::Module g_mods[kSiteCap];
int g_nmods = 0;
P::Window g_win;
double g_last_now_ms = -1;  // the last in-world tick (the 'now' action's window length)

void Bench(const char* why) noexcept {
    // the CPU brand (cpuid 0x80000002..4) and the logical processors
    char brand[49] = {};
    int r[4] = {};
    __cpuid(r, static_cast<int>(0x80000000));
    if (static_cast<unsigned>(r[0]) >= 0x80000004u) {
        for (unsigned i = 0; i < 3; ++i) {
            __cpuid(r, static_cast<int>(0x80000002u + i));
            std::memcpy(brand + 16 * i, r, 16);
        }
    }
    const char* b = brand;
    while (*b == ' ') ++b;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    // a mod read: ReadProcessMemory of 8 bytes of our own (a kernel call)
    static volatile std::uintptr_t probe_word = 0x5354;
    std::uintptr_t v = 0;
    const double r0 = NowUs();
    for (unsigned i = 0; i < P::kBenchCalls; ++i) mem::Rd(reinterpret_cast<std::uintptr_t>(&probe_word), v);
    const double r1 = NowUs();
    LARGE_INTEGER q{};
    for (unsigned i = 0; i < P::kBenchCalls; ++i) QueryPerformanceCounter(&q);
    const double r2 = NowUs();
    const double rd_us = (r1 - r0) / P::kBenchCalls, qpc_us = (r2 - r1) / P::kBenchCalls;
    g_modules = g_log && P::ModuleTimersOn(qpc_us);
    Log("[perf] machine%s: CPU '%s', %lu logical; mod read %.3f us per call (%u-call mem::Rd bench); timer %.3f us per call (%u-call QPC "
        "bench)%s",
        why, *b ? b : "?", static_cast<unsigned long>(si.dwNumberOfProcessors), rd_us, P::kBenchCalls, qpc_us, P::kBenchCalls,
        g_modules ? "" : g_log ? "; the per-module timers are off for this session (a timer over 0.5 us per call)" : "");
}

void LogWindow(const char* label) noexcept {
    char body[1400];
    P::FormatWindow(g_win, g_mods, static_cast<std::size_t>(g_nmods), g_modules, body, sizeof(body));
    Log("[perf] %s: %s", label, body);
}

// Hidden runs only (the scenarios' numbers): the spread, and the ten modules with the largest max in the window, slow or not.
void LogTop(const char* label) noexcept {
    if (!automation::Enabled()) return;
    char spread[200];
    P::FormatSpread(g_win, spread, sizeof(spread));
    Log("[perf] %s spread (hidden runs): %s", label, spread);
    if (!g_modules) return;
    const P::Module* top[kSiteCap];
    int n = 0;
    for (int i = 0; i < g_nmods; ++i)
        if (g_mods[i].calls) top[n++] = &g_mods[i];
    const int shown = n < 10 ? n : 10;
    std::partial_sort(top, top + shown, top + n, [](const P::Module* a, const P::Module* b) { return a->max_us > b->max_us; });
    char line[1400];
    int len = 0;
    for (int k = 0; k < shown && len >= 0 && static_cast<std::size_t>(len) < sizeof(line); ++k) {
        const int w = std::snprintf(line + len, sizeof(line) - static_cast<std::size_t>(len), "%s%s max %.2f ms mean %.0f us", k ? ", " : "", top[k]->name,
                                    top[k]->max_us / 1000.0, top[k]->MeanUs());
        if (w > 0) len += w;
    }
    Log("[perf] %s modules by max (hidden runs): %s", label, n ? line : "none");
}

void ResetWindow(double now_ms) noexcept {
    g_win.Reset(now_ms);
    for (int i = 0; i < g_nmods; ++i) g_mods[i].Reset();
}
}  // namespace

void Init(const Config& config) noexcept {
    g_log = config.perf_log;
    g_alone = config.perf_alone;
    g_modules = g_log;
    Log("[perf] perf_log=%d: %s; perf_alone=%d: %s; actor_index=%d: %s", g_log ? 1 : 0,
        g_log ? "the mod's own cost logged ('[perf] machine' once, '[perf] 60 s' every minute in the world)" : "off",
        g_alone ? 1 : 0,
        g_alone ? "with no partner: no MULE table walk, our gear read once a second (no self view), the carriers' empty-world walk every 10 s"
                : "off (v1.0.12)",
        config.actor_index ? 1 : 0,
        config.actor_index ? "the registry walks read one shared index, a slice per frame" : "off (each module walks the registry)");
}
bool LogOn() noexcept { return g_log; }
bool AloneOn() noexcept { return g_alone; }

double NowUs() noexcept {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    if (g_qpc_per_us == 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_qpc_per_us = f.QuadPart > 0 ? static_cast<double>(f.QuadPart) / 1e6 : 1.0;
    }
    return static_cast<double>(q.QuadPart) / g_qpc_per_us;
}

int Site(const char* name) noexcept {
    for (int i = 0; i < g_nmods; ++i)
        if (g_mods[i].name == name || (g_mods[i].name && name && std::strcmp(g_mods[i].name, name) == 0)) return i;
    if (g_nmods >= kSiteCap) return -1;
    g_mods[g_nmods].name = name;
    return g_nmods++;
}
void AddCall(int site, double us) noexcept {
    if (site >= 0 && site < g_nmods) g_mods[site].Add(us);
}
bool ModulesOn() noexcept { return g_modules; }

void TickDone(double t0_us, double now_ms, bool in_world) noexcept {
    if (!g_log) return;
    const double t1 = NowUs();
    if (!in_world) {
        // the title, a load: no window (the title ticks far faster than frames); the window starts again in the world
        g_world_since_ms = -1, g_last_in_world = false, g_last_tick_us = -1;
        return;
    }
    if (g_world_since_ms < 0) g_world_since_ms = now_ms;
    if (g_win.start_ms < 0) ResetWindow(now_ms);
    g_win.AddTick(t1 - t0_us);
    if (g_last_in_world && g_last_tick_us >= 0) g_win.AddFrame((t0_us - g_last_tick_us) / 1000.0);
    g_last_tick_us = t0_us, g_last_in_world = true, g_last_now_ms = now_ms;
    if (!g_bench_done && now_ms - g_world_since_ms >= P::kBenchAfterMs) {
        g_bench_done = true;
        Bench("");
        g_last_tick_us = -1;  // the bench's own time is not a frame
    }
    if (g_win.Due(now_ms)) {
        LogWindow("60 s");
        LogTop("60 s");
        actidx::WindowLine((now_ms - g_win.start_ms) / 1000.0);
        ResetWindow(now_ms);
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1) {
        Bench(" (the perf action)");
        std::snprintf(msg, cap, "perf 1: the benches ran again (the '[perf] machine' line); per-module timers %s", g_modules ? "on" : "off");
        return true;
    }
    if (op == 2) {
        ResetWindow(g_last_now_ms);
        g_win.start_ms = -1;  // from the next tick in the world
        std::snprintf(msg, cap, "perf 2: a new window");
        return true;
    }
    if (op != 0) return std::snprintf(msg, cap, "perf: 0 the current window now, 1 the benches again, 2 a new window"), false;
    if (!g_log) return std::snprintf(msg, cap, "perf 0: perf_log=0 (nothing measured)"), false;
    char label[48];
    std::snprintf(label, sizeof(label), "now (%.0f s)", g_win.start_ms >= 0 && g_last_now_ms >= g_win.start_ms ? (g_last_now_ms - g_win.start_ms) / 1000.0 : 0.0);
    LogWindow(label);
    LogTop(label);
    char st[400];
    actidx::Status(st, sizeof(st));
    Log("[actidx] now: %s", st);
    std::snprintf(msg, cap, "perf 0: the current window logged (%u ticks in the world; '[perf] now')", g_win.ticks);
    return true;
}

}  // namespace st::perfcost
