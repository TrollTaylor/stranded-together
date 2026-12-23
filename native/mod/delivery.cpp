// Round 43 (M9 G67 + G74): her delivery of the host's order cargo, completed in his world (delivery.hpp; the pure part in
// delivery_rules.hpp; docs/coop-session.md "Deliveries").
#include "delivery.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "MinHook.h"
#include "automation.hpp"
#include "cargo_rules.hpp"
#include "coop_session.hpp"
#include "cut_diff.hpp"
#include "delivery_route.hpp"
#include "delivery_rules.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "handover.hpp"
#include "like_relay.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "online_gate.hpp"
#include "order_relay.hpp"
#include "order_rules.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "story_rules.hpp"
#include "story_lock.hpp"
#include "story_state.hpp"
#include "cargo_strip.hpp"
#include "handover_rules.hpp"
#include "world_cargo.hpp"

namespace st::delivery {
namespace {
namespace D = dlvrules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }
// r15 B3 (F13): game memory is read with mem::Rd (ReadProcessMemory: a bad page fails cleanly) and written with WriteProcessMemory,
// never by a raw dereference under __try (ds.exe's own VEH crash-reports a first-chance AV even when SEH catches it). Only the
// calls into the game's own functions stay under __try.
template <class T>
T Rv(std::uintptr_t a, T def = T{}) noexcept {
    T v = def;
    return a && mem::Rd(a, v) ? v : def;
}
bool W8(std::uintptr_t a, std::uint8_t v) noexcept {
    SIZE_T put = 0;
    return a && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), &v, 1, &put) && put == 1;
}

// ---------------------------------------------------------------- the game's terminal delivery path (RE'd, round 43)
// DSMissionSystem [0x147C0AFF8]: +0x68 the delivery object every call below takes first (the terminal's state machine 0x14289C9D0
// passes [MS+0x68]); +0x815C8 the terminal's own request (never touched here: the host's and the dev op's request is the mod's own).
// The terminal's cargo delivery menu (its state 0x1F) builds that request with 0x1433BD3B0 (dobj, 0, the pieces, the point,
// request): the running orders whose destination is that point (0x1433BA9A0), the pieces given plus Sam's of those orders. (The
// other builder 0x1433BF180 takes resource kind 3 only; the story orders are kind 4: run 20261205-001346.)
// The request (reset 0x1428BA220 sets it up / frees it): +0 the delivery point id (i32), +8 the entries (i32 n, i32 cap, +0x10 the
// array, 0x50 each), +0x18 / +0x20 a second list (the post's), +0x28 / +0x2C the evaluation's count and weight.
// An entry (0x143396620 copies one): +0 the order's key (u64, the order id), +0x10 its pieces (i32 n, +0x18 the array, 0x18 each:
// +8 the DSBaggage2, +0x17 the piece's flags: bit 0 selected), +0x3C / +0x40 / +0x42 set by the deliverability check 0x1433AC120
// when every piece the order wants is there, +0x44 / +0x4A a partial delivery. The evaluation runs only entries with +0x40 or +0x44.
constexpr std::uintptr_t kMissionSystem = 0x147C0AFF8, kMgrGlobal = 0x147BF4968;
constexpr std::uintptr_t kMsDelivery = 0x68, kMsQueues = 0x814F0;
constexpr std::uintptr_t kEval = 0x1433B28E0;   // void (dobj, request*, u8): marks the selected pieces delivered, notifies, queues success
constexpr std::uintptr_t kBuild = 0x1433BD3B0;  // void (dobj, i32 mode 0, list* pieces, i32 point, request*): the terminal's request
constexpr std::uintptr_t kPost = 0x1433B5ED0;   // void (dobj, request*): deletes the pieces the evaluation marked delivered
constexpr std::uintptr_t kReset = 0x1428BA220;  // void (request*): frees and resets a request
// After the evaluation the game holds the delivery open in the mission system's lists (MS+0x81520 the orders it completed, +0x81540
// the pieces it took, deleted later): the terminal's result screen (0x143200BC0) then calls, per completed order, 0x1433B79D0 (or
// 0x1433B8C80 in the other game mode, its +0x3F8 bit 15): it takes the order out of +0x81520 and queues its success event (+0x814F0,
// kind 1), which the mission system's own update (0x1433C3AA0 -> 0x1433B1750) runs next frame; leaving the terminal (0x1434030D0)
// then empties +0x81520 (0x1433A1760) and +0x81530 (0x1433A1500) and deletes the pieces taken (0x1433B55E0: DeleteBaggage each).
// The save processor 0x14341C350 drops every save while any of those lists is not empty (0x1434204B0; run 20261205-005437), so
// the host's delivery ends the way the terminal does, right after the post.
constexpr std::uintptr_t kFinish = 0x1433B79D0;   // u8 (MS, u64 order key, u8, u8): the result screen's order success
constexpr std::uintptr_t kFinishB = 0x1433B8C80;  // the same in the other game mode
constexpr std::uintptr_t kDropDone = 0x1433A1760, kDropDeferred = 0x1433A1500, kDeleteTaken = 0x1433B55E0;  // void (MS): the terminal's leave
constexpr std::uintptr_t kPointFilter = 0x1433BAB07;  // the builder's orders at a point (0x1433BA9A0): the destination's point id
constexpr std::uintptr_t kReqN = 8, kReqEntries = 0x10, kEntryStride = 0x50, kEntryPieceN = 0x10, kEntryPieces = 0x18, kEntrySel = 0x40,
                         kEntryPart = 0x44, kPieceStride = 0x18, kPieceBag = 8, kPieceFlags = 0x17;
constexpr std::uintptr_t kResKind = 0x48, kVfDest = 0xD0, kVfPoint = 0x90;  // the order resource; its destination's point id
// DSBaggage2 (handover.cpp's verified fields): [0x147BF4968] + 0x20 + i * 0x240; +0x21 in use, +0x28 the list item (+0x34 NameCode),
// +0xA0 the point it was delivered to (-1: none), +0xB0 the order, +0x204 flags (0x80 delivered).
constexpr std::uintptr_t kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kLiCode = 0x34, kMission = 0xB0, kBagFlags = 0x204;
constexpr unsigned kBagMax = 7832;
constexpr std::uint32_t kBagDelivered = 0x80;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kEval, "4C 8B DC 56 48 81 EC 30 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 8B F2 49 89 5B 08 32 DB "
            "49 89 6B 18 49 89 7B 20 48 8D B8 20 15 08 00", "delivery evaluation 0x1433B28E0"},
    {kBuild, "48 89 5C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 90 08 FF FF B8 70 F8 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? "
             "48 33 C4 48 89 85 40 F7 00 00", "the terminal's delivery request builder 0x1433BD3B0"},
    {kPointFilter, "80 79 46 06 74 64 8B 41 74 C1 E8 0A 24 01 74 0E 48 8B 01 FF 90 D0 00 00 00 48 85 C0 74 26 48 8B 0B 48 85 C9 74 44 48 8B 01 "
                   "FF 90 D0 00 00 00 48 85 C0 74 36 48 8B 10 48 8B C8 FF 92 90 00 00 00 3B C5",
     "the builder's orders at a point 0x1433BAB07 (the resource's destination +0xD0, its point id +0x90)"},
    {kPost, "40 53 56 57 48 83 EC 20 48 8B 72 10 48 63 42 08 4C 89 74 24 48 4C 89 7C 24 50 4C 8B FA 4C 8D 34 80 49 C1 E6 04 4C 03 F6",
     "delivery post 0x1433B5ED0"},
    {kReset, "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 41 56 48 83 EC 20 48 8B 69 10 45 33 F6 48 8B D9 41 8B F6 44 39 71 08 7E 2A",
     "delivery request reset 0x1428BA220"},
    {kFinish, "48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 30 48 8B C2 BF 00 00 00 00 48 C1 E8 3E 8B EF A8 01 45 0F B6 F1 41 0F B6 C0 "
              "48 8B DA 0F 44 E8", "the result screen's order success 0x1433B79D0"},
    {kFinishB, "48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8B C2 BB 00 00 00",
     "the result screen's order success (other mode) 0x1433B8C80"},
    {kDropDone, "40 53 48 83 EC 20 48 8B D9 48 8B 89 28 15 08 00 E8 ?? ?? ?? ?? 33 C0 48 89 83 20 15 08 00", "the terminal's leave: completed orders 0x1433A1760"},
    {kDropDeferred, "40 53 48 83 EC 20 48 8B D9 48 8B 89 38 15 08 00 E8 ?? ?? ?? ?? 33 C0 48 89 83 30 15 08 00", "the terminal's leave: deferred orders 0x1433A1500"},
    {kDeleteTaken, "48 89 5C 24 10 48 89 6C 24 18 56 41 56 41 57 48 83 EC 20 48 63 81 40 15 08 00 45 33 FF 48 8B 99 48 15 08 00 48 8B E9",
     "the terminal's leave: the pieces taken deleted 0x1433B55E0"},
};
// Round 50 (r14, Discord "likes receipt"): the results manager the order's completion pushes its result record to (0x143348F70 ->
// 0x143241290 = [UISystem + 0x288] -> 0x143245CB0; +0x48 the count, +0x50 the array), read only. UISystem: the global 0x147C00128
// (read directly as native_ui does; its getter 0x1430125A0 raises the game's fatal error when it is null).
constexpr std::uintptr_t kResultsGetter = 0x143241290, kResultsPush = 0x143245CB0, kUiGetter = 0x1430125A0, kUiGlobalLoad = 0x1430125B9,
                         kUiGlobal = 0x147C00128;
constexpr std::uintptr_t kUiResults = 0x288, kResultsN = 0x48, kResultsArr = 0x50;
constexpr Site kResultSites[] = {
    {kResultsGetter, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 80 88 02 00 00 48 83 C4 28 C3", "the results manager getter 0x143241290 (UISystem + 0x288)"},
    {kResultsPush, "48 89 74 24 18 57 48 83 EC 20 48 8B 02 48 8B F9 48 8B CA 48 8B F2 FF 50 10", "the results manager's push 0x143245CB0"},
};

using FnEval = void (*)(std::uintptr_t, std::uintptr_t, std::uint8_t);
using FnBuild = void (*)(std::uintptr_t, std::int32_t, void*, std::int32_t, std::uintptr_t);
using FnPost = void (*)(std::uintptr_t, std::uintptr_t);
using FnReset = void (*)(std::uintptr_t);
using FnFinish = std::uint8_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t, std::uint8_t);
using FnMs = void (*)(std::uintptr_t);
// r16 (B3, delivery_lost=3): the game's own piece-taken handler (its first pick-up 0x142C71E60 calls it; the load paths with
// counted 0): void (MS, DSBaggage2*, u8 counted). For a local lost piece (+0x204 0x400000, 0x800000 clear) whose +0xB0 is 0 it
// makes the dynamic lost-cargo order keyed by the piece's cargo id (+0x18, bit 61: 0x14345FA70 finds its destination,
// 0x1433CBEB0 / 0x1433D18C0 register it, 0x1433B80A0 queues its start, +0xB0 = +0xB8 = the id, +0x204 |= 0x80000); with +0xB0
// set it makes nothing (static read, critique C17), so a later pick-up by him never makes a second order. Online pieces
// (0x800000) and +0x204 0x2000000 (the online owner's like path) are never passed to it (LostPieceCheck). Its own SRW lock
// MS+0x98: called on the game thread from the mod's tick, never inside the mission update. Kept out of kSites: a mismatch
// turns only delivery_lost=3's job off (the fallback shows his piece), not the whole delivery.
constexpr std::uintptr_t kLostMake = 0x1433AF510;
constexpr const char* kLostMakeSig = "40 55 56 57 48 81 EC B0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 90 00 00 00 48 8B F2 B8 58 02 00 00 41 0F B6 F8 48 8B E9";
using FnLostMake = void (*)(std::uintptr_t, std::uintptr_t, std::uint8_t);
int g_lost_sites = -1;  // -1 not checked, 0 failed, 1 ok
bool LostSitesOk() {
    if (g_lost_sites < 0) g_lost_sites = mem::CodeMatches(A(kLostMake), kLostMakeSig) ? 1 : 0;
    return g_lost_sites == 1;
}
bool LostMakeRaw(std::uintptr_t ms, std::uintptr_t bag) noexcept {
    __try {
        reinterpret_cast<FnLostMake>(A(kLostMake))(ms, bag, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        gate::ResetMirroring("delivery: the lost-cargo order");
        return false;
    }
}
const char* RoleName();
// r23 (a tester's host crashed at ds.exe+0x3250844 on his results screen): the completion pushes a result record (vtable
// 0x143E900E8) with a raw pointer to the order (+0x40). A lost job's order is completed with no terminal open, so the game frees it
// in the same update ([0x147C0D6C0]+0x58 bit 0 clear at 0x14334A18D) and the record is left with an emptied order: his next
// results screen reads its description without a check. So the record of a lost job's order (its key armed by LostExec) is not pushed
// at all. Every other record goes on. The record is not freed: the game's own early return in the push
// (its +0x210 is 0) leaves it the same way, and nothing else keeps the pointer.
constexpr std::uintptr_t kRecVt = 0x143E900E8, kGroupVt = 0x143E90110, kRecDtor = 0x143244EB0, kRecOrder = 0x40, kOrderKey = 0x38;
using FnPush = std::uintptr_t (*)(std::uintptr_t, std::uintptr_t);
FnPush o_push = nullptr;
bool g_push_hook = false;
std::atomic<bool> g_push_drop{true};  // the dev op's control run turns it off
D::LostRecordKeys g_rec_keys;
std::uint32_t g_rec_load = 0;  // the world (coop::WorldReady's load counter) the keys were armed in
std::atomic<unsigned> g_rec_dropped{0};
std::uintptr_t H_Push(std::uintptr_t mgr, std::uintptr_t rec) {
    if (g_push_drop && g_rec_keys.Any()) {
        std::uintptr_t vt = 0, order = 0;
        std::uint64_t key = 0;
        const bool read = mem::Rd(rec, vt) && vt == A(kRecVt) && mem::Rd(rec + kRecOrder, order) && order && mem::Rd(order + kOrderKey, key);
        if (g_rec_keys.Take(read, key)) {
            ++g_rec_dropped;
            return 0;
        }
    }
    return o_push(mgr, rec);
}
// His (or her sandbox's) lost-cargo order for piece `bag` made by the game's own handler; false: refused or a fault.
// r16 fixer (review): 0x1433AF510 takes the mission system's SRW lock (MS+0x98) before it reads through the piece's +0x28 item
// and its destination: a fault inside would leave that lock held (the game thread hangs on its next take), and the game's VEH
// reports a first-chance fault anyway. So the piece is checked again right before the call (same tick, mem::Rd only): its item
// pointer readable, its cargo id the lost id just checked, its order key still 0. A caught fault turns delivery_lost=3's game
// call off for the rest of the session (g_lost_sites 0: no second call can stack on a lock that may be held).
bool LostMake(std::uintptr_t bag, std::uint64_t cid) {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms || !bag || !D::IsLostKey(cid)) return false;
    std::uintptr_t li = 0;
    std::uint8_t probe = 0;
    std::uint64_t id = 0, key = 1;
    if (!mem::Rd(bag + kItem, li) || !li || !mem::Rd(li, probe) || !mem::Rd(bag + 0x18, id) || id != cid || !mem::Rd(bag + kMission, key) || key != 0) {
        Log("[dlv] %s: the lost-cargo order NOT made: the piece changed right before the call (item 0x%llX, cargo id 0x%llX, order key 0x%llX)", RoleName(),
            static_cast<unsigned long long>(li), static_cast<unsigned long long>(id), static_cast<unsigned long long>(key));
        return false;
    }
    bool ok = false;
    {
        gate::ScopeMirroring sm;
        ok = LostMakeRaw(ms, bag);
    }
    if (!ok) {
        g_lost_sites = 0;
        Log("[dlv] %s: the game's lost-cargo order handler 0x1433AF510 FAULTED (caught): its mission lock may be held: delivery_lost=3's game call is OFF for "
            "this session (the fallback shows his piece)", RoleName());
    }
    return ok;
}
FnEval o_eval = nullptr;

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
D::Gate g_gate = D::Gate::off_solo;
bool g_on = false, g_sites_ok = false, g_hook = false;
char g_local[64] = {};  // this player's name (session.ini player_name)
unsigned g_rx = 0, g_rx_bad = 0, g_tx = 0, g_tx_fail = 0, g_lines = 0, g_old_peer = 0, g_exec = 0, g_exec_fault = 0;
// guest
D::Pendings g_pend;
std::uint32_t g_id_base = 0, g_id_counter = 0;
D::Req g_last_req;
bool g_have_last = false;
unsigned g_filtered = 0, g_filter_fault = 0, g_queue_lost = 0, g_eval_skipped = 0;
bool g_dev_eval = false;  // the guest's dev op 2 runs her terminal path now (its refusals go out as dev requests)
struct Refusal {
    bool dev = false;
    bool deselected = false;  // round 43 review fix: her proxy sat in another order's entry: only deselected there (no request)
    std::uint16_t sid = 0;
    std::uint32_t idx = 0, code = 0, point = 0xFFFFFFFFu;
    std::uint32_t order = 0;  // the entry's order (its key at +0): sent as the request's order, checked on the host
    std::uint64_t key = 0;
};
constexpr unsigned kQueue = 8;
Refusal g_q[kQueue];
unsigned g_q_n = 0;  // the detour runs on the game thread (the terminal's state machine), like Tick
// host
D::Ledger g_ledger;
struct Job {
    bool on = false, taken = false;
    std::uint32_t dlv = 0;
    D::Req req;
    double t_taken = 0;
    bool wait_logged = false, cleaned = false, clean_logged = false;
    std::uint64_t mission = 0;
    // round 50 (r14): his likes counter and the results list before the delivery (the probe; delivery_likes_show)
    bool likes_ok = false, res_ok = false;
    std::int64_t likes_before = 0;
    std::int32_t res_before = 0;
    // r15 B3 (delivery_group): her group (DLV2): his pieces held for her, delivered in one request with his Sam's of that order
    bool group = false;
    D::Dlv2 g;
    unsigned nb = 0;
    int slots[D::kGroupMax] = {};
    std::uint16_t sids[D::kGroupMax] = {};
    double t_accept = 0;
    unsigned done = 0;
};
bool g_group = false;   // r15 B3: delivery_group=1 here (and the delivery on)
int g_lost_mode = 0;    // r15 B3: delivery_lost (0 / 2)
bool g_likes_show = false;  // round 50: delivery_likes_show=1 (session.ini)
int g_res_sites = -1;       // the results manager's byte checks (-1 not checked)
bool CreditTakes();         // round 50: the host takes CRD1 (below)
Job g_job;
unsigned g_completed = 0, g_delivered = 0, g_refused = 0, g_failed = 0;
unsigned g_g_rx = 0, g_g_run = 0, g_g_refused = 0, g_job_timeouts = 0;  // r15 B3 (host): groups received / run / refused; jobs dropped
// r16 (B3, delivery_lost=3; the host): his game delivers his held piece for her sandbox delivery of her copy (her GONE
// "delivered in her sandbox"; world_cargo.cpp OnGoneMsg queues it). One lost job at a time, on the job slot DLV1 / DLV2 use (a
// FIFO of 8, once per GONE: delivery_rules.hpp LostQueue); g_lr is the running one.
D::LostQueue g_lostq;
struct LostRun {
    bool on = false;
    D::LostJob j;
    int phase = 0;  // 0 the checks and his order, 1 his order running, 2 his piece taken: the leave and his order's completion watched
    double t_made = 0;
    std::uint64_t key = 0;
    bool made_here = false, wait_logged = false;
    D::LostGate waited = D::LostGate::run;
    Job w;  // the watch (the terminal's leave, the Likes): RunJob's fields
    unsigned rec0 = 0;       // r23: g_rec_dropped before his game's completion
    std::uint32_t load = 0;  // r23: the world it was delivered in (coop::WorldReady's load counter)
};
LostRun g_lr;
unsigned g_lost_started = 0, g_lost_delivered = 0, g_lost_completed = 0, g_lost_fell = 0, g_lost_made = 0, g_lost_gone = 0;
D::LostWhy g_lost_last = D::LostWhy::ok;
bool LostBusy() noexcept { return g_lr.on; }

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

