// Round 40 (M6 G50): her copy of the host's order cargo, after each load. See cargo_strip.hpp; the pure part (Classify, Decide,
// LoadPassDue, StripBroke, StripNotice) is cargo_rules.hpp, unit-tested in tests/cargo_rules_tests.cpp.
#include "cargo_strip.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "cargo_rules.hpp"
#include "coop_session.hpp"
#include "game_actions.hpp"
#include "handover.hpp"
#include "log.hpp"
#include "online_gate.hpp"
#include "order_relay.hpp"
#include "order_rules.hpp"
#include "partner_source.hpp"
#include "story_rules.hpp"
#include "story_state.hpp"

namespace st::cargostrip {
namespace {
namespace mem = partner::mem;
namespace R = cargorules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the baggage manager (order_relay.cpp's sites and fields)
constexpr std::uintptr_t kBagMgrGlobal = 0x147BF4968, kBagAddTemp = 0x142CD1380, kBagEnd = 0x142CA898B, kBagPlaceHeld = 0x142CD9107,
                         kBagMission = 0x141FFF050;
constexpr std::uintptr_t kBagArray = 0x20, kBagStride = 0x240, kBagUse = 0x21, kBagItem = 0x28, kBagHeld = 0x80, kBagMissionOff = 0xB0;
constexpr unsigned kBagMax = 7832;
constexpr std::uintptr_t kBagAmount = 0x100;  // round 42 (G63): a piece's amount (f32; the terminal commit's material sum, 0x142D10D74)
constexpr std::uintptr_t kListAttr = 0x3A, kListCode = 0x34;  // +0x3A attribute, +0x3B case, +0x3E volume

// ---------------------------------------------------------------- the delete (verified in Ghidra, round 40)
// The DSBaggage2Manager script export DeleteBaggage(u32 id) (registered in 0x142C06C30: "DSBaggage2Manager_sExportedDeleteBaggage")
// is the thunk 0x142CD1460 (jmp 0x142CD6D40). Its body builds a request on the stack (+0 u8 type 2, +4 -1 = 'by id', +8 the
// id, +0xC 0x1FFFFF, +0x10 0x4F) and pushes it with 0x142C2A9C0 onto [0x147BF4968] +0x46D9F0 (dev_give's push; no lock: the
// game thread only). The manager's update 0x142C95530 finds the piece by the id's low 13 bits (0x142C95B2B, the slot index),
// takes it only when its +0x21 is 1, 2 or 8 (0x142C95B66), and in the type 2 branch (0x142C961C2) takes a held piece off its
// holder (0x142C50150) and queues it for deletion (0x142CA00D0, under the manager's critical section).
constexpr std::uintptr_t kDelThunk = 0x142CD1460, kDelBody = 0x142CD6D40, kDelPushSite = 0x142CD6DC2, kDelMgrLoad = 0x142CD6DC6,
                         kDelPushCall = 0x142CD6DDC, kReqPush = 0x142C2A9C0;
constexpr std::uintptr_t kConsLookup = 0x142C95B2B, kConsState = 0x142C95B66, kConsDelete = 0x142C961C2, kConsDeleteCall = 0x142C961F8,
                         kBagDelete = 0x142CA00D0;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kBagSites[] = {
    {kBagAddTemp,   "40 53 48 83 EC 20 48 8B 1D DB 35 F2 04 81 E1 FF FF 1F 00 8B C1 81 F9 FF FF 1F 00 74 30 25 FF 1F 00 00 48 8D 04 C0 48 C1 E0 06 "
                    "80 7C 18 41 00 74 1C 48 8D 53 20 48 03 D0", "baggage array (+0x20, 0x240 each, +0x21 in use)"},
    {kBagPlaceHeld, "80 BB 80 00 00 00 01 75 2D 40 84 ED 74 76 48 8B 83 90 00 00 00 0F B6 48 01", "place step: +0x80 held"},
    {kBagMission,   "48 8B 81 B0 00 00 00 C3", "DSBaggage2_GetMissionId (+0xB0)"},
    {kBagEnd,       "49 63 88 20 D6 44 00 49 8D 98 30 D6 44 00", "baggage array end (+0x44D620)"},
};
constexpr Site kDelSites[] = {
    {kDelThunk,    "E9 ?? ?? ?? ??", "DeleteBaggage export thunk"},
    {kDelBody,     "4C 8B DC 48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 C5 F8 10 05 ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? "
                   "48 8D 54 24 40 C5 F8 11 44 24 51 C7 44 24 44 FF FF FF FF C7 44 24 4C FF FF 1F 00 C6 44 24 50 4F",
                   "DeleteBaggage body: the request (+4 -1 by id, +0xC 0x1FFFFF, +0x10 0x4F)"},
    {kDelPushSite, "89 4C 24 48 48 8B 0D ?? ?? ?? ?? 48 81 C1 F0 D9 46 00 C6 44 24 40 02 C5 F8 77 E8 ?? ?? ?? ??",
                   "DeleteBaggage: the id at +8, type 2, pushed onto the manager +0x46D9F0"},
    {kConsLookup,  "41 8B 47 08 3D FF FF 1F 00 0F 84 ?? ?? ?? ?? 25 FF 1F 00 00 48 8D 0C C0 48 C1 E1 06 49 03 CE 80 79 41 00 0F 84 ?? ?? ?? ?? "
                   "4C 8D 69 20", "the manager update finds a request's piece by the id's low 13 bits"},
    {kConsState,   "41 0F B6 4D 21 8D 41 FF 3C 01 76 ?? 80 F9 08 0F 85", "the manager update takes a piece whose +0x21 is 1, 2 or 8"},
    {kConsDelete,  "41 80 F9 02 75 ?? 41 80 BD 80 00 00 00 00 74 ?? 49 8B 8D 90 00 00 00 41 B1 01 49 8B D5 4C 89 64 24 20 44 0F B6 41 01 "
                   "48 8B 49 28 E8 ?? ?? ?? ?? 49 8B D5 49 8B CE E8 ?? ?? ?? ??", "the type 2 branch: off the holder, then deleted"},
};
// clang-format on

using DeleteFn = void (*)(std::uint32_t);

// ---------------------------------------------------------------- state (game thread unless noted)
int g_role = 0;  // 0 solo, 1 host, 2 guest
bool g_on = false, g_dev = false;
R::StripMode g_mode = R::StripMode::strip;
bool g_checked = false, g_bag_ok = false, g_del_ok = false;
std::uintptr_t g_li_vt[16] = {};
bool g_li_ok[16] = {};
unsigned g_li_n = 0;
R::LoadWatch g_watch;
unsigned g_passes = 0, g_stripped = 0, g_locked = 0, g_logged = 0, g_faults = 0;
double g_now = 0;  // the newest Tick's clock (the debug action's pass uses it)

constexpr double kSettleMs = 4000.0, kVerifyMs = 2500.0, kOrderMs1 = 3000.0, kOrderMs2 = 15000.0;
constexpr int kMaxHeld = 96, kMaxOrders = 8, kMaxBroken = 16;

struct Piece {
    std::uint32_t idx = 0, code = 0, order = 0;
    std::uint8_t use = 0, attr = 0, kase = 0, vol = 0, contents = 0;  // contents: list item +0x3C (round 40 G52: 3 a bomb)
    bool item_ok = false;
    float amount = 0;  // round 42 (G63): the slot's +0x100 (a material piece's amount)
};
struct Scan {
    Piece p[kMaxHeld];
    int n = 0, total = 0;  // total: held pieces (n may be cut at kMaxHeld)
    bool read = false;
};

// The pending checks of the newest pass.
struct Pending {
    bool verify = false, retried = false;
    double verify_at = 0;
    Piece stripped[kMaxHeld];
    int n_stripped = 0;
    int kept_before = 0;  // held pieces the pass kept (not stripped)
    std::uint32_t order[kMaxOrders] = {};
    std::uint16_t before[kMaxOrders] = {};
    bool before_read[kMaxOrders] = {};
    int n_orders = 0;
    int order_checks = 0;  // 0: none done, 1: the 3 s one, 2: both
    double order_at = 0;
    double t0 = 0;
    std::uint32_t serial = 0;
};
Pending g_pend;
std::uint32_t g_broken[kMaxBroken] = {};
int g_n_broken = 0;

std::atomic<unsigned long long> g_note_until{0};
std::atomic<int> g_note_stripped{0}, g_note_locked{0};
std::atomic<unsigned> g_note_serial{0};

bool Broken(std::uint32_t order) {
    for (int i = 0; i < g_n_broken; ++i)
        if (g_broken[i] == order) return true;
    return false;
}

void Check() {
    if (g_checked) return;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kBagSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[cargo] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    ++total;
    if (mem::RipTarget(A(kBagAddTemp + 6), 3, 7) == A(kBagMgrGlobal)) ++ok;
    else Log("[cargo] byte check FAILED: the baggage array names the baggage manager global");
    g_bag_ok = ok == total;
    int dok = 0, dtotal = 0;
    for (const Site& s : kDelSites) {
        ++dtotal;
        if (mem::CodeMatches(A(s.va), s.sig)) ++dok;
        else Log("[cargo] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    struct Rip {
        std::uintptr_t insn;
        unsigned off, len;
        std::uintptr_t want;
        const char* name;
    };
    const Rip rips[] = {
        {kDelThunk, 1, 5, kDelBody, "the DeleteBaggage thunk jumps to its body"},
        {kDelMgrLoad, 3, 7, kBagMgrGlobal, "DeleteBaggage reads the baggage manager global"},
        {kDelPushCall, 1, 5, kReqPush, "DeleteBaggage pushes with the manager's request push"},
        {kConsDeleteCall, 1, 5, kBagDelete, "the type 2 branch deletes through 0x142CA00D0"},
    };
    for (const Rip& r : rips) {
        ++dtotal;
        if (mem::RipTarget(A(r.insn), r.off, r.len) == A(r.want)) ++dok;
        else Log("[cargo] byte check FAILED: %s", r.name);
    }
    g_del_ok = g_bag_ok && dok == dtotal;
    Log("[cargo] byte checks: baggage array %d/%d (%s), DeleteBaggage and its consumer %d/%d (%s)", ok, total, g_bag_ok ? "ok" : "OFF: no pass",
        dok, dtotal, g_del_ok ? "ok" : "OFF: order cargo is locked, not stripped");
}

// The list item's class, cached per vtable: a DSGameBaggageListItem (by its Decima RTTI name).
bool ListItemOk(std::uintptr_t li) {
    const std::uintptr_t vt = li ? mem::Q(li) : 0;
    if (!vt) return false;
    for (unsigned i = 0; i < g_li_n; ++i)
        if (g_li_vt[i] == vt) return g_li_ok[i];
    const char* n = partner::TypeName(reinterpret_cast<const void*>(li));
    const bool ok = n && std::strcmp(n, "DSGameBaggageListItem") == 0;
    if (g_li_n < sizeof(g_li_vt) / sizeof(g_li_vt[0])) {
        g_li_vt[g_li_n] = vt;
        g_li_ok[g_li_n] = ok;
        ++g_li_n;
    }
    return ok;
}

// Every piece her Sam holds (+0x21 in use, +0x80 == 1).
void ReadHeld(Scan& s) {
    s.n = s.total = 0;
    s.read = false;
    if (!g_bag_ok) return;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    if (!mgr) return;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kBagStride];
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kBagArray + kBagStride * base, buf, kBagStride * cnt)) continue;
        s.read = true;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kBagStride * j;
            if (!b[kBagUse] || b[kBagHeld] != 1) continue;
            ++s.total;
            if (s.n >= kMaxHeld) continue;
            Piece& p = s.p[s.n++];
            p = Piece{};
            p.idx = base + j;
            p.use = b[kBagUse];
            std::memcpy(&p.amount, b + kBagAmount, 4);
            std::uint64_t mission = 0;
            std::uintptr_t li = 0;
            std::memcpy(&mission, b + kBagMissionOff, 8);
            std::memcpy(&li, b + kBagItem, 8);
            p.order = R::OrderIdOf(mission);
            if (ListItemOk(li)) {
                std::uint8_t f[8] = {};
                p.item_ok = mem::Read(li + kListAttr, f, sizeof(f)) && mem::Rd(li + kListCode, p.code);
                p.attr = f[0];
                p.kase = f[1];
                p.contents = f[2];
                p.vol = f[4];
            }
        }
    }
}

