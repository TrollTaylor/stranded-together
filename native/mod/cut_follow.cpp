// Round 33 S3: the guest plays the host's cutscenes. See cut_follow.hpp and docs/coop-session.md "Cutscenes together".
#include "cut_follow.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "cut_diff.hpp"
#include "cut_mirror.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "move_fade.hpp"
#include "native_ui.hpp"
#include "notice_rules.hpp"
#include "online_gate.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "ride_together.hpp"
#include "room_rules.hpp"
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_lock.hpp"
#include "story_state.hpp"
#include "order_relay.hpp"
#include "visit.hpp"

namespace st::cutfollow {
namespace {
namespace mem = partner::mem;
namespace R = scenerules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
// The same prologues story_jump.cpp checks (kSites) before it calls them. DSNotifyStartSequence(obj, u32 flags): the gs 0x40
// request (obj null: the id 0xDEADBEEF). The SequenceNetwork Start(inst): only an idle network ([+0x68] i32, [+0xD8], [+0xE0]
// all zero) is started: +0x1A7 = 1, +0x1F1 = 0, then its entity (+0xC8) woken (a tail jump to 0x14235BF60).
constexpr std::uintptr_t kNotifyStart = 0x1433CA200;
constexpr std::uintptr_t kNetStart = 0x1424E8520;
constexpr char kNotifySig[] = "48 8B 05 ?? ?? ?? ?? 48 85 C9 74 06 44 8B 49 20 EB 08 33 D2 41 B9 EF BE AD DE 48 8B 48 08 44 8B C2 48 83 C1 70";
constexpr char kNetStartSig[] = "48 85 C9 74 3B 83 79 68 00 75 35 48 83 B9 D8 00 00 00 00 75 2B 48 83 B9 E0 00 00 00 00 75 21 C6 81 A7 01 00 00 01 C6 81 F1 01 00 00 00";
constexpr std::uintptr_t kNetRes = 0x50, kNetResGuid = 0x8, kNetBusyA = 0x68, kNetBusyB = 0xD8, kNetBusyC = 0xE0;
constexpr std::uintptr_t kEntPos = 0xC8;  // the local player's WorldTransform (position doubles)
// Character choice D5 i: how long a pull or a follow start counts as a cutscene before the game's own flags take over (they
// rose 0.03-0.11 s after it in the runs); a trigger that never fires gives the player's character back after this and the hold.
constexpr double kForceCutMs = 1500;
// GitHub issue #2: the FactDatabase bool set (db, ctx GUID*, fact, u8), the guest's relay detour; story_jump checks the same
// prologue (kFCutFact) and calls it for its own sets. Its first 10 bytes (push rbx / rbp / rsi / r14, sub rsp 0x58) hold no
// rip-relative operand, so the trampoline is a plain copy.
constexpr std::uintptr_t kBoolSet = 0x141AFD260;
constexpr char kBoolSetSig[] = "40 53 55 56 41 56 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8D 59 18 44 88 4C 24 38";

// Both pass every argument register through (a void function's rax is ignored by its callers).
using Pass4 = std::uint64_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t);
Pass4 o_notify = nullptr, o_start = nullptr;

struct Cfg {
    int role = 0;          // 1 host, 2 guest, 0 other
    bool on = false;       // cut_follow for this role (host_save=1, cutscene_sync=1, cut_follow=1)
    bool host_hooks = false;
    bool relay = false;    // issue #2: cut_relay=1
    int relay_wait_s = 120;
    bool pull = false;     // issue #2, the pull: cut_pull=1 (both roles)
    int pull_fire_s = 5;
    double pull_lead_m = 0.75, pull_max_m = 0;
    int stream_s = 15;     // cut_follow_stream_s
    int rows = storycat::kRowsDefault;  // issue #2 stage 2: cut_rows (storycat::DemoInRows)
    bool pull_kind1 = true;  // issue #2 stage 3: cut_pull_kind1 (the kind 1 pull by runtime root)
    int pull_root_ms = 3000;  // cut_pull_root_ms
    bool active_gate = false;  // issue #2 r5 stage 2: cut_active_gate (the Scene activation predicate)
    bool follow_back = false;  // issue #2 r5 stage 2: cut_follow_back (the put-back after a held follow's own teleport)
    bool resync = false;       // issue #2 r5 stage 3: cut_resync (the guest: the containment, RESYNC, the stuck-copy escape)
    bool resync_all = false;   // ... cut_resync_all in a hidden run (every followed cutscene asks)
    int stuck_s = R::kCutStuckDefaultS;  // ... cut_resync_stuck_s (0: log only)
    bool force = false;        // issue #2 r5 stage 5: cut_force (the guest: route R2, the Scene condition-cache override)
    int area_s = 0;            // issue #2 r5 stage 6: cut_follow_area_s (the area-arrival window; 0: as before)
    bool arm_script = false;   // issue #2 r5 stage 7: cut_arm_script (the guest: her script-set rows' sets held too)
    int relay_script_s = R::kRelayScriptDefaultS;  // ... cut_relay_script_s (their short hold; the host: his pull's wait for one)
    bool pull_beats = false;   // issue #2 extra D4: cut_pull_beats (the cs5x-cs7x beats pulled both ways)
    bool arm_beats = false;    // issue #2 extra D4 review fix: cut_arm_beats (with arm_script and pull_beats: rows 189-194 held)
    int short_s = 0;           // GitHub issue #27: cut_short_s (a shorter cutscene moves nobody; 0 off)
    double follow_max_m = 0;   // review fix (#27): cut_follow_max_m (the plan's teleport from at most this far; 0 no limit)
    bool dead = false;         // round 18 (B1): cut_dead_escape (0: the dead copy logged only)
    int dead_test = 0;         // ... cut_dead_test in a hidden run (the guest)
    bool black = false;        // round 18 (B2c): cut_black_lift (0: the black screen logged only)
    bool black_test = false;   // ... cut_black_test in a hidden run (the guest)
    bool dev = false;          // dev_tools=1 (the cut_req action's act)
    bool room_own = false;     // v1.5.3: cut_room_own (the private room's rows are never armed)
    bool void_back = false;    // v1.5.3: cut_void_back (the guest: back from the world's origin)
    bool plan_late = false;    // v1.5.3: cut_plan_late (the host: R::PlanReopenIn::late_fact)
    bool stall = false;        // round 19 (B2): cut_stall_rescue (0: its soft triggers logged only, the 3 s window, no re-open)
} g_cfg;
bool g_installed = false;

// ---------------------------------------------------------------- the host's detours (any thread): a locked queue
// Review fix: every event is stamped where it happens (link::NowMsPrecise, the tick's own clock), and story_cut's play fact
// start comes through the same queue, so the plan sees the starts in the order they happened.
enum class EvType : std::uint8_t { start, notify, fact };
struct HookEv {
    EvType type = EvType::start;
    double at = 0;           // link::NowMsPrecise when it happened
    std::uintptr_t obj = 0;  // the network instance (start, fact) / the notice's object (notify)
    bool idle = false;       // start: the network was idle (the Start starts it)
    std::uint8_t guid[16] = {};
    std::uint8_t play[16] = {};  // fact: the play fact
};
SRWLOCK g_ev_lock = SRWLOCK_INIT;
HookEv g_ev[16];
int g_ev_n = 0;
volatile LONG g_ev_lost = 0;
void PushEv(const HookEv& e) noexcept {
    AcquireSRWLockExclusive(&g_ev_lock);
    if (g_ev_n < 16) g_ev[g_ev_n++] = e;
    else InterlockedIncrement(&g_ev_lost);
    ReleaseSRWLockExclusive(&g_ev_lock);
}
int TakeEv(HookEv (&out)[16]) noexcept {
    AcquireSRWLockExclusive(&g_ev_lock);
    const int n = g_ev_n;
    for (int i = 0; i < n; ++i) out[i] = g_ev[i];
    g_ev_n = 0;
    ReleaseSRWLockExclusive(&g_ev_lock);
    return n;
}

std::uint64_t H_notify(std::uintptr_t obj, std::uintptr_t flags, std::uintptr_t a3, std::uintptr_t a4) {
    const std::uint64_t r = o_notify(obj, flags, a3, a4);
    HookEv e;
    e.type = EvType::notify;
    e.at = link::NowMsPrecise();
    e.obj = obj;
    PushEv(e);
    return r;
}
std::uint64_t H_start(std::uintptr_t inst, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t a4) {
    // the reads are fault-free (ReadProcessMemory): a bad instance is the original's business
    HookEv e;
    e.type = EvType::start;
    e.at = link::NowMsPrecise();
    e.obj = inst;
    std::int32_t busy_a = 1;
    std::uint64_t busy_b = 1, busy_c = 1, res = 0;
    if (inst && mem::Rd(inst + kNetBusyA, busy_a) && mem::Rd(inst + kNetBusyB, busy_b) && mem::Rd(inst + kNetBusyC, busy_c))
        e.idle = busy_a == 0 && busy_b == 0 && busy_c == 0;
    if (inst && mem::Rd(inst + kNetRes, res) && res) mem::Read(res + kNetResGuid, e.guid, 16);
    const std::uint64_t r = o_start(inst, a2, a3, a4);
    PushEv(e);
    return r;
}

// ---------------------------------------------------------------- the host's plan (game thread)
// The starts seen lately (review fix: a list, not the last one; PickPlanStart chooses the one that names the cutscene).
struct HostStart {
    R::PlanCand c;  // at, kind, catalogue row, still running
    std::uintptr_t inst = 0;
    std::uint8_t net[16] = {}, play[16] = {};
};
constexpr int kStarts = 8;
struct HostState {
    HostStart starts[kStarts];  // oldest first
    int n = 0;
    std::uint32_t cut_no = 0;   // the local cutscene being decided / decided
    double begin_ms = 0;
    bool decided = true;
    std::uint32_t notices = 0;  // DSNotifyStartSequence calls since the last plan (the log of a cutscene with no start)
    std::uint32_t plan_cut_no = 0;  // the local cutscene a plan was sent for (its linked window is kFollowLinkWindowMs)
    std::uint32_t plans = 0;
    // issue #2 (scenerules::PlanReopen): the decision's time and demo segment, this cut's re-open, its sent plan, a failed send
    double decided_ms = 0;
    std::uint32_t decided_seg = 0, reopen_seg = 0;
    bool reopened = false, plan_sent = false, send_failed = false, retried = false;
    // issue #2 (3e): the catalogue rows this cut's plans named (at most one plan per network per cut)
    int planned[4] = {-1, -1, -1, -1};
    int planned_n = 0;
} g_host;
bool PlannedThisCut(int row) noexcept {
    for (int i = 0; i < g_host.planned_n; ++i)
        if (g_host.planned[i] == row) return true;
    return false;
}

void Guid(const std::uint8_t (&g)[16], char* out, std::size_t cap) noexcept { R::GuidText(g, out, cap); }

bool LocalPos(double out[3]) noexcept {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    return mem::Read(reinterpret_cast<std::uintptr_t>(e) + kEntPos, out, 3 * sizeof(double));
}

void AddStart(const HostStart& s) noexcept {
    if (g_host.n == kStarts) {
        for (int i = 1; i < kStarts; ++i) g_host.starts[i - 1] = g_host.starts[i];
        --g_host.n;
    }
    g_host.starts[g_host.n++] = s;
}
// Drops the starts no cutscene can take any more (older than the play fact window and the late window), and those at or
// before `upto` (a plan was made of them; upto 0: none).
void DropStarts(double now, double upto) noexcept {
    int k = 0;
    for (int i = 0; i < g_host.n; ++i) {
        const HostStart& s = g_host.starts[i];
        if (s.c.at < now - R::kCutPlanMatchMs - R::kCutPlanLateMs || (upto > 0 && s.c.at <= upto)) continue;
        g_host.starts[k++] = s;
    }
    g_host.n = k;
}
// An idle start's network still runs: its instance holds the same network and is no longer idle.
bool StillRuns(const HostStart& s) noexcept {
    std::int32_t a = 0;
    std::uint64_t b = 0, c = 0, res = 0;
    std::uint8_t g[16] = {};
    if (!s.inst || !mem::Rd(s.inst + kNetRes, res) || !res || !mem::Read(res + kNetResGuid, g, 16) || std::memcmp(g, s.net, 16) != 0) return false;
    if (!mem::Rd(s.inst + kNetBusyA, a) || !mem::Rd(s.inst + kNetBusyB, b) || !mem::Rd(s.inst + kNetBusyC, c)) return false;
    return !(a == 0 && b == 0 && c == 0);
}

void HostTick(double now) noexcept {
    HookEv ev[16];
    const int n = TakeEv(ev);
    for (int i = 0; i < n; ++i) {
        if (ev[i].type == EvType::notify) {
            ++g_host.notices;
            continue;
        }
        if (ev[i].type == EvType::start && (!ev[i].idle || R::GuidZero(ev[i].guid))) continue;  // a busy network's Start does nothing
        HostStart s;
        s.c.at = ev[i].at > 0 ? ev[i].at : now;
        s.c.kind = ev[i].type == EvType::fact ? R::kPlanFact : R::kPlanIdle;
        s.inst = ev[i].obj;
        std::memcpy(s.net, ev[i].guid, 16);
        std::memcpy(s.play, ev[i].play, 16);
        s.c.row = storycat::FindDemoNet(s.net, s.c.kind == R::kPlanFact ? s.play : nullptr, g_cfg.rows);
        AddStart(s);
    }
    if (const LONG lost = InterlockedExchange(&g_ev_lost, 0)) Log("[scene] cut follow: %ld detour events dropped (queue full)", lost);
    const scene::CutSync cs = scene::GetCutSync();
    if (cs.kind != 0 && cs.cut_no != g_host.cut_no) {
        g_host.cut_no = cs.cut_no;
        g_host.begin_ms = cs.begin_ms > 0 ? cs.begin_ms : now;
        g_host.decided = false;
        g_host.decided_seg = cs.seg_no;
        g_host.reopened = g_host.plan_sent = g_host.send_failed = g_host.retried = false;
        g_host.planned_n = 0;
    }
    if (g_host.decided) {
        // issue #2: an in-game cutscene that ran on into its demo (one cut), or a catalogued play fact after the decision
        R::PlanReopenIn ri;
        ri.decided = true;
        ri.cut_on = cs.kind != 0 && cs.cut_no == g_host.cut_no;
        ri.plan_sent = g_host.plan_sent;
        ri.seg_no = cs.seg_no;
        ri.decided_seg = g_host.decided_seg;
        ri.reopen_seg = g_host.reopen_seg;
        ri.reopened = g_host.reopened;
        ri.seg_ms = cs.seg_ms;
        // 3e: once a plan went out, only a start of a network no plan of this cut named counts
        for (int i = 0; i < g_host.n; ++i) {
            const R::PlanCand& c = g_host.starts[i].c;
            if (c.kind != R::kPlanFact || c.row < 0 || c.at <= ri.fact_at || (g_host.plan_sent && PlannedThisCut(c.row))) continue;
            ri.fact_at = c.at;
        }
        ri.fact_new_net = g_host.plan_sent && ri.fact_at > 0;
        ri.decided_ms = g_host.decided_ms;
        ri.begin_ms = g_host.begin_ms;
        ri.send_failed = g_host.send_failed && now - g_host.decided_ms > 1000;  // the link a second later
        ri.retried = g_host.retried;
        ri.late_fact = g_cfg.plan_late;
        const R::PlanReopenOut ro = R::PlanReopen(ri);
        if (ro.why == R::Reopen::none) return DropStarts(now, 0);
        if (ro.why == R::Reopen::retry) {
            g_host.retried = true;
            Log("[scene] cut follow: host cut #%u re-opened (the last CUTPLAN was not sent; one retry)", g_host.cut_no);
        } else {
            g_host.reopened = true;
            g_host.reopen_seg = cs.seg_no;
            Log("[scene] cut follow: host cut #%u re-opened (%s %.1f s after the %s)", g_host.cut_no, R::ReopenName(ro.why), ro.after_s,
                ro.why == R::Reopen::segment ? "cut" : "decision");
        }
        g_host.send_failed = false;
        g_host.begin_ms = ro.begin_ms;
        g_host.decided = false;
    }
    R::PlanCand c[kStarts];
    for (int i = 0; i < g_host.n; ++i) {
        HostStart& s = g_host.starts[i];
        if (s.c.kind == R::kPlanIdle) s.c.running = StillRuns(s);
        c[i] = s.c;
    }
    const R::PlanPick pick = R::PickPlanStart(c, g_host.n, g_host.begin_ms);
    const bool late = now - g_host.begin_ms > R::kCutPlanLateMs;
    if (pick.index >= 0) {
        const HostStart s = g_host.starts[pick.index];
        R::CutPlanMsg m;
        m.cut_no = g_host.cut_no;
        m.kind = s.c.kind;
        m.area = cs.area;
        std::memcpy(m.net, s.net, 16);
        std::memcpy(m.play, s.play, 16);
        double p[3] = {};
        const bool have_pos = LocalPos(p);
        if (have_pos)
            for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(p[k]);
        if (!have_pos && !late) return;  // the cutscene's player swap: read again next tick
        char nt[40], pt[40], how[64];
        Guid(m.net, nt, sizeof(nt));
        Guid(m.play, pt, sizeof(pt));
        if (m.kind == R::kPlanFact) std::snprintf(how, sizeof(how), "play fact %s", pt);
        else std::snprintf(how, sizeof(how), "idle start");
        char name[160];
        storycat::RootText(cs.guid, name, sizeof(name));
        const storycat::DemoRow* d = storycat::Demo(s.c.row);
        const char* why = nullptr;
        bool sent = false;
        if (!have_pos) why = "the host's position is not known";
        else if (!R::CutPlanOk(m)) why = "the plan is not valid";
        else {
            cutmirror::MirrorFlush(now, "before the CUTPLAN");  // issue #2 r5 stage 4: his facts reach her before the plan
            sent = scene::SendCutPlan(m, &why);
        }
        if (sent) {
            g_host.plan_cut_no = m.cut_no;
            ++g_host.plans;
            g_host.plan_sent = true;
            if (g_host.planned_n < 4) g_host.planned[g_host.planned_n++] = s.c.row;
        } else if (have_pos && R::CutPlanOk(m)) {
            g_host.send_failed = true;  // the link: one retry while the cut is on (PlanReopen)
        }
        Log("[scene] cut follow: host started network %s (%s) cut #%u: CUTPLAN %s%s%s; demo scene %s (row %d); root %s; area %u; Sam at %.1f %.1f %.1f", nt, how,
            m.cut_no, sent ? "sent" : "not sent (", sent ? "" : (why ? why : "?"), sent ? "" : ")", d ? d->name : "?", s.c.row, name,
            static_cast<unsigned>(m.area), m.pos[0], m.pos[1], m.pos[2]);
        DropStarts(now, s.c.at);
        g_host.notices = 0;
        g_host.decided = true;
        g_host.decided_ms = now;
        g_host.decided_seg = cs.seg_no;
        return;
    }
    if (late) {
        char name[160];
        storycat::RootText(cs.guid, name, sizeof(name));
        Log("[scene] cut follow: host cutscene #%u (root %s): no CUTPLAN: %s (%d starts seen, %u sequence notices; the mission's own play facts are not seen)",
            g_host.cut_no, name, pick.why, g_host.n, g_host.notices);
        g_host.notices = 0;
        g_host.decided = true;
        g_host.decided_ms = now;
        g_host.decided_seg = cs.seg_no;
        DropStarts(now, 0);
    }
}

// ---------------------------------------------------------------- issue #2: the guest's held trigger (the bool set detour)
// The detour (any thread; maybe inside another set's listener, the FactDatabase's critical section held): only atomics, the
// armed table's pointer compares and our own slot lock; no game memory read and no FactDatabase call. One slot: a second
// distinct fact passes through; the same fact again while held is kept back too (it is set to the same value later).
Pass4 o_boolset = nullptr;
std::atomic<bool> g_hold_open{false};
// The context is a GUID pointer that the database hashes by value, and callers may pass a copy of the Global GUID on their
// stack. Run 20261207-094552 kept the caller's pointer and replayed through it 32 s later: the fact read 0 after the replay and
// the network never left its wait loop. Run 20261207-095026 held only sets whose pointer was the static Global GUID and held
// nothing (the demo's set came through another pointer). So the detour compares the GUID's value (the callee reads those 16
// bytes anyway) and the replay always passes the static Global GUID. Read once before the detour goes in.
std::uint8_t g_global_guid[16] = {};
bool g_global_ok = false;
bool GlobalCtxArg(std::uintptr_t ctx) noexcept {
    return g_global_ok && ctx && std::memcmp(reinterpret_cast<const void*>(ctx), g_global_guid, 16) == 0;
}
struct HeldSlot {
    bool full = false;
    std::uintptr_t db = 0, ctx = 0, fact = 0;
    std::uint32_t again = 0;
    bool from_mirror = false;  // issue #2 r5 stage 4 (critic C16): set inside a fact mirror set (a listener's nested set)
};
SRWLOCK g_slot_lock = SRWLOCK_INIT;
HeldSlot g_slot;
std::uint64_t H_boolset(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact, std::uintptr_t v) {
    // issue #2 r5 stage 4 (critic C16): a fact mirror set passes exactly its own fact; a set it causes (a listener's) is held
    const std::uintptr_t mf = storyjump::MirrorSetting();
    if ((v & 0xFF) == 1 && g_hold_open.load(std::memory_order_acquire) && !storyjump::ModSetting() && !cutmirror::MirrorSetPasses(mf, fact) && storyjump::PlayFactArmed(fact) &&
        GlobalCtxArg(ctx)) {
        bool kept = false;
        AcquireSRWLockExclusive(&g_slot_lock);
        if (!g_slot.full) {
            g_slot.full = true;
            g_slot.db = db, g_slot.ctx = ctx, g_slot.fact = fact, g_slot.again = 0;
            g_slot.from_mirror = cutmirror::MirrorNested(mf, fact);
            kept = true;
        } else if (g_slot.fact == fact) {
            ++g_slot.again;
            kept = true;
        }
        ReleaseSRWLockExclusive(&g_slot_lock);
        if (kept) return 0;  // a void function: its callers ignore rax
    }
    return o_boolset(db, ctx, fact, v);
}
HeldSlot PeekSlot() noexcept {
    AcquireSRWLockExclusive(&g_slot_lock);
    const HeldSlot s = g_slot;
    ReleaseSRWLockExclusive(&g_slot_lock);
    return s;
}
void ClearSlot() noexcept {
    AcquireSRWLockExclusive(&g_slot_lock);
    g_slot = HeldSlot{};
    ReleaseSRWLockExclusive(&g_slot_lock);
}
void CallOriginalSet(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact, std::uint8_t v) { o_boolset(db, ctx, fact, v); }

// v1.5.3 (cut_void_back): where she last stood on her feet (4 times a second, never the void, never the private room), and the
// void she is in now
struct VoidState {
    bool have = false;
    double pos[3] = {}, face[2] = {0, 1};
    std::uint16_t area = R::kNoArea;
    std::uint32_t world = 0;
    double next = 0, since = 0;
    double land_until = 0;  // a placement's landing is watched until then (0: none)
    int tries = 0;
    std::uint32_t tries_world = 0;
    bool gave_up = false;
} g_void;

struct RelayState {
    bool hooked = false;  // the detour is in
    bool held = false;
    storyjump::HeldSet set;
    int row = -1;
    std::uint8_t net[16] = {}, play[16] = {};
    double held_at = 0;
    std::uint32_t ask_no = 0, world = 0;
    bool refused = false, answered = false;
    const char* plan_failed = nullptr;  // the host's plan for it could not start here (its hold reason)
    std::uint8_t here = 3, reason = 0;
    const char* gate_why = nullptr;  // the hold gate's last reason (its changes are logged)
    bool extended = false;           // 3c: kept past cut_relay_wait_s while the host's cutscene runs (logged once)
    bool from_mirror = false;        // issue #2 r5 stage 4 (critic C16): held inside a fact mirror set: no CUTASK, no pull
    bool script = false;             // issue #2 r5 stage 7: a script-set row (storycat::DemoScriptArm): held cut_relay_script_s only
    int hold_s = 120;                // its hold: cut_relay_wait_s, or the script row's (R::RelayHoldS)
} g_relay;
// issue #2 r5 stage 7 (cut_arm_script=1): the run of a hold she was released to play alone (R::AloneRunStep): the hold gate stays
// shut while it runs, so the chain its network sets plays alone too instead of waiting on the host mid-run
struct AloneRun {
    bool on = false, cut_seen = false;
    double released_ms = 0;
    std::uint32_t world = 0;
    int row = -1;
} g_alone;
// issue #2 (3d): the networks she followed with the host, per world: her own later set of one of them is dropped
R::FollowedNets g_followed;
std::uint32_t g_asks = 0;

const char* RowName(int row) noexcept {
    const storycat::DemoRow* d = storycat::Demo(row);
    return d ? d->name : "?";
}
// The held set is done with (made or dropped): out of the armed table first, so a set of the same fact in between passes.
void EndHold() noexcept {
    storyjump::DisarmFact(g_relay.set.fact);
    ClearSlot();
    g_relay.held = false;
}
void ReleaseHeld(const char* why) noexcept {
    // inst 0: the fact left the watch between the detour and this tick; the set is still the one her mission just made
    const bool here = g_relay.world == coop::LocalWorldSerial() && (!g_relay.set.inst || storyjump::NetInRegistry(g_relay.set.inst));
    const storyjump::HeldSet h = g_relay.set;
    EndHold();
    int before = -1, after = -1;
    bool global_too = false;
    const bool ok = here && storyjump::MakeHeldSet(h, &before, &after, &global_too);
    // review fix (D5 i): this is the mod starting her cutscene too (her mission's set made now), as the follow start and the
    // pull: the game's flags rise later, so Sam is shown and a partner body hidden from this frame
    if (ok) sync::ForceCutscene(kForceCutMs, "the release of her held cutscene (she plays it alone)");
    if (ok && g_cfg.arm_script) {  // issue #2 r5 stage 7: its run (and the chain its network sets) is not held again
        g_alone = AloneRun{};
        g_alone.on = true;
        g_alone.released_ms = link::NowMsPrecise();
        g_alone.world = g_relay.world;
        g_alone.row = g_relay.row;
    }
    Log("[scene] cut relay: released: %s; she plays %s (row %d) alone (her mission's play fact set %s; the fact read %d before, %d after%s)", why,
        RowName(g_relay.row), g_relay.row, ok ? "made now" : here ? "FAULTED" : "not made: its network is gone", before, after,
        global_too ? "; the mod's own Global set made too" : "");
}
void DropHeld(const char* why) noexcept {
    EndHold();
    Log("[scene] cut relay: dropped: %s (her mission's play fact set of %s, row %d, is not made)", why, RowName(g_relay.row), g_relay.row);
}
bool PlanForHeldPending() noexcept;  // below: a host plan for the held network is being followed
bool MergeHeldIntoPlan(const storycat::DemoRow& d, int row, double now, const char* how) noexcept;  // below (3a)
std::uint32_t PullFiredFor() noexcept;                                              // below: the partner's cut a pull fired for

void NewHold(const HeldSlot& sl, const scene::CutSync& cs, double now) noexcept {
    std::uintptr_t inst = 0;
    int row = -1;
    const storycat::DemoRow* d = storyjump::ArmedFactOf(sl.fact, &inst, &row) ? storycat::Demo(row) : nullptr;
    g_relay.held = true;
    // the static Global GUID, never the caller's pointer (it may have been a stack copy, gone by the release)
    g_relay.set.db = sl.db, g_relay.set.ctx = storyjump::GlobalFactCtx(), g_relay.set.fact = sl.fact, g_relay.set.inst = inst;
    g_relay.set.call = &CallOriginalSet;
    g_relay.row = row;
    g_relay.held_at = now;
    g_relay.world = coop::LocalWorldSerial();
    g_relay.refused = g_relay.answered = false;
    g_relay.plan_failed = nullptr;
    g_relay.here = 3, g_relay.reason = 0;
    g_relay.extended = false;
    g_relay.from_mirror = sl.from_mirror;
    // issue #2 r5 stage 7: a script-set row is armed only with cut_arm_script=1, and held for its short hold only; issue #2 extra
    // D4: an armed beat (rows 189-194, cut_pull_beats=1 too) the same
    g_relay.script = d && storycat::DemoShortHold(row);
    g_relay.hold_s = R::RelayHoldS(g_cfg.relay_wait_s, g_cfg.relay_script_s, g_relay.script);
    if (!d) return ReleaseHeld("its play fact is not watched any more");
    std::memcpy(g_relay.net, d->net, 16);
    std::memcpy(g_relay.play, d->play, 16);
    // issue #2 (3d): her own later set of a network she followed with the host in this world (her pulled trigger's own copy,
    // or her mission coming to it again): never made, nothing asked
    if (g_followed.Has(row, g_relay.world)) return DropHeld("she already watched it with the host in this world");
    if (MergeHeldIntoPlan(*d, row, now, "no CUTASK")) return;  // issue #2 (3a): the host's plan for it is here: no CUTASK
    // issue #2 r5 stage 4 (critic C16): a set her mission made inside a fact mirror set (a listener of the mirrored fact) never
    // asks and never pulls the host to her: it waits for his plan (MergeHeldIntoPlan at its arrival); at the wait's end it is
    // dropped when his facts say he played that row, else released as any hold
    if (g_relay.from_mirror) {
        g_relay.ask_no = 0;
        g_relay.answered = true;
        Log("[scene] cut relay: her mission set the play fact of %s (row %d) inside a fact mirror set: held here for the host's plan (a mirrored fact's "
            "listener set it: no CUTASK, no pull; up to %d s)",
            d->name, row, g_relay.hold_s);
        return;
    }
    // issue #2: the pull put her into the host's running cut (his own trigger fired first): his plan for it follows (3a at its
    // arrival, OnPlan): no CUTASK and no waiting line (he is in it already)
    const std::uint32_t pulled_for = PullFiredFor();
    if (pulled_for != 0 && cs.partner_cut && cs.partner_cut_no == pulled_for) {
        g_relay.ask_no = 0;
        g_relay.answered = true;
        Log("[scene] cut relay: her mission set the play fact of %s (row %d): held here for the host's plan (the pull put her into his cut #%u: he "
            "leads; no CUTASK)",
            d->name, row, pulled_for);
        return;
    }
    R::CutAskMsg m;
    m.ask_no = g_relay.ask_no = ++g_asks;
    m.row = static_cast<std::int16_t>(row);
    m.area = cs.area;
    std::memcpy(m.net, d->net, 16);
    std::memcpy(m.play, d->play, 16);
    double p[3] = {};
    if (LocalPos(p)) {
        // v1.5.3: at a chain's end Sam may be at the world's origin: the host must never be pulled there
        const bool at_void = g_cfg.void_back && R::OpenArea(cs.area) && R::VoidPlace(p) && g_void.have && g_void.world == g_relay.world;
        for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(at_void ? g_void.pos[k] : p[k]);
    }
    const char* why = nullptr;
    const bool sent = scene::SendCutAsk(m, &why);
    char sh[120] = "";
    if (g_relay.script)
        std::snprintf(sh, sizeof(sh), "; %s: held up to %d s (cut_relay_script_s)", storycat::DemoBeatArm(row) ? "a mission beat (cut_pull_beats=1)" : "a script-set row",
                      g_relay.hold_s);
    Log("[scene] cut relay: her mission set the play fact of %s (row %d): held here; CUTASK #%u %s%s%s%s", d->name, row, m.ask_no,
        sent ? "sent to the host" : "not sent (", sent ? "" : (why ? why : "?"), sent ? "" : ")", sh);
    const bool q = nativeui::Post("Waiting for your partner to reach this cutscene");
    Log("[scene] cut relay: the waiting line %s", q ? "is queued for the info log" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
}

void RelayTick(double now) noexcept {
    const scene::CutSync cs = scene::GetCutSync();
    R::CutRelayHoldIn hi;
    hi.enabled = g_cfg.on && g_cfg.relay && g_relay.hooked;
    hi.local_guest = g_cfg.role == 2;
    hi.session = coop::Active() && coop::SessionRole() == 2;
    hi.link_up = cs.link_up;
    hi.peer_cap = cs.peer_relay;
    hi.in_world = hi.session && coop::WorldReady(nullptr);
    hi.area_change = storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    hi.following = storyjump::FollowCutsceneRunning();
    hi.fact_ok = storyjump::PlayFactStepOk();
    // issue #2 r5 stage 7: her released hold's own run
    if (g_alone.on) {
        R::AloneRunIn ai;
        ai.on = true;
        ai.now = now;
        ai.released_ms = g_alone.released_ms;
        ai.world_same = coop::LocalWorldSerial() == g_alone.world;
        ai.local_cut = cs.kind != 0;
        if (ai.local_cut) g_alone.cut_seen = true;
        ai.cut_seen = g_alone.cut_seen;
        const R::AloneStep st = R::AloneRunStep(ai);
        if (st == R::AloneStep::over) {
            Log("[scene] cut relay: the run of %s (row %d) she played alone is over (%s): her own demo triggers are held for the host again", RowName(g_alone.row),
                g_alone.row, !ai.world_same ? "a load" : g_alone.cut_seen ? "its cutscene ended" : "no cutscene of hers began within 10 s");
            g_alone = AloneRun{};
        }
        hi.alone_run = g_alone.on;
    }
    const R::CutFollowVerdict gv = R::CutRelayHoldGate(hi);
    const bool open = gv.step == R::CutFollowStep::start;
    if (gv.why != g_relay.gate_why) {
        g_relay.gate_why = gv.why;
        Log("[scene] cut relay: her own demo triggers %s (%s)", open ? "are held for the host" : "play alone", gv.why);
    }
    storyjump::GuestWatchPlayFacts(now, open);
    g_hold_open.store(open, std::memory_order_release);
    const HeldSlot sl = PeekSlot();
    if (sl.full && !g_relay.held) NewHold(sl, cs, now);
    if (!g_relay.held) return;
    R::CutRelayReleaseIn ri;
    ri.now = now;
    ri.held_at = g_relay.held_at;
    ri.wait_s = g_relay.hold_s;  // issue #2 r5 stage 7: a script-set row's short hold (R::RelayHoldS)
    ri.script = g_relay.script;
    ri.session = hi.session;
    ri.world_changed = coop::LocalWorldSerial() != g_relay.world;
    ri.host_save_coming = coop::HostSaveIncoming() != nullptr;
    ri.link_up = cs.link_up;
    ri.refused = g_relay.refused || g_relay.plan_failed != nullptr;
    ri.host_down = cs.host_down;
    ri.host_area = cs.host_area == R::kNoArea ? -1 : cs.host_area;
    ri.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    // issue #2 (3c): the host's cutscene runs (his lead-in after a late pull, say): the timeout waits for it, 60 s more at most
    ri.host_cut = cs.partner_cut && cs.partner_kind != 0 && (ri.host_area < 0 || ri.local_area < 0 || ri.host_area == ri.local_area);
    ri.extra_s = R::RelayExtraS(g_relay.hold_s, g_relay.script);
    ri.followed_here = g_followed.Has(g_relay.row, g_relay.world);
    // the host's plan for it is being followed: its own 3 s window decides (a hold there releases it below)
    if (PlanForHeldPending()) ri.wait_s = 0;
    const R::RelayOut ro = R::CutRelayRelease(ri);
    if (ro.act == R::RelayAct::keep) {
        if (ri.wait_s > 0 && ri.host_cut && !g_relay.extended && now - g_relay.held_at > ri.wait_s * 1000.0) {
            g_relay.extended = true;
            Log("[scene] cut relay: the host's cutscene runs (his cut #%u): the hold of %s is kept past %s (%d s), up to %d s more",
                cs.partner_cut_no, RowName(g_relay.row), g_relay.script ? "cut_relay_script_s" : "cut_relay_wait_s", ri.wait_s, ri.extra_s);
        }
        return;
    }
    char why[300];
    if (g_relay.plan_failed) std::snprintf(why, sizeof(why), "the host's plan for it could not start here (%s)", g_relay.plan_failed);
    else if (g_relay.refused) std::snprintf(why, sizeof(why), "the host refused: %s", R::CutAnsReasonText(g_relay.reason));
    else std::snprintf(why, sizeof(why), "%s", ro.why);
    if (ro.act == R::RelayAct::drop) return DropHeld(why);
    // issue #2 r5 stage 4 (critic C16): a hold made inside a mirror set is dropped when the host's facts say he played that row
    if (cutmirror::MirrorHeldDrop(g_relay.from_mirror, cutmirror::HostRowFlag(g_relay.row))) {
        char b[400];
        std::snprintf(b, sizeof(b), "%s; held inside a fact mirror set and the host's facts say he played it (its AlreadyPlaying / end flag)", why);
        return DropHeld(b);
    }
    ReleaseHeld(why);
}

// ---------------------------------------------------------------- issue #2: the pull's state (both roles, game thread)
// A ring of the partner's newest poses (sync::PartnerNewestPose: new arrivals only, at most 20 Hz, about 4.8 s) gives where the
// partner's Sam stood when its cutscene began: its trigger's edge, to about one pose interval. Its CUT and its poses both
// arrive over the link, so the begin (its CUT's kind_ms taken off) and the poses' arrival times carry the same delay.
struct PoseSample {
    double rx = 0;
    double p[3] = {};
    float yaw = 0;
};
constexpr int kTrail = 96;
enum class PullSt : std::uint8_t { idle, gating, placed, going_back };
struct PullState {
    PoseSample trail[kTrail];
    int n = 0, head = 0;
    double last_rx = 0, next_sample = 0;
    // the partner's cut as seen here
    bool partner_on = false;
    std::uint32_t partner_cut = 0;
    int partner_kind = 0;
    double partner_begin = 0, partner_end = 0;
    bool place_ok = false;
    R::CutPullPlaceOut place;
    // issue #2 stage 3: that cut's runtime root (its first non-zero one: R::PullRootTake) and when it came (local clock)
    std::uint8_t root[16] = {};
    double root_ms = 0;
    bool mission_unknown_logged = false;
    bool played_probe_logged = false;  // issue #2: the registry probe's played-here line, once per partner cut
    // the roots of this game's own cuts in this world (the kind 1 pull's played_here)
    R::PlayedRoots played;
    // this game's own cut
    int own_kind = 0;
    std::uint32_t own_cut = 0;
    double own_begin = 0, own_end = 0;
    // the pull under way
    PullSt st = PullSt::idle;
    bool from_ask = false;
    std::uint32_t ask_no = 0, for_cut = 0;  // the CUTASK (the host's fallback) / the partner's cut it is for
    int ask_row = -1, ask_area = -1;
    double gate_from = 0, give_up_ms = R::kCutPullRetryMs, next_try = 0;
    const char* last_why = nullptr;
    R::CutPullPlaceOut target;
    const char* target_src = "";
    double dist_m = -1;
    double saved[3] = {}, saved_face[2] = {0, 1};
    bool saved_ok = false;
    double placed_ms = 0, land_check_ms = 0;
    int land_tries = 0;
    std::uint32_t world = 0;
    int back_tries = 0;
    double back_next = 0;
    // a pull fired for the partner's cut fired_for (its own lead-in runs here: a plan for that cut waits for her own set)
    std::uint32_t fired_for = 0, fired_own_cut = 0;  // ... and this game's own cut it fired (3b: the host leads while it runs)
    double fired_ms = 0;
    std::uint32_t pulls = 0, fired = 0, backs = 0;
    // issue #2 r5 stage 2 (cut_active_gate): the pulled row's Scene activation here, read once a second at most (PullSceneActive)
    int act_row = -2;
    double act_ms = 0;
    int act = -1;
    bool act_logged = false;
} g_pull;

std::uint32_t PullFiredFor() noexcept { return g_pull.fired_for; }

// ---------------------------------------------------------------- the guest's follow (game thread)
struct GuestState {
    bool on = false;  // a plan is being followed (pending or started)
    R::CutPlanMsg plan;
    double rx_ms = 0, tp_ms = 0, next_try = 0;
    bool tp_tried = false;
    bool started = false;
    double started_ms = 0, last_drift_ms = 0;
    std::uint32_t drift_logs = 0, max_behind = 0;
    bool watched = false;  // storyjump's watch was seen running
    const char* wait_why = "";
    char wait_msg[220] = {};
    std::uint32_t started_cut_no = 0;  // the host's cut number of the last started follow (the linked window)
    bool gate_counts = false;          // the online gate is in: its OTGC write requests are counted over the followed run
    std::uint32_t otgc_write0 = 0;
    // issue #2: the teleport's landing check (step 1: place mode at a known height, checked, placed again once)
    double tp_target[3] = {};
    double tp_check_ms = 0;
    int tp_tries = 0;
    bool chain = false;                // a plan for another network of a cut this game already follows (3e)
    bool chain_end = false;            // ...of a follow started here: when this plan starts nothing, that run's end is still watched
    bool merged = false;               // her held set was made into this plan at once (3a)
    // issue #2 r5 stage 2 (cut_follow_back): Sam's pose before the follow's own teleport (kept over a plan that replaces this one
    // before it started: the first teleport's place is where she goes back to), and the world it was in
    bool back_ok = false;
    double back_pos[3] = {}, back_face[2] = {0, 1};
    std::uint32_t back_world = 0;
    bool back_carried = false;         // the pose came from the plan this one replaced (its teleport)
    int tp_mission = -1;               // issue #2 r5 stage 3: the row's mission in progress here when the teleport was made (1 / 0 / -1)
    bool mirror_wait = false;          // issue #2 r5 stage 4: the fact mirror moves the row's facts (the start window is cut_follow_stream_s)
    // issue #2 r5 stage 5 (cut_force): the override was made for this plan (its network has kForceNetMs from force_ms), or refused
    bool forced = false, force_refused = false;
    double force_ms = 0;
    std::uint32_t tp_streams = 0;      // the Scene copies' stream states (+0x220) at the teleport (the force step's settle)
    bool tp_streams_ok = false;
    // issue #2 r5 stage 6 (cut_follow_area_s): this plan waited for her area (her area change, the host in another area); she is in
    // his area since arrived_ms (the follow's windows count from there)
    bool area_seen = false;
    double arrived_ms = 0;
    // round 19 (B2, cut_stall_rescue): the wait point this try waits at ('a' CutFollowGate's own cutscene, 'b' WorldGate's
    // cutscene, 'c' the last followed watch; 0 none: Hold remembers the plan for S5 only then), and the rescue acted for this plan
    char wait_point = 0;
    bool rescued = false;
} g_guest;
// issue #2 r5 stage 6: the host cut a follow started after an area wait (its link window is FollowLinkWindowMs)
std::uint32_t g_area_late_cut = 0;
// issue #2 r5 stage 5 (docs/coop-session.md "The Scene override"): the follow's override, kept over plan changes until its end
// (critic C11: her chain and his chain over, the Scene quiet) and then until the resync load replaced its caches (ForceTick)
struct ForceState {
    bool on = false;
    int row = -1;
    std::uint32_t cut_no = 0, world = 0;
    double forced_ms = 0, last_cut_ms = 0, next_ms = 0;
    bool started = false;              // her copy started (the follow, or her own cut on it)
    bool ended = false;                // ForceFollowEnd made (+0x330 back; the caches wait for the resync)
    bool decided = false, sent = false;  // her resync ask for the forced cut: decided / sent
    char busy_why[200] = {};
    bool busy_logged = false;
} g_fs;
// issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"): the followed run's containment, its stuck-copy escape and
// its RESYNC (the guest; game thread). Kept over the chain plans of the same host cut; a later stage sets mirrored / forced.
struct ResyncRun {
    bool on = false;
    std::uint32_t cut_no = 0;          // the host's cut number of the followed run
    double her_start_ms = 0;
    double his_begin_ms = 0, his_end_ms = 0;
    bool his_seen = false;
    bool teleport_mission_off = false; // reason 3: teleported, the row's mission not in progress here
    bool mirrored = false, mirror_hard = false;  // stage 4 (the fact mirror)
    bool forced = false;               // stage 5 (the override)
    bool contained = false;
    bool sent = false;
    bool skipped = false, told = false;
    double skip_ms = 0;
    bool ended = false;                // her copy is over here (the ask was decided)
    double ended_ms = 0;
    double idle_ms = 0;                // review fix: not watched and nothing running here since (scenerules::CutOrphan)
    bool dead = false;                 // round 18 (B1): the dead-copy escape acted on this run (its ask: reason 5)
    std::uint32_t gen = 0;             // review fix: this run's number (g_rs_gen), the dead-copy state's key
    std::uint32_t copies = 0;          // review fix: her copies started in this run (a chain's next network counts one more)
    std::uint32_t link_gen = 0;        // review fix: the link session it was made in (cut numbers restart in a new one)
    std::uint8_t copy_net[16] = {};    // round 19 (B2, S6): the network of her newest copy in this run (the died line names it)
    int copy_row = -1;
} g_rs;
std::uint32_t g_rs_gen = 0;
// Round 18 (B1, cut_dead_escape; docs/coop-session.md "The dead copy (r18)"; scenerules::CutDead): the run's dead-copy state (the
// run of g_rs: her followed copies of one host cut). Review fix: keyed on the run itself (g_rs.gen), not on the cut number (a chain
// of the same cut after a follow ended, or a new link session's cut #1, makes a new run): all of it is reset for a new run, and the
// act and its triggers (not the run's snapshot or what played) for each new copy of the same run (DeadSync).
struct DeadState {
    std::uint32_t cut_no = 0;
    std::uint32_t gen = 0, copy = 0;   // the run (g_rs.gen) and its copy (g_rs.copies) this state is of
    bool have_snap = false;
    storyjump::ReqSnap snap;           // the request maps before her first copy of the run
    bool root_ever = false, bound_ever = false;
    std::uint32_t frame_max = 0;
    bool host_skip = false, stuck_due = false, cap_due = false;
    double stuck_ms = 0, cap_ms = 0;
    bool acted = false, quit_done = false, told = false, finished = false;
    double act_ms = 0;
    bool leaked = false;
    double leak_next_ms = 0;
    std::uintptr_t inst = 0;           // her abandoned network (never an owner)
    // round 19 (B2, cut_stall_rescue; docs/coop-session.md "The host's chained sequence (r19)"): the stall rescue's state
    bool droppable = false;            // the maps' pre-check of the soft triggers (with `leaked`)
    char maps_why[96] = {};            // why not droppable
    double rootless_since = 0;         // scenerules::CutStallSince (0: no stall now)
    double refused_ms = 0;             // her game's first refused order completion during this copy (0: none)
    std::uint64_t refused_id = 0;
    bool soft_act = false, soft_spent = false;
    R::CutDeadTrigger trig = R::CutDeadTrigger::none;  // the act's trigger (the cleared line's post decision)
    std::uint8_t roots[8][16] = {};    // the root GUIDs her copies of this run showed (S4's host-root test; per run)
    int n_roots = 0;
    bool moved_told = false;
} g_dead;
// After the fallback (back to the title): her native line once she is in the world again (the HUD drops native lines in her
// Cutscene state, critique C12).
struct DeadQuitNote {
    bool due = false;
    std::uint32_t world = 0;
    double quit_ms = 0;
} g_dead_note;
bool DeadGsCut(std::uint64_t* gs_out = nullptr) noexcept {
    std::uint64_t cur = 0, req = 0;
    const bool ok = game::ReadGameState(&cur, &req);
    if (gs_out) *gs_out = ok ? (cur | req) : 0;
    return ok && R::CutDeadGsCut(cur | req);
}
// This state is of the open run's current copy.
bool DeadOfRun() noexcept { return g_dead.gen == g_rs.gen && g_dead.cut_no == g_rs.cut_no && g_dead.copy == g_rs.copies; }
void DeadSync() noexcept {
    if (DeadOfRun()) return;
    if (g_dead.gen == g_rs.gen && g_dead.cut_no == g_rs.cut_no) {  // a new copy of the same run: the last copy's act and triggers are spent
        if (g_dead.acted || g_dead.host_skip || g_dead.stuck_due || g_dead.cap_due)
            Log("[scene] cut follow: a new copy of host cut #%u started here: the dead-copy state of the last one is cleared (acted %d, triggers %d%d%d)",
                g_rs.cut_no, g_dead.acted ? 1 : 0, g_dead.host_skip ? 1 : 0, g_dead.stuck_due ? 1 : 0, g_dead.cap_due ? 1 : 0);
        g_dead.copy = g_rs.copies;
        g_dead.host_skip = g_dead.stuck_due = g_dead.cap_due = false;
        g_dead.stuck_ms = g_dead.cap_ms = 0;
        g_dead.acted = g_dead.quit_done = g_dead.told = g_dead.finished = false;
        g_dead.act_ms = 0;
        g_dead.leaked = false;
        g_dead.leak_next_ms = 0;
        g_dead.inst = 0;
        g_dead.droppable = false;      // round 19 (B2): a new copy is a new chance
        g_dead.rootless_since = 0;
        g_dead.refused_ms = 0;
        g_dead.refused_id = 0;
        g_dead.soft_act = g_dead.soft_spent = false;
        g_dead.trig = R::CutDeadTrigger::none;
        g_dead.moved_told = false;
        return;
    }
    g_dead = DeadState{};
    g_dead.cut_no = g_rs.cut_no;
    g_dead.gen = g_rs.gen;
    g_dead.copy = g_rs.copies;
}
void DeadStuckDue(double now, const char* why) noexcept {
    DeadSync();
    if (g_dead.stuck_due) return;
    g_dead.stuck_due = true;
    g_dead.stuck_ms = now;
    Log("[scene] cut follow: her copy of host cut #%u: the stuck-copy escape finds no sequence here (%s): the dead-copy escape is asked first",
        g_rs.cut_no, why);
}
// issue #2 r5 stage 2: the put-back under way (BackTick), its own state: g_guest is replaced by the next plan
struct BackState {
    bool on = false;
    double pos[3] = {}, face[2] = {0, 1};
    std::uint32_t world = 0, cut_no = 0;
    int tries = 0, land_tries = 0;
    double next = 0, check_ms = 0;
} g_back;
// issue #2 (3a): the host's newest plan and when it arrived (it stays open cut_follow_stream_s for her own held set)
struct LastPlan {
    bool have = false;
    R::CutPlanMsg m;
    double rx_ms = 0;
} g_lastplan;

// issue #2: the plan being followed is for the network her held set waits on
bool PlanIsHeld() noexcept {
    return g_relay.held && std::memcmp(g_guest.plan.net, g_relay.net, 16) == 0 && std::memcmp(g_guest.plan.play, g_relay.play, 16) == 0;
}
bool PlanForHeldPending() noexcept { return g_guest.on && PlanIsHeld(); }
// issue #2 (3a): her mission's set of a demo's play fact while the host's plan for that network is open (it arrived within
// cut_follow_stream_s and is not started here): made into that follow at once, no CUTASK and no waiting line. GuestStartTick
// then starts the network with the held set (her own copy, its play fact released at his plan): both play it linked. This is
// the host-first path after the pull: his CUTPLAN comes at his demo, her own set a second or two later.
bool MergeHeldIntoPlan(const storycat::DemoRow& d, int row, double now, const char* how) noexcept {
    if (!g_lastplan.have) return false;
    const scene::CutSync cs = scene::GetCutSync();
    const bool same_follow = g_guest.on && g_guest.plan.cut_no == g_lastplan.m.cut_no && std::memcmp(g_guest.plan.net, d.net, 16) == 0;
    R::CutRelayMergeIn mi;
    mi.plan = true;
    mi.same_net = std::memcmp(g_lastplan.m.net, d.net, 16) == 0 && std::memcmp(g_lastplan.m.play, d.play, 16) == 0;
    mi.started = same_follow && g_guest.started;
    mi.plan_rx_ms = g_lastplan.rx_ms;
    mi.now = now;
    mi.stream_s = g_cfg.stream_s;
    // 3b: his cut of that plan still runs (his answer 'he leads' to a CUTASK of hers): the plan is open whatever its age
    mi.plan_cut_on = cs.partner_cut && cs.partner_cut_no == g_lastplan.m.cut_no;
    if (!R::CutRelayMerge(mi)) return false;
    g_relay.ask_no = 0;  // no CUTASK: a late answer to an older one is not this hold's
    g_relay.answered = true;
    if (!same_follow) {  // its follow was held meanwhile (not startable in time) or replaced: opened again for the held set
        const R::CutPlanMsg m = g_lastplan.m;
        g_guest = GuestState{};
        g_guest.on = true;
        g_guest.plan = m;
    }
    g_guest.rx_ms = now;
    g_guest.next_try = 0;
    g_guest.merged = true;
    Log("[scene] cut relay: her mission set the play fact of %s (row %d): the host's plan for it (his cut #%u, %.1f s old) is here: made into his plan "
        "at once (%s)",
        d.name, row, g_lastplan.m.cut_no, (now - g_lastplan.rx_ms) / 1000.0, how);
    return true;
}
// issue #2 (cut_rows=3 run 20261207-220443): a chain plan that starts nothing here (her own mission plays that network already,
// or it is held) goes back to watching the end of the run this game follows, so its end line, end diff and wide lock still come
bool ChainBackToEnd() noexcept {
    if (!g_guest.chain_end) return false;
    g_guest.started = true;
    return true;
}

bool LocalPose(double (&pos)[3], double (&face)[2]) noexcept;

// issue #2 r5 stage 2 (cut_follow_back): a follow held after its own teleport arms the way back (BackTick makes it)
void ArmBack() noexcept {
    R::CutBackIn bi;
    bi.enabled = g_cfg.follow_back;
    bi.teleported = g_guest.tp_tried || g_guest.back_carried;
    bi.saved = g_guest.back_ok && g_guest.back_world == coop::LocalWorldSerial();
    bi.started = g_guest.started;
    bi.chain = g_guest.chain;
    bi.pull_owns = g_pull.st == PullSt::placed || g_pull.st == PullSt::going_back;
    const R::CutBackOut o = R::CutFollowBack(bi);
    if (!bi.teleported) return;  // nothing moved Sam: nothing to say
    if (!o.back) {
        Log("[scene] cut follow: no put-back after the held follow's teleport (host cut #%u): %s", g_guest.plan.cut_no, o.why);
        return;
    }
    g_back = BackState{};
    g_back.on = true;
    for (int k = 0; k < 3; ++k) g_back.pos[k] = g_guest.back_pos[k];
    g_back.face[0] = g_guest.back_face[0];
    g_back.face[1] = g_guest.back_face[1];
    g_back.world = g_guest.back_world;
    g_back.cut_no = g_guest.plan.cut_no;
    g_back.next = 0;
    Log("[scene] cut follow: put-back armed (host cut #%u): %s (%.2f %.2f %.2f)", g_back.cut_no, o.why, g_back.pos[0], g_back.pos[1], g_back.pos[2]);
}

// Round 19 (B2, S5; scenerules::CutReopen): a plan held at one of the stall rescue's wait points (a cutscene playing here), kept
// for its re-open once she is freed; the follow as it was then (its chain fields, critique K14). Once per plan.
struct HeldPlan {
    bool on = false;
    GuestState g;
    double held_ms = 0;
    std::uint32_t world = 0;
    char point = 0;
    std::uint32_t done_cut = 0;        // the plan re-opened (or given up) last: never remembered again
    std::uint8_t done_net[16] = {};
} g_held;

// Review fix (r19): a plan that started (or that her own copy plays) is no longer one S5 re-opens.
void HeldForget(const R::CutPlanMsg& p) noexcept {
    if (!g_held.on || g_held.g.plan.cut_no != p.cut_no || std::memcmp(g_held.g.plan.net, p.net, 16) != 0) return;
    g_held.on = false;
    g_held.done_cut = p.cut_no;
    std::memcpy(g_held.done_net, p.net, 16);
    Log("[scene] cut follow: the held plan of host cut #%u started here meanwhile: not re-opened", p.cut_no);
}
bool DeadStallNow() noexcept;
void Hold(const char* why) noexcept {
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    Log("[scene] cut follow: held: %s (network %s, host cut #%u; this game waits behind the host's cutscene as before)", why, nt, g_guest.plan.cut_no);
    // round 19 (B2, S5): held at a wait point of the stall rescue: remembered (before ChainBackToEnd changes the follow); review fix:
    // only when her copy was stalled there (or rescued for it), never a plan held behind a real cutscene of her own
    if (R::CutHoldRemembered(g_cfg.stall, g_guest.wait_point != 0, DeadStallNow(), g_guest.rescued) &&
        !(g_held.done_cut == g_guest.plan.cut_no && std::memcmp(g_held.done_net, g_guest.plan.net, 16) == 0)) {
        g_held.on = true;
        g_held.g = g_guest;
        g_held.held_ms = link::NowMsPrecise();
        g_held.world = coop::LocalWorldSerial();
        g_held.point = g_guest.wait_point;
    }
    // issue #2 r5 stage 5: the override made for this plan, its copy never started: every byte back before Sam is put back
    if (g_fs.on && !g_fs.started && g_fs.cut_no == g_guest.plan.cut_no) {
        storyjump::ForceFollowRestore("the follow was held: its copy never started");
        g_fs = ForceState{};
    }
    if (PlanIsHeld()) {  // issue #2: her held set is made alone (RelayTick)
        static char s_why[220];
        std::snprintf(s_why, sizeof(s_why), "%s", why);
        g_relay.plan_failed = s_why;
    }
    ArmBack();
    if (!ChainBackToEnd()) g_guest.on = false;
}

// ---------------------------------------------------------------- issue #2 r5 stage 3: containment and resync (the guest)
// Its RESYNC for the run (scenerules::ResyncDecide), sent at most once per host cut; a sent one opens the resync window.
void ResyncAsk(double now, bool stuck, bool moved) noexcept {
    R::ResyncIn in;
    in.enabled = g_cfg.resync;
    in.peer = scene::PeerTakesResync();
    in.all = g_cfg.resync_all;
    in.mirrored = g_rs.mirrored;
    in.mirror_hard = g_rs.mirror_hard;
    in.forced = g_rs.forced;
    in.teleport_mission_off = g_rs.teleport_mission_off;
    in.diff_moved = moved;
    in.stuck = stuck;
    in.sent = g_rs.sent;
    const R::ResyncOut o = R::ResyncDecide(in);
    if (o.reason == R::ResyncReason::none) {
        Log("[scene] cut resync: none for host cut #%u (%s)", g_rs.cut_no, o.why);
        return;
    }
    if (!o.send) {
        if (!in.sent) Log("[scene] cut resync: not asked (host cut #%u; reason %u, %s): %s", g_rs.cut_no, static_cast<unsigned>(o.reason), R::ResyncReasonName(o.reason), o.why);
        return;
    }
    R::ResyncMsg m;
    m.cut_no = g_rs.cut_no;
    m.reason = o.reason;
    const char* why = nullptr;
    if (!scene::SendResync(m, &why)) {
        Log("[scene] cut resync: NOT sent (host cut #%u; reason %u, %s): %s", g_rs.cut_no, static_cast<unsigned>(o.reason), R::ResyncReasonName(o.reason),
            why ? why : "?");
        return;
    }
    g_rs.sent = true;
    if (g_fs.on && g_fs.cut_no == g_rs.cut_no) g_fs.sent = true;  // issue #2 r5 stage 5: the override's caches wait for this load
    Log("[scene] cut resync: asked (host cut #%u): reason %u, %s; his own next autosave is to replace this world", g_rs.cut_no, static_cast<unsigned>(o.reason),
        o.why);
    cutdiff::ResyncAsked(now, g_rs.cut_no, R::ResyncReasonName(o.reason));
    if (g_rs.his_end_ms > 0) cutdiff::HostCutEnded(g_rs.his_end_ms, g_rs.cut_no);
}

void ResyncEnded(double now, std::uint32_t cut_no, bool moved) noexcept;
// Review fix (r5 finding 1): the run of an older host cut that nothing watches any more (its plan was replaced while her copy
// ran): its end made now (the end diff, the containment's end, the ask), so no containment or override is left open behind it.
void CloseOrphanRun(double now, const char* why) noexcept {
    if (!g_rs.on || g_rs.ended) return;
    Log("[scene] cut follow: the followed cutscene of host cut #%u is over here (%s): its end is made now", g_rs.cut_no, why);
    const bool moved = cutdiff::Ended(now, g_rs.cut_no);
    ResyncEnded(now, g_rs.cut_no, moved);
}

void MirrorNote() noexcept {
    const double from = g_rs.her_start_ms - 30000;
    g_rs.mirrored = g_rs.mirrored || cutmirror::LastApplyMs() >= from;
    g_rs.mirror_hard = g_rs.mirror_hard || cutmirror::HardSince(from);
}
// Her followed copy started (GuestStartTick): a new run, or the next network of the run's host cut (a chain). A copy known to
// diverge before it plays (a teleport to a mission not in progress here, the override, the mirror's hard facts, cut_resync_all)
// is contained from its start.
void ResyncStarted(double now, bool teleport_mission_off, bool forced) noexcept {
    const std::uint32_t cut = g_guest.plan.cut_no;
    const std::uint32_t lg = link::Generation();
    if (!(g_rs.on && g_rs.cut_no == cut && !g_rs.ended && g_rs.link_gen == lg)) {
        // round 19 (B2, critique K16): a new run of the same host cut (the stall rescue ended the last one before his next plan) keeps
        // its resync ask: RESYNC is asked at most once per host cut
        const bool sent = g_cfg.stall && g_rs.sent && g_rs.cut_no == cut && g_rs.link_gen == lg;
        g_rs = ResyncRun{};
        g_rs.on = true;
        g_rs.cut_no = cut;
        g_rs.her_start_ms = now;
        g_rs.gen = ++g_rs_gen;  // review fix: a new run: a new dead-copy state (DeadSync)
        g_rs.link_gen = lg;
        if (sent) {
            g_rs.sent = true;
            Log("[scene] cut resync: a new run of host cut #%u: its resync was asked already in this cut (not asked again)", cut);
        }
    }
    ++g_rs.copies;
    std::memcpy(g_rs.copy_net, g_guest.plan.net, 16);  // round 19 (B2, S6)
    g_rs.copy_row = storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play, g_cfg.rows);
    g_rs.teleport_mission_off = g_rs.teleport_mission_off || teleport_mission_off;
    g_rs.forced = g_rs.forced || forced;  // issue #2 r5 stage 5: her Scene was forced active for this copy (reason 2)
    // issue #2 r5 stage 4 (critic C8): the mirror's sets for this copy (30 s before her start on); only a hard one (a success fact
    // set, a falling edge deferred) asks for a resync: the mirror alone converges
    MirrorNote();
    if (!g_cfg.resync) return;
    const bool pre = g_rs.teleport_mission_off || g_rs.forced || g_rs.mirror_hard || g_cfg.resync_all;
    if (!pre || g_rs.contained) return;
    g_rs.contained = true;
    cutdiff::Contain(now, cut, g_rs.forced ? "her Scene forced active" : g_rs.mirror_hard ? "a mirrored fact her copy cannot undo"
                                : g_rs.teleport_mission_off ? "teleported to a scene of a mission not in progress here"
                                                            : "cut_resync_all (a hidden-run test)");
}

// Her followed copy is over here (GuestPlayTick): the ask, by the run's reasons and the cut diff's end diff.
void ResyncEnded(double now, std::uint32_t cut_no, bool moved) noexcept {
    if (!g_rs.on || g_rs.cut_no != cut_no || g_rs.ended) return;
    g_rs.ended = true;
    g_rs.ended_ms = now;
    if (g_fs.on && g_fs.cut_no == cut_no) g_fs.decided = true;  // issue #2 r5 stage 5 (ResyncAsk below may set g_fs.sent)
    MirrorNote();  // issue #2 r5 stage 4: the mirror's sets while her copy ran count too
    if (g_rs.contained) cutdiff::EndContain(now, cut_no);
    ResyncAsk(now, g_rs.skipped || g_rs.dead, moved);  // round 18 (B1): a dead copy asks as a skipped one (reason 5)
}

// Every guest tick: the host's cut of the run (its begin and end, here), the stuck-copy escape (scenerules::CutStuck).
void ResyncTick(double now) noexcept {
    if (!g_rs.on) return;
    const scene::CutSync cs = scene::GetCutSync();
    if (cs.partner_cut && cs.partner_cut_no == g_rs.cut_no) {
        if (!g_rs.his_seen && cs.partner_since_ms > 0) g_rs.his_begin_ms = cs.partner_since_ms;
        g_rs.his_seen = true;
        g_rs.his_end_ms = 0;
    } else if (g_rs.his_seen && g_rs.his_end_ms <= 0) {
        g_rs.his_end_ms = now;
        cutdiff::HostCutEnded(now, g_rs.cut_no);
    }
    // review fix (r5 finding 1): its plan was replaced while her copy ran (OnPlan): its end is found here (scenerules::CutOrphan)
    if (!g_rs.ended) {
        const bool watched = g_guest.on && g_guest.started && g_guest.plan.cut_no == g_rs.cut_no;
        const bool her_running = storyjump::FollowCutsceneRunning() || cs.kind != 0;
        if (watched || her_running) g_rs.idle_ms = 0;
        else if (g_rs.idle_ms <= 0) g_rs.idle_ms = now;
        R::CutOrphanIn oi;
        oi.on = g_rs.on;
        oi.ended = g_rs.ended;
        oi.watched = watched;
        oi.her_running = her_running;
        oi.her_start_ms = g_rs.her_start_ms;
        oi.idle_since_ms = g_rs.idle_ms;
        oi.now = now;
        if (R::CutOrphan(oi) == R::CutOrphanStep::close) {
            CloseOrphanRun(now, her_running ? "its plan was replaced by the host's next; no end within 10 min" : "its plan was replaced by the host's next");
            return;
        }
    }
    if (g_rs.ended) {   // only his end was still watched (the cap of the resync window counts from it)
        if (g_rs.his_end_ms > 0 || !g_rs.his_seen || now - g_rs.ended_ms > 120000) g_rs.on = false;
        return;
    }
    if (!g_cfg.resync) return;
    if (g_dead.acted && DeadOfRun()) return;  // round 18 (B1): the dead-copy escape owns the copy (no LocalSkip on top)
    R::CutStuckIn in;
    in.stuck_s = g_cfg.stuck_s;
    in.her_running = storyjump::FollowCutsceneRunning() || cs.kind != 0;
    in.linked = cs.linked;
    in.his_begin_ms = g_rs.his_begin_ms;
    in.his_end_ms = g_rs.his_end_ms;
    in.her_start_ms = g_rs.her_start_ms;
    in.now = now;
    in.skipped = g_rs.skipped;
    in.skip_ms = g_rs.skip_ms;
    in.told = g_rs.told;
    const R::CutStuckStep st = R::CutStuck(in);
    if (st == R::CutStuckStep::none || st == R::CutStuckStep::wait) return;
    const double his_len = g_rs.his_begin_ms > 0 ? (g_rs.his_end_ms - g_rs.his_begin_ms) / 1000.0 : -1;
    const double lag = g_rs.his_begin_ms > 0 ? (g_rs.her_start_ms - g_rs.his_begin_ms) / 1000.0 : 0;
    if (st == R::CutStuckStep::log_only) {
        g_rs.told = true;
        Log("[scene] cut follow: her copy of host cut #%u still runs %.1f s after his ended (his cut %.1f s, her start %.1f s after his): stuck "
            "(cut_resync_stuck_s=0: log only, not skipped)",
            g_rs.cut_no, (now - g_rs.his_end_ms) / 1000.0, his_len, lag);
        return;
    }
    // round 18 (B1): no sequence here now (no root GUID, Sam not bound) while her game is in a cutscene state: the stuck-copy
    // escape's LocalSkip has nothing to skip; the dead-copy escape is asked first (DeadTick)
    const bool rootless = R::GuidZero(cs.guid) && !cs.bound && DeadGsCut();
    if (st == R::CutStuckStep::unskippable) {
        g_rs.told = true;
        if (rootless) DeadStuckDue(now, "the stuck-copy escape's skip did not end it");
        Log("[scene] cut follow: still in a cutscene %.0f s after the stuck-copy escape's skip (host cut #%u; %s): "
            "no retry; the containment stays; the pause menu is hers",
            R::kCutStuckUnskippableMs / 1000.0, g_rs.cut_no, rootless ? "no sequence here (guid 0, frame 0)" : "an unskippable or interactive sequence");
        return;
    }
    if (rootless && (!g_dead.stuck_due || !DeadOfRun())) {
        DeadStuckDue(now, "its deadline passed with no sequence here");
        return;
    }
    if (rootless && DeadOfRun() && now - g_dead.stuck_ms < 1000) return;  // DeadTick's turn first (it acts at once when the request is hers)
    // skip: contained first (her copy is the diverged one), then the host-skip relay's own local skip, then the ask (reason 5)
    g_rs.skipped = true;
    g_rs.skip_ms = now;
    if (!g_rs.contained) {
        g_rs.contained = true;
        cutdiff::Contain(now, g_rs.cut_no, "her copy stuck (the stuck-copy escape)");
    }
    const char* why = scene::LocalSkip(now);
    if (why) {
        g_rs.told = true;   // no retry loop: the containment stays, the pause menu is hers
        Log("[scene] cut follow: her copy of host cut #%u still runs %.1f s after his ended (his cut %.1f s, her start %.1f s after his): NOT skipped "
            "here (%s); the containment stays",
            g_rs.cut_no, (now - g_rs.his_end_ms) / 1000.0, his_len, lag, why);
    } else {
        Log("[scene] cut follow: her copy of host cut #%u still runs %.1f s after his ended (his cut %.1f s, her start %.1f s after his, not linked): "
            "skipped here (stuck-copy escape)",
            g_rs.cut_no, (now - g_rs.his_end_ms) / 1000.0, his_len, lag);
    }
    ResyncAsk(now, true, false);
}

// ---------------------------------------------------------------- round 18 (B1): the dead-copy escape (the guest)
// docs/coop-session.md "The dead copy (r18)"; scenerules::CutDead. Her followed copy died with no sequence and her game kept a
// Cutscene request: the ids it left are dropped through the game's own end call (storyjump::DropRequest), a black fade is lifted,
// the copy is contained and asks for the resync (reason 5); still raised kCutDeadClearMs after the drop: back to the title.
bool InReqSet(const storyjump::ReqSet& st, std::uint32_t id) noexcept {
    for (int i = 0; i < st.n; ++i)
        if (st.id[i] == id) return true;
    return false;
}
struct DeadCand {
    std::uint32_t id = 0;
    std::uint16_t ref = 0;
    bool ingame = false;
};
// The ids in the request maps now that her copy's request may be: new since the run's snapshot (taken before her first copy),
// not 0 / 0xDEADBEEF (every null-object request, the mod's own notice: critique C2). false: a map (or the snapshot) unread, torn
// or holding more than 16 ids. n counts them all (at most 8 kept in out).
bool DeadCandidates(DeadCand (&out)[8], int* n) noexcept {
    *n = 0;
    const storyjump::ReqSnap now = storyjump::ReadRequests();
    const storyjump::ReqSnap& was = g_dead.snap;
    if (!now.read || !now.cut.ok || !now.ingame.ok || !g_dead.have_snap || !was.read || !was.cut.ok || !was.ingame.ok) return false;
    auto add = [&](const storyjump::ReqSet& cur, const storyjump::ReqSet& old, bool ingame) {
        for (int i = 0; i < cur.n; ++i) {
            const std::uint32_t id = cur.id[i];
            if (!id || id == 0xDEADBEEFu || InReqSet(old, id)) continue;
            if (*n < 8) {
                out[*n].id = id;
                out[*n].ref = cur.ref[i];
                out[*n].ingame = ingame;
            }
            ++*n;
        }
    };
    add(now.cut, was.cut, false);
    add(now.ingame, was.ingame, true);
    return true;
}
// CutDead's `leaked`: a request of hers may be held. False only when every new id is owned by another live network (a chained
// network loading: never dropped). True when the maps are unread (the fallback), nothing new is in them (the leak is elsewhere:
// the fallback still recovers her) or an id is owned by nobody.
// Round 19 (B2, critique K9): `droppable` (the soft triggers' pre-check): the maps read, 1..4 new ids, at least one owned by no live
// network (what DeadAct drops); `why` says why not.
void DeadMaps(const storyjump::FollowCopy& fc, bool* leaked, bool* droppable, char* why, std::size_t cap) noexcept {
    DeadCand c[8];
    int n = 0;
    *droppable = false;
    if (!DeadCandidates(c, &n) || n == 0 || n > 4) {
        *leaked = true;
        if (why) std::snprintf(why, cap, "%s", n == 0 ? "the request maps unreadable or no new id in them" : "more than 4 new ids");
        return;
    }
    for (int i = 0; i < n; ++i) {
        std::uint8_t g[16];
        if (storyjump::ReqOwner(c[i].id, fc.net, g) <= 0) {
            *leaked = *droppable = true;
            if (why) why[0] = 0;
            return;
        }
    }
    *leaked = false;
    if (why) std::snprintf(why, cap, "every new id is owned by a live network");
}
bool DeadLeaked(const storyjump::FollowCopy& fc) noexcept {
    bool leaked = true, droppable = false;
    DeadMaps(fc, &leaked, &droppable, nullptr, 0);
    return leaked;
}
const char* DeadOwnerName(std::uint32_t id, const storyjump::FollowCopy& fc) noexcept {
    if (id && id == fc.inst_id) return "inst";
    if (id && id == fc.ent_id) return "entity";
    return "none";
}
void DeadCopyText(const storyjump::FollowCopy& fc, double now, char* out, std::size_t cap) noexcept {
    // round 19 (B2, S6): the row and network of the copy whose watch it prints (the run's newest copy), not the current plan's
    const int row = g_rs.copy_row;
    char nt[40] = "?";
    if (!R::GuidZero(g_rs.copy_net)) R::GuidText(g_rs.copy_net, nt, sizeof(nt));
    char watch[220];
    if (!fc.any) std::snprintf(watch, sizeof(watch), "no watch of hers was recorded");
    else if (fc.running) std::snprintf(watch, sizeof(watch), "its watch still runs (%.1f s; network %s)", (now - fc.started_ms) / 1000.0, fc.registered ? "registered" : "gone");
    else std::snprintf(watch, sizeof(watch), "its watch %s after %.1f s", fc.how, (fc.end_ms - fc.started_ms) / 1000.0);
    std::snprintf(out, cap, "her copy of host cut #%u (row %d, network %s) died: %s with no sequence (bound %s, frames %u, root %s)", g_rs.cut_no, row, nt, watch,
                  g_dead.bound_ever ? "yes" : "no", g_dead.frame_max, g_dead.root_ever ? "seen" : "no");
}
// The act (game thread; scenerules::CutDeadStep::act). Never quits itself: CutDead's quit comes kCutDeadClearMs later.
void DeadAct(double now, R::CutDeadTrigger trig) noexcept {
    g_dead.acted = true;
    g_dead.act_ms = now;
    g_dead.trig = trig;                    // round 19 (B2)
    g_dead.soft_act = R::CutDeadSoft(trig);  // ... a soft act never quits (critique K9)
    g_rs.dead = true;
    if (!g_rs.contained) {
        g_rs.contained = true;
        cutdiff::Contain(now, g_rs.cut_no, "her copy died (no sequence)");
    }
    storyjump::FollowCopy fc = storyjump::FollowCopyView();
    const bool played = g_dead.root_ever || g_dead.bound_ever || g_dead.frame_max > 0;
    char head[400];
    DeadCopyText(fc, now, head, sizeof(head));  // before the abandon: the watch as it was
    if (fc.running) {  // critique C6: the watch of a still-registered rootless copy ends first (Stop only a never-played one the mod's fact moved)
        storyjump::FollowCopyAbandon("the dead-copy escape", !played && fc.fact_moved);
        fc = storyjump::FollowCopyView();
    }
    g_dead.inst = fc.net;
    DeadCand c[8];
    int n = 0;
    const bool readable = DeadCandidates(c, &n);
    char ids[520] = {};
    int dropped = 0, kept = 0;
    std::size_t len = 0;
    auto put = [&](const char* fmt, auto... a) {
        if (len < sizeof(ids)) {
            const int w = std::snprintf(ids + len, sizeof(ids) - len, fmt, a...);
            if (w > 0) len += static_cast<std::size_t>(w);
        }
    };
    if (!readable) put("the request maps are unreadable (or the snapshot, or more than 16 ids): nothing dropped");
    else if (n == 0) put("no new id in the request maps (the leak is elsewhere): nothing dropped");
    else if (n > 4) put("%d new ids (more than 4): nothing dropped", n);
    else {
        put("ids ");
        for (int i = 0; i < n; ++i) {
            std::uint8_t g[16];
            const int owner = storyjump::ReqOwner(c[i].id, fc.net, g);
            if (i) put(", ");
            put("0x%08X (ref %u, owner %s%s)", c[i].id, static_cast<unsigned>(c[i].ref), DeadOwnerName(c[i].id, fc), c[i].ingame ? ", InGameCutscene" : "");
            if (owner > 0) {
                char gt[40];
                R::GuidText(g, gt, sizeof(gt));
                put(" owned by network %s (%s): kept", gt, owner == 1 ? "its instance" : "its entity");
                ++kept;
                continue;
            }
            if (fc.dead_test == 2) {
                put(" cut_dead_test=2: the drop is not made");
                continue;
            }
            bool gone = false;
            const int calls = storyjump::DropRequest(c[i].ingame, c[i].id, static_cast<int>(c[i].ref) + 1, &gone);
            if (calls < 0) put(" NOT dropped (%s)", calls == -1 ? "the drop FAULTED: off for this run" : "the drop is off (a byte check)");
            else if (gone) put(" dropped (%d call(s))", calls), ++dropped;
            else put(" still held after %d call(s)", calls);
        }
        put("; %d kept", kept);
    }
    Log("[scene] cut follow: %s and her game kept a cutscene request (trigger: %s): %s", head, R::CutDeadTriggerName(trig), ids);
    const int fs = movefade::FadeState();
    if (fs == 1 || fs == 2) movefade::Lift("the dead copy");
    (void)dropped;
}
void DeadQuitNoteTick(double now) noexcept {
    if (!g_dead_note.due) return;
    if (now - g_dead_note.quit_ms > 900000) {
        g_dead_note.due = false;
        return;
    }
    if (coop::LocalWorldSerial() == g_dead_note.world) return;
    std::uint64_t gs = 0;
    if (DeadGsCut(&gs) || R::CutDeadExcluded(gs) || gs == 0) return;  // not in the world yet (a load, a cutscene)
    g_dead_note.due = false;
    char name[64] = {}, t[200];
    link::PeerName(name, sizeof(name), nullptr, nullptr);
    notice::rules::CutDeadText(name, true, t, sizeof(t));
    const nativeui::PostVerdict v = nativeui::PostFrom("cut-dead", t);
    Log("[scene] cut follow: dead copy: in the world again %.1f s after the fallback's QuitGame; her line %s", (now - g_dead_note.quit_ms) / 1000.0,
        nativeui::PostVerdictText(v));
}
// Round 19 (B2, S3, critique K10): her game's refused order completions (storylock::SuccessRefusals), consumed every guest tick
// (a file-scope baseline: a refusal made while no run is open is consumed then and never stamped by a later run). The first one
// of the open run's copy stamps the stall rescue's refusal (her clock, at most one tick late).
std::uint32_t g_dead_seen_n = 0;
void DeadRefusalTick(double now) noexcept {
    std::uint32_t n = 0;
    std::uint64_t id = 0;
    storylock::SuccessRefusals(&n, &id);
    if (n == g_dead_seen_n) return;
    g_dead_seen_n = n;
    if (!g_rs.on || g_rs.ended) return;
    DeadSync();
    if (g_dead.refused_ms > 0) return;  // critique K8: a repeated ask never re-stamps it
    g_dead.refused_ms = now;
    g_dead.refused_id = id;
    // evidence only (not a condition): the host's ORD1 done list (his completions of the last 30 s)
    char host[96] = "his ORD1 is not fresh";
    orderrules::Msg o;
    double age = 0;
    if (orders::HostOrders(now, &o, &age)) {
        bool done = false;
        for (int i = 0; i < o.n_done; ++i) done = done || o.done[i] == id;
        std::snprintf(host, sizeof(host), "%s", done ? "the host completed it within the last 30 s" : "the host has not completed it");
    }
    Log("[scene] cut follow: her game's completion of order id %llu was refused during her copy of host cut #%u (%s): the stall rescue watches her "
        "game (%.0f s)%s",
        static_cast<unsigned long long>(id), g_rs.cut_no, host, R::kCutStallRefusedMs / 1000.0, g_cfg.stall ? "" : " (cut_stall_rescue=0: logged only)");
}
bool DeadRootSeen(const std::uint8_t (&g)[16]) noexcept {
    for (int i = 0; i < g_dead.n_roots; ++i)
        if (std::memcmp(g_dead.roots[i], g, 16) == 0) return true;
    return false;
}
// The stall holds now (the last DeadTick's view): a run of hers open, rootless in a cutscene state (scenerules::CutStallCounts).
bool DeadStallNow() noexcept { return g_rs.on && !g_rs.ended && DeadOfRun() && g_dead.rootless_since > 0; }
// The CutDead input of the open run's current copy (DeadTick's and the stall rescue's; the maps are read only when the rest says act).
R::CutDeadIn DeadInput(double now, bool gs_cut, std::uint64_t gs, const scene::CutSync& cs, const storyjump::FollowCopy& fc, bool next_due) noexcept {
    const bool fc_this = fc.any && fc.started_ms >= g_rs.her_start_ms - 1;
    R::CutDeadIn in;
    in.on = g_cfg.dead;
    in.copy = true;
    in.root_ever = g_dead.root_ever;
    in.bound_ever = g_dead.bound_ever;
    in.frame_max = g_dead.frame_max;
    in.root_now = !R::GuidZero(cs.guid) || cs.bound;
    in.gs_cut = gs_cut;
    in.leaked = true;  // first pass: the maps are read only when the rest says act
    in.excluded = R::CutDeadExcluded(gs);
    in.watch_ended = fc_this && !fc.running;
    in.end_ms = fc.end_ms;
    // review fix: a chain may still go on (the host's next plan of this cut waits to start here, or he is in this cut with no root
    // yet): the quiet trigger waits kCutDeadChainHoldMs (a helper network may hold the request for its successor)
    in.chain_wait = (g_guest.on && !g_guest.started && g_guest.plan.cut_no == g_rs.cut_no) ||
                    (cs.partner_cut && cs.partner_cut_no == g_rs.cut_no && R::GuidZero(cs.partner_guid));
    in.host_skip = g_dead.host_skip;
    in.stuck_due = g_dead.stuck_due;
    in.cap_due = g_dead.cap_due;
    in.acted = g_dead.acted;
    in.act_ms = g_dead.act_ms;
    in.quit_done = g_dead.quit_done;
    in.told = g_dead.told;
    in.now = now;
    // round 19 (B2): the soft triggers
    R::CutStallIn si;
    si.run_open = g_rs.on && !g_rs.ended;
    si.rootless_since = g_dead.rootless_since;
    si.now = now;
    si.refused_seen = g_dead.refused_ms > 0;
    si.refused_ms = g_dead.refused_ms;
    in.refused_due = R::CutStallRefusedDue(si);
    in.next_due = next_due;
    in.soft_on = g_cfg.stall;
    in.soft_spent = g_dead.soft_spent;
    in.soft_act = g_dead.soft_act;
    return in;
}
R::CutDeadStep DeadDecide(R::CutDeadIn& in, const storyjump::FollowCopy& fc, double now, bool fresh) noexcept {
    R::CutDeadStep st = R::CutDead(in);
    if (st == R::CutDeadStep::act || st == R::CutDeadStep::log_only || st == R::CutDeadStep::soft_none) {
        if (fresh || now >= g_dead.leak_next_ms) {
            g_dead.leak_next_ms = now + 500;
            DeadMaps(fc, &g_dead.leaked, &g_dead.droppable, g_dead.maps_why, sizeof(g_dead.maps_why));
        }
        in.leaked = g_dead.leaked;
        in.droppable = g_dead.droppable;
        st = R::CutDead(in);
    }
    return st;
}
void DeadApply(R::CutDeadStep st, const R::CutDeadIn& in, double now, std::uint64_t gs, const storyjump::FollowCopy& fc) noexcept {
    const R::CutDeadTrigger trig = R::CutDeadTriggerOf(in);
    if (st == R::CutDeadStep::log_only) {
        g_dead.told = true;
        char head[400];
        DeadCopyText(fc, now, head, sizeof(head));
        Log("[scene] cut follow: %s and her game keeps a cutscene request (trigger: %s): logged only (%s)", head, R::CutDeadTriggerName(trig),
            !g_cfg.dead ? "cut_dead_escape=0" : "cut_stall_rescue=0");
    } else if (st == R::CutDeadStep::act) {
        DeadAct(now, trig);
    } else if (st == R::CutDeadStep::soft_none) {  // round 19 (B2, critique K9a): no act, no quit; the soft triggers are spent
        g_dead.soft_spent = true;
        Log("[scene] cut follow: the stall rescue finds nothing of hers to drop (%s; trigger: %s; host cut #%u): left to the stuck-copy escape",
            g_dead.maps_why[0] ? g_dead.maps_why : "?", R::CutDeadTriggerName(trig), g_rs.cut_no);
    } else if (st == R::CutDeadStep::soft_failed) {  // round 19 (B2, critique K9b): never the title for a soft act
        Log("[scene] cut follow: the stall rescue's drop did not clear it (%.1f s after the drop, gs 0x%llX; host cut #%u): left to the stuck-copy escape",
            (now - g_dead.act_ms) / 1000.0, static_cast<unsigned long long>(gs), g_rs.cut_no);
        g_dead.acted = false;
        g_dead.soft_act = false;
        g_dead.soft_spent = true;
        g_dead.act_ms = 0;
    } else if (st == R::CutDeadStep::quit) {
        g_dead.quit_done = true;
        Log("[scene] cut follow: dead copy NOT cleared %.1f s after the drop (gs 0x%llX): back to the title (the fallback)", (now - g_dead.act_ms) / 1000.0,
            static_cast<unsigned long long>(gs));
        g_dead_note.due = true;
        g_dead_note.world = coop::LocalWorldSerial();
        g_dead_note.quit_ms = now;
        // the follow and its run end here with no resync ask: the title and the host's late-join offer replace this world
        if (g_guest.on && g_guest.plan.cut_no == g_rs.cut_no) g_guest.on = false;
        g_rs.ended = true;
        g_rs.ended_ms = now;
        if (g_rs.contained) cutdiff::EndContain(now, g_rs.cut_no);
        coop::GuestQuitToTitle(now, "her copy of the host's cutscene died and her game stayed in its cutscene state");
    }
}
// Round 19 (B2, S5; scenerules::CutReopen): the plan held at a stall wait point, re-opened once when she is freed.
void HeldTick(double now, bool gs_cut) noexcept {
    if (!g_held.on) return;
    const scene::CutSync cs = scene::GetCutSync();
    const R::CutPlanMsg& hp = g_held.g.plan;
    const int row = storycat::FindDemoNet(hp.net, hp.play, g_cfg.rows);
    R::CutReopenIn ri;
    ri.followed = row >= 0 && g_followed.Has(row, g_held.world);  // review fix (r19): started meanwhile by another path
    ri.on = g_cfg.stall;
    ri.held = true;
    ri.world_same = coop::LocalWorldSerial() == g_held.world;
    ri.plan_newest = g_lastplan.have && g_lastplan.m.cut_no == hp.cut_no && std::memcmp(g_lastplan.m.net, hp.net, 16) == 0;
    ri.his_cut_on = cs.partner_cut && cs.partner_cut_no == hp.cut_no;
    ri.freed = !gs_cut && !storyjump::FollowCutsceneRunning();  // wait point (c): the last watch over too
    ri.held_ms = g_held.held_ms;
    ri.now = now;
    const R::CutReopenStep st = R::CutReopen(ri);
    if (st == R::CutReopenStep::none) return;
    g_held.on = false;
    g_held.done_cut = hp.cut_no;
    std::memcpy(g_held.done_net, hp.net, 16);
    if (st == R::CutReopenStep::drop) return;
    if (st == R::CutReopenStep::too_old) {
        Log("[scene] cut follow: the host's plan for %s (his cut #%u, held %.1f s ago: a cutscene was playing here) is not re-opened: her game left the "
            "stalled cutscene state more than %.0f s after the hold (she would start far behind him; she waits behind his cutscene)",
            row >= 0 ? RowName(row) : "?", hp.cut_no, (now - g_held.held_ms) / 1000.0, R::kCutReopenMs / 1000.0);
        return;
    }
    // critique K14: the chain's watch fields as OnPlan carries them for a chain; only the start and the waits are new
    const GuestState& h = g_held.g;
    GuestState g = GuestState{};
    g.on = true;
    g.plan = hp;
    g.rx_ms = now;
    g.chain = h.chain;
    if (h.chain) {
        g.started_cut_no = h.started_cut_no;
        g.chain_end = h.chain_end;
        g.started_ms = h.started_ms;
        g.max_behind = h.max_behind;
        g.gate_counts = h.gate_counts;
        g.otgc_write0 = h.otgc_write0;
    }
    g.back_ok = h.back_ok;
    g.back_carried = h.back_carried;
    for (int k = 0; k < 3; ++k) g.back_pos[k] = h.back_pos[k];
    g.back_face[0] = h.back_face[0];
    g.back_face[1] = h.back_face[1];
    g.back_world = h.back_world;
    g_guest = g;
    Log("[scene] cut follow: the host's plan for %s (his cut #%u, held %.1f s ago: a cutscene was playing here) re-opened: her game left the stalled "
        "cutscene state",
        row >= 0 ? RowName(row) : "?", hp.cut_no, (now - g_held.held_ms) / 1000.0);
}
// Every guest tick after ResyncTick.
void DeadTick(double now) noexcept {
    DeadQuitNoteTick(now);
    DeadRefusalTick(now);  // round 19 (B2, K10): before the early return
    const bool watch = (g_dead.acted && !g_dead.finished && !g_dead.quit_done) || (g_rs.on && !g_rs.ended);
    if (!watch && !g_held.on) return;  // nothing to watch
    std::uint64_t gs = 0;
    const bool gs_cut = DeadGsCut(&gs);
    // the clear after the act (GuestPlayTick may end the run in this same tick)
    if (g_dead.acted && !g_dead.finished && !g_dead.quit_done && !gs_cut) {
        g_dead.finished = true;
        // round 19 (B2, S6): her native line only while the host's cut still runs and not after the stall rescue
        const scene::CutSync c0 = scene::GetCutSync();
        const char* skip = g_cfg.stall ? R::CutDeadLineSkip(g_dead.trig, c0.partner_cut && c0.partner_cut_no == g_dead.cut_no) : nullptr;
        if (skip) {
            Log("[scene] cut follow: dead copy cleared: her game left the cutscene state %.1f s after the drop (host cut #%u); her line not posted (%s)",
                (now - g_dead.act_ms) / 1000.0, g_dead.cut_no, skip);
        } else {
            char name[64] = {}, t[200];
            link::PeerName(name, sizeof(name), nullptr, nullptr);
            notice::rules::CutDeadText(name, false, t, sizeof(t));
            const nativeui::PostVerdict v = nativeui::PostFrom("cut-dead", t);
            Log("[scene] cut follow: dead copy cleared: her game left the cutscene state %.1f s after the drop (host cut #%u); her line %s",
                (now - g_dead.act_ms) / 1000.0, g_dead.cut_no, nativeui::PostVerdictText(v));
        }
    }
    HeldTick(now, gs_cut);  // round 19 (B2, S5)
    if (!g_rs.on || g_rs.ended) return;
    DeadSync();
    const scene::CutSync cs = scene::GetCutSync();
    const storyjump::FollowCopy fc = storyjump::FollowCopyView();
    const bool fc_this = fc.any && fc.started_ms >= g_rs.her_start_ms - 1;
    if (fc_this && !g_dead.have_snap) {
        g_dead.have_snap = true;
        g_dead.snap = fc.snap;
    }
    const bool root_now = !R::GuidZero(cs.guid) || cs.bound;
    if (!R::GuidZero(cs.guid)) {
        g_dead.root_ever = true;
        if (!DeadRootSeen(cs.guid) && g_dead.n_roots < 8) std::memcpy(g_dead.roots[g_dead.n_roots++], cs.guid, 16);  // round 19 (B2, S4)
    }
    if (cs.bound) g_dead.bound_ever = true;
    if (fc_this) {
        g_dead.root_ever = g_dead.root_ever || fc.root_seen;
        g_dead.bound_ever = g_dead.bound_ever || fc.bound;
        if (fc.frame_max > g_dead.frame_max) g_dead.frame_max = fc.frame_max;
    }
    // round 19 (B2): the stall (critique K7) and S4's host-root path (no plan: his root of the same cut moved to one her copies
    // never showed while she is stalled kCutDeadChainHoldMs; critique K13)
    g_dead.rootless_since = R::CutStallSince(g_dead.rootless_since, R::CutStallCounts(gs_cut, root_now, gs), now);
    const bool host_moved = cs.partner_cut && cs.partner_cut_no == g_rs.cut_no && !R::GuidZero(cs.partner_guid) && !DeadRootSeen(cs.partner_guid);
    const bool played = g_dead.root_ever || g_dead.bound_ever || g_dead.frame_max > 0;
    const bool moved_due = R::CutStallHostMovedDue(true, played, host_moved, g_dead.rootless_since, now);
    if (moved_due && !g_dead.moved_told && !g_dead.acted && !g_dead.soft_spent) {
        g_dead.moved_told = true;
        const storycat::RootRow* r = storycat::Root(storycat::FindRoot(cs.partner_guid));
        Log("[scene] cut follow: the host moved on to %s (his cut #%u) while her copy is stalled %.1f s with no sequence: the stall rescue",
            r ? r->name : "a root not in the table", cs.partner_cut_no, (now - g_dead.rootless_since) / 1000.0);
    }
    R::CutDeadIn in = DeadInput(now, gs_cut, gs, cs, fc, moved_due);
    const R::CutDeadStep st = DeadDecide(in, fc, now, false);
    DeadApply(st, in, now, gs, fc);
}

// Round 19 (B2, S4): a host plan waits at one of the three wait points while her copy is stalled (3 s): the same act as DeadTick's
// (its guards: no root, not excluded, something of hers to drop), then the plan's next try starts its network here. Game thread.
bool StallRescue(double now, char point, bool plan_here) noexcept {
    g_guest.wait_point = point;  // Hold remembers the plan for S5 when this wait expires
    if (!g_rs.on || g_rs.ended || !DeadStallNow()) return false;
    R::CutStallIn si;
    si.run_open = true;
    si.rootless_since = g_dead.rootless_since;
    si.now = now;
    si.plan_waits = true;
    si.plan_here = plan_here;
    const storyjump::FollowCopy fc = storyjump::FollowCopyView();
    // run 20261220-123045: only a copy that played; a watch still running (her network may still hand over) waits 15 s
    si.played = g_dead.root_ever || g_dead.bound_ever || g_dead.frame_max > 0 || (fc.any && (fc.root_seen || fc.bound || fc.frame_max > 0));
    si.watch_running = fc.any && fc.running;
    si.chain = g_guest.chain && g_guest.plan.cut_no == g_rs.cut_no;  // review fix (r19): a helper network may bridge her own chain
    if (!R::CutStallNextDue(si)) return false;
    std::uint64_t gs = 0;
    const bool gs_cut = DeadGsCut(&gs);
    const scene::CutSync cs = scene::GetCutSync();
    R::CutDeadIn in = DeadInput(now, gs_cut, gs, cs, fc, true);
    const R::CutDeadStep st = DeadDecide(in, fc, now, true);
    if (st == R::CutDeadStep::act) {
        const int row = storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play, g_cfg.rows);
        Log("[scene] cut follow: the host's plan for %s (his cut #%u%s) meets her stalled copy of host cut #%u (wait point %c: %s; stalled %.1f s): the "
            "stall rescue",
            row >= 0 ? RowName(row) : "?", g_guest.plan.cut_no, g_guest.chain ? ", the next network of the cut she follows" : "", g_rs.cut_no, point,
            point == 'a' ? "this game plays a cutscene of its own" : point == 'b' ? "a cutscene is playing" : "the last followed cutscene is still being watched",
            (now - g_dead.rootless_since) / 1000.0);
    }
    DeadApply(st, in, now, gs, fc);
    if (st != R::CutDeadStep::act) return false;
    g_guest.rescued = true;
    g_guest.next_try = now + 300;
    return true;
}

