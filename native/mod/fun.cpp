// The Fun modes, the shared part: the host's rule, STF1, the other players, the gate (fun.hpp, fun_rules.hpp).
#include "fun.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "config.hpp"
#include "enemy_sync.hpp"
#include "extra_bodies.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "player_roster.hpp"
#include "player_sync.hpp"
#include "room_outfit_rules.hpp"
#include "rope_view.hpp"
#include "scene_sync.hpp"
#include "tether.hpp"
#include "visit.hpp"

namespace st::fun {
namespace mem = partner::mem;

namespace {

enum class Side : std::uint8_t { none, host, guest };
Side g_side = Side::none;
bool g_dev = false;
bool g_stopped = false;  // the emergency stop

// ---------------------------------------------------------------- the rule (game thread)
Rule g_want;             // the host's own choice (his keys, the debug action)
Rule g_rule;             // in effect (the guest: the host's newest FUN)
bool g_used = false;     // a mode was on at some time this run: only then is anything read, sent or logged
bool g_sent = false;     // the host: the rule in effect went out on this link session
double g_next_send = 0;  // a refused send is tried again after a second
unsigned g_rule_no = 0;
bool g_solo_test = false;  // a rule of the debug action in a game without a partner
std::atomic<std::uint32_t> g_active{0};
struct Counts {
    std::uint32_t rule_bad = 0, tx = 0, tx_refused = 0, rx = 0, rx_bad = 0, events_out = 0, events_in = 0, events_rest = 0;
} g_n;

const char* SideName() noexcept { return g_side == Side::host ? "host" : g_side == Side::guest ? "guest" : "solo"; }
bool DevAllowed() noexcept { return g_dev || automation::Enabled(); }

std::uint32_t Random32() noexcept {
    std::uint32_t v = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), sizeof(v), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) v = static_cast<std::uint32_t>(GetTickCount64()) * 2654435761u;
    return v ? v : 1u;
}

// "tether length 6 strength 1 stumble 1, moon gravity 40": the modes that are on, with their options.
void RuleText(const Rule& r, char* out, std::size_t cap) noexcept {
    std::size_t n = 0, at = 0;
    const Mode* const m = Modes(&n);
    out[0] = 0;
    const auto add = [&](const char* f, const char* a, int v) {
        if (at >= cap) return;
        const int w = v < 0 ? std::snprintf(out + at, cap - at, f, a) : std::snprintf(out + at, cap - at, f, a, v);
        if (w > 0) at += static_cast<std::size_t>(w);
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (!r.On(m[i].bit)) continue;
        add(at ? ", %s" : "%s", m[i].id, -1);
        for (unsigned o = 0; o < m[i].option_count; ++o) add(" %s %d", m[i].options[o].key + std::strlen(m[i].key) + 1, GetKey(r, m[i].options[o].key));
    }
    if (!at) std::snprintf(out, cap, "all off");
}
void LogRule(const char* why) noexcept {
    char t[320];
    RuleText(g_rule, t, sizeof(t));
    Log("[fun] rule #%u: %s (the host's setting; epoch 0x%08X, %s)", ++g_rule_no, t, g_rule.epoch, why);
}
// The guest's game says it once per change, as friendly fire does: the host chose something she did not.
void Notice() noexcept {
    std::size_t n = 0;
    const Mode* const m = Modes(&n);
    char t[160] = "Fun modes on: ";
    std::size_t at = std::strlen(t);
    bool any = false;
    for (std::size_t i = 0; i < n && at < sizeof(t); ++i)
        if (g_rule.On(m[i].bit)) {
            const int w = std::snprintf(t + at, sizeof(t) - at, any ? ", %s" : "%s", m[i].title);
            if (w > 0) at += static_cast<std::size_t>(w);
            any = true;
        }
    nativeui::Post(any ? t : "Fun modes are off (the host's setting).");
}

// ---------------------------------------------------------------- the other players (game thread)
struct PeerState {
    bool have = false;
    std::uint32_t gen = 0;
    StfFrame f;
    double rx_ms = -1e18;     // the newest frame
    double ours_ms = -1e18;   // the newest frame under our rule
    EventIn events;
};
PeerState g_peer[kMaxPlayers];
std::uint16_t g_own_state = 0;  // our own state bits this frame
EventOut g_out;
std::uint16_t g_seq = 0;
double g_next_stf = 0;
TickIn g_in;
struct Resting {
    const char* why[kBitCount] = {};
    std::uint32_t modes = 0, active = 0;
} g_rest;  // as last logged