// A piece the classification can trust: its list item read (else it is kept: never strip what is not understood).
R::Verdict VerdictOf(const Piece& p) {
    if (!p.item_ok) return R::Verdict::personal;
    return R::Classify(p.attr, p.kase, p.order, p.contents);
}

// ---------------------------------------------------------------- round 19 (B1): the baggage-edit gate (bag_edit_gate)
// A screen that lists cargo slots keeps raw slot pointers (the hand-over menu's row binder 0x1431B7B00 crashed on a slot the
// strip cleared under it, ds.exe+0x319A0C0): no mod delete while one is up, nor for R::kBagClearMs after it closed.
static_assert(R::kBagPassGs == storyrules::kMirrorDeleteGsBlock, "the after-load work waits for the D2 mirror delete's game states");
bool g_gate = false;
bool g_menu_was = false;           // the menu bits were set at the newest stamp (Tick, game thread)
double g_menu_clear_since = -1e12; // the tick the menu bits went clear after a blocked one
unsigned g_gate_refused = 0, g_gate_deferred = 0, g_gate_drained = 0, g_gate_dropped = 0, g_gate_waits = 0;
double g_refuse_told = -1e12;

R::BagEdit EditBlockNow(bool pass) {
    if (!g_gate) return R::BagEdit::clear;
    std::uint64_t cur = 0, req = 0;
    const bool ok = game::ReadGameState(&cur, &req);
    const std::uint64_t gs = cur | req;
    double clear_ms = g_now - g_menu_clear_since;
    if (!(gs & R::kBagMenuGs) && g_menu_was) clear_ms = 0;  // closed since the newest stamp: its settle starts now
    return R::BagEditBlock(ok, gs, pass, clear_ms);
}
// Review fix (r19): the drain's gate (R::BagDrainBlock): the menu bits and their settle, then no load / area change / Game Over.
R::BagEdit DrainBlockNow() {
    if (!g_gate) return R::BagEdit::clear;
    std::uint64_t cur = 0, req = 0;
    const bool ok = game::ReadGameState(&cur, &req);
    const std::uint64_t gs = cur | req;
    double clear_ms = g_now - g_menu_clear_since;
    if (!(gs & R::kBagMenuGs) && g_menu_was) clear_ms = 0;
    return R::BagDrainBlock(ok, gs, clear_ms);
}
// Tick, both roles: the moment the menu bits clear (the settle's start).
void StampMenu(double now) {
    if (!g_gate) return;
    std::uint64_t cur = 0, req = 0;
    if (!game::ReadGameState(&cur, &req)) return;
    const bool menu = ((cur | req) & R::kBagMenuGs) != 0;
    if (!menu && g_menu_was) g_menu_clear_since = now;
    g_menu_was = menu;
}

