// The rope's pull (tether.hpp), and MOON BOOTS. The rules are in tether_rules.hpp; here is what touches the game:
//
// * The detour on 0x142689A10, the step in which the game holds the speed of a walking or falling player against ledges and walls
//   (called by 0x1426D95F0, once per update of his mover, on foot and in the air). Before it the rope adds its pull to that speed, so
//   the game's own ledge guard and collision still judge it; after it the rope only takes speed away (the wall). No position is ever
//   written: he moves by the game's own collided move.
// * The snapshot: the game tick writes what the detour needs (SeqLock), the detour answers with a ring of samples. The detour takes
//   no lock, writes no log and allocates nothing. It leaves the game's speed alone for any mover but our Sam's, a snapshot older
//   than 250 ms, an unknown movement mode and an odd time step.
// * Facts about the mover (measured, docs/coop-session.md "The rope and the mover"): see ModeOk and Resolve.
#include "tether.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

#include "automation.hpp"
#include "config.hpp"
#include "enemy_combat.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "move_fade.hpp"
#include "nametags.hpp"
#include "partner_gear.hpp"
#include "partner_source.hpp"
#include "player_roster.hpp"
#include "player_sync.hpp"
#include "ride_together.hpp"
#include "save_guard.hpp"
#include "tether_rules.hpp"