// ---------------------------------------------------------------- round 18 (B2c): the black-screen lift (the guest)
// docs/coop-session.md "The black screen of a sequence (r18)"; scenerules::BlackLift. 4 Hz: the game's fade left black with no
// cutscene here while something of the host's or hers is pending: one line per black spell, a lift in the two shapes it names.
struct BlackState {
    double next_ms = 0;
    double since = 0;              // this black spell began (0: none)
    bool told = false;
    double last_lift = -1e18;
    double test_done_end = -1;     // cut_black_test: the copy end its test black was made (or given up) for
} g_black;
// cut_black_test (a hidden run): once her followed copy ended and her game is out of its cutscene with no fade, a black fade with no
// fade in of ours (a chain's fade-out whose next network never runs here).
void BlackTestTick(double now, const storyjump::FollowCopy& fc, const scene::CutSync& cs) noexcept {
    if (!g_cfg.black_test || !fc.any || fc.running || fc.end_ms == g_black.test_done_end) return;
    if (now - fc.end_ms > 8000) {
        g_black.test_done_end = fc.end_ms;
        Log("[scene] cut_black_test: her game was not out of its cutscene with no fade within 8 s of her copy's end: no test black");
        return;
    }
    std::uint64_t gs = 0;
    if (cs.kind != 0 || DeadGsCut(&gs) || R::CutDeadExcluded(gs) || movefade::FadeState() != 0) return;
    g_black.test_done_end = fc.end_ms;
    movefade::TestBlack("cut_black_test: her followed copy ended");
}
void BlackTick(double now) noexcept {
    if (g_cfg.role != 2 || now < g_black.next_ms) return;
    g_black.next_ms = now + 250;
    // review fix: nothing (no game call) out of a played world: no local player, a load / setup / area change or another excluded
    // state, or between the dead-copy fallback's QuitGame and her next world (its title fade is the game's)
    std::uint64_t gs = 0;
    const bool gs_cut = DeadGsCut(&gs);
    game::Entity* me = nullptr;
    if (g_dead_note.due || !game::TryGetLocalPlayer(&me) || !me || R::CutDeadExcluded(gs)) {
        g_black.since = 0;
        g_black.told = false;
        return;
    }
    const storyjump::FollowCopy fc = storyjump::FollowCopyView();
    const scene::CutSync cs = scene::GetCutSync();
    BlackTestTick(now, fc, cs);
    R::BlackLiftIn in;
    in.fade = movefade::FadeState();
    if (in.fade != 1 && in.fade != 2) {  // the cheap path: no black, no spell
        g_black.since = 0;
        g_black.told = false;
        return;
    }
    in.on = g_cfg.black;
    in.host_cut = cs.partner_cut;
    in.held = scene::GetView().hold;
    in.copy_recent = fc.any && !fc.running && now - fc.end_ms < R::kBlackRecentMs;
    in.relay_hold = g_relay.held;
    in.plan_wait = g_guest.on && !g_guest.started && now - g_guest.rx_ms < R::kBlackPlanWaitMs;  // review fix: its copy owns the fade
    in.kind = cs.kind != 0 ? cs.kind : gs_cut ? 1 : 0;
    in.excluded = R::CutDeadExcluded(gs);
    in.cover = movefade::CoverRunning();
    if (!R::BlackDetect(in)) {
        g_black.since = 0;
        g_black.told = false;
        return;
    }
    if (g_black.since <= 0) g_black.since = now;
    in.black_since = g_black.since;
    in.last_lift = g_black.last_lift;
    in.told = g_black.told;
    in.now = now;
    const R::BlackLiftStep st = R::BlackLift(in);
    if (st != R::BlackLiftStep::seen && st != R::BlackLiftStep::lift) return;
    g_black.told = true;
    char host[120], copy[260], relay[120];
    if (cs.partner_cut) {
        const storycat::RootRow* r = storycat::Root(storycat::FindRoot(cs.partner_guid));
        std::snprintf(host, sizeof(host), "host cut #%u %s", cs.partner_cut_no, r ? r->name : R::GuidZero(cs.partner_guid) ? "(no root yet)" : "(a root not in the table)");
    } else {
        std::snprintf(host, sizeof(host), "the host in no cut");
    }
    if (fc.any && !fc.running) std::snprintf(copy, sizeof(copy), "her last copy %s %.1f s ago", fc.how, (now - fc.end_ms) / 1000.0);
    else if (fc.any) std::snprintf(copy, sizeof(copy), "her copy's watch still runs");
    else std::snprintf(copy, sizeof(copy), "no copy of hers yet");
    if (g_relay.held) {
        char nt[40];
        R::GuidText(g_relay.net, nt, sizeof(nt));
        std::snprintf(relay, sizeof(relay), "cut relay holds 1 set: network %s, %.0f s", nt, (now - g_relay.held_at) / 1000.0);
    } else {
        std::snprintf(relay, sizeof(relay), "cut relay holds 0 sets");
    }
    const double black_s = (now - g_black.since) / 1000.0;
    if (st == R::BlackLiftStep::lift) {
        g_black.last_lift = now;
        Log("[scene] black screen lifted: black %.1f s with no cutscene here (%s, held %d, %s, %s; fade %d)", black_s, host, in.held ? 1 : 0, copy, relay, in.fade);
        movefade::Lift("a black screen with no cutscene here");
        return;
    }
    Log("[scene] black screen seen: black %.1f s with no cutscene here (%s, held %d, %s, %s; fade %d): not lifted (%s)", black_s, host, in.held ? 1 : 0, copy, relay,
        in.fade, !in.on ? "cut_black_lift=0" : !R::BlackActs(in) ? "no copy or held set of hers" : "lifted under 30 s ago");
}