void CallDeleteRaw(std::uint32_t idx, bool* faulted) noexcept {
    __try {
        reinterpret_cast<DeleteFn>(A(kDelThunk))(idx);
        *faulted = false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *faulted = true;
    }
}
// Review (round 19, K4): three-valued: a gate refusal is not a fault (no FAULTED line, no fault count, no Broken order).
enum class Del : std::uint8_t { made = 0, faulted, refused };
// Every mod DeleteBaggage goes through here. The gate's last line: never under a cargo screen, whichever path asked.
Del CallDelete(std::uint32_t idx) noexcept {
    if (g_gate) {
        const R::BagEdit b = EditBlockNow(false);
        if (b != R::BagEdit::clear) {
            ++g_gate_refused;
            if (g_now - g_refuse_told >= 10000) {
                g_refuse_told = g_now;
                Log("[cargo] DeleteBaggage of #%u refused: %s (a cargo screen may list it)", idx, R::BagEditWhy(b));
            }
            return Del::refused;
        }
    }
    bool faulted = true;
    CallDeleteRaw(idx, &faulted);
    return faulted ? Del::faulted : Del::made;
}

void LogPiece(const char* who, const Piece& p, R::Verdict v, R::Act a, const char* why) {
    const R::Story st = p.item_ok ? R::StoryOf(p.kase, p.contents) : R::Story::none;  // round 40 (G51-G53): the story cargo kind
    Log("[cargo] %s   #%u: 0x%08X attr %u case %u vol %u order %u state %u%s%s: %s -> %s%s%s%s", who, p.idx, p.code, p.attr, p.kase, p.vol, p.order,
        p.use, st != R::Story::none ? " " : "", st != R::Story::none ? R::StoryName(st) : "", p.item_ok ? R::VerdictName(v) : "list item not read (kept)",
        R::ActName(a), why ? " (" : "", why ? why : "", why ? ")" : "");
}

void AddOrder(Pending& pd, std::uint32_t id) {
    if (!id) return;  // round 40: a hazard (a body bag / bomb without an order link) has no order to check
    for (int i = 0; i < pd.n_orders; ++i)
        if (pd.order[i] == id) return;
    if (pd.n_orders >= kMaxOrders) return;
    const int k = pd.n_orders++;
    pd.order[k] = id;
    story::InfoView iv;
    pd.before_read[k] = story::MissionInfoOf(id, &iv);
    pd.before[k] = pd.before_read[k] ? iv.state : 0;
}

// The after-load pass: classify what her Sam holds, strip / lock / log her copies of the order cargo.
void Pass(double now, const char* why_now) {
    Check();
    ++g_passes;
    const std::uint32_t serial = coop::LocalWorldSerial();
    Scan s;
    ReadHeld(s);
    if (!s.read) {
        Log("[cargo] guest: load #%u (%s): her Sam's pieces not read (%s)", serial, why_now, g_bag_ok ? "no baggage manager" : "byte checks off");
        return;
    }
    int orders = 0;
    for (int i = 0; i < s.n; ++i)
        if (R::HostOwned(VerdictOf(s.p[i]))) ++orders;
    Log("[cargo] guest: load #%u (%s): her Sam carries %d piece(s), %d of them order cargo; strip_order_cargo=%d (%s)", serial, why_now, s.total,
        orders, static_cast<int>(g_mode), R::StripModeName(g_mode));
    Pending pd;
    pd.t0 = now;
    pd.serial = serial;
    int stripped = 0, locked = 0, logged = 0, faults = 0, refused = 0;
    for (int i = 0; i < s.n; ++i) {
        const Piece& p = s.p[i];
        const R::Verdict v = VerdictOf(p);
        if (handover::IsProxy(p.idx, p.code)) {  // round 43 (G69): a granted proxy of the host's piece is hers while the grant lasts
            ++pd.kept_before;
            LogPiece("guest:", p, v, R::Act::keep, "a granted proxy of the host's piece (G69): removed when the grant ends");
            continue;
        }
        const char* why = nullptr;
        const R::Act a = R::Decide(v, g_mode, v == R::Verdict::order && p.order && Broken(p.order), g_del_ok, p.use, &why);
        if (a == R::Act::strip) {
            const Del dr = CallDelete(p.idx);
            if (dr == Del::refused) {  // round 19 (B1): a cargo screen came up (the debug action's pass): kept, the pass runs again
                ++refused;
                ++pd.kept_before;
                LogPiece("guest:", p, v, R::Act::lock, R::BagEditWhy(EditBlockNow(false)));
                continue;
            }
            AddOrder(pd, p.order);  // its order's state before the strip
            if (dr == Del::faulted) {
                ++faults;
                Log("[cargo] guest:   #%u: DeleteBaggage FAULTED (kept on her Sam)", p.idx);
                LogPiece("guest:", p, v, R::Act::lock, "the delete call faulted");
                ++locked;
                ++pd.kept_before;
                continue;
            }
            ++stripped;
            pd.stripped[pd.n_stripped++] = p;
        } else {
            ++pd.kept_before;
            if (a == R::Act::lock) ++locked;
            else if (a == R::Act::logged) ++logged;
        }
        LogPiece("guest:", p, v, a, why);
    }
    g_stripped += stripped;
    g_locked += locked;
    g_logged += logged;
    g_faults += faults;
    if (refused) {  // round 19 (B1): re-armed through Tick's gated path (never counted as a fault or a lock)
        g_watch.any = false;
        Log("[cargo] guest: load #%u: %d order piece(s) kept: the baggage-edit gate refused the delete; the pass runs again once the screen closes", serial,
            refused);
    }
    if (logged) Log("[cargo] guest: load #%u: %d order piece(s) LEFT on her Sam (strip_order_cargo=0: the duplicate of the host's)", serial, logged);
    if (stripped || locked) {
        Log("[cargo] guest: load #%u: %d order piece(s) stripped, %d locked; the check in %.1f s", serial, stripped, locked, kVerifyMs / 1000.0);
        g_note_stripped.store(stripped);
        g_note_locked.store(locked);
        g_note_serial.fetch_add(1);
        g_note_until.store(GetTickCount64() + 8000ull);
    }
    if (stripped) {
        pd.verify = true;
        pd.verify_at = now + kVerifyMs;
        pd.order_at = now + kOrderMs1;
    }
    g_pend = pd;
}

bool StillHeld(const Scan& s, const Piece& p) {
    for (int i = 0; i < s.n; ++i)
        if (s.p[i].idx == p.idx && s.p[i].code == p.code) return true;
    return false;
}