void PostLine(const char* line) {
    const bool q = nativeui::Post(line);
    ++g_lines;
    Log("[dlv] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}
void PeerName(char* out, std::size_t cap) {
    out[0] = 0;
    link::PeerName(out, cap, nullptr, nullptr);
}

// ---------------------------------------------------------------- reads
struct Piece {
    bool read = false;
    std::uintptr_t bag = 0;
    std::uint8_t use = 0;
    std::uint32_t code = 0, flags = 0;
    std::uint64_t mission = 0;
};
std::uintptr_t Mgr() { return mem::Q(A(kMgrGlobal)); }
bool ReadPiece(int idx, Piece& p) {
    p = Piece{};
    const std::uintptr_t mgr = Mgr();
    if (!mgr || idx < 0 || static_cast<unsigned>(idx) >= kBagMax) return false;
    p.bag = mgr + kArray + kStride * static_cast<unsigned>(idx);
    const std::uintptr_t li = mem::Q(p.bag + kItem);
    p.read = mem::Rd(p.bag + kUse, p.use) && mem::Rd(p.bag + kMission, p.mission) && mem::Rd(p.bag + kBagFlags, p.flags) && li && mem::Rd(li + kLiCode, p.code);
    return p.read;
}
// +0xA0: the point a piece was delivered to (-1 none).
int DeliveredPoint(const Piece& p) {
    std::int32_t v = -1;
    if (p.read && p.bag) mem::Rd(p.bag + 0xA0, v);
    return v;
}
// r16 (B3): the piece at `idx` for delivery_lost=3's checks (dlvrules::LostPieceCheck): +0x21, the NameCode, +0x204, +0x18 the
// cargo id, +0xB0 the order key, +0xC4 its type. `want` 0: any NameCode.
bool ReadLostIn(int idx, std::uint32_t want, D::LostPieceIn* in, Piece* p) {
    *in = D::LostPieceIn{};
    if (!ReadPiece(idx, *p)) return false;
    in->use = p->use != 0, in->code = p->code, in->want_code = want ? want : p->code, in->flags = p->flags, in->mission = p->mission;
    in->read = mem::Rd(p->bag + 0x18, in->cid) && mem::Rd(p->bag + 0xC4, in->type);
    return in->read;
}
// The baggage index of a DSBaggage2 pointer (-1: not one of the manager's slots).
int IndexOf(std::uintptr_t mgr, std::uintptr_t bag) {
    if (!mgr || bag < mgr + kArray) return -1;
    const std::uintptr_t off = bag - (mgr + kArray);
    if (off % kStride || off / kStride >= kBagMax) return -1;
    return static_cast<int>(off / kStride);
}

// Round 50 (r14): the results manager (byte-checked once: its getter, its push, the UISystem global), its count and newest entry.
std::uintptr_t ResultsMgr() {
    if (g_res_sites < 0) {
        g_res_sites = 1;
        for (const Site& s : kResultSites)
            if (!mem::CodeMatches(A(s.va), s.sig)) g_res_sites = 0;
        if (g_res_sites && (mem::RipTarget(A(kResultsGetter + 4), 1, 5) != A(kUiGetter) || mem::RipTarget(A(kUiGlobalLoad), 3, 7) != A(kUiGlobal))) g_res_sites = 0;
        if (!g_res_sites) Log("[dlv] %s: the results manager's byte checks FAILED: the result record is not read (the likes counter still is)", RoleName());
    }
    if (g_res_sites != 1) return 0;
    const std::uintptr_t ui = mem::Q(A(kUiGlobal));
    return ui ? mem::Q(ui + kUiResults) : 0;
}
// r23: the detour on the push, for the host's lost jobs. ResultsMgr's own byte check of the push runs first (cached): it would read
// our jump afterwards.
bool HookPush() {
    ResultsMgr();
    if (g_res_sites != 1 || mem::Q(A(kRecVt)) != A(kRecDtor)) {
        Log("[dlv] host: the result record's byte checks FAILED: delivery_lost=3's game call is OFF (his held piece shows again)");
        return false;
    }
    void* target = reinterpret_cast<void*>(A(kResultsPush));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_Push), reinterpret_cast<void**>(&o_push));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[dlv] host: the detour on the results manager's push 0x143245CB0 failed (%s): delivery_lost=3's game call is OFF (his held piece shows again)",
            MH_StatusToString(st));
        return false;
    }
    Log("[dlv] host: a lost job leaves no result record (the detour on the results manager's push 0x143245CB0 is in)");
    return true;
}
bool ReadResults(std::int32_t* n, std::uintptr_t* newest) {
    const std::uintptr_t rm = ResultsMgr();
    std::int32_t c = 0;
    if (!rm || !mem::Rd(rm + kResultsN, c) || c < 0 || c > 4096) return false;
    *n = c;
    if (newest) {
        const std::uintptr_t arr = mem::Q(rm + kResultsArr);
        *newest = c > 0 && arr ? mem::Q(arr + 8ull * static_cast<unsigned>(c - 1)) : 0;
    }
    return true;
}
// A result record's likes: its bonus (+0x80) plus its evaluation copy's sum (0x1433AAF50's rule; delivery_rules.hpp EvalLikes).
bool RecordLikes(std::uintptr_t rec, long long* likes, long long* bonus_out) {
    std::int64_t bonus = 0;
    std::uint8_t cnt = 0;
    if (!rec || !mem::Rd(rec + D::kRecBonus, bonus) || !mem::Rd(rec + D::kRecEval + D::kEvalCountAt, cnt) || cnt > D::kEvalMax) return false;
    std::int32_t ev[D::kEvalMax] = {};
    for (unsigned i = 0; i < cnt; ++i)
        if (!mem::Rd(rec + D::kRecEval + D::kEvalStride * i + D::kEvalLikesAt, ev[i])) return false;
    *likes = D::EvalLikes(ev, cnt) + bonus;
    if (bonus_out) *bonus_out = bonus;
    return true;
}

// The order's delivery point (its resource's destination; the builder's own filter calls) and its state.
// r15 B3 (F13): the vtables are read with mem::Rd; only the game's own virtual calls run under __try.
std::uintptr_t CallObj(std::uintptr_t fn, std::uintptr_t self) noexcept {
    __try {
        return reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fn)(self);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool CallU32(std::uintptr_t fn, std::uintptr_t self, std::uint32_t* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uint32_t (*)(std::uintptr_t)>(fn)(self);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallDest(std::uintptr_t res, std::uint32_t* point, std::uintptr_t* obj_out = nullptr) noexcept {
    const std::uintptr_t vt = Rv<std::uintptr_t>(res);
    const std::uintptr_t f1 = vt ? Rv<std::uintptr_t>(vt + kVfDest) : 0;
    if (!f1) return false;
    const std::uintptr_t obj = CallObj(f1, res);
    if (!obj) return false;
    if (obj_out) *obj_out = obj;
    const std::uintptr_t vt2 = Rv<std::uintptr_t>(obj);
    const std::uintptr_t f2 = vt2 ? Rv<std::uintptr_t>(vt2 + kVfPoint) : 0;
    return f2 && CallU32(f2, obj, point);
}
struct Order {
    bool read = false, point_ok = false;
    std::uint16_t attempt = 0, kind = 0;
    std::uint8_t ostate = 0;
    std::uint32_t point = 0xFFFFFFFFu;
};
// The byte checks (Install's on a host or guest with the delivery on; a solo game's op 3 checks them when first asked).
int g_sites = -1;  // -1 not checked, 0 failed, 1 ok
bool SitesOk() {
    if (g_sites < 0) {
        g_sites = 1;
        for (const Site& s : kSites)
            if (!mem::CodeMatches(A(s.va), s.sig)) g_sites = 0;
    }
    return g_sites == 1;
}
// The pieces of an order in this world (in use, not delivered): the slots whose +0xB0 is that order's key.
int OrderPieces(std::uint64_t mission) {
    const std::uintptr_t mgr = Mgr();
    if (!mgr || !mission) return 0;
    int n = 0;
    for (unsigned i = 0; i < kBagMax; ++i) {
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0;
        std::uint64_t m = 0;
        std::uint32_t f = 0;
        if (mem::Rd(b + kUse, use) && use && mem::Rd(b + kMission, m) && m == mission && mem::Rd(b + kBagFlags, f) && !(f & kBagDelivered)) ++n;
    }
    return n;
}
// The order's delivery point: its resource's destination's point id (the builder's own calls, 0x1433BAB30 / 0x1433BAB41; any
// resource kind: +0x48 is logged only). No destination: no terminal delivers the order (a story scene of its own takes it).
void ReadKindPoint(std::uintptr_t res, Order& o) {
    if (!res) return;
    mem::Rd(res + kResKind, o.kind);
    if (SitesOk()) o.point_ok = CallDest(res, &o.point);
}
Order OrderNow(std::uint64_t id) {
    Order o;
    story::InfoView v;
    if (!id || !story::MissionInfoOf(id, &v) || !v.info) return o;
    o.read = true, o.attempt = v.state, o.ostate = v.order_state;
    ReadKindPoint(v.res, o);
    return o;
}
// The orders the builder looks at (0x1433BA9A0 copies them): [MS+0x66758], 2495 DSMissionInfo pointers (+0 the resource, +0x2A
// the order state, +0x2C the attempt (4 running), +0x38 the key). Every running order with its delivery point. Logged.
unsigned ListRunning() {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return 0;
    unsigned shown = 0;
    for (unsigned i = 0; i < 2495; ++i) {
        const std::uintptr_t info = mem::Q(ms + 0x66758 + 8ull * i);
        std::uint16_t attempt = 0;
        std::uint64_t key = 0;
        if (!info || !mem::Rd(info + 0x2C, attempt) || attempt != 4 || !mem::Rd(info + 0x38, key) || !key) continue;
        std::uint8_t ostate = 0;
        mem::Rd(info + 0x2A, ostate);
        Order o;
        ReadKindPoint(mem::Q(info), o);
        char name[96] = "";
        story::MissionName(key, name, sizeof(name));
        Log("[dlv] %s:   running order %llu (%s): state %u, resource kind %u, delivery point %d", RoleName(), static_cast<unsigned long long>(key),
            name[0] ? name : "no name read", ostate, o.kind, o.point_ok ? static_cast<int>(o.point) : -1);
        ++shown;
    }
    return shown;
}

// ---------------------------------------------------------------- one delivery through the game's terminal path
struct PieceList {  // the builder's piece list: {i32 n, i32 cap, T* data}
    std::int32_t n = 0, cap = 0;
    std::uintptr_t* data = nullptr;
};
struct ExecOut {
    int stage = 0;  // 1 built, 2 evaluated, 3 posted, 4 reset
    bool fault = false, entry = false, sel = false, part = false, taken = false;
    bool unread = false;  // r15 B3: a read of the request failed (nothing evaluated)
    std::uint8_t any = 0;
    unsigned entries = 0, others = 0, other_pieces = 0, deselected = 0, others_taken = 0;
    bool wants_more = false;  // the order's entry holds pieces besides the given ones (this Sam's own of that order, added by the builder)
    int elsewhere = 0;        // pieces of that order in this world outside the request (the order's completion would delete them)
    unsigned selected_more = 0;  // joined pieces the mod selected (the builder adds them unselected)
    unsigned given = 0, taken_n = 0;  // r15 B3: the pieces given to the builder, and how many of them the evaluation took
    struct Ent {
        std::uint64_t key = 0;
        int pieces = 0;
        bool has = false;
        std::uint8_t sel = 0, part = 0;
    } ent[4];
    std::uint32_t flags_after = 0;
};
alignas(16) std::uint8_t g_req[0x80];
std::int32_t g_build_mode = 0;  // r15 B3: the builder's second argument (0: the orders running at the point; 1: dev op 5's probe)
std::uintptr_t g_bag_slots[D::kGroupMax];
bool Given(const std::uintptr_t* bags, unsigned nb, std::uintptr_t b) noexcept {
    for (unsigned k = 0; k < nb; ++k)
        if (bags[k] == b) return true;
    return false;
}
// The request at `point` for the pieces `bags` (the builder adds the orders' pieces on this Sam too: every other entry is taken out
// first), the evaluation (through the detour on the guest), the post, the reset. `join`: every piece in the order's entry is
// delivered with the given ones (her group on the host since r15 B3; the guest's dev op; the host's dev-only proof); else an
// entry with other pieces is not evaluated. `part`: a partial entry (+0x44) is evaluated too. r15 B3 (F13): every read with mem::Rd
// and every write with WriteProcessMemory; only the game calls run under the caller's __try.
void ExecRaw(std::uintptr_t dobj, const std::uintptr_t* bags, unsigned nb, std::uint32_t point, std::uint64_t key, bool join, bool part, int order_total, ExecOut* o) {
    const std::uintptr_t req = reinterpret_cast<std::uintptr_t>(g_req);
    std::memset(g_req, 0, sizeof(g_req));
    reinterpret_cast<FnReset>(A(kReset))(req);
    nb = nb > D::kGroupMax ? D::kGroupMax : nb;
    for (unsigned k = 0; k < nb; ++k) g_bag_slots[k] = bags[k];
    o->given = nb;
    PieceList list;
    list.n = static_cast<std::int32_t>(nb), list.cap = static_cast<std::int32_t>(nb), list.data = g_bag_slots;
    reinterpret_cast<FnBuild>(A(kBuild))(dobj, g_build_mode, &list, static_cast<std::int32_t>(point), req);
    o->stage = 1;
    std::int32_t n = 0;
    std::uintptr_t ent = 0;
    if (!mem::Rd(req + kReqN, n) || !mem::Rd(req + kReqEntries, ent)) o->unread = true, n = 0;
    o->entries = n > 0 ? static_cast<unsigned>(n) : 0;
    std::uintptr_t mine = 0;
    for (int i = 0; i < n && i < 64 && ent; ++i) {
        const std::uintptr_t e = ent + kEntryStride * static_cast<unsigned>(i);
        const std::uint64_t ekey = Rv<std::uint64_t>(e);
        const bool ours = ekey == key;
        const int pn = Rv<std::int32_t>(e + kEntryPieceN);
        const std::uintptr_t pp = Rv<std::uintptr_t>(e + kEntryPieces);
        bool has = false;
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t pb = Rv<std::uintptr_t>(pp + kPieceStride * static_cast<unsigned>(j) + kPieceBag);
            if (pb && Given(bags, nb, pb)) has = true;
            else if (ours && pb) ++o->other_pieces;  // a cargo slot of the order without a piece in this world (0) is no piece of his
        }
        const std::uint8_t esel = Rv<std::uint8_t>(e + kEntrySel), epart = Rv<std::uint8_t>(e + kEntryPart);
        if (i < 4) {
            ExecOut::Ent& d = o->ent[i];
            d.key = ekey, d.pieces = pn, d.has = has, d.sel = esel, d.part = epart;
        }
        if (ours && has) {
            mine = e;
            o->entry = true;
            o->sel = esel != 0;
            o->part = epart != 0;
        } else {
            W8(e + kEntrySel, 0);
            W8(e + kEntryPart, 0);
            ++o->others;
        }
    }
    // The order's entry, full (+0x40) or partial (+0x44, the game's own partial delivery), is run only when the given pieces are its
    // only ones, or with `join` (every piece of his in it delivered with hers). Never with pieces of that order elsewhere in his
    // world: the order's completion queues its cargo for deletion (0x143348F70 -> MS+0x81540 -> 0x1433B55E0 deletes every piece of
    // the order).
    bool run = false;
    if (mine && (o->sel || (o->part && part))) {
        o->wants_more = o->other_pieces > 0;
        const int pn = static_cast<int>(o->other_pieces) + static_cast<int>(nb);  // the pieces of this world in the entry
        o->elsewhere = order_total > pn ? order_total - pn : 0;
        run = (join || !o->wants_more) && o->elsewhere == 0;
        // The builder adds his other pieces unselected (+0x17 bit 0: the terminal's own piece selection): joined, every one is
        // selected, so the order's completion takes them all (none left for its cargo deletion).
        if (run && join) {
            const std::uintptr_t pp = Rv<std::uintptr_t>(mine + kEntryPieces);
            const int rows = Rv<std::int32_t>(mine + kEntryPieceN);  // every row, the empty cargo slots too (pn counts pieces)
            for (int j = 0; j < rows && j < 64 && pp; ++j) {
                const std::uintptr_t pe = pp + kPieceStride * static_cast<unsigned>(j);
                if (!Rv<std::uintptr_t>(pe + kPieceBag)) continue;  // a cargo slot without a piece: never selected
                const std::uint8_t f = Rv<std::uint8_t>(pe + kPieceFlags);
                if (!(f & 1) && W8(pe + kPieceFlags, static_cast<std::uint8_t>(f | 1))) ++o->selected_more;
            }
        }
    }
    if (run) {
        reinterpret_cast<FnEval>(A(kEval))(dobj, req, 0);
        o->stage = 2;
        o->flags_after = nb ? Rv<std::uint32_t>(bags[0] + kBagFlags) : 0;
        for (unsigned k = 0; k < nb; ++k) o->taken_n += (Rv<std::uint32_t>(bags[k] + kBagFlags) & kBagDelivered) ? 1u : 0u;
        o->taken = nb && o->taken_n == nb;
        const int pn = Rv<std::int32_t>(mine + kEntryPieceN);
        const std::uintptr_t pp = Rv<std::uintptr_t>(mine + kEntryPieces);
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t other = Rv<std::uintptr_t>(pp + kPieceStride * static_cast<unsigned>(j) + kPieceBag);
            if (other && !Given(bags, nb, other) && (Rv<std::uint32_t>(other + kBagFlags) & kBagDelivered)) ++o->others_taken;
        }
        reinterpret_cast<FnPost>(A(kPost))(dobj, req);
        o->stage = 3;
    }
    reinterpret_cast<FnReset>(A(kReset))(req);
    o->stage = 4;
}
void LogEntries(const ExecOut& e) {
    for (unsigned i = 0; i < e.entries && i < 4; ++i)
        Log("[dlv] %s:   request entry %u: order key %llu, %d piece(s)%s, selected %u, partial %u", RoleName(), i, static_cast<unsigned long long>(e.ent[i].key),
            e.ent[i].pieces, e.ent[i].has ? " (the delivered piece among them)" : "", e.ent[i].sel, e.ent[i].part);
}
// The mission system's six event lists the save processor 0x14341C350 waits on (0x1434204B0: any count > 0 drops a save after
// 120 frames): MS+0x814F0 {i32 n, i32 cap, +8 the array}, then every 0x10. The first holds {order key, u8 kind} pairs (16 bytes:
// 0x1433B80A0 adds kind 1, an order's completion), +0x81520 order keys (8 bytes: the evaluation adds its completed orders).
void QueuesRaw(std::uintptr_t ms, char* out, std::size_t cap) {
    int n[6] = {};
    for (int i = 0; i < 6; ++i) n[i] = Rv<std::int32_t>(ms + kMsQueues + 0x10u * static_cast<unsigned>(i));
    int w = std::snprintf(out, cap, "counts %d %d %d %d %d %d", n[0], n[1], n[2], n[3], n[4], n[5]);
    const std::uintptr_t ev = Rv<std::uintptr_t>(ms + kMsQueues + 8);
    for (int i = 0; i < n[0] && i < 4 && ev && w > 0 && static_cast<std::size_t>(w) < cap; ++i)
        w += std::snprintf(out + w, cap - w, "; event %d: key %llu kind %u", i, static_cast<unsigned long long>(Rv<std::uint64_t>(ev + 0x10u * i)),
                           Rv<std::uint8_t>(ev + 0x10u * i + 8));
    const std::uintptr_t ks = Rv<std::uintptr_t>(ms + kMsQueues + 0x38);
    for (int i = 0; i < n[3] && i < 4 && ks && w > 0 && static_cast<std::size_t>(w) < cap; ++i)
        w += std::snprintf(out + w, cap - w, "; completed key %d: %llu", i, static_cast<unsigned long long>(Rv<std::uint64_t>(ks + 8u * i)));
}
// The terminal's lists (MS+0x81520 / +0x81530 / +0x81540) hold another delivery now (his game at a terminal): the job waits.
bool ListsBusy() noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return true;
    std::int32_t a = 0, b = 0, c = 0;
    if (!mem::Rd(ms + kMsQueues + 0x30, a) || !mem::Rd(ms + kMsQueues + 0x40, b) || !mem::Rd(ms + kMsQueues + 0x50, c)) return true;
    return a != 0 || b != 0 || c != 0;
}
struct SettleOut {
    bool fault = false, listed = false;
    int finished = -1;  // 1 0x1433B79D0 took it, 2 0x1433B8C80 did, 0 neither
    std::int32_t taken_before = 0;
};
// The end the terminal gives a delivery, its first half (its result screen, then its leave's list resets): the order's success
// queued, the order lists emptied (the deletion of the pieces taken waits for the order's completion: CleanStep). Only after a
// delivery of the mod's own that found these lists empty (ListsBusy).
void SettleRaw(std::uintptr_t ms, std::uint64_t key, SettleOut* o) {
    const std::int32_t n = Rv<std::int32_t>(ms + kMsQueues + 0x30);
    const std::uintptr_t ks = Rv<std::uintptr_t>(ms + kMsQueues + 0x38);
    for (std::int32_t i = 0; i < n && i < 4096 && ks; ++i)
        if (Rv<std::uint64_t>(ks + 8u * static_cast<unsigned>(i)) == key) o->listed = true;
    o->taken_before = Rv<std::int32_t>(ms + kMsQueues + 0x50);
    o->finished = 0;
    if (o->listed) {
        if (reinterpret_cast<FnFinish>(A(kFinish))(ms, key, 0, 0)) o->finished = 1;
        else if (reinterpret_cast<FnFinish>(A(kFinishB))(ms, key, 0, 0)) o->finished = 2;
    }
    reinterpret_cast<FnMs>(A(kDropDone))(ms);
    reinterpret_cast<FnMs>(A(kDropDeferred))(ms);
}
bool Settle(std::uint64_t key, SettleOut* o) noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return false;
    __try {
        SettleRaw(ms, key, o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        o->fault = true;
    }
    return true;
}
void Queues(char* out, std::size_t cap) noexcept {
    out[0] = 0;
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return void(std::snprintf(out, cap, "no mission system"));
    QueuesRaw(ms, out, cap);  // r15 B3: reads only (mem::Rd), no __try
}
bool Exec(const std::uintptr_t* bags, unsigned nb, std::uint32_t point, std::uint64_t key, bool join, bool part, int order_total, ExecOut* o) noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    const std::uintptr_t dobj = ms ? mem::Q(ms + kMsDelivery) : 0;
    if (!dobj || !nb) return false;
    __try {  // the game's own builder / evaluation / post / reset (r15 B3: the reads around them are mem::Rd)
        ExecRaw(dobj, bags, nb, point, key, join, part, order_total, o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        o->fault = true;
    }
    return true;
}
bool Exec(std::uintptr_t bag, std::uint32_t point, std::uint64_t key, bool join, bool part, int order_total, ExecOut* o) noexcept {
    return Exec(&bag, 1, point, key, join, part, order_total, o);
}