unsigned FirstPartner() noexcept { return g_side == Side::host ? 1u : 0u; }
int BitOf(EvKind k) noexcept { return k == EvKind::bonk ? static_cast<int>(kBitBonk) : k == EvKind::pain ? static_cast<int>(kBitPain) : -1; }

bool PartnerHere(double now) noexcept {
    if (g_solo_test) return true;
    for (const PeerState& p : g_peer)
        if (p.have && now - p.ours_ms <= kPresentMs) return true;
    return false;
}

// A rule change: the old one's events and presence count no more.
void NewRule() noexcept {
    g_out.Clear();
    g_next_stf = 0;
    g_active.store(0, std::memory_order_relaxed);
}

// The host: his choice, less what this session cannot play, as the rule in effect; a change moves the epoch.
void HostRule(double now) noexcept {
    Rule r = g_want;
    r.modes = visit::ForceFfOff() || visit::RulesOn() ? 0 : ModesFor(g_want.modes, roster::Count(roster::Get()));
    if (g_rule.epoch == 0 || !SameSettings(r, g_rule)) {
        r.epoch = g_rule.epoch ? g_rule.epoch + 1 : Random32();
        if (r.epoch == 0) r.epoch = 1;
        r.seed = Random32();
        g_rule = r;
        g_sent = false;
        g_next_send = 0;
        NewRule();
        LogRule(g_want.modes != r.modes ? "less what this session cannot play" : "this game is the host");
    }
    if (static std::uint32_t s_epoch = 0; s_epoch != scene::StateEpoch()) {  // more than two players: a guest begins to listen
        s_epoch = scene::StateEpoch();
        g_sent = false;
    }
    if (g_side != Side::host || g_sent || now < g_next_send || !scene::PeerTakesFun()) return;
    const char* why = nullptr;
    if (scene::SendFunRule(g_rule, &why)) {
        g_sent = true;
        Log("[fun] rule sent to the guest (epoch 0x%08X)", g_rule.epoch);
    } else {
        g_next_send = now + 1000.0;
        Log("[fun] rule not sent: %s; again in 1 s", why ? why : "?");
    }
}

void Receive(double now) noexcept {
    std::uint8_t b[kStfMax];
    std::size_t n = 0;
    unsigned p = 0;
    std::uint32_t gen = 0;
    while (link::PopFun(b, sizeof(b), &n, &p, &gen)) {
        StfFrame f;
        if (p >= kMaxPlayers || p == Me() || !DecodeStf(b, n, f)) {
            if (++g_n.rx_bad <= 4) Log("[fun] a state frame dropped (from p%u, %zu bytes): %s", p, n, p == Me() ? "our own number" : "it does not decode");
            continue;
        }
        ++g_n.rx;
        PeerState& s = g_peer[p];
        const bool ours = g_rule.epoch != 0 && f.epoch == g_rule.epoch;
        if (NewerFrame(s.have, s.gen, s.f.seq, gen, f.seq)) {
            if (!s.have || s.gen != gen) s.ours_ms = -1e18;
            s.have = true;
            s.gen = gen;
            s.f = f;
            s.rx_ms = now;
            if (ours) s.ours_ms = now;
        }
        if (!ours) continue;  // made under another rule: its events come again in the next frames
        for (unsigned i = 0; i < f.event_count; ++i) {
            const StfEvent& e = f.events[i];
            if (e.target != kEveryone && e.target != Me()) continue;
            if (!s.events.Take(gen, e.id)) continue;
            ++g_n.events_in;
            const int bit = BitOf(e.kind);
            const bool act = bit >= 0 && Active(static_cast<unsigned>(bit));
            if (g_n.events_in <= 40 || g_n.events_in % 50 == 0)
                Log("[fun] event #%u kind %u from p%u: a (%d, %d, %d, %d) arg %u: %s", e.id, static_cast<unsigned>(e.kind), p, e.a[0], e.a[1], e.a[2], e.a[3], e.arg,
                    act ? "taken" : "not taken (the mode rests here)");
            if (act) modes::OnEvent(p, e, g_in);
            else ++g_n.events_rest;
        }
    }
}