void Verify(double now) {
    Pending& pd = g_pend;
    if (EditBlockNow(true) != R::BagEdit::clear) {  // round 19 (B1): no census verdict, no re-delete under a screen: 1 s later
        pd.verify_at = now + 1000;
        return;
    }
    pd.verify = false;
    Scan s;
    ReadHeld(s);
    if (!s.read) {
        Log("[cargo] guest: after the strip (load #%u): her Sam's pieces not read", pd.serial);
        return;
    }
    int gone = 0, left = 0, orders_now = 0;
    for (int i = 0; i < pd.n_stripped; ++i) {
        if (StillHeld(s, pd.stripped[i])) {
            ++left;
            Log("[cargo] guest:   #%u 0x%08X (order %u) still on her Sam", pd.stripped[i].idx, pd.stripped[i].code, pd.stripped[i].order);
        } else ++gone;
    }
    for (int i = 0; i < s.n; ++i)
        if (R::HostOwned(VerdictOf(s.p[i]))) ++orders_now;
    const int kept_now = s.total - left;
    Log("[cargo] guest: after the strip (load #%u, +%.1f s): her Sam carries %d piece(s): the order cargo gone %d/%d, everything else kept %d/%d%s",
        pd.serial, (now - pd.t0) / 1000.0, s.total, gone, pd.n_stripped, kept_now, pd.kept_before,
        left == 0 && kept_now == pd.kept_before ? " (ok)" : kept_now < pd.kept_before ? " (a kept piece is GONE)" : "");
    for (int i = 0; i < s.n; ++i) {
        const R::Verdict v = VerdictOf(s.p[i]);
        LogPiece("guest: now", s.p[i], v, R::Act::keep, nullptr);
    }
    if (left && !pd.retried && g_del_ok) {
        pd.retried = true;
        int again = 0;
        for (int i = 0; i < pd.n_stripped; ++i)
            if (StillHeld(s, pd.stripped[i]) && CallDelete(pd.stripped[i].idx) == Del::made) ++again;
        Log("[cargo] guest: %d piece(s) still on her Sam: DeleteBaggage again (%d), the check in %.1f s", left, again, kVerifyMs / 1000.0);
        pd.verify = true;
        pd.verify_at = now + kVerifyMs;
    }
    (void)orders_now;
}

void OrderCheck(double now) {
    Pending& pd = g_pend;
    ++pd.order_checks;
    pd.order_at = pd.order_checks == 1 ? pd.t0 + kOrderMs2 : 0;
    for (int k = 0; k < pd.n_orders; ++k) {
        const std::uint32_t id = pd.order[k];
        story::InfoView iv;
        const bool rd = story::MissionInfoOf(id, &iv);
        if (!rd || !pd.before_read[k]) {
            Log("[cargo] guest: her order id %u after the strip (+%.0f s): state %s", id, (now - pd.t0) / 1000.0, rd ? "read (before: not read)" : "not read");
            continue;
        }
        if (R::StripBroke(pd.before[k], iv.state)) {
            if (!Broken(id) && g_n_broken < kMaxBroken) g_broken[g_n_broken++] = id;
            Log("[cargo] guest: her order id %u after the strip (+%.0f s): state %u -> %u: the strip BROKE her copy of the order; its cargo is "
                "locked, not stripped, for the rest of the session",
                id, (now - pd.t0) / 1000.0, pd.before[k], iv.state);
        } else {
            Log("[cargo] guest: her order id %u after the strip (+%.0f s): state %u -> %u (%s)", id, (now - pd.t0) / 1000.0, pd.before[k], iv.state,
                R::OrderRunning(iv.state) ? "still running" : "not running before either");
        }
    }
}

// ---------------------------------------------------------------- GitHub issue #37 (order_cargo_once): between loads
// A piece of an order the host has in progress that shows up on her Sam (not her proxy) is deleted after R::kOnceGraceMs, its
// order's state read 3 s later (a delete that took her copy of the order out of progress locks that order, as G50's strip).
bool g_once = false;
double g_once_next = 0;
struct OnceSeen {
    std::uint32_t idx = 0, code = 0;
    double since = 0;
    bool told = false, lock_told = false;
};
constexpr int kOnceSeen = 32;
OnceSeen g_once_seen[kOnceSeen];
int g_once_n = 0;
unsigned g_once_deleted = 0, g_once_locked = 0, g_once_faults = 0;
struct OnceCheck {
    std::uint32_t order = 0;
    std::uint16_t before = 0;
    bool before_read = false;
    double at = 0, t0 = 0;
};
OnceCheck g_once_chk[kMaxOrders];
// Review fix (round 12): the orders she accepted before the host did (their cargo on her Sam for R::kOnceFirstMs while his fresh
// ORD1 did not have them): their cargo stays hers when he accepts the same order later. Cleared at each load of hers.
struct OnceFirst {
    std::uint32_t order = 0;
    double since = 0;
    bool confirmed = false;
};
constexpr int kOnceFirst = 16;
OnceFirst g_once_first[kOnceFirst];
std::uint32_t g_once_first_serial = 0;
OnceFirst* FirstOf(std::uint32_t order, bool make, double now) {
    for (OnceFirst& f : g_once_first)
        if (f.order == order) return &f;
    if (!make) return nullptr;
    for (OnceFirst& f : g_once_first)
        if (!f.order) return &(f = OnceFirst{order, now, false});
    return nullptr;
}