// ---------------------------------------------------------------- the wire
bool SendRaw(const std::uint8_t* b, std::size_t n, const char* what) {
    if (!n) {
        ++g_tx_fail;
        Log("[dlv] %s: a %s did NOT encode", RoleName(), what);
        return false;
    }
    if (!wcargo::SendBag(b, n, what)) {
        ++g_tx_fail;
        Log("[dlv] %s: a %s was not sent (the partner does not take BAG1 now)", RoleName(), what);
        return false;
    }
    ++g_tx;
    return true;
}
bool SendReq(const D::Req& r) {
    std::uint8_t b[D::kReqSize];
    return SendRaw(b, D::EncodeReq(r, b, sizeof(b)), "BAG1 delivery request");
}
void SendAns(const D::Record& x) {
    if (x.group) {  // r15 B3: her group's answer (BAG1 22)
        D::Dlv2Ans a;
        a.verdict = D::Verdict2Of(x.verdict), a.why = x.why, a.dlv = x.dlv, a.order = x.order, a.likes = x.likes, a.done = x.done;
        std::uint8_t b[D::kDlv2AnsSize];
        if (SendRaw(b, D::EncodeDlv2Ans(a, b, sizeof(b)), "BAG1 group delivery answer"))
            Log("[dlv] host: group delivery #%08X (order %u, %u piece(s) taken, %u Likes): answered %s%s%s", x.dlv, x.order, x.done, x.likes, D::Verdict2Text(a.verdict),
                x.why != D::Why::ok ? ": " : "", x.why != D::Why::ok ? D::WhyText(x.why) : "");
        return;
    }
    D::Ans a;
    a.verdict = x.verdict, a.why = D::WhyForDlv1(x.why), a.dlv = x.dlv, a.sid = x.sid, a.code = x.code, a.order = x.order, a.ostate = x.ostate;
    std::uint8_t b[D::kAnsSize];
    if (SendRaw(b, D::EncodeAns(a, b, sizeof(b)), "BAG1 delivery answer"))
        Log("[dlv] host: delivery #%08X (piece sid %u, NameCode 0x%08X, order %u): answered %s%s%s", x.dlv, x.sid, x.code, x.order, D::VerdictText(x.verdict),
            x.why != D::Why::ok ? ": " : "", x.why != D::Why::ok ? D::WhyText(x.why) : "");
}

void G74(bool host_side, long long likes = -1) {
    char peer[64];
    PeerName(peer, sizeof(peer));
    char line[200];
    if (host_side) D::DeliveredLine(peer, g_local, line, sizeof(line), likes);
    else D::DeliveredLine(g_local, peer, line, sizeof(line));
    PostLine(line);
}

// ---------------------------------------------------------------- the host
// Round 50 (r14): the Likes his game's completion counted for delivery `x` (read only; logged always: the probe), then with
// delivery_likes_show=1 shown: the game's own like-counter pop from the counter before, and her receipt (LIKE kLikeFlagDelivery).
// r16 (B3): `use_record` false for a lost job: a dynamic lost-cargo order's result record is another layout (run
// 20261217-135144 read 6124726100831 from it; run -134834 could not read it): the counter's growth decides.
long long CompletionLikes(std::uint32_t dlv, const Job& j, bool use_record = true) {
    D::LikesSeen s;
    std::int64_t after = 0;
    s.counter_ok = j.likes_ok && likes::ReadCounter(&after);
    s.before = j.likes_before, s.after = after;
    std::int32_t res_after = 0;
    std::uintptr_t newest = 0;
    const bool res = j.res_ok && ReadResults(&res_after, &newest);
    long long rec_likes = 0, bonus = 0;
    s.record_ok = use_record && res && res_after == j.res_before + 1 && RecordLikes(newest, &rec_likes, &bonus);
    s.record = rec_likes;
    D::LikesFrom from = D::LikesFrom::none;
    bool agree = true;
    long long n = D::AwardedLikes(s, &from, &agree);
    // r16 fixer (review): a lost job's Likes are the counter's growth over a few seconds: a batch of other players' likes in that
    // window would be added; a growth past what one lost piece earns shows no count (no pop, no receipt; the line has no number)
    const long long counted = n;
    if (!use_record) n = D::LostLikesShown(n);
    char rec[96];
    if (s.record_ok) std::snprintf(rec, sizeof(rec), "%lld (bonus %lld)", rec_likes, bonus);
    else std::snprintf(rec, sizeof(rec), use_record ? "not read" : "not used (a lost-cargo completion's record)");
    Log("[dlv] host: delivery #%08X: his game's completion awarded %lld like(s) (from %s; the counter %s%lld -> %lld, the result record says %s; the results list "
        "%s%d -> %d%s)%s", dlv, n, D::LikesFromText(from), s.counter_ok ? "" : "NOT read: ", static_cast<long long>(s.before), static_cast<long long>(s.after), rec,
        res ? "" : "NOT read: ", static_cast<int>(j.res_before), static_cast<int>(res_after), res && res_after > j.res_before ? ", left for his next result screen" : "",
        agree ? "" : " (the counter's growth differs: another like in the same frames?)");
    if (counted != n)
        Log("[dlv] host: delivery #%08X: %lld like(s) is more than one lost piece earns (over %lld: another like batch counted in the same seconds?): no count shown",
            dlv, counted, D::kLostLikesMax);
    if (!g_likes_show || n <= 0) return n;
    char why[160];
    likes::ShowCounted(static_cast<unsigned>(n > 0xFFFF ? 0xFFFF : n), s.counter_ok ? s.before : s.after - n, why, sizeof(why));
    const char* no = nullptr;
    if (!likes::SendDeliveryLikes(static_cast<unsigned>(n > 0xFFFF ? 0xFFFF : n), dlv, &no))
        Log("[dlv] host: delivery #%08X: her receipt NOT sent: %s", dlv, no ? no : "?");
    return n;
}

void Finish(D::Record& x, D::Verdict v, D::Why w, std::uint8_t ostate) {
    x.verdict = v, x.why = w, x.ostate = ostate;
    if (v == D::Verdict::completed) ++g_completed;
    else if (v == D::Verdict::delivered) ++g_delivered;
    else if (v == D::Verdict::failed) ++g_failed;
    else if (v == D::Verdict::refused) ++g_refused;
    SendAns(x);
}

void OnReq(const D::Req& r, double now) {
    ++g_rx;
    D::Record* x = nullptr;
    if (g_ledger.Check(r.dlv, r.sid, r.code, r.order, now, &x) == D::LedgerAct::answer_again) {
        Log("[dlv] host: delivery #%08X again (her try %u): answered from his ledger, NOT run again: %s", r.dlv, r.attempt, D::VerdictText(x->verdict));
        SendAns(*x);
        return;
    }
    handover::HoldView h;
    const bool found = handover::HoldOf(r.sid, &h);
    Piece p;
    const bool pr = found && ReadPiece(h.host_slot, p) && p.use && p.code == h.code && cargorules::OrderIdOf(p.mission) == h.order;
    const Order o = found ? OrderNow(h.order) : Order{};
    D::HostIn in;
    in.on = g_on, in.world_ready = coop::WorldReady(nullptr), in.busy = g_job.on || LostBusy();
    in.hold_found = found, in.hold_carried = h.carried, in.hold_code = h.code, in.req_code = r.code, in.hold_order = h.order;
    in.piece_read = pr && (p.flags & kBagDelivered) == 0, in.info_read = o.read, in.ostate = o.ostate, in.running = storyrules::AttemptRunning(o.attempt);
    in.terminal = o.point_ok;
    // Round 43 review fix: a dev request (her `delivery 1` / `2`) runs only where the host's own dev requests would (his dev tools
    // on, his game on a sandboxed save: vehicle_share's rule); on his real save it is refused, nothing of his changes.
    const char* dev_why = nullptr;
    in.dev = (r.flags & D::kReqDev) != 0;
    if (in.dev) dev_why = dev::HostRefusesGuestDev();
    if (in.dev && !dev_why && !automation::SavesRedirected()) dev_why = "refused by the host: this game's saves are not redirected (his real save)";
    in.dev_allowed = in.dev && !dev_why;
    in.req_order = r.order, in.req_point = r.point, in.order_point = o.point_ok ? o.point : 0xFFFFFFFFu;
    const D::Why w = D::DecideDelivery(in);
    Log("[dlv] host: the guest's delivery #%08X (try %u%s): piece sid %u (NameCode 0x%08X, her slot %d, her point %d, her order %u); his hold %s; his piece %s; his order %u: %s "
        "(attempt %u, state %u, kind %u, point %d): %s%s%s%s",
        r.dlv, r.attempt, in.dev ? ", a dev op's" : ", her terminal's", r.sid, r.code, r.her_slot == 0xFFFF ? -1 : r.her_slot,
        static_cast<int>(r.point), r.order, found ? (h.carried ? "open, carried by her" : "open, proxy not made") : "NONE", pr ? "at his slot (on the ground)" : "not read at its slot",
        h.order, o.read ? "read" : "NOT read", o.attempt, o.ostate, o.kind, o.point_ok ? static_cast<int>(o.point) : -1, w == D::Why::ok ? "his game delivers it now" : D::WhyText(w),
        w == D::Why::dev_on_real_save && dev_why ? " (" : "", w == D::Why::dev_on_real_save && dev_why ? dev_why : "", w == D::Why::dev_on_real_save && dev_why ? ")" : "");
    if (w != D::Why::ok) {
        Finish(*x, D::Verdict::refused, w, o.ostate);
        if (D::Retry(w)) x->used = false;  // asked again: run then
        return;
    }
    g_job = Job{};
    g_job.on = true, g_job.dlv = r.dlv, g_job.req = r, g_job.t_accept = now;
    Finish(*x, D::Verdict::accepted, D::Why::ok, o.ostate);
}

// ---------------------------------------------------------------- r15 B3: her group (DLV2) on the host
// His pieces of the order `key` in his world now, sorted against her group: `slots` are his hold slots of the group's sids.
struct HisScan {
    bool read = false;
    D::JoinIn in;
    int total = 0;
};
bool SamPos(double out[3]) {
    game::Entity* e = nullptr;
    game::WorldTransform t{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &t)) return false;
    out[0] = t.pos.x, out[1] = t.pos.y, out[2] = t.pos.z;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
bool DestPos(std::uint64_t order, double pos[3]);
HisScan ScanOrder(std::uint64_t key, const int* slots, unsigned nb) {
    HisScan h;
    const std::uintptr_t mgr = Mgr();
    if (!mgr || !key) return h;
    handover::CarriedView cv[handrules::kMaxHolds];
    const unsigned nc = handover::CarriedNow(cv, handrules::kMaxHolds);
    constexpr unsigned kChunk = 128;
    static std::uint8_t buf[kChunk * kStride];
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        h.read = true;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            const int idx = static_cast<int>(base + j);
            std::uint64_t m = 0;
            std::uint32_t f = 0;
            std::memcpy(&m, b + kMission, 8);
            std::memcpy(&f, b + kBagFlags, 4);
            if (!b[kUse] || m != key || (f & kBagDelivered)) continue;
            ++h.total;
            bool listed = false;
            for (unsigned k = 0; k < nb && !listed; ++k) listed = slots[k] == idx;
            if (listed) continue;
            std::uint64_t holder = 0;
            std::int32_t ent = -1;
            std::memcpy(&holder, b + 0x90, 8);
            std::memcpy(&ent, b + 0xD8, 4);
            bool held_for_her = false;
            for (unsigned k = 0; k < nc && !held_for_her; ++k) held_for_her = cv[k].host_slot == idx;
            if (b[0x80] == 1) ++h.in.on_sam;
            else if (held_for_her) ++h.in.held_unlisted;
            else if (!holder && ent >= 0) ++h.in.ground;
            else ++h.in.other;
        }
    }
    double sam[3] = {}, pt[3] = {};
    if (h.in.on_sam && SamPos(sam) && DestPos(key, pt)) {
        const double dx = sam[0] - pt[0], dy = sam[1] - pt[1], dz = sam[2] - pt[2];
        h.in.sam_near = std::sqrt(dx * dx + dy * dy + dz * dz) <= D::kJoinM;
    }
    return h;
}

