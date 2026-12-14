// Round 43 (M9 G67 + G74): her delivery of the host's order cargo, completed in his world (delivery.hpp; the pure part in
// delivery_rules.hpp; docs/coop-session.md "Deliveries").
#include "delivery.hpp"

#include <windows.h>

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
#include "delivery_rules.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "handover.hpp"
#include "like_relay.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "order_relay.hpp"
#include "order_rules.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "story_rules.hpp"
#include "story_state.hpp"
#include "world_cargo.hpp"

namespace st::delivery {
namespace {
namespace D = dlvrules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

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
};
bool g_likes_show = false;  // round 50: delivery_likes_show=1 (session.ini)
int g_res_sites = -1;       // the results manager's byte checks (-1 not checked)
bool CreditTakes();         // round 50: the host takes CRD1 (below)
Job g_job;
unsigned g_completed = 0, g_delivered = 0, g_refused = 0, g_failed = 0;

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
bool CallDest(std::uintptr_t res, std::uint32_t* point, std::uintptr_t* obj_out = nullptr) noexcept {
    __try {
        const std::uintptr_t vt = *reinterpret_cast<std::uintptr_t*>(res);
        const std::uintptr_t obj = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(*reinterpret_cast<std::uintptr_t*>(vt + kVfDest))(res);
        if (!obj) return false;
        if (obj_out) *obj_out = obj;
        const std::uintptr_t vt2 = *reinterpret_cast<std::uintptr_t*>(obj);
        *point = reinterpret_cast<std::uint32_t (*)(std::uintptr_t)>(*reinterpret_cast<std::uintptr_t*>(vt2 + kVfPoint))(obj);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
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
    std::uint8_t any = 0;
    unsigned entries = 0, others = 0, other_pieces = 0, deselected = 0, others_taken = 0;
    bool wants_more = false;  // the order's entry holds pieces besides `bag` (this Sam's own of that order, added by the builder)
    int elsewhere = 0;        // pieces of that order in this world outside the request (the order's completion would delete them)
    unsigned selected_more = 0;  // joined pieces the mod selected (the builder adds them unselected)
    struct Ent {
        std::uint64_t key = 0;
        int pieces = 0;
        bool has = false;
        std::uint8_t sel = 0, part = 0;
    } ent[4];
    std::uint32_t flags_after = 0;
};
alignas(16) std::uint8_t g_req[0x80];
std::uintptr_t g_bag_slot = 0;
// The request at `point` for `bag` (the builder adds the orders' pieces on this Sam too: every other entry, and every other piece
// of the order's entry, is taken out first), the evaluation (through the detour on the guest), the post, the reset.
// `join`: those other pieces stay in the delivery (the guest's dev op; the host's dev-only proof); else nothing is evaluated.
// `part`: a partial entry (+0x44: her proxy is matched by NameCode, not by the order) is evaluated too (the guest's dev op only).
void ExecRaw(std::uintptr_t dobj, std::uintptr_t bag, std::uint32_t point, std::uint64_t key, bool join, bool part, int order_total, ExecOut* o) {
    const std::uintptr_t req = reinterpret_cast<std::uintptr_t>(g_req);
    std::memset(g_req, 0, sizeof(g_req));
    reinterpret_cast<FnReset>(A(kReset))(req);
    g_bag_slot = bag;
    PieceList list;
    list.n = 1, list.cap = 1, list.data = &g_bag_slot;
    reinterpret_cast<FnBuild>(A(kBuild))(dobj, 0, &list, static_cast<std::int32_t>(point), req);
    o->stage = 1;
    const int n = *reinterpret_cast<std::int32_t*>(req + kReqN);
    const std::uintptr_t ent = *reinterpret_cast<std::uintptr_t*>(req + kReqEntries);
    o->entries = n > 0 ? static_cast<unsigned>(n) : 0;
    std::uintptr_t mine = 0;
    for (int i = 0; i < n && i < 64 && ent; ++i) {
        const std::uintptr_t e = ent + kEntryStride * static_cast<unsigned>(i);
        const bool ours = *reinterpret_cast<std::uint64_t*>(e) == key;
        const int pn = *reinterpret_cast<std::int32_t*>(e + kEntryPieceN);
        const std::uintptr_t pp = *reinterpret_cast<std::uintptr_t*>(e + kEntryPieces);
        bool has = false;
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t pb = *reinterpret_cast<std::uintptr_t*>(pp + kPieceStride * static_cast<unsigned>(j) + kPieceBag);
            if (pb == bag) has = true;
            else if (ours && pb) ++o->other_pieces;  // a cargo slot of the order without a piece in this world (0) is no piece of his
        }
        if (i < 4) {
            ExecOut::Ent& d = o->ent[i];
            d.key = *reinterpret_cast<std::uint64_t*>(e), d.pieces = pn, d.has = has;
            d.sel = *reinterpret_cast<std::uint8_t*>(e + kEntrySel), d.part = *reinterpret_cast<std::uint8_t*>(e + kEntryPart);
        }
        if (ours && has) {
            mine = e;
            o->entry = true;
            o->sel = *reinterpret_cast<std::uint8_t*>(e + kEntrySel) != 0;
            o->part = *reinterpret_cast<std::uint8_t*>(e + kEntryPart) != 0;
        } else {
            *reinterpret_cast<std::uint8_t*>(e + kEntrySel) = 0;
            *reinterpret_cast<std::uint8_t*>(e + kEntryPart) = 0;
            ++o->others;
        }
    }
    // The order's entry, full (+0x40) or partial (+0x44, the game's own partial delivery), is run only when `bag` is its one piece,
    // or with `join` (every piece of his in it delivered with hers). Never with pieces of that order elsewhere in his world: the
    // order's completion queues its cargo for deletion (0x143348F70 -> MS+0x81540 -> 0x1433B55E0 deletes every piece of the order).
    bool run = false;
    if (mine && (o->sel || (o->part && part))) {
        o->wants_more = o->other_pieces > 0;
        const int pn = static_cast<int>(o->other_pieces) + 1;  // the pieces of this world in the entry (hers and his others)
        o->elsewhere = order_total > pn ? order_total - pn : 0;
        run = (join || !o->wants_more) && o->elsewhere == 0;
        // The builder adds his other pieces unselected (+0x17 bit 0: the terminal's own piece selection): joined, every one is
        // selected, so the order's completion takes them all (none left for its cargo deletion).
        if (run && join && o->wants_more) {
            const std::uintptr_t pp = *reinterpret_cast<std::uintptr_t*>(mine + kEntryPieces);
            const int rows = *reinterpret_cast<std::int32_t*>(mine + kEntryPieceN);  // every row, the empty cargo slots too (pn counts pieces)
            for (int j = 0; j < rows && j < 64 && pp; ++j) {
                const std::uintptr_t pe = pp + kPieceStride * static_cast<unsigned>(j);
                if (!*reinterpret_cast<std::uintptr_t*>(pe + kPieceBag)) continue;  // a cargo slot without a piece: never selected
                std::uint8_t& f = *reinterpret_cast<std::uint8_t*>(pe + kPieceFlags);
                if (!(f & 1)) f |= 1, ++o->selected_more;
            }
        }
    }
    if (run) {
        reinterpret_cast<FnEval>(A(kEval))(dobj, req, 0);
        o->stage = 2;
        o->flags_after = *reinterpret_cast<std::uint32_t*>(bag + kBagFlags);
        o->taken = (o->flags_after & kBagDelivered) != 0;
        const int pn = *reinterpret_cast<std::int32_t*>(mine + kEntryPieceN);
        const std::uintptr_t pp = *reinterpret_cast<std::uintptr_t*>(mine + kEntryPieces);
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t other = *reinterpret_cast<std::uintptr_t*>(pp + kPieceStride * static_cast<unsigned>(j) + kPieceBag);
            if (other && other != bag && (*reinterpret_cast<std::uint32_t*>(other + kBagFlags) & kBagDelivered)) ++o->others_taken;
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
    for (int i = 0; i < 6; ++i) n[i] = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x10u * static_cast<unsigned>(i));
    int w = std::snprintf(out, cap, "counts %d %d %d %d %d %d", n[0], n[1], n[2], n[3], n[4], n[5]);
    const std::uintptr_t ev = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 8);
    for (int i = 0; i < n[0] && i < 4 && ev && w > 0 && static_cast<std::size_t>(w) < cap; ++i)
        w += std::snprintf(out + w, cap - w, "; event %d: key %llu kind %u", i, static_cast<unsigned long long>(*reinterpret_cast<const std::uint64_t*>(ev + 0x10u * i)),
                           *reinterpret_cast<const std::uint8_t*>(ev + 0x10u * i + 8));
    const std::uintptr_t ks = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 0x38);
    for (int i = 0; i < n[3] && i < 4 && ks && w > 0 && static_cast<std::size_t>(w) < cap; ++i)
        w += std::snprintf(out + w, cap - w, "; completed key %d: %llu", i, static_cast<unsigned long long>(*reinterpret_cast<const std::uint64_t*>(ks + 8u * i)));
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
    const std::int32_t n = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x30);
    const std::uintptr_t ks = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 0x38);
    for (std::int32_t i = 0; i < n && ks; ++i)
        if (*reinterpret_cast<const std::uint64_t*>(ks + 8u * static_cast<unsigned>(i)) == key) o->listed = true;
    o->taken_before = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x50);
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
    __try {
        QueuesRaw(ms, out, cap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::snprintf(out, cap, "FAULTED (caught)");
    }
}
bool Exec(std::uintptr_t bag, std::uint32_t point, std::uint64_t key, bool join, bool part, int order_total, ExecOut* o) noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    const std::uintptr_t dobj = ms ? mem::Q(ms + kMsDelivery) : 0;
    if (!dobj) return false;
    __try {
        ExecRaw(dobj, bag, point, key, join, part, order_total, o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        o->fault = true;
    }
    return true;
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
    D::Ans a;
    a.verdict = x.verdict, a.why = x.why, a.dlv = x.dlv, a.sid = x.sid, a.code = x.code, a.order = x.order, a.ostate = x.ostate;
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
long long CompletionLikes(const D::Record& x) {
    D::LikesSeen s;
    std::int64_t after = 0;
    s.counter_ok = g_job.likes_ok && likes::ReadCounter(&after);
    s.before = g_job.likes_before, s.after = after;
    std::int32_t res_after = 0;
    std::uintptr_t newest = 0;
    const bool res = g_job.res_ok && ReadResults(&res_after, &newest);
    long long rec_likes = 0, bonus = 0;
    s.record_ok = res && res_after == g_job.res_before + 1 && RecordLikes(newest, &rec_likes, &bonus);
    s.record = rec_likes;
    D::LikesFrom from = D::LikesFrom::none;
    bool agree = true;
    const long long n = D::AwardedLikes(s, &from, &agree);
    char rec[96];
    if (s.record_ok) std::snprintf(rec, sizeof(rec), "%lld (bonus %lld)", rec_likes, bonus);
    else std::snprintf(rec, sizeof(rec), "not read");
    Log("[dlv] host: delivery #%08X: his game's completion awarded %lld like(s) (from %s; the counter %s%lld -> %lld, the result record says %s; the results list "
        "%s%d -> %d%s)%s", x.dlv, n, D::LikesFromText(from), s.counter_ok ? "" : "NOT read: ", static_cast<long long>(s.before), static_cast<long long>(s.after), rec,
        res ? "" : "NOT read: ", static_cast<int>(g_job.res_before), static_cast<int>(res_after), res && res_after > g_job.res_before ? ", left for his next result screen" : "",
        agree ? "" : " (the counter's growth differs: another like in the same frames?)");
    if (!g_likes_show || n <= 0) return n;
    char why[160];
    likes::ShowCounted(static_cast<unsigned>(n > 0xFFFF ? 0xFFFF : n), s.counter_ok ? s.before : s.after - n, why, sizeof(why));
    const char* no = nullptr;
    if (!likes::SendDeliveryLikes(static_cast<unsigned>(n > 0xFFFF ? 0xFFFF : n), x.dlv, &no))
        Log("[dlv] host: delivery #%08X: her receipt NOT sent: %s", x.dlv, no ? no : "?");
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
    in.on = g_on, in.world_ready = coop::WorldReady(nullptr), in.busy = g_job.on;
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
    g_job.on = true, g_job.dlv = r.dlv, g_job.req = r;
    Finish(*x, D::Verdict::accepted, D::Why::ok, o.ostate);
}

// The job: his piece delivered through the game's own terminal path (game thread, the tick after the request).
void RunJob(double now) {
    D::Record* x = g_ledger.Find(g_job.dlv);
    if (!x) {
        g_job.on = false;
        return;
    }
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
    const std::int32_t nd = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x30);
    const std::int32_t nf = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x40);
    const std::int32_t nt = *reinterpret_cast<const std::int32_t*>(ms + kMsQueues + 0x50);
    if (nd <= 0 && nf <= 0 && nt <= 0) return 0;
    const std::uintptr_t kd = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 0x38);
    const std::uintptr_t kf = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 0x48);
    const std::uintptr_t kt = *reinterpret_cast<const std::uintptr_t*>(ms + kMsQueues + 0x58);
    for (std::int32_t i = 0; i < nd; ++i)
        if (!kd || *reinterpret_cast<const std::uint64_t*>(kd + 8u * static_cast<unsigned>(i)) != key) return -1;
    for (std::int32_t i = 0; i < nf; ++i)
        if (!kf || *reinterpret_cast<const std::uint64_t*>(kf + 16u * static_cast<unsigned>(i)) != key) return -1;
    for (std::int32_t i = 0; i < nt; ++i)
        if (!kt || *reinterpret_cast<const std::uint64_t*>(kt + 8u * static_cast<unsigned>(i)) != key) return -1;
    if (nd > 0 && !reinterpret_cast<FnFinish>(A(kFinish))(ms, key, 0, 0)) reinterpret_cast<FnFinish>(A(kFinishB))(ms, key, 0, 0);
    reinterpret_cast<FnMs>(A(kDropDone))(ms);
    reinterpret_cast<FnMs>(A(kDropDeferred))(ms);
    reinterpret_cast<FnMs>(A(kDeleteTaken))(ms);
    return nt > 0 ? 2 : 1;
}
void CleanStep(double now) {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms) return;
    int r = 0;
    const int left = OrderPieces(g_job.mission);  // never deleted by the leave: it deletes every piece of the order
    if (left > 0) {
        if (!g_job.clean_logged) {
            g_job.clean_logged = true;
            Log("[dlv] host: delivery #%08X: the terminal's leave NOT run: %d piece(s) of his order not delivered would be deleted by it (kept; his saves wait until "
                "his game ends that delivery itself)", g_job.dlv, left);
        }
        return;
    }
    __try {
        r = CleanRaw(ms, g_job.mission);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        r = -2;
    }
    if (r == 0) return;
    char q[400];
    Queues(q, sizeof(q));
    if (r > 0) {
        if (r == 2) g_job.cleaned = true;
        Log("[dlv] host: delivery #%08X: the terminal's leave run %.1f s after the delivery (%s); the lists now: %s", g_job.dlv, (now - g_job.t_taken) / 1000.0,
            r == 2 ? "his order's taken pieces deleted, the order's cargo queue emptied" : "the order lists emptied", q);
        return;
    }
    if (!g_job.clean_logged) {
        g_job.clean_logged = true;
        Log("[dlv] host: delivery #%08X: the terminal's leave NOT run: %s (%s)", g_job.dlv, r == -2 ? "FAULTED (caught)" : "the lists hold another order's keys", q);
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
        CleanStep(now);
        if (!g_job.cleaned && now - g_job.t_taken < 5000) return;  // the order's completion queues its cargo a frame or more later
        if (!g_job.cleaned)
            Log("[dlv] host: delivery #%08X: the terminal's leave not completed 5 s after the delivery (his taken pieces stay marked delivered)", g_job.dlv);
        g_job.cleaned = true;
    }
    const Order o = OrderNow(g_job.req.order ? g_job.req.order : x->order);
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
    if (v == D::Verdict::completed) likes = CompletionLikes(*x);
    Finish(*x, v, w, o.ostate);
    G74(true, g_likes_show ? likes : -1);
}