void OnceTick(double now) {
    if (!g_once || now < g_once_next) return;
    g_once_next = now + 1000;
    for (OnceCheck& c : g_once_chk) {  // the order checks due
        if (!c.order || now < c.at) continue;
        story::InfoView iv;
        const bool rd = story::MissionInfoOf(c.order, &iv);
        if (rd && c.before_read && R::StripBroke(c.before, iv.state)) {
            if (!Broken(c.order) && g_n_broken < kMaxBroken) g_broken[g_n_broken++] = c.order;
            Log("[cargo] guest: order cargo once: her order id %u after the delete (+%.0f s): state %u -> %u: the delete BROKE her copy of the order; its "
                "cargo is locked, not deleted, for the rest of the session",
                c.order, (now - c.t0) / 1000.0, c.before, iv.state);
        } else {
            Log("[cargo] guest: order cargo once: her order id %u after the delete (+%.0f s): state %s%u -> %u", c.order, (now - c.t0) / 1000.0,
                c.before_read ? "" : "(before: not read) ", c.before, rd ? iv.state : 0);
        }
        c = OnceCheck{};
    }
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (serial != g_once_first_serial) {  // her world was loaded again: her accepts went with it
        for (OnceFirst& f : g_once_first) f = OnceFirst{};
        g_once_first_serial = serial;
    }
    if (!coop::Active() || !coop::WorldReady(nullptr) || !PassSettled(serial)) {
        g_once_n = 0;
        return;
    }
    orderrules::Msg h;
    double age = 0;
    if (!orders::HostOrders(now, &h, &age)) {  // no fresh ORD1 of the host's: nothing is decided
        g_once_n = 0;
        for (OnceFirst& f : g_once_first)  // review fix: "first" needs his fresh ORD1 the whole time
            if (!f.confirmed) f = OnceFirst{};
        return;
    }
    Check();
    if (!g_bag_ok) return;
    if (EditBlockNow(true) != R::BagEdit::clear) return;  // round 19 (B1): no delete under a screen (g_once_seen kept: its 5 s go on)
    Scan s;
    ReadHeld(s);
    if (!s.read) return;
    OnceSeen next[kOnceSeen];
    int nn = 0;
    int deleted = 0;
    for (int i = 0; i < s.n; ++i) {
        const Piece& p = s.p[i];
        const R::Verdict v = VerdictOf(p);
        if (v != R::Verdict::order || !p.order) continue;
        bool host_has = false;
        for (int k = 0; k < h.n_orders && k < orderrules::kMaxOrders && !host_has; ++k) {
            if (h.orders[k].id != p.order) continue;
            bool done = false;
            for (int j = 0; j < h.n_done && j < orderrules::kMaxDone && !done; ++j) done = h.done[j] == p.order;
            host_has = !done;
        }
        const bool proxy = handover::IsProxy(p.idx, p.code);
        bool hers_first = false;  // review fix (round 12): she accepted this order before the host did
        if (!proxy) {
            if (!host_has) {
                if (OnceFirst* f = FirstOf(p.order, true, now))
                    if (!f->confirmed && R::OnceHersFirst(false, f->since, now)) {
                        f->confirmed = true;
                        Log("[cargo] guest: order cargo once: her order id %u: its cargo on her Sam for %.0f s while the host's orders did not have it: she accepted it "
                            "first, its cargo stays hers if he accepts it too",
                            p.order, (now - f->since) / 1000.0);
                    }
            } else if (OnceFirst* f = FirstOf(p.order, false, now)) {
                if (f->confirmed) hers_first = true;
                else *f = OnceFirst{};  // he had it within kOnceFirstMs (his start mirrored into her world): not hers first
            }
        }
        OnceSeen seen;
        seen.idx = p.idx, seen.code = p.code, seen.since = now;
        for (int k = 0; k < g_once_n; ++k)
            if (g_once_seen[k].idx == p.idx && g_once_seen[k].code == p.code) seen = g_once_seen[k];
        const char* why = nullptr;
        const R::OnceAct a = R::OnceDecide(v, p.order, proxy, host_has, Broken(p.order), g_del_ok, p.use, now - seen.since, &why, hers_first);
        if (a == R::OnceAct::keep) {
            if (hers_first && !seen.told) {  // logged once per piece
                seen.told = true;
                LogPiece("guest: order cargo once: on her Sam:", p, v, R::Act::keep, why);
            }
            if (hers_first && nn < kOnceSeen) next[nn++] = seen;
            continue;
        }
        if (a == R::OnceAct::wait) {
            if (!seen.told) {
                seen.told = true;
                LogPiece("guest: order cargo once: on her Sam:", p, v, R::Act::keep, "the host has its order in progress: deleted in 5 s unless it becomes her proxy");
            }
            if (nn < kOnceSeen) next[nn++] = seen;
            continue;
        }
        if (a == R::OnceAct::locked) {
            if (!seen.lock_told) {  // logged once
                seen.lock_told = true;
                ++g_once_locked;
                LogPiece("guest: order cargo once:", p, v, R::Act::lock, why);
            }
            if (nn < kOnceSeen) next[nn++] = seen;
            continue;
        }
        // remove: its order's state first, then the game's own DeleteBaggage
        story::InfoView iv;
        const bool before_read = story::MissionInfoOf(p.order, &iv);
        const Del dr = CallDelete(p.idx);
        if (dr == Del::refused) {  // round 19 (B1): kept for the next tick (not a fault)
            if (nn < kOnceSeen) next[nn++] = seen;
            continue;
        }
        if (dr == Del::faulted) {
            ++g_once_faults;
            Log("[cargo] guest: order cargo once:   #%u: DeleteBaggage FAULTED (kept on her Sam)", p.idx);
            if (nn < kOnceSeen) next[nn++] = seen;
            continue;
        }
        ++g_once_deleted, ++deleted;
        LogPiece("guest: order cargo once: her second copy:", p, v, R::Act::strip, "the host has its order in progress: its cargo exists once, his");
        bool queued = false;
        for (OnceCheck& c : g_once_chk)
            if (!queued && (!c.order || c.order == p.order)) {
                c.order = p.order, c.before = before_read ? iv.state : 0, c.before_read = before_read, c.at = now + kOrderMs1, c.t0 = now;
                queued = true;
            }
    }
    for (int k = 0; k < nn; ++k) g_once_seen[k] = next[k];
    g_once_n = nn;
    if (deleted) {  // her game's own info log, the G50 notice chain ("<host> carries the order cargo")
        g_note_stripped.store(deleted);
        g_note_locked.store(0);
        g_note_serial.fetch_add(1);
        g_note_until.store(GetTickCount64() + 8000ull);
    }
}

// ---------------------------------------------------------------- round 19 (B1): the callers' checks, the deferred deletes
// The piece itself again, right before the call: still in use, held by Sam, the same NameCode, a state the request takes.
bool KitCheck(std::uint32_t idx, std::uint32_t code, const char** why) {
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    std::uint8_t use = 0, held = 0;
    std::uintptr_t li = 0;
    std::uint32_t c = 0;
    const std::uintptr_t b = mgr + kBagArray + kBagStride * idx;
    if (!mgr || !mem::Rd(b + kBagUse, use) || !mem::Rd(b + kBagHeld, held) || !mem::Rd(b + kBagItem, li) || !ListItemOk(li) ||
        !mem::Rd(li + kListCode, c)) {
        if (why) *why = "the piece was not read";
        return false;
    }
    if (!use || held != 1 || c != code) {
        if (why) *why = "the piece is no longer the one held by Sam";
        return false;
    }
    if (!R::DeleteTakesState(use)) {
        if (why) *why = "the piece's state (+0x21) is not one the delete request takes";
        return false;
    }
    return true;
}
// Still in use, the same NameCode, a state the request takes (held or not).
bool ProxyCheck(std::uint32_t idx, std::uint32_t code, const char** why) {
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    std::uint8_t use = 0;
    std::uintptr_t li = 0;
    std::uint32_t c = 0;
    const std::uintptr_t b = mgr + kBagArray + kBagStride * idx;
    if (!mgr || !mem::Rd(b + kBagUse, use) || !mem::Rd(b + kBagItem, li) || !ListItemOk(li) || !mem::Rd(li + kListCode, c)) {
        if (why) *why = "the piece was not read";
        return false;
    }
    if (!use || c != code) {
        if (why) *why = "the slot no longer holds the proxy (another NameCode or not in use)";
        return false;
    }
    if (!R::DeleteTakesState(use)) {
        if (why) *why = "the piece's state (+0x21) is not one the delete request takes";
        return false;
    }
    return true;
}
// DeleteBaggage takes a piece out of its holder only when its +0x80 flag is set: a piece in that carrier's slot, flag set. The
// carrier's address is only compared with the slot's holder +0x28 (a value), never read through.
bool CarrierCheck(std::uint32_t idx, std::uintptr_t carrier, const char** why) {
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    const std::uintptr_t b = mgr + kBagArray + kBagStride * idx;
    std::uint8_t held = 0;
    if (!mgr || !mem::Rd(b + kBagHeld, held)) {
        if (why) *why = "the piece was not read";
        return false;
    }
    if (!held) {
        if (why) *why = "its +0x80 flag is not set (the delete would leave it in the carrier's slot)";
        return false;
    }
    const std::uintptr_t slot = mem::Q(b + 0x90);
    if (!slot || mem::Q(slot + 0x28) != carrier) {
        if (why) *why = "it is no longer in that carrier";
        return false;
    }
    return true;
}