void OnDlv2(const D::Dlv2& r, double now) {
    ++g_rx, ++g_g_rx;
    D::Record* x = nullptr;
    const std::uint32_t oid = cargorules::OrderIdOf(r.key);
    if (g_ledger.Check(r.dlv, 0, r.p[0].code, oid, now, &x) == D::LedgerAct::answer_again) {
        Log("[dlv] host: group delivery #%08X again (her try %u): answered from his ledger, NOT run again: %s", r.dlv, r.Attempt(), D::VerdictText(x->verdict));
        SendAns(*x);
        return;
    }
    x->group = true;
    const Order o = OrderNow(r.key);
    D::GroupIn gi;
    gi.on = g_on && g_group, gi.world_ready = coop::WorldReady(nullptr), gi.busy = g_job.on || LostBusy(), gi.kind = r.kind;
    const char* dev_why = nullptr;
    gi.dev = r.Dev();
    if (gi.dev) dev_why = dev::HostRefusesGuestDev();
    if (gi.dev && !dev_why && !automation::SavesRedirected()) dev_why = "refused by the host: this game's saves are not redirected (his real save)";
    gi.dev_allowed = gi.dev && !dev_why;
    gi.info_read = o.read, gi.ostate = o.ostate, gi.running = storyrules::AttemptRunning(o.attempt), gi.terminal = o.point_ok;
    gi.req_point = r.point, gi.order_point = o.point_ok ? o.point : 0xFFFFFFFFu;
    D::Why w = D::DecideGroup(gi);
    // her proxies: his holds, carried by her, the same NameCode and order, his piece read where it lies
    int slots[D::kGroupMax] = {};
    std::uint16_t sids[D::kGroupMax] = {};
    unsigned nb = 0, copies = 0;
    D::JoinIn ji;
    for (unsigned i = 0; i < r.n && i < D::kGroupMax; ++i) {
        if (!r.p[i].sid) {
            ++copies;  // F10: her own kept copy of that cargo (deleted on her side when his game completes the order)
            continue;
        }
        ++ji.listed;
        handover::HoldView hv;
        Piece p;
        const bool ok = handover::HoldOf(r.p[i].sid, &hv) && hv.carried && hv.code == r.p[i].code && hv.order == oid && oid && ReadPiece(hv.host_slot, p) &&
                        p.use && p.code == hv.code && p.mission == r.key && !(p.flags & kBagDelivered);
        if (!ok) {
            Log("[dlv] host: group delivery #%08X: her piece sid %u (NameCode 0x%08X, her slot %d): %s", r.dlv, r.p[i].sid, r.p[i].code,
                r.p[i].slot == 0xFFFF ? -1 : r.p[i].slot, handover::HoldOf(r.p[i].sid, &hv) ? "his hold does not match (not carried, another NameCode or order, or his piece not read)"
                                                                                           : "no hold of his for it");
            continue;
        }
        ++ji.listed_ok;
        slots[nb] = hv.host_slot, sids[nb] = r.p[i].sid, ++nb;
    }
    HisScan hs;
    if (w == D::Why::ok) {
        hs = ScanOrder(r.key, slots, nb);
        hs.in.listed = ji.listed, hs.in.listed_ok = ji.listed_ok;
        w = hs.read ? D::DecideJoin(hs.in) : D::Why::piece_gone;
    }
    char name[96] = "";
    story::MissionName(r.key, name, sizeof(name));
    Log("[dlv] host: the guest's group delivery #%08X (try %u%s, %s): order %llu (%s) at her point %d: %u piece(s) (%u proxy / %u her own copies), %u of his held for "
        "her matched; his order %s (attempt %u, state %u, point %d); his world: %d piece(s) of the order, %u on his Sam (%s), %u on his ground not hers, %u held for her "
        "but not in her group, %u elsewhere: %s%s%s%s",
        r.dlv, r.Attempt(), gi.dev ? ", a dev op's" : ", her terminal's", D::Kind2Text(r.kind), static_cast<unsigned long long>(r.key), name[0] ? name : "no name read",
        static_cast<int>(r.point), r.n, ji.listed, copies, nb, o.read ? "read" : "NOT read", o.attempt, o.ostate, o.point_ok ? static_cast<int>(o.point) : -1, hs.total,
        hs.in.on_sam, hs.in.on_sam ? (hs.in.sam_near ? "at the point: they join" : "AWAY from the point") : "none", hs.in.ground, hs.in.held_unlisted, hs.in.other,
        w == D::Why::ok ? "his game delivers them now" : D::WhyText(w), w == D::Why::dev_on_real_save && dev_why ? " (" : "",
        w == D::Why::dev_on_real_save && dev_why ? dev_why : "", w == D::Why::dev_on_real_save && dev_why ? ")" : "");
    if (w != D::Why::ok) {
        ++g_g_refused;
        Finish(*x, D::Verdict::refused, w, o.ostate);
        if (D::Retry2(w)) x->used = false;  // asked again: run then
        return;
    }
    g_job = Job{};
    g_job.on = true, g_job.dlv = r.dlv, g_job.group = true, g_job.g = r, g_job.nb = nb, g_job.t_accept = now;
    std::memcpy(g_job.slots, slots, sizeof(slots));
    std::memcpy(g_job.sids, sids, sizeof(sids));
    Finish(*x, D::Verdict::accepted, D::Why::ok, o.ostate);
}

// The group's job: his held pieces delivered in one request through the game's own terminal path (the builder adds his Sam's
// pieces of that order: joined, every one selected), then the terminal's own end as for one piece.
void RunGroup(double now, D::Record& x) {
    const D::Dlv2& r = g_job.g;
    const Order o = OrderNow(r.key);
    std::uintptr_t bags[D::kGroupMax] = {};
    unsigned nb = 0;
    for (unsigned k = 0; k < g_job.nb; ++k) {
        handover::HoldView hv;
        Piece p;
        if (!handover::HoldOf(g_job.sids[k], &hv) || hv.host_slot != g_job.slots[k] || !ReadPiece(hv.host_slot, p) || !p.use || p.mission != r.key ||
            (p.flags & kBagDelivered)) {
            g_job.on = false;
            return Finish(x, D::Verdict::refused, D::Why::piece_gone, o.ostate);
        }
        bags[nb++] = p.bag;
    }
    if (!o.point_ok) return g_job.on = false, Finish(x, D::Verdict::failed, D::Why::no_point, o.ostate);
    if (ListsBusy()) {
        if (!g_job.wait_logged) {
            g_job.wait_logged = true;
            char q[400];
            Queues(q, sizeof(q));
            Log("[dlv] host: group delivery #%08X waits: his game holds a delivery of its own open (at a terminal: %s)", r.dlv, q);
        }
        return;
    }
    ExecOut e;
    ++g_exec, ++g_g_run;
    const int total = OrderPieces(r.key);
    g_job.likes_ok = likes::ReadCounter(&g_job.likes_before);
    g_job.res_ok = ReadResults(&g_job.res_before, nullptr);
    const bool called = Exec(bags, nb, o.point, r.key, true, true, total, &e);
    if (e.fault) ++g_exec_fault;
    Log("[dlv] host: group delivery #%08X: %u piece(s) of his held for her (order %llu) at the order's point %u through the game's own path: %s; the request %u entr%s (%u "
        "other order(s) taken out), his order's entry %s%s, %u other piece(s) of his in it (his Sam's: joined, %u selected by the mod); the evaluation %s (%u of the %u "
        "held piece(s) taken, %u other piece(s) of his taken with them); %d piece(s) of that order in his world%s",
        r.dlv, nb, static_cast<unsigned long long>(r.key), o.point, !called ? "NOT called (no delivery object)" : e.fault ? "FAULTED (caught)" : e.unread ? "called, the request NOT read" : "called",
        e.entries, e.entries == 1 ? "y" : "ies", e.others, e.entry ? "built" : "NOT built",
        e.entry ? (e.sel ? ", selected (every piece the order wants)" : e.part ? ", partial (the game's own partial delivery)" : ", NOT selected") : "", e.other_pieces, e.selected_more,
        e.stage >= 2 ? (e.taken ? "took them (delivered)" : "did NOT take every one") : "not run", e.taken_n, nb, e.others_taken, total,
        e.elsewhere ? " (some OUTSIDE the request: not run, the order's completion would delete them)" : " (all in the request)");
    LogEntries(e);
    if (e.stage >= 2) {
        SettleOut so;
        const bool settled = Settle(r.key, &so);
        if (so.fault) ++g_exec_fault;
        char q2[400];
        Queues(q2, sizeof(q2));
        Log("[dlv] host: group delivery #%08X: ended as the terminal ends one: %s; his order %s%s; the lists now: %s", r.dlv,
            !settled ? "NOT run (no mission system)" : so.fault ? "FAULTED (caught)" : "run", so.listed ? "was in the completed list, its success " : "was NOT in the completed list",
            so.listed ? (so.finished == 1 ? "queued (0x1433B79D0)" : so.finished == 2 ? "queued (0x1433B8C80)" : "NOT queued (the game refused it)") : "", q2);
    }
    if (!called || e.fault || e.unread) return g_job.on = false, Finish(x, D::Verdict::failed, D::Why::fault, o.ostate);
    if (!e.entry || (!e.sel && !e.part)) return g_job.on = false, Finish(x, D::Verdict::failed, D::Why::not_deliverable, o.ostate);
    if (e.elsewhere) return g_job.on = false, Finish(x, D::Verdict::failed, D::Why::cargo_elsewhere, o.ostate);
    if (!e.taken) return g_job.on = false, Finish(x, D::Verdict::failed, D::Why::not_taken, o.ostate);
    g_job.taken = true, g_job.t_taken = now, g_job.mission = r.key, g_job.done = e.taken_n + e.others_taken;
    for (unsigned k = 0; k < g_job.nb; ++k) handover::EndForDelivery(g_job.sids[k]);
}

// The job: his piece delivered through the game's own terminal path (game thread, the tick after the request).
void RunGroup(double now, D::Record& x);
void RunJob(double now) {
    D::Record* x = g_ledger.Find(g_job.dlv);
    if (!x) {
        g_job.on = false;
        return;
    }
    // r15 B3 (F11): a job his game could not run in 120 s (his own delivery held the terminal's lists) is dropped: answered failed,
    // nothing of his changed; her accepted delivery ends on that answer (she never gives up after "accepted")
    if (now - g_job.t_accept >= D::kJobMs) {
        ++g_job_timeouts;
        Log("[dlv] host: delivery #%08X: his game did not run it in %.0f s (his own delivery held the terminal's lists): dropped, nothing of his changed", g_job.dlv,
            D::kJobMs / 1000.0);
        g_job.on = false;
        Finish(*x, D::Verdict::failed, D::Why::job_timeout, 0);
        return;
    }
    if (g_job.group) return RunGroup(now, *x);
    const D::Req& r = g_job.req;
    handover::HoldView h;
    Piece p;
    const bool found = handover::HoldOf(r.sid, &h);
    const bool pr = found && ReadPiece(h.host_slot, p) && p.code == h.code && cargorules::OrderIdOf(p.mission) == h.order && !(p.flags & kBagDelivered);
    const Order o = found ? OrderNow(h.order) : Order{};
    if (!found || !pr) return g_job.on = false, Finish(*x, D::Verdict::refused, found ? D::Why::piece_gone : D::Why::no_hold, o.ostate);
    if (!o.point_ok) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::no_point, o.ostate);
    // His own carried pieces of that order join her delivery only in a dev request on a sandboxed hidden-run host (the proof of a
    // multi-piece order's completion path); otherwise an order that wants more than her piece is refused, nothing changes.
    const bool join = (r.flags & D::kReqDev) && dev::Enabled() && !dev::RealSaveRefusal() && automation::SavesRedirected();
    if (ListsBusy()) {
        if (!g_job.wait_logged) {
            g_job.wait_logged = true;
            char q[400];
            Queues(q, sizeof(q));
            Log("[dlv] host: delivery #%08X waits: his game holds a delivery of its own open (at a terminal: %s)", r.dlv, q);
        }
        return;
    }
    ExecOut e;
    ++g_exec;
    const int total = OrderPieces(p.mission);
    // round 50 (r14): his likes counter and the results list before his game's completion (read only; logged at the completion)
    g_job.likes_ok = likes::ReadCounter(&g_job.likes_before);
    g_job.res_ok = ReadResults(&g_job.res_before, nullptr);
    const bool called = Exec(p.bag, o.point, p.mission, join, true, total, &e);
    if (e.fault) ++g_exec_fault;
    Piece after;
    ReadPiece(h.host_slot, after);
    const bool still = after.read && after.use && after.code == h.code && !(after.flags & kBagDelivered);
    Log("[dlv] host: delivery #%08X: his piece sid %u (NameCode 0x%08X, his slot #%d, order %u) at the order's point %u through the game's own path: %s; the request "
        "%u entr%s (%u other order(s) taken out), his order's entry %s%s, %u other piece(s) of his in it%s; the evaluation %s (piece flags 0x%X; %u other piece(s) "
        "of his taken with it); after the post his slot %s (its delivered point %d); %d piece(s) of that order in his world%s",
        r.dlv, r.sid, h.code, h.host_slot, h.order, o.point,
        !called ? "NOT called (no delivery object)" : e.fault ? "FAULTED (caught)" : "called", e.entries, e.entries == 1 ? "y" : "ies", e.others,
        e.entry ? "built" : "NOT built", e.entry ? (e.sel ? ", selected (every piece the order wants)" : e.part ? ", partial (the game's own partial delivery)" : ", NOT selected") : "",
        e.other_pieces,
        e.wants_more ? (join ? " (dev request on a sandboxed host: they join the delivery, selected)" : " (not delivered for him: the delivery is not run)") : "",
        e.stage >= 2 ? (e.taken ? "took the piece (delivered)" : "did NOT take the piece") : "not run", e.flags_after, e.others_taken,
        still ? "still holds his piece" : after.read && after.use && after.code == h.code ? "holds it marked delivered" : "is empty (the piece left his world)",
        DeliveredPoint(after), total, e.elsewhere ? " (some OUTSIDE the request: not run, the order's completion would delete them)" : " (all in the request)");
    LogEntries(e);
    char q[400];
    Queues(q, sizeof(q));
    Log("[dlv] host:   his mission system's lists after the evaluation and the post: %s", q);
    SettleOut so;
    if (e.stage >= 2) {
        const bool settled = Settle(p.mission, &so);
        if (so.fault) ++g_exec_fault;
        char q2[400];
        Queues(q2, sizeof(q2));
        Piece gone;
        ReadPiece(h.host_slot, gone);
        Log("[dlv] host: delivery #%08X: ended as the terminal ends one: %s; his order %s%s; %d order(s) queued for cargo deletion (left for the leave); his slot %s; the lists now: %s", r.dlv,
            !settled ? "NOT run (no mission system)" : so.fault ? "FAULTED (caught)" : "run", so.listed ? "was in the completed list, its success " : "was NOT in the completed list",
            so.listed ? (so.finished == 1 ? "queued (0x1433B79D0)" : so.finished == 2 ? "queued (0x1433B8C80)" : "NOT queued (the game refused it)") : "",
            so.taken_before, gone.read && gone.use && gone.code == h.code ? "still holds the piece" : "is empty (the piece left his world)", q2);
    }
    if (!called || e.fault) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::fault, o.ostate);
    if (!e.entry || (!e.sel && !e.part)) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::not_deliverable, o.ostate);
    if (e.wants_more && !join) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::wants_more, o.ostate);
    if (e.elsewhere) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::cargo_elsewhere, o.ostate);
    if (!e.taken) return g_job.on = false, Finish(*x, D::Verdict::failed, D::Why::not_taken, o.ostate);
    g_job.taken = true, g_job.t_taken = now, g_job.mission = p.mission;
    handover::EndForDelivery(r.sid);
}

// The terminal's leave, its second half: the order's completion (0x143348F70, a frame or more after the evaluation) queues the
// order's cargo for deletion (MS+0x81540: its key); 0x1433B55E0 then deletes every piece of that order (only pieces the delivery
// took: RunJob refuses an order with cargo outside the request). Run only while every key in those lists is the delivered order's.
int CleanRaw(std::uintptr_t ms, std::uint64_t key) {
    std::int32_t nd = 0, nf = 0, nt = 0;
    if (!mem::Rd(ms + kMsQueues + 0x30, nd) || !mem::Rd(ms + kMsQueues + 0x40, nf) || !mem::Rd(ms + kMsQueues + 0x50, nt)) return -1;
    if (nd <= 0 && nf <= 0 && nt <= 0) return 0;
    if (nd > 4096 || nf > 4096 || nt > 4096) return -1;
    const std::uintptr_t kd = Rv<std::uintptr_t>(ms + kMsQueues + 0x38);
    const std::uintptr_t kf = Rv<std::uintptr_t>(ms + kMsQueues + 0x48);
    const std::uintptr_t kt = Rv<std::uintptr_t>(ms + kMsQueues + 0x58);
    for (std::int32_t i = 0; i < nd; ++i)
        if (!kd || Rv<std::uint64_t>(kd + 8u * static_cast<unsigned>(i)) != key) return -1;
    for (std::int32_t i = 0; i < nf; ++i)
        if (!kf || Rv<std::uint64_t>(kf + 16u * static_cast<unsigned>(i)) != key) return -1;
    for (std::int32_t i = 0; i < nt; ++i)
        if (!kt || Rv<std::uint64_t>(kt + 8u * static_cast<unsigned>(i)) != key) return -1;
    if (nd > 0 && !reinterpret_cast<FnFinish>(A(kFinish))(ms, key, 0, 0)) reinterpret_cast<FnFinish>(A(kFinishB))(ms, key, 0, 0);
    reinterpret_cast<FnMs>(A(kDropDone))(ms);
    reinterpret_cast<FnMs>(A(kDropDeferred))(ms);
    reinterpret_cast<FnMs>(A(kDeleteTaken))(ms);
    return nt > 0 ? 2 : 1;
}
void CleanStep(double now, Job& j) {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return;
    int r = 0;
    const int left = OrderPieces(j.mission);  // never deleted by the leave: it deletes every piece of the order
    if (left > 0) {
        if (!j.clean_logged) {
            j.clean_logged = true;
            Log("[dlv] host: delivery #%08X: the terminal's leave NOT run: %d piece(s) of his order not delivered would be deleted by it (kept; his saves wait until "
                "his game ends that delivery itself)", j.dlv, left);
        }
        return;
    }
    __try {
        r = CleanRaw(ms, j.mission);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        r = -2;
    }
    if (r == 0) return;
    char q[400];
    Queues(q, sizeof(q));
    if (r > 0) {
        if (r == 2) j.cleaned = true;
        Log("[dlv] host: delivery #%08X: the terminal's leave run %.1f s after the delivery (%s); the lists now: %s", j.dlv, (now - j.t_taken) / 1000.0,
            r == 2 ? "his order's taken pieces deleted, the order's cargo queue emptied" : "the order lists emptied", q);
        return;
    }
    if (!j.clean_logged) {
        j.clean_logged = true;
        Log("[dlv] host: delivery #%08X: the terminal's leave NOT run: %s (%s)", j.dlv, r == -2 ? "FAULTED (caught)" : "the lists hold another order's keys", q);
        if (r == -2) ++g_exec_fault;
    }
}

void WatchJob(double now) {
    D::Record* x = g_ledger.Find(g_job.dlv);
    if (!x) {
        g_job.on = false;
        return;
    }
    if (!g_job.cleaned) {
        CleanStep(now, g_job);
        if (!g_job.cleaned && now - g_job.t_taken < 5000) return;  // the order's completion queues its cargo a frame or more later
        if (!g_job.cleaned)
            Log("[dlv] host: delivery #%08X: the terminal's leave not completed 5 s after the delivery (his taken pieces stay marked delivered)", g_job.dlv);
        g_job.cleaned = true;
    }
    const Order o = OrderNow(g_job.group ? g_job.g.key : g_job.req.order ? g_job.req.order : x->order);
    D::Why w = D::Why::ok;
    const D::Verdict v = D::WatchStep(now, g_job.t_taken, o.read, o.ostate, &w);
    if (v == D::Verdict::accepted) return;
    g_job.on = false;
    char name[96] = "";
    story::MissionName(x->order, name, sizeof(name));
    Log("[dlv] host: delivery #%08X: his order %u (%s) %s %.1f s after his game took the piece (attempt %u, state %u)", x->dlv, x->order, name[0] ? name : "no name read",
        v == D::Verdict::completed ? "is COMPLETED in his world" : "did not report completed", (now - g_job.t_taken) / 1000.0, o.attempt, o.ostate);
    // round 50 (r14, Discord "likes receipt"): what his game's completion counted (it adds the Likes silently: flags 0)
    long long likes = -1;
    if (v == D::Verdict::completed) likes = CompletionLikes(x->dlv, g_job);
    x->likes = static_cast<std::uint16_t>(likes > 0xFFFF ? 0xFFFF : likes > 0 ? likes : 0), x->done = static_cast<std::uint8_t>(g_job.done > 255 ? 255 : g_job.done);
    Finish(*x, v, w, o.ostate);
    G74(true, g_likes_show ? likes : -1);
}