R::CutNetHere HereOf(storyjump::CutHere h) noexcept {
    switch (h) {
        case storyjump::CutHere::present: return R::CutNetHere::present;
        case storyjump::CutHere::absent: return R::CutNetHere::absent;
        case storyjump::CutHere::never: return R::CutNetHere::never;
        case storyjump::CutHere::unknown: break;
    }
    return R::CutNetHere::unknown;
}

void GuestStartTick(double now) noexcept {
    if (now < g_guest.next_try) return;
    g_guest.next_try = now + R::kCutFollowRetryMs;
    g_guest.wait_point = 0;  // round 19 (B2): set by StallRescue at one of its wait points only
    // issue #2 (step 1): the teleport's landing, 0.6 s after it (run 20261207-093814's snap left her at z 502.59 and said ok)
    if (g_guest.tp_check_ms > 0 && now >= g_guest.tp_check_ms) {
        g_guest.tp_check_ms = 0;
        double p[3] = {};
        if (LocalPos(p) && !R::LandedOk(g_guest.tp_target[2], p[2])) {
            const double dz = p[2] - g_guest.tp_target[2];
            if (g_guest.tp_tries < 2) {
                ++g_guest.tp_tries;
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayer(g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], game::TeleportMode::place, m, sizeof(m));
                g_guest.tp_ms = now;
                g_guest.tp_check_ms = now + 600;
                Log("[scene] cut follow: the teleport left Sam at z %.2f (dz %.1f from the place's height): placed again: %s", p[2], dz, ok ? "ok" : m[0] ? m : "refused");
                return;
            }
            char b[160];
            std::snprintf(b, sizeof(b), "the teleport left Sam in the air (dz %.1f after %d placements)", dz, g_guest.tp_tries);
            return Hold(b);
        }
    }
    const scene::CutSync cs = scene::GetCutSync();
    R::CutFollowIn in;
    in.enabled = g_cfg.on;
    in.local_guest = g_cfg.role == 2;
    in.host_save = true;  // g_cfg.on needs it
    in.session = coop::Active() && coop::SessionRole() == 2;
    const int plan_row = storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play, g_cfg.rows);
    in.catalogued = plan_row >= 0;
    in.in_world = in.session && coop::WorldReady(nullptr);
    in.area_change = storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    in.host_area = g_guest.plan.area == R::kNoArea ? -1 : g_guest.plan.area;
    in.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    // issue #2: her own in-game cutscene before the held demo does not stop the host's plan for it; nor her own copy's lead-in
    // after the pull fired for the host's cut (her set is made into this plan when her mission comes to it: lead_in waits for
    // it), nor the cut she follows already (chain: a plan for the next network of that cut, 3e)
    const bool relay = PlanIsHeld();
    const bool lead_in = !relay && g_pull.fired_for != 0 && g_pull.fired_for == g_guest.plan.cut_no;
    // issue #2 stage 3: her own copy of the planned cut runs here already, linked with it (her own trigger was not held and the
    // host's pull by its root put him into it, run 20261207-211007): nothing to start; never 'held' behind a cut she plays
    // (only when her linked root is the planned network's: a plan for another network of that cut takes the normal path)
    const storycat::RootRow* lroot = storycat::Root(storycat::FindRoot(cs.guid));
    const storycat::DemoRow* lrow = lroot ? storycat::Demo(lroot->row) : nullptr;
    if (!relay && cs.kind != 0 && cs.linked && cs.partner_cut && cs.partner_cut_no == g_guest.plan.cut_no && lrow &&
        std::memcmp(lrow->net, g_guest.plan.net, 16) == 0) {
        const storycat::DemoRow* dr = storycat::Demo(plan_row);
        Log("[scene] cut follow: the host's plan for his cut #%u names %s, which this game already plays linked with his (its own copy): nothing to start",
            g_guest.plan.cut_no, dr ? dr->name : "?");
        if (!ChainBackToEnd()) g_guest.on = false;
        return;
    }
    in.local_cut = cs.kind != 0 && !relay && !lead_in && !g_guest.chain;
    // issue #2 stage 3: her pull for this cut still waits at its trigger (PullWatchTick ends it after kPullPlanWaitMs)
    in.pull_placed = g_pull.st == PullSt::placed && !g_pull.from_ask && g_pull.for_cut == g_guest.plan.cut_no;
    in.plan_age_ms = now - g_guest.rx_ms;
    const R::CutFollowVerdict v = R::CutFollowGate(in);
    if (v.step == R::CutFollowStep::held) return Hold(v.why);
    // issue #2 r5 stage 6 (cut_follow_area_s): a plan that waits for her area (her area change and its load, the host in another
    // area) stays open while his cut for it runs; once she is in his area the windows below count from her arrival
    R::CutAreaIn ain;
    ain.area_s = g_cfg.area_s;
    ain.area_wait = v.step == R::CutFollowStep::wait && (v.area || (!in.in_world && (g_guest.area_seen || in.area_change)));
    ain.his_cut_on = cs.partner_cut && cs.partner_cut_no == g_guest.plan.cut_no;
    ain.rx_ms = g_guest.rx_ms;
    ain.now = now;
    if (g_cfg.area_s > 0) {
        if (ain.area_wait && !g_guest.area_seen) {
            g_guest.area_seen = true;
            Log("[scene] cut follow (area): the host's plan for his cut #%u (%s, area %u) is waiting for her area (%s; this game in area %d): open up to %d s "
                "while his cut runs (cut_follow_area_s)",
                g_guest.plan.cut_no, plan_row >= 0 ? RowName(plan_row) : "?", static_cast<unsigned>(g_guest.plan.area), v.why, in.local_area, g_cfg.area_s);
        } else if (!ain.area_wait && g_guest.area_seen && g_guest.arrived_ms <= 0) {
            g_guest.arrived_ms = now;
            Log("[scene] cut follow (area): this game is in his area (area %d) %.1f s after his plan for cut #%u (%s): his cut %s",
                in.local_area, (now - g_guest.rx_ms) / 1000.0, g_guest.plan.cut_no, plan_row >= 0 ? RowName(plan_row) : "?",
                ain.his_cut_on ? "still runs: the follow goes on (a late link, no frame seek)" : "is over");
        }
    }
    ain.area_seen = g_guest.area_seen;
    ain.arrived_ms = g_guest.arrived_ms;
    const R::CutAreaOut aw = R::CutAreaWindow(ain);
    if (aw.step == R::CutAreaStep::ended && !g_guest.tp_tried && !g_guest.forced) {
        char b[260];
        std::snprintf(b, sizeof(b), "(area) %s (cut_follow_area_s: the fact mirror and the resync bring its outcome)", aw.why);
        return Hold(b);
    }
    if (aw.step == R::CutAreaStep::expired) {
        char b[260];
        std::snprintf(b, sizeof(b), "(area) %s (%d s): %s", aw.why, g_cfg.area_s, v.why);
        return Hold(b);
    }
    if (aw.step == R::CutAreaStep::wait) {
        g_guest.wait_why = v.why;
        std::snprintf(g_guest.wait_msg, sizeof(g_guest.wait_msg), "(area) %s: %s", aw.why, v.why);
        return;
    }
    // round 35 puppet phase 2 (design-final 4.2): the host's boss-fight cutscene (missions 615 / 20615 / 20610) is never followed
    // here, in any boss mode: its network would set the mission's facts in her world. Held before anything moves Sam.
    // Issue #2 stage 2: the row's boss column (demo-review.txt) in place of the play fact name's parse.
    if (const storycat::DemoRow* d = storycat::Demo(plan_row)) {
        if (storycat::DemoBoss(*d)) {
            char t[200], b[260];
            R::BossFightCutText(d->name, d->mission, t, sizeof(t));
            std::snprintf(b, sizeof(b), "refused: %s", t);
            return Hold(b);
        }
    }
    // issue #2 r5 stage 4: the fact mirror moves facts the row's Scene reads (set now, a passing deferral, or set < 2 s ago)
    const double mirror_ms = g_cfg.active_gate ? cutmirror::RowPendingMs(plan_row, now) : 0;
    if (mirror_ms > 0 && !g_guest.mirror_wait) {
        g_guest.mirror_wait = true;
        Log("[scene] cut follow: the fact mirror moves facts that %s (row %d) reads: its start waits up to cut_follow_stream_s (%d s)",
            plan_row >= 0 ? RowName(plan_row) : "?", plan_row, g_cfg.stream_s);
    }
    // issue #2: cut_follow_stream_s while her own copy's lead-in runs or after a teleport (its scene streams in), or while the fact
    // mirror moves the row's facts, else 3 s
    // issue #2 r5 stage 5: forced: its network has kForceNetMs from the override (then everything back, held)
    double window_ms = g_guest.forced ? R::kForceNetMs : lead_in || g_guest.tp_tried || g_guest.mirror_wait ? g_cfg.stream_s * 1000.0 : R::kCutFollowStartMs;
    // round 19 (B2, S4; critique K11): cut_follow_stream_s for a chain plan, or while her copy is stalled (or was rescued for this plan)
    window_ms = R::CutStallWindowMs(g_cfg.stall, g_guest.chain, DeadStallNow() || g_guest.rescued, window_ms, g_cfg.stream_s);
    // issue #2 r5 stage 6: from her arrival in his area after an area wait (aw.from_ms), else from the plan's arrival
    const bool expired = R::CutFollowExpired(aw.from_ms, g_guest.forced && g_guest.force_ms > g_guest.tp_ms ? g_guest.force_ms : g_guest.tp_ms, now, window_ms);
    auto wait = [&](const char* why) {
        if (expired) {
            char b[300];
            std::snprintf(b, sizeof(b), "not startable within %.0f s: %s", window_ms / 1000.0, why);
            return Hold(b);
        }
        std::snprintf(g_guest.wait_msg, sizeof(g_guest.wait_msg), "%s", why);
    };
    if (v.step == R::CutFollowStep::wait) {
        g_guest.wait_why = v.why;
        // round 19 (B2, S4, critique K12): wait point (a), CutFollowGate's "this game plays a cutscene of its own" (a plan of a new host
        // cut meets her stall here and never reaches FollowCutscene); its network's presence read here (CutGo has not run yet)
        if (in.local_cut && std::strcmp(v.why, "this game plays a cutscene of its own") == 0) {
            bool here = false;
            if (DeadStallNow() && now - g_dead.rootless_since >= R::kCutStallNextMs) {
                char hm[220] = {};
                here = storyjump::FollowCutsceneHere(g_guest.plan.net, g_guest.plan.play, hm, sizeof(hm)) == storyjump::CutHere::present;
            }
            if (StallRescue(now, 'a', here)) return;
        }
        return wait(v.why);
    }
    if (lead_in) return wait("this game's own copy runs its lead-in (the pull fired for this cut): her mission's play fact set is made into this plan");
    // review fix: this game's own registry first (read only): nothing moves Sam or starts anything for a plan it cannot take
    char hmsg[220] = {}, smsg[200] = {};
    R::CutGoIn gi;
    gi.here = HereOf(storyjump::FollowCutsceneHere(g_guest.plan.net, g_guest.plan.play, hmsg, sizeof(hmsg)));
    gi.tried = g_guest.tp_tried;
    if (const storycat::DemoRow* mr = storycat::Demo(plan_row)) {
        const storyrules::Summary s = story::GetSummary();
        gi.mission = R::MissionInProgress(mr->mission, s.valid, s.progress_id, s.progress_count, storyrules::Summary::kMaxProgress);
    }
    double org[3] = {};
    storyjump::SceneActivity act;
    if (gi.here == R::CutNetHere::absent) {
        // issue #2 r5 stage 2 (cut_active_gate): its Scene's activation here too (read only)
        gi.scene_known = storyjump::FollowCutsceneScene(g_guest.plan.net, g_guest.plan.play, org, &gi.radius_m, smsg, sizeof(smsg),
                                                        g_cfg.active_gate ? &act : nullptr);
        double p[3] = {};
        if (gi.scene_known && LocalPos(p)) gi.dist_m = std::hypot(p[0] - org[0], p[1] - org[1]);
    }
    // GitHub issue #27: a short row's or a guarded teleport is never made (CutFollowNext holds it)
    const double plan_len_s = storycat::DemoRowSeconds(plan_row);
    gi.short_cut = R::CutShort(plan_len_s, g_cfg.short_s);
    gi.guard = scene::MoveGuard();
    gi.max_m = g_cfg.follow_max_m;
    const char* force_not = nullptr;  // issue #2 r5 stage 5: why the override does not apply (the inactive hold's line names it)
    if (g_cfg.active_gate) {
        gi.active_gate = true;
        gi.scene_active = act.active;
        gi.mirror_pending_ms = mirror_ms;  // issue #2 r5 stage 4
        const storycat::DemoRow* dr = storycat::Demo(plan_row);
        if (dr) {
            gi.room_parent = dr->room_parent != 0;
            gi.force_safe = dr->force_safe != 0;
        }
        // issue #2 r5 stage 5 (cut_force): route R2 when her Scene is known inactive and the mirror will not move it
        R::CutForceIn fi;
        fi.enabled = g_cfg.force;
        fi.scene_active = gi.here == R::CutNetHere::absent ? act.active : -1;
        fi.room_parent = gi.room_parent;
        fi.boss = dr && storycat::DemoBoss(*dr);
        fi.force_safe = gi.force_safe;
        fi.mirror_pending_ms = mirror_ms;
        fi.calls_ok = g_cfg.force && fi.scene_active == 0 && storyjump::ForceFollowCallsOk();
        fi.resync = g_cfg.resync && scene::PeerTakesResync();
        fi.refused = g_guest.force_refused;
        force_not = R::CutForceRoute(fi);
        gi.force = force_not == nullptr;
        gi.forced = g_guest.forced;
        gi.settled = g_guest.tp_check_ms == 0 &&
                     (now - g_guest.tp_ms >= R::kForceSettleMs || (g_guest.tp_streams_ok && act.active >= 0 && act.streams != g_guest.tp_streams));
    }
    const R::CutGoOut go = R::CutFollowNext(gi);
    char b[460];
    switch (go.go) {
        case R::CutGo::hold:
            // issue #2: her own copy of it runs already (her trigger, the pull, a chained demo of her own): nothing to start
            if (gi.here == R::CutNetHere::never && (g_guest.chain || cs.kind != 0)) {
                const storycat::DemoRow* dr = storycat::Demo(plan_row);
                Log("[scene] cut follow: the host's plan for his cut #%u names %s, which this game already plays (its own copy): nothing to start (%s)",
                    g_guest.plan.cut_no, dr ? dr->name : "?", hmsg);
                HeldForget(g_guest.plan);  // review fix (r19): never re-opened after her own copy played it
                if (!ChainBackToEnd()) g_guest.on = false;
                return;
            }
            if (go.why == R::kWhySceneInactive) {  // issue #2 r5 stage 2: "(activated 0[, parent X inactive])" (the scenarios' text)
                std::snprintf(b, sizeof(b), "%s (activated 0%s%s%s): no teleport; %s; %s%s%s", go.why, act.parent[0] ? ", parent " : "", act.parent,
                              act.parent[0] ? " inactive" : "", hmsg, smsg, g_cfg.force && force_not ? "; not forced: " : "",
                              g_cfg.force && force_not ? force_not : "");
                return Hold(b);
            }
            if (go.why == R::kWhyShortNoTeleport || go.why == R::kWhyFarNoTeleport || go.why == gi.guard) {  // GitHub issue #27: the teleport vetoed (its length, the distance)
                std::snprintf(b, sizeof(b), "%s (%s, %.0f s; %.0f m away): %s%s%s", go.why, RowName(plan_row), plan_len_s, gi.dist_m, hmsg,
                              smsg[0] ? "; " : "", smsg);
                return Hold(b);
            }
            std::snprintf(b, sizeof(b), "%s: %s%s%s", go.why, hmsg, smsg[0] ? "; " : "", smsg);
            return Hold(b);
        case R::CutGo::wait:
            std::snprintf(b, sizeof(b), "%s: %s", go.why, hmsg);
            return wait(b);
        case R::CutGo::teleport: {
            // issue #2 (step 1): place mode at a known height, never the snap from z 500 (run 20261207-093814 left her in the air at
            // z 502.59). Near the host where his cutscene began: 4 m back from his trigger place along his heading (outside its
            // edge: her own trigger is the pull's business), else his position in the plan; never his in-cutscene Sam's later moves.
            // The game streams the scene in around it.
            g_guest.tp_tried = true;
            g_guest.tp_mission = gi.mission;   // issue #2 r5 stage 3: a resync's reason 3 when its mission is not in progress here
            g_guest.tp_streams = act.streams;  // issue #2 r5 stage 5: the force step waits for a stream state to move (or 3 s)
            g_guest.tp_streams_ok = act.active >= 0;
            // issue #2 r5 stage 2: the pose before it, for the put-back (a pose carried from the plan this one replaced is kept)
            if (!g_guest.back_ok) {
                g_guest.back_ok = LocalPose(g_guest.back_pos, g_guest.back_face);
                g_guest.back_world = coop::LocalWorldSerial();
            }
            const char* src = "the host's position in his plan";
            for (int k = 0; k < 3; ++k) g_guest.tp_target[k] = g_guest.plan.pos[k];
            if (g_pull.place_ok && g_pull.partner_cut == g_guest.plan.cut_no) {
                const R::CutPullPlaceOut& pl = g_pull.place;
                g_guest.tp_target[0] = pl.pos[0] - pl.face[0] * 4.0;
                g_guest.tp_target[1] = pl.pos[1] - pl.face[1] * 4.0;
                g_guest.tp_target[2] = pl.pos[2];
                src = "4 m behind the host's trigger place";
            }
            char m[200] = {};
            movefade::Cover("the cut follow");  // GitHub issue #27 (move_fade=1)
            const bool ok = game::TeleportLocalPlayer(g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], game::TeleportMode::place, m, sizeof(m));
            g_guest.tp_ms = now;
            g_guest.next_try = now + 500;
            g_guest.tp_tries = 1;
            g_guest.tp_check_ms = ok ? now + 600 : 0;
            Log("[scene] cut follow: teleported %s (%.1f %.1f %.1f; the scene of the host's cutscene: %s; %.0f m away) for it to stream in: %s; %s", src,
                g_guest.tp_target[0], g_guest.tp_target[1], g_guest.tp_target[2], smsg, gi.dist_m, ok ? "ok" : m[0] ? m : "refused", go.why);
            return;
        }
        case R::CutGo::force: {
            // issue #2 r5 stage 5, route R2: her Scene forced active by the condition-cache override (her world only), then the
            // network's stream window (kForceNetMs); her copy is contained from its start and asks for the resync (reason 2)
            char fm[300] = {};
            const bool host_live = cs.partner_cut && cs.partner_cut_no == g_guest.plan.cut_no;
            const storyjump::ForceStep st = storyjump::ForceFollowRow(now, plan_row, host_live, fm, sizeof(fm));
            if (st == storyjump::ForceStep::forced) {
                g_guest.forced = true;
                g_guest.force_ms = now;
                g_guest.next_try = now + 300;
                g_fs = ForceState{};
                g_fs.on = true;
                g_fs.row = plan_row;
                g_fs.cut_no = g_guest.plan.cut_no;
                g_fs.world = coop::LocalWorldSerial();
                g_fs.forced_ms = g_fs.last_cut_ms = now;
                Log("[scene] cut follow: forced its Scene active (%s, row %d; %s): %s; its network has %.0f s to stream in (host cut #%u)", RowName(plan_row),
                    plan_row, fm, go.why, R::kForceNetMs / 1000.0, g_guest.plan.cut_no);
                return;
            }
            if (st == storyjump::ForceStep::active) {  // activated meanwhile (the mirror, a notify): the activated path next try
                std::snprintf(b, sizeof(b), "its Scene is activated now: %s", fm);
                return wait(b);
            }
            if (st == storyjump::ForceStep::wait) {
                std::snprintf(b, sizeof(b), "the override waits: %s", fm);
                return wait(b);
            }
            g_guest.force_refused = true;
            std::snprintf(b, sizeof(b), "force refused: %s; no byte written (%s)", fm, R::kWhySceneInactive);
            return Hold(b);
        }
        case R::CutGo::start: break;
    }
    char how[96] = {}, msg[260] = {};
    cutdiff::BeforeStart(now, g_guest.plan.cut_no);  // round 39 G47: her game before the scene (once per cut)
    storyjump::CutWaitWhy ww = storyjump::CutWaitWhy::none;
    const storyjump::CutStart r =
        storyjump::FollowCutscene(now, g_guest.plan.net, g_guest.plan.play, how, sizeof(how), msg, sizeof(msg), relay ? &g_relay.set : nullptr, &ww);
    char nt[40];
    Guid(g_guest.plan.net, nt, sizeof(nt));
    if (r == storyjump::CutStart::started) {
        // D5 i: the network runs from now; the game's flags rise ~30 ms later (run 20261207-153649). Sam from this frame.
        sync::ForceCutscene(kForceCutMs, "the follow start of the host's cutscene");
        if (relay) EndHold();  // her set is made (FollowCutscene); out of the armed table
        g_followed.Add(plan_row, coop::LocalWorldSerial());  // 3d
        HeldForget(g_guest.plan);  // review fix (r19): a held plan started by this path is never re-opened (S5)
        g_guest.started = true;
        g_guest.started_ms = now;
        g_guest.started_cut_no = g_guest.plan.cut_no;
        if (g_guest.area_seen) g_area_late_cut = g_guest.plan.cut_no;  // issue #2 r5 stage 6: its link window grows by cut_follow_area_s
        g_guest.gate_counts = gate::Ok();
        g_guest.otgc_write0 = g_guest.gate_counts ? gate::GetCounts().otgc_write : 0;
        Log("[scene] cut follow: this game starts the same network %s (%s): %s", nt, how, msg);
        // review fix (r5 finding 1): an older host cut's run nothing watches is ended before this one's starts
        if (g_rs.on && !g_rs.ended && g_rs.cut_no != g_guest.plan.cut_no) CloseOrphanRun(now, "the follow of the host's next cut starts");
        const storycat::DemoRow* dr = storycat::Demo(plan_row);
        cutdiff::Started(now, g_guest.plan.cut_no, dr ? dr->name : nullptr);
        // issue #2 r5 stage 5: the copy of a forced Scene (contained from its start; reason 2)
        const bool forced = g_fs.on && g_fs.cut_no == g_guest.plan.cut_no;
        if (forced) g_fs.started = true;
        ResyncStarted(now, g_guest.tp_tried && (g_guest.tp_mission == 0 || gi.mission == 0), forced);  // issue #2 r5 stage 3
        return;
    }
    if (r == storyjump::CutStart::refused) return Hold(msg);
    // round 19 (B2, S4): wait points (b) WorldGate's "a cutscene is playing" (the tester's row 12 plan) and (c) "the last followed
    // cutscene is still being watched"; its network waits in her registry (CutGo said present)
    if (ww == storyjump::CutWaitWhy::cut_playing || ww == storyjump::CutWaitWhy::watch_busy)
        if (StallRescue(now, ww == storyjump::CutWaitWhy::cut_playing ? 'b' : 'c', gi.here == R::CutNetHere::present)) return;
    wait(msg);
}