R::DeferQueue g_dq;  // game thread (the drain and the callers); DeletePending reads it under g_dq_lock too
SRWLOCK g_dq_lock = SRWLOCK_INIT;

const char* KindName(R::DeferKind k) { return k == R::DeferKind::kit ? "kit" : k == R::DeferKind::carrier ? "carrier" : "proxy"; }

// Queued after the caller's checks passed: true with *why = kDeferred; false when the queue is full.
bool Defer(std::uint32_t idx, std::uint32_t code, R::DeferKind kind, std::uintptr_t carrier, const char** why) {
    R::Deferred d;
    d.kind = kind, d.idx = idx, d.code = code, d.carrier = carrier, d.t = g_now, d.serial = coop::LocalWorldSerial();
    d.proxy_then = handover::IsProxy(idx, code);
    d.mirroring = gate::Mirroring();
    AcquireSRWLockExclusive(&g_dq_lock);
    const bool ok = g_dq.Add(d);
    ReleaseSRWLockExclusive(&g_dq_lock);
    if (!ok) {
        ++g_gate_refused;
        if (why) *why = "a cargo screen is up and the deferred queue is full";
        return false;
    }
    ++g_gate_deferred;
    Log("[cargo] DeleteBaggage of #%u (NameCode 0x%08X, %s) deferred: %s; made once it closes", idx, code, KindName(kind), R::BagEditWhy(EditBlockNow(false)));
    if (why) *why = kDeferred;
    return true;
}
// Review fix (r19): only a real screen defers (R::BagEditDefers); an unreadable game state refuses the delete (false: the caller
// keeps its not-removed path) instead of queueing one that might never be made while reporting it made.
bool DeferOrRefuse(R::BagEdit b, std::uint32_t idx, std::uint32_t code, R::DeferKind kind, std::uintptr_t carrier, const char** why) {
    if (R::BagEditDefers(b)) return Defer(idx, code, kind, carrier, why);
    ++g_gate_refused;
    if (g_now - g_refuse_told >= 10000) {
        g_refuse_told = g_now;
        Log("[cargo] DeleteBaggage of #%u (NameCode 0x%08X, %s) refused: %s (never edited blind)", idx, code, KindName(kind), R::BagEditWhy(b));
    }
    if (why) *why = "the game state is unreadable (no baggage edit blind)";
    return false;
}
// The call itself, inside the caller's ScopeMirroring when it queued inside one.
bool DrainCall(std::uint32_t idx, bool mirroring) {
    bool faulted = true;
    if (mirroring) {
        gate::ScopeMirroring sm;
        CallDeleteRaw(idx, &faulted);
    } else {
        CallDeleteRaw(idx, &faulted);
    }
    return !faulted;
}
// Tick, both roles (critique K3: the host's deferred deletes drain too).
void DrainTick(double now) {
    if (!g_dq.Count()) return;
    const R::BagEdit blk = DrainBlockNow();  // review fix (r19): no deferred delete mid-load / area change / Game Over either
    const bool clear = blk == R::BagEdit::clear;
    const std::uint32_t serial = coop::LocalWorldSerial();
    for (int i = 0; i < R::kDeferMax; ++i) {
        R::Deferred d = g_dq.e[i];
        if (!d.used) continue;
        const R::DeferStep st = R::DeferDecide(d, clear, serial);
        if (st == R::DeferStep::wait) {
            // review fix (r19): never aged out while blocked (the caller already reported it removed); one line past 120 s
            if (R::DeferLong(d, now)) {
                g_dq.e[i].told = true;
                Log("[cargo] deferred DeleteBaggage of #%u (NameCode 0x%08X, %s) still waits after %.0f s: %s (kept until it clears or a load "
                    "replaces the world)",
                    d.idx, d.code, KindName(d.kind), (now - d.t) / 1000.0, R::BagEditWhy(blk));
            }
            continue;
        }
        const char* why = nullptr;
        bool made = false;
        if (st == R::DeferStep::go) {
            bool ok = d.kind == R::DeferKind::kit ? KitCheck(d.idx, d.code, &why)
                      : d.kind == R::DeferKind::carrier ? CarrierCheck(d.idx, static_cast<std::uintptr_t>(d.carrier), &why) && ProxyCheck(d.idx, d.code, &why)
                                                        : ProxyCheck(d.idx, d.code, &why);
            if (ok && !R::DeferProxyOk(d.proxy_then, handover::IsProxy(d.idx, d.code))) ok = false, why = "the slot became a granted proxy (G69) since";
            if (ok && !g_del_ok) ok = false, why = "the DeleteBaggage path's byte checks failed";
            if (ok) {
                made = DrainCall(d.idx, d.mirroring);
                if (!made) why = "the DeleteBaggage call faulted";
            }
        } else {
            why = R::DeferStepText(st);
        }
        AcquireSRWLockExclusive(&g_dq_lock);
        g_dq.e[i] = R::Deferred{};
        ReleaseSRWLockExclusive(&g_dq_lock);
        if (made) {
            ++g_gate_drained;
            Log("[cargo] deferred DeleteBaggage of #%u (NameCode 0x%08X, %s) made: the screen closed (%.1f s later)", d.idx, d.code, KindName(d.kind),
                (now - d.t) / 1000.0);
        } else {
            ++g_gate_dropped;
            Log("[cargo] deferred DeleteBaggage of #%u (NameCode 0x%08X, %s) dropped: %s", d.idx, d.code, KindName(d.kind), why ? why : "?");
        }
    }
}

// The after-load pass's gate (Tick): its serial waits while blocked; one line per serial and reason, only once the pass would
// have run without the gate (her world ready for kSettleMs).
std::uint32_t g_wait_serial = 0;
R::BagEdit g_wait_kind = R::BagEdit::clear;
bool g_waited = false;               // the pending pass of g_wait_serial waited at least once
double g_any_since = -1;             // her world ready since (this serial), whatever the gate says
std::uint32_t g_any_serial = 0;
double g_blk_last = -1e12;           // the newest tick the pass's gate said blocked

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mode = R::StripModeOf(cfg.strip_order_cargo);
    g_dev = cfg.dev_tools || automation::Enabled();
    g_on = g_role == 2 && cfg.host_save;
    if (g_role == 0) return;
    g_gate = cfg.bag_edit_gate;  // round 19 (B1): both roles (the host's own deletes under his own terminal too)
    Log("[cargo] %s: baggage-edit gate (round 19, bag_edit_gate=%d): %s", g_role == 1 ? "host" : "guest", cfg.bag_edit_gate ? 1 : 0,
        g_gate ? "on: no mod DeleteBaggage while a terminal or cargo menu is up in this game (deferred until it closes; the after-load work waits "
                 "for a cutscene or load too)"
               : "off (as v1.0.14)");
    if (g_role == 1) Log("[cargo] host: his order cargo is his (strip_order_cargo is the guest's switch: nothing here changes)");
    else if (!g_on) Log("[cargo] guest (host_save=0): her own save, her own cargo: nothing is stripped");
    else Log("[cargo] guest: her copy of the host's order cargo after each load of his save: %s (strip_order_cargo=%d)", R::StripModeName(g_mode),
             cfg.strip_order_cargo);
    // GitHub issue #37: between loads too (order_cargo_once)
    g_once = g_on && cfg.order_cargo_once;
    if (g_role == 2 && g_on)
        Log("[cargo] guest: order cargo once (issue #37, order_cargo_once=%d): %s", cfg.order_cargo_once ? 1 : 0,
            g_once ? "on: a piece of an order the host has in progress that shows up on her Sam between loads (not her proxy) is deleted after 5 s"
                   : "off: only the after-load pass");
}