// ---------------------------------------------------------------- r16 (B3): delivery_lost=3, his game delivers her lost cargo
void LostLine(const char* line) {
    const nativeui::PostVerdict pv = nativeui::PostFrom("lost-delivery", line);
    ++g_lines;
    Log("[dlv] host: native info log: \"%s\" (%s)", line, nativeui::PostVerdictText(pv));
}
// The job ends without a delivery (before his game took his piece): his piece shown again where it lay, the hold ended,
// 'released' to her (world_cargo LostJobEnd); one native line. Never a delete.
void LostFallback(D::LostWhy w, const char* detail = nullptr) {
    ++g_lost_fell, g_lost_last = w;
    g_rec_keys.Take(true, g_lr.key);  // r23: disarmed: he may deliver that piece himself: his own record stays
    const bool had = wcargo::LostJobEnd(g_lr.j.sid, false, D::LostWhyText(w));
    Log("[dlv] host: lost job (her GONE #%08X, piece sid %u, NameCode 0x%08X): NOT delivered by his game: %s%s%s; %s", g_lr.j.gone, g_lr.j.sid, g_lr.j.code,
        D::LostWhyText(w), detail ? " " : "", detail ? detail : "",
        had ? "his held piece shown again where it lay (never deleted)" : "no hold any more (nothing of his to show)");
    if (had) {
        char guest[64], line[200];
        PeerName(guest, sizeof(guest));
        D::LostNotCountedLine(guest, line, sizeof(line));
        LostLine(line);
    }
    g_lr = LostRun{};
}
// His game took his piece: the terminal's leave (CleanStep), then his lost-cargo order's completion (or its removal from the
// registry), then the Likes his game counted (the pop and her receipt with delivery_likes_show) and one native line.
void LostWatchTick(double now) {
    Job& w = g_lr.w;
    if (!w.cleaned) {
        CleanStep(now, w);
        if (!w.cleaned && now - w.t_taken < 5000) return;
        if (!w.cleaned) Log("[dlv] host: lost job (her GONE #%08X): the terminal's leave not completed 5 s after the delivery", g_lr.j.gone);
        w.cleaned = true;
    }
    const Order o = OrderNow(g_lr.key);
    const D::LostWatch lw = D::LostWatchOf(now, w.t_taken, o.read, o.ostate);
    if (lw == D::LostWatch::wait) return;
    if (lw != D::LostWatch::timeout) ++g_lost_completed;
    if (lw == D::LostWatch::gone) ++g_lost_gone;
    const long long likes = CompletionLikes(g_lr.j.gone, w, false);
    // r23: nothing of the order stays behind: its result record was not pushed (H_Push), its route goes now (his results screen,
    // which would ask for that, knows nothing of it). "Gone" can also be a world that loads: then no erase is asked for (the entry is
    // the loaded save's, the guard is there for it), and a record that has not come yet stays watched for (the key stays armed).
    if (lw != D::LostWatch::timeout) {
        std::uint32_t load = 0;
        const bool ready = coop::WorldReady(&load), ok = D::LostRouteEraseOk(g_lr.load, ready, load, game::LoadOrSetup(nullptr, nullptr) != nullptr);
        const bool dropped = g_rec_dropped != g_lr.rec0 && !g_rec_keys.Has(g_lr.key), erased = ok && route::Erase(g_lr.key);
        Log("[dlv] host: lost job (her GONE #%08X): cleaned up after his order: its result record %s, its route %s", g_lr.j.gone,
            dropped        ? "was not put in his results list"
            : !g_push_drop ? "is in his results list (the drop is off: dev)"
                           : "was not seen yet (kept out when it comes)",
            erased ? "erased" : ok ? "NOT erased" : "NOT erased (his world is loading or another one)");
    }
    Log("[dlv] host: lost job (her GONE #%08X, piece sid %u): his lost-cargo order 0x%llX %s %.1f s after his game took his piece (attempt %u, state %u); %lld Like(s) "
        "counted; COMPLETED in his world: %s", g_lr.j.gone, g_lr.j.sid, static_cast<unsigned long long>(g_lr.key),
        lw == D::LostWatch::completed ? "reports completed" : lw == D::LostWatch::gone ? "is gone from his registry (a completed dynamic order)" : "did NOT report completed",
        (now - w.t_taken) / 1000.0, o.attempt, o.ostate, likes, lw == D::LostWatch::timeout ? "not seen" : "yes");
    char guest[64], line[200];
    PeerName(guest, sizeof(guest));
    D::LostDeliveredLine(guest, g_local, likes, line, sizeof(line));
    LostLine(line);
    g_lr = LostRun{};
}
// His held piece delivered through the game's own terminal path at his lost-cargo order's point (builder mode 1).
void LostExec(double now, const wcargo::LostHoldView& hv, const Piece& p, const Order& o) {
    wcargo::LostJobCondition(hv.host_idx, hv.her_life);  // her copy's contents condition (her newest CARRY), as her DROP does
    const int total = OrderPieces(g_lr.key);
    Job& w = g_lr.w;
    w = Job{};
    w.on = true, w.dlv = g_lr.j.gone, w.mission = g_lr.key;
    w.likes_ok = likes::ReadCounter(&w.likes_before);
    w.res_ok = ReadResults(&w.res_before, nullptr);
    ExecOut e;
    ++g_exec;
    const unsigned ref0 = wcargo::LtRefusals();
    coop::WorldReady(&g_lr.load);  // ready: LostGateOf
    g_lr.rec0 = g_rec_dropped, g_rec_load = g_lr.load, g_rec_keys.Arm(g_lr.key);  // r23: the completion's result record is not pushed
    g_build_mode = 1;  // the builder's mode 1: its list of every running order (mode 0 lists no dynamic lost-cargo order)
    wcargo::LtSuspendRefusal(hv.host_idx, true);  // C5: the hold's can-move refusal lifted for this piece around the terminal path
    const bool called = Exec(p.bag, o.point, g_lr.key, false, true, total, &e);
    wcargo::LtSuspendRefusal(hv.host_idx, false);
    g_build_mode = 0;
    const unsigned ref1 = wcargo::LtRefusals();
    if (e.fault) ++g_exec_fault;
    Piece after;
    ReadPiece(hv.host_idx, after);
    const bool marked = after.read && after.use && after.code == hv.code && (after.flags & kBagDelivered);
    const bool taken = e.taken || marked;
    Log("[dlv] host: lost job (her GONE #%08X): his held piece #%d (sid %u, NameCode 0x%08X, his lost-cargo order 0x%llX) at the order's point %u through the game's own "
        "path (builder mode 1): %s; the request %u entr%s (%u other order(s) taken out), his order's entry %s%s, %u other piece(s) of his in it; the evaluation %s (piece "
        "flags 0x%X); after the post his slot %s; %d piece(s) of that order in his world; the can-move refusals %u -> %u around it",
        g_lr.j.gone, hv.host_idx, g_lr.j.sid, hv.code, static_cast<unsigned long long>(g_lr.key), o.point,
        !called ? "NOT called (no delivery object)" : e.fault ? "FAULTED (caught)" : e.unread ? "called, the request NOT read" : "called", e.entries,
        e.entries == 1 ? "y" : "ies", e.others, e.entry ? "built" : "NOT built",
        e.entry ? (e.sel ? ", selected" : e.part ? ", partial" : ", NOT selected") : "", e.other_pieces,
        e.stage >= 2 ? (taken ? "took his piece (delivered)" : "did NOT take his piece") : "not run", e.flags_after,
        after.read && after.use && after.code == hv.code ? (marked ? "holds it marked delivered" : "still holds his piece") : "is empty (the piece left his world)", total, ref0,
        ref1);
    LogEntries(e);
    if (e.stage >= 2) {
        SettleOut so;
        const bool settled = Settle(g_lr.key, &so);
        if (so.fault) ++g_exec_fault;
        char q[400];
        Queues(q, sizeof(q));
        Log("[dlv] host: lost job (her GONE #%08X): ended as the terminal ends one: %s; his order %s%s; the lists now: %s", g_lr.j.gone,
            !settled ? "NOT run (no mission system)" : so.fault ? "FAULTED (caught)" : "run", so.listed ? "was in the completed list, its success " : "was NOT in the completed list",
            so.listed ? (so.finished == 1 ? "queued (0x1433B79D0)" : so.finished == 2 ? "queued (0x1433B8C80)" : "NOT queued (the game refused it)") : "", q);
    }
    if (!taken) {  // before the evaluation took it: shown again where it lay (with his order made, he can deliver it himself)
        const D::LostWhy why = !called || e.fault || e.unread ? D::LostWhy::fault : !e.entry || (!e.sel && !e.part) ? D::LostWhy::not_built : D::LostWhy::not_taken;
        return LostFallback(why, g_lr.made_here ? "(his lost-cargo order stays on his piece: he can deliver it himself)" : nullptr);
    }
    // taken (C5b): the hold ends in this same call, nothing shown, 'released' to her (C7); a taken piece is never shown again,
    // whatever Settle or the completion do next
    ++g_lost_delivered;
    wcargo::LostJobEnd(g_lr.j.sid, true, "his game delivered it");
    w.taken = true, w.t_taken = now;
    g_lr.phase = 2;
}
void LostHostTick(double now) {
    if (!g_lr.on) {
        if (!g_lostq.n || g_job.on) return;  // the job slot is DLV1 / DLV2's first
        D::LostJob j;
        if (!g_lostq.Pop(&j)) return;
        g_lr = LostRun{};
        g_lr.on = true, g_lr.j = j;
        ++g_lost_started;
        Log("[dlv] host: lost job (her GONE #%08X, piece sid %u, NameCode 0x%08X): started %.1f s after her GONE (%u more waiting)", j.gone, j.sid, j.code,
            (now - j.t_gone) / 1000.0, g_lostq.n);
    }
    if (g_lr.phase == 2) return LostWatchTick(now);
    wcargo::LostHoldView hv;
    if (!wcargo::LostHold(g_lr.j.sid, &hv)) return LostFallback(D::LostWhy::no_hold);
    const D::LostGate gt = D::LostGateOf(g_lostq.Expired(g_lr.j, now), coop::WorldReady(nullptr), g_job.on, ListsBusy());
    if (gt == D::LostGate::timeout) return LostFallback(D::LostWhy::timeout);
    if (gt != D::LostGate::run) {
        if (g_lr.waited != gt) {
            g_lr.waited = gt;
            char q[400] = "";
            if (gt == D::LostGate::wait_lists) Queues(q, sizeof(q));
            Log("[dlv] host: lost job (her GONE #%08X) waits: %s%s%s (the hold stays hidden and pinned)", g_lr.j.gone,
                gt == D::LostGate::wait_world ? "his world is not ready" : gt == D::LostGate::wait_slot ? "a delivery of hers runs" : "his game holds a delivery of its own open",
                q[0] ? ": " : "", q);
        }
        return;
    }
    Piece p;
    D::LostPieceIn in;
    ReadLostIn(hv.host_idx, hv.code, &in, &p);
    const D::LostWhy w = D::LostPieceCheck(in);
    if (w != D::LostWhy::ok) return LostFallback(w);
    if (!SitesOk()) return LostFallback(D::LostWhy::off);
    if (g_lr.phase == 0) {
        char name[96] = "";
        if (D::LostNeedsOrder(in.mission)) {
            if (!LostSitesOk()) return LostFallback(D::LostWhy::sites);
            if (!LostMake(p.bag, in.cid)) return LostFallback(D::LostWhy::fault);
            const std::uint64_t made = Rv<std::uint64_t>(p.bag + kMission);
            if (!D::LostOrderMade(made, in.cid)) return LostFallback(D::LostWhy::order_not_made);
            ++g_lost_made;
            g_lr.made_here = true;
            story::MissionName(made, name, sizeof(name));
            Log("[dlv] host: lost job (her GONE #%08X): his lost-cargo order 0x%llX (%s) made by the game's own handler (0x1433AF510) on his held piece #%d (flags now 0x%X)",
                g_lr.j.gone, static_cast<unsigned long long>(made), name[0] ? name : "no name read", hv.host_idx, Rv<std::uint32_t>(p.bag + kBagFlags));
        } else {
            Log("[dlv] host: lost job (her GONE #%08X): his held piece #%d has its lost-cargo order 0x%llX already", g_lr.j.gone, hv.host_idx,
                static_cast<unsigned long long>(in.mission));
        }
        g_lr.key = in.cid, g_lr.t_made = now, g_lr.phase = 1;
    }
    const Order o = OrderNow(g_lr.key);
    switch (D::LostOrderNext(o.read, storyrules::AttemptRunning(o.attempt), o.point_ok, now - g_lr.t_made)) {
        case D::LostOrderStep::wait: return;
        case D::LostOrderStep::give_up: {
            char d[120];
            std::snprintf(d, sizeof(d), "(order %s, attempt %u, point %d)", o.read ? "read" : "NOT read", o.attempt, o.point_ok ? static_cast<int>(o.point) : -1);
            return LostFallback(D::LostWhy::not_running, d);
        }
        case D::LostOrderStep::run: break;
    }
    Log("[dlv] host: lost job (her GONE #%08X): his lost-cargo order 0x%llX runs (attempt %u, state %u, kind %u), destination point %u, %.1f s after it was made",
        g_lr.j.gone, static_cast<unsigned long long>(g_lr.key), o.attempt, o.ostate, o.kind, o.point, (now - g_lr.t_made) / 1000.0);
    LostExec(now, hv, p, o);
}

void HostTick(double now) {
    if (g_lr.on || (g_lostq.n && !g_job.on)) LostHostTick(now);  // r16 (B3)
    if (!g_job.on) return;
    if (!g_job.taken) RunJob(now);
    else WatchJob(now);
}

// ---------------------------------------------------------------- the guest
bool ProxyOf(std::uint16_t sid, handover::ProxyView* out);
// The detour: her terminal's (or the dev op's) delivery evaluation. Each selected entry of a proxy's own order (the entry's key is
// the order his piece belongs to) is taken out and asked of the host; a proxy in another order's entry (her own sandbox order) is
// only deselected there (that order keeps its own delivery, his piece's proxy is never consumed by it).
unsigned g_deselected = 0;
// r15 B3: what the detour decided, handed to GuestTick (the detour runs on the game thread inside her evaluation).
struct GroupQ {
    D::Dlv2 r;
};
constexpr unsigned kGroupQ = 4;
GroupQ g_gq[kGroupQ];
unsigned g_gq_n = 0, g_gq_lost = 0;
struct LineQ {
    D::Reason reason = D::Reason::none;
    std::uint64_t key = 0;
};
LineQ g_lq[4];
unsigned g_lq_n = 0;
struct LostNote {  // a lost-cargo twin left in her evaluation (delivery_lost=2): read after it
    std::uintptr_t bag = 0;
    std::uint32_t idx = 0, code = 0;
};
LostNote g_ln[16];
unsigned g_ln_n = 0;
unsigned g_groups = 0, g_lost_left = 0, g_lost_refused = 0, g_lock_out = 0, g_lost_taken = 0;
// The detour: her terminal's (or the dev op's) delivery evaluation, entry by entry (delivery_rules.hpp DecideEntry). r15 B3 (F13):
// every read with mem::Rd, every write with WriteProcessMemory. A proxy of his in another order's entry (her own sandbox order) is
// only deselected there (that order keeps its own delivery, his piece's proxy is never consumed by it).
bool Filter(std::uintptr_t req) {
    const std::uintptr_t mgr = Mgr();
    std::int32_t n = 0;
    std::uintptr_t ent = 0;
    std::uint32_t point = 0xFFFFFFFFu;
    if (!mem::Rd(req + kReqN, n) || !mem::Rd(req + kReqEntries, ent) || !mem::Rd(req, point)) {
        ++g_filter_fault;
        return false;
    }
    handover::ProxyView pv[handrules::kMaxProxies];
    const unsigned npv = handover::ProxiesNow(pv, handrules::kMaxProxies);
    std::uint32_t hcodes[32] = {}, hidx[32] = {};
    const int nh = wcargo::HeldForHer(hcodes, hidx, 32);
    const bool group_on = g_group && scene::PeerTakesDeliveryGroup();
    for (int i = 0; i < n && i < 64 && ent; ++i) {
        const std::uintptr_t e = ent + kEntryStride * static_cast<unsigned>(i);
        const std::uint8_t sel = Rv<std::uint8_t>(e + kEntrySel), part = Rv<std::uint8_t>(e + kEntryPart);
        if (!sel && !part) continue;
        const std::uint64_t key = Rv<std::uint64_t>(e);
        const int pn = Rv<std::int32_t>(e + kEntryPieceN);
        const std::uintptr_t pp = Rv<std::uintptr_t>(e + kEntryPieces);
        D::EntryIn in;
        in.selected = true, in.group = group_on, in.lost_mode = g_lost_mode;
        D::Dlv2 g;
        g.kind = D::Kind2::his_order, g.point = point, g.key = key, g.flags = (sel ? D::kDlv2Full : 0u) | (part ? D::kDlv2Part : 0u) | (g_dev_eval ? D::Dlv2::kDlv2Dev : 0u);
        LostNote lost[16];
        unsigned nlost = 0;
        Refusal per[kQueue];
        unsigned nper = 0;
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t pe = pp + kPieceStride * static_cast<unsigned>(j);
            const std::uintptr_t bag = Rv<std::uintptr_t>(pe + kPieceBag);
            const int idx = IndexOf(mgr, bag);
            if (idx < 0) continue;
            const std::uintptr_t li = Rv<std::uintptr_t>(bag + kItem);
            const std::uint32_t code = li ? Rv<std::uint32_t>(li + kLiCode) : 0;
            if (!code) continue;
            if (cargostrip::DeletePending(static_cast<std::uint32_t>(idx), code)) {  // round 19 (B1, K5): the mod already removes it (a screen
                const std::uint8_t f = Rv<std::uint8_t>(pe + kPieceFlags);              // was up): never handed over, only deselected
                W8(pe + kPieceFlags, static_cast<std::uint8_t>(f & ~1u)), ++g_deselected;
                continue;
            }
            const std::uint16_t sid = handover::ProxySidAt(static_cast<std::uint32_t>(idx), code);
            std::uint32_t porder = 0;
            for (unsigned k = 0; sid && k < npv; ++k)
                if (pv[k].sid == sid) porder = pv[k].order;
            if (sid && D::EntryActFor(key, porder) == D::EntryAct::deselect) {  // his proxy in another order's entry: only deselected
                const std::uint8_t f = Rv<std::uint8_t>(pe + kPieceFlags);
                W8(pe + kPieceFlags, static_cast<std::uint8_t>(f & ~1u)), ++g_deselected;
                if (g_q_n < kQueue) {
                    Refusal& q = g_q[g_q_n++];
                    q = Refusal{};
                    q.dev = g_dev_eval, q.sid = sid, q.idx = static_cast<std::uint32_t>(idx), q.code = code, q.point = point, q.deselected = true, q.key = key;
                } else {
                    ++g_queue_lost;
                }
                continue;
            }
            if (sid) {
                ++in.proxies_own;
                if (nper < kQueue) {
                    Refusal& q = per[nper++];
                    q = Refusal{};
                    q.dev = g_dev_eval, q.sid = sid, q.idx = static_cast<std::uint32_t>(idx), q.code = code, q.point = point, q.key = key, q.order = porder;
                }
            }
            bool held = false;
            for (int k = 0; k < nh && !held; ++k) held = hidx[k] == static_cast<std::uint32_t>(idx) && hcodes[k] == code;
            if (held) {
                ++in.held;
                if (Rv<std::uint32_t>(bag + kBagFlags) & D::kBagOnline) in.online = true;
                if (nlost < 16) lost[nlost++] = LostNote{bag, static_cast<std::uint32_t>(idx), code};
            }
            if (g.n < D::kGroupMax) {  // every piece of hers in the entry (her proxies; her own copies of that cargo: F10)
                D::GPiece& gp = g.p[g.n++];
                gp.sid = sid, gp.slot = static_cast<std::uint16_t>(idx), gp.code = code;
            }
        }
        if (!in.proxies_own && !in.held) in.locked = storylock::WouldRefuseSuccess(key);
        const D::EntryDo d = D::DecideEntry(in);
        if (d == D::EntryDo::leave) continue;
        if (d == D::EntryDo::sandbox_lost) {
            ++g_lost_left;
            for (unsigned k = 0; k < nlost && g_ln_n < 16; ++k) g_ln[g_ln_n++] = lost[k];
            continue;
        }
        W8(e + kEntrySel, 0);  // taken out of her evaluation (nothing of hers in it is consumed here)
        W8(e + kEntryPart, 0);
        ++g_filtered;
        switch (d) {
            case D::EntryDo::group:
                ++g_groups;
                if (g_gq_n < kGroupQ) g_gq[g_gq_n++].r = g;
                else ++g_gq_lost;
                break;
            case D::EntryDo::per_proxy:
                for (unsigned k = 0; k < nper; ++k) {
                    if (g_q_n < kQueue) g_q[g_q_n++] = per[k];
                    else ++g_queue_lost;
                }
                break;
            case D::EntryDo::refuse_lost:
                ++g_lost_refused;
                if (g_lq_n < 4) g_lq[g_lq_n++] = LineQ{D::Reason::lost_host, key};
                break;
            case D::EntryDo::deselect_lock:
                ++g_lock_out;
                if (g_lq_n < 4) g_lq[g_lq_n++] = LineQ{D::Reason::lock, key};
                break;
            default: break;
        }
    }
    return true;
}
void H_Eval(std::uintptr_t dobj, std::uintptr_t req, std::uint8_t flag) {
    // r15 B3 (F13): mem::Rd / WriteProcessMemory only. The request not read while she carries a proxy of his: nothing is evaluated
    // this time (nothing of hers is delivered) rather than a request that may still hold his piece's proxy selected
    if (g_on && req && !Filter(req)) {
        handover::ProxyView v[1];
        if (handover::ProxiesNow(v, 1)) {
            ++g_eval_skipped;
            return;
        }
    }
    o_eval(dobj, req, flag);
    // r15 B3 (delivery_lost=2): the lost-cargo twins her evaluation took (+0x204 0x80) are noted for their GONE before the post
    // deletes them
    for (unsigned k = 0; k < g_ln_n; ++k)
        if (Rv<std::uint32_t>(g_ln[k].bag + kBagFlags) & kBagDelivered) ++g_lost_taken, wcargo::NoteSandboxDelivered(g_ln[k].idx, g_ln[k].code);
    g_ln_n = 0;
}