namespace st::tether {
namespace mem = partner::mem;
namespace T = tetherrules;

namespace {

// ---------------------------------------------------------------- the game
constexpr std::uintptr_t kStep = 0x142689A10;       // char (mover, float dt, WorldPosition* out)
constexpr std::uintptr_t kStepCall = 0x1426D97EA;   // its call in the foot and air update 0x1426D95F0
constexpr std::uintptr_t kReact = 0x1428DB9D0;      // void (action, int reason): a request for one of his reactions
constexpr std::uintptr_t kMoverVt = 0x143D6F018;    // DSPlayerMover
constexpr std::uintptr_t kModeFn = 0x14269A590;     // its +0x158: the movement mode
struct Site {
    const char* name;
    std::uintptr_t va;
    const char* sig;
};
constexpr Site kSites[] = {
    {"the mover's step", kStep, "4C 8B DC 55 56 41 55 41 56 49 8D AB 68 FE FF FF 48 81 EC 78 02 00 00 C4 41 78 29 4B 88 48 8B 05"},
    {"the movement mode", kModeFn, "80 B9 84 02 00 00 00 74 07 8B 81 88 02 00 00 C3"},
};
constexpr Site kReactSite = {"the reaction request", kReact, "48 8B C4 48 89 58 18 48 89 70 20 57 48 81 EC D0 00 00 00 C5 F8 29 70 E8 8B F2 C5 F8 29 78 D8 48"};

// Entity (Sam)
constexpr std::uintptr_t kEntPos = 0xC8, kSamMover = 0xB0, kSamParam = 0x54C0;
// DSPlayerMover
constexpr std::uintptr_t kMvOwner = 0x48, kMvGround = 0x110, kMvMode = 0x158 /*vtable*/, kMvVel = 0x410, kMvReal = 0x460, kMvKeep = 0x48C,
                         kMvRoot = 0x4EC, kMvOff1 = 0x510, kMvOff2 = 0x511, kMvOff3 = 0x513;
// DSPlayerParamComponent
constexpr std::uintptr_t kPcCtrl = 0x2B0, kPcHealth = 0x2E0, kPcButtons = 0x5BC, kPcLoad = 0x3FB8, kPcLean = 0x3FD4, kPcLeanPart = 0x3FD8, kPcLeanAdd = 0x41D8, kPcOff = 0x4174;
// DSPlayerController: the left stick as the game takes it for his walk, x right and y forward of the camera, 0 to 1. His walk itself
// is an animation that goes on while something holds him, so his speed does not tell what the player wants; this does.
constexpr std::uintptr_t kCtrlActions = 0x5370, kCtrlStick = 0x2F00;
constexpr unsigned kBrace = 0x180;           // kPcButtons: L2 and R2 as the balance code reads them
// The stumble of a yank: the game's own trip, which L2 and R2 together can still save. 0x16 does nothing a player could see; 0xB is a
// stagger on the spot for 5.5 s that costs no health (docs/coop-session.md "The rope and the mover").
constexpr int kReactAction = 0x14, kStumble = 0x1D;
// Three more of the controller's list: he has a climbing rope in his hands, is on a ladder, on a zipline (from getting on to getting
// off). An action knows its own number (+0xA) and whether it runs (+0x8). On a ladder and a zipline his mover is in mode 6; on a
// climbing rope the game goes on with its walk (mode 1), without ground under him: only the action tells that from a fall.
constexpr int kClimbRope = 0x13, kLadder = 0x1A, kZipline = 0x0C;
constexpr std::uintptr_t kActRuns = 0x8, kActNo = 0xA;

// On foot and in the air. In mode 3 the game keeps the horizontal speed from one update to the next (kMvKeep).
bool ModeOk(int m) noexcept { return m == 1 || m == 2 || m == 3 || m == 5; }
constexpr double kStaleMs = 250.0;
constexpr float kMaxChange = 12.0f;  // no change of one update is larger, m/s
using T::kHipM;

// ---------------------------------------------------------------- set-up
std::uintptr_t g_base = 0;
std::uintptr_t A(std::uintptr_t va) noexcept { return va - 0x140000000ull + g_base; }
T::Tune g_tune;              // the rule's preset with the dev tune over it
char g_dev_tune[200] = "";
bool g_wanted = false;       // this game may need the detour
bool g_bad = false;          // the byte checks or MinHook said no: never again this run
bool g_waiting = false;      // said once
bool g_hang_ok = false;      // the health window's hook is in
bool g_react_ok = false;
bool g_stopped = false, g_dev = false;
std::atomic<bool> g_hooked{false};

// ---------------------------------------------------------------- tick -> detour
// One writer, readers retry (real_body.cpp's).
template <class V>
class SeqLock {
public:
    void Write(const V& v) noexcept {
        const std::uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(&data_, &v, sizeof(V));
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }
    bool Read(V& out) const noexcept {
        for (int i = 0; i < 3; ++i) {
            const std::uint32_t a = seq_.load(std::memory_order_acquire);
            if (a & 1) continue;
            std::memcpy(&out, &data_, sizeof(V));
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == a) return a != 0;
        }
        return false;
    }

private:
    std::atomic<std::uint32_t> seq_{0};
    V data_{};
};

struct Snap {
    double made_ms = 0;
    std::uint32_t epoch = 0;   // a new one: the detour forgets the drag it was applying
    T::Tune t;
    T::Me me;                  // mass, braced, stick; the rest is the detour's
    T::Side side[2];           // all but the way to him, which the detour works out where Sam is at that moment
    double him[2][3] = {};     // the neighbours' hips
    bool bent[2] = {};
    double bend[2][3] = {};
    bool hang = false;         // HangPre and HangClip instead of Solve and Clip
    T::HangRope rope;
    float moon = 1.0f;         // gravity in the air; 1: the game's own
    float push[2] = {};        // the debug action's
    bool watch = false;        // samples wanted
};
SeqLock<Snap> g_snap;
std::atomic<std::uintptr_t> g_mover{0};  // our Sam's; 0: the detour goes straight on

// ---------------------------------------------------------------- detour -> tick
struct Sample {
    double ms = 0;
    double at[3] = {};
    float dt = 0;
    float in[3] = {};    // the speed as the game made it
    float pre[3] = {};   // with the rope's part
    float out[3] = {};   // after the game's step and our clip
    float real[3] = {};  // how he really moved in the update before
    float keep = 0;
    float d[2] = {};     // the way along each rope
    float pull[2] = {};  // the drag, m/s
    float tight[2] = {}; // SolveState's
    std::uint32_t tid = 0;
    std::uint8_t mode = 0, ground = 0, root = 0, off = 0;
    bool acted = false, clipped = false;
};
constexpr unsigned kRing = 256;
Sample g_ring[kRing];
std::atomic<std::uint32_t> g_wr{0};
struct Counts {
    std::atomic<std::uint32_t> calls{0}, passed_old{0}, passed_mode{0}, passed_dt{0}, passed_busy{0}, refused{0}, changed{0}, clipped{0};
} g_n;

using StepFn = char (*)(std::uintptr_t, float, void*);
StepFn o_step = nullptr;
std::atomic<bool> g_in{false};
// The detour's own (one thread at a time, g_in)
T::SolveState g_solve;
T::MoonFall g_fall;
T::HangSwing g_swing;
std::uint32_t g_solve_epoch = 0;
Snap g_now;  // the newest snapshot it read

template <class V>
V& At(std::uintptr_t a) noexcept { return *reinterpret_cast<V*>(a); }

char H_Step(std::uintptr_t m, float dt, void* out) {
    if (!m || m != g_mover.load(std::memory_order_acquire)) return o_step(m, dt, out);
    g_n.calls.fetch_add(1, std::memory_order_relaxed);
    if (g_in.exchange(true, std::memory_order_acquire)) {
        g_n.passed_busy.fetch_add(1, std::memory_order_relaxed);
        return o_step(m, dt, out);
    }
    Snap& s = g_now;
    const double now = link::NowMsPrecise();
    const int mode = reinterpret_cast<int (*)(std::uintptr_t)>(A(kModeFn))(m);
    const std::uintptr_t sam = At<std::uintptr_t>(m + kMvOwner);
    bool act = false;
    if (!g_snap.Read(s) || now - s.made_ms > kStaleMs) g_n.passed_old.fetch_add(1, std::memory_order_relaxed);
    else if (!(dt > 0.0f) || dt > T::kMaxDt) g_n.passed_dt.fetch_add(1, std::memory_order_relaxed);
    else if (!ModeOk(mode) || At<std::uint8_t>(m + kMvOff1) || At<std::uint8_t>(m + kMvOff2) || At<std::uint8_t>(m + kMvOff3)) g_n.passed_mode.fetch_add(1, std::memory_order_relaxed);
    else act = sam != 0;

    float in[3], v[3];
    std::memcpy(in, &At<float>(m + kMvVel), sizeof(in));
    std::memcpy(v, in, sizeof(v));
    double at[3] = {};
    if (sam) std::memcpy(at, &At<double>(sam + kEntPos), sizeof(at));
    const bool ground = At<std::uint8_t>(m + kMvGround) != 0;
    double hip[3] = {at[0], at[1], at[2] + kHipM};
    T::Loads loads;
    bool pulls = false;
    if (!act || s.epoch != g_solve_epoch) g_solve = T::SolveState{}, g_solve_epoch = s.epoch;
    if (act && T::Finite(in, 3) && T::Finite(at, 3)) {
        if (s.moon < 1.0f && !ground && !s.hang) {
            v[2] = g_fall.Step(in[2], s.moon, dt);
        } else {
            g_fall.Reset();
        }
        if (!s.hang) g_swing.Reset();
        v[0] += s.push[0], v[1] += s.push[1];
        if (s.hang) {
            g_swing.Step(s.rope, hip, dt, v);
            T::HangPre(s.t, s.rope, hip, dt, v);
        } else {
            for (int i = 0; i < 2; ++i)
                if (s.side[i].on) T::Aim(s.side[i], hip, s.him[i], s.bent[i] ? s.bend[i] : nullptr), pulls = true;
            for (int i = 0; i < 2; ++i) s.me.pull[i] = g_solve.pull[i], s.me.tight[i] = g_solve.tight[i];
            loads = T::Weigh(s.t, s.me, s.side);
            float flat[2] = {v[0], v[1]};
            if (T::Solve(s.t, s.me, s.side, loads, dt, g_solve, flat)) v[0] = flat[0], v[1] = flat[1];
        }
        const float dx = v[0] - in[0], dy = v[1] - in[1], dz = v[2] - in[2];
        if (!T::Finite(v, 3) || (!s.hang && dx * dx + dy * dy > kMaxChange * kMaxChange)) {
            // A fall that the rope or the moon slows can be faster than that; along the ground it is a mistake.
            g_n.refused.fetch_add(1, std::memory_order_relaxed);
            std::memcpy(v, in, sizeof(v));
        } else if (dx != 0.0f || dy != 0.0f || dz != 0.0f) {
            std::memcpy(&At<float>(m + kMvVel), v, sizeof(v));
            g_n.changed.fetch_add(1, std::memory_order_relaxed);
        }
    } else {
        act = false;
    }

    const char r = o_step(m, dt, out);

    float after[3];
    std::memcpy(after, &At<float>(m + kMvVel), sizeof(after));
    bool cut = false;
    if (act && T::Finite(after, 3)) {
        if (s.hang) {
            cut = T::HangClip(s.t, s.rope, hip, dt, after);
        } else if (pulls) {
            float flat[2] = {after[0], after[1]};
            cut = T::Clip(s.t, s.side, dt, flat);
            after[0] = flat[0], after[1] = flat[1];
        }
        if (cut && T::Finite(after, 3)) {
            std::memcpy(&At<float>(m + kMvVel), after, sizeof(after));
            g_n.clipped.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if (s.watch) {
        const std::uint32_t w = g_wr.load(std::memory_order_relaxed);
        Sample& x = g_ring[w % kRing];
        x.ms = now, x.dt = dt, x.keep = At<float>(m + kMvKeep);
        std::memcpy(x.at, at, sizeof(at));
        std::memcpy(x.in, in, sizeof(in));
        std::memcpy(x.pre, v, sizeof(v));
        std::memcpy(x.out, after, sizeof(after));
        std::memcpy(x.real, &At<float>(m + kMvReal), sizeof(x.real));
        for (int i = 0; i < 2; ++i) x.d[i] = s.side[i].on ? s.side[i].d : 0.0f;
        for (int i = 0; i < 2; ++i) x.pull[i] = g_solve.pull[i], x.tight[i] = g_solve.tight[i];
        x.tid = GetCurrentThreadId();
        x.mode = static_cast<std::uint8_t>(mode), x.ground = ground, x.root = At<std::uint8_t>(m + kMvRoot);
        x.off = static_cast<std::uint8_t>((At<std::uint8_t>(m + kMvOff1) ? 1 : 0) | (At<std::uint8_t>(m + kMvOff2) ? 2 : 0) | (At<std::uint8_t>(m + kMvOff3) ? 4 : 0));
        x.acted = act, x.clipped = cut;
        g_wr.store(w + 1, std::memory_order_release);
    }
    g_in.store(false, std::memory_order_release);
    return r;
}

// SEH thunk (no C++ object with a destructor in this frame; seh_guard leaves a fault under it to the __except).
bool TryReact(std::uintptr_t fn, std::uintptr_t action, int reason) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, int)>(fn)(action, reason);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// `rope`: not only for the moon boots.
bool HookNow(bool rope) noexcept {
    g_base = mem::Base();
    char why[120] = "";
    unsigned ok = 0;
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else if (!why[0]) std::snprintf(why, sizeof(why), "%s at 0x%llX differs", s.name, static_cast<unsigned long long>(s.va));
    }
    if (!why[0] && (!mem::CodeMatches(A(kStepCall), "E8") || mem::RipTarget(A(kStepCall), 1, 5) != A(kStep))) std::snprintf(why, sizeof(why), "the foot update does not call the step");
    if (!why[0] && mem::Q(A(kMoverVt) + kMvMode) != A(kModeFn)) std::snprintf(why, sizeof(why), "the mover's vtable differs");
    if (!why[0]) {
        void* const at = reinterpret_cast<void*>(A(kStep));
        const MH_STATUS c = MH_CreateHook(at, reinterpret_cast<void*>(&H_Step), reinterpret_cast<void**>(&o_step));
        const MH_STATUS e = c == MH_OK ? MH_EnableHook(at) : c;
        if (e != MH_OK) {
            if (c == MH_OK) MH_RemoveHook(at);
            std::snprintf(why, sizeof(why), "the hook failed (%s)", MH_StatusToString(e));
        }
    }
    if (why[0]) {
        g_bad = true;
        Log("[tether] off: %s; the rope and the moon boots do nothing in this game", why);
        return false;
    }
    g_react_ok = mem::CodeMatches(A(kReactSite.va), kReactSite.sig);
    if (!g_react_ok) Log("[tether] no stumble: %s at 0x%llX differs", kReactSite.name, static_cast<unsigned long long>(kReactSite.va));
    g_hang_ok = ride::InstallFallGuard();
    if (!g_hang_ok) Log("[tether] the rope holds nobody who falls: the health window's hook is not in");
    if (rope) {
        // No save may be made of a Sam who hangs over a cliff. The guard is in already when riding together is on; on a guest
        // whose host holds the save the game's own saves are refused anyway.
        if (!saveguard::Active() && !saveguard::GuestRefuseActive() && std::strcmp(saveguard::OffReason(), "not installed") == 0) saveguard::Install(Config{});
        if (!saveguard::Active() && !saveguard::GuestRefuseActive()) Log("[tether] the rope holds nobody who falls: the save guard is off (%s)", saveguard::OffReason());
    }
    g_hooked.store(true, std::memory_order_release);
    Log("[tether] armed: the step of our Sam's mover is watched (%u byte checks ok)", ok + 2 + (g_react_ok ? 1u : 0u));
    return true;
}

// ---------------------------------------------------------------- our Sam (game thread)
struct Sam {
    std::uintptr_t ent = 0, mover = 0, param = 0, ctrl = 0;
    bool ok = false;
    const char* why = "";
};
std::uintptr_t g_ctrl_ok = 0;  // the controller whose type was read
Sam Resolve(const fun::TickIn& in) noexcept {
    Sam s;
    if (!in.sam || !in.sam_ok) return s.why = "no Sam", s;
    s.ent = reinterpret_cast<std::uintptr_t>(in.sam);
    s.mover = mem::Q(s.ent + kSamMover);
    s.param = mem::Q(s.ent + kSamParam);
    if (!s.mover || mem::Q(s.mover) != A(kMoverVt)) return s.why = "his mover is another kind", s;
    if (mem::Q(s.mover + kMvOwner) != s.ent) return s.why = "his mover belongs to somebody else", s;
    if (!s.param) return s.why = "no param component", s;
    s.ctrl = mem::Q(s.param + kPcCtrl);
    if (s.ctrl && s.ctrl != g_ctrl_ok) {
        if (mem::DerivesFrom(mem::RttiOf(s.ctrl), "DSPlayerController")) g_ctrl_ok = s.ctrl;
        else s.ctrl = 0;
    }
    s.ok = true;
    return s;
}
struct Body {  // what one reads of him, once a tick
    std::uint8_t ground = 0;
    std::uint32_t buttons = 0;
    float stick[2] = {};  // the walk he asks for, in the world, 0 to 1
    float load = 0, lean = 0, lean_part = 0, off_s = 0, health = 0;
};
Body ReadBody(const Sam& s) noexcept {
    Body b;
    mem::Rd(s.mover + kMvGround, b.ground);
    mem::Rd(s.param + kPcButtons, b.buttons);
    mem::Rd(s.param + kPcLoad, b.load);
    mem::Rd(s.param + kPcLean, b.lean);
    mem::Rd(s.param + kPcLeanPart, b.lean_part);
    mem::Rd(s.param + kPcOff, b.off_s);
    if (const std::uintptr_t h = mem::Q(s.param + kPcHealth)) mem::Rd(h + 0xC0, b.health);
    float raw[2] = {};
    double fwd[2] = {};
    if (s.ctrl && mem::Rd(s.ctrl + kCtrlStick, raw) && T::Finite(raw, 2) && std::fabs(raw[0]) <= 1.01f && std::fabs(raw[1]) <= 1.01f &&
        nametags::CameraForward(reinterpret_cast<game::Entity*>(s.ent), fwd)) {
        b.stick[0] = static_cast<float>(fwd[0] * raw[1] + fwd[1] * raw[0]);
        b.stick[1] = static_cast<float>(fwd[1] * raw[1] - fwd[0] * raw[0]);
        const float n = std::sqrt(b.stick[0] * b.stick[0] + b.stick[1] * b.stick[1]);
        if (n > 1.0f) b.stick[0] /= n, b.stick[1] /= n;
    }
    return b;
}

bool ActionRuns(const Sam& s, int no) noexcept {
    const std::uintptr_t list = s.ctrl ? mem::Q(s.ctrl + kCtrlActions) : 0, a = list ? mem::Q(list + no * 8) : 0;
    std::uint8_t runs = 0, its_no = 0;
    return a && mem::Q(a + 0x30) == s.ent && mem::Rd(a + kActRuns, runs) && mem::Rd(a + kActNo, its_no) && its_no == no && runs == 1;
}

unsigned g_react_faults = 0;
// One of his own reactions, asked the way the game asks. Game thread.
bool React(const Sam& s, int reason, const char** why) noexcept {
    *why = "";
    if (!g_react_ok) return *why = "the byte check failed", false;
    if (g_react_faults) return *why = "off after a fault", false;
    const std::uintptr_t list = s.ctrl ? mem::Q(s.ctrl + kCtrlActions) : 0;
    const std::uintptr_t a = list ? mem::Q(list + kReactAction * 8) : 0;
    if (!a || mem::Q(a + 0x38) != s.param || mem::Q(a + 0x30) != s.ent) return *why = "his reaction action is not there", false;
    if (TryReact(A(kReact), a, reason)) return true;
    ++g_react_faults;
    Log("[tether] the reaction request faulted: no more of them this run");
    return *why = "it faulted", false;
}

// ---------------------------------------------------------------- the test partner (debug action)
enum class Pose : int { stands = 0, pulls = 1, hangs = 2 };
struct Test {
    bool on = false;            // a fixed partner at the other end
    double at[3] = {};          // his feet
    Pose pose = Pose::stands;
    double walk_v = 0, walk_until = 0;  // along `dir`
    float length = 0;           // 0: the rule's
    int hang = 0;               // T::HangMode
    bool bare = false;          // without the health window
    float push = 0;
    double push_until = 0;
    float dir[2] = {1, 0};      // the push's way: east, or over the edge that was looked for
    float lean = 0;
    double lean_until = 0;
    bool probe = false;
    double trace_ms = 0;        // one line per this many ms; 0: the line a second
    bool Any() const noexcept { return on || probe || push != 0 || lean != 0; }
} g_test;

// ---------------------------------------------------------------- the rope, one tick (game thread)
// What we know of the player at one end: a real one (fun::GetPeer) or the debug action's.
struct Him {
    bool there = false, fresh = false, gate = false;
    bool ground = false;      // he stands
    bool supports = false;    // he stands, or is held from his other side
    bool hangs = false;       // on us, the rope tight
    bool on_rope = false;     // his end hangs or is let down
    double feet[3] = {};
    float mass = T::kSamMass, exert = 0, resist = 0, e = 0;
    float len = 0;            // his own length of the rope while his end is tied
};
struct End {                  // 0: toward the previous player in the line, 1: toward the next
    T::LinkSide link;
    T::LinkOut out;
    T::Bend bend;
    T::YankWatch yank;
    float yank_v = 0, yank_his = 0;  // how fast it snapped tight, and his part
    T::Leap leap;
    int p = -1;
    bool falls = false;       // he is in the air
    bool have = false;        // the four below are a tick old
    double was[3] = {};       // his feet
    float vel[2] = {};        // his speed, over about 80 ms
    float d = 0, d_rate = 0;  // the way to him, and how fast it grows
    float e = 0;
    bool bent = false, was_bent = false;
    double at[3] = {};        // the bend
    double next_look = 0;
    bool stood = false;
    double ground[3] = {};    // the last ground he stood on while the rope was good: there we are put beside him
};
End g_end[2];
T::Steady g_air{150.0, 60.0}, g_braced{150.0, 0.0};
const char* g_taken = "";    // what the game moves him by now (Taken); "": he walks, swims or falls
T::Loads g_loads;
bool g_told = false;         // the frame may carry our side of the rope (FillFrame)
std::uint16_t g_state = 0;   // its state bits
std::uint16_t g_mass = 0;
std::uint32_t g_epoch = 0;
double g_last_ms = 0, g_guard_until = 0, g_next_put = 0, g_placing_until = 0, g_dazed_until = 0, g_moon_since = 0;
double g_last_at[3] = {}, g_ground_z = 0;
float g_last_speed = 0;
bool g_have_last = false, g_cut = false;
double g_stood_since = 0;    // he hangs, and the game stands still for him since then (a menu); 0: it runs
std::uint32_t g_menu_calls = 0;  // the detour's calls as of the last tick, and the ticks without a new one
unsigned g_menu_still = 0;
const void* g_sam_was = nullptr;
std::atomic<bool> g_on_rope{false};
double g_sample_ms = -1e18;  // the newest sample of the detour, and the ticks since
unsigned g_no_sample = 0;
unsigned g_hangs = 0, g_stumbles = 0;
double g_hang_top = 0, g_hang_low = 0;
float g_hang_hit = -1;  // the speed the rope caught him at; below 0: he does not hang
char g_rest[64] = "";
constexpr double kMoonGuardMs = 8000.0;  // a slow fall costs no health, but one without an end is still one

// The ground's height under (x, y), from a little above `top` down to two metres below it.
bool GroundAt(double x, double y, double top, double down, double* z) noexcept {
    const double from[3] = {x, y, top + 1.0}, to[3] = {x, y, top - down};
    double hit[3] = {}, len = 0;
    if (ecombat::WorldRay(from, to, 0.0, hit, &len, ecombat::kRayLayerStatic) <= 0) return false;
    *z = hit[2];
    return true;
}

// The debug action: the highest edge within `reach` of Sam where the ground falls `drop` metres or more within two metres, with flat
// ground on both sides. `at`: two metres before it, on top.
struct Ledge {
    double at[3] = {}, fall = 0;
    float dir[2] = {1, 0};
    unsigned rays = 0, hits = 0;
};
bool FindLedge(const double (&me)[3], double drop, double reach, Ledge& out) noexcept {
    constexpr int kMaxCells = 80;
    static float h[kMaxCells * 2 + 1][kMaxCells * 2 + 1];
    const int n = std::clamp(static_cast<int>(reach / 2.0), 5, kMaxCells);
    constexpr float kNone = -1e9f;
    const auto top = [&](double x, double y) noexcept {
        double z = 0;
        ++out.rays;
        if (!GroundAt(x, y, me[2] + 120.0, 260.0, &z)) return kNone;
        ++out.hits;
        return static_cast<float>(z);
    };
    for (int i = -n; i <= n; ++i)
        for (int k = -n; k <= n; ++k) h[i + n][k + n] = top(me[0] + 2.0 * i, me[1] + 2.0 * k);
    const auto H = [&](int i, int k) noexcept { return i < -n || k < -n || i > n || k > n ? kNone : h[i + n][k + n]; };
    const auto flat = [](float a, float b) noexcept { return a > kNone && b > kNone && std::fabs(a - b) < 0.7f; };
    double best = 0;
    for (int i = -n; i <= n; ++i)
        for (int k = -n; k <= n; ++k)
            for (const auto& d : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                const float z = H(i, k), b1 = H(i - d.first, k - d.second), b2 = H(i - 2 * d.first, k - 2 * d.second), lo = H(i + d.first, k + d.second), lo2 = H(i + 2 * d.first, k + 2 * d.second);
                if (z - lo <= best || !flat(z, b1) || !flat(b1, b2) || lo <= kNone || z - lo < drop || lo2 > lo + 1.0f) continue;
                best = z - lo;
                out.at[0] = me[0] + 2.0 * i - d.first, out.at[1] = me[1] + 2.0 * k - d.second, out.at[2] = z;
                out.dir[0] = static_cast<float>(d.first), out.dir[1] = static_cast<float>(d.second);
                out.fall = z - lo;
            }
    return best > 0;
}

void Rest(const char* why) noexcept {
    if (g_mover.exchange(0, std::memory_order_acq_rel) == 0 && std::strcmp(why, g_rest) == 0) return;
    std::snprintf(g_rest, sizeof(g_rest), "%s", why);
    for (End& e : g_end) e = End{};
    g_loads = T::Loads{};
    g_told = g_have_last = g_cut = false;
    g_taken = "";
    g_hang_hit = -1;
    g_placing_until = g_moon_since = g_stood_since = 0;
    g_on_rope.store(false, std::memory_order_relaxed);
    saveguard::SetRopeState(false);
    ++g_epoch;
}

// ---------------------------------------------------------------- the samples (game thread)
struct Probe {
    std::uint32_t rd = 0, n = 0, frames = 0, lost = 0, clipped = 0, ground = 0, modes[16] = {}, roots = 0, offs = 0, tids = 0, tid[4] = {};
    float dt_lo = 1e9f, dt_hi = 0, keep = 0;
    double next_ms = 0, next_trace = 0;
    Sample last;
} g_p;
// The ten seconds' line: only while a rope pulls.
struct Tenth {
    double from = 0, gap_sum = 0;
    float gap = 0, e = 0, drag = 0, jolt = 0;
    unsigned n = 0, taut = 0;
} g_10;

void Drain(double now, const Body& b) noexcept {
    const std::uint32_t w = g_wr.load(std::memory_order_acquire);
    if (w - g_p.rd > kRing - 16) g_p.lost += w - g_p.rd - (kRing - 16), g_p.rd = w - (kRing - 16);
    ++g_p.frames;
    ++g_no_sample;
    for (; g_p.rd != w; ++g_p.rd) {
        const Sample& x = g_ring[g_p.rd % kRing];
        ++g_p.n;
        if (g_told) {
            const int i = g_end[1].out.pull ? 1 : 0;
            if (g_end[i].out.pull && x.d[i] > 0) {
                ++g_10.n, g_10.gap_sum += x.d[i];
                g_10.gap = std::max(g_10.gap, x.d[i]);
                g_10.taut += x.d[i] > g_end[i].out.len;
                g_10.drag = std::max(g_10.drag, std::hypot(x.pull[0], x.pull[1]));
                if (x.ground && g_p.last.ground && x.d[i] > g_end[i].out.len) g_10.jolt = std::max(g_10.jolt, std::hypot(x.real[0] - g_p.last.real[0], x.real[1] - g_p.last.real[1]));
            }
        }
        g_p.last = x;
        g_sample_ms = now, g_no_sample = 0;
        g_p.clipped += x.clipped, g_p.ground += x.ground != 0, g_p.roots += x.root != 0, g_p.offs += x.off != 0;
        ++g_p.modes[x.mode & 15];
        g_p.dt_lo = std::min(g_p.dt_lo, x.dt), g_p.dt_hi = std::max(g_p.dt_hi, x.dt);
        bool known = false;
        for (unsigned i = 0; i < g_p.tids; ++i) known = known || g_p.tid[i] == x.tid;
        if (!known && g_p.tids < 4) g_p.tid[g_p.tids++] = x.tid;
        if (g_test.probe && g_test.trace_ms > 0 && x.ms >= g_p.next_trace) {
            g_p.next_trace = x.ms + g_test.trace_ms;
            Log("[tether] trace %.0f mode %u%s%s%s dt %.4f at %.3f %.3f %.3f in %.2f %.2f %.2f pre %.2f %.2f %.2f out %.2f %.2f %.2f real %.2f %.2f %.2f keep %.2f d %.2f e %.2f drag %.2f %.2f stick %.2f %.2f%s",
                x.ms, x.mode, x.ground ? " ground" : " air", x.root ? " root" : "", x.off ? " OFF" : "", x.dt, x.at[0], x.at[1], x.at[2], x.in[0], x.in[1], x.in[2], x.pre[0], x.pre[1],
                x.pre[2], x.out[0], x.out[1], x.out[2], x.real[0], x.real[1], x.real[2], x.keep, x.d[1] > 0 ? x.d[1] : x.d[0],
                std::max(g_end[0].e, g_end[1].e), x.pull[0], x.pull[1], b.stick[0], b.stick[1], x.clipped ? " clip" : "");
        }
    }
    if (!g_test.probe) return;
    if (now < g_p.next_ms) return;
    if (g_p.next_ms > 0) {
        char m[96] = "";
        std::size_t at = 0;
        for (unsigned i = 0; i < 16 && at < sizeof(m); ++i)
            if (g_p.modes[i]) {
                const int k = std::snprintf(m + at, sizeof(m) - at, "%s%u:%u", at ? " " : "", i, g_p.modes[i]);
                if (k > 0) at += static_cast<std::size_t>(k);
            }
        const Sample& x = g_p.last;
        Log("[tether] probe: %u updates in %u frames, thread%s %u%s (the tick's is %lu), dt %.4f to %.4f, modes %s, ground %u, root %u, off %u, clipped %u, lost %u", g_p.n, g_p.frames,
            g_p.tids > 1 ? "s" : "", g_p.tid[0], g_p.tids > 1 ? " and more" : "", GetCurrentThreadId(), g_p.n ? g_p.dt_lo : 0.0f, g_p.dt_hi, m[0] ? m : "none", g_p.ground, g_p.roots, g_p.offs,
            g_p.clipped, g_p.lost);
        Log("[tether] probe: at %.2f %.2f %.2f, speed %.2f %.2f %.2f, moved %.2f %.2f %.2f, stick %.2f %.2f; buttons 0x%04X, load %.2f, lean %.2f (%.2f of the limit), off balance %.2f s, health %.1f",
            x.at[0], x.at[1], x.at[2], x.in[0], x.in[1], x.in[2], x.real[0], x.real[1], x.real[2], b.stick[0], b.stick[1], b.buttons, b.load, b.lean, b.lean_part, b.off_s, b.health);
    }
    const std::uint32_t rd = g_p.rd;
    const double trace = g_p.next_trace;
    const Sample last = g_p.last;
    g_p = Probe{};
    g_p.rd = rd, g_p.next_trace = trace, g_p.last = last;
    g_p.next_ms = now + 1000.0;
}

// Our Sam walks, swims or falls: the game runs the step the rope works in, and nothing else moves him.
bool OnFoot(double now) noexcept { return (now - g_sample_ms <= kStaleMs || g_no_sample <= 10) && ModeOk(g_p.last.mode) && !g_p.last.off; }

// What the game itself moves him by: there the rope neither pulls nor holds, and never puts him anywhere. "": nothing.
// (Scrambling over rocks is not in it: no ground under him for seconds, mode 1. The rope stays tied, and that is no fall either: LinkIn::falling.)
const char* Taken(const Sam& sam, double now) noexcept {
    const std::uint16_t s = fun::OwnState();
    if (s & fun::kStfCutscene) return "a scene";
    if (s & fun::kStfAway) return "a load or a room";
    if (s & fun::kStfVehicle) return "a ride";
    if (ActionRuns(sam, kClimbRope)) return "a climbing rope";
    if (ActionRuns(sam, kLadder)) return "a ladder";
    if (ActionRuns(sam, kZipline)) return "a zipline";
    return OnFoot(now) ? "" : "not on foot";
}

// This player's own menu and nothing else (the map, a terminal; in the pause menu Sam sleeps, which Tick sees by itself).
bool InMenu() noexcept {
    const std::uint16_t s = fun::OwnState();
    return ((s & fun::kStfMenu) || sync::LocalStopped() || g_stood_since > 0) && !(s & (fun::kStfVehicle | fun::kStfDown | fun::kStfAway | fun::kStfCutscene));
}
// He hangs, and his mover stands still for a menu: true until it moves again (it may start a moment after the menu is gone).
bool StandsStill() noexcept {
    const std::uint32_t calls = g_n.calls.load(std::memory_order_relaxed);
    const bool same = calls == g_menu_calls;
    g_menu_calls = calls;
    if (!OnRope() || !InMenu()) return g_menu_still = 0, false;
    g_menu_still = same ? g_menu_still + 1 : 0;
    return g_menu_still >= 2;
}

Him Look(int side) noexcept {
    Him h;
    if (g_test.on) {
        if (side != 1) return h;
        h.there = h.fresh = h.gate = h.ground = h.supports = true;
        h.hangs = h.on_rope = g_test.pose == Pose::hangs;
        std::memcpy(h.feet, g_test.at, sizeof(h.feet));
        h.resist = g_tune.cbrace * T::kSamMass;
        h.exert = g_test.pose == Pose::pulls ? g_tune.cdrive * T::kSamMass : g_test.pose == Pose::hangs ? T::kSamMass : 0.0f;
        h.e = 1.0f;
        return h;
    }
    const int p = g_end[side].p;
    fun::Peer o;
    if (p < 0 || !fun::GetPeer(static_cast<unsigned>(p), &o)) return h;
    const fun::StfSide& s = side ? o.f.prev : o.f.next;  // his side toward us
    const T::Link l = s.link <= T::kLinkMax ? static_cast<T::Link>(s.link) : T::Link::off;
    h.there = true;
    h.fresh = o.fresh && o.placed;
    h.gate = (o.f.state & (fun::kStfSuspended | fun::kStfMenu | fun::kStfVehicle | fun::kStfDown | fun::kStfAway | fun::kStfCutscene)) == 0;
    h.ground = (o.f.state & fun::kStfGrounded) != 0;
    h.supports = h.ground || (o.f.state & (side ? fun::kStfHeldNext : fun::kStfHeldPrev)) != 0;
    h.on_rope = l == T::Link::hang || l == T::Link::lower;
    h.hangs = h.on_rope && (o.f.state & fun::kStfHung) != 0;
    std::memcpy(h.feet, o.pos, sizeof(h.feet));
    h.mass = o.f.mass ? T::KgIn(o.f.mass) : T::kSamMass;
    h.exert = T::KgIn(s.exert), h.resist = T::KgIn(s.resist), h.e = T::FracIn(s.e);
    h.len = T::Tied(l) ? T::CmIn(s.len_cm) : 0.0f;
    return h;
}

// Our Sam beside the partner: at the top of a haul, when the rope caught under an edge, and before a save. On his ground, away from the edge.
void PutBeside(const End& e, const double (&me)[3], double now, const char* why) noexcept {
    if (now < g_next_put) return;
    const double* const base = e.stood ? e.ground : e.out.rope.hold;
    double dir[2] = {base[0] - e.out.rope.hold[0], base[1] - e.out.rope.hold[1]}, n = std::hypot(dir[0], dir[1]);
    if (n < 0.1) dir[0] = base[0] - me[0], dir[1] = base[1] - me[1], n = std::hypot(dir[0], dir[1]);
    double to[3] = {base[0], base[1], base[2]}, z = 0;
    for (const double way : {0.7, 0.0}) {
        const double x = base[0] + (n > 0.1 ? way * dir[0] / n : 0.0), y = base[1] + (n > 0.1 ? way * dir[1] / n : 0.0);
        if (!GroundAt(x, y, base[2], 3.0, &z) || std::fabs(z - base[2]) > 1.0) continue;
        to[0] = x, to[1] = y, to[2] = z;
        break;
    }
    char msg[96] = "";
    const bool ok = game::TeleportLocalPlayer(to[0], to[1], to[2], game::TeleportMode::place, msg, sizeof(msg));
    // Black only over a move that is made (it is drawn after this tick): a game that refuses for long would keep its screen black.
    if (ok) movefade::Cover("the rope");
    g_next_put = now + (ok ? 600.0 : 2000.0);
    Log("[tether] put beside the partner (%.1f, %.1f, %.1f), %s: %s", to[0], to[1], to[2], why, ok ? "ok" : msg);
    if (!ok) return;  // he stays on the rope, and it is tried again
    g_cut = true;
    g_placing_until = now + 500.0;
}

void RopeTick(const fun::TickIn& in, const Sam& sam, const Body& b, bool rule, Snap& s) noexcept {
    const double now = in.now_ms;
    const float dt = g_have_last ? static_cast<float>(std::clamp((now - g_last_ms) / 1000.0, 0.0, 1.0)) : 0.0f;
    const bool swim = g_p.last.mode == 5, air = g_air.Get(), falls = g_p.last.mode == 2 || g_p.last.mode == 3;
    const bool braced = g_braced.Step((b.buttons & kBrace) == kBrace, now);
    if (g_test.on && g_test.walk_until > now)
        for (int i = 0; i < 2; ++i) g_test.at[i] += g_test.walk_v * g_test.dir[i] * dt;
    int near_p[2] = {-1, -1};
    if (!g_test.on) roster::Neighbours(fun::Me(), &near_p[0], &near_p[1]);

    const char* const taken = Taken(sam, now);
    if (std::strcmp(taken, g_taken) != 0) Log("[tether] the game moves our Sam: %s", taken[0] ? taken : "no longer");
    g_taken = taken;
    const bool gate = !taken[0] && (g_test.on || fun::Active(fun::kBitTether));
    // Whoever hangs is not let down for a menu of his own: while his game runs on under it, the rope holds him as before.
    const bool hang_gate = gate || (fun::R().On(fun::kBitTether) && InMenu() && !taken[0]);
    const bool can_hang = g_hang_ok && (saveguard::Active() || saveguard::GuestRefuseActive());
    const double me[3] = {in.pos[0], in.pos[1], in.pos[2] + kHipM};
    const float my_step = g_have_last ? static_cast<float>(T::Dist(me, g_last_at)) : 0.0f;
    const bool cut = g_cut;
    g_cut = false;
    int hung_on = -1;

    for (int i = 0; i < 2; ++i) {
        End& e = g_end[i];
        if (e.p != near_p[i]) e = End{}, e.p = near_p[i];  // somebody else stands there now
        const Him h = Look(i);
        T::Side& side = s.side[i];
        T::LinkIn li;
        li.now_ms = now, li.dt = dt;
        li.rule = g_test.on || rule, li.neighbour = h.there, li.fresh = h.fresh;
        li.my_gate = e.link.OnRope() ? hang_gate : gate, li.his_gate = h.gate;
        li.taken = taken[0] != 0;
        std::memcpy(li.me, me, sizeof(me));
        const double him[3] = {h.feet[0], h.feet[1], h.feet[2] + kHipM};
        if (h.there) {
            // The bend at an edge, while one of the two falls or hangs. No ground alone is not enough: whoever drifts down a river has
            // none either, and his rope would go by way of the bank he was swept from.
            const bool over = (air && falls) || e.link.OnRope() || h.on_rope;
            if (!over) e.bend.Reset(), e.next_look = 0;
            const bool above = me[2] > him[2];
            const double(&up)[3] = above ? me : him;
            const double(&low)[3] = above ? him : me;
            const double floor = above ? in.pos[2] : h.feet[2];
            if (over && now >= e.next_look && e.bend.Wants(up)) {
                e.next_look = now + 200.0;
                double at[3] = {};
                const bool found = T::FindEdge(up, low, floor, [&](double x, double y, double* z) noexcept { return GroundAt(x, y, floor, 2.0, z); }, at);
                e.bend.Look(found, at, up);
            }
            const double* const bend = e.bend.At(dt);
            e.bent = bend != nullptr;
            if (bend) std::memcpy(e.at, bend, sizeof(e.at));
            T::Aim(side, me, him, bend);
            const float soft = dt > 0.0f ? std::min(1.0f, dt / 0.08f) : 0.0f;
            if (e.have && dt > 0.0f) {
                li.his_step = e.leap.Step(static_cast<float>(T::Dist(h.feet, e.was)), dt);
                for (int k = 0; k < 2; ++k) e.vel[k] += (static_cast<float>((h.feet[k] - e.was[k]) / dt) - e.vel[k]) * soft;
                // (the way by an edge is longer all at once when the edge is found: nobody ran for that)
                if (e.bent == e.was_bent) e.d_rate += ((side.d - e.d) / dt - e.d_rate) * soft;
            }
            if (!h.fresh) e.leap.Reset();
            if (!h.fresh || li.his_step > 3.0f) e.vel[0] = e.vel[1] = e.d_rate = 0.0f;
            e.have = h.fresh;
            e.d = side.d;
            e.was_bent = e.bent;
            std::memcpy(e.was, h.feet, sizeof(e.was));
            std::memcpy(li.rope.hold, bend ? bend : him, sizeof(li.rope.hold));
            li.rope.bent = bend != nullptr;
            li.rope.rest = bend ? static_cast<float>(T::Dist(li.rope.hold, him)) : 0.0f;
        } else {
            e.have = e.bent = false;
        }
        li.d = side.d;
        li.his_len = h.len;
        li.cut = cut;
        li.my_step = my_step, li.my_speed = g_last_speed;
        li.his_hung = h.on_rope;
        li.airborne = air;
        li.falling = falls;
        li.drop = static_cast<float>(std::max(0.0, g_ground_z - in.pos[2]));
        li.vz = g_p.last.in[2];
        li.supports = h.supports;
        li.hang = g_test.on ? static_cast<T::HangMode>(g_test.hang) : can_hang ? T::HangMode::full : T::HangMode::none;
        li.triggers = (b.buttons & kBrace) == kBrace;
        e.falls = !h.ground || h.on_rope;
        e.out = e.link.Step(s.t, li);
        if (e.out.changed)
            Log("[tether] link %s: %s (p%d, len %.2f, way %.2f, %.2f m below his ground)", T::LinkName(e.out.state), e.out.why, g_test.on ? -1 : e.p, e.out.len, li.d, li.drop);
        if (h.ground && h.fresh && e.link.State() != T::Link::lower) e.stood = true, std::memcpy(e.ground, h.feet, sizeof(e.ground));
        if (e.out.held) hung_on = i;

        std::memcpy(s.him[i], him, sizeof(him));
        s.bent[i] = e.bent;
        std::memcpy(s.bend[i], e.at, sizeof(e.at));
        side.on = e.out.pull;
        side.len = e.out.len;
        side.mass = h.mass, side.exert = h.exert, side.resist = h.resist, side.e = h.e, side.hung = h.hangs;
        side.vel[0] = e.vel[0], side.vel[1] = e.vel[1];
        if (e.out.hang) s.hang = true, s.rope = e.out.rope;
    }

    // What goes through us: the detour works it out again where Sam is then
    s.me.mass = T::MassOf(gear::OwnCargoKg(), b.load);
    s.me.braced = braced, s.me.swim = swim;
    for (int i = 0; i < 2; ++i) {
        s.me.stick[i] = now < g_dazed_until ? 0.0f : b.stick[i];
        s.me.pull[i] = g_p.last.pull[i], s.me.tight[i] = g_p.last.tight[i];
    }
    g_loads = T::Weigh(s.t, s.me, s.side, hung_on);
    for (int i = 0; i < 2; ++i) g_end[i].e = s.side[i].on ? g_loads.e[i] : 0.0f;

    // The yank: his run ended our slack
    const fun::Rule& r = fun::R();
    for (int i = 0; i < 2; ++i) {
        End& e = g_end[i];
        if (!s.side[i].on) {
            e.yank.Reset();
            continue;
        }
        const float his = e.vel[0] * s.side[i].n[0] + e.vel[1] * s.side[i].n[1];  // n points to him
        if (e.yank.Step(s.t, g_loads.e[i], e.d_rate, his, now)) e.yank_v = e.d_rate, e.yank_his = his;
        if (!e.yank.Due(now)) continue;
        // (whoever goes over an edge needs a friend who stands: that one is dragged, not tripped)
        const char* why = braced ? "braced" : e.falls ? "he fell, he did not run" : air || swim || g_p.last.mode != 1 ? "not on his feet" : !r.stumble || r.strength == 0 ? "no stumble in this rule" : "";
        bool fell = false;
        if (!why[0]) fell = React(sam, kStumble, &why);
        if (fell) ++g_stumbles, g_dazed_until = now + 1500.0;  // whoever falls pulls nobody
        Log("[tether] yank: the rope snapped tight at %.1f m/s (his part %.1f): %s", e.yank_v, e.yank_his, fell ? "he stumbles" : why);
    }

    // The hang, for the log: how deep, how hard the rope caught him
    const bool on_rope = g_end[0].link.OnRope() || g_end[1].link.OnRope();
    if (hung_on >= 0) {
        if (g_hang_hit < 0) {
            ++g_hangs;
            g_hang_hit = std::fabs(g_p.last.in[2]);
            g_hang_top = g_hang_low = me[2];
        }
        g_hang_low = std::min(g_hang_low, me[2]);
    } else if (g_hang_hit >= 0) {
        Log("[tether] hang #%u: depth %.2f, caught at %.1f m/s, health %.1f, the game's writes to it dropped %u", g_hangs, g_hang_top - g_hang_low, g_hang_hit, b.health, ride::FallGuardBlocked());
        g_hang_hit = -1;
    }
    // The window for his health: while he is on the rope and until he has stood for a while
    if (on_rope && !g_test.bare) g_guard_until = std::max(g_guard_until, now + 2500.0);
    g_on_rope.store(on_rope, std::memory_order_relaxed);
    saveguard::SetRopeState(on_rope || now < g_placing_until);
    for (End& e : g_end) {
        if (!e.link.OnRope() || (fun::OwnState() & fun::kStfDown)) continue;  // whoever is down goes where the game sends him
        if (saveguard::RopeWantsOff()) PutBeside(e, me, now, "the game saves");
        else if (e.out.rescue) PutBeside(e, me, now, e.out.state == T::Link::hang ? "up at the edge" : "the rope got him no further");
    }

    // For the others (FillFrame)
    g_told = !g_test.on;
    g_mass = T::KgOut(s.me.mass);
    g_state = static_cast<std::uint16_t>((air || swim ? 0 : fun::kStfGrounded) | (braced ? fun::kStfBraced : 0) | (hung_on >= 0 ? fun::kStfHung : 0) | (hung_on == 0 ? fun::kStfHeldPrev : 0) |
                                         (hung_on == 1 ? fun::kStfHeldNext : 0) | (gate ? 0 : fun::kStfSuspended) | (swim ? fun::kStfSwim : 0));
    for (const End& e : g_end) g_10.e = std::max(g_10.e, e.e);
    if (now - g_10.from >= (automation::Enabled() || g_dev ? 10000.0 : 60000.0)) {
        if (g_10.taut)
            Log("[tether] %.0f s: gap max %.2f mean %.2f, taut %.0f %%, e max %.2f, drag max %.2f, jolt max %.2f, mass %.0f kg; so far stumbles %u, hangs %u", (now - g_10.from) / 1000.0, g_10.gap,
                g_10.gap_sum / g_10.n, 100.0 * g_10.taut / g_10.n, g_10.e, g_10.drag, g_10.jolt, s.me.mass, g_stumbles, g_hangs);
        g_10 = Tenth{};
        g_10.from = now;
    }
    g_last_speed = dt > 0.0f ? my_step / dt : g_last_speed;
    std::memcpy(g_last_at, me, sizeof(me));
}

void SetTune() noexcept {
    const fun::Rule& r = fun::R();
    g_tune = T::Preset(r.strength, g_test.length > 0 ? g_test.length : static_cast<float>(r.rope_m));
    if (g_dev_tune[0]) T::ApplyDevTune(g_tune, g_dev_tune);
    if (g_test.length > 0) g_tune.length = g_test.length;
}

}  // namespace