void GuestPlayTick(double now) noexcept {
    const scene::CutSync cs = scene::GetCutSync();
    const bool running = storyjump::FollowCutsceneRunning();
    if (running) g_guest.watched = true;
    if (!running && cs.kind == 0 && now - g_guest.started_ms > 2000) {
        char w[96];
        if (g_guest.gate_counts) std::snprintf(w, sizeof(w), "%u OTGC write requests while it ran", gate::GetCounts().otgc_write - g_guest.otgc_write0);
        else std::snprintf(w, sizeof(w), "OTGC write requests not counted (the online gate is not in)");
        Log("[scene] cut follow: the followed cutscene is over here (host cut #%u; at most %u frames behind the host; %s); this game stays where it ended",
            g_guest.plan.cut_no, g_guest.max_behind, w);
        g_guest.on = false;
        const bool moved = cutdiff::Ended(now, g_guest.plan.cut_no);  // round 39 G47: the end diff, the wide lock, the 30 s diff
        ResyncEnded(now, g_guest.plan.cut_no, moved);  // issue #2 r5 stage 3
        return;
    }
    if (now - g_guest.started_ms > 600000) {  // a cutscene of ours never outlasts 10 min: stop watching
        // round 18 (B1): no sequence here and her game in a cutscene state: the dead-copy escape first (10 s for it)
        if (R::GuidZero(cs.guid) && !cs.bound && DeadGsCut() && g_rs.on && !g_rs.ended && g_rs.cut_no == g_guest.plan.cut_no) {
            DeadSync();
            if (!g_dead.cap_due) {
                g_dead.cap_due = true;
                g_dead.cap_ms = now;
                Log("[scene] cut follow: 10 min and no sequence here while her game is in a cutscene state (host cut #%u): the dead-copy escape is asked first",
                    g_rs.cut_no);
                return;
            }
            if (now - g_dead.cap_ms < 10000 || (g_dead.acted && !g_dead.quit_done && now - g_dead.act_ms < R::kCutDeadClearMs + 1000)) return;
        }
        Log("[scene] cut follow: no end within 10 min: the follow ends");
        g_guest.on = false;
        const bool moved = cutdiff::Ended(now, g_guest.plan.cut_no);
        ResyncEnded(now, g_guest.plan.cut_no, moved);
        return;
    }
    if (!cs.kind || !cs.bound) return;
    R::CatchUpIn c;
    c.linked = cs.linked;
    c.partner_fresh = cs.partner_cut;
    const bool host_paused = (cs.partner_flags & R::kFlagPaused) != 0;
    c.paused = cs.pause_open || host_paused;
    c.now = now;
    c.linked_ms = cs.linked_ms;
    c.last_seek_ms = g_guest.last_drift_ms;
    c.local_frame = cs.frame;
    c.local_stop = cs.stop;
    c.host_frame = R::HostFrameNow(cs.partner_frame, cs.partner_rx_ms, now, host_paused);
    const R::CatchUpOut o = R::CatchUp(c);
    if (!o.seek) return;
    if (o.behind > g_guest.max_behind) g_guest.max_behind = o.behind;
    // review fix: the drift is logged only (every 10 s at most). The seek-all 0x1424AE820 is no frame seek: it runs the event
    // tracks' +0x80 at a frame and never sets the playhead (+0x378), so calling it on a sequence not being skipped is unsafe.
    if (g_guest.last_drift_ms > 0 && now - g_guest.last_drift_ms < R::kCatchUpLogMs) return;
    g_guest.last_drift_ms = now;
    ++g_guest.drift_logs;
    Log("[scene] cut follow: %u frames behind the host (frame %u, host %u): no catch-up (no frame seek is known)", o.behind, cs.frame, c.host_frame);
}


