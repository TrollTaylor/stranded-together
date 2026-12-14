// Round 42 (M8 G64): the BB state, the game side. See bb_state.hpp; the pure part (the gates, the state and its tiers, the pod
// look, the BBS1 codec, the send rule, the text, the watch and the gate verdict) is bb_rules.hpp, unit-tested in
// tests/bb_rules_tests.cpp.
#include "bb_state.hpp"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "bb_rules.hpp"
#include "dev_tools.hpp"
#include "gear_look.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_gear.hpp"
#include "partner_source.hpp"
#include "pose_wire.hpp"
#include "scene_sync.hpp"

namespace st::bbstate {
namespace {
namespace mem = partner::mem;
namespace B = bbrules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- what the game does (Ghidra, ds.exe; round 42)
// Sam + 0x54C0 is his DSPlayerParamComponent (RTTI 0x144BC89D0, game_actions.cpp kSamParamComponent). The BB update
// 0x1427F54C0 keeps its stress at +0x4334 (the snapshot 0x142728BF0 reads it beside health, blood and stamina), its maximum at
// +0xFB0 (the setter 0x1427E4050: stress = rate * max, clears +0x7F71 0x30), the end-of-update copy +0x4338 and the danger
// flag +0x433C (ratio >= the threshold; the "BB stress" notice 0x7A952C8B / 0x69C5DF7F is posted when it rises), the rising
// bit +0x45DD 0x20 (written each update), at max +0x7F71 0x10. The player system [0x147BE7980]'s update applies
// SetBBPodBlackRequested (export 0x142757E40, +0x203B0) at 0x1426D6426: inventory [Sam + 0x54C8] +0x4C81 |= 8 and param
// +0x7F70 &= ~1. SetBBStressByRate (export 0x1426E7210) stores clamp(rate, 0, 1) at [system] +0x203AC; the update applies it
// through 0x1427E4050 and resets it to -1.
constexpr std::uintptr_t kSamParam = 0x54C0, kSamInv = 0x54C8;
constexpr std::uintptr_t kStress = 0x4334, kMax = 0xFB0, kStressCopy = 0x4338, kDanger = 0x433C, kRising = 0x45DD,
                         kAtMax = 0x7F71, kPodBit = 0x7F70, kAffLevel = 0x783C, kAffPoints = 0x7844, kFlag5D = 0x7850;
constexpr std::uintptr_t kInvPodBlack = 0x4C81, kInvPod = 0x4D48;
constexpr std::uintptr_t kPlayerSystem = 0x147BE7980, kSysRate = 0x203AC, kSysBlack = 0x203B0;
constexpr std::uintptr_t kSetRate = 0x1426E7210;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kReadSites[] = {
    {0x142728CD2, "49 8B 8E C0 54 00 00 8B 91 34 43 00 00", "the snapshot: [Sam + 0x54C0] +0x4334 (the stress)"},
    {0x1427E4050, "C5 F2 59 81 B0 0F 00 00 80 A1 71 7F 00 00 CF C5 FA 11 81 34 43 00 00 C3", "the stress setter: rate * [+0xFB0] -> +0x4334"},
    {0x1427F7DAA, "C4 41 7A 11 86 38 43 00 00 C5 78 28 84 24 50 01 00 00 0F 93 C0 41 88 86 3C 43 00 00", "the BB update: +0x4338, the danger flag +0x433C"},
    {0x1427F729E, "41 0F B6 86 DD 45 00 00 24 DF 0A C8", "the BB update: the rising bit +0x45DD 0x20"},
    {0x1427F72C0, "41 88 8E DD 45 00 00", "the BB update: +0x45DD stored"},
    {0x1427F761B, "41 80 8E 71 7F 00 00 10", "the BB update: at max +0x7F71 0x10"},
    {0x1426D6426, "48 8B 87 C8 54 00 00 80 88 81 4C 00 00 08 48 8B 87 C0 54 00 00 80 A0 70 7F 00 00 FE", "the pod black: inventory +0x4C81 0x08"},
};
constexpr const char* kSetRateSig =
    "48 8B 05 ?? ?? ?? ?? C5 F8 28 D0 48 85 C0 74 1E C5 F0 57 C9 C5 F8 2F C8 77 0C C5 FA 10 05 ?? ?? ?? ?? C5 FA 5D CA C5 FA 11 88 "
    "AC 03 02 00 C3";
// clang-format on

// ---------------------------------------------------------------- state
bool g_on = false;
int g_role = 0;
const char* g_off_why = nullptr;
bool g_checked = false, g_read_ok = false, g_set_ok = false;
bool g_send_light = false;  // op 4: this game's real pod light instead of the tier's
double g_next = 0;

// own
B::State g_own;
bool g_own_have = false;
B::Light g_own_light;
B::Sender g_sender;
std::uint32_t g_seq = 0;
unsigned g_sent = 0, g_unsent = 0, g_no_peer = 0, g_read_fail = 0;
bool g_no_peer_told = false, g_read_fail_told = false;
std::uintptr_t g_param_ok = 0;  // the component whose RTTI checked out

// partner
B::Msg g_partner;
bool g_partner_have = false;
double g_partner_ms = 0;
std::uint32_t g_gen = 0;
bool g_gen_set = false;
unsigned g_rx = 0, g_rx_bad = 0, g_rx_old = 0;
bool g_stale_told = false;

// the pod look
std::uintptr_t g_look_pod = 0;
B::Light g_look_applied;
bool g_look_have = false;
double g_look_retry = 0;
unsigned g_looks = 0, g_look_fail = 0;
bool g_no_pod_told = false;

// the watch
struct WatchRun {
    bool on = false;
    int leg = 0;
    double until = 0, next = 0, start = 0;
    B::Watch w;
};
WatchRun g_watch;
B::Watch g_legs[3];
bool g_leg_have[3] = {};

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

void Check() {
    if (g_checked) return;
    g_checked = true;
    int ok = 0;
    for (const Site& s : kReadSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[bb] byte check FAILED: %s at 0x%llX: the BB state is not read", s.name, static_cast<unsigned long long>(s.va));
    }
    g_read_ok = ok == static_cast<int>(sizeof(kReadSites) / sizeof(kReadSites[0]));
    g_set_ok = mem::CodeMatches(A(kSetRate), kSetRateSig) && mem::RipTarget(A(kSetRate), 3, 7) == A(kPlayerSystem);
    Log("[bb] %s: byte checks: the BB reads %s (%d of %zu), the stress set (debug) %s", RoleName(), g_read_ok ? "ok" : "FAILED", ok,
        sizeof(kReadSites) / sizeof(kReadSites[0]), g_set_ok ? "ok" : "FAILED");
}

std::uintptr_t Param(std::uintptr_t sam) {
    const std::uintptr_t p = mem::Q(sam + kSamParam);
    if (!p) return 0;
    if (p == g_param_ok) return p;
    if (!mem::DerivesFrom(mem::RttiOf(p), "DSPlayerParamComponent")) return 0;
    g_param_ok = p;
    return p;
}
bool IsEntity(std::uintptr_t e) { return e && mem::DerivesFrom(mem::RttiOf(e), "Entity"); }
std::uintptr_t PodEntity(std::uintptr_t inv) {
    const std::uintptr_t v = mem::Q(inv + kInvPod);
    if (!v) return 0;
    std::uintptr_t e = IsEntity(v - 0x20) ? v - 0x20 : IsEntity(v) ? v : 0;
    if (e && !partner::FindComponentByName(reinterpret_cast<game::Entity*>(e), "DSBBPodComponent")) e = 0;
    return e;
}

// The real pod's own light (read only; op 4 sends it): the first colour entry with 3 values, the largest intensity.
bool PodLight(std::uintptr_t pod, B::Light* out) {
    *out = B::Light{};
    if (!pod) return false;
    wire::GearShaderVar v[8];
    const unsigned nc = look::ReadVars(pod, B::kHashColour, v, 8);
    bool have_c = false;
    for (unsigned i = 0; i < nc && !have_c; ++i)
        if (v[i].count >= 3) out->rgb[0] = v[i].v[0], out->rgb[1] = v[i].v[1], out->rgb[2] = v[i].v[2], have_c = true;
    const unsigned ni = look::ReadVars(pod, B::kHashIntensity, v, 8);
    bool have_i = false;
    for (unsigned i = 0; i < ni; ++i)
        if (!have_i || v[i].v[0] > out->intensity) out->intensity = v[i].v[0], have_i = true;
    out->on = have_c && have_i;
    if (!B::LightOk(*out)) *out = B::Light{};
    return out->on;
}

bool ReadOwn(game::Entity* local, B::Raw* r, std::uintptr_t* pod_out) {
    *r = B::Raw{};
    if (pod_out) *pod_out = 0;
    if (!local || !g_read_ok) return false;
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const std::uintptr_t inv = mem::Q(sam + kSamInv);
    if (inv) {
        const std::uintptr_t pod = PodEntity(inv);
        std::uint8_t black = 0;
        r->pod = pod != 0;
        r->pod_black = pod && mem::Rd(inv + kInvPodBlack, black) && (black & 8) != 0;
        if (pod_out) *pod_out = pod;
    }
    const std::uintptr_t p = Param(sam);
    if (!p) return false;
    float s = 0, m = 0;
    std::uint8_t d = 0, mx = 0, ri = 0;
    if (!mem::Rd(p + kStress, s) || !mem::Rd(p + kMax, m) || !mem::Rd(p + kDanger, d) || !mem::Rd(p + kAtMax, mx) ||
        !mem::Rd(p + kRising, ri))
        return false;
    r->ok = true, r->stress = s, r->max = m;
    r->danger = d == 1, r->at_max = (mx & 0x10) != 0, r->rising = (ri & 0x20) != 0;
    return true;
}

// ---------------------------------------------------------------- sending
void SendTick(double now, game::Entity* local) {
    B::Raw r;
    std::uintptr_t pod = 0;
    const bool ok = ReadOwn(local, &r, &pod);
    if (!ok && local && g_read_ok) {
        ++g_read_fail;
        if (!g_read_fail_told) g_read_fail_told = true, Log("[bb] %s: own BB not read (the param component does not check out)", RoleName());
    }
    const B::State s = B::StateOf(r, g_own_have ? g_own.tier : B::Tier::calm);
    B::Light l;
    if (g_send_light) PodLight(pod, &l);
    if (!g_own_have || s.tier != g_own.tier || (s.flags & ~B::kFRising) != (g_own.flags & ~B::kFRising)) {
        char t[128];
        B::Describe(s, t, sizeof(t));
        Log("[bb] %s: own BB: %s", RoleName(), t);
    }
    g_own = s, g_own_have = true, g_own_light = l;
    if (!local) return;
    if (!B::ShouldSend(g_sender, s, l, now)) return;
    if (!scene::PeerTakesBb()) {
        ++g_no_peer;
        if (!g_no_peer_told && scene::PeerHelloKnown()) {
            g_no_peer_told = true;
            Log("[bb] %s: the partner does not take BBS1 (no kCapBb: an older build or its bb_state=0): not sent", RoleName());
        }
        return;
    }
    B::Msg m;
    m.seq = ++g_seq, m.s = s, m.light = l;
    std::uint8_t b[B::kSize];
    const std::size_t n = B::Encode(m, b, sizeof(b));
    if (!n || !link::SendCombat(b, n)) {
        ++g_unsent;
        return;
    }
    ++g_sent;
    B::Sent(g_sender, s, l, now);
}

// ---------------------------------------------------------------- the partner's pod look
void LookTick(double now) {
    if (!g_partner_have) return;
    if (now - g_partner_ms > B::kStaleMs) {
        if (!g_stale_told) g_stale_told = true, Log("[bb] %s: the partner's BB state is stale (no BBS1 for 15 s): its pod keeps the last look", RoleName());
        return;
    }
    const B::Light want = B::PodLook(g_partner.s, g_partner.light);
    if (!want.on) return;
    const std::uintptr_t pod = gear::PartnerPodProp();
    if (!pod) {
        if (!g_no_pod_told) g_no_pod_told = true, Log("[bb] %s: no partner pod prop to show the partner's BB on (yet)", RoleName());
        g_look_pod = 0;
        return;
    }
    g_no_pod_told = false;
    if (pod == g_look_pod && g_look_have && B::SameLight(want, g_look_applied)) return;
    if (now < g_look_retry) return;
    wire::GearShaderVar v[2];
    v[0].hash = B::kHashColour, v[0].part = wire::kLookAllParts, v[0].count = 3;
    v[0].v[0] = want.rgb[0], v[0].v[1] = want.rgb[1], v[0].v[2] = want.rgb[2];
    v[1].hash = B::kHashIntensity, v[1].part = wire::kLookAllParts, v[1].count = 1, v[1].v[0] = want.intensity;
    char why[160] = {};
    const look::ApplyResult res = look::SetVehicleVars(pod, v, 2, why, sizeof(why));
    wire::GearShaderVar rc[4], ri[4];
    const unsigned nc = look::ReadVars(pod, B::kHashColour, rc, 4), ni = look::ReadVars(pod, B::kHashIntensity, ri, 4);
    const bool back = nc >= 1 && ni >= 1 && rc[0].count >= 3 && std::fabs(rc[0].v[0] - want.rgb[0]) < 0.01f &&
                      std::fabs(rc[0].v[1] - want.rgb[1]) < 0.01f && std::fabs(rc[0].v[2] - want.rgb[2]) < 0.01f &&
                      std::fabs(ri[0].v[0] - want.intensity) < 0.01f;
    const char* rn = res == look::ApplyResult::done ? "applied" : res == look::ApplyResult::partial ? "partly applied" : res == look::ApplyResult::off ? "NOT applied (gear looks off)" : "NOT applied";
    Log("[bb] %s: partner pod look: %s: %s (colour %.2f %.2f %.2f, intensity %.2f) on prop 0x%llX%s%s; read back %s (%u colour, %u intensity entries)",
        RoleName(), B::TierName(g_partner.s.tier), rn, want.rgb[0], want.rgb[1], want.rgb[2], want.intensity, static_cast<unsigned long long>(pod),
        why[0] ? ": " : "", why, back ? "yes" : "NO", nc, ni);
    if (res == look::ApplyResult::done || res == look::ApplyResult::partial) {
        ++g_looks;
        g_look_pod = pod, g_look_applied = want, g_look_have = true;
    } else {
        ++g_look_fail;
        g_look_retry = now + 5000;
    }
}

void OnMsg(const B::Msg& m, double now) {
    if (!B::Newer(m.seq, g_partner.seq, g_partner_have)) {
        ++g_rx_old;
        return;
    }
    ++g_rx;
    const bool changed = !g_partner_have || m.s.tier != g_partner.s.tier ||
                         (m.s.flags & ~B::kFRising) != (g_partner.s.flags & ~B::kFRising) || g_stale_told;
    g_partner = m, g_partner_have = true, g_partner_ms = now, g_stale_told = false;
    if (changed) {
        char t[128];
        B::Describe(m.s, t, sizeof(t));
        Log("[bb] %s: partner BB: %s%s", RoleName(), t, m.light.on ? " (its own pod light)" : "");
    }
}

// ---------------------------------------------------------------- the watch
void WatchTick(double now) {
    if (!g_watch.on || now < g_watch.next) return;
    g_watch.next = now + 1000;
    g_watch.w.Add(g_own.pct, g_own.flags);
    char t[128];
    B::Describe(g_own, t, sizeof(t));
    Log("[bb] watch %s %.0f s: %s", g_watch.leg == 1 ? "control" : g_watch.leg == 2 ? "mirror" : "-", (now - g_watch.start) / 1000.0, t);
    if (now < g_watch.until) return;
    g_watch.on = false;
    const B::Watch& w = g_watch.w;
    Log("[bb] watch %s done: %u samples: stress first %.0f, min %.0f, max %.0f, last %.0f %%, rise %.0f; danger %u, rising %u samples",
        g_watch.leg == 1 ? "control" : g_watch.leg == 2 ? "mirror" : "-", w.n, w.first, w.min, w.max, w.last, w.Rise(), w.danger_n, w.rising_n);
    if (g_watch.leg == 1 || g_watch.leg == 2) g_legs[g_watch.leg] = w, g_leg_have[g_watch.leg] = true;
}

}  // namespace

// Round 50 (r14, guest_state.cpp): her own BB as last read (4 Hz), and her stress put back through the game's SetBBStressByRate.
bool OwnStress(int* pct, bool* working) noexcept {
    if (!g_own_have) return false;
    if (working) *working = (g_own.flags & B::kFWorking) != 0;
    if (pct) *pct = g_own.pct == B::kPctUnknown ? -1 : static_cast<int>(g_own.pct);
    return true;
}
bool RestoreStress(float rate) noexcept {
    if (g_role != 2 || !automation::SavesRedirected() || !(rate >= 0.0f && rate <= 1.0f)) return false;
    Check();
    if (!g_set_ok) return false;
    bool ok = true;
    __try {
        reinterpret_cast<void (*)(float)>(A(kSetRate))(rate);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

namespace {
bool DevSet(double pct, char* msg, std::size_t cap) {
    const char* no = B::DevSetGate(g_role, dev::Enabled(), dev::RealSaveRefusal() == nullptr);
    if (no) {
        Log("[bb] %s: dev: stress set refused: %s", RoleName(), no);
        return std::snprintf(msg, cap, "bb_state 3: %s", no), false;
    }
    Check();
    if (!g_set_ok) return std::snprintf(msg, cap, "bb_state 3: SetBBStressByRate's byte check failed"), false;
    if (!(pct >= 0 && pct <= 100)) return std::snprintf(msg, cap, "bb_state 3: give a percentage 0..100"), false;
    const float rate = static_cast<float>(pct / 100.0);
    bool ok = true;
    __try {
        reinterpret_cast<void (*)(float)>(A(kSetRate))(rate);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    Log("[bb] %s: dev: stress set to %.0f %% through SetBBStressByRate(%.2f)%s", RoleName(), pct, rate,
        ok ? " (the game applies it on its next player update)" : ": FAULTED");
    std::snprintf(msg, cap, "bb_state 3: %s", ok ? "set" : "FAULTED");
    return ok;
}

void Probe(game::Entity* local) {
    Check();
    const std::uintptr_t sam = reinterpret_cast<std::uintptr_t>(local);
    const std::uintptr_t p = sam ? mem::Q(sam + kSamParam) : 0;
    const char* pn = p ? mem::RttiName(mem::RttiOf(p)) : nullptr;
    float s = -1, m = -1, sc = -1;
    std::uint8_t d = 0, mx = 0, ri = 0, pb = 0, f5[3] = {};
    std::int32_t lvl = -1, pts = -1;
    if (p) {
        mem::Rd(p + kStress, s), mem::Rd(p + kMax, m), mem::Rd(p + kStressCopy, sc), mem::Rd(p + kDanger, d), mem::Rd(p + kAtMax, mx);
        mem::Rd(p + kRising, ri), mem::Rd(p + kPodBit, pb), mem::Read(p + kFlag5D, f5, 3), mem::Rd(p + kAffLevel, lvl), mem::Rd(p + kAffPoints, pts);
    }
    Log("[bb] probe: reads %s; Sam 0x%llX param 0x%llX (%s): stress %.3f / max %.3f (copy %.3f), danger %u, +0x7F71 0x%02X (at max %u), "
        "+0x45DD 0x%02X (rising %u), +0x7F70 0x%02X (bit 0 %u), flags 5D/5E/5F %u %u %u, affection level %d points %d",
        g_read_ok ? "ok" : "FAILED", static_cast<unsigned long long>(sam), static_cast<unsigned long long>(p), pn ? pn : "?", s, m, sc, d, mx,
        (mx & 0x10) ? 1u : 0u, ri, (ri & 0x20) ? 1u : 0u, pb, pb & 1u, f5[0], f5[1], f5[2], lvl, pts);
    const std::uintptr_t inv = sam ? mem::Q(sam + kSamInv) : 0;
    const std::uintptr_t pod = inv ? PodEntity(inv) : 0;
    std::uint8_t black = 0;
    if (inv) mem::Rd(inv + kInvPodBlack, black);
    const std::uintptr_t sys = mem::Q(A(kPlayerSystem));
    float rate = 0;
    std::uint8_t bl = 0;
    if (sys) mem::Rd(sys + kSysRate, rate), mem::Rd(sys + kSysBlack, bl);
    Log("[bb] probe: inventory 0x%llX: +0x4C81 0x%02X (pod black %u), pod entity 0x%llX (DSBBPodComponent %s); system 0x%llX: rate %.3f, "
        "black request %u",
        static_cast<unsigned long long>(inv), black, (black & 8) ? 1u : 0u, static_cast<unsigned long long>(pod), pod ? "yes" : "no",
        static_cast<unsigned long long>(sys), rate, bl);
    B::Light l;
    PodLight(pod, &l);
    Log("[bb] probe: own pod light %s (colour %.2f %.2f %.2f, intensity %.2f)", l.on ? "read" : "none", l.rgb[0], l.rgb[1], l.rgb[2], l.intensity);
    if (pod) look::Dump("bb-own-pod", pod, 0);
    const std::uintptr_t prop = gear::PartnerPodProp();
    Log("[bb] probe: partner pod prop 0x%llX", static_cast<unsigned long long>(prop));
    if (prop) look::Dump("bb-partner-pod", prop, 0);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_off_why = B::Gate(g_role, cfg.bb_state);
    g_on = g_off_why == nullptr;
    if (g_role == 0) return;
    if (g_on) Log("[bb] %s: BB state on: this game's BB goes to the partner (BBS1), the partner's shows only on its pod", RoleName());
    else Log("[bb] %s: BB state off: %s", RoleName(), g_off_why);
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_on) return;
    std::uint8_t b[link::kBbMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopBb(b, sizeof(b), n, gen)) {
        if (!g_gen_set || gen != g_gen) {
            g_gen = gen, g_gen_set = true;
            g_partner_have = false;  // a new link session: its seq starts again
            g_sender = B::Sender{};  // and ours goes out at once
        }
        B::Msg m;
        if (!B::Decode(b, n, m)) {
            ++g_rx_bad;
            Log("[bb] %s: rx: a bad BBS1 (%zu B) dropped", RoleName(), n);
            continue;
        }
        OnMsg(m, now_ms);
    }
    if (now_ms < g_next) return;
    g_next = now_ms + B::kStepMs;
    Check();
    SendTick(now_ms, local);
    LookTick(now_ms);
    WatchTick(now_ms);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    game::Entity* local = nullptr;
    game::TryGetLocalPlayer(&local);
    if (op == 1) {
        Probe(local);
        return std::snprintf(msg, cap, "bb_state 1: the probe is in the log"), true;
    }
    if (op == 2) {
        if (!g_on) return std::snprintf(msg, cap, "bb_state 2: %s", g_off_why ? g_off_why : "off"), false;
        const double secs = v[1] > 0 ? v[1] : 20.0;
        const int leg = static_cast<int>(v[2]);
        g_watch = WatchRun{};
        g_watch.on = true, g_watch.leg = leg >= 1 && leg <= 2 ? leg : 0, g_watch.start = g_next, g_watch.next = g_next;
        g_watch.until = g_next + secs * 1000.0;
        Log("[bb] watch %s: %.0f s of this game's BB, one line a second", g_watch.leg == 1 ? "control" : g_watch.leg == 2 ? "mirror" : "-", secs);
        return std::snprintf(msg, cap, "bb_state 2: watching %.0f s", secs), true;
    }
    if (op == 3) return DevSet(v[1], msg, cap);
    if (op == 4) {
        g_send_light = v[1] != 0;
        g_sender = B::Sender{};
        Log("[bb] %s: send %s", RoleName(), g_send_light ? "this game's real pod light (when its pod carries one)" : "the tier only (the partner's default light)");
        return std::snprintf(msg, cap, "bb_state 4: %s", g_send_light ? "own pod light" : "tier only"), true;
    }
    if (op == 5) {
        const B::Verdict vd = B::GateVerdict(v[1] != 0 && g_leg_have[2], g_legs[1], g_legs[2]);
        Log("[bb] gate verdict: control rise %.0f (%u samples, danger %u, rising %u), mirror rise %.0f (%u samples, danger %u, rising %u): %s",
            g_legs[1].Rise(), g_legs[1].n, g_legs[1].danger_n, g_legs[1].rising_n, g_legs[2].Rise(), g_legs[2].n, g_legs[2].danger_n,
            g_legs[2].rising_n, B::VerdictName(vd));
        return std::snprintf(msg, cap, "bb_state 5: %s", B::VerdictName(vd)), true;
    }
    char t[128], pt[128];
    B::Describe(g_own, t, sizeof(t));
    B::Describe(g_partner.s, pt, sizeof(pt));
    std::uint64_t rx = 0, dropped = 0;
    link::BbCounts(&rx, &dropped);
    Log("[bb] %s: status: bb_state %s; reads %s; own %s; partner takes BBS1 %s; sent %u (not sent %u, no partner %u); partner %s%s; "
        "rx %u (bad %u, old %u, link %llu / dropped %llu); pod looks %u (failed %u), prop 0x%llX",
        RoleName(), g_on ? "on" : g_off_why ? g_off_why : "off", g_read_ok ? "ok" : g_checked ? "FAILED" : "not checked yet", t,
        scene::PeerTakesBb() ? "yes" : "no", g_sent, g_unsent, g_no_peer, g_partner_have ? pt : "none", g_stale_told ? " (stale)" : "",
        g_rx, g_rx_bad, g_rx_old, static_cast<unsigned long long>(rx), static_cast<unsigned long long>(dropped), g_looks, g_look_fail,
        static_cast<unsigned long long>(gear::PartnerPodProp()));
    return std::snprintf(msg, cap, "bb_state: own %s; partner %s", t, g_partner_have ? pt : "none"), true;
}

}  // namespace st::bbstate