void Install(const Config& cfg, const char* dev_tune) noexcept {
    g_dev = cfg.dev_tools;
    constexpr int kOurs = static_cast<int>(fun::Mask(fun::kBitTether) | fun::Mask(fun::kBitMoon));
    const auto on = [&](const char* key) {
        const auto it = cfg.fun.find(key);
        return it != cfg.fun.end() && it->second != 0;
    };
    if (dev_tune && *dev_tune) {
        T::Tune t;
        if (T::ApplyDevTune(t, dev_tune)) std::snprintf(g_dev_tune, sizeof(g_dev_tune), "%s", dev_tune), Log("[tether] dev tune: %s", g_dev_tune);
        else Log("[tether] fun_dev_tune not understood: %s", dev_tune);
    }
    // Hooks go in while the game starts: MinHook stops every thread for it. A guest whose launcher did not know the host's modes gets
    // hers at her title screen (Tick).
    g_wanted = (cfg.role == Role::host && (on("fun_tether") || on("fun_moon"))) || (cfg.role != Role::host && (cfg.fun_expected & kOurs) != 0);
    if (g_wanted) HookNow(cfg.role == Role::host ? on("fun_tether") : (cfg.fun_expected & static_cast<int>(fun::Mask(fun::kBitTether))) != 0);
}