// ---------------------------------------------------------------- issue #2 r5 stage 5: the follow's override (the guest)
// 4 Hz: the re-assert (storyjump::ForceFollowTick; a world change forgets it), a plan that never started its copy (everything
// back), the end (critic C11: her chain and his chain for the cut over, no other catalogued network of the Scene busy, her gs 0x40
// clear kForceQuietMs; kForceCapMs at the latest: +0x330 back only) and the caches after it (the resync load replaces them; put
// back when no resync was asked or it gave up).
void ForceTick(double now) noexcept {
    if (!g_fs.on || now < g_fs.next_ms) return;
    g_fs.next_ms = now + 250;
    const char* rn = RowName(g_fs.row);
    if (!storyjump::ForceFollowTick(now)) {
        const bool world = coop::LocalWorldSerial() != g_fs.world || storyjump::ForceFollowWorldGone();
        Log("[scene] cut force: the override of %s (row %d) is gone (%s)", rn, g_fs.row,
            world ? "this world was replaced: the load took its bytes with it" : "restored, or the override went off");
        g_fs = ForceState{};
        return;
    }
    const scene::CutSync cs = scene::GetCutSync();
    const bool plan = g_guest.on && g_guest.plan.cut_no == g_fs.cut_no;
    if (!g_fs.started) {
        if (plan && !g_guest.started && (storyjump::FollowCutsceneRunning() || cs.kind != 0)) g_fs.started = true;  // her own cut on it
        if (!g_fs.started) {
            if (plan) return;  // the follow's window (kForceNetMs) holds it, then Hold restores
            storyjump::ForceFollowRestore("the follow's plan was replaced before its copy started");
            g_fs = ForceState{};
            return;
        }
    }
    if (cs.kind != 0) g_fs.last_cut_ms = now;
    if (!g_fs.ended) {
        R::ForceEndIn e;
        e.her_follow = plan || storyjump::FollowCutsceneRunning();
        e.her_cut = cs.kind != 0;
        e.her_quiet_ms = now - g_fs.last_cut_ms;
        e.his_cut = cs.partner_cut && cs.partner_cut_no == g_fs.cut_no;
        e.forced_ago_ms = now - g_fs.forced_ms;
        // the registry only once the rest is quiet (a read per row of the Scene)
        if (!e.her_follow && !e.her_cut && !e.his_cut) {
            char bw[200] = {};
            e.scene_busy = storyjump::ForceSceneBusy(g_fs.row, bw, sizeof(bw)) > 0;
            if (e.scene_busy && !g_fs.busy_logged) {
                g_fs.busy_logged = true;
                Log("[scene] cut force: %s (row %d) stays forced: another network of its Scene is busy (%s)", rn, g_fs.row, bw);
            }
        }
        const R::ForceEndStep st = R::ForceEnd(e);
        if (st == R::ForceEndStep::keep) return;
        char w[160];
        std::snprintf(w, sizeof(w), "%s (host cut #%u, %.1f s after the override)", st == R::ForceEndStep::cap ? "the 240 s cap" : "her chain and his are over",
                      g_fs.cut_no, (now - g_fs.forced_ms) / 1000.0);
        storyjump::ForceFollowEnd(w);
        g_fs.ended = true;
    }
    // the caches: the resync's load replaces them (ForceFollowTick forgets them on the world change); else back now
    if (!g_fs.decided && !(g_rs.on && g_rs.cut_no == g_fs.cut_no && !g_rs.ended)) g_fs.decided = true;  // no follow run asks for it
    R::ForceCachesIn c;
    c.world_changed = coop::LocalWorldSerial() != g_fs.world;
    c.decided = g_fs.decided;
    c.sent = g_fs.sent;
    c.pending = cutdiff::ResyncPending();
    const R::ForceCachesStep cst = R::ForceCaches(c);
    if (cst == R::ForceCachesStep::wait) return;
    if (cst == R::ForceCachesStep::forget) {
        Log("[scene] cut force: the override of %s (row %d) is gone: this world was replaced (the resync load)", rn, g_fs.row);
        g_fs = ForceState{};
        return;
    }
    storyjump::ForceFollowRestore(g_fs.sent ? "the resync gave up (its window closed without a load)" : "no resync was asked for its cut");
    g_fs = ForceState{};
}

