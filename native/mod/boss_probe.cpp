// Round 34 P0a: the boss probe. See boss_probe.hpp and docs/enemy-sync.md "Round 34 probes".
#include "boss_probe.hpp"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "boss_puppet_rules.hpp"
#include "boss_sync.hpp"
#include "enemy_census.hpp"
#include "game_actions.hpp"
#include "log.hpp"
#include "partner_source.hpp"

#pragma intrinsic(_ReturnAddress)

namespace st::bossprobe {
namespace {

namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the two functions (design round 34 A, Ghidra :8089)
// FUN_14298C710(DI, class, mode) -> float: the damage amount (attackRes +0x90 bit 8: DI+0x78 * DI+0x48, else the resource's).
// FUN_14298C3D0(DI) -> float: the stun amount (bit 8: P+0x70). Both read P = FUN_14294DD50(DI) = [[DI+0x28]+0x18] - 0x20 + 0x120.
constexpr std::uintptr_t kAmount = 0x14298C710, kStun = 0x14298C3D0;
constexpr const char* kAmountSig = "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 50 41 8B E8 44 8B F2";
constexpr const char* kStunSig = "40 53 48 83 EC 40 E8 75 19 FC FF 48 8B 58 18 48 85 DB 74 18 8B 8B 90 00 00 00 48 0F BA E1 08 73";

// The known consumers' return addresses after their FUN_14298C710 / FUN_14298C3D0 call (call + 5; design round 34 A; the stun
// ones checked in ds.exe: E8 rel32 to 0x14298C3D0 at ret - 5).
struct Known {
    std::uintptr_t ret;
    const char* name;
};
constexpr Known kKnownAmount[] = {
    {0x142FC8570, "cliff"},          {0x142A68F40, "catcher base"}, {0x1429F10F4, "catcher desc"}, {0x1429FA669, "titan"},
    {0x1429FA686, "titan"},          {0x142AF8AB8, "mule"},         {0x142B7CD28, "warrior"},
};
constexpr Known kKnownStun[] = {
    {0x142FC8588, "cliff"}, {0x142AF8AA6, "mule"}, {0x142B7CD14, "warrior"},
};

constexpr int kSites = 64;
struct Slot {
    std::atomic<std::uintptr_t> ret{0};  // the call site (runtime address); 0 = free
    std::atomic<std::uint32_t> calls{0};  // in this 10 s window
    std::atomic<std::int64_t> sum_milli{0};
};
enum Fn : int { kFnAmount = 0, kFnStun = 1 };
Slot g_slots[2][kSites];
std::atomic<std::uint32_t> g_overflow[2] = {};
std::atomic<bool> g_on{false};
std::atomic<std::uint32_t> g_faults{0};
// Round 35 puppet probe 1 (boss_probe_zero_amount, docs/enemy-sync.md section 33): a Higgs round's amount on our Sam returns 0
std::atomic<bool> g_zero_on{false};
std::atomic<std::uint32_t> g_zero_n{0}, g_zero_window{0}, g_zero_logged{0};

using AmountFn = float (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);
using StunFn = float (*)(std::uintptr_t);  // DI only (Ghidra: rdx is never read)
AmountFn o_amount = nullptr;
StunFn o_stun = nullptr;

const char* FnName(int fn) { return fn == kFnAmount ? "amount" : "stun"; }
unsigned long long Va(std::uintptr_t a) { return static_cast<unsigned long long>(a && mem::InImage(a) ? a - mem::Base() + kImage : a); }
const char* KnownName(int fn, std::uintptr_t ret) {
    if (!ret || !mem::InImage(ret)) return nullptr;
    const std::uintptr_t va = ret - mem::Base() + kImage;
    if (fn == kFnAmount) {
        for (const Known& k : kKnownAmount)
            if (k.ret == va) return k.name;
    } else {
        for (const Known& k : kKnownStun)
            if (k.ret == va) return k.name;
    }
    return nullptr;
}

// First sight of a site: the DamageInfo's attack (P+0x0C) and its resource's flag bit 8 (P+0x18 -> +0x90), read without a fault.
void LogNewSite(int fn, std::uintptr_t ret, std::uintptr_t di, int cls, int mode, float result) noexcept {
    std::uint16_t attack = 0;
    int bit8 = -1;
    const std::uintptr_t holder = di ? mem::Q(di + 0x28) : 0;
    const std::uintptr_t cref = holder ? mem::Q(holder + 0x18) : 0;
    if (cref > 0x20) {
        const std::uintptr_t p = cref - 0x20 + 0x120;
        mem::Rd(p + 0x0C, attack);
        const std::uintptr_t res = mem::Q(p + 0x18);
        std::uint32_t f = 0;
        if (res && mem::Rd(res + 0x90, f)) bit8 = static_cast<int>((f >> 8) & 1u);
    }
    const char* known = KnownName(fn, ret);
    LogLater("[boss] %s site 0x%llX (ret), attack 0x%X, class %d mode %d, result %.2f, bit8 %d%s%s%s", FnName(fn), Va(ret),
             static_cast<unsigned>(attack), cls, mode, std::isfinite(result) ? static_cast<double>(result) : -1.0, bit8, known ? " (" : "",
             known ? known : "", known ? ")" : "");
}

// The hooks' own work (atomics; the first sight of a site reads and formats once).
void Note(int fn, std::uintptr_t ret, std::uintptr_t di, int cls, int mode, float result) noexcept {
    Slot* slots = g_slots[fn];
    for (int i = 0; i < kSites; ++i) {
        Slot& s = slots[i];
        std::uintptr_t r = s.ret.load(std::memory_order_acquire);
        if (r == 0) {
            std::uintptr_t want = 0;
            if (s.ret.compare_exchange_strong(want, ret, std::memory_order_acq_rel)) {
                LogNewSite(fn, ret, di, cls, mode, result);
                r = ret;
            } else {
                r = want;
            }
        }
        if (r != ret) continue;
        s.calls.fetch_add(1, std::memory_order_relaxed);
        if (std::isfinite(result) && std::fabs(result) < 1e9f)
            s.sum_milli.fetch_add(static_cast<std::int64_t>(std::llround(static_cast<double>(result) * 1000.0)), std::memory_order_relaxed);
        return;
    }
    g_overflow[fn].fetch_add(1, std::memory_order_relaxed);
}
int NoteGuarded(int fn, std::uintptr_t ret, std::uintptr_t di, int cls, int mode, float result) noexcept {
    __try {
        Note(fn, ret, di, cls, mode, result);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
void DetourFault(const char* where) noexcept {
    if (g_faults.fetch_add(1, std::memory_order_relaxed) == 0) {
        g_on.store(false);
        LogLater("[boss] probe FAULT in %s: the probe stopped (the detours pass through)", where);
        // the zero amount stops with the probe: its 10 s count (Summaries) stops too
        if (g_zero_on.exchange(false)) LogLater("[boss] zero amount FAULT: stopped with the probe (the amount passes through)");
    }
}

// Round 35 puppet probe 1: the zero amount's test (hidden runs only, solo or host; bpup::ZeroAmountFor). Only the call
// from Sam's damage receiver (the return 0x14271C0A1 [V c3]) is looked at. The DamageInfo's context as LogNewSite reads it: cref =
// [[DI+0x28]+0x18], ctx = cref - 0x20, P = ctx + 0x120: the attack P+0x0C [V], the attacker's actor id P+0x20 (enemy_phit's
// FillQuery [V for melee queries; U for a round]), the attacker's entity + 0x20 at ctx+0x68 (sam_damage.hpp [V for melee; U for a
// round]). Read without a fault (ReadProcessMemory); boss_sync's census through its lock-free accessors. True: return 0.
bool ZeroThis(std::uintptr_t ret, std::uintptr_t di, float result) noexcept {
    if (!ret || !mem::InImage(ret) || !bpup::IsSamReceiverSite(ret, mem::Base())) return false;
    std::uint16_t attack = 0;
    std::uint32_t attacker = 0x1FFFFF;
    std::uintptr_t att_e = 0;
    const std::uintptr_t holder = di ? mem::Q(di + 0x28) : 0;
    const std::uintptr_t cref = holder ? mem::Q(holder + 0x18) : 0;
    if (cref > 0x20) {
        const std::uintptr_t ctx = cref - 0x20, p = ctx + 0x120;
        mem::Rd(p + 0x0C, attack);
        mem::Rd(p + 0x20, attacker);
        const std::uintptr_t r68 = mem::Q(ctx + 0x68);
        att_e = r68 > 0x20 ? r68 - 0x20 : 0;
    }
    std::uint32_t eid = 0;
    int ecls = 0;
    const bool his = bosssync::BossOfActor(attacker, 2) || (att_e && bosssync::BossOfEntity(att_e, &eid, &ecls) && ecls == 2);
    const bpup::Zero z = bpup::ZeroAmountFor(true, true, his, attack, bosssync::AnyBoss(2, nullptr, nullptr));
    if (z == bpup::Zero::no) return false;
    g_zero_n.fetch_add(1, std::memory_order_relaxed);
    g_zero_window.fetch_add(1, std::memory_order_relaxed);
    if (g_zero_logged.fetch_add(1, std::memory_order_relaxed) < bpup::kZeroLines)
        LogLater("[boss] zero amount: attack 0x%X %.2f -> 0 (by %s; attacker id %05X entity %p)", static_cast<unsigned>(attack),
                 std::isfinite(result) ? static_cast<double>(result) : -1.0, bpup::ZeroName(z), attacker & 0x1FFFFFu, reinterpret_cast<void*>(att_e));
    return true;
}
int ZeroGuarded(std::uintptr_t ret, std::uintptr_t di, float result) noexcept {
    __try {
        return ZeroThis(ret, di, result) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

float H_Amount(std::uintptr_t di, std::uintptr_t cls, std::uintptr_t mode) {
    const float r = o_amount(di, cls, mode);
    const std::uintptr_t ret = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (g_on.load(std::memory_order_relaxed)) {
        if (NoteGuarded(kFnAmount, ret, di, static_cast<int>(static_cast<std::uint32_t>(cls)), static_cast<int>(static_cast<std::uint32_t>(mode)), r) < 0)
            DetourFault("the amount detour");
    }
    if (g_zero_on.load(std::memory_order_relaxed)) {
        const int z = ZeroGuarded(ret, di, r);
        if (z > 0) return 0.0f;
        if (z < 0 && g_zero_on.exchange(false)) LogLater("[boss] zero amount FAULT: the zero amount stopped (the amount passes through)");
    }
    return r;
}
float H_Stun(std::uintptr_t di) {
    const float r = o_stun(di);
    if (g_on.load(std::memory_order_relaxed)) {
        const std::uintptr_t ret = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
        if (NoteGuarded(kFnStun, ret, di, -1, -1, r) < 0) DetourFault("the stun detour");
    }
    return r;
}

bool Hook(std::uintptr_t va, void* detour, void** orig, const char* what) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s == MH_OK) return true;
    MH_RemoveHook(target);
    *orig = nullptr;
    Log("[boss] the %s detour not hooked (%s)", what, MH_StatusToString(s));
    return false;
}

// ---------------------------------------------------------------- the game thread
bool g_installed = false, g_amount_in = false, g_stun_in = false;
double g_next_sum_ms = 0, g_next_vitals_ms = 0, g_next_gs_ms = 0;
bool g_gs_known = false, g_vitals_off_logged = false, g_fault_logged = false;
std::uint64_t g_gs_last = 0;
std::uint32_t g_overflow_logged[2] = {};
int g_boss_seen = 0;  // bosses in the last vitals scan

void Summaries() {
    for (int fn = 0; fn < 2; ++fn) {
        for (Slot& s : g_slots[fn]) {
            const std::uintptr_t ret = s.ret.load(std::memory_order_acquire);
            if (!ret) break;  // slots fill in order
            const std::uint32_t n = s.calls.exchange(0, std::memory_order_relaxed);
            const std::int64_t sum = s.sum_milli.exchange(0, std::memory_order_relaxed);
            if (!n) continue;
            const char* known = KnownName(fn, ret);
            Log("[boss] %s site 0x%llX: %u calls, sum %.1f%s%s%s", FnName(fn), Va(ret), n, static_cast<double>(sum) / 1000.0, known ? " (" : "",
                known ? known : "", known ? ")" : "");
        }
        const std::uint32_t over = g_overflow[fn].load(std::memory_order_relaxed);
        if (over != g_overflow_logged[fn]) {
            g_overflow_logged[fn] = over;
            Log("[boss] %s sites: the table is full (%d sites): %u calls from other sites not counted so far", FnName(fn), kSites, over);
        }
    }
    const std::uint32_t z = g_zero_window.exchange(0, std::memory_order_relaxed);
    if (z)
        Log("[boss] zero amount: %u amounts on our Sam zeroed in 10 s (%u since the start; a Higgs attacker, or attack 0x%X with a Higgs in the "
            "census)",
            z, g_zero_n.load(std::memory_order_relaxed), static_cast<unsigned>(bpup::kHiggsRoundAttack));
}

void Vitals(game::Entity* local) {
    game::WorldTransform wt{};
    if (!local || !game::TryGetTransform(local, &wt)) return;
    const double at[3] = {wt.pos.x, wt.pos.y, wt.pos.z};
    enemy::BossVital v[16];
    const int n = enemy::BossScan(at, 300.0, v, 16);
    if (n < 0) {
        if (!g_vitals_off_logged) g_vitals_off_logged = true, Log("[boss] vitals off: the enemy census is off (its byte checks)");
        return;
    }
    if (n != g_boss_seen) Log("[boss] vitals: %d boss-class entries within 300 m (was %d)", n, g_boss_seen);
    g_boss_seen = n;
    for (int i = 0; i < n; ++i) Log("[boss] vitals %s actor %05X: %s, %.1f m", v[i].cls, v[i].actor, v[i].text, v[i].dist);
}

void GameStateBits() {
    std::uint64_t cur = 0, req = 0;
    if (!game::ReadGameState(&cur, &req)) return;
    constexpr int kBits[] = {15, 16, 32, 34, 42};
    constexpr const char* kNames[] = {"BossBattle", "BeatBoss", "WW1", "HiggsFight", "bit42"};
    std::uint64_t mask = 0;
    for (int b : kBits) mask |= 1ull << b;
    const std::uint64_t now = (cur | req) & mask;
    if (g_gs_known && now == g_gs_last) return;
    g_gs_known = true;
    g_gs_last = now;
    char text[200] = {};
    std::size_t len = 0;
    for (int i = 0; i < 5; ++i) {
        const int b = kBits[i];
        const int w = std::snprintf(text + len, sizeof(text) - len, "%s%s %d%s", i ? ", " : "", kNames[i], ((cur | req) >> b) & 1 ? 1 : 0,
                                    ((req >> b) & 1) && !((cur >> b) & 1) ? " (requested)" : "");
        if (w > 0) len += static_cast<std::size_t>(w) < sizeof(text) - len ? static_cast<std::size_t>(w) : 0;
    }
    Log("[boss] gs bits now %s", text);
}

void TickBody(double now, game::Entity* local) {
    LogFlushLater();  // the hooks' first-sight lines (worker threads only format them)
    if (g_faults.load(std::memory_order_relaxed)) {
        if (!g_fault_logged) g_fault_logged = true, Log("[boss] probe stopped after a fault: no more summaries, vitals or bits");
        return;
    }
    if (now >= g_next_sum_ms) {
        if (g_next_sum_ms > 0) {
            Summaries();
        } else {  // the first tick: the calls since the install are dropped, so every summary is a true 10 s window
            for (auto& slots : g_slots)
                for (Slot& s : slots) s.calls.store(0, std::memory_order_relaxed), s.sum_milli.store(0, std::memory_order_relaxed);
        }
        g_next_sum_ms = now + 10000;
    }
    if (now >= g_next_gs_ms) {
        g_next_gs_ms = now + 100;
        GameStateBits();
    }
    if (now >= g_next_vitals_ms) {
        g_next_vitals_ms = now + 1000;
        Vitals(local);
    }
}

// Round 24 (r24): the game's boss state notifies (void (bool)); both name the DSGameState global [0x147BF6E88].
constexpr std::uintptr_t kNotifyBossBattle = 0x1433CA0C0, kNotifyBeatBoss = 0x1433CA050, kGsGlobal = 0x147BF6E88;
constexpr const char* kNotifyBossBattleSig = "84 C9 48 8B 0D ?? ?? ?? ?? 74 20 8B 41 08 48 C1 E8 0F A8 01 75 1F 8B 41 10 48 C1 E8 0F A8 01 75 14 BA 00 80 00 00 E9";
constexpr const char* kNotifyBeatBossSig = "48 83 EC 28 84 C9 48 8B 0D ?? ?? ?? ?? 74 24 8B 41 08 48 C1 E8 10 A8 01 75 3D 8B 41 10 48 C1 E8 10 A8 01 75 32 BA 00 00 01 00";
bool CallNotify(std::uintptr_t va, bool on) noexcept {
    __try {
        reinterpret_cast<void (*)(bool)>(A(va))(on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool StateCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (!automation::Enabled()) return std::snprintf(msg, cap, "boss_state: hidden runs only"), false;
    if (op < 0 || op > 2) return std::snprintf(msg, cap, "boss_state: 0 off, 1 BossBattle, 2 BossBattle and AfterBeatBoss"), false;
    if (!mem::CodeMatches(A(kNotifyBossBattle), kNotifyBossBattleSig) || !mem::CodeMatches(A(kNotifyBeatBoss), kNotifyBeatBossSig) ||
        mem::RipTarget(A(kNotifyBossBattle) + 2, 3, 7) != A(kGsGlobal) || mem::RipTarget(A(kNotifyBeatBoss) + 6, 3, 7) != A(kGsGlobal))
        return std::snprintf(msg, cap, "boss_state: refused (a byte check failed)"), false;
    std::uint64_t cur = 0, req = 0;
    game::Entity* me = nullptr;
    if (!mem::Q(A(kGsGlobal)) || !game::ReadGameState(&cur, &req) || !game::TryGetLocalPlayer(&me) || !me)
        return std::snprintf(msg, cap, "boss_state: refused (not in a world)"), false;
    const bool ok = CallNotify(kNotifyBeatBoss, op == 2) && CallNotify(kNotifyBossBattle, op != 0);
    std::uint64_t c2 = 0, r2 = 0;
    game::ReadGameState(&c2, &r2);
    std::snprintf(msg, cap, "boss_state %d: %s: requested BossBattle %d, AfterBeatBoss %d", op, ok ? "asked" : "FAULTED", static_cast<int>((r2 >> 15) & 1),
                  static_cast<int>((r2 >> 16) & 1));
    Log("[boss] %s", msg);
    return ok;
}

void Install(const Config& cfg) noexcept {
    if (!cfg.boss_probe) {
        if (cfg.boss_probe_zero_amount) Log("[boss] boss_probe_zero_amount=1 ignored: it needs boss_probe=1");
        return;
    }
    if (!cfg.dev_tools && !automation::Enabled()) {
        Log("[boss] probe OFF: boss_probe=1 needs dev_tools=1 (or a hidden run)");
        return;
    }
    if (!mem::Base()) {
        Log("[boss] probe OFF: ds.exe base unknown");
        return;
    }
    int ok = 0;
    const bool amount_ok = mem::CodeMatches(A(kAmount), kAmountSig);
    if (amount_ok) ++ok;
    else Log("[boss] byte check FAILED: the damage amount FUN_14298C710 at 0x%llX", static_cast<unsigned long long>(kAmount));
    const bool stun_ok = mem::CodeMatches(A(kStun), kStunSig);
    if (stun_ok) ++ok;
    else Log("[boss] byte check FAILED: the stun amount FUN_14298C3D0 at 0x%llX", static_cast<unsigned long long>(kStun));
    if (amount_ok) g_amount_in = Hook(kAmount, reinterpret_cast<void*>(&H_Amount), reinterpret_cast<void**>(&o_amount), "amount");
    if (stun_ok) g_stun_in = Hook(kStun, reinterpret_cast<void*>(&H_Stun), reinterpret_cast<void**>(&o_stun), "stun");
    g_on.store(g_amount_in || g_stun_in);
    g_installed = true;
    // round 35 puppet probe 1: the zero amount (hidden runs only, solo or host; dev_tools=1 alone never turns it on)
    if (cfg.boss_probe_zero_amount) {
        const char* why = bpup::ZeroGateRefusal(true, true, static_cast<int>(cfg.role), automation::Enabled());
        if (!why && !g_amount_in) why = "the amount detour is out";
        if (why) {
            Log("[boss] boss_probe_zero_amount=1 ignored: %s", why);
        } else {
            g_zero_on.store(true);
            Log("[boss] zero amount on (boss_probe_zero_amount=1): a Higgs round's amount on our Sam (the return 0x%llX in Sam's damage "
                "receiver; his attacker id or entity, else attack 0x%X while the census has a Higgs) returns 0; the first %u logged, then a "
                "10 s count",
                static_cast<unsigned long long>(bpup::kSamReceiverSite), static_cast<unsigned>(bpup::kHiggsRoundAttack), bpup::kZeroLines);
        }
    }
    Log("[boss] probe on: byte checks %d/2 ok; amount detour %s, stun detour %s; vitals at 1 Hz within 300 m, gs bits 15/16/32/34/42 on change "
        "(read only)",
        ok, g_amount_in ? "in" : "OUT", g_stun_in ? "in" : "OUT");
}

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_installed) return;
    try {
        TickBody(now_ms, local);
    } catch (...) {
    }
}

}  // namespace st::bossprobe
