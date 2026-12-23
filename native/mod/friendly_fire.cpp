// Friendly fire: the host's session rule over CAPS3, the bullets' switch and the FHIT relay (friendly_fire.hpp, ff_rules.hpp).
#include "friendly_fire.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "enemy_phit.hpp"
#include "enemy_sync.hpp"
#include "ff_rules.hpp"
#include "fun.hpp"
#include "game_actions.hpp"
#include "visit.hpp"
#include "visit_rules.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "ride_together.hpp"
#include "scene_sync.hpp"
#include "shot_sync.hpp"

namespace st::ff {
namespace mem = partner::mem;
namespace R = ffrules;

namespace {

// ---------------------------------------------------------------- the rule (set at start-up and on the game thread)
R::Side g_side = R::Side::none;
bool g_cfg_ff = false, g_cfg_ff_set = false, g_melee = false, g_shots_sync = true, g_dev = false;
bool g_peer_seen = false;
std::uint32_t g_peer_caps3 = 0;
std::atomic<bool> g_on{false}, g_dev_override{false};
int g_logged_rule = -1;           // the rule last logged (-1 none yet)
bool g_rule_bit_logged = false;   // the partner knows the rule (logged once per link session)
bool g_immune_logged = false;     // A': shots_sync=0 here with the rule on

const char* SideName() noexcept { return g_side == R::Side::host ? "host" : g_side == R::Side::guest ? "guest" : "solo"; }

void Update(const char* why) noexcept {
    const bool on = R::Effective(g_side, g_cfg_ff, g_peer_seen, g_peer_caps3);
    g_on.store(on, std::memory_order_relaxed);
    if (g_peer_seen && (g_peer_caps3 & scenerules::kCap3FriendlyFireRule) && !g_rule_bit_logged) {
        g_rule_bit_logged = true;
        Log("[ff] the partner knows the friendly-fire rule (CAPS3 0x%X)", g_peer_caps3);
    }
    if ((on ? 1 : 0) == g_logged_rule) return;
    const bool first = g_logged_rule < 0;
    g_logged_rule = on ? 1 : 0;
    if (first && !on && !g_peer_seen) return;  // the start: off until the partner's CAPS3 (the start line said so)
    Log("[ff] friendly fire %s (the host's setting; %s): %s", on ? "on" : "off", why,
        on ? (g_melee ? "the partner's bullets, melee, tackles, cases and grenade blasts hurt our Sam"
                      : "the partner's bullets hurt our Sam (ff_melee=0: melee, tackles, cases and blasts not relayed)")
           : "the partner's attacks never hurt our Sam");
    if (on && g_side == R::Side::guest) nativeui::Post("Friendly fire is on (the host's setting).");
    if (!g_shots_sync) {
        // review fix: one rule for both players: shots run while the rule is on, even with 'Show my partner's gunfire' off
        const bool replay = shots::ForFriendlyFire(on);
        if (on && !replay && !g_immune_logged) {
            g_immune_logged = true;
            Log("[ff] note: shots_sync=0 here and the shots' hooks are not in (no enemy sync): the partner's shots cannot be replayed, so their bullets "
                "cannot hit our Sam");
        }
    }
}

// ---------------------------------------------------------------- the caught hits (any thread -> the game thread)
// Vyukov's bounded multi-producer queue, one consumer (the tick).
constexpr unsigned kRing = 16;
struct Cell {
    std::atomic<std::uint32_t> seq{0};
    Caught c;
};
Cell g_ring[kRing];
std::atomic<std::uint32_t> g_enq{0};
std::uint32_t g_deq = 0;
std::atomic<unsigned> g_caught{0}, g_ring_full{0};
struct RingInit {
    RingInit() {
        for (unsigned i = 0; i < kRing; ++i) g_ring[i].seq.store(i, std::memory_order_relaxed);
    }
} g_ring_init;
bool Pop(Caught& out) noexcept {
    Cell& cell = g_ring[g_deq % kRing];
    const std::uint32_t seq = cell.seq.load(std::memory_order_acquire);
    if (static_cast<std::int32_t>(seq - (g_deq + 1)) < 0) return false;
    out = cell.c;
    cell.seq.store(g_deq + kRing, std::memory_order_release);
    ++g_deq;
    return true;
}

// ---------------------------------------------------------------- the relay (game thread)
R::SendLimiter g_lim;
std::uint32_t g_serial = 0;
struct Counts {
    std::uint32_t sent = 0, unsent = 0, limited = 0, relay_off = 0, rx = 0, bad = 0, applied = 0, hurt = 0, nodrop = 0, refused = 0, faults = 0;
    std::uint32_t gate[9] = {};
} g_n;
// received FHITs waiting for the tick (OnFhit runs in scene_sync's drain, the same thread)
constexpr unsigned kRxQ = 8;
R::FhitMsg g_rxq[kRxQ];
unsigned g_rxn = 0;
R::RecentSerials g_recent;  // cleared on a new link session (the partner's serials are per process)
bool Repeat(std::uint32_t serial) noexcept { return g_recent.Repeat(serial); }

// the query lane (ephit's sphere / capsule detours: our Sam's melee queries against a capsule at the partner body's root)
bool g_lane = false;          // FfInstall put the detours in
bool g_lane_armed = false;
std::uint8_t g_lane_p = 0xFF;  // whose body it tests: 0xFF the first partner's, else a player's number (BONK)
unsigned g_q_hits = 0, g_q_miss = 0, g_q_old = 0, g_q_other = 0, g_q_logged = 0;
// the capture target (the partner body) and the probe
std::uintptr_t g_target = 0;
bool g_target_probe = false;
double g_probe_until = 0;
double g_now = 0;
std::uintptr_t g_body = 0, g_sam = 0;
bool g_sam_ok = false;

float Health() noexcept {
    game::Diagnostics d;
    game::ReadDiagnostics(&d);
    return d.health_valid ? d.health : -1.0f;
}
// Sam's stamina: his status (+0x54E0) +0x108, the field dev_tools' refill reads and logs (RecoverFull restores it). A stun attack
// (0x47 the non-lethal rifle, 0x117 the punch, 0x10B the tackle: docs/enemy-sync.md "the attacks") takes stamina, not health.
// -1 when it cannot be read (fault-free reads only).
float Stamina(std::uintptr_t sam) noexcept {
    std::uintptr_t st = 0;
    float v = -1.0f;
    if (!sam || !mem::Read(sam + 0x54E0, &st, sizeof(st)) || !st || !mem::Read(st + 0x108, &v, sizeof(v)) || !std::isfinite(v)) return -1.0f;
    return v;
}
bool LoadingNow() noexcept {
    std::uint64_t f = 0;
    std::uint32_t m = 0;
    return game::ReadStopGates(&f, &m) && m != 0;
}
bool Feet(std::uintptr_t e, double (&p)[3]) noexcept {
    if (!e || !mem::Read(e + 0xC8, p, sizeof(p))) return false;
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

struct Pending {
    bool on = false, test = false;
    std::uint16_t attack = 0;
    std::uint32_t serial = 0;
    R::FhitKind kind = R::FhitKind::none;
    float h0 = -1, s0 = -1;
    double at = 0;
} g_pend;
void FinishPending(bool forced) noexcept {
    if (!g_pend.on) return;
    const float h = Health(), st = Stamina(g_sam);
    const bool hurt_h = g_pend.h0 >= 0 && h >= 0 && h < g_pend.h0;
    const bool hurt_s = g_pend.s0 >= 0 && st >= 0 && st < g_pend.s0 - 0.5f;
    const bool hurt = hurt_h || hurt_s;
    if (!hurt && !forced && g_now - g_pend.at < 1000.0) return;
    if (hurt && !forced && g_now - g_pend.at < 400.0) return;  // the whole strike's effect (a stun lands over a few frames)
    g_pend.on = false;
    if (hurt) ++g_n.hurt;
    else ++g_n.nodrop;
    Log("[ff] FHIT applied #%u attack 0x%X (%s)%s: health %.1f -> %.1f, stamina %.1f -> %.1f (%s); our Sam %s", g_pend.serial, g_pend.attack,
        R::KindName(g_pend.kind), g_pend.test ? " (test)" : "", static_cast<double>(g_pend.h0), static_cast<double>(h), static_cast<double>(g_pend.s0),
        static_cast<double>(st), hurt_h ? (hurt_s ? "hurt: health and stamina" : "hurt: health") : hurt_s ? "hurt: stamina" : "no drop",
        esync::OurDownNow() ? "down" : "on his feet");
}

// One strike on our own Sam: the attack context of `owner` (1 the partner body, 2 none, 3 our Sam), the game's query at his chest.
// 1 struck (the health watch runs), 0 refused, -1 a fault.
// `owner` is that entity; `way`: the sphere stands that much before his chest (metres east, north), so that the strike has a side.
int StrikeAs(std::uint16_t attack, std::uintptr_t owner, const double (&way)[2], const char** why, ecombat::PhitApplyOut* out) noexcept {
    double f[3] = {};
    if (!g_sam_ok || !Feet(g_sam, f)) return *why = "no Sam", 0;
    ecombat::PhitApplyArgs a;
    a.owner = owner;
    a.filter = owner && owner != g_sam ? owner : g_body ? g_body : g_sam;  // the query skips the filter entity's own bodies (never our Sam: SamQueryCb keeps only him)
    a.sam = g_sam;
    a.attack = attack;
    a.centre[0] = f[0] + way[0], a.centre[1] = f[1] + way[1], a.centre[2] = f[2] + 1.0;
    a.radius = 0.5f;
    a.amount = -1.0f;  // the game's own (the attack entry's)
    const int r = ecombat::PhitApply(a, *out);
    if (r == 0) {
        static const char* const kStep[9] = {"enemy hits' apply off (its byte checks)", "no context", "not an attack context", "no attack entry", "?", "?", "?",
                                             "the query (its byte checks)", "the query held no part of our Sam"};
        *why = kStep[out->step >= 0 && out->step <= 8 ? out->step : 4];
    }
    return r;
}
int Strike(std::uint16_t attack, int owner_mode, const char** why, ecombat::PhitApplyOut* out) noexcept {
    if (owner_mode == 1 && !g_body) return *why = "no partner body (the attack's owner)", 0;
    return StrikeAs(attack, owner_mode == 1 ? g_body : owner_mode == 3 ? g_sam : 0, {0, 0}, why, out);
}

void Apply(const R::FhitMsg& m, bool test, int owner_mode) noexcept {
    ++g_n.rx;
    double f[3] = {};
    const bool sam = g_sam_ok && Feet(g_sam, f);
    R::FhitGateIn g;
    g.rule_on = test || On();
    g.have_sam = sam;
    if (sam) {
        const double dx = f[0] - m.pos[0], dy = f[1] - m.pos[1], dz = f[2] + 1.0 - m.pos[2];
        g.dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    g.down = esync::OurDownNow();
    g.vehicle = sam && mem::Q(g_sam + 0x70) != 0;  // a parent entity: a vehicle or a carrier
    g.passenger = ride::Carried();
    g.busy = esync::CutsceneNow() || LoadingNow();
    g.repeat = !test && Repeat(m.serial);
    if (test) g.dist_m = 0;  // the test strikes at our Sam
    const R::FhitGate v = R::GateFhit(g);
    if (v != R::FhitGate::apply) {
        ++g_n.gate[static_cast<unsigned>(v) < 9 ? static_cast<unsigned>(v) : 0];
        ++g_n.refused;
        if (g_n.refused <= 24)
            Log("[ff] FHIT refused #%u attack 0x%X (%s)%s: %s (our Sam %.1f m from the strike)", m.serial, m.attack, R::KindName(m.kind), test ? " (test)" : "",
                R::GateText(v), g.dist_m);
        return;
    }
    FinishPending(true);
    const float h0 = Health(), s0 = Stamina(g_sam);
    const char* why = nullptr;
    ecombat::PhitApplyOut o;
    const int r = Strike(m.attack, owner_mode, &why, &o);
    if (r < 0) {
        ++g_n.faults;
        Log("[ff] FHIT FAULT #%u attack 0x%X: the strike faulted (step %d)", m.serial, m.attack, o.step);
        return;
    }
    if (r == 0) {
        ++g_n.refused;
        if (g_n.refused <= 24)
            Log("[ff] FHIT refused #%u attack 0x%X (%s)%s: %s (receivers %u)", m.serial, m.attack, R::KindName(m.kind), test ? " (test)" : "", why ? why : "?", o.seen);
        return;
    }
    ++g_n.applied;
    Log("[ff] FHIT struck #%u attack 0x%X (%s)%s: owner %s, the game's amount; receivers %u kept %u part %d; our Sam %.1f m from the strike",
        m.serial, m.attack, R::KindName(m.kind), test ? " (test)" : "", owner_mode == 1 ? "the partner body" : owner_mode == 3 ? "our Sam" : "none", o.seen, o.kept,
        static_cast<int>(o.part), g.dist_m);
    g_pend.on = true, g_pend.test = test, g_pend.attack = m.attack, g_pend.serial = m.serial, g_pend.kind = m.kind, g_pend.h0 = h0, g_pend.s0 = s0, g_pend.at = g_now;
}

bool SendOne(const Caught& c, bool test) noexcept {
    R::FhitMsg m;
    m.attack = c.attack;
    m.kind = static_cast<R::FhitKind>(c.kind);
    m.flags = c.flags & R::kFhitFlagsKnown;
    m.amount = c.amount;
    std::memcpy(m.pos, c.pos, sizeof(m.pos));
    m.serial = ++g_serial;
    const char* why = nullptr;
    if (!scene::SendFhit(m, &why)) {
        ++g_n.unsent;
        if (g_n.unsent <= 8) Log("[ff] FHIT not sent (attack 0x%X): %s", c.attack, why ? why : "?");
        return false;
    }
    ++g_n.sent;
    if (g_n.sent <= 40)
        Log("[ff] FHIT sent #%u attack 0x%X (%s)%s amount %.1f lethal %d at (%.2f, %.2f, %.2f)", m.serial, m.attack, R::KindName(m.kind), test ? " (test)" : "",
            static_cast<double>(m.amount), (m.flags & R::kFhitLethal) ? 1 : 0, static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]),
            static_cast<double>(m.pos[2]));
    return true;
}

bool DevAllowed() noexcept { return g_dev || automation::Enabled(); }

}  // namespace

void Install(const Config& cfg) noexcept {
    g_side = cfg.role == Role::host ? R::Side::host : cfg.role == Role::guest ? R::Side::guest : R::Side::none;
    g_cfg_ff = g_side == R::Side::host && cfg.friendly_fire;  // the guest's own key never counts
    g_cfg_ff_set = cfg.friendly_fire_set;
    g_melee = cfg.ff_melee;
    g_shots_sync = cfg.shots_sync;
    g_dev = cfg.dev_tools;
    g_dev_override.store(R::ShotsDevOverride(cfg.shots_friendly_fire, cfg.dev_tools, automation::Enabled()), std::memory_order_relaxed);
    // the query lane's detours: with the relay key, or for the probe (a hidden run or dev tools, with a friendly_fire key here)
    const auto bonk = cfg.fun.find("fun_bonk");
    const bool fun_bonk = g_side == R::Side::host ? bonk != cfg.fun.end() && bonk->second != 0 : (cfg.fun_expected & static_cast<int>(fun::Mask(fun::kBitBonk))) != 0;
    const bool lane_want = g_side != R::Side::none && (cfg.ff_melee || fun_bonk || ((automation::Enabled() || cfg.dev_tools) && cfg.friendly_fire_set && cfg.friendly_fire));
    if (lane_want) {
        const char* why = nullptr;
        g_lane = ephit::FfInstall(&why);
        Log("[ff] query lane %s%s", g_lane ? "ready (the sphere / capsule detours in)" : "off: ", g_lane ? "" : (why ? why : "?"));
    }
    Log("[ff] start (%s): %s; melee relay ff_melee=%d; shots_friendly_fire=%d%s", SideName(),
        g_side == R::Side::host    ? (g_cfg_ff ? "friendly_fire=1: the rule on once the guest's CAPS3 say she knows it" : "friendly_fire=0: off")
        : g_side == R::Side::guest ? (cfg.friendly_fire_set ? "this game's own friendly_fire key is ignored: the host decides (CAPS3)" : "the host decides (CAPS3)")
                                   : "no partner: off",
        g_melee ? 1 : 0, cfg.shots_friendly_fire ? 1 : 0,
        cfg.shots_friendly_fire ? (g_dev_override.load() ? " (a dev override: the partner's bullets hurt our Sam)" : " (ignored: only with dev_tools=1 or in a hidden run)") : "");
}

std::uint32_t Caps3() noexcept { return R::Caps3Bits(g_side, g_cfg_ff); }

void OnPeerCaps3(std::uint32_t caps3) noexcept {
    g_peer_seen = true;
    g_peer_caps3 = caps3;
    Update("the partner's CAPS3");
}
void OnNewLink() noexcept {
    g_peer_seen = false;
    g_peer_caps3 = 0;
    g_rule_bit_logged = false;
    g_rxn = 0;
    // review fix: the partner's FHIT serials are per process (a restarted game counts from 1 again): a clean repeat window, no
    // strike left pending from the old session, and the send limiter starts again
    g_recent.Clear();
    FinishPending(true);
    g_lim = R::SendLimiter{};
    Update("a new link session: off until the partner's CAPS3");
}

// Friendly visits: forced off while a visit is set up or runs on this game (visit_rules.hpp FriendlyFireAllowed; the user's decision).
bool On() noexcept { return visit::FriendlyFireAllowed(g_on.load(std::memory_order_relaxed), visit::ForceFfOff()); }
bool BulletsHurt() noexcept {
    return !visit::ForceFfOff() && (g_on.load(std::memory_order_relaxed) || g_dev_override.load(std::memory_order_relaxed));
}

void NoteCaught(const Caught& c) noexcept {
    g_caught.fetch_add(1, std::memory_order_relaxed);
    std::uint32_t pos = g_enq.load(std::memory_order_relaxed);
    for (;;) {
        Cell& cell = g_ring[pos % kRing];
        const std::uint32_t seq = cell.seq.load(std::memory_order_acquire);
        const std::int32_t dif = static_cast<std::int32_t>(seq - pos);
        if (dif == 0) {
            if (g_enq.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                cell.c = c;
                cell.seq.store(pos + 1, std::memory_order_release);
                return;
            }
        } else if (dif < 0) {
            g_ring_full.fetch_add(1, std::memory_order_relaxed);
            return;
        } else {
            pos = g_enq.load(std::memory_order_relaxed);
        }
    }
}

void OnFhit(const std::uint8_t* b, std::size_t n) noexcept {
    R::FhitMsg m;
    if (!R::DecodeFhit(b, n, m)) {
        ++g_n.bad;
        return;
    }
    if (g_rxn < kRxQ) g_rxq[g_rxn++] = m;
    else ++g_n.refused;
}

void Tick(const ecombat::TickIn& in, double now) noexcept {
    g_now = now;
    if (g_side == R::Side::none) return;
    g_body = reinterpret_cast<std::uintptr_t>(in.body);
    g_sam = reinterpret_cast<std::uintptr_t>(in.local);
    g_sam_ok = in.local_ok && g_sam != 0;
    // the capture target: the partner body while the relay runs (the rule on, ff_melee) or the probe is on
    const bool probe = g_probe_until > now;
    if (!probe && g_target_probe) Log("[ff] probe off (its 60 s are over)");
    const bool want = (On() && g_melee) || probe;
    const std::uintptr_t target = want && g_body && ecombat::FfHooked() ? g_body : 0;
    if (target != g_target || probe != g_target_probe) {
        ecombat::SetFfBody(target, probe);
        if ((target != 0) != (g_target != 0))
            Log("[ff] capture %s%s", target ? "on: our Sam's strikes on the partner body are caught at OnHit" : "off",
                target ? (probe ? " (the probe: every hit on it logged)" : "") : "");
        g_target = target, g_target_probe = probe;
    }
    // the query lane: armed with our Sam and the partner body's root (its feet) while the capture is wanted. For BONK it tests the
    // nearest player's body
    double root[3] = {}, me[3] = {};
    const bool sam_at = g_sam_ok && Feet(g_sam, me);
    const bool bonk = fun::Active(fun::kBitBonk) && sam_at;
    const std::uint8_t tested = g_lane_p;  // what is drained below was asked with the last tick's body
    std::uintptr_t lane_body = g_body;
    g_lane_p = 0xFF;
    if (bonk) {
        unsigned p = 0;
        lane_body = fun::modes::PunchTarget(g_body, me, &p);
        g_lane_p = static_cast<std::uint8_t>(p);
    }
    const bool lane = g_lane && (want || bonk) && lane_body && g_sam_ok && Feet(lane_body, root);
    ephit::SetFfTarget(lane, lane ? g_sam : 0, root);
    if (lane != g_lane_armed) {
        Log("[ff] query lane %s", lane ? "armed: our Sam's melee queries are tested against the partner body's capsule" : "disarmed");
        g_lane_armed = lane;
    }
    ephit::PuppetCand q;
    for (int i = 0; i < 32 && ephit::PopFfCand(&q); ++i) {
        const R::FhitKind k = R::KindOfAttack(q.attack, false);
        const bool other = k == R::FhitKind::none;  // not an attack the relay carries (the probe logs it)
        const bool old = q.age_ms > 1000.0, hit = !old && !other && q.gap <= 0.0;
        if (other) ++g_q_other;
        else if (old) ++g_q_old;
        else if (hit) ++g_q_hits;
        else ++g_q_miss;
        if ((probe || hit) && g_q_logged < 60) {
            ++g_q_logged;
            Log("[ff] %s: our Sam's attack 0x%X (%s; %s r %.2f) at the partner body: gap %.2f m%s", probe ? "probe (query)" : "query", q.attack,
                other ? "not relayed" : R::KindName(k), q.capsule ? "capsule" : "sphere", static_cast<double>(q.radius), q.gap,
                other ? ": not a relayed attack" : old ? ", too old (dropped)" : hit ? (bonk ? ": a hit" : ": a hit (FHIT)") : ": a miss");
        }
        if (!hit) continue;
        Caught c;
        c.attack = q.attack;
        c.kind = static_cast<std::uint8_t>(k);
        c.flags = 0;
        c.amount = 0;
        for (int j = 0; j < 3; ++j) c.pos[j] = static_cast<float>(q.contact[j]);
        c.to = tested;
        NoteCaught(c);
    }
    // our strikes caught at OnHit: FHIT to the partner (the relay), counted only otherwise (the probe)
    Caught c;
    for (int i = 0; i < 16 && Pop(c); ++i) {
        if (bonk && (c.kind == static_cast<std::uint8_t>(R::FhitKind::melee) || c.kind == static_cast<std::uint8_t>(R::FhitKind::tackle))) {
            fun::modes::OnOwnPunch(c.to != 0xFF ? c.to : fun::Me() == 0 ? 1u : 0u, me);
            continue;
        }
        if (!On() || !g_melee || (c.to != 0xFF && c.to != (fun::Me() == 0 ? 1u : 0u))) {  // FHIT reaches the first partner only
            ++g_n.relay_off;
            continue;
        }
        if (!R::LimiterAllows(g_lim, c.attack, now)) {
            ++g_n.limited;
            continue;
        }
        SendOne(c, false);
    }
    // the partner's strikes on our Sam
    for (unsigned i = 0; i < g_rxn; ++i) Apply(g_rxq[i], false, 1);
    g_rxn = 0;
    FinishPending(false);
}

bool StrikeSam(std::uint16_t attack, game::Entity* owner, const double (&way)[2], const char** why) noexcept {
    // The sphere reaches half a metre: 0.4 m on the puncher's side of him it still holds his chest.
    const double at[2] = {-0.4 * way[0], -0.4 * way[1]};
    ecombat::PhitApplyOut o;
    const int r = StrikeAs(attack, reinterpret_cast<std::uintptr_t>(owner), at, why, &o);
    if (r < 0) ++g_n.faults, *why = "the strike faulted";
    return r > 0;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        char full[640];
        std::snprintf(full, sizeof(full),
                      "ff (%s): rule %s (key %d, partner CAPS3 %s0x%X), ff_melee %d, capture %s%s, hooked %d; caught %u (ring full %u), sent %u (unsent %u, "
                      "limited %u, relay off %u), rx %u (bad %u), applied %u (hurt %u, no drop %u), refused %u (dodged %u), faults %u; our Sam health %.1f "
                      "stamina %.1f; query lane %s (hits %u, misses %u, too old %u, other attacks %u)",
                      SideName(), g_on.load() ? "on" : "off", g_cfg_ff ? 1 : 0, g_peer_seen ? "" : "none yet ", g_peer_caps3, g_melee ? 1 : 0, g_target ? "on" : "off",
                      g_target_probe ? " (probe)" : "", ecombat::FfHooked() ? 1 : 0, g_caught.load(), g_ring_full.load(), g_n.sent, g_n.unsent, g_n.limited,
                      g_n.relay_off, g_n.rx, g_n.bad, g_n.applied, g_n.hurt, g_n.nodrop, g_n.refused, g_n.gate[static_cast<unsigned>(R::FhitGate::dodged)],
                      g_n.faults, static_cast<double>(Health()), static_cast<double>(Stamina(g_sam)),
                      g_lane ? (g_lane_armed ? "armed" : "ready") : "off", g_q_hits, g_q_miss, g_q_old, g_q_other);
        Log("[ff] status: %s", full);
        std::snprintf(msg, cap, "%s", full);
        return true;
    }
    if (!DevAllowed()) return std::snprintf(msg, cap, "friendly_fire %d: hidden runs or dev tools only", op), false;
    if (op == 1) {
        const int attack = static_cast<int>(v[1]);
        const int owner = v[2] == 0 ? 1 : static_cast<int>(v[2]);
        if (attack <= 0 || attack > 0xFFFF || owner < 1 || owner > 3) return std::snprintf(msg, cap, "friendly_fire 1 <attack> [owner 1 body | 2 none | 3 sam]"), false;
        R::FhitMsg m;
        m.attack = static_cast<std::uint16_t>(attack);
        m.kind = R::KindOfAttack(m.attack, false);
        if (m.kind == R::FhitKind::none) m.kind = R::FhitKind::melee;
        m.serial = 0x80000000u | ++g_serial;
        g_now = g_now > 0 ? g_now : static_cast<double>(GetTickCount64());
        Apply(m, true, owner);
        std::snprintf(msg, cap, "friendly_fire apply test: attack 0x%X owner %d (see the [ff] lines)", attack, owner);
        return true;
    }
    if (op == 2) {
        g_probe_until = v[1] != 0 ? g_now + 60000.0 : 0;
        Log("[ff] probe %s", v[1] != 0 ? "on for 60 s: every hit on the partner body is logged at OnHit ('[ff] probe: ...')" : "off");
        return std::snprintf(msg, cap, "friendly_fire probe %s", v[1] != 0 ? "on" : "off"), true;
    }
    if (op == 3) {
        const int attack = static_cast<int>(v[1]);
        if (attack <= 0 || attack > 0xFFFF) return std::snprintf(msg, cap, "friendly_fire 3 <attack> [dx m]"), false;
        double f[3] = {};
        if (!Feet(g_body, f)) return std::snprintf(msg, cap, "no partner body"), false;
        Caught c;
        c.attack = static_cast<std::uint16_t>(attack);
        const R::FhitKind k = R::KindOfAttack(c.attack, false);
        c.kind = static_cast<std::uint8_t>(k == R::FhitKind::none ? R::FhitKind::melee : k);
        const double dx = std::isfinite(v[2]) ? v[2] : 0.0;  // metres east of her body: a strike she has dodged (the 4 m gate)
        c.pos[0] = static_cast<float>(f[0] + dx), c.pos[1] = static_cast<float>(f[1]), c.pos[2] = static_cast<float>(f[2] + 1.0);
        const bool ok = SendOne(c, true);
        std::snprintf(msg, cap, "friendly_fire test FHIT attack 0x%X: %s", attack, ok ? "sent" : "not sent (see the log)");
        return ok;
    }
    return std::snprintf(msg, cap, "friendly_fire: 0 status, 1 <attack> [owner] apply test, 2 <0|1> probe, 3 <attack> [dx m] test FHIT"), false;
}

}  // namespace st::ff