// The gate's readings. Only with a mode on.
GateIn ReadGate(double now) noexcept {
    GateIn g;
    g.partner = PartnerHere(now);
    g.sam = g_in.sam_ok && g_in.sam;
    g.visit = visit::ForceFfOff() || visit::RulesOn();
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    const std::uint64_t gs = cur | req;
    namespace S = scenerules;
    g.load = game::LoadOrSetup(nullptr, nullptr) != nullptr || (gs & S::kGsAreaChanging) != 0;
    constexpr std::uint64_t kRoom = game::kGameStatePrivateRoom | (1ull << 30) | (1ull << 39);  // PrivateRoom, DirectIntoPrivateRoom, StayPrivateRoom
    g.room = (gs & kRoom) != 0;
    g.cutscene = roomoutfit::CutsceneState(cur) || roomoutfit::CutsceneState(req);
    const wire::Activity act = sync::LocalActivity(nullptr, nullptr);
    g.photo = act == wire::Activity::photo;
    // the weapon wheel and a radio call leave the player in the world: no menu
    g.menu = !g.photo && act != wire::Activity::none && act != wire::Activity::weapon && act != wire::Activity::radio;
    g.down = esync::OurDownNow() || (gs & (S::kGsGameOver | S::kGsFaint | S::kGsKnotSpace | S::kGsSubspace)) != 0;
    g.boss = (gs & S::kGsBossBattle) != 0;
    g.vehicle = g.sam && mem::Q(reinterpret_cast<std::uintptr_t>(g_in.sam) + 0x70) != 0;  // a parent entity: a vehicle or a carrier
    return g;
}
std::uint16_t StateBits(const GateIn& g) noexcept {
    unsigned s = 0;
    if (g.menu || g.photo) s |= kStfMenu;
    if (g.vehicle) s |= kStfVehicle;
    if (g.down) s |= kStfDown;
    if (g.room || g.load || !g.sam) s |= kStfAway;
    if (g.cutscene) s |= kStfCutscene;
    return static_cast<std::uint16_t>(s);
}

void Gate(const GateIn& g) noexcept {
    std::uint32_t on = 0;
    Resting r;
    r.modes = g_rule.modes;
    for (unsigned b = 0; b < kBitCount; ++b) {
        if (!g_rule.On(b)) continue;
        r.why[b] = GateBlock(b, g);
        if (!r.why[b]) on |= Mask(b);
    }
    r.active = on;
    g_active.store(on, std::memory_order_relaxed);
    bool changed = r.modes != g_rest.modes || r.active != g_rest.active;
    for (unsigned b = 0; b < kBitCount; ++b) changed = changed || r.why[b] != g_rest.why[b];
    if (!changed) return;
    g_rest = r;
    char t[400];
    std::size_t at = 0;
    t[0] = 0;
    for (unsigned b = 0; b < kBitCount && at < sizeof(t); ++b) {
        const Mode* const m = g_rule.On(b) ? FindByBit(b) : nullptr;
        if (!m) continue;
        const int w = r.why[b] ? std::snprintf(t + at, sizeof(t) - at, "%s%s rests (%s)", at ? ", " : "", m->id, r.why[b])
                               : std::snprintf(t + at, sizeof(t) - at, "%s%s acts", at ? ", " : "", m->id);
        if (w > 0) at += static_cast<std::size_t>(w);
    }
    Log("[fun] gate: %s", at ? t : "nothing on");
}

void SendState(double now) noexcept {
    if (!g_in.net || g_rule.modes == 0 || g_rule.epoch == 0) return;
    const bool tether = g_rule.On(kBitTether);
    if (now < g_next_stf) {
        // a new event does not wait for the slow rate's next frame
        if (tether || !g_out.Pending(now) || g_next_stf - now <= SendPeriodMs(false, true)) return;
    }
    const double period = SendPeriodMs(tether, g_out.Pending(now));
    const double late = now - g_next_stf;
    g_next_stf = late >= 0 && late < period ? g_next_stf + period : now + period;  // keeps its beat at any frame rate
    StfFrame f;
    f.seq = ++g_seq;
    f.epoch = g_rule.epoch;
    f.state = g_own_state;
    if (tether) tether::FillFrame(f);
    g_out.Fill(f, now);
    std::uint8_t b[kStfMax];
    const std::size_t n = EncodeStf(f, b, sizeof(b));
    if (n && link::SendFun(b, n)) ++g_n.tx;
    else ++g_n.tx_refused;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_side = cfg.role == Role::host ? Side::host : cfg.role == Role::guest ? Side::guest : Side::none;
    g_dev = cfg.dev_tools;
    if (g_side == Side::host) {
        for (const auto& [key, value] : cfg.fun) SetKey(g_want, key, value);
        g_used = g_want.modes != 0;
        if (!cfg.fun.empty()) {
            char t[320];
            RuleText(g_want, t, sizeof(t));
            Log("[fun] start (host): modes %s", t);
            if (g_used && !cfg.cutscene_sync) Log("[fun] cutscene_sync=0 here: the guest never gets the rule, so no mode acts");
        }
    } else if (!cfg.fun.empty()) {
        Log("[fun] start (%s): this game's own fun_ keys are ignored: %s", SideName(), g_side == Side::guest ? "the host decides" : "no partner");
    } else if (cfg.fun_expected) {
        Log("[fun] start (guest): the host decides (made ready at the start for modes 0x%X)", static_cast<unsigned>(cfg.fun_expected));
    }
    const char* tune = cfg.fun_dev_tune.c_str();
    if (*tune && !DevAllowed()) {
        Log("[fun] fun_dev_tune ignored: hidden runs or dev tools only");
        tune = "";
    }
    tether::Install(cfg, tune);
    ropeview::Install(cfg);
    modes::Install(cfg);
}