bool InGroup(std::uint16_t sid) noexcept;
bool Delivering(std::uint16_t sid) noexcept { return g_pend.BySid(sid) != nullptr || InGroup(sid); }

bool ProxyOf(std::uint16_t sid, handover::ProxyView* out) {
    handover::ProxyView v[handrules::kMaxProxies];
    const unsigned n = handover::ProxiesNow(v, handrules::kMaxProxies);
    for (unsigned i = 0; i < n; ++i)
        if (!sid || v[i].sid == sid) return *out = v[i], true;
    return false;
}

// A new delivery of her proxy `sid` asked of the host (her terminal's refusal or the dev op).
// `order`: her terminal's entry's order (0: her proxy's own order, the dev op without a terminal).
bool Ask(std::uint16_t sid, std::uint32_t point, bool dev, const char* from, std::uint32_t order = 0) {
    handover::ProxyView pv;
    if (!ProxyOf(sid, &pv)) {
        Log("[dlv] guest: %s: piece sid %u: she has no made proxy of it: nothing asked", from, sid);
        return false;
    }
    if (D::Pending* old = g_pend.BySid(sid)) {
        Log("[dlv] guest: %s: piece sid %u: delivery #%08X already waits for the host (try %u): not asked twice", from, sid, old->req.dlv, old->sent);
        return true;
    }
    char host[64];
    PeerName(host, sizeof(host));
    if (!scene::PeerTakesDelivery()) {
        ++g_old_peer;
        Log("[dlv] guest: %s: piece sid %u (NameCode 0x%08X): the host's game does not take the delivery (scene CAPS without kCap2Delivery: an older build or "
            "delivery=0 there): NOTHING sent; her proxy stays with her, nothing of his changes",
            from, sid, pv.code);
        char line[160];
        D::RefusedLine(host, line, sizeof(line));
        PostLine(line);
        return false;
    }
    D::Pending* p = g_pend.New();
    if (!p) {
        Log("[dlv] guest: %s: piece sid %u: %u deliveries wait already: not asked", from, sid, D::kMaxPending);
        return false;
    }
    p->st = D::PendState::asking;
    p->req.flags = dev ? D::kReqDev : 0;
    p->req.dlv = D::NextId(g_id_base, g_id_counter);
    p->req.sid = sid, p->req.her_slot = pv.slot >= 0 ? static_cast<std::uint16_t>(pv.slot) : 0xFFFF, p->req.code = pv.code, p->req.order = order ? order : pv.order;
    p->req.point = point, p->req.life = pv.life, p->req.coat = pv.coat;
    g_last_req = p->req, g_have_last = true;
    Log("[dlv] guest: %s: the host's piece sid %u (NameCode 0x%08X, order %u on his side, her slot #%d) at point %d: delivery #%08X asked of the host's game (his piece "
        "is delivered in his world; her proxy stays out of her delivery until he answers)",
        from, sid, pv.code, pv.order, pv.slot, static_cast<int>(point), p->req.dlv);
    char line[160];
    D::SentLine(host, line, sizeof(line));
    PostLine(line);
    return true;
}

void OnAns(const D::Ans& a) {
    ++g_rx;
    D::Pending* p = g_pend.Find(a.dlv);
    const D::AnsAct act = D::OnAnswer(p, a);
    switch (act) {
        case D::AnsAct::stale:
            Log("[dlv] guest: the host's answer to delivery #%08X (piece sid %u): %s: no delivery of hers waits for it (answered before): nothing changes", a.dlv, a.sid,
                D::VerdictText(a.verdict));
            return;
        case D::AnsAct::remove_stale: {  // r15 B3 (F11): his game consumed his piece after she stopped asking: her proxy goes too
            bool removed = false;
            const bool had = handover::ProxyDelivered(a.sid, &removed);
            Log("[dlv] guest: the host's answer to delivery #%08X (piece sid %u): %s: no delivery of hers waits for it (a late answer), but his piece is consumed: her proxy %s", a.dlv,
                a.sid, D::VerdictText(a.verdict), had ? (removed ? "removed (the game's DeleteBaggage)" : "could NOT be removed") : "was gone already");
            return;
        }
        case D::AnsAct::wait:
            Log("[dlv] guest: delivery #%08X (piece sid %u): the host's game took it (%s)", a.dlv, a.sid, D::VerdictText(a.verdict));
            return;
        case D::AnsAct::retry:
            Log("[dlv] guest: delivery #%08X (piece sid %u): the host says %s: asked again", a.dlv, a.sid, D::WhyText(a.why));
            return;
        case D::AnsAct::remove_proxy: {
            bool removed = false;
            const bool had = handover::ProxyDelivered(a.sid, &removed);
            if (a.verdict == D::Verdict::completed) ++g_pend.completed;
            else ++g_pend.delivered;
            Log("[dlv] guest: delivery #%08X (piece sid %u, NameCode 0x%08X, order %u): the host's game %s (his order state %u); her proxy %s", a.dlv, a.sid, a.code, a.order,
                D::VerdictText(a.verdict), a.ostate, had ? (removed ? "removed (the game's DeleteBaggage)" : "could NOT be removed") : "was gone already");
            *p = D::Pending{};
            G74(false);
            return;
        }
        case D::AnsAct::keep_proxy: {
            if (a.verdict == D::Verdict::failed) ++g_pend.failed;
            else ++g_pend.refused;
            handover::ProxyView pv;
            const bool has = ProxyOf(a.sid, &pv);
            Log("[dlv] guest: delivery #%08X (piece sid %u): the host's game %s: %s; her proxy %s", a.dlv, a.sid, D::VerdictText(a.verdict), D::WhyText(a.why),
                has ? "stays with her" : "is gone already (the hand-over ended)");
            *p = D::Pending{};
            if (has) {
                char host[64], line[160];
                PeerName(host, sizeof(host));
                D::RefusedLine(host, line, sizeof(line));
                PostLine(line);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------- r15 B3: her groups (DLV2)
D::GPendings g_gp;
bool InGroup(std::uint16_t sid) noexcept {
    for (const D::GPending& p : g_gp.p)
        for (unsigned i = 0; sid && p.st != D::PendState::free && i < p.req.n; ++i)
            if (p.req.p[i].sid == sid) return true;
    return false;
}
D::Hints g_hints;
unsigned g_hint_posted = 0, g_reason_lines = 0;
void PostReason(D::Reason r) {
    char host[64], line[200];
    PeerName(host, sizeof(host));
    D::ReasonLine(r, host, line, sizeof(line));
    if (!line[0]) return;
    const nativeui::PostVerdict v = nativeui::PostFrom("dlv-why", line);
    ++g_reason_lines, ++g_lines;
    Log("[dlv] guest: native info log: \"%s\": %s", line, nativeui::PostVerdictText(v));
}
bool SendGroup(const D::Dlv2& r) {
    std::uint8_t b[D::kDlv2Max];
    return SendRaw(b, D::EncodeDlv2(r, b, sizeof(b)), "BAG1 group delivery");
}
void AskGroup(const D::Dlv2& in, const char* from) {
    if (D::GPending* old = g_gp.Overlap(in)) {
        Log("[dlv] guest: %s: order %llu: group delivery #%08X already waits for the host (try %u): not asked twice", from, static_cast<unsigned long long>(in.key),
            old->req.dlv, old->sent);
        return;
    }
    D::GPending* p = g_gp.New();
    if (!p) {
        Log("[dlv] guest: %s: order %llu: %u deliveries wait already: not asked (her cargo stays with her)", from, static_cast<unsigned long long>(in.key), D::kMaxPending);
        PostReason(D::Reason::refused);
        return;
    }
    p->st = D::PendState::asking;
    p->req = in;
    p->req.dlv = D::NextId(g_id_base, g_id_counter);
    char pieces[400] = "";
    int w = 0;
    for (unsigned i = 0; i < in.n && w >= 0 && static_cast<std::size_t>(w) < sizeof(pieces); ++i)
        w += std::snprintf(pieces + w, sizeof(pieces) - w, "%s%s #%u 0x%08X", i ? "," : "", in.p[i].sid ? "proxy" : "her copy", in.p[i].slot, in.p[i].code);
    char name[96] = "";
    story::MissionName(in.key, name, sizeof(name));
    Log("[dlv] guest: %s: her delivery of order %llu (%s) at point %d taken out whole: group delivery #%08X asked of the host's game with %u piece(s) (%u proxies of his: "
        "%s); nothing of it is consumed in her sandbox, her order does not complete here",
        from, static_cast<unsigned long long>(in.key), name[0] ? name : "no name read", static_cast<int>(in.point), p->req.dlv, in.n, in.Proxies(), pieces);
    char host[64], line[160];
    PeerName(host, sizeof(host));
    D::SentLine(host, line, sizeof(line));
    PostLine(line);
}
// His game completed her group: every piece of hers in it leaves her (proxies: the hand-over's delete; her own copies: DeleteBaggage
// after a check that the slot still holds that NameCode).
unsigned RemoveGroup(const D::Dlv2& r) {
    unsigned gone = 0;
    for (unsigned i = 0; i < r.n; ++i) {
        const D::GPiece& p = r.p[i];
        bool removed = false;
        if (p.sid) {
            handover::ProxyDelivered(p.sid, &removed);
        } else {
            Piece now;
            const char* why = nullptr;
            if (ReadPiece(p.slot, now) && now.use && now.code == p.code) removed = cargostrip::ProxyDelete(p.slot, p.code, &why);
            Log("[dlv] guest: her own copy #%u (NameCode 0x%08X) of the delivered order: %s%s", p.slot, p.code, removed ? "removed (the game's DeleteBaggage)" : why ? why : "gone already",
                removed ? cargostrip::DeferredSuffix(why) : "");
        }
        gone += removed ? 1u : 0u;
    }
    return gone;
}
void OnDlv2Ans(const D::Dlv2Ans& a) {
    ++g_rx;
    D::GPending* p = g_gp.Find(a.dlv);
    const D::Dlv2* late = p ? nullptr : g_gp.GaveUp(a.dlv);
    switch (D::OnGroupAnswer(p, late != nullptr, a)) {
        case D::GAnsAct::stale:
            Log("[dlv] guest: the host's answer to group delivery #%08X: %s: no delivery of hers waits for it: nothing changes", a.dlv, D::Verdict2Text(a.verdict));
            return;
        case D::GAnsAct::wait:
            Log("[dlv] guest: group delivery #%08X: the host's game took it (%s)", a.dlv, D::Verdict2Text(a.verdict));
            return;
        case D::GAnsAct::retry:
            Log("[dlv] guest: group delivery #%08X: the host says %s: asked again", a.dlv, D::WhyText(a.why));
            if (a.why == D::Why::not_ready && !p->told_wait) p->told_wait = true, PostReason(D::Reason::not_in_world);
            return;
        case D::GAnsAct::remove_late: {
            const unsigned n = RemoveGroup(*late);
            ++g_gp.stale_removed;
            Log("[dlv] guest: the host's late answer to group delivery #%08X: completed after she stopped asking: %u piece(s) of hers removed", a.dlv, n);
            g_gp.ForgetGaveUp(a.dlv);
            return;
        }
        case D::GAnsAct::remove: {
            const unsigned n = RemoveGroup(p->req);
            ++g_gp.completed;
            Log("[dlv] guest: group delivery #%08X (order %u): the host's game %s (%u piece(s) taken there, %u Likes); %u of her %u piece(s) removed", a.dlv, a.order,
                D::Verdict2Text(a.verdict), a.done, a.likes, n, p->req.n);
            *p = D::GPending{};
            G74(false);
            return;
        }
        case D::GAnsAct::keep: {
            ++g_gp.refused;
            Log("[dlv] guest: group delivery #%08X (order %u): the host's game %s: %s; she keeps her %u piece(s)", a.dlv, a.order, D::Verdict2Text(a.verdict), D::WhyText(a.why),
                p->req.n);
            *p = D::GPending{};
            PostReason(D::ReasonOf(a.why));
            return;
        }
    }
}
// Discoverability (critique 23): her first proxy of each order of his: "<host>'s order: deliver it at <destination>".
double g_hint_next = 0;
void HintTick(double now) {
    if (!g_group || now < g_hint_next) return;
    g_hint_next = now + 1000;
    handover::ProxyView v[handrules::kMaxProxies];
    const unsigned n = handover::ProxiesNow(v, handrules::kMaxProxies);
    for (unsigned i = 0; i < n; ++i) {
        if (!v[i].order || g_hints.Has(v[i].order)) continue;
        char name[96] = "", host[64], line[200];
        story::MissionName(v[i].order, name, sizeof(name));
        PeerName(host, sizeof(host));
        D::OrderHintLine(host, name, line, sizeof(line));
        const nativeui::PostVerdict pv = nativeui::PostFrom("dlv-hint", line);
        if (pv != nativeui::PostVerdict::queued && pv != nativeui::PostVerdict::off) return;  // the shared limit: again next second
        g_hints.Add(v[i].order);
        ++g_hint_posted, ++g_lines;
        Log("[dlv] guest: her first piece of the host's order %u (%s): native info log \"%s\": %s", v[i].order, name[0] ? name : "no name read", line,
            nativeui::PostVerdictText(pv));
        return;  // one per second
    }
}
void GroupTick(double now, bool peer) {
    GroupQ q[kGroupQ];
    const unsigned n = g_gq_n;
    std::memcpy(q, g_gq, sizeof(GroupQ) * n);
    g_gq_n = 0;
    if (g_gq_lost) Log("[dlv] guest: %u group(s) not listed (the queue was full)", g_gq_lost), g_gq_lost = 0;
    for (unsigned i = 0; i < n; ++i) AskGroup(q[i].r, q[i].r.Dev() ? "her terminal path (dev op)" : "her terminal");
    LineQ l[4];
    const unsigned nl = g_lq_n;
    std::memcpy(l, g_lq, sizeof(LineQ) * nl);
    g_lq_n = 0;
    for (unsigned i = 0; i < nl; ++i) {
        Log("[dlv] guest: her delivery evaluation: the entry of order %llu taken out: %s", static_cast<unsigned long long>(l[i].key),
            l[i].reason == D::Reason::lost_host ? D::EntryDoText(D::EntryDo::refuse_lost) : D::EntryDoText(D::EntryDo::deselect_lock));
        PostReason(l[i].reason);
    }
    for (D::GPending& p : g_gp.p) {
        switch (D::StepGroup(p, peer, now)) {
            case D::PendAct::none: break;
            case D::PendAct::send:
                ++g_gp.sent;
                if (SendGroup(p.req) && p.sent > 1)
                    Log("[dlv] guest: group delivery #%08X asked again (try %u%s)", p.req.dlv, p.sent, p.st == D::PendState::accepted ? ", his game took it" : "");
                break;
            case D::PendAct::give_up:
                Log("[dlv] guest: group delivery #%08X: no answer from the host in %.0f s of link time: she stops asking (she keeps her pieces; a late completion still "
                    "removes them)", p.req.dlv, D::kGiveUpMs / 1000.0);
                g_gp.GiveUp(p);
                PostReason(D::Reason::refused);
                break;
        }
    }
}

void GuestTick(double now) {
    Refusal q[kQueue];
    const unsigned n = g_q_n;
    std::memcpy(q, g_q, sizeof(Refusal) * n);
    g_q_n = 0;
    if (g_queue_lost) Log("[dlv] guest: %u refusal(s) not listed (the queue was full)", g_queue_lost), g_queue_lost = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (q[i].deselected) {
            Log("[dlv] guest: her delivery evaluation: her proxy of the host's piece sid %u (NameCode 0x%08X, her slot #%u) sat in another order's entry (key %llu) at "
                "point %d: only deselected there (that order keeps its own delivery; nothing asked of the host)",
                q[i].sid, q[i].code, q[i].idx, static_cast<unsigned long long>(q[i].key), static_cast<int>(q[i].point));
            continue;
        }
        Log("[dlv] guest: her delivery evaluation: her proxy of the host's piece sid %u (NameCode 0x%08X, her slot #%u) taken out of her delivery of order %u at point "
            "%d: nothing of it is consumed in her sandbox and her order does not complete here",
            q[i].sid, q[i].code, q[i].idx, q[i].order, static_cast<int>(q[i].point));
        Ask(q[i].sid, q[i].point, q[i].dev, q[i].dev ? "her terminal path (dev op)" : "her terminal", q[i].order);
    }
    const bool peer = scene::PeerTakesDelivery();
    HintTick(now);                                                         // r15 B3
    GroupTick(now, scene::PeerTakesDeliveryGroup() && !cutdiff::RelaysHeld());  // r15 B3: her groups (DLV2)
    // GitHub issue #2 r5 stage 3: a followed cutscene's diverged copy is contained (cut_diff.cpp): her requests wait (not sent,
    // their give-up clock stopped) until its end + 10 s
    const bool held = cutdiff::RelaysHeld();
    static bool s_held_told = false;
    if (held != s_held_told) {
        s_held_told = held;
        bool any = false;
        for (const D::Pending& p : g_pend.p) any = any || p.st != D::PendState::free;
        if (any || !held)
            Log("[dlv] guest: her delivery requests %s (cut resync containment)", held ? "wait: a followed cutscene's diverged copy is contained" : "go again");
    }
    for (D::Pending& p : g_pend.p) {
        switch (D::StepPending(p, peer && !held, now)) {
            case D::PendAct::none: break;
            case D::PendAct::send:
                ++g_pend.sent;
                if (SendReq(p.req) && p.sent > 1)
                    Log("[dlv] guest: delivery #%08X (piece sid %u) asked again (try %u%s)", p.req.dlv, p.req.sid, p.sent, p.st == D::PendState::accepted ? ", his game took it" : "");
                break;
            case D::PendAct::give_up: {
                ++g_pend.given_up;
                Log("[dlv] guest: delivery #%08X (piece sid %u): no final answer from the host in %.0f s of link time: she stops asking (her proxy stays; nothing of his "
                    "changes by her)",
                    p.req.dlv, p.req.sid, D::kGiveUpMs / 1000.0);
                p = D::Pending{};
                char host[64], line[160];
                PeerName(host, sizeof(host));
                D::RefusedLine(host, line, sizeof(line));
                PostLine(line);
                break;
            }
        }
    }
}

bool OnBag(const std::uint8_t* b, std::size_t n, double now) noexcept {
    if (!g_on) return false;
    const std::uint8_t t = wcargorules::TypeOf(b, n);
    if (t == D::kTypeReq) {
        D::Req r;
        if (g_role != 1 || !D::DecodeReq(b, n, r)) return ++g_rx_bad, false;
        OnReq(r, now);
        return true;
    }
    if (t == D::kTypeAns) {
        D::Ans a;
        if (g_role != 2 || !D::DecodeAns(b, n, a)) return ++g_rx_bad, false;
        OnAns(a);
        return true;
    }
    if (t == D::kTypeDlv2) {  // r15 B3
        D::Dlv2 r;
        if (g_role != 1 || !D::DecodeDlv2(b, n, r)) return ++g_rx_bad, false;
        OnDlv2(r, now);
        return true;
    }
    if (t == D::kTypeDlv2Ans) {
        D::Dlv2Ans a;
        if (g_role != 2 || !D::DecodeDlv2Ans(b, n, a)) return ++g_rx_bad, false;
        OnDlv2Ans(a);
        return true;
    }
    return false;
}

bool Hook() {
    void* target = reinterpret_cast<void*>(A(kEval));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_Eval), reinterpret_cast<void**>(&o_eval));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[dlv] guest: the detour on the delivery evaluation 0x1433B28E0 failed (%s): delivery OFF", MH_StatusToString(st));
        return false;
    }
    return true;
}