// ---------------------------------------------------------------- issue #2: the pull (both roles, game thread)
void TrailTick(double now) noexcept {
    if (now < g_pull.next_sample) return;
    g_pull.next_sample = now + 50;  // at most 20 Hz
    double p[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx = 0;
    if (!sync::PartnerNewestPose(p, &yaw, &riding, &rx) || rx <= g_pull.last_rx) return;
    g_pull.last_rx = rx;
    PoseSample& s = g_pull.trail[g_pull.head];
    s.rx = rx;
    for (int k = 0; k < 3; ++k) s.p[k] = p[k];
    s.yaw = yaw;
    g_pull.head = (g_pull.head + 1) % kTrail;
    if (g_pull.n < kTrail) ++g_pull.n;
}
// The newest sample that arrived at or before `at` (nullptr: none).
const PoseSample* TrailAt(double at) noexcept {
    const PoseSample* best = nullptr;
    for (int i = 0; i < g_pull.n; ++i) {
        const PoseSample& s = g_pull.trail[i];
        if (s.rx <= at && (!best || s.rx > best->rx)) best = &s;
    }
    return best;
}
const char* PartnerWord() noexcept { return g_cfg.role == 1 ? "the guest" : "the host"; }
// What the pull is for, for its lines: "the host's cut #3" / "CUTASK #1 (cs00_s00200, row 1)".
const char* PullWhat() noexcept {
    static char s[120];
    if (g_pull.from_ask) std::snprintf(s, sizeof(s), "CUTASK #%u (%s, row %d)", g_pull.ask_no, RowName(g_pull.ask_row), g_pull.ask_row);
    else std::snprintf(s, sizeof(s), "%s's cut #%u", g_cfg.role == 1 ? "the guest" : "the host", g_pull.for_cut);
    return s;
}
// Sam's position and facing (his forward row) now, for the way back.
bool LocalPose(double (&pos)[3], double (&face)[2]) noexcept {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    float rot[3][3] = {};
    if (!mem::Read(reinterpret_cast<std::uintptr_t>(e) + kEntPos, pos, 3 * sizeof(double)) ||
        !mem::Read(reinterpret_cast<std::uintptr_t>(e) + game::entity_off::kRotation, rot, sizeof(rot)))
        return false;
    const double n = std::hypot(static_cast<double>(rot[1][0]), static_cast<double>(rot[1][1]));
    face[0] = n > 1e-3 ? rot[1][0] / n : 0;
    face[1] = n > 1e-3 ? rot[1][1] / n : 1;
    return true;
}

void PullStartGating(double now, double from, double give_up_ms) noexcept {
    g_pull.st = PullSt::gating;
    g_pull.gate_from = from;
    g_pull.give_up_ms = give_up_ms;
    g_pull.next_try = now;
    g_pull.last_why = nullptr;
    g_pull.act_row = -2;  // issue #2 r5 stage 2: its Scene's activation read again for this pull
    g_pull.act_logged = false;
    // review fix: the world the pull is for (a fallback pull may wait up to cut_relay_wait_s): a load meanwhile ends it
    g_pull.world = coop::LocalWorldSerial();
}

// The partner's cut began (a new cut number, or its CUT kind 0 -> non-zero): its trigger place from the trail; a pull for it.
void PartnerBegin(const scene::CutSync& cs, double now) noexcept {
    g_pull.partner_cut = cs.partner_cut_no;
    g_pull.partner_kind = cs.partner_kind;
    g_pull.partner_begin = cs.partner_since_ms > 0 && cs.partner_since_ms <= now ? cs.partner_since_ms : now;
    g_pull.partner_end = 0;
    std::memset(g_pull.root, 0, sizeof(g_pull.root));  // stage 3: this cut's root comes with its CUTs (PullRootTick)
    g_pull.root_ms = 0;
    g_pull.mission_unknown_logged = false;
    g_pull.played_probe_logged = false;
    // Its pose strictly before the begin (stage 3: the begin's own pose may already be in the cutscene's opening frame)
    const PoseSample* b = TrailAt(g_pull.partner_begin - 1);
    g_pull.place_ok = b && g_pull.partner_begin - b->rx <= R::kCutPullPoseMs;
    if (g_pull.place_ok) {
        const PoseSample* before = TrailAt(b->rx - R::kCutPullHeadingMs);
        g_pull.place = R::CutPullPlace(b->p, before ? before->p : b->p, before != nullptr, b->yaw, g_cfg.pull_lead_m);
        Log("[scene] cut pull: %s's cut #%u (kind %d) began at %.2f %.2f %.2f, heading %.2f %.2f (%s; its pose %.0f ms before the begin): its trigger "
            "place %.2f %.2f %.2f",
            PartnerWord(), g_pull.partner_cut, g_pull.partner_kind, b->p[0], b->p[1], b->p[2], g_pull.place.face[0], g_pull.place.face[1],
            g_pull.place.from_move ? "its move over the last second" : "its facing", g_pull.partner_begin - b->rx, g_pull.place.pos[0], g_pull.place.pos[1],
            g_pull.place.pos[2]);
    } else {
        Log("[scene] cut pull: %s's cut #%u (kind %d) began; its place is not known (no pose of its within %.1f s of the begin)", PartnerWord(),
            g_pull.partner_cut, g_pull.partner_kind, R::kCutPullPoseMs / 1000.0);
    }
    if (g_pull.st == PullSt::placed || g_pull.st == PullSt::going_back) return;  // a pull under way is not replaced
    g_pull.from_ask = false;
    g_pull.for_cut = g_pull.partner_cut;
    g_pull.target = g_pull.place;
    g_pull.target_src = "its cut's begin";
    PullStartGating(now, g_pull.partner_begin, R::kCutPullRetryMs);
}

// issue #2 r5 stage 2 (critic C7): the pulled row's Scene activation in this world (read only; -1 unknown), for CutPullGate.
// Logged once per pull.
int PullSceneActive(int row, double now) noexcept {
    if (row < 0) return -1;
    if (row != g_pull.act_row || now - g_pull.act_ms >= 1000) {
        const storyjump::SceneActivity a = storyjump::RowSceneActivity(row, g_cfg.rows);
        g_pull.act_row = row;
        g_pull.act_ms = now;
        g_pull.act = a.active;
        if (!g_pull.act_logged) {
            g_pull.act_logged = true;
            const storycat::DemoRow* d = storycat::Demo(row);
            if (a.active < 0)
                Log("[scene] cut pull: %s: its Scene's activation here (%s, row %d) is not known (%s): the mission rule", PullWhat(), d ? d->name : "?", row, a.why);
            else
                Log("[scene] cut pull: %s: its Scene (%s, row %d) is activated %d here (%d cop%s)%s%s%s", PullWhat(), d ? d->name : "?", row, a.active, a.copies,
                    a.copies == 1 ? "y" : "ies", a.parent[0] ? ", parent " : "", a.parent, a.parent[0] ? " inactive" : "");
        }
    }
    return g_pull.act;
}

void PullBack(double now) noexcept {
    g_pull.st = PullSt::going_back;
    g_pull.back_tries = 0;
    g_pull.back_next = now;
}

void PullGateTick(const scene::CutSync& cs, double now) noexcept {
    if (now < g_pull.next_try) return;
    g_pull.next_try = now + R::kCutPullTryMs;
    // review fix: its target is a place in the world it began in; after a load (a reload, a death's, another save) it means nothing
    if (coop::LocalWorldSerial() != g_pull.world) {
        Log("[scene] cut pull: not for %s: this game's world changed while it waited (a load)", PullWhat());
        g_pull.st = PullSt::idle;
        return;
    }
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    const std::uint64_t gs = cur | req;
    constexpr std::uint64_t kDown = R::kGsKnotSpace | R::kGsGameOver | R::kGsFaint | R::kGsSubspace | R::kGsStaySubspace;
    constexpr std::uint64_t kBoss = R::kGsBossBattle | R::kGsHiggsFight;
    R::CutPullIn in;
    in.enabled = true;
    in.session = coop::Active() && coop::SessionRole() == g_cfg.role && coop::WorldReady(nullptr);
    in.link_up = cs.link_up;
    in.from_ask = g_pull.from_ask;
    in.partner_kind = g_pull.partner_kind;
    in.partner_follows = !g_pull.from_ask && g_pull.own_begin > 0 && g_pull.own_begin < g_pull.partner_begin &&
                         (g_pull.own_kind != 0 || g_pull.partner_begin - g_pull.own_end < R::kCutPullFollowMs);
    // the host's fallback: her kind 1 began after the ask (she plays it alone: her hold ended)
    in.released = g_pull.from_ask && cs.partner_cut && cs.partner_kind == 1 && cs.partner_since_ms > g_pull.gate_from;
    in.partner_down = g_cfg.role == 2 ? cs.host_down || (cs.host_gs & kDown) != 0 : cs.guest_down;
    in.partner_boss = g_cfg.role == 2 && (cs.host_gs & kBoss) != 0;
    if (g_pull.from_ask)
        if (const storycat::DemoRow* dr = storycat::Demo(g_pull.ask_row)) in.partner_boss = in.partner_boss || storycat::DemoBoss(*dr);
    in.partner_room = cs.partner_cut && (cs.partner_flags & R::kFlagInRoom) != 0;
    in.partner_area = R::CutPullPartnerArea(g_cfg.role, cs.host_area, g_pull.from_ask, g_pull.ask_area, cs.guest_area);
    in.local_area = cs.area == R::kNoArea ? -1 : cs.area;
    in.place_ok = g_pull.from_ask || g_pull.place_ok;
    double p[3] = {};
    if (LocalPos(p)) {
        const R::CutPullPlaceOut& t = g_pull.target;
        in.dist_m = std::sqrt((p[0] - t.pos[0]) * (p[0] - t.pos[0]) + (p[1] - t.pos[1]) * (p[1] - t.pos[1]) + (p[2] - t.pos[2]) * (p[2] - t.pos[2]));
    }
    in.max_m = g_cfg.pull_max_m;
    in.guard = scene::MoveGuard();  // GitHub issue #27: a private room on either side, or one left under 10 s ago
    double len_s = -1;              // GitHub issue #27: the cutscene's length (-1 not known: a lead-in, kind 2, or no root yet)
    if (g_pull.from_ask) len_s = storycat::DemoRowSeconds(g_pull.ask_row);
    else if (g_pull.partner_kind == 1 && !R::GuidZero(g_pull.root)) len_s = storycat::RootSeconds(g_pull.root);
    in.short_cut = R::CutShort(len_s, g_cfg.short_s);
    if (g_pull.from_ask) {
        const storycat::DemoRow* dr = storycat::Demo(g_pull.ask_row);
        const storyrules::Summary s = story::GetSummary();
        in.mission = R::MissionInProgress(dr ? R::DemoMissionId(dr->play_name) : 0, s.valid, s.progress_id, s.progress_count, storyrules::Summary::kMaxProgress);
        // issue #2 r5 stage 2 (critic C7): the CUTASK row's Scene activation here (the host's world, read only)
        if (g_cfg.active_gate && dr) {
            in.active_gate = true;
            in.room_parent = dr->room_parent != 0;
            in.scene_active = PullSceneActive(g_pull.ask_row, now);
        }
    }
    in.local_cut = cs.kind != 0;
    in.relay_held = g_cfg.role == 2 && (g_relay.held || g_guest.on || storyjump::FollowCutsceneRunning());
    in.local_boss = (gs & kBoss) != 0;
    in.local_down = (gs & kDown) != 0;
    in.area_change = (gs & R::kGsAreaChanging) != 0 || storyjump::FollowBusy() || coop::HostSaveIncoming() != nullptr;
    in.carried = ride::Carried();
    char pg[120] = {};
    in.placement = game::PlacementGate(pg, sizeof(pg));
    in.age_ms = now - g_pull.gate_from;
    in.give_up_ms = g_pull.give_up_ms;
    // issue #2 extra D4: a kind 1 root of a cs5x-cs7x beat is pulled only with cut_pull_beats=1 (the CUTASK fallback never refused one)
    in.beats = g_cfg.pull_beats;
    // GitHub issue #2 stage 3: the partner's kind 1 cut, named by its runtime root
    char rt[160] = {};
    if (!g_pull.from_ask && g_pull.partner_kind == 1) {
        in.kind1 = g_cfg.pull_kind1;
        in.guest = g_cfg.role == 2;
        in.root_zero = R::GuidZero(g_pull.root);
        in.root_wait_ms = g_cfg.pull_root_ms;
        if (!in.root_zero) {
            const storycat::RootPullFacts f = storycat::RootPull(g_pull.root, g_cfg.rows);
            in.root_found = f.found;
            in.root_cls = f.cls;
            in.root_shared = f.shared;
            in.root_story = f.story;
            in.root_positional = f.positional;
            in.root_boss = f.boss;
            in.root_reviewed = f.reviewed;
            in.root_followable = f.followable;
            in.root_beat = f.beat;
            in.played_here = g_pull.played.Has(coop::LocalWorldSerial(), g_pull.root);
            // the played roots are this session's memory only: after a load its network's own state says it (read only, the
            // follow's registry probe; 'never' with a play fact: it runs or has played here). Only once it would otherwise go.
            const storycat::DemoRow* pr = storycat::Demo(f.row);
            const bool beat_ok = !f.beat || g_cfg.pull_beats;  // issue #2 extra D4
            if (!in.played_here && pr && f.found && f.shared && f.story && f.positional && beat_ok && !f.boss && f.reviewed && !storycat::GuidZero(pr->net) &&
                !storycat::GuidZero(pr->play)) {
                char hm[220] = {};
                if (HereOf(storyjump::FollowCutsceneHere(pr->net, pr->play, hm, sizeof(hm))) == R::CutNetHere::never) {
                    in.played_here = true;
                    if (!g_pull.played_probe_logged) {
                        g_pull.played_probe_logged = true;
                        Log("[scene] cut pull: %s: this game's own copy of its network has run here already (%s)", PullWhat(), hm);
                    }
                }
            }
            in.plan_for_cut = g_lastplan.have && g_lastplan.m.cut_no == g_pull.for_cut;
            const storyrules::Summary s = story::GetSummary();
            in.mission = R::MissionInProgress(f.mission, s.valid, s.progress_id, s.progress_count, storyrules::Summary::kMaxProgress);
            // issue #2 r5 stage 2 (critic C7): the root's row's Scene activation here replaces the mission test (read only, once
            // the root is one the pull would take: a shared, positional, reviewed story row)
            if (g_cfg.active_gate && pr && f.found && f.shared && f.story && f.positional && beat_ok && !f.boss && f.reviewed) {
                in.active_gate = true;
                in.room_parent = pr->room_parent != 0;
                in.scene_active = PullSceneActive(f.row, now);
            }
            if (in.mission < 0 && f.found && f.shared && !g_pull.mission_unknown_logged) {
                g_pull.mission_unknown_logged = true;
                Log("[scene] cut pull: %s: whether mission %d is in progress here is not known (%s): the gate does not refuse for it", PullWhat(), f.mission,
                    f.mission <= 0 ? "no mission" : !s.valid ? "no story summary read" : "the summary's mission list is full");
            }
            char gt[40];
            R::GuidText(g_pull.root, gt, sizeof(gt));
            char rtext[120];
            storycat::RootText(g_pull.root, rtext, sizeof(rtext));
            std::snprintf(rt, sizeof(rt), "; its root %s: %s", gt, rtext);
        }
    }
    const R::CutPullVerdict v = R::CutPullGate(in);
    if (v.step == R::PullStep::wait) {
        if (v.why != g_pull.last_why) {
            g_pull.last_why = v.why;
            Log("[scene] cut pull: waiting for %s: %s%s%s%s", PullWhat(), v.why, pg[0] ? " (" : "", pg[0] ? pg : "", pg[0] ? ")" : "", rt);
        }
        return;
    }
    if (v.step == R::PullStep::no) {
        char at[96] = {};  // GitHub issue #27: the place's distance and the cutscene's length on every refusal
        if (in.dist_m >= 0 && len_s >= 0) std::snprintf(at, sizeof(at), " (the place %.0f m from here, the cutscene %.0f s)", in.dist_m, len_s);
        else if (in.dist_m >= 0) std::snprintf(at, sizeof(at), " (the place %.0f m from here)", in.dist_m);
        else if (len_s >= 0) std::snprintf(at, sizeof(at), " (the cutscene %.0f s)", len_s);
        Log("[scene] cut pull: not for %s: %s%s%s%s", PullWhat(), v.why, at,
            g_pull.from_ask ? "; she waits as before" : in.age_ms > in.give_up_ms ? " (given up)" : "", rt);
        g_pull.st = PullSt::idle;
        return;
    }
    // go: where Sam is now, for the way back
    g_pull.saved_ok = LocalPose(g_pull.saved, g_pull.saved_face);
    const R::CutPullPlaceOut& t = g_pull.target;
    char m[200] = {};
    // (GitHub issue #27: no move_fade cover here: this game's own trigger begins its cutscene ~0.1 s after the move)
    const bool ok = game::TeleportLocalPlayerFacing(t.pos[0], t.pos[1], t.pos[2], t.face[0], t.face[1], game::TeleportMode::place, m, sizeof(m));
    if (!ok) {  // a refusal (the rate limit, a state the gate did not see) is transient: tried again at 1 Hz until given up
        static const char* const kRefused = "the teleport was refused";
        if (g_pull.last_why != kRefused) Log("[scene] cut pull: waiting for %s: the teleport was refused (%s)", PullWhat(), m[0] ? m : "?");
        g_pull.last_why = kRefused;
        if (in.age_ms > in.give_up_ms) {
            Log("[scene] cut pull: not for %s: the teleport was refused (given up)", PullWhat());
            g_pull.st = PullSt::idle;
        }
        return;
    }
    // Character choice D5 i: the game raises its cutscene flags ~0.1 s after the pull (run 20261207-155359); in this frame Sam is
    // already at the trigger place. Either player may be Fragile: Sam shown and the partner body hidden from now.
    sync::ForceCutscene(kForceCutMs, "the pull to the partner's cutscene");
    g_pull.st = PullSt::placed;
    g_pull.placed_ms = now;
    g_pull.land_check_ms = now + 600;
    g_pull.land_tries = 1;
    g_pull.world = coop::LocalWorldSerial();
    g_pull.dist_m = in.dist_m;
    ++g_pull.pulls;
    const bool q = nativeui::Post("Joining your partner's cutscene");
    Log("[scene] cut pull: %s: teleported to its trigger place (%.2f %.2f %.2f, %.0f m from here, heading %.2f %.2f, from %s): %s; the info-log line %s%s",
        PullWhat(), t.pos[0], t.pos[1], t.pos[2], in.dist_m, t.face[0], t.face[1], g_pull.target_src, m,
        q ? "is queued" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)", rt);
}

void PullWatchTick(const scene::CutSync& cs, double now) noexcept {
    if (coop::LocalWorldSerial() != g_pull.world || !coop::Active()) {
        Log("[scene] cut pull: %s: this game's world changed under the pull (a load): it ends here, Sam is not put back", PullWhat());
        g_pull.st = PullSt::idle;
        return;
    }
    const R::PullWatch w = R::CutPullWatch(now, g_pull.placed_ms, g_cfg.pull_fire_s, g_pull.dist_m, cs.kind != 0);
    if (w == R::PullWatch::fired) {
        ++g_pull.fired;
        g_pull.fired_for = g_pull.from_ask ? g_pull.partner_cut : g_pull.for_cut;
        g_pull.fired_ms = now;
        g_pull.fired_own_cut = cs.cut_no;
        Log("[scene] cut pull: %s: this game's own trigger fired at its place: cut #%u kind %d after %.1f s", PullWhat(), cs.cut_no, cs.kind,
            (now - g_pull.placed_ms) / 1000.0);
        g_pull.st = PullSt::idle;
        return;
    }
    // GitHub issue #2 stage 3, the pull against the plan (the guest): the host's CUTPLAN for the cut this pull is for came while
    // she waits at its trigger. Within kPullPlanWaitMs her own trigger may still fire (and nothing goes back); after it the
    // follow owns Sam once it has taken him (started her copy for that cut, or its run goes on): the pull ends here, with no way
    // back (it would move her while the followed scene streams in). Until the follow takes him or is held, nothing goes back.
    R::PullPlan pv = R::PullPlan::none;
    if (g_cfg.role == 2 && g_guest.on && !g_pull.from_ask) {
        const bool took = (g_guest.started && g_guest.started_cut_no == g_pull.for_cut) || storyjump::FollowCutsceneRunning();
        pv = R::PullVsPlan(true, g_pull.for_cut, g_guest.plan.cut_no, now - g_guest.rx_ms, took);
        if (pv == R::PullPlan::owns) {
            Log("[scene] cut pull: %s: the host's CUTPLAN for it came %.1f s ago and no trigger of her own fired: the follow owns Sam (the pull ends "
                "here, no way back)",
                PullWhat(), (now - g_guest.rx_ms) / 1000.0);
            g_pull.st = PullSt::idle;
            return;
        }
    }
    const bool plan_holds = pv == R::PullPlan::wait || pv == R::PullPlan::pending;  // no way back while the plan may still take Sam
    // the landing check also while the plan waits (a re-place keeps her at the same trigger place), but never once the follow's
    // own teleport moved her (its own landing check owns that)
    if (plan_holds && g_guest.tp_tried) g_pull.land_check_ms = 0;
    if (g_pull.land_check_ms > 0 && now >= g_pull.land_check_ms) {
        g_pull.land_check_ms = 0;
        double p[3] = {};
        if (LocalPos(p) && !R::LandedOk(g_pull.target.pos[2], p[2])) {
            const R::CutPullPlaceOut& t = g_pull.target;
            if (g_pull.land_tries < 2) {
                ++g_pull.land_tries;
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayerFacing(t.pos[0], t.pos[1], t.pos[2], t.face[0], t.face[1], game::TeleportMode::place, m, sizeof(m));
                g_pull.land_check_ms = now + 600;
                Log("[scene] cut pull: %s: Sam landed at z %.2f (dz %.1f from the place's height): placed again: %s", PullWhat(), p[2], p[2] - t.pos[2],
                    ok ? "ok" : m[0] ? m : "refused");
                return;
            }
            if (plan_holds) {
                Log("[scene] cut pull: %s: Sam did not land at the place (z %.2f, dz %.1f after 2 placements); the host's plan for this cut may "
                    "still take him: no way back now",
                    PullWhat(), p[2], p[2] - t.pos[2]);
                return;
            }
            Log("[scene] cut pull: %s: Sam did not land at the place (z %.2f, dz %.1f after 2 placements): back where he was", PullWhat(), p[2], p[2] - t.pos[2]);
            return PullBack(now);
        }
    }
    if (plan_holds) return;  // no way back while the plan waits on her trigger or its follow has not taken Sam yet
    if (w == R::PullWatch::back) {
        Log("[scene] cut pull: %s: no cutscene of this game's own began within %.0f s at its place: back where %s was%s", PullWhat(),
            (now - g_pull.placed_ms) / 1000.0, g_cfg.role == 1 ? "he" : "she", g_pull.from_ask ? "; she waits as before" : "");
        PullBack(now);
    }
}

void PullBackTick(const scene::CutSync& cs, double now) noexcept {
    if (now < g_pull.back_next) return;
    if (!g_pull.saved_ok || coop::LocalWorldSerial() != g_pull.world) {
        Log("[scene] cut pull: the place before the pull is not known any more: Sam stays");
        g_pull.st = PullSt::idle;
        return;
    }
    if (cs.kind != 0) {  // a cutscene of its own began meanwhile (late): it is the game's now
        Log("[scene] cut pull: a cutscene began here (cut #%u kind %d) before the way back: Sam stays", cs.cut_no, cs.kind);
        g_pull.st = PullSt::idle;
        return;
    }
    char m[200] = {};
    const bool ok = game::TeleportLocalPlayerFacing(g_pull.saved[0], g_pull.saved[1], g_pull.saved[2], g_pull.saved_face[0], g_pull.saved_face[1],
                                                    game::TeleportMode::place, m, sizeof(m));
    if (ok) {
        ++g_pull.backs;
        Log("[scene] cut pull: back at %.2f %.2f %.2f: %s", g_pull.saved[0], g_pull.saved[1], g_pull.saved[2], m);
        g_pull.st = PullSt::idle;
        return;
    }
    if (++g_pull.back_tries >= 6) {
        Log("[scene] cut pull: the way back was refused %d times (%s): Sam stays at the partner's place", g_pull.back_tries, m[0] ? m : "?");
        g_pull.st = PullSt::idle;
        return;
    }
    g_pull.back_next = now + 1000;
}

// Review fix: cut numbers restart at 1 in a new partner process (the host's game restarted and she joined again), so a cut
// number kept from the last link session could match a new one: NewHold would wait for a plan that never comes (no CUTASK),
// GuestStartTick would take the new cut for the pull's lead-in, MergeHeldIntoPlan would reopen an old plan. On each new link
// session the partner's cut state is forgotten (the counters stay). A pull still waiting for the old partner's cut ends; one
// that placed Sam goes back (its cut belongs to the old session); a way back under way goes on.
void NewLinkSessionTick(double now) noexcept {
    static std::uint32_t s_gen = 0;
    const std::uint32_t gen = link::Generation();
    if (gen == s_gen) return;
    const bool first = s_gen == 0;
    s_gen = gen;
    if (first) return;  // the first session: nothing kept from before
    const bool had = g_pull.fired_for != 0 || g_pull.partner_cut != 0 || g_lastplan.have || g_guest.started_cut_no != 0;
    const PullSt st = g_pull.st;
    g_pull.n = g_pull.head = 0;
    g_pull.last_rx = g_pull.next_sample = 0;
    g_pull.partner_on = false;
    g_pull.partner_cut = 0;
    g_pull.partner_kind = 0;
    g_pull.partner_begin = g_pull.partner_end = 0;
    g_pull.place_ok = false;
    std::memset(g_pull.root, 0, sizeof(g_pull.root));
    g_pull.root_ms = 0;
    g_pull.fired_for = g_pull.fired_own_cut = 0;
    g_pull.fired_ms = 0;
    g_lastplan = LastPlan{};
    if (!g_guest.on) g_guest.started_cut_no = 0;
    if (had || st != PullSt::idle)
        Log("[scene] cut pull: a new link session: the partner's cut state is forgotten (its cut numbers start again)%s",
            st == PullSt::gating ? "; the pull waiting for its cut ends" : st == PullSt::placed ? "; Sam goes back from the pull's place" : "");
    if (st == PullSt::gating) g_pull.st = PullSt::idle;
    else if (st == PullSt::placed) PullBack(now);
}

void PullTick(double now) noexcept {
    if (!g_cfg.pull) return;
    // friendly visits (visit_rules.hpp Rule::pull): no cutscene pulls in either direction while a visit is set up or runs (the
    // visitor waits while the host is in a cutscene); a pull already placed goes back once
    if (visit::RulesOn()) {
        if (g_pull.st != PullSt::idle) {
            visit::Refused(visit::Rule::pull, g_pull.st == PullSt::placed ? "a pull in place: Sam goes back" : "a pull waiting for its cut: dropped");
            if (g_pull.st == PullSt::placed) PullBack(now);
            else if (g_pull.st == PullSt::gating) g_pull.st = PullSt::idle;
        }
        return;
    }
    const scene::CutSync cs = scene::GetCutSync();
    TrailTick(now);
    // this game's own cut
    if (cs.kind != 0 && (g_pull.own_kind == 0 || cs.cut_no != g_pull.own_cut)) {
        g_pull.own_cut = cs.cut_no;
        g_pull.own_begin = cs.begin_ms > 0 ? cs.begin_ms : now;
    }
    if (cs.kind == 0 && g_pull.own_kind != 0) g_pull.own_end = now;
    g_pull.own_kind = cs.kind;
    // issue #2 stage 3: every root this game's own cuts carry, in this world (the kind 1 pull's played_here)
    if (cs.kind != 0) g_pull.played.Add(coop::LocalWorldSerial(), cs.guid);
    // the partner's
    if (cs.partner_cut && (!g_pull.partner_on || cs.partner_cut_no != g_pull.partner_cut)) PartnerBegin(cs, now);
    if (!cs.partner_cut && g_pull.partner_on) g_pull.partner_end = now;
    g_pull.partner_on = cs.partner_cut;
    // issue #2 stage 3: that cut's root, its first non-zero one; a pull waiting for it is gated at once
    if (cs.partner_cut && R::PullRootTake(g_pull.partner_cut, cs.partner_cut_no, g_pull.root, cs.partner_guid)) {
        std::memcpy(g_pull.root, cs.partner_guid, 16);
        g_pull.root_ms = now;
        if (g_pull.partner_kind == 1) {
            char gt[40], rt[120];
            R::GuidText(g_pull.root, gt, sizeof(gt));
            storycat::RootText(g_pull.root, rt, sizeof(rt));
            Log("[scene] cut pull: %s's cut #%u (kind 1) has its root %s: %s (%.0f ms after its begin)", PartnerWord(), g_pull.partner_cut, gt, rt,
                now - g_pull.partner_begin);
        }
        if (g_pull.st == PullSt::gating && !g_pull.from_ask && g_pull.for_cut == g_pull.partner_cut) g_pull.next_try = now;
        // the kind 2 pull is made before its root is known (a lead-in's root is often zero until the demo): a root of a per-player
        // class (a death's, the private room's, a cut-in's, BB, Knot Space) means the cut is not one to share
        if (g_pull.partner_kind == 2 && !g_pull.from_ask && g_pull.for_cut == g_pull.partner_cut &&
            (g_pull.st == PullSt::gating || g_pull.st == PullSt::placed)) {
            const storycat::RootRow* rr = storycat::Root(storycat::FindRoot(g_pull.root));
            const int cls = rr ? storycat::RootClassOf(*rr) : -1;
            if (storycat::RootVetoesKind2(rr != nullptr, cls)) {
                if (g_pull.st == PullSt::gating) {
                    Log("[scene] cut pull: not for %s: %s (its root)", PullWhat(), R::PullRootClassWhy(cls));
                    g_pull.st = PullSt::idle;
                } else {
                    Log("[scene] cut pull: %s: its root is %s: back where %s was", PullWhat(), R::PullRootClassWhy(cls), g_cfg.role == 1 ? "he" : "she");
                    PullBack(now);
                }
            }
        }
    }
    switch (g_pull.st) {
        case PullSt::idle: return;
        case PullSt::gating: return PullGateTick(cs, now);
        case PullSt::placed: return PullWatchTick(cs, now);
        case PullSt::going_back: return PullBackTick(cs, now);
    }
}

// The host's fallback (critique-i2a): her trigger is held (CUTASK, answered wait) and no pull of his ran for her cut: one now,
// at her cut's begin place when the ask belongs to that cut (CutPullLink), else at her position in the ask. Tried until her
// hold could end (cut_relay_wait_s less 15 s).
void PullFromAsk(const R::CutAskMsg& m, int row, double now) noexcept {
    // a pull at her cut's begin still waiting (a menu, say) is taken over: it would give up kCutPullRetryMs after her begin, a few
    // seconds after this ask, while her hold waits up to cut_relay_wait_s
    if (!g_cfg.pull || g_cfg.role != 1 || (g_pull.st != PullSt::idle && g_pull.st != PullSt::gating) || visit::RulesOn()) return;
    if (g_pull.fired_for != 0 && g_pull.fired_for == g_pull.partner_cut && now - g_pull.fired_ms < 60000) return;  // fired for her cut already
    if (g_pull.st == PullSt::gating) Log("[scene] cut pull: %s: the pull for it is taken over by CUTASK #%u", PullWhat(), m.ask_no);
    g_pull.from_ask = true;
    g_pull.ask_no = m.ask_no;
    g_pull.ask_row = row;
    g_pull.ask_area = m.area == R::kNoArea ? -1 : m.area;
    const bool link = g_pull.place_ok && R::CutPullLink(now, g_pull.partner_begin, g_pull.partner_end, g_pull.partner_on);
    if (link) {
        g_pull.target = g_pull.place;
        g_pull.target_src = "her cut's begin";
    } else {
        double before[3] = {}, at[3] = {m.pos[0], m.pos[1], m.pos[2]};
        float yaw = 0;
        if (const PoseSample* s = TrailAt(now)) yaw = s->yaw;
        g_pull.target = R::CutPullPlace(at, before, false, yaw, 0);
        g_pull.target_src = "her position at the hold";
    }
    // issue #2 r5 stage 7: a script-set row's hold is short (cut_relay_script_s): the pull gives up before it ends; issue #2 extra
    // D4: an armed beat's too (rows 189-194)
    const bool script = storycat::DemoShortHold(row);
    const bool beat = storycat::DemoBeatArm(row);
    const double give_up = R::AskPullGiveUpMs(g_cfg.relay_wait_s, g_cfg.relay_script_s, script);
    Log("[scene] cut pull: %s: a pull to %s (%.2f %.2f %.2f)%s", PullWhat(), g_pull.target_src, g_pull.target.pos[0], g_pull.target.pos[1], g_pull.target.pos[2],
        !script ? "" : beat ? " (a mission beat: tried for her short hold only, cut_relay_script_s)" : " (a script-set row: tried for her short hold only, cut_relay_script_s)");
    PullStartGating(now, now, give_up);
}
}  // namespace