void HostTick(double now) {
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
void Filter(std::uintptr_t req) {
    const std::uintptr_t mgr = Mgr();
    const int n = *reinterpret_cast<std::int32_t*>(req + kReqN);
    const std::uintptr_t ent = *reinterpret_cast<std::uintptr_t*>(req + kReqEntries);
    const std::uint32_t point = *reinterpret_cast<std::uint32_t*>(req);
    for (int i = 0; i < n && i < 64 && ent; ++i) {
        const std::uintptr_t e = ent + kEntryStride * static_cast<unsigned>(i);
        if (!*reinterpret_cast<std::uint8_t*>(e + kEntrySel) && !*reinterpret_cast<std::uint8_t*>(e + kEntryPart)) continue;
        const std::uint64_t key = *reinterpret_cast<std::uint64_t*>(e);
        const int pn = *reinterpret_cast<std::int32_t*>(e + kEntryPieceN);
        const std::uintptr_t pp = *reinterpret_cast<std::uintptr_t*>(e + kEntryPieces);
        bool out = false;
        for (int j = 0; j < pn && j < 64 && pp; ++j) {
            const std::uintptr_t pe = pp + kPieceStride * static_cast<unsigned>(j);
            const std::uintptr_t bag = *reinterpret_cast<std::uintptr_t*>(pe + kPieceBag);
            const int idx = IndexOf(mgr, bag);
            if (idx < 0) continue;
            const std::uintptr_t li = *reinterpret_cast<std::uintptr_t*>(bag + kItem);
            const std::uint32_t code = li ? *reinterpret_cast<std::uint32_t*>(li + kLiCode) : 0;
            const std::uint16_t sid = code ? handover::ProxySidAt(static_cast<std::uint32_t>(idx), code) : 0;
            if (!sid) continue;
            handover::ProxyView pv;
            const std::uint32_t porder = ProxyOf(sid, &pv) ? pv.order : 0;
            const D::EntryAct act = D::EntryActFor(key, porder);
            if (act == D::EntryAct::take_out) out = true;
            else *reinterpret_cast<std::uint8_t*>(pe + kPieceFlags) &= static_cast<std::uint8_t>(~1u), ++g_deselected;
            if (g_q_n < kQueue) {
                Refusal& q = g_q[g_q_n++];
                q.dev = g_dev_eval, q.sid = sid, q.idx = static_cast<std::uint32_t>(idx), q.code = code, q.point = point;
                q.deselected = act != D::EntryAct::take_out, q.key = key, q.order = act == D::EntryAct::take_out ? porder : 0;
            } else {
                ++g_queue_lost;
            }
        }
        if (out) {
            *reinterpret_cast<std::uint8_t*>(e + kEntrySel) = 0;
            *reinterpret_cast<std::uint8_t*>(e + kEntryPart) = 0;
            ++g_filtered;
        }
    }
}
bool FilterSafe(std::uintptr_t req) noexcept {
    __try {
        Filter(req);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void H_Eval(std::uintptr_t dobj, std::uintptr_t req, std::uint8_t flag) {
    if (g_on && req && !FilterSafe(req)) {
        ++g_filter_fault;
        // the filter faulted part-way: while she carries a proxy of his, nothing is evaluated (nothing of hers is delivered this
        // time) rather than a request that may still hold his piece's proxy selected
        handover::ProxyView v[1];
        if (handover::ProxiesNow(v, 1)) {
            ++g_eval_skipped;
            return;
        }
    }
    o_eval(dobj, req, flag);
}

bool Delivering(std::uint16_t sid) noexcept { return g_pend.BySid(sid) != nullptr; }

bool ProxyOf(std::uint16_t sid, handover::ProxyView* out) {
    handover::ProxyView v[4];
    const unsigned n = handover::ProxiesNow(v, 4);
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

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = D::GateOf(g_role, cfg.host_save, cfg.delivery, handover::Takes());
    if (g_role == 0) return;
    std::snprintf(g_local, sizeof(g_local), "%s", cfg.player_name.c_str());
    g_likes_show = cfg.delivery_likes_show;  // round 50 (r14)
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
    Log("[dlv] %s: deliverable notices (deliverable_notice): %s", RoleName(),
        g_dn_on ? (g_role == 1 ? "on (arriving near the delivery point of an order whose cargo the guest carries for him: one native info-log line)"
                               : "on (arriving near the delivery point of an order whose cargo the host carries: one native info-log line)")
        : !cfg.deliverable_notice ? "off (deliverable_notice=0)" : "off (the delivery is off)");
}

bool Takes() noexcept { return g_on; }
bool TakesCredit() noexcept { return CreditTakes(); }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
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
        for (const D::Record& x : g_ledger.r)
            if (x.used) Log("[dlv] status:   delivery #%08X sid %u NameCode 0x%08X order %u: %s", x.dlv, x.sid, x.code, x.order, D::VerdictText(x.verdict));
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
    if (!g_on) return Put(msg, cap, "delivery: %s", D::GateText(g_gate)), false;
    if (op == 1 || op == 2 || op == 4) {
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
        ExecOut e;
        ++g_exec;
        g_dev_eval = true;
        const bool called = Exec(p.bag, o.point, pv.order, true, true, 0, &e);
        g_dev_eval = false;
        if (e.fault) ++g_exec_fault;
        Piece after;
        ReadPiece(pv.slot, after);
        const bool still = after.read && after.use && after.code == pv.code && !(after.flags & kBagDelivered);
        Log("[dlv] guest: dev op: her own terminal path for her proxy of piece sid %u (NameCode 0x%08X, her slot #%d, her order %u: attempt %u state %u) at point %u: "
            "%s; the request %u entr%s (%u other(s) taken out), her order's entry %s%s; the evaluation %s; the detour took %u entr%s out; afterwards her proxy %s",
            pv.sid, pv.code, pv.slot, pv.order, o.attempt, o.ostate, o.point, !called ? "NOT called" : e.fault ? "FAULTED (caught)" : "called", e.entries,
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
    Put(msg, cap, "delivery: 0 status, 1 [sid] ask the host (guest), 2 [sid] her terminal path (guest), 3 <order id> the order's point, 4 the last request again (guest)");
    return false;
}

}  // namespace st::delivery