bool CreditTakes() { return false; }  // round 50: CRD1 (case B) not built yet

// ---------------------------------------------------------------- round 50 (r14): deliverable_notice (delivery_rules.hpp)
// Both games, 1 Hz: the orders the OTHER player carries cargo for (the guest: the host's ORD1 piece list; the host: the holds
// whose proxy she carries), each order's delivery point in THIS world (its resource's destination, a DSDeliveryPointInfoResource:
// +0x80 its place; the builder's own calls, byte-checked with the delivery), this Sam's distance to it: one native info-log line
// per arrival and order.
bool g_dn_on = false;
D::Notices g_dn;
double g_dn_next = 0;
unsigned g_dn_posted = 0, g_dn_limited = 0, g_dn_unread = 0;
// The full key of a running order in this world whose key's low 32 bits are `id` (the wire's ids are 32-bit: a standard order's
// key has bit 62 set): the mission list the builder walks ([MS +0x66758], attempt 4).
std::uint64_t FullKeyOf(std::uint32_t id) {
    story::InfoView iv;
    if (story::MissionInfoOf(id, &iv) && iv.res) return id;
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return 0;
    for (unsigned i = 0; i < 2495; ++i) {
        const std::uintptr_t info = mem::Q(ms + 0x66758 + 8ull * i);
        std::uint16_t attempt = 0;
        std::uint64_t key = 0;
        if (info && mem::Rd(info + 0x2C, attempt) && attempt == 4 && mem::Rd(info + 0x38, key) && key && static_cast<std::uint32_t>(key) == id) return key;
    }
    return 0;
}
bool DestPos(std::uint64_t order, double pos[3]) {
    story::InfoView iv;
    std::uintptr_t obj = 0;
    std::uint32_t pt = 0;
    if (!SitesOk() || !story::MissionInfoOf(order, &iv) || !iv.res || !CallDest(iv.res, &pt, &obj) || !obj) return false;
    const std::uintptr_t rt = mem::RttiOf(obj);
    return rt && mem::DerivesFrom(rt, "DSDeliveryPointInfoResource") && mem::Read(obj + 0x80, pos, 3 * sizeof(double));
}
void NoticeTick(double now) {
    if (!g_dn_on || now < g_dn_next) return;
    g_dn_next = now + 1000;
    if (!coop::WorldReady(nullptr)) return;
    std::uint32_t orders[D::kNoticeMax] = {};
    unsigned counts[D::kNoticeMax] = {}, n = 0;
    auto add = [&](std::uint32_t o) {
        if (!o) return;
        for (unsigned i = 0; i < n; ++i)
            if (orders[i] == o) return void(++counts[i]);
        if (n < D::kNoticeMax) orders[n] = o, counts[n] = 1, ++n;
    };
    if (g_role == 2) {
        orderrules::Msg m;
        double age = 0;
        if (orders::HostOrders(now, &m, &age))
            for (int i = 0; i < m.n_pieces; ++i) add(m.pieces[i].mission);
    } else {
        handover::CarriedView cv[16];
        const unsigned k = handover::CarriedNow(cv, 16);
        for (unsigned i = 0; i < k; ++i) {
            handover::HoldView h;
            if (!cv[i].dropped && handover::HoldOf(cv[i].sid, &h)) add(h.order);
        }
    }
    game::Entity* e = nullptr;
    game::WorldTransform t{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &t)) return;
    char partner[64] = {};
    link::PeerName(partner, sizeof(partner), nullptr, nullptr);
    for (unsigned i = 0; i < n; ++i) {
        D::NoticeSlot* x = g_dn.Get(orders[i]);
        if (!x) continue;
        if (!x->key && now >= x->retry_ms) {
            x->key = FullKeyOf(orders[i]);  // once per order (a miss: again in 10 s; the order is not running in this world)
            if (!x->key) x->retry_ms = now + 10000;
        }
        double p[3] = {};
        double dist = -1;
        if (x->key && DestPos(x->key, p)) dist = std::sqrt((t.pos.x - p[0]) * (t.pos.x - p[0]) + (t.pos.y - p[1]) * (t.pos.y - p[1]) + (t.pos.z - p[2]) * (t.pos.z - p[2]));
        else ++g_dn_unread;
        if (!D::NoticeStep(*x, dist)) continue;
        char name[96] = "";
        story::MissionName(x->key, name, sizeof(name));
        char line[200];
        D::NoticeLine(g_role == 1, partner, name, counts[i], line, sizeof(line));
        const nativeui::PostVerdict v = nativeui::PostFrom("dlv-notice", line);
        if (v == nativeui::PostVerdict::queued) {
            ++g_dn_posted;
            D::NoticePosted(*x);
        } else {
            ++g_dn_limited;
            if (!D::NoticeNotPosted(*x)) continue;  // r14 fixer: tried again next tick (logged once per arrival)
        }
        Log("[dlv] %s: deliverable notice: this Sam arrived %.1f m from the delivery point of order %u (%s) at (%.2f, %.2f, %.2f), the partner carries %u piece(s) of "
            "it: native info log \"%s\": %s",
            RoleName(), dist, orders[i], name[0] ? name : "no name read", p[0], p[1], p[2], counts[i], line, nativeui::PostVerdictText(v));
    }
    // orders no longer carried by the partner: forgotten (a later carry posts again on arrival)
    for (D::NoticeSlot& x : g_dn.s) {
        if (!x.used) continue;
        bool still = false;
        for (unsigned i = 0; i < n; ++i) still = still || orders[i] == x.order;
        if (!still) x = D::NoticeSlot{};
    }
}