// issue #2: the guest's bool set detour (story_jump's checks first: they read the prologue the detour patches).
void InstallRelay() noexcept {
    if (!g_cfg.relay) {
        Log("[scene] cut relay off (cut_relay=0): her own demo triggers play alone");
        return;
    }
    storyjump::CheckNow();
    if (!storyjump::PlayFactStepOk() || !mem::CodeMatches(A(kBoolSet), kBoolSetSig)) {
        Log("[scene] cut relay off (guest): the FactDatabase bool set 0x141AFD260 byte check failed (or the play fact step is off)");
        return;
    }
    g_global_ok = mem::Read(storyjump::GlobalFactCtx(), g_global_guid, 16);
    if (!g_global_ok) {
        Log("[scene] cut relay off (guest): the Global fact context GUID at 0x1448887B0 is unreadable");
        return;
    }
    void* t = reinterpret_cast<void*>(A(kBoolSet));
    MH_STATUS s = MH_CreateHook(t, reinterpret_cast<void*>(&H_boolset), reinterpret_cast<void**>(&o_boolset));
    if (s == MH_OK) s = MH_EnableHook(t);
    if (s != MH_OK) {
        MH_DisableHook(t);
        MH_RemoveHook(t);
        Log("[scene] cut relay off (guest): the bool set detour did not go in (%s)", MH_StatusToString(s));
        return;
    }
    g_relay.hooked = true;
    Log("[scene] cut relay on (guest: the FactDatabase bool set detour in; her mission's set of a waiting demo network's play fact is "
        "held for the host's CUTPLAN, up to %d s%s)",
        g_cfg.relay_wait_s, g_cfg.relay_wait_s ? "" : ": no timeout");
    // issue #2 r5 stage 7: the script-set rows (storycat::kScriptArmRows)
    if (g_cfg.arm_script)
        Log("[scene] cut relay for script-set rows on (cut_arm_script=1: her set of cs02_s01910 / cs06_s00200 / cs06_s00500 / cs10_s00360 is held too, "
            "up to %d s (cut_relay_script_s), then she plays it alone)",
            R::RelayHoldS(g_cfg.relay_wait_s, g_cfg.relay_script_s, true));
    else Log("[scene] cut relay for script-set rows off (cut_arm_script=0: she plays them alone at once)");
    // issue #2 extra D4: the cs50 NXT beats (storycat::kBeatArmRows)
    if (ArmBeats())
        Log("[scene] cut relay for mission beats on (cut_arm_beats=1, cut_pull_beats=1, cut_arm_script=1: her set of the cs50 NXT beats cs50_s56000 / cs50_s56010 / "
            "cs50_s56020 and their cs50_s56100 copies is held too, up to %d s (cut_relay_script_s), then she plays it alone)",
            R::RelayHoldS(g_cfg.relay_wait_s, g_cfg.relay_script_s, true));
    else Log("[scene] cut relay for mission beats off (%s: she plays them alone at once; the kind 1 pull still takes them with cut_pull_beats=1)",
             !g_cfg.arm_beats ? "cut_arm_beats=0" : g_cfg.pull_beats ? "cut_arm_script=0" : "cut_pull_beats=0");
}

void Install(const Config& cfg) noexcept {
    if (g_installed) return;
    g_installed = true;
    cutmirror::MirrorInstall(cfg);  // issue #2 r5 stage 4: the fact mirror (host_save=1, cutscene_sync=1; the guest's also cut_follow=1)
    g_cfg.role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_cfg.on = (g_cfg.role == 1 || g_cfg.role == 2) && cfg.host_save && cfg.cutscene_sync && cfg.cut_follow;
    g_cfg.relay = cfg.cut_relay;
    g_cfg.relay_wait_s = cfg.cut_relay_wait_s;
    g_cfg.pull = g_cfg.on && cfg.cut_pull;
    g_cfg.pull_fire_s = cfg.cut_pull_fire_s;
    g_cfg.pull_lead_m = cfg.cut_pull_lead_m;
    g_cfg.pull_max_m = cfg.cut_pull_max_m;
    g_cfg.stream_s = cfg.cut_follow_stream_s;
    g_cfg.rows = cfg.cut_rows;
    g_cfg.pull_kind1 = cfg.cut_pull_kind1;
    g_cfg.pull_root_ms = cfg.cut_pull_root_ms;
    g_cfg.active_gate = cfg.cut_active_gate;
    g_cfg.follow_back = cfg.cut_follow_back;
    g_cfg.resync = cfg.cut_resync;
    g_cfg.resync_all = cfg.cut_resync_all && automation::Enabled();
    g_cfg.stuck_s = cfg.cut_resync_stuck_s;
    g_cfg.force = cfg.cut_force;
    g_cfg.area_s = cfg.cut_follow_area_s;
    g_cfg.arm_script = cfg.cut_arm_script;
    g_cfg.relay_script_s = R::ClampRelayScriptS(cfg.cut_relay_script_s);
    g_cfg.pull_beats = cfg.cut_pull_beats;
    g_cfg.arm_beats = cfg.cut_arm_beats;
    g_cfg.short_s = cfg.cut_short_s < 0 ? 0 : cfg.cut_short_s > R::kCutShortMaxS ? R::kCutShortMaxS : cfg.cut_short_s;
    g_cfg.follow_max_m = cfg.cut_follow_max_m > 0 ? cfg.cut_follow_max_m : 0;
    g_cfg.dead = cfg.cut_dead_escape;
    g_cfg.dead_test = g_cfg.role == 2 && automation::Enabled() ? cfg.cut_dead_test : 0;
    g_cfg.black = cfg.cut_black_lift;
    g_cfg.black_test = g_cfg.role == 2 && automation::Enabled() && cfg.cut_black_test;
    g_cfg.dev = cfg.dev_tools;
    g_cfg.stall = cfg.cut_stall_rescue;
    g_cfg.room_own = cfg.cut_room_own;
    g_cfg.void_back = g_cfg.role == 2 && cfg.cut_void_back;
    g_cfg.plan_late = cfg.cut_plan_late;
    if (!g_cfg.on) {
        if (g_cfg.role == 1 || g_cfg.role == 2)
            Log("[scene] cut follow off (%s)", !cfg.host_save ? "host_save=0" : !cfg.cutscene_sync ? "cutscene_sync=0" : "cut_follow=0");
        return;
    }
    // issue #2: the pull (both roles; game memory: the teleport's own checks, the partner's poses and CUTs only)
    if (g_cfg.pull) {
        Log("[scene] cut pull on (%s: when %s's story cutscene begins, this game's Sam is put at its trigger place, %.2f m on along its heading, "
            "and its own trigger plays its own copy; back where he was after %d s if none begins%s)",
            g_cfg.role == 1 ? "host" : "guest", g_cfg.role == 1 ? "the guest" : "the host", g_cfg.pull_lead_m, g_cfg.pull_fire_s,
            g_cfg.pull_max_m > 0 ? "; not from farther than cut_pull_max_m" : "");
        Log("[scene] cut pull for a cutscene with no in-game lead-in %s", g_cfg.pull_kind1
            ? "on (cut_pull_kind1=1: by its runtime root, a shared story demo's that a walk-in or area trigger starts; its root waited for up to cut_pull_root_ms)"
            : "off (cut_pull_kind1=0)");
        // issue #2 extra D4
        Log("[scene] cut pull for mission beats %s", g_cfg.pull_beats
            ? "on (cut_pull_beats=1: a cs5x-cs7x beat is pulled both ways like a main story cut; the host's plan still leads one he plays first)"
            : "off (cut_pull_beats=0: a cs5x-cs7x beat is never pulled; the host's plan follows it)");
    } else {
        Log("[scene] cut pull off (cut_pull=0): nobody is moved for a cutscene");
    }
    // GitHub issue #27: the short-cutscene gate and the move guard (scene_sync.cpp), both roles
    if (g_cfg.short_s > 0)
        Log("[scene] cut short gate on (cut_short_s=%d: a cutscene shorter than %d s by the root table moves nobody: no pull, and the host's plan for it "
            "is followed only without a teleport)", g_cfg.short_s, g_cfg.short_s);
    else
        Log("[scene] cut short gate off (cut_short_s=0)");
    Log("[scene] cut pull distance %s", g_cfg.pull_max_m > 0 ? "limited (cut_pull_max_m)" : "NOT limited (cut_pull_max_m=0)");
    // issue #2 r5 stage 2: the Scene activation predicate (read only), both roles (the pull); the put-back, the guest
    Log("[scene] cut activation gate %s", g_cfg.active_gate
        ? "on (cut_active_gate=1: a row whose Scene is not activated here is held or not pulled, with no teleport; an activated one is followed whatever "
          "the mission; unknown: the mission rule; a row under the private room is never teleported or pulled)"
        : "off (cut_active_gate=0: the mission-in-progress rule)");
    if (g_cfg.role == 2) {
        Log("[scene] cut follow on (guest: the host's CUTPLAN starts the same network here)");
        Log("[scene] cut follow put-back %s", g_cfg.follow_back ? "on (cut_follow_back=1: a follow held after its own teleport puts Sam back where she stood)"
                                                                 : "off (cut_follow_back=0: a held follow leaves Sam where its teleport put her)");
        // issue #2 r5 stage 3: the containment, RESYNC and the stuck-copy escape
        if (g_cfg.resync)
            Log("[scene] cut resync on (guest, cut_resync=1: a followed cutscene whose copy may diverge is contained (relays held, stats blocked) and "
                "a RESYNC asks the host's own autosave to replace this world; stuck-copy escape %s%s)",
                g_cfg.stuck_s > 0 ? "on" : "log only (cut_resync_stuck_s=0)", g_cfg.resync_all ? "; cut_resync_all=1: every followed cutscene asks (a hidden-run test)" : "");
        else Log("[scene] cut resync off (cut_resync=0: no containment, no RESYNC, no stuck-copy escape)");
        if (cfg.cut_resync_all && !g_cfg.resync_all) Log("[scene] cut_resync_all=1 ignored (not a hidden run)");
        // round 18 (B1): the dead-copy escape
        Log("[scene] cut dead-copy escape %s", g_cfg.dead
            ? "on (guest, cut_dead_escape=1: her followed copy that died with no sequence and left her game in its cutscene state has the request it left "
              "dropped (the game's own end call), then is contained and asks for the resync; still in the state 3 s later: back to the title)"
            : "log only (cut_dead_escape=0)");
        storyjump::SetCutDeadTest(g_cfg.dead_test);
        if (cfg.cut_dead_test)
            Log("[story] cut_dead_test=%d: %s", cfg.cut_dead_test,
                !g_cfg.dead_test ? "ignored (not a hidden run)"
                : g_cfg.dead_test == 1 ? "her followed copy's play fact is NOT set: a test request (0x5354DEAD) and a black fade instead, its watch ends 0.3 s later (a hidden-run test)"
                : g_cfg.dead_test == 2 ? "as 1, and the dead-copy escape's drop is not made (the fallback; a hidden-run test)"
                                       : "a test request (0x5354DEAD) with her network left in its wait loop: only the host's skip ends it (a hidden-run test)");
        // round 18 (B2c): the black-screen lift
        Log("[scene] cut black-screen lift %s", g_cfg.black
            ? "on (guest, cut_black_lift=1: the game's fade left black 5 s with no cutscene here while the host is in a cut, she is held, her followed "
              "copy ended within 30 s or a held set of hers waits: logged once; lifted only when her copy ended within 30 s or a held set of hers waits)"
            : "log only (cut_black_lift=0)");
        if (cfg.cut_black_test)
            Log("[scene] cut_black_test=1: %s", g_cfg.black_test ? "a black fade when her followed copy ends (a hidden-run test)" : "ignored (not a hidden run)");
        // round 19 (B2): the chained-sequence rescue
        Log("[scene] cut stall rescue %s", g_cfg.stall
            ? "on (guest, cut_stall_rescue=1: her followed copy stalled with no sequence in its cutscene state 8 s after her game's refused order "
              "completion, or when the host's next plan meets it, has the request it left dropped and the host's next network starts here; never back "
              "to the title for it)"
            : "log only (cut_stall_rescue=0)");
        // issue #2 r5 stage 5: route R2
        if (g_cfg.force)
            Log("[scene] cut force on (guest, cut_force=1: a planned row whose Scene's condition is false here and that the fact mirror does not move is "
                "forced active in this world by the Scene override (force_safe rows only; never the private room's or a boss row's), then followed; "
                "the resync replaces this world after it%s)",
                g_cfg.resync && g_cfg.active_gate ? "" : g_cfg.resync ? "; OFF in effect: cut_active_gate=0" : "; OFF in effect: cut_resync=0");
        else Log("[scene] cut force off (cut_force=0: a row whose Scene's condition is false here is held)");
        // issue #2 r5 stage 6: the area-arrival window
        if (g_cfg.area_s > 0)
            Log("[scene] cut follow area window on (guest, cut_follow_area_s=%d: a plan that comes while this game waits for the host's area stays open "
                "up to %d s while his cut runs; the section follow into WW1 / WW2 / Vietnam / the Beach and back starts %s)",
                g_cfg.area_s, g_cfg.area_s, cfg.cut_follow_area_early ? "at his area-change begin (cut_follow_area_early=1)" : "after his area settles (cut_follow_area_early=0)");
        else Log("[scene] cut follow area window off (cut_follow_area_s=0: a plan waiting for the host's area is held after 3 s)");
        cutdiff::Install(cfg);  // round 39 G47 (after storylock::Install: dllmain)
        InstallRelay();
        return;
    }
    // story_jump checks these two prologues before it calls them: its checks run now, before the detours patch them
    storyjump::CheckNow();
    const char* bad = !mem::CodeMatches(A(kNotifyStart), kNotifySig)  ? "DSNotifyStartSequence 0x1433CA200"
                      : !mem::CodeMatches(A(kNetStart), kNetStartSig) ? "SequenceNetwork Start 0x1424E8520"
                                                                       : nullptr;
    if (bad) {
        Log("[scene] cut follow off (host): %s byte check failed", bad);
        g_cfg.on = false;
        return;
    }
    void* t1 = reinterpret_cast<void*>(A(kNotifyStart));
    void* t2 = reinterpret_cast<void*>(A(kNetStart));
    MH_STATUS s = MH_CreateHook(t1, reinterpret_cast<void*>(&H_notify), reinterpret_cast<void**>(&o_notify));
    if (s == MH_OK) s = MH_CreateHook(t2, reinterpret_cast<void*>(&H_start), reinterpret_cast<void**>(&o_start));
    if (s == MH_OK) s = MH_EnableHook(t1);
    if (s == MH_OK) s = MH_EnableHook(t2);
    if (s != MH_OK) {
        MH_DisableHook(t1);
        MH_DisableHook(t2);
        MH_RemoveHook(t1);
        MH_RemoveHook(t2);
        Log("[scene] cut follow off (host): the detours did not go in (%s)", MH_StatusToString(s));
        g_cfg.on = false;
        return;
    }
    g_cfg.host_hooks = true;
    Log("[scene] cut follow on (host: the DSNotifyStartSequence / network Start detours in; a CUTPLAN for each cutscene that a network start begins; "
        "cut relay %s)",
        g_cfg.relay ? "on: the guest's held triggers are answered, read only" : "off (cut_relay=0)");
    Log("[scene] cut resync %s", g_cfg.resync ? "on (host, cut_resync=1: the guest's RESYNC arms your story follow at your cutscene's end, with the follow save)"
                                              : "off (cut_resync=0: the guest's RESYNC is not taken)");
}

// issue #2 r5 stage 2 (cut_follow_back): Sam back where she stood before the held follow's teleport. Never after a load (another
// world), never into a cutscene that began meanwhile; refused teleports (a menu, the rate limit) are tried again every
// kCutBackRetryMs up to kCutBackTries times; a landing off the place's height is placed again once (the pull's LandedOk).
void BackTick(double now) noexcept {
    if (!g_back.on || now < g_back.next) return;
    if (g_back.check_ms > 0) {
        if (now < g_back.check_ms) return;
        g_back.check_ms = 0;
        double p[3] = {};
        if (LocalPos(p) && !R::LandedOk(g_back.pos[2], p[2])) {
            if (g_back.land_tries < 2) {
                ++g_back.land_tries;
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayerFacing(g_back.pos[0], g_back.pos[1], g_back.pos[2], g_back.face[0], g_back.face[1],
                                                                game::TeleportMode::place, m, sizeof(m));
                g_back.check_ms = now + 600;
                Log("[scene] cut follow: the put-back left Sam at z %.2f (dz %.1f from the place's height): placed again: %s", p[2], p[2] - g_back.pos[2],
                    ok ? "ok" : m[0] ? m : "refused");
                return;
            }
            Log("[scene] cut follow: the put-back did not land at the place (z %.2f, dz %.1f after %d placements): Sam stays", p[2], p[2] - g_back.pos[2],
                g_back.land_tries);
        } else {
            Log("[scene] cut follow: put back: landed (z %.2f)", p[2]);
        }
        g_back.on = false;
        return;
    }
    if (coop::LocalWorldSerial() != g_back.world || !coop::Active()) {
        Log("[scene] cut follow: no put-back (host cut #%u): this game's world changed (a load): Sam stays", g_back.cut_no);
        g_back.on = false;
        return;
    }
    const scene::CutSync cs = scene::GetCutSync();
    if (cs.kind != 0 || storyjump::FollowCutsceneRunning()) {
        Log("[scene] cut follow: no put-back (host cut #%u): a cutscene runs here (cut #%u kind %d): it is the game's now; Sam stays", g_back.cut_no,
            cs.cut_no, cs.kind);
        g_back.on = false;
        return;
    }
    char m[200] = {};
    const bool ok = game::TeleportLocalPlayerFacing(g_back.pos[0], g_back.pos[1], g_back.pos[2], g_back.face[0], g_back.face[1], game::TeleportMode::place,
                                                    m, sizeof(m));
    if (ok) {
        Log("[scene] cut follow: put back at %.2f %.2f %.2f (where Sam stood before the follow's teleport; host cut #%u): %s", g_back.pos[0], g_back.pos[1],
            g_back.pos[2], g_back.cut_no, m);
        g_back.land_tries = 1;
        g_back.check_ms = now + 600;
        return;
    }
    if (++g_back.tries >= R::kCutBackTries) {
        Log("[scene] cut follow: the put-back was refused %d times (%s): Sam stays", g_back.tries, m[0] ? m : "?");
        g_back.on = false;
        return;
    }
    g_back.next = now + R::kCutBackRetryMs;
}