void Tick(const fun::TickIn& in) noexcept {
    if (g_stopped) return;
    if (!g_hooked.load(std::memory_order_relaxed)) {
        const fun::Rule& r = fun::R();
        if (g_bad || in.host || !(r.On(fun::kBitTether) || r.On(fun::kBitMoon))) return;
        game::Entity* e = nullptr;
        if (in.sam || game::TryGetLocalPlayer(&e)) {
            if (!g_waiting) g_waiting = true, Log("[tether] waiting for the next load to arm: the host's rule came while this game was being played");
            return;
        }
        if (!HookNow(r.On(fun::kBitTether))) return;
    }
    const double now = in.now_ms;
    const bool moon = fun::Active(fun::kBitMoon), rule = fun::R().On(fun::kBitTether);
    const bool rope = rule || g_test.on || OnRope();  // who hangs is let down first, whatever became of the rule
    if (g_test.push_until <= now) g_test.push = 0;
    if (g_test.lean_until <= now) g_test.lean = 0;
    if (!moon && !rope && !g_test.Any()) {
        if (g_mover.load(std::memory_order_relaxed)) Rest("nothing asks for it");
        return;
    }
    const Sam sam = Resolve(in);
    if (!sam.ok) {
        if (OnRope() && in.sam && in.sam == g_sam_was && !game::LoadOrSetup(nullptr, nullptr)) {
            g_have_last = false;  // he sleeps in a menu while he hangs, and hangs on when it closes
            if (g_stood_since <= 0) g_stood_since = now;
            return;
        }
        const bool was = g_mover.load(std::memory_order_relaxed) != 0;
        Rest(sam.why);
        if (was) Log("[tether] at rest: %s", sam.why);
        return;
    }
    if (g_sam_was != in.sam) {
        if (g_sam_was) Rest("another Sam");
        g_sam_was = in.sam;
    }
    if (StandsStill()) {  // the same in the map, where he stays awake
        g_have_last = false;
        if (g_stood_since <= 0) g_stood_since = now, Log("[tether] he hangs, and a menu is open: the rope waits for it");
        return;
    }
    if (g_stood_since > 0) {
        for (End& e : g_end) e.link.Stood(now - g_stood_since);
        Log("[tether] the menu is closed after %.1f s: he hangs on", (now - g_stood_since) / 1000.0);
        g_stood_since = 0;
    }
    const Body b = ReadBody(sam);
    Drain(now, b);
    if (!OnRope()) SetTune();
    Snap s;
    s.made_ms = now;
    s.t = g_tune;
    s.watch = true;
    s.moon = moon ? std::clamp(static_cast<float>(fun::R().moon_pct) / 100.0f, 0.05f, 1.0f) : 1.0f;
    s.push[0] = g_test.push * g_test.dir[0], s.push[1] = g_test.push * g_test.dir[1];
    const bool air = g_air.Step(b.ground == 0 && g_p.last.mode != 5, now);
    if (b.ground || g_p.last.mode == 5) g_ground_z = in.pos[2];
    if (rope) RopeTick(in, sam, b, rule, s);
    else g_told = false;
    // A fall on the moon costs nothing: the game counts how deep it went, not how slow. (Not without end: in a bottomless place its own rules must win.)
    if (moon && air && g_ground_z - in.pos[2] > 2.0) {
        if (g_moon_since <= 0) g_moon_since = now;
        if (now - g_moon_since < kMoonGuardMs) g_guard_until = std::max(g_guard_until, now + 700.0);
    } else if (!air) {
        g_moon_since = 0;
    }
    if (g_guard_until > now) ride::FallGuard(sam.ent, g_guard_until - now);
    s.epoch = g_epoch;
    float lean = 0;
    if (g_test.lean != 0 && mem::Rd(sam.param + kPcLeanAdd, lean))
        *reinterpret_cast<volatile float*>(sam.param + kPcLeanAdd) = lean + g_test.lean;  // taken and zeroed by each balance update
    g_snap.Write(s);
    if (g_mover.exchange(sam.mover, std::memory_order_acq_rel) != sam.mover) Log("[tether] at work on our Sam's mover");
    g_rest[0] = 0;
    g_last_ms = now;
    g_have_last = rope;
}