void Tick(double now_ms) noexcept {
    if (g_role == 0) return;
    g_now = now_ms;
    StampMenu(now_ms);                    // round 19 (B1): both roles, before the guest-only return (critique K3)
    if (coop::Active()) DrainTick(now_ms);
    if (!g_on) return;
    const bool active = coop::Active();
    const bool ready = active && coop::WorldReady(nullptr);
    const std::uint32_t serial = coop::LocalWorldSerial();
    // round 19 (B1): the pass waits while a screen that lists cargo (or a cutscene, a load) is up; "not ready" keeps its serial
    // pending and restarts the 4 s settle once it closes
    const R::BagEdit blk = ready ? EditBlockNow(true) : R::BagEdit::clear;
    if (blk != R::BagEdit::clear) g_blk_last = now_ms;
    if (!ready) g_any_since = -1;
    else if (g_any_since < 0 || g_any_serial != serial) g_any_since = now_ms, g_any_serial = serial;
    const bool pending = !g_watch.any || g_watch.done != serial;
    if (g_wait_serial != serial) g_waited = false;
    if (ready && pending && blk != R::BagEdit::clear && now_ms - g_any_since >= kSettleMs) {
        if (g_wait_serial != serial || g_wait_kind != blk) {
            std::uint64_t cur = 0, req = 0;
            game::ReadGameState(&cur, &req);
            ++g_gate_waits;
            Log("[cargo] guest: load #%u: the pass waits: %s (gs 0x%llX)", serial, R::BagEditWhy(blk), static_cast<unsigned long long>(cur | req));
        }
        g_wait_serial = serial, g_wait_kind = blk, g_waited = true;
    }
    if (R::LoadPassDue(g_watch, ready && blk == R::BagEdit::clear, serial, now_ms, kSettleMs)) {
        if (g_waited && g_wait_serial == serial) {
            const double closed = g_wait_kind == R::BagEdit::busy ? now_ms - g_blk_last : now_ms - g_menu_clear_since;
            Log("[cargo] guest: load #%u: the pass runs: the screen closed %.1f s ago", serial, closed / 1000.0);
            g_waited = false, g_wait_kind = R::BagEdit::clear;
        }
        Pass(now_ms, "her world ready");
    }
    if (!ready) return;
    if (g_pend.verify && now_ms >= g_pend.verify_at) Verify(now_ms);
    if (g_pend.order_at > 0 && now_ms >= g_pend.order_at) OrderCheck(now_ms);
    OnceTick(now_ms);  // GitHub issue #37
}

bool CurrentNote(const char* host, char* out, std::size_t cap, unsigned* serial) noexcept {
    if (!out || !cap) return false;
    out[0] = 0;
    if (serial) *serial = g_note_serial.load();
    if (!g_on || GetTickCount64() >= g_note_until.load()) return false;
    R::StripNotice(host, g_note_stripped.load(), g_note_locked.load(), out, cap);
    return out[0] != 0;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Check();
        Scan s;
        ReadHeld(s);
        Log("[cargo] status (%s): strip_order_cargo=%d (%s), delete %s; %u pass(es): %u stripped, %u locked, %u left, %u fault(s); broken orders %d",
            g_role == 2 ? (g_on ? "guest" : "guest, host_save=0") : g_role == 1 ? "host" : "solo", static_cast<int>(g_mode), R::StripModeName(g_mode),
            g_del_ok ? "ok" : "OFF", g_passes, g_stripped, g_locked, g_logged, g_faults, g_n_broken);
    {  // round 19 (B1): its own line (the status line above stays as it was)
        const R::BagEdit b = EditBlockNow(false);
        Log("[cargo] gate (bag_edit_gate=%d): now %s; %u wait(s) of the pass, %u delete(s) refused, %u deferred (%d waiting), %u made after the screen closed, %u "
            "dropped",
            g_gate ? 1 : 0, b == R::BagEdit::clear ? "clear" : R::BagEditWhy(b), g_gate_waits, g_gate_refused, g_gate_deferred, g_dq.Count(), g_gate_drained,
            g_gate_dropped);
    }
        if (!s.read) return std::snprintf(msg, cap, "order_cargo: her Sam's pieces not read"), true;
        int orders = 0;
        for (int i = 0; i < s.n; ++i) {
            const R::Verdict vd = VerdictOf(s.p[i]);
            if (R::HostOwned(vd)) ++orders;
            LogPiece("census", s.p[i], vd, R::Act::keep, nullptr);
        }
        Log("[cargo] census: Sam carries %d piece(s), %d of them order cargo", s.total, orders);
        return std::snprintf(msg, cap, "order_cargo: Sam carries %d piece(s), %d order cargo", s.total, orders), true;
    }
    if (op == 2) {  // round 19 (B1): the strip mode for this session, and this world's pass re-armed through Tick's gated path
        if (!g_on) return std::snprintf(msg, cap, "order_cargo 2: a host_save=1 guest only"), false;
        if (!g_dev) return std::snprintf(msg, cap, "order_cargo 2: dev_tools=1 or a hidden run only"), false;
        const int m = static_cast<int>(v[1]);
        if (m == 1 || m == 2) g_mode = R::StripModeOf(m);
        g_watch.done = 0;
        g_watch.any = false;
        Log("[cargo] guest: order_cargo 2: strip_order_cargo=%d (%s) for this session; this world's after-load pass re-armed (it waits while a cargo "
            "screen, a cutscene or a load is up)",
            static_cast<int>(g_mode), R::StripModeName(g_mode));
        return std::snprintf(msg, cap, "order_cargo 2: mode %d, the pass re-armed", static_cast<int>(g_mode)), true;
    }
    if (op != 1) return std::snprintf(msg, cap, "order_cargo: 0 status + census; 1 run the after-load pass now (guest); 2 [mode] re-arm it through the gate"), false;
    if (!g_on) return std::snprintf(msg, cap, "order_cargo 1: a host_save=1 guest only"), false;
    if (!g_dev) return std::snprintf(msg, cap, "order_cargo 1: dev_tools=1 or a hidden run only"), false;
    if (!coop::Active() || !coop::WorldReady(nullptr)) return std::snprintf(msg, cap, "order_cargo 1: not in the host's world"), false;
    Pass(g_now, "debug action");
    return std::snprintf(msg, cap, "order_cargo: pass #%u ran", g_passes), true;
}