void Tick(const TickIn& in) noexcept {
    if (g_stopped) return;
    g_in = in;
    GateIn gate;
    g_own_state = 0;
    if (g_used) {
        if (g_side != Side::guest) HostRule(in.now_ms);
        if (g_rule.modes || g_rest.modes) {
            gate = ReadGate(in.now_ms);
            g_own_state = StateBits(gate);
            Gate(gate);
        }
        Receive(in.now_ms);
    }
    // always: each ends its own effect when its mode stops, and answers its debug action in a solo game. Idle, they cost nothing
    tether::Tick(in);
    ropeview::Tick(in);
    modes::Tick(in);
    if (g_used) SendState(in.now_ms);
}

void EmergencyStop() noexcept {
    g_stopped = true;
    g_active.store(0, std::memory_order_relaxed);
    tether::EmergencyStop();
    ropeview::EmergencyStop();
    modes::Stop();
}

void OnRule(const std::uint8_t* b, std::size_t n) noexcept {
    if (g_side != Side::guest || g_stopped) return;
    Rule r;
    if (!DecodeRule(b, n, r)) {
        if (++g_n.rule_bad <= 4) Log("[fun] the host's rule does not decode (%zu bytes): not taken", n);
        return;
    }
    if (visit::ForceFfOff()) r.modes = 0;  // a visitor plays without them, whatever the host says
    if (r.epoch == g_rule.epoch && SameSettings(r, g_rule)) return;  // the same one again (kept for a late guest)
    const bool was = g_rule.modes != 0, same = r.modes == g_rule.modes;
    g_rule = r;
    g_used = g_used || r.modes != 0;
    NewRule();
    LogRule("from the host");
    if (!same && (was || r.modes)) Notice();
}

void OnNewLink() noexcept {
    if (g_side == Side::host && link::Slots() > 1) {
        // more than two players: only the first guest started over. The others' states, and the events on their way to them, stay
        g_peer[1] = PeerState{};
    } else {
        for (PeerState& p : g_peer) p = PeerState{};
        g_out.Clear();
    }
    g_sent = false;
    g_next_send = 0;
    if (g_side == Side::guest && g_rule.epoch) {
        if (g_rule.modes) Log("[fun] a new link session: everything off until the host's rule");
        g_rule = Rule{};
        NewRule();
    }
}

bool Active(unsigned bit) noexcept { return (g_active.load(std::memory_order_relaxed) & Mask(bit)) != 0; }
const Rule& R() noexcept { return g_rule; }
unsigned Me() noexcept { return roster::Get().me; }
std::uint16_t OwnState() noexcept { return g_own_state; }

bool GetPeer(unsigned p, Peer* out) noexcept {
    if (p >= kMaxPlayers || p == Me() || !out) return false;
    const PeerState& s = g_peer[p];
    if (!s.have) return false;
    *out = Peer{};
    out->f = s.f;
    out->gen = s.gen;
    out->age_ms = g_in.now_ms - s.rx_ms;
    out->fresh = g_rule.epoch != 0 && s.f.epoch == g_rule.epoch && out->age_ms <= FreshMs(g_rule.On(kBitTether));
    if (p == FirstPartner()) {
        out->entity = g_in.partner;
        out->placed = sync::PartnerPosePlace(out->pos, 5000.0);
    } else {
        double age = 0;
        out->entity = extras::Body(p);
        out->placed = extras::Place(p, out->pos, &age) && age < 5000.0;
    }
    out->body = out->entity != nullptr;
    return true;
}

