// Round 48 (M14 G115): bt_clock (bt_clock.hpp). The pure part is bt_clock_rules.hpp. No new ds.exe call site or hook: the clock's
// reads, SetTimeOfDay and the field writes are game_actions' (byte-checked there: kFeatTime); a failed check turns this module off.
#include "bt_clock.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bt_clock_rules.hpp"
#include "bt_sync_internal.hpp"
#include "config.hpp"
#include "game_actions.hpp"
#include "log.hpp"
#include "scene_sync.hpp"

namespace st::bt::clock {
namespace {

namespace R = st::btrules;
namespace K = st::btrules::clock;
namespace I = st::bt::internal;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;

int g_key = 0;                    // time_sync (Install; 0 again when the time byte checks failed)
int g_role = 0, g_level = 0;      // 1 host, 2 guest; bt_sync
std::atomic<bool> g_dead{false};
bool g_peer = false;
R::LineBudget g_budget;

template <class... A>
void Lg(const char* fmt, A... a) {
    if (g_budget.Take(I::NowMs())) Log(fmt, a...);
}
const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

// ---------------------------------------------------------------- this game's clock (both roles)
double g_read_next = 0;
K::Clock g_here;
int g_area = -1;
bool g_checked = false;  // the first read ran (a failed time byte check turns the module off once)
K::Clock ReadHere() {
    K::Clock c;
    game::TimeOfDay t;
    if (!game::ReadTimeOfDay(&t)) return c;
    c.ok = std::isfinite(t.hours) && t.hours >= 0.0f && t.hours < 48.0f;
    c.hours = K::Wrap24(t.hours);
    c.day = t.day;
    c.cycle = t.cycle, c.held = t.held, c.transition = t.transition_s != 0.0f;
    return c;
}
void Text(float h, char (&out)[8]) { K::ClockText(h, out, sizeof(out)); }

// ---------------------------------------------------------------- the host
K::RateTrack g_track;
double g_send_next = 0, g_jump_send_ms = -1e18;
bool g_jump_due = false, g_cap_logged = false, g_sent_logged = false, g_rate_logged = false;
u8 g_sent_flags = 0xFF;  // the cycle / hold bits of the last WXCLK (a change of either goes at once)
unsigned g_tx = 0, g_tx_jump = 0, g_not_sent = 0;

void HostTick(const TickCtx& c, bool read_now) {
    const double now = c.now_ms;
    const bool played = !c.loading && c.playing_why == nullptr;
    if (read_now && g_here.ok && g_track.Feed(g_here, played, now)) {
        char a[8], b[8];
        Text(g_track.jump_from, a), Text(g_track.jump_to, b);
        Lg("[bt] clock: host: his clock jumped %s -> %s (%.3f -> %.3f h; change #%u, rate %.5f h/s)%s", a, b, static_cast<double>(g_track.jump_from),
           static_cast<double>(g_track.jump_to), g_track.jumps, static_cast<double>(g_track.rate), g_peer ? "; WXCLK at once" : "");
        g_jump_due = true;
    }
    if (read_now && !g_rate_logged && g_track.samples >= 8) {
        g_rate_logged = true;
        Lg("[bt] clock: host: his clock runs at %.5f h/s (%.1f game minutes per real minute; %u samples)", static_cast<double>(g_track.rate),
           static_cast<double>(g_track.rate) * 3600.0, g_track.samples);
    }
    if ((!(c.link_up && c.peer) && !c.others) || !c.send || !c.seq || !g_here.ok) return;
    if (static std::uint32_t s_epoch = 0; s_epoch != c.others_epoch) s_epoch = c.others_epoch, g_send_next = 0;  // a guest begins to listen
    if (!scene::PeerTakesTime()) {
        if (!g_cap_logged && scene::PeerCapsKnown()) {
            g_cap_logged = true;
            Lg("[bt] clock: host: WXCLK NOT sent: the guest does not take it (kCap2Time: an older build, her time_sync=0 or bt_sync=0): her "
               "clock runs on its own");
        }
        if (g_jump_due) ++g_not_sent, g_jump_due = false;
        return;
    }
    const u8 bits = static_cast<u8>((g_here.cycle ? K::kClkCycle : 0) | (g_here.held ? K::kClkHeld : 0));
    if (g_sent_flags != 0xFF && bits != g_sent_flags && !g_jump_due) {
        Lg("[bt] clock: host: his day/night cycle %s%s; WXCLK at once", g_here.cycle ? "on" : "off", g_here.held ? " (held by a script)" : "");
        g_jump_due = true;
    }
    const bool jump = g_jump_due && now - g_jump_send_ms >= K::kJumpSendGapMs;
    if (!jump && now < g_send_next) return;
    K::BtsClock m;
    m.hours = g_here.hours;
    m.day = g_here.day < 0 ? 0 : g_here.day;
    m.flags = static_cast<u8>((g_here.cycle ? K::kClkCycle : 0) | (g_here.held ? K::kClkHeld : 0) | (g_here.transition ? K::kClkTransition : 0) |
                              (played ? K::kClkPlayed : 0));
    m.state = c.loading ? R::kWxLoading : played ? R::kWxPlaying : R::kWxPaused;
    m.area = g_area >= 0 ? static_cast<u16>(g_area) : 0xFFFF;
    m.rate = g_track.rate > 0.0f && g_track.rate <= K::kRateMax ? g_track.rate : 0.0f;
    m.jumps = g_track.jumps;
    m.jump_age_ms = g_track.jumps ? static_cast<u32>(now - g_track.jump_ms < 0 ? 0 : now - g_track.jump_ms > 4e9 ? 4e9 : now - g_track.jump_ms)
                                  : K::kNoJump;
    m.sender_ms = static_cast<u32>(static_cast<std::uint64_t>(now));
    u8 buf[R::kBtsClockSize];
    const std::size_t n = K::EncodeClock(c.seq(), m, buf, sizeof(buf));
    if (!n || !c.send(buf, n)) return;
    ++g_tx;
    g_sent_flags = bits;
    g_send_next = now + K::kSendMs;
    if (jump) ++g_tx_jump, g_jump_send_ms = now, g_jump_due = false;
    if (!g_sent_logged) {
        g_sent_logged = true;
        char a[8];
        Text(m.hours, a);
        Lg("[bt] clock: host: WXCLK sent (%s = %.3f h, day %d, cycle %s, area %d, rate %.5f h/s) to a guest who takes it (kCap2Time); every 5 s "
           "and at once on a jump",
           a, static_cast<double>(m.hours), static_cast<int>(m.day), g_here.cycle ? "on" : "off", g_area, static_cast<double>(m.rate));
    }
}

// ---------------------------------------------------------------- the guest
K::BtsClock g_rx;
bool g_have = false;
double g_rx_ms = -1e18;
unsigned g_rx_n = 0, g_rx_bad = 0;
u32 g_rx_jumps_seen = 0;
u32 g_jumps_answered = 0;  // the host's change counter her last step answered (a later step with no newer change is a drift step)
bool g_follow_here = false;  // a sandboxed guest (Install / Tick): follows; else compares only
unsigned g_steps = 0, g_fwd = 0, g_back = 0, g_fail = 0, g_checks = 0, g_checks_ok = 0, g_days = 0;
double g_step_ms = -1e18;
struct Pending {
    bool on = false;
    double at = 0;
    unsigned n = 0;
    u32 jumps = 0;  // the host's change counter the step answered
    bool jump = false;
} g_check;
const char* g_why = "no host clock yet";
const char* g_why_logged = nullptr;
double g_why_ms = -1e18;
double g_cmp_ms = -1e18;  // a real-save guest's compare line, once a minute; a following guest's "in step" line, every 30 s
unsigned g_insteps = 0;
// the cycle flag (+0x2C)
bool g_mirrored = false, g_own_cycle = false;
unsigned g_cyc_mirror = 0, g_cyc_back = 0;

void CycleStep(const K::Step& s, bool follow) {
    if (!g_here.ok) return;
    const K::CycleAct a = K::CycleDecide(follow, s.stop, (g_rx.flags & K::kClkCycle) != 0, g_here.cycle, g_mirrored, g_own_cycle);
    char msg[160] = {};
    switch (a) {
        case K::CycleAct::none: return;
        case K::CycleAct::mirror: {
            if (!g_mirrored) g_own_cycle = g_here.cycle;
            const bool want = (g_rx.flags & K::kClkCycle) != 0;
            if (game::SetDayNightCycle(want, msg, sizeof(msg))) {
                g_mirrored = true, g_here.cycle = want;
                ++g_cyc_mirror;
                Lg("[bt] clock: guest: her day/night cycle %s, as the host's (%s; her own %s kept)", want ? "on" : "off (time held)", msg,
                   g_own_cycle ? "on" : "off");
            } else {
                Lg("[bt] clock: guest: her day/night cycle could not follow the host's: %s", msg);
            }
            return;
        }
        case K::CycleAct::restore: {
            const bool ok = game::SetDayNightCycle(g_own_cycle, msg, sizeof(msg));
            g_mirrored = false;
            ++g_cyc_back;
            Lg("[bt] clock: guest: her own day/night cycle back (%s): %s (%s)", g_own_cycle ? "on" : "off", ok ? "ok" : "FAILED", msg);
            return;
        }
        case K::CycleAct::forget: g_mirrored = false; return;
    }
}

void LogWhy(const char* why, double now) {
    if (why == g_why_logged) return;
    if (why && now - g_why_ms < 10000.0) return;  // a hold that flickers: at most one line per 10 s
    g_why_logged = why, g_why_ms = now;
    Lg("[bt] clock: guest: %s", why ? why : "in step with the host's clock");
}

void GuestTick(const TickCtx& c) {
    const double now = c.now_ms;
    K::StepIn in;
    in.on = g_follow_here && c.saves_redirected && !c.real_save;
    in.link = c.link_up && c.peer;
    in.have = g_have;
    in.age_ms = now - g_rx_ms;
    in.host = g_rx;
    in.loading = c.loading;
    in.played = !c.loading && c.playing_why == nullptr;
    in.here = g_here;
    in.area_here = g_area;
    in.since_step_ms = now - g_step_ms;
    const K::Step s = K::Decide(in);
    if (!in.on) {
        // a guest on her own real save: compared and logged only (once a minute while both clocks are known)
        if (g_have && in.link && g_here.ok && in.age_ms <= K::kStaleMs && now - g_cmp_ms >= 60000.0) {
            g_cmp_ms = now;
            const float target = K::HostNow(g_rx, in.age_ms);
            Lg("[bt] clock: guest: compare only (%s): here %.3f h, the host %.3f h, drift %+.3f h", c.real_save ? "her own real save" : "time_sync off here",
               static_cast<double>(g_here.hours), static_cast<double>(target), static_cast<double>(K::SignedDiff(target, g_here.hours)));
        }
        if (g_mirrored) CycleStep(s, false);
        return;
    }
    g_why = s.why ? s.why : "in step";
    CycleStep(s, s.follow);
    if (s.act == K::Act::none) {
        LogWhy(s.why, now);
        if (s.follow && s.why == nullptr && now - g_cmp_ms >= 30000.0) {
            g_cmp_ms = now;
            ++g_insteps;
            Lg("[bt] clock: guest: in step #%u: here %.3f h day %d, the host %.3f h day %d, drift %+.3f h (steps %u, the last one %.1f s ago; her "
               "cycle %s, his %s)",
               g_insteps, static_cast<double>(g_here.hours), static_cast<int>(g_here.day), static_cast<double>(s.target), s.day_target,
               static_cast<double>(s.drift), g_steps + g_days, g_step_ms > 0 ? (now - g_step_ms) / 1000.0 : -1.0, g_here.cycle ? "on" : "off",
               (g_rx.flags & K::kClkCycle) ? "on" : "off");
        }
    } else if (s.act == K::Act::day) {
        char msg[160] = {};
        const bool ok = game::SetDayCounter(s.day_target, msg, sizeof(msg));
        g_step_ms = now;
        ++g_days;
        if (!ok) ++g_fail;
        Lg("[bt] clock: guest: day #%u: her day counter %d -> the host's %d: %s (%s)", g_days, static_cast<int>(g_here.day), s.day_target,
           ok ? "ok" : "FAILED", msg);
        if (ok) g_here.day = s.day_target;
    } else {
        char msg[160] = {};
        char a[8], b[8];
        Text(g_here.hours, a), Text(s.target, b);
        const bool ok = s.act == K::Act::forward ? game::SetTimeOfDay(s.target, msg, sizeof(msg))
                                                 : game::StepTimeOfDayBack(s.target, s.day_delta, msg, sizeof(msg));
        g_step_ms = now;
        ++g_steps;
        if (s.act == K::Act::forward) ++g_fwd;
        else ++g_back;
        if (!ok) ++g_fail;
        const bool jumped = g_rx.jumps > g_jumps_answered && g_rx.jump_age_ms != K::kNoJump;  // a step answers each change once
        if (ok && jumped) g_jumps_answered = g_rx.jumps;
        const double jump_ago = jumped ? static_cast<double>(g_rx.jump_age_ms) + in.age_ms : -1.0;
        Lg("[bt] clock: guest: step #%u %s: here %s (%.3f h) -> the host's %s (%.3f h), drift %+.3f h%s: %s (%s)", g_steps,
           s.act == K::Act::forward ? "forward" : "back", a, static_cast<double>(g_here.hours), b, static_cast<double>(s.target),
           static_cast<double>(s.drift), s.day_delta ? ", one day less (back across midnight)" : "", ok ? "ok" : "FAILED", msg);
        if (jumped) Lg("[bt] clock: guest: step #%u answers the host's change #%u, %.1f s after it", g_steps, g_rx.jumps, jump_ago / 1000.0);
        g_check.on = ok, g_check.at = now + K::kCheckMs, g_check.n = g_steps, g_check.jumps = g_rx.jumps, g_check.jump = jumped;
        g_why_logged = nullptr;
    }
    if (g_check.on && now >= g_check.at) {
        g_check.on = false;
        if (g_here.ok && g_have) {
            const float target = K::HostNow(g_rx, in.age_ms);
            const float drift = K::SignedDiff(target, g_here.hours);
            const bool same = g_check.jump && g_rx.jumps == g_check.jumps && g_rx.jump_age_ms != K::kNoJump;
            const double since = same ? static_cast<double>(g_rx.jump_age_ms) + in.age_ms : -1.0;
            const bool within = K::CheckWithin(drift);
            const bool in_time = same && since <= K::kProofMs;
            ++g_checks;
            if (within) ++g_checks_ok;
            char when[96];
            if (same) std::snprintf(when, sizeof(when), "%.1f s after the host's change #%u", since / 1000.0, g_check.jumps);
            else std::snprintf(when, sizeof(when), "a drift step (no host change)");
            Lg("[bt] clock: guest: check #%u: here %.3f h, the host %.3f h, drift %+.3f h, %s: within %.2f h%s: %s", g_check.n,
               static_cast<double>(g_here.hours), static_cast<double>(target), static_cast<double>(drift), when, static_cast<double>(K::kProofH),
               same ? " in 5 s" : "", within && (in_time || !same) ? "yes" : "NO");
        }
    }
}

void Forget(const char* why, bool stop) {
    if (g_role != 2) return;
    if (g_have) Lg("[bt] clock: guest: the host's clock dropped (%s)", why);
    g_have = false;
    g_check.on = false;
    if (stop && g_mirrored) {
        K::Step s;
        s.stop = true;
        g_here = ReadHere();
        CycleStep(s, false);
    }
    if (!stop) g_mirrored = false;  // a load: her save's own flag comes back with it
}

}  // namespace

// ================================================================ the interface
void Install(const Config& config) noexcept {
    g_role = config.role == Role::host ? 1 : config.role == Role::guest ? 2 : 0;
    g_level = config.bt_sync;
    g_key = config.time_sync >= 1 ? 1 : 0;
    g_follow_here = g_role == 2 && config.host_save;
    if (!g_role) return;
    if (g_key < 1 || g_level < 1) {
        Log("[bt] clock: off (%s)", g_key < 1 ? "time_sync=0" : "bt_sync=0");
        g_key = 0;
        return;
    }
    Log("[bt] clock: %s: on (time_sync=1, bt_sync %d): %s", RoleName(), g_level,
        g_role == 1 ? "his clock of day goes to the guest as WXCLK (every 5 s and at once when it jumps) if her CAPS say kCap2Time"
                    : g_follow_here ? "her sandbox clock follows the host's when more than 2 game minutes off (outside cutscenes, menus, loads; same area)"
                                    : "her own real save: the host's clock compared and logged only");
}

bool Takes() noexcept { return g_key >= 1 && !g_dead.load() && (g_role == 1 || g_role == 2); }

void OnHello(const PeerHello&) noexcept {
    if (g_key < 1 || g_dead.load()) return;
    g_peer = true;
}

void OnMsg(std::uint8_t type, const std::uint8_t* msg, std::size_t n, double now_ms) noexcept {
    if (g_key < 1 || g_dead.load() || type != R::kBtsClock) return;
    if (g_role != 2) return void(++g_rx_bad);  // only the guest takes the host's clock
    K::BtsClock m;
    if (!K::DecodeClock(msg, n, m)) {
        ++g_rx_bad;
        Lg("[bt] clock: guest: a bad WXCLK (%zu B) dropped", n);
        return;
    }
    ++g_rx_n;
    if (g_rx_n == 1 || !g_have) {
        char a[8];
        Text(m.hours, a);
        Lg("[bt] clock: guest: WXCLK #%u from the host: %s (%.3f h), day %d, cycle %s%s%s, area %u, rate %.5f h/s, his changes %u", g_rx_n, a,
           static_cast<double>(m.hours), static_cast<int>(m.day), (m.flags & K::kClkCycle) ? "on" : "off", (m.flags & K::kClkHeld) ? ", held by a script" : "",
           (m.flags & K::kClkTransition) ? ", in a transition" : "", static_cast<unsigned>(m.area), static_cast<double>(m.rate), m.jumps);
    }
    if (g_have && m.jumps != g_rx_jumps_seen) {
        char a[8];
        Text(m.hours, a);
        Lg("[bt] clock: guest: the host's clock changed (his change #%u, %.1f s ago): now %s (%.3f h)", m.jumps,
           m.jump_age_ms == K::kNoJump ? -1.0 : m.jump_age_ms / 1000.0, a, static_cast<double>(m.hours));
    }
    g_rx_jumps_seen = m.jumps;
    g_rx = m;
    g_rx_ms = now_ms;
    g_have = true;
}

void Tick(const TickCtx& c) noexcept {
    if (g_key < 1 || g_dead.load() || (c.role != 1 && c.role != 2) || c.sync_level < 1) return;
    const double now = c.now_ms;
    const bool read_now = now >= g_read_next;
    if (read_now) {
        g_read_next = now + K::kReadMs;
        g_here = c.loading ? K::Clock{} : ReadHere();
        std::uint16_t a = 0;
        g_area = !c.loading && game::ReadArea(&a) && a != 0xFFFF ? a : -1;
        if (!g_checked && !c.loading) {
            g_checked = true;
            game::Diagnostics d;
            game::ReadDiagnostics(&d);
            if (d.resolved && !(d.features & game::kFeatTime)) {
                Log("[bt] clock: off: the time of day's byte checks failed (%s)", d.disabled);
                g_key = 0;
                return;
            }
        }
    }
    if (g_role == 1) HostTick(c, read_now);
    else if (read_now) GuestTick(c);
}

void OnWorldEvent(WorldEvent e, double now_ms) noexcept {
    if (g_key < 1 || g_dead.load()) return;
    (void)now_ms;
    switch (e) {
        case WorldEvent::load_start:
            g_track.have = false;  // the clock reads again from the loaded save (no jump counted across a load)
            Forget("a load", false);
            break;
        case WorldEvent::link_lost:
        case WorldEvent::partner_gone:
            if (e == WorldEvent::link_lost) g_peer = false, g_sent_logged = false, g_cap_logged = false, g_sent_flags = 0xFF, g_jumps_answered = 0;
            Forget(e == WorldEvent::link_lost ? "link lost" : "the partner is gone", true);
            break;
        case WorldEvent::load_end: break;
    }
}

void EmergencyStop() noexcept {
    g_dead.store(true);
    if (g_key < 1) return;
    char msg[160] = {};
    if (g_mirrored) {
        const bool ok = game::SetDayNightCycle(g_own_cycle, msg, sizeof(msg));
        g_mirrored = false;
        Log("[bt] clock: emergency stop: her own day/night cycle back (%s): %s", g_own_cycle ? "on" : "off", ok ? "ok" : msg);
    } else {
        Log("[bt] clock: emergency stop: nothing more sent or stepped");
    }
}

void Status(char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (g_key < 1) return void(std::snprintf(out, cap, "clock: off (time_sync=0, bt_sync=0, a failed byte check or not a two-game session)"));
    if (g_role == 1)
        std::snprintf(out, cap, "clock: here %.3f h day %d cycle %s; changes %u, rate %.5f h/s; WXCLK sent %u (at a change %u, not taken %u)",
                      static_cast<double>(g_here.hours), static_cast<int>(g_here.day), g_here.cycle ? "on" : "off", g_track.jumps,
                      static_cast<double>(g_track.rate), g_tx, g_tx_jump, g_not_sent);
    else
        std::snprintf(out, cap, "clock: here %.3f h day %d; WXCLK got %u bad %u; steps %u (fwd %u back %u fail %u), days %u, checks %u ok %u; cycle %u / back %u; %s",
                      static_cast<double>(g_here.hours), static_cast<int>(g_here.day), g_rx_n, g_rx_bad, g_steps, g_fwd, g_back, g_fail, g_days,
                      g_checks, g_checks_ok, g_cyc_mirror, g_cyc_back, g_why);
}

}  // namespace st::bt::clock