// ---------------------------------------------------------------- r23: dev ops 6 and 7
// The results list: a record (vtable 0x143E900E8) or a group (0x143E90110: +0x48 the count, +0x50 the records), each record's order.
void DumpResults() {
    const std::uintptr_t rm = ResultsMgr();
    std::int32_t n = 0;
    if (!rm || !ReadResults(&n, nullptr)) return Log("[dlv] %s: the results list was not read", RoleName());
    const std::uintptr_t arr = mem::Q(rm + kResultsArr);
    unsigned records = 0, dead = 0;
    const auto one = [&](std::uintptr_t rec, int at) {
        const std::uintptr_t order = mem::Q(rec + kRecOrder), desc = order ? mem::Q(order) : 0;
        const std::uint64_t key = order ? Rv<std::uint64_t>(order + kOrderKey) : 0;
        ++records, dead += desc ? 0 : 1;
        Log("[dlv] %s:   result record in place %d: order key 0x%llX, its description %s", RoleName(), at, static_cast<unsigned long long>(key), desc ? "there" : "GONE (a freed order)");
    };
    for (std::int32_t i = 0; i < n && i < 16; ++i) {
        const std::uintptr_t x = mem::Q(arr + 8ull * static_cast<unsigned>(i)), vt = x ? mem::Q(x) : 0;
        if (vt == A(kRecVt)) one(x, i);
        if (vt != A(kGroupVt)) continue;
        const std::int32_t k = Rv<std::int32_t>(x + 0x48);
        const std::uintptr_t recs = mem::Q(x + 0x50);
        for (std::int32_t j = 0; j < k && j < 16; ++j) one(mem::Q(recs + 8ull * static_cast<unsigned>(j)), i);
    }
    Log("[dlv] %s: results list: %d page(s), %u record(s), %u of a freed order; %u record(s) of lost jobs kept out so far", RoleName(), n, records, dead, g_rec_dropped.load());
}
// 0x1433C9940 (no arguments): opens the results screen when the list holds a record.
constexpr std::uintptr_t kOpenResults = 0x1433C9940;
constexpr const char* kOpenResultsSig = "48 83 EC 38 E8 ?? ?? ?? ?? 83 78 48 00 7E 37 48 8D 4C 24 40 66 C7 44 24 40 01 02 48 89 4C 24 20";
bool OpenResults() noexcept {
    if (!mem::CodeMatches(A(kOpenResults), kOpenResultsSig) || !ResultsMgr()) return false;
    __try {
        reinterpret_cast<void (*)()>(A(kOpenResults))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    route::Install();  // r23: every role: a bad route entry is in the save
    g_gate = D::GateOf(g_role, cfg.host_save, cfg.delivery, handover::Takes());
    if (g_role == 0) return;
    std::snprintf(g_local, sizeof(g_local), "%s", cfg.player_name.c_str());
    g_likes_show = cfg.delivery_likes_show;  // round 50 (r14)
    g_lost_mode = cfg.delivery_lost;         // r15 B3
    g_dn_on = cfg.deliverable_notice;          // round 50 (r14): with the delivery on (its byte checks read the delivery point)
    if (g_gate == D::Gate::on) {
        g_sites_ok = true;
        for (const Site& s : kSites) {
            if (mem::CodeMatches(A(s.va), s.sig)) continue;
            g_sites_ok = false;
            Log("[dlv] %s: %s (0x%llX) byte check FAILED: delivery OFF", RoleName(), s.name, static_cast<unsigned long long>(s.va));
        }
        g_sites = g_sites_ok ? 1 : 0;
        g_on = g_sites_ok && (g_role == 1 || Hook());
        g_hook = g_on && g_role == 2;
    }
    g_group = g_on && cfg.delivery_group;  // r15 B3
    if (g_on && g_role == 1 && g_lost_mode == 3) g_push_hook = HookPush();  // r23
    if (g_on) {
        wcargo::SetDeliveryHandler(&OnBag);
        if (g_role == 2) handover::SetDeliveringFn(&Delivering);
        g_id_base = static_cast<std::uint32_t>(GetTickCount64()) ^ (GetCurrentProcessId() << 16);
    }
    Log("[dlv] %s: delivery %s%s", RoleName(), g_on ? "on" : g_gate == D::Gate::on ? "OFF (see above)" : D::GateText(g_gate),
        !g_on ? ""
        : g_role == 1 ? " (10/10 byte checks ok: the guest's delivery of his piece is delivered through the game's own terminal path in his world, exactly once per "
                        "delivery id)"
                      : " (10/10 byte checks ok; the detour on the delivery evaluation 0x1433B28E0 keeps the host's pieces out of her deliveries: his game delivers them)");
    if (!g_on) g_dn_on = false;
    Log("[dlv] %s: guest delivery (r15 B3): delivery_group %s; delivery_lost %s", RoleName(),
        g_group ? (g_role == 1 ? "on (her whole entry as one request: every piece of his order held for her, his Sam's joined at the point)"
                               : "on (her whole entry as one request; reasons said in one native line; her first piece of each order says where it goes)")
                : cfg.delivery_group ? "off (the delivery is off)" : "off (delivery_group=0: one request per proxy)",
        g_lost_mode == 3   ? (g_role == 1 ? (!g_on ? "3 (the delivery is off: his held piece shows again)"
                                                : LostSitesOk() ? "3 (her sandbox delivers lost cargo he holds for her: his game delivers his held piece, his own lost-cargo order "
                                                                  "made by the game's own handler 0x1433AF510 (byte check ok))"
                                                                : "3 (the lost-cargo handler 0x1433AF510's byte check FAILED: his held piece shows again)")
                                          : "3 (her sandbox delivers lost cargo the host holds for her; his game delivers his; online lost cargo is his to deliver)")
        : g_lost_mode == 2 ? (g_role == 1 ? "2 (her sandbox delivers lost cargo he holds for her: his held piece is deleted)"
                                          : "2 (her sandbox delivers lost cargo the host holds for her; his piece is deleted; online lost cargo is his to deliver)")
                           : "0 (her sandbox delivers, his held piece shows again)");
    Log("[dlv] %s: deliverable notices (deliverable_notice): %s", RoleName(),
        g_dn_on ? (g_role == 1 ? "on (arriving near the delivery point of an order whose cargo the guest carries for him: one native info-log line)"
                               : "on (arriving near the delivery point of an order whose cargo the host carries: one native info-log line)")
        : !cfg.deliverable_notice ? "off (deliverable_notice=0)" : "off (the delivery is off)");
}

bool Takes() noexcept { return g_on; }
bool TakesCredit() noexcept { return CreditTakes(); }
bool TakesGroup() noexcept { return g_group; }

int QueueLostJob(std::uint32_t gone, std::uint16_t sid, std::uint16_t her_idx, std::uint32_t code, double now, const char** why) noexcept {
    const char* no = g_role != 1 ? "not the host" : !g_on ? "the delivery is off here (its byte checks)" : g_lost_mode != 3 ? "delivery_lost=3 is not on here"
                     : !g_push_hook ? "the results list's detour is not in" : nullptr;
    if (no) {
        if (why) *why = no;
        ++g_lost_fell, g_lost_last = D::LostWhy::off;
        return 2;
    }
    if (!sid) {  // r22: the job finds its hold by the session id: without one it could never end (his piece hidden for good)
        if (why) *why = "the hold has no session id";
        ++g_lost_fell, g_lost_last = D::LostWhy::no_hold;
        return 2;
    }
    D::LostJob j;
    j.gone = gone, j.sid = sid, j.her_idx = her_idx, j.code = code, j.t_gone = now;
    switch (g_lostq.Admit(j, g_lr.on ? g_lr.j.sid : 0)) {
        case D::LostAdmit::queued:
            Log("[dlv] host: lost job queued (her GONE #%08X, piece sid %u, her slot #%u, NameCode 0x%08X): %u waiting%s", gone, sid, her_idx, code, g_lostq.n,
                g_lr.on || g_job.on ? " behind a running job" : "");
            return 0;
        case D::LostAdmit::duplicate: return 1;
        case D::LostAdmit::full: break;
    }
    if (why) *why = D::LostWhyText(D::LostWhy::full);
    ++g_lost_fell, g_lost_last = D::LostWhy::full;
    return 2;
}

bool LostOrderMake(int idx, std::uint64_t* key, const char** why) noexcept {
    if (key) *key = 0;
    // r16 fixer (review): never with the delivery feature off here (delivery=0, or its byte checks failed: the log says OFF)
    if (!g_on || !SitesOk()) return why ? (*why = D::LostWhyText(D::LostWhy::off), false) : false;
    Piece p;
    D::LostPieceIn in;
    ReadLostIn(idx, 0, &in, &p);
    const D::LostWhy w = D::LostPieceCheck(in);
    if (w != D::LostWhy::ok) return why ? (*why = D::LostWhyText(w), false) : false;
    if (!D::LostNeedsOrder(in.mission)) return key ? (*key = in.mission, true) : true;
    if (!LostSitesOk()) return why ? (*why = D::LostWhyText(D::LostWhy::sites), false) : false;
    if (!LostMake(p.bag, in.cid)) return why ? (*why = D::LostWhyText(D::LostWhy::fault), false) : false;
    const std::uint64_t made = Rv<std::uint64_t>(p.bag + kMission);
    if (!D::LostOrderMade(made, in.cid)) return why ? (*why = D::LostWhyText(D::LostWhy::order_not_made), false) : false;
    if (key) *key = made;
    return true;
}

void Tick(double now_ms) noexcept {
    route::Tick();  // r23
    if (!g_on) return;
    if (std::uint32_t load = 0; g_rec_keys.Any()) {  // r23: a load (not an area change): he may have that piece again and deliver it himself
        const bool ready = coop::WorldReady(&load);
        if (D::LostOtherWorld(g_rec_load, ready, load)) g_rec_keys.Clear();
    }
    NoticeTick(now_ms);  // round 50 (r14): deliverable_notice
    if (g_role == 1) HostTick(now_ms);
    else GuestTick(now_ms);
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Log("[dlv] status (%s: %s%s; the partner takes the delivery: %s): host ledger %u run, %u answered again, %u completed, %u delivered (order not completed), %u "
            "refused, %u failed, %u game call(s) (%u faulted), job %s; guest %u waiting, %u asked, %u completed, %u delivered, %u refused, %u failed, %u given up, %u "
            "entr%s taken out by the detour (%u faulted, %u evaluation(s) skipped, %u proxy piece(s) deselected in another order's entry), %u not sent to an older build; "
            "rx %u (%u bad), tx %u (%u failed), %u info-log line(s)",
            RoleName(), g_on ? "on" : D::GateText(g_gate), g_hook ? ", detour on" : "", scene::PeerTakesDelivery() ? "yes" : "no", g_ledger.runs, g_ledger.again,
            g_completed, g_delivered, g_refused, g_failed, g_exec, g_exec_fault, g_job.on ? (g_job.taken ? "watching his order" : "queued") : "none", g_pend.Active(),
            g_pend.sent, g_pend.completed, g_pend.delivered, g_pend.refused, g_pend.failed, g_pend.given_up, g_filtered, g_filtered == 1 ? "y" : "ies", g_filter_fault,
            g_eval_skipped, g_deselected, g_old_peer, g_rx, g_rx_bad, g_tx, g_tx_fail, g_lines);
        Log("[dlv] status (r15 B3): delivery_group %s (the partner takes it: %s), delivery_lost %d; host: %u group(s) received, %u run, %u refused, %u job(s) dropped "
            "after %.0f s; guest: %u group(s) listed, %u waiting, %u asked, %u completed, %u refused, %u given up, %u late completion(s) removed; lost cargo: %u entr%s "
            "left to her sandbox (%u piece(s) taken there), %u taken out (online: the host's); %u entr%s taken out by the guest lock; %u order hint(s), %u reason line(s)",
            g_group ? "on" : "off", scene::PeerTakesDeliveryGroup() ? "yes" : "no", g_lost_mode, g_g_rx, g_g_run, g_g_refused, g_job_timeouts, D::kJobMs / 1000.0, g_groups,
            g_gp.Active(), g_gp.sent, g_gp.completed, g_gp.refused, g_gp.given_up, g_gp.stale_removed, g_lost_left, g_lost_left == 1 ? "y" : "ies", g_lost_taken,
            g_lost_refused, g_lock_out, g_lock_out == 1 ? "y" : "ies", g_hint_posted, g_reason_lines);
        Log("[dlv] status (r16 B3): delivery_lost %d; lost jobs (host): %u started, %u delivered by his game (%u completed, %u gone from his registry), %u fell back "
            "(last: %s), %u order(s) made by the handler (byte check %s); %u waiting, %s; %u queued, %u GONE(s) again, %u full",
            g_lost_mode, g_lost_started, g_lost_delivered, g_lost_completed, g_lost_gone, g_lost_fell, D::LostWhyText(g_lost_last), g_lost_made,
            g_lost_sites < 0 ? "not run yet" : g_lost_sites ? "ok" : "FAILED", g_lostq.n, g_lr.on ? (g_lr.phase == 2 ? "one watched" : "one running") : "none running",
            g_lostq.queued, g_lostq.dups, g_lostq.fulls);
        for (const D::GPending& gp : g_gp.p)
            if (gp.st != D::PendState::free)
                Log("[dlv] status:   group #%08X order %llu, %u piece(s) (%u sent%s)", gp.req.dlv, static_cast<unsigned long long>(gp.req.key), gp.req.n, gp.sent,
                    gp.st == D::PendState::accepted ? ", accepted" : "");
        for (const D::Record& x : g_ledger.r)
            if (x.used) Log("[dlv] status:   delivery #%08X sid %u NameCode 0x%08X order %u: %s%s", x.dlv, x.sid, x.code, x.order, D::VerdictText(x.verdict), x.group ? " (a group)" : "");
        for (const D::Pending& p : g_pend.p)
            if (p.st != D::PendState::free) Log("[dlv] status:   waiting #%08X sid %u (%u sent%s)", p.req.dlv, p.req.sid, p.sent, p.st == D::PendState::accepted ? ", accepted" : "");
        char q[400];
        Queues(q, sizeof(q));
        Log("[dlv] status:   the mission system's event lists (a save waits while any is not empty): %s", q);
        Put(msg, cap, "delivery: %s; ledger %u, completed %u; waiting %u", g_on ? "on" : D::GateText(g_gate), g_ledger.runs, g_completed, g_pend.Active());
        return true;
    }
    if (op == 3) {
        if (!(v[1] >= 0 && v[1] <= 4294967295.0)) return Put(msg, cap, "delivery 3 <order id | 0: every running order>"), false;
        if (g_role != 0 && !coop::WorldReady(nullptr)) return Put(msg, cap, "delivery 3: not in the world"), false;  // solo: reads only, every one checked
        if (v[1] < 1) {
            const unsigned k = ListRunning();
            Log("[dlv] %s: %u running order(s) listed (byte checks %s)", RoleName(), k, SitesOk() ? "ok" : "FAILED: no delivery points read");
            Put(msg, cap, "delivery 3 0: %u running order(s)", k);
            return true;
        }
        const std::uint64_t id = static_cast<std::uint64_t>(v[1]);
        const Order o = OrderNow(id);
        char name[96] = "";
        story::MissionName(id, name, sizeof(name));
        Log("[dlv] %s: order %llu (%s): %s; attempt %u (%s), state %u (%s); resource kind %u; delivery point %d", RoleName(), static_cast<unsigned long long>(id),
            name[0] ? name : "no name read", o.read ? "read" : "NOT read", o.attempt, storyrules::AttemptRunning(o.attempt) ? "running" : "not running", o.ostate,
            o.ostate == D::kOrderCompleted ? "completed" : "not completed", o.kind, o.point_ok ? static_cast<int>(o.point) : -1);
        // round 50 (r14, the prepper report's P0 probe): the destination object (its RTTI; a DSDeliveryPointInfoResource's +0x80
        // transform) and Sam's distance to it: the place a deliverable notice would measure from
        story::InfoView iv;
        std::uintptr_t obj = 0;
        std::uint32_t pt = 0;
        if (SitesOk() && story::MissionInfoOf(id, &iv) && iv.res && CallDest(iv.res, &pt, &obj) && obj) {
            const std::uintptr_t rt = mem::RttiOf(obj);
            const char* rn = rt ? mem::RttiName(rt) : nullptr;
            double p[3] = {};
            const bool is_point = rt && mem::DerivesFrom(rt, "DSDeliveryPointInfoResource") && mem::Read(obj + 0x80, p, sizeof(p));
            double sd = -1;
            game::Entity* e = nullptr;
            game::WorldTransform t{};
            if (is_point && game::TryGetLocalPlayer(&e) && e && game::TryGetTransform(e, &t))
                sd = std::sqrt((t.pos.x - p[0]) * (t.pos.x - p[0]) + (t.pos.y - p[1]) * (t.pos.y - p[1]) + (t.pos.z - p[2]) * (t.pos.z - p[2]));
            Log("[dlv] %s: order %llu's destination object: %s (point %u)%s; at (%.2f, %.2f, %.2f), %.1f m from Sam", RoleName(), static_cast<unsigned long long>(id),
                rn ? rn : "no RTTI name", pt, is_point ? ", a DSDeliveryPointInfoResource (+0x80 transform)" : ", NOT a delivery point resource", p[0], p[1], p[2], sd);
        }
        Put(msg, cap, "order %llu: state %u, point %d", static_cast<unsigned long long>(id), o.ostate, o.point_ok ? static_cast<int>(o.point) : -1);
        return true;
    }
    if (op == 6) {  // r23, read only: what his next results screen would show, and the routes his game keeps per order
        DumpResults();
        route::Dump(RoleName());
        return Put(msg, cap, "delivery 6: the results list and the routes are in the log"), true;
    }
    if (op == 7) {  // r23: the control runs
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "delivery 7: dev tools and redirected saves only"), false;
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "delivery 7: not in the world"), false;
        const int what = static_cast<int>(v[1]);
        if (what == 1) {
            const bool ok = OpenResults();
            Log("[dlv] %s: dev op: his results screen: %s", RoleName(), ok ? "asked for (the game opens it when the list holds a record)" : "NOT asked for (byte check or a fault)");
            return Put(msg, cap, "delivery 7 1: %s", ok ? "asked for" : "NOT asked for"), ok;
        }
        if (what == 2) {
            const std::int32_t bad = v[2] != 0 && v[2] >= -2147483648.0 && v[2] <= 2147483647.0 ? static_cast<std::int32_t>(v[2]) : static_cast<std::int32_t>(0x80338E70u);
            const bool ok = route::Plant(bad);
            Log("[dlv] %s: dev op: a route with the range [%d, %d) planted and another one erased in the recorder's next job: %s", RoleName(), bad, bad, ok ? "queued" : "NOT queued");
            return Put(msg, cap, "delivery 7 2: %s", ok ? "queued" : "NOT queued"), ok;
        }
        if (what == 3) {
            const int m = static_cast<int>(v[2]);
            g_push_drop = (m & 1) != 0, route::SetGuard((m & 2) != 0), route::SetErase((m & 4) != 0);
            Log("[dlv] %s: dev op: r23's fixes now: a lost job's record %s, the route guard %s, a lost job's route %s", RoleName(), m & 1 ? "dropped" : "PUSHED", m & 2 ? "on" : "OFF",
                m & 4 ? "erased" : "LEFT");
            return Put(msg, cap, "delivery 7 3: fixes %d", m & 7), true;
        }
        return Put(msg, cap, "delivery 7: 1 open the results screen, 2 [n] plant a bad route, 3 <1 record + 2 guard + 4 erase> the fixes on"), false;
    }
    if (!g_on) return Put(msg, cap, "delivery: %s", D::GateText(g_gate)), false;
    if (op == 1 || op == 2 || op == 4 || op == 5) {
        if (g_role != 2) return Put(msg, cap, "delivery %d: the guest only", op), false;
        if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "delivery %d: dev tools and redirected saves only", op), false;
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "delivery %d: not in the world", op), false;
    }
    if (op == 1) {
        const std::uint16_t sid = v[1] >= 1 && v[1] <= 65535 ? static_cast<std::uint16_t>(v[1]) : 0;
        handover::ProxyView pv;
        if (!ProxyOf(sid, &pv)) return Put(msg, cap, "delivery 1: no proxy of the host's on her"), false;
        const Order o = OrderNow(pv.order);
        const bool ok = Ask(pv.sid, o.point_ok ? o.point : 0xFFFFFFFFu, true, "dev op (no terminal)");
        Put(msg, cap, "delivery 1: piece sid %u %s", pv.sid, ok ? "asked of the host" : "not asked");
        return ok;
    }
    if (op == 2) {
        const std::uint16_t sid = v[1] >= 1 && v[1] <= 65535 ? static_cast<std::uint16_t>(v[1]) : 0;
        handover::ProxyView pv;
        if (!ProxyOf(sid, &pv)) return Put(msg, cap, "delivery 2: no proxy of the host's on her"), false;
        Piece p;
        const Order o = OrderNow(pv.order);
        if (!ReadPiece(pv.slot, p) || p.code != pv.code) return Put(msg, cap, "delivery 2: her proxy was not read at its slot"), false;
        if (!o.point_ok) return Put(msg, cap, "delivery 2: her order %u's delivery point was not read", pv.order), false;
        const unsigned before = g_filtered;
        // r15 B3: every proxy of hers of that order is given to the builder, as her terminal gives it every piece on her Sam
        std::uintptr_t bags[D::kGroupMax] = {p.bag};
        unsigned nb = 1;
        handover::ProxyView all[handrules::kMaxProxies];
        const unsigned na = handover::ProxiesNow(all, handrules::kMaxProxies);
        for (unsigned k = 0; k < na && nb < D::kGroupMax; ++k) {
            Piece q;
            if (all[k].sid == pv.sid || all[k].order != pv.order || !ReadPiece(all[k].slot, q) || q.code != all[k].code || !q.use) continue;
            bags[nb++] = q.bag;
        }
        ExecOut e;
        ++g_exec;
        g_dev_eval = true;
        const bool called = Exec(bags, nb, o.point, pv.order, true, true, 0, &e);
        g_dev_eval = false;
        if (e.fault) ++g_exec_fault;
        Piece after;
        ReadPiece(pv.slot, after);
        const bool still = after.read && after.use && after.code == pv.code && !(after.flags & kBagDelivered);
        Log("[dlv] guest: dev op: her own terminal path for her proxy of piece sid %u (NameCode 0x%08X, her slot #%d, her order %u: attempt %u state %u; %u proxy piece(s) "
            "of that order given to the builder) at point %u: %s; the request %u entr%s (%u other(s) taken out), her order's entry %s%s; the evaluation %s; the detour took %u entr%s out; afterwards her proxy %s",
            pv.sid, pv.code, pv.slot, pv.order, o.attempt, o.ostate, nb, o.point, !called ? "NOT called" : e.fault ? "FAULTED (caught)" : "called", e.entries,
            e.entries == 1 ? "y" : "ies", e.others, e.entry ? "built" : "NOT built (her game does not take that piece for her order there)",
            e.entry ? (e.sel ? ", selected" : e.part ? ", partial (her proxy is matched by its NameCode)" : ", NOT selected") : "", e.stage >= 2 ? (e.taken ? "TOOK her proxy (consumed in her sandbox)" : "did not take her proxy") : "not run",
            g_filtered - before, g_filtered - before == 1 ? "y" : "ies", still ? "is still on her (not consumed)" : "is NOT there any more");
        LogEntries(e);
        Put(msg, cap, "delivery 2: %s", e.stage >= 2 ? (e.taken ? "her proxy was consumed" : "her proxy kept, the host asked") : "not evaluated");
        return called && !e.fault;
    }
    if (op == 4) {
        if (!g_have_last) return Put(msg, cap, "delivery 4: no request sent yet"), false;
        D::Req r = g_last_req;
        r.attempt = 200;
        const bool ok = scene::PeerTakesDelivery() && SendReq(r);
        Log("[dlv] guest: dev op: delivery #%08X (piece sid %u) sent again with the same id: %s", r.dlv, r.sid, ok ? "sent (the host must answer from his ledger)" : "NOT sent");
        Put(msg, cap, "delivery 4: #%08X %s", r.dlv, ok ? "sent again" : "not sent");
        return ok;
    }
    if (op == 5) {  // r15 B3: her terminal path for a piece of hers at her slot (a lost-cargo twin the host holds for her), at `point`
        int slot = v[1] >= 0 && v[1] < kBagMax ? static_cast<int>(v[1]) : -1;
        if (v[1] < 0) {  // -1: her first piece the host holds for her (lost_take)
            std::uint32_t hc[32] = {}, hi[32] = {};
            if (wcargo::HeldForHer(hc, hi, 32) > 0) slot = static_cast<int>(hi[0]);
        }
        Piece p;
        if (slot < 0 || !ReadPiece(slot, p) || !p.use || !p.code) return Put(msg, cap, "delivery 5 <her slot | -1: her first held piece> [point]: no piece of hers there"), false;
        const Order o = OrderNow(p.mission);
        const std::uint32_t point = v[2] >= 1 && v[2] <= 4294967295.0 ? static_cast<std::uint32_t>(v[2]) : o.point_ok ? o.point : 0xFFFFFFFFu;
        if (o.read)
            Log("[dlv] guest: dev op: her piece #%d's order 0x%llX: attempt %u, state %u, resource kind %u, delivery point %d", slot, static_cast<unsigned long long>(p.mission),
                o.attempt, o.ostate, o.kind, o.point_ok ? static_cast<int>(o.point) : -1);
        if (point == 0xFFFFFFFFu) return Put(msg, cap, "delivery 5: no delivery point (give one: delivery 5 <slot> <point>)"), false;
        const unsigned before = g_filtered, lost_before = g_lost_taken;
        ExecOut e;
        ++g_exec;
        g_dev_eval = true;
        g_build_mode = v[2] < 0 ? 1 : 0;  // r15 B3 probe: delivery 5 <slot> -1: the builder's mode 1 (its list of every running order)
        bool called = Exec(p.bag, point, p.mission, true, true, 0, &e);
        if (called && !e.fault && !e.entries && !g_build_mode) {  // no entry in mode 0: mode 1 tried once
            Log("[dlv] guest: dev op: the builder (mode 0) made no entry for her piece #%d at point %u: mode 1 tried", slot, point);
            e = ExecOut{}, g_build_mode = 1;
            called = Exec(p.bag, point, p.mission, true, true, 0, &e);
        }
        const int mode = g_build_mode;
        g_build_mode = 0;
        g_dev_eval = false;
        if (e.fault) ++g_exec_fault;
        Piece after;
        ReadPiece(slot, after);
        const bool still = after.read && after.use && after.code == p.code && !(after.flags & kBagDelivered);
        Log("[dlv] guest: dev op: her own terminal path for her piece #%d (NameCode 0x%08X, order key 0x%llX%s, flags 0x%X) at point %u (builder mode %d): %s; the request %u entr%s (%u "
            "other(s) taken out), the piece's entry %s%s; the evaluation %s; the detour took %u entr%s out, %u lost-cargo piece(s) noted delivered in her sandbox; "
            "afterwards the piece %s",
            slot, p.code, static_cast<unsigned long long>(p.mission), D::IsLostKey(p.mission) ? ": a lost-cargo order" : "", p.flags, point, mode,
            !called ? "NOT called" : e.fault ? "FAULTED (caught)" : "called", e.entries, e.entries == 1 ? "y" : "ies", e.others, e.entry ? "built" : "NOT built",
            e.entry ? (e.sel ? ", selected" : e.part ? ", partial" : ", NOT selected") : "", e.stage >= 2 ? (e.taken ? "TOOK it (delivered in her sandbox)" : "did not take it") : "not run",
            g_filtered - before, g_filtered - before == 1 ? "y" : "ies", g_lost_taken - lost_before, still ? "is still on her" : "is NOT there any more");
        LogEntries(e);
        Put(msg, cap, "delivery 5: %s", e.stage >= 2 ? (e.taken ? "delivered in her sandbox" : "kept") : "not evaluated");
        return called && !e.fault;
    }
    Put(msg, cap, "delivery: 0 status, 1 [sid] ask the host (guest), 2 [sid] her terminal path (guest), 3 <order id> the order's point, 4 the last request again (guest), "
                  "5 <her slot | -1> [point] her terminal path for that piece (guest), 6 the results list and the routes, 7 <1 | 2 | 3> r23's control runs");
    return false;
}

}  // namespace st::delivery