bool PostEvent(EvKind kind, std::uint8_t target, const std::int16_t (&a)[4], std::uint32_t arg) noexcept {
    if (g_rule.modes == 0 || g_rule.epoch == 0 || !g_out.Post(kind, target, a, arg, g_in.now_ms)) return false;
    ++g_n.events_out;
    return true;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        char t[320];
        RuleText(g_rule, t, sizeof(t));
        Log("[fun] status (%s, p%u): rule #%u %s; epoch 0x%08X; active 0x%02X; sent %d; frames out %u (refused %u) in %u (bad %u); events out %u in %u (rested %u)",
            SideName(), Me(), g_rule_no, t, g_rule.epoch, g_active.load(std::memory_order_relaxed), g_sent ? 1 : 0, g_n.tx, g_n.tx_refused, g_n.rx, g_n.rx_bad,
            g_n.events_out, g_n.events_in, g_n.events_rest);
        for (unsigned p = 0; p < kMaxPlayers; ++p) {
            Peer o;
            if (!GetPeer(p, &o)) continue;
            Log("[fun] status p%u: %s, %.0f ms old, state 0x%04X, mass %.1f kg, body %d, place %s (%.1f, %.1f, %.1f)", p, o.fresh ? "fresh" : "not fresh", o.age_ms,
                o.f.state, o.f.mass / 10.0, o.body ? 1 : 0, o.placed ? "known" : "unknown", o.pos[0], o.pos[1], o.pos[2]);
        }
        std::snprintf(msg, cap, "fun (%s): %s; active 0x%02X", SideName(), t, g_active.load(std::memory_order_relaxed));
        return true;
    }
    if (!DevAllowed()) return std::snprintf(msg, cap, "fun %d: hidden runs or dev tools only", op), false;
    if (op == 1) {
        const Mode* const m = v[1] >= 0 && v[1] < kBitCount ? FindByBit(static_cast<unsigned>(v[1])) : nullptr;
        if (!m) return std::snprintf(msg, cap, "fun 1: no mode has bit %.0f (0 to %u)", v[1], kBitCount - 1u), false;
        if (g_side == Side::guest) return std::snprintf(msg, cap, "fun 1: the host decides"), false;
        SetKey(g_want, m->key, v[2] != 0 ? 1 : 0);
        g_solo_test = g_side == Side::none;
        g_used = true;
        std::snprintf(msg, cap, "fun: %s %s", m->id, v[2] != 0 ? "on" : "off");
        return true;
    }
    if (op == 2) {
        const EvKind k = v[1] == 1 ? EvKind::bonk : v[1] == 2 ? EvKind::pain : EvKind::none;
        if (k == EvKind::none) return std::snprintf(msg, cap, "fun 2: kind 1 (bonk) or 2 (pain)"), false;
        const std::uint8_t to = v[2] >= 0 && v[2] < kMaxPlayers ? static_cast<std::uint8_t>(v[2]) : kEveryone;
        const std::int16_t a[4] = {static_cast<std::int16_t>(k == EvKind::bonk ? 100 : 0), 0, 0, 0};  // a bonk toward the east
        const bool ok = PostEvent(k, to, a, k == EvKind::pain ? 500 : 0);                              // 5 % of the bar
        std::snprintf(msg, cap, "fun: event kind %u to %d: %s", static_cast<unsigned>(k), to == kEveryone ? -1 : static_cast<int>(to), ok ? "posted" : "refused (no rule?)");
        return ok;
    }
    if (op == 3) return modes::TestPace(v[1], v[2], msg, cap);
    if (op == 4) {
        const Mode* const m = v[1] >= 0 && v[1] < kBitCount ? FindByBit(static_cast<unsigned>(v[1])) : nullptr;
        if (!m || !m->option_count) return std::snprintf(msg, cap, "fun 4: no mode with an option has bit %.0f", v[1]), false;
        if (g_side == Side::guest) return std::snprintf(msg, cap, "fun 4: the host decides"), false;
        SetKey(g_want, m->options[0].key, static_cast<int>(v[2]));
        std::snprintf(msg, cap, "fun: %s = %d", m->options[0].key, GetKey(g_want, m->options[0].key));
        return true;
    }
    return std::snprintf(msg, cap, "fun: 0 status, 1 <bit> <0|1> a mode off or on, 2 <kind> <target> a test event, 3 <percent> <s> our pace, 4 <bit> <value> the mode's option"), false;
}

}  // namespace st::fun