// The others hear of our side of the rope in every frame while the rule has it; a game in which the rope cannot work (no detour, no
// Sam) says that it rests, and nobody is pulled by us.
void FillFrame(fun::StfFrame& f) noexcept {
    if (!g_told) {
        f.state |= fun::kStfSuspended;
        return;
    }
    f.state |= g_state;
    f.mass = g_mass;
    for (int i = 0; i < 2; ++i) {
        const End& e = g_end[i];
        fun::StfSide& s = i ? f.next : f.prev;
        s.exert = T::KgOut(g_loads.exert[i]), s.resist = T::KgOut(g_loads.resist[i]);
        s.len_cm = T::CmOut(e.out.own);
        s.link = static_cast<std::uint8_t>(e.out.state);
        s.e = T::FracOut(e.e);
        if (e.bent && T::Tied(e.out.state) && !f.wrap_side) {
            f.wrap_side = static_cast<std::uint8_t>(i + 1);
            for (int k = 0; k < 3; ++k) f.wrap[k] = static_cast<std::int16_t>(std::clamp((e.at[k] - g_last_at[k]) * 100.0, -32000.0, 32000.0));
        }
    }
}

bool OnRope() noexcept { return g_on_rope.load(std::memory_order_relaxed); }

RopeState Rope(unsigned side) noexcept {
    RopeState s;
    if (side > 1 || !g_hooked.load(std::memory_order_relaxed) || g_stopped) return s;
    s.is = RopeState::Is::rests;
    const End& e = g_end[side];
    if (!g_mover.load(std::memory_order_relaxed) || e.p < 0) return s;
    s.p = static_cast<unsigned>(e.p);
    if (e.out.state == T::Link::parted) s.is = RopeState::Is::parted;
    if (!T::Tied(e.out.state)) return s;
    s.is = RopeState::Is::tied;
    s.len = e.out.len;
    s.e = e.out.held ? 1.0f : e.e;
    // Let down, he hangs from the last good place, wherever the partner is by now.
    s.bent = e.out.hang ? e.out.rope.bent : e.bent;
    std::memcpy(s.bend, e.out.hang ? e.out.rope.hold : e.at, sizeof(s.bend));
    return s;
}