bool DevDelete(std::uint32_t idx, const char** why) noexcept {
    Check();
    if (!g_del_ok) {
        if (why) *why = "the DeleteBaggage path's byte checks failed";
        return false;
    }
    if (idx >= kBagMax) {
        if (why) *why = "no such baggage index";
        return false;
    }
    const Del dr = CallDelete(idx);  // round 19 (B1): a dev tool is refused under a cargo screen (not deferred)
    if (dr != Del::made) {
        if (why) *why = dr == Del::refused ? "a terminal or cargo menu is up in this game (the baggage-edit gate)" : "the DeleteBaggage call faulted";
        return false;
    }
    Log("[cargo] dev: DeleteBaggage(%u) requested (sandbox test)", idx);
    if (why) *why = nullptr;
    return true;
}

bool HeldStory(std::uint32_t* idx, std::uint32_t* code, int* kind) noexcept {
    Check();
    static Scan s;
    ReadHeld(s);
    int best = -1;
    R::Story best_kind = R::Story::none;
    for (int i = 0; i < s.n; ++i) {
        const Piece& p = s.p[i];
        if (!p.item_ok || p.attr != 0) continue;
        const R::Story k = R::StoryOf(p.kase, p.contents);
        if (k == R::Story::none) continue;
        if (best < 0 || p.idx > s.p[best].idx) best = i, best_kind = k;
    }
    if (best < 0) return false;
    if (idx) *idx = s.p[best].idx;
    if (code) *code = s.p[best].code;
    if (kind) *kind = static_cast<int>(best_kind);
    return true;
}

bool ReadSamPieces(HeldPiece* out, int cap, int* n, int* total) noexcept {
    if (n) *n = 0;
    if (total) *total = 0;
    Check();
    static Scan s;
    ReadHeld(s);
    if (!s.read) return false;
    int k = 0;
    for (int i = 0; i < s.n && out && k < cap; ++i) {
        const Piece& p = s.p[i];
        HeldPiece& h = out[k++];
        h = HeldPiece{};
        h.idx = p.idx;
        h.code = p.code;
        h.mission = p.order;
        h.use = p.use;
        h.attr = p.attr;
        h.kase = p.kase;
        h.contents = p.contents;
        h.item_ok = p.item_ok;
        h.amount = p.amount;
    }
    if (n) *n = k;
    if (total) *total = s.total;
    return true;
}

bool KitDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept {
    Check();
    if (why) *why = nullptr;
    if (!g_del_ok) {
        if (why) *why = "the DeleteBaggage path's byte checks failed";
        return false;
    }
    if (idx >= kBagMax) {
        if (why) *why = "no such baggage index";
        return false;
    }
    if (!KitCheck(idx, code, why)) return false;
    // round 19 (B1): under a cargo screen (the menu bits only: a cutscene alone does not defer it) queued, made once it closes
    if (const R::BagEdit b = EditBlockNow(false); b != R::BagEdit::clear) return DeferOrRefuse(b, idx, code, R::DeferKind::kit, 0, why);
    if (CallDelete(idx) != Del::made) {
        if (why) *why = "the DeleteBaggage call faulted";
        return false;
    }
    return true;
}

namespace {
bool ProxyDeleteAs(std::uint32_t idx, std::uint32_t code, R::DeferKind kind, std::uintptr_t carrier, const char** why) {
    Check();
    if (why) *why = nullptr;
    if (!g_del_ok) {
        if (why) *why = "the DeleteBaggage path's byte checks failed";
        return false;
    }
    if (idx >= kBagMax) {
        if (why) *why = "no such baggage index";
        return false;
    }
    if (!ProxyCheck(idx, code, why)) return false;
    if (const R::BagEdit b = EditBlockNow(false); b != R::BagEdit::clear) return DeferOrRefuse(b, idx, code, kind, carrier, why);  // round 19 (B1)
    if (CallDelete(idx) != Del::made) {
        if (why) *why = "the DeleteBaggage call faulted";
        return false;
    }
    return true;
}
}  // namespace

bool ProxyDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept { return ProxyDeleteAs(idx, code, R::DeferKind::proxy, 0, why); }

bool CarrierDelete(std::uint32_t idx, std::uint32_t code, std::uintptr_t carrier, const char** why) noexcept {
    if (why) *why = nullptr;
    if (!carrier || idx >= kBagMax) {
        if (why) *why = "no such baggage index or carrier";
        return false;
    }
    if (!CarrierCheck(idx, carrier, why)) return false;
    return ProxyDeleteAs(idx, code, R::DeferKind::carrier, carrier, why);
}

bool BagEditBlocked(bool pass, const char** why) noexcept {
    const R::BagEdit b = EditBlockNow(pass);
    if (why) *why = b == R::BagEdit::clear ? nullptr : R::BagEditWhy(b);
    return b != R::BagEdit::clear;
}

bool DeletePending(std::uint32_t idx, std::uint32_t code) noexcept {
    AcquireSRWLockShared(&g_dq_lock);
    const bool p = g_dq.Pending(idx, code);
    ReleaseSRWLockShared(&g_dq_lock);
    return p;
}

int OrderPieces(std::uint32_t order, OrderPiece* out, int cap) noexcept {
    Check();
    if (!g_bag_ok || !order) return -1;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    if (!mgr) return -1;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kBagStride];
    unsigned chunks = 0, chunks_read = 0;
    int n = 0;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        ++chunks;
        if (!mem::Read(mgr + kBagArray + kBagStride * base, buf, kBagStride * cnt)) continue;
        ++chunks_read;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kBagStride * j;
            if (!b[kBagUse]) continue;
            std::uint64_t mission = 0;
            std::memcpy(&mission, b + kBagMissionOff, 8);
            if (R::OrderIdOf(mission) != order) continue;
            if (out && n < cap) {
                OrderPiece& p = out[n];
                p = OrderPiece{};
                p.idx = base + j;
                p.use = b[kBagUse];
                p.holder = b[kBagHeld];
                std::uintptr_t li = 0;
                std::memcpy(&li, b + kBagItem, 8);
                if (ListItemOk(li)) {
                    std::uint8_t f[3] = {};
                    p.item_ok = mem::Read(li + kListAttr, f, sizeof(f)) && mem::Rd(li + kListCode, p.code);
                    p.attr = f[0];
                    p.kase = f[1];
                    p.contents = f[2];
                }
            }
            ++n;
        }
    }
    return R::ChunkedCount(n, chunks_read, chunks);  // D2 review fix: a list with an unread chunk is not whole (nothing is new)
}

bool MirrorDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept {
    if (why) *why = nullptr;
    if (handover::IsProxy(idx, code)) {
        if (why) *why = "a granted proxy of the host's piece (G69)";
        return false;
    }
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    std::uint8_t held = 0;
    if (!mgr || idx >= kBagMax || !mem::Rd(mgr + kBagArray + kBagStride * idx + kBagHeld, held)) {
        if (why) *why = "the piece was not read";
        return false;
    }
    if (held == 1) {
        if (why) *why = "it is on her Sam (the after-load pass's business)";
        return false;
    }
    return ProxyDelete(idx, code, why);
}

int StripModeNow() noexcept { return static_cast<int>(g_mode); }

bool PassSettled(std::uint32_t serial) noexcept {
    if (!g_on) return true;
    if (!g_watch.any || g_watch.done != serial) return false;
    return !g_pend.verify;
}

}  // namespace st::cargostrip