// v1.5.3 (cut_void_back; docs/coop-session.md "The void and the private room (v1.5.3)"): the guest's Sam left at the world's
// origin between two cutscenes with nothing playing: back where she last stood. A hold goes on (his plan or its timeout ends it):
// near the scene its network stays loaded, and the host's plan can still take her. Tried again until she stands there.
void VoidTick(double now) noexcept {
    if (!g_cfg.void_back || now < g_void.next) return;
    g_void.next = now + 250;
    const std::uint32_t world = coop::LocalWorldSerial();
    if (g_void.have && g_void.world != world) g_void.have = false, g_void.land_until = 0;
    if (g_void.tries_world != world) g_void.tries_world = world, g_void.tries = 0, g_void.gave_up = false;
    const scene::CutSync cs = scene::GetCutSync();
    const bool in_world = coop::Active() && coop::SessionRole() == 2 && coop::WorldReady(nullptr);
    double p[3] = {}, face[2] = {0, 1};
    R::VoidBackIn in;
    in.on = in_world && cs.area != R::kNoArea && R::OpenArea(cs.area);  // in the Beach and the like the origin is ground
    in.playing = in.on && cs.kind == 0 && game::PlacementGate(nullptr, 0) == 0;
    in.pos_ok = in.playing && LocalPose(p, face);
    for (int k = 0; k < 3; ++k) in.pos[k] = p[k];
    // The private room is a place of its own, wherever it lies: never sampled, and she is never taken out of it.
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = in.pos_ok && game::ReadGameState(&cur, &req);
    const bool room = !gs_ok || roomrules::InRoom(gs_ok, cur, req);
    if (room) in.pos_ok = false;
    if (!room && in.pos_ok && !R::VoidPlace(p)) {
        g_void.since = 0;
        if (now < g_void.land_until) {  // just placed: the ground may still be loading
            if (g_void.have && g_void.area == cs.area && g_void.tries < R::kVoidTriesMax && R::VoidFell(g_void.pos[2], p[2])) {
                char m[200] = {};
                const bool ok = game::TeleportLocalPlayerFacing(g_void.pos[0], g_void.pos[1], g_void.pos[2], g_void.face[0], g_void.face[1],
                                                                game::TeleportMode::place, m, sizeof(m));
                if (ok) ++g_void.tries;
                g_void.next = now + R::kVoidRetryMs;
                Log("[scene] cut void: Sam fell to z %.1f under the place (%.1f): placed again: %s", p[2], g_void.pos[2], m[0] ? m : ok ? "ok" : "refused");
            }
            return;
        }
        g_void.have = true;
        g_void.area = cs.area;
        g_void.world = world;
        for (int k = 0; k < 3; ++k) g_void.pos[k] = p[k];
        g_void.face[0] = face[0], g_void.face[1] = face[1];
        return;
    }
    in.have_last = g_void.have && g_void.area == cs.area;
    for (int k = 0; k < 3; ++k) in.last[k] = g_void.pos[k];
    in.tries = g_void.tries;
    if (in.pos_ok && g_void.since <= 0) g_void.since = now;
    if (!in.pos_ok) g_void.since = 0;
    in.void_ms = g_void.since > 0 ? now - g_void.since : 0;
    const R::VoidStep st = R::VoidBack(in);
    if (st == R::VoidStep::give_up && !g_void.gave_up) {
        g_void.gave_up = true;
        Log("[scene] cut void: Sam is at the world's origin again (%.1f %.1f %.1f) after %d placements in this world: left there", p[0], p[1], p[2], g_void.tries);
    }
    if (st != R::VoidStep::place) return;
    g_void.next = now + R::kVoidRetryMs;
    char m[200] = {};
    const bool ok = game::TeleportLocalPlayerFacing(g_void.pos[0], g_void.pos[1], g_void.pos[2], g_void.face[0], g_void.face[1], game::TeleportMode::place, m,
                                                    sizeof(m));
    if (ok) ++g_void.tries, g_void.land_until = now + R::kVoidLandMs;
    Log("[scene] cut void: a cutscene left Sam at the world's origin (%.1f %.1f %.1f) with nothing playing for %.1f s%s%s: back where she last stood "
        "(%.1f %.1f %.1f): %s",
        p[0], p[1], p[2], in.void_ms / 1000.0, g_relay.held ? "; her trigger is held: " : "", g_relay.held ? RowName(g_relay.row) : "", g_void.pos[0],
        g_void.pos[1], g_void.pos[2], m[0] ? m : ok ? "ok" : "refused");
}

// issue #2 r5 stage 4 (RowFollowBusy): the rows followed here lately and when their follow ended (0: it goes on)
struct FollowedRow {
    int row = -1;
    double end_ms = 0;
};
FollowedRow g_frows[4];
int PlanRowNow() noexcept { return g_guest.on ? storycat::FindDemoNet(g_guest.plan.net, g_guest.plan.play, g_cfg.rows) : -1; }
void FollowRowsTick(double now) noexcept {
    const int cur = PlanRowNow();
    const bool running = storyjump::FollowCutsceneRunning();
    for (FollowedRow& f : g_frows)
        if (f.row >= 0 && f.row != cur && f.end_ms <= 0 && !running) f.end_ms = now;  // its follow is over here
    if (cur < 0) return;
    for (FollowedRow& f : g_frows)
        if (f.row == cur) {
            f.end_ms = 0;
            return;
        }
    int slot = 0;  // a free slot, else the oldest ended
    for (int i = 0; i < 4; ++i) {
        if (g_frows[i].row < 0) {
            slot = i;
            break;
        }
        if (g_frows[i].end_ms > 0 && (g_frows[slot].end_ms <= 0 || g_frows[i].end_ms < g_frows[slot].end_ms)) slot = i;
    }
    g_frows[slot].row = cur;
    g_frows[slot].end_ms = 0;
}

void Tick(double now_ms) noexcept {
    if (!g_cfg.on) return;
    NewLinkSessionTick(now_ms);  // review fix: the partner's cut numbers of an older link session are forgotten
    PullTick(now_ms);  // issue #2: the pull, both roles
    if (g_cfg.role == 1) {
        if (g_cfg.host_hooks) {
            storyjump::HostWatchPlayFacts(now_ms);  // the mission's own play facts (no Start: the detours never see them)
            HostTick(now_ms);
        }
        return;
    }
    // the followed cutscene's watch (once a frame; scene_sync's section follow may run it too). Review fix: also while a run
    // goes on after its plan was replaced or held (its play fact back, its end), not only while a plan is followed
    if (g_relay.hooked) RelayTick(now_ms);  // issue #2: her held trigger (before the plan's start: it may make the held set)
    VoidTick(now_ms);        // v1.5.3: back from the world's origin
    FollowRowsTick(now_ms);  // issue #2 r5 stage 4: the followed rows' ends (RowFollowBusy)
    if (g_guest.on || storyjump::FollowCutsceneRunning()) storyjump::FollowTick(now_ms);
    ResyncTick(now_ms);     // issue #2 r5 stage 3: the host's cut of the followed run, the stuck-copy escape
    DeadTick(now_ms);       // round 18 (B1): the dead-copy escape (after ResyncTick: its stuck trigger)
    BlackTick(now_ms);      // round 18 (B2c): the black-screen lift (after DeadTick: its own lift comes first)
    cutdiff::Tick(now_ms);  // round 39 G47: the 30 s diff after a followed cutscene, the wide lock's end; r5 stage 3: the resync window
    BackTick(now_ms);       // issue #2 r5 stage 2: the put-back after a held follow's own teleport
    ForceTick(now_ms);      // issue #2 r5 stage 5: the follow's override (its re-assert, its end, its caches)
    if (!g_guest.on) return;
    if (!g_guest.started) GuestStartTick(now_ms);
    else GuestPlayTick(now_ms);
}

void OnPlan(const scenerules::CutPlanMsg& m, double now_ms) noexcept {
    if (!g_cfg.on || g_cfg.role != 2) return;
    char nt[40], pt[40];
    R::GuidText(m.net, nt, sizeof(nt));
    R::GuidText(m.play, pt, sizeof(pt));
    if (g_guest.on && g_guest.plan.cut_no == m.cut_no && std::memcmp(g_guest.plan.net, m.net, 16) == 0) return;  // a repeat
    if (g_guest.on && !g_guest.started) Log("[scene] cut follow: the host's plan for cut #%u is replaced by its next", g_guest.plan.cut_no);
    // issue #2 (3e): the next network of a cut this game follows already (the host plans each network of a cut once)
    const bool chain = g_guest.started_cut_no == m.cut_no && g_guest.started_cut_no != 0;
    Log("[scene] cut follow: the host plays network %s (%s%s%s) as its cut #%u in area %u%s", nt, R::PlanKindName(m.kind), m.kind == R::kPlanFact ? " " : "",
        m.kind == R::kPlanFact ? pt : "", m.cut_no, static_cast<unsigned>(m.area), chain ? " (the next network of the cut this game follows)" : "");
    g_lastplan.have = true;  // issue #2 (3a): open for her own held set for cut_follow_stream_s
    g_lastplan.m = m;
    g_lastplan.rx_ms = now_ms;
    const std::uint32_t started_cut = g_guest.started_cut_no;
    const GuestState prev = g_guest;
    g_guest = GuestState{};
    g_guest.on = true;
    g_guest.plan = m;
    g_guest.rx_ms = now_ms;
    g_guest.chain = chain;
    if (chain) g_guest.started_cut_no = started_cut;  // the linked window stays the followed cut's
    if (chain && prev.on && prev.started) {  // the run this game follows goes on: its end is watched whatever this plan does
        g_guest.chain_end = true;
        g_guest.started_ms = prev.started_ms;
        g_guest.max_behind = prev.max_behind;
        g_guest.gate_counts = prev.gate_counts;
        g_guest.otgc_write0 = prev.otgc_write0;
    }
    // issue #2 r5 stage 2: the replaced plan's follow had teleported Sam and started nothing: its pose before the teleport is
    // where a held follow of this plan puts her back
    if (prev.on && !prev.started && prev.back_ok && (prev.tp_tried || prev.back_carried) && !chain) {
        g_guest.back_ok = true;
        g_guest.back_carried = true;
        for (int k = 0; k < 3; ++k) g_guest.back_pos[k] = prev.back_pos[k];
        g_guest.back_face[0] = prev.back_face[0];
        g_guest.back_face[1] = prev.back_face[1];
        g_guest.back_world = prev.back_world;
    }
    // a new plan ends a put-back still waiting (the follow of the new plan owns Sam now)
    if (g_back.on) {
        Log("[scene] cut follow: the put-back for host cut #%u ends: a new plan of the host's came", g_back.cut_no);
        g_back.on = false;
    }
    // issue #2 (3a): her held set already waits on this network (her CUTASK went out before his plan): it is made at its start
    if (g_relay.held && PlanIsHeld()) g_guest.merged = true;
}

void OnAsk(const scenerules::CutAskMsg& m, double now_ms) noexcept {
    if (g_cfg.role != 1) return;
    // friendly visits (visit_rules.hpp Rule::cutask): a visitor's held trigger never holds or pulls the host: answered refused
    // (she plays it alone), whatever her game sent
    if (visit::RulesOn()) {
        R::CutAnsMsg a;
        a.ask_no = m.ask_no;
        a.verdict = R::kAnsRefused;
        a.reason = R::kAnsWhyOff;
        const char* why = nullptr;
        const bool sent = scene::SendCutAns(a, &why);
        char d[96];
        std::snprintf(d, sizeof(d), "CUTASK #%u: answered refused%s%s", m.ask_no, sent ? "" : " (CUTANS not sent: ", sent ? "" : (why ? why : "?"));
        if (!sent) std::strncat(d, ")", sizeof(d) - std::strlen(d) - 1);
        visit::Refused(visit::Rule::cutask, d);
        return;
    }
    const scene::CutSync cs = scene::GetCutSync();
    const int row = storycat::FindDemoNet(m.net, m.play, g_cfg.rows);
    const storycat::DemoRow* d = storycat::Demo(row);
    R::CutAskIn ai;
    ai.enabled = g_cfg.on && g_cfg.host_hooks && g_cfg.relay;
    ai.row = row;
    ai.boss = d && storycat::DemoBoss(*d);
    char hmsg[220] = {};
    // read only: his registry (present: his copy waits for his own trigger; never: it runs or has played)
    if (ai.enabled && d) ai.here = HereOf(storyjump::FollowCutsceneHere(m.net, m.play, hmsg, sizeof(hmsg)));
    ai.host_area = cs.area == R::kNoArea ? -1 : cs.area;
    ai.ask_area = m.area == R::kNoArea ? -1 : m.area;
    // issue #2 (3b): his own cutscene runs for it (his plan for it went out in this cut, a start of it waits for his plan, or the
    // pull put him into her cutscene and his own copy's lead-in runs): he leads, his plan comes; never 'refused (his copy runs)'
    const char* lead_why = nullptr;
    if (ai.enabled && row >= 0 && cs.kind != 0) {
        bool start_seen = false;
        for (int i = 0; i < g_host.n; ++i)
            if (g_host.starts[i].c.row == row) start_seen = true;
        if (cs.cut_no == g_host.cut_no && PlannedThisCut(row)) lead_why = "his plan for it went out in this cut";
        else if (start_seen) lead_why = "a start of it waits for his plan";
        else if (g_pull.fired_for != 0 && cs.cut_no == g_pull.fired_own_cut) lead_why = "the pull put him into her cutscene; his own copy's lead-in runs";
    }
    ai.leads = lead_why != nullptr;
    const R::CutAnsMsg a = R::CutAskVerdict(ai, m.ask_no);
    const char* why = nullptr;
    const bool sent = scene::SendCutAns(a, &why);
    double p[3] = {};
    char dist[48] = "at an unknown distance";
    if (LocalPos(p)) std::snprintf(dist, sizeof(dist), "%.0f m away", std::hypot(p[0] - m.pos[0], p[1] - m.pos[1]));
    Log("[scene] cut relay: the guest waits at %s (row %d) %s: her trigger held (your copy: %s; reply %s: %s%s%s)%s%s%s; %s", d ? d->name : "?", row, dist,
        R::CutHereName(a.here), a.verdict == R::kAnsWait ? "wait" : "refused", R::CutAnsReasonText(a.reason), lead_why ? "; " : "", lead_why ? lead_why : "",
        sent ? "" : " (CUTANS not sent: ", sent ? "" : (why ? why : "?"), sent ? "" : ")", hmsg[0] ? hmsg : "no registry probe");
    if (a.verdict != R::kAnsWait) return;
    if (a.reason == R::kAnsWhyLeads) return;  // he is in his own copy already: no waiting line, no pull
    const bool q = nativeui::Post("Your partner is waiting at a cutscene");
    Log("[scene] cut relay: the partner's waiting line %s", q ? "is queued for the info log" : nativeui::Enabled() ? "was NOT queued (the queue is full)" : "is log only (the native notices are off)");
    PullFromAsk(m, row, now_ms);  // issue #2: the pull's fallback when none ran at her cut's begin
}

void OnAns(const scenerules::CutAnsMsg& m, double now_ms) noexcept {
    if (g_cfg.role != 2) return;
    if (!g_relay.held || m.ask_no != g_relay.ask_no) {
        Log("[scene] cut relay: the host's answer to CUTASK #%u comes after its hold ended (ignored)", m.ask_no);
        return;
    }
    g_relay.answered = true;
    g_relay.here = m.here;
    g_relay.reason = m.reason;
    g_relay.refused = m.verdict == R::kAnsRefused;
    Log("[scene] cut relay: the host answers CUTASK #%u: %s (his copy: %s): %s", m.ask_no, g_relay.refused ? "refused" : "wait", R::CutHereName(m.here),
        R::CutAnsReasonText(m.reason));
    // issue #2 (3b): he leads with a cut that runs: his plan for it may be here already (older than cut_follow_stream_s): made
    // into it now while his cut runs; else his plan, when it comes, takes the held set (OnPlan)
    if (!g_relay.refused && m.reason == R::kAnsWhyLeads && !g_guest.on)
        if (const storycat::DemoRow* d = storycat::Demo(g_relay.row)) {
            char how[64];
            std::snprintf(how, sizeof(how), "after the host's answer to CUTASK #%u", m.ask_no);
            MergeHeldIntoPlan(*d, g_relay.row, now_ms, how);
        }
}

bool TakesRelay() noexcept {
    if (!g_cfg.on || !g_cfg.relay) return false;
    return g_cfg.role == 1 ? g_cfg.host_hooks : g_cfg.role == 2 && g_relay.hooked;
}

void NoteFactStart(std::uintptr_t inst, const std::uint8_t play[16]) noexcept {
    if (!g_cfg.on || g_cfg.role != 1 || !g_cfg.host_hooks || !play) return;
    // review fix: through the detours' queue, stamped now, so the plan sees it in order with the network starts
    HookEv e;
    e.type = EvType::fact;
    e.at = link::NowMsPrecise();
    e.obj = inst;
    std::uint64_t res = 0;
    if (!inst || !mem::Rd(inst + kNetRes, res) || !res || !mem::Read(res + kNetResGuid, e.guid, 16)) return;
    std::memcpy(e.play, play, 16);
    if (R::GuidZero(e.guid) || R::GuidZero(e.play)) return;
    PushEv(e);
}

int CutRows() noexcept { return g_cfg.rows; }
bool ArmScript() noexcept { return g_cfg.on && g_cfg.relay && g_cfg.role == 2 && g_cfg.arm_script; }
bool ArmBeats() noexcept { return ArmScript() && g_cfg.pull_beats && g_cfg.arm_beats; }
bool ActiveGate() noexcept { return g_cfg.active_gate; }
bool RoomOwn() noexcept { return g_cfg.room_own; }
SplitCut SplitState(std::uint32_t cut_no) noexcept {
    SplitCut c;
    if (!g_cfg.on) return c;
    c.coming = g_pull.st == PullSt::placed;
    if (g_cfg.role == 1) {
        c.shared = cut_no != 0 && g_host.plan_sent && g_host.plan_cut_no == cut_no;
    } else if (g_cfg.role == 2) {
        c.shared = (g_guest.on && g_guest.started) || storyjump::FollowCutsceneRunning();
        c.coming = c.coming || (g_guest.on && !g_guest.started);
    }
    return c;
}

bool RowFollowBusy(int row, double now_ms) noexcept {
    if (!g_cfg.on || g_cfg.role != 2 || row < 0) return false;
    if (PlanRowNow() == row) return true;
    for (const FollowedRow& f : g_frows)
        if (f.row == row && (f.end_ms <= 0 || now_ms - f.end_ms < cutmirror::kMirrorFollowTailMs)) return true;
    return false;
}


double LinkWindowMs(std::uint32_t local_cut_no, std::uint32_t partner_cut_no) noexcept {
    if (!g_cfg.on) return R::kLinkWindowMs;
    // issue #2 r5 stage 6 (cut_follow_area_s): her copy of a plan that waited for her area begins up to that much later
    if (g_cfg.role == 1 && local_cut_no != 0 && local_cut_no == g_host.plan_cut_no) return R::FollowLinkWindowMs(g_cfg.area_s);
    if (g_cfg.role == 2 && partner_cut_no != 0 && partner_cut_no == g_guest.started_cut_no)
        return partner_cut_no == g_area_late_cut ? R::FollowLinkWindowMs(g_cfg.area_s) : R::kFollowLinkWindowMs;
    return R::kLinkWindowMs;
}

bool VisitProbeAsk(char* msg, std::size_t cap) noexcept {
    // a modified visitor's CUTASK (a held trigger with made-up network ids), straight to the host
    if (g_cfg.role != 2) return std::snprintf(msg, cap, "cutask probe: the guest only"), false;
    R::CutAskMsg m;
    m.ask_no = 0xF0000000u | ++g_asks;
    m.row = 0;
    std::memset(m.net, 0x5A, sizeof(m.net));
    std::memset(m.play, 0xA5, sizeof(m.play));
    double p[3] = {};
    LocalPos(p);
    for (int k = 0; k < 3; ++k) m.pos[k] = static_cast<float>(p[k]);
    m.area = R::kNoArea;
    const char* why = nullptr;
    const bool sent = scene::SendCutAsk(m, &why);
    Log("[visit] probe: a forged CUTASK #%u (row %d) %s%s", m.ask_no, m.row, sent ? "sent to the host" : "NOT sent: ", sent ? "" : (why ? why : "?"));
    return std::snprintf(msg, cap, "cutask probe %s", sent ? "sent" : "not sent"), sent;
}

// ---------------------------------------------------------------- round 18 (B1): the dead-copy escape's hooks
bool DeadHostSkip(std::uint32_t cut_no, double now_ms, double* ago_s) noexcept {
    if (ago_s) *ago_s = 0;
    if (!g_cfg.on || g_cfg.role != 2 || !g_rs.on || g_rs.ended || g_rs.cut_no != cut_no) return false;
    const scene::CutSync cs = scene::GetCutSync();
    if (!R::GuidZero(cs.guid) || cs.bound || !DeadGsCut() || now_ms - g_rs.her_start_ms < 1000) return false;
    DeadSync();
    g_dead.host_skip = true;
    if (ago_s) *ago_s = (now_ms - g_rs.her_start_ms) / 1000.0;
    return true;
}

bool CutReqCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        const storyjump::ReqSnap r = storyjump::ReadRequests();
        std::uint64_t cur = 0, req = 0;
        game::ReadGameState(&cur, &req);
        char sets[2][420];
        const storyjump::ReqSet* rs[2] = {&r.cut, &r.ingame};
        for (int k = 0; k < 2; ++k) {
            const storyjump::ReqSet& st = *rs[k];
            std::size_t len = 0;
            int w = !r.read ? std::snprintf(sets[k], sizeof(sets[k]), "unread (a byte check)")
                            : std::snprintf(sets[k], sizeof(sets[k]), "%d%s", st.count, st.ok ? "" : st.more ? " (more than 16 ids)" : " (unread or torn)");
            len = w > 0 ? static_cast<std::size_t>(w) : 0;
            for (int i = 0; r.read && i < st.n && len < sizeof(sets[k]); ++i) {
                std::uint8_t g[16];
                const int owner = storyjump::ReqOwner(st.id[i], 0, g);
                char gt[40] = "none";
                if (owner > 0) R::GuidText(g, gt, sizeof(gt));
                w = std::snprintf(sets[k] + len, sizeof(sets[k]) - len, "%s0x%08X ref %u owner %s%s", i ? ", " : " (", st.id[i], static_cast<unsigned>(st.ref[i]), gt,
                                  i + 1 == st.n ? ")" : "");
                if (w > 0) len += static_cast<std::size_t>(w);
            }
        }
        Log("[scene] cut requests: Cutscene %s; InGameCutscene %s; gs cur 0x%llX req 0x%llX", sets[0], sets[1], static_cast<unsigned long long>(cur),
            static_cast<unsigned long long>(req));
        return std::snprintf(msg, cap, "cut requests: Cutscene %d, InGameCutscene %d (see the log)", r.cut.count, r.ingame.count), true;
    }
    if (op == 1) {
        if (!automation::Enabled() && !g_cfg.dev) return std::snprintf(msg, cap, "cut_req 1: hidden runs or dev tools only"), false;
        if (g_cfg.role != 2 || !g_rs.on || g_rs.ended) return std::snprintf(msg, cap, "cut_req 1: no followed copy of hers now"), false;
        DeadSync();
        const bool was = g_dead.host_skip;
        g_dead.host_skip = true;  // a strong trigger: the rule decides the rest (a root here, a terminal, nothing of hers)
        const storyjump::FollowCopy fc = storyjump::FollowCopyView();
        std::uint64_t gs = 0;
        R::CutDeadIn in;
        in.on = true;
        in.copy = true;
        in.root_ever = g_dead.root_ever;
        in.bound_ever = g_dead.bound_ever;
        in.frame_max = g_dead.frame_max;
        const scene::CutSync cs = scene::GetCutSync();
        in.root_now = !R::GuidZero(cs.guid) || cs.bound;
        in.gs_cut = DeadGsCut(&gs);
        in.excluded = R::CutDeadExcluded(gs);
        in.leaked = DeadLeaked(fc);
        in.host_skip = true;
        in.acted = g_dead.acted;
        in.now = link::NowMsPrecise();
        const R::CutDeadStep st = R::CutDead(in);
        if (st != R::CutDeadStep::act) {
            g_dead.host_skip = was;
            return std::snprintf(msg, cap, "cut_req 1: refused (the rule says %s)",
                                 st == R::CutDeadStep::none ? "none: no cutscene state, or a sequence here" : st == R::CutDeadStep::wait ? "wait" : "not act"),
                   false;
        }
        DeadAct(in.now, R::CutDeadTrigger::host_skip);
        return std::snprintf(msg, cap, "cut_req 1: the dead-copy escape acted (see the log)"), true;
    }
    if (op == 2 || op == 3) {
        // round 19 (B2, S7): the stall stand-in (2 [1]: raise it, 1 also the test black; 3: drop it and lift the fade)
        if (!automation::Enabled() && !g_cfg.dev) return std::snprintf(msg, cap, "cut_req %d: hidden runs or dev tools only", op), false;
        game::Entity* me = nullptr;
        std::uint64_t cur = 0, req = 0;
        if (!game::TryGetLocalPlayer(&me) || !me) return std::snprintf(msg, cap, "cut_req %d: refused (not in a world)", op), false;
        if (!game::ReadGameState(&cur, &req)) return std::snprintf(msg, cap, "cut_req %d: refused (the game state is unreadable)", op), false;
        constexpr std::uint64_t kLoadGs = (1ull << 22) | (1ull << 26) | (1ull << 29);  // Loading, Setup, AreaChanging
        if ((cur | req) & kLoadGs) return std::snprintf(msg, cap, "cut_req %d: refused (a load or an area change)", op), false;
        const std::uint32_t id = storyjump::TestRequestId();
        const int ref = storyjump::TestRequestRef();
        if (ref == -2) return std::snprintf(msg, cap, "cut_req %d: refused (the request maps are unread or off)", op), false;
        if (op == 2) {
            if (ref >= 0) return std::snprintf(msg, cap, "cut_req 2: refused (the test request 0x%08X is raised already)", id), false;
            char m[160] = {};
            if (!storyjump::RaiseTestRequest(m, sizeof(m))) {
                Log("[scene] cut requests: test request 0x%08X NOT raised: %s", id, m);
                return std::snprintf(msg, cap, "cut_req 2: not raised (%s)", m), false;
            }
            const char* black = "";
            if (static_cast<int>(v[1]) == 1) {
                const scene::CutSync cs = scene::GetCutSync();
                if (!R::GuidZero(cs.guid) || cs.bound) black = "; the test black refused: a sequence plays here (it would black out her cutscene)";
                else black = movefade::TestBlack("cut_req 2 1") ? "; the test black made" : "; the test black NOT made";
            }
            Log("[scene] cut requests: test request 0x%08X raised (%s; gs cur 0x%llX req 0x%llX)%s", id, m, static_cast<unsigned long long>(cur),
                static_cast<unsigned long long>(req), black);
            return std::snprintf(msg, cap, "cut_req 2: test request 0x%08X raised%s", id, black), true;
        }
        if (ref < 0) return std::snprintf(msg, cap, "cut_req 3: refused (the test request 0x%08X is not raised)", id), false;
        bool gone = false;
        const int calls = storyjump::DropRequest(false, id, ref + 1, &gone);
        const int fs = movefade::FadeState();
        const bool lift = gone && (fs == 1 || fs == 2) && movefade::Lift("cut_req 3");
        Log("[scene] cut requests: test request 0x%08X %s (%d call(s))%s", id, calls < 0 ? "NOT dropped (the drop is off or FAULTED)" : gone ? "dropped" : "still held",
            calls, lift ? "; the fade lifted" : "");
        return std::snprintf(msg, cap, "cut_req 3: test request 0x%08X %s", id, gone ? "dropped" : "not dropped"), gone;
    }
    return std::snprintf(msg, cap, "cut_req: op 0 (the request maps to the log), 1 (the dead-copy escape now), 2 [1] (the stall stand-in raised [with the test "
                         "black]) or 3 (the stand-in dropped)"), false;
}

}  // namespace st::cutfollow