void EmergencyStop() noexcept {
    g_stopped = true;
    g_mover.store(0, std::memory_order_release);
    g_on_rope.store(false, std::memory_order_relaxed);
    g_told = false;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Log("[tether] status: %s, %s; calls %u, changed %u, clipped %u, refused %u, passed on: old %u, mode %u, dt %u, busy %u; hangs %u, health writes dropped %u",
            g_hooked.load() ? "armed" : g_bad ? "off (byte checks)" : "not armed", g_mover.load() ? "at work" : "at rest", g_n.calls.load(), g_n.changed.load(), g_n.clipped.load(),
            g_n.refused.load(), g_n.passed_old.load(), g_n.passed_mode.load(), g_n.passed_dt.load(), g_n.passed_busy.load(), g_hangs, ride::FallGuardBlocked());
        for (int i = 0; i < 2; ++i) {
            const End& e = g_end[i];
            if (e.p < 0 && !(g_test.on && i == 1)) continue;
            if (e.bent) Log("[tether] status: p%d the rope lies over an edge at %.2f %.2f %.2f", e.p, e.at[0], e.at[1], e.at[2]);
            Log("[tether] status: p%d link %s (%s), len %.2f, way %.2f, e %.2f, pulls %.0f holds %.0f kg; our drag %.2f m/s, mass %.1f kg, stumbles %u", e.p, T::LinkName(e.out.state), e.out.why,
                e.out.len, e.d, e.e, g_loads.exert[i], g_loads.resist[i], std::hypot(g_p.last.pull[0], g_p.last.pull[1]), g_mass / 10.0, g_stumbles);
        }
        std::snprintf(msg, cap, "tether: %s, %s", g_hooked.load() ? "armed" : "not armed", g_mover.load() ? "at work" : "at rest");
        return true;
    }
    if (!automation::Enabled() && !g_dev) return std::snprintf(msg, cap, "tether %d: hidden runs or dev tools only", op), false;
    if (!g_hooked.load()) return std::snprintf(msg, cap, "tether %d: not armed (fun_tether, fun_moon or fun_expected at the start)", op), false;
    game::Entity* e = nullptr;
    game::WorldPosition p{};
    const bool here = game::TryGetLocalPlayer(&e) && e && mem::Rd(reinterpret_cast<std::uintptr_t>(e) + kEntPos, p);
    const double now = link::NowMsPrecise();
    switch (op) {
        case 1:
            if (!here) return std::snprintf(msg, cap, "tether 1: no Sam"), false;
            g_test.on = true;
            g_test.at[0] = p.x + v[1], g_test.at[1] = p.y, g_test.at[2] = p.z + v[2];
            g_test.walk_until = 0;
            Log("[tether] test partner at %.2f %.2f %.2f (Sam at %.2f %.2f %.2f)", g_test.at[0], g_test.at[1], g_test.at[2], p.x, p.y, p.z);
            return std::snprintf(msg, cap, "tether: a partner %.1f m east, %.1f m up", v[1], v[2]), true;
        case 2:
            g_test.length = static_cast<float>(std::clamp(v[1], 0.0, 60.0));
            return std::snprintf(msg, cap, "tether: length %.1f", g_test.length), true;
        case 3:
            g_test.push = static_cast<float>(std::clamp(v[1], -8.0, 8.0));
            g_test.push_until = now + std::clamp(v[2], 0.0, 30.0) * 1000.0;
            Log("[tether] push %.2f m/s toward (%.2f, %.2f) for %.1f s from %.3f %.3f %.3f", g_test.push, g_test.dir[0], g_test.dir[1], v[2], p.x, p.y, p.z);
            return std::snprintf(msg, cap, "tether: push %.1f m/s", g_test.push), true;
        case 4:
            g_test.lean = static_cast<float>(std::clamp(v[1], -30.0, 30.0));
            g_test.lean_until = now + std::clamp(v[2], 0.0, 30.0) * 1000.0;
            return std::snprintf(msg, cap, "tether: lean %.1f", g_test.lean), true;
        case 5: {
            fun::TickIn in;
            in.sam = e, in.sam_ok = here;
            const Sam sam = Resolve(in);
            const char* why = sam.why;
            const int reason = v[1] != 0 ? static_cast<int>(v[1]) : kStumble;
            const bool ok = sam.ok && React(sam, reason, &why);
            Log("[tether] reaction 0x%X asked: %s", reason, ok ? "ok" : why);
            return std::snprintf(msg, cap, "tether: reaction 0x%X %s", reason, ok ? "asked" : why), ok;
        }
        case 6:
            g_test.probe = v[1] != 0;
            g_test.trace_ms = std::clamp(v[2], 0.0, 1000.0);
            return std::snprintf(msg, cap, "tether: probe %s", g_test.probe ? "on" : "off"), true;
        case 7:
            g_test.pose = v[1] == 1 ? Pose::pulls : v[1] == 2 ? Pose::hangs : Pose::stands;
            return std::snprintf(msg, cap, "tether: the partner %s", g_test.pose == Pose::pulls ? "pulls" : g_test.pose == Pose::hangs ? "hangs" : "stands"), true;
        case 8:
            g_test = Test{};
            return std::snprintf(msg, cap, "tether: test over"), true;
        case 9:
            g_test.hang = std::clamp(static_cast<int>(v[1]), 0, g_hang_ok ? 2 : 0);
            g_test.bare = v[2] != 0;
            return std::snprintf(msg, cap, "tether: a fall %s%s", g_test.hang == 2 ? "is held" : g_test.hang == 1 ? "is let down" : "is not held", g_test.bare ? ", without the health window" : ""), true;
        case 10:
            g_test.walk_v = std::clamp(v[1], -5.0, 5.0);
            g_test.walk_until = now + std::clamp(v[2], 0.0, 60.0) * 1000.0;
            return std::snprintf(msg, cap, "tether: the partner walks %.1f m/s", g_test.walk_v), true;
        case 11: {
            if (!here) return std::snprintf(msg, cap, "tether 11: no Sam"), false;
            const double me[3] = {p.x, p.y, p.z};
            Ledge l;
            if (!FindLedge(me, std::max(v[1], 2.0), v[2] > 0 ? v[2] : 40.0, l)) {
                Log("[tether] no edge with a fall of %.0f m around %.1f %.1f %.1f (%u of %u rays found ground)", v[1], p.x, p.y, p.z, l.hits, l.rays);
                return std::snprintf(msg, cap, "tether: no such edge here"), false;
            }
            g_test.dir[0] = l.dir[0], g_test.dir[1] = l.dir[1];
            char why[96] = "";
            const bool ok = game::TeleportLocalPlayerFacing(l.at[0], l.at[1], l.at[2], l.dir[0], l.dir[1], game::TeleportMode::place, why, sizeof(why));
            g_cut = true;
            Log("[tether] an edge toward (%.0f, %.0f) with a fall of %.1f m; Sam put before it at %.1f %.1f %.1f: %s", l.dir[0], l.dir[1], l.fall, l.at[0], l.at[1], l.at[2], ok ? "ok" : why);
            return std::snprintf(msg, cap, "tether: an edge, %.1f m", l.fall), ok;
        }
        case 12: {  // what the game does with him now: its actions that run
            fun::TickIn in;
            in.sam = e, in.sam_ok = here;
            const Sam sam = Resolve(in);
            char ids[160] = "";
            std::size_t n = 0;
            for (int i = 1; sam.ok && i < 0x64 && n < sizeof(ids); ++i)
                if (ActionRuns(sam, i)) n += static_cast<std::size_t>(std::max(0, std::snprintf(ids + n, sizeof(ids) - n, " 0x%02X", i)));
            Log("[tether] his actions:%s; mode %u, %s; %s", ids[0] ? ids : " none", g_p.last.mode, g_p.last.ground ? "ground" : "no ground", g_taken[0] ? g_taken : "his own");
            return std::snprintf(msg, cap, "tether: his actions%s", ids), true;
        }
        default: break;
    }
    return std::snprintf(msg, cap, "tether: 0 to 12 (docs/debug-actions.md)"), false;
}

}  // namespace st::tether
