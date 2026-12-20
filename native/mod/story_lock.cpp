// Story guest lock. See story_lock.hpp.
#include "story_lock.hpp"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

#include "MinHook.h"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "game_actions.hpp"
#include "log.hpp"
#include "newgame_together.hpp"
#include "order_relay.hpp"
#include "order_rules.hpp"
#include "partner_source.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

namespace st::storylock {
namespace {
namespace mem = partner::mem;
namespace sr = storyrules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kOrderStart = 0x1433B80A0;    // u8 (MS, u64 id, u8, u8): CanStart, then the start queued
constexpr std::uintptr_t kOrderSuccess = 0x1433B82D0;  // u8 (MS, u64 id, u8, u8): attempt 4 / 0x800 only; the success queued
constexpr std::uintptr_t kMsList = 0x618B0;            // DSMissionSystem: the main / sub resource list {i32 n, i32 cap, T**}
constexpr std::uintptr_t kResId = 0x38, kResOrder = 0x40, kResCat = 0x44, kResKind = 0x46;
// the list layout is the one GetMainMissionIdArray 0x1433CD980 reads (story_state.cpp checks the same bytes)
constexpr const char* kListSig =
    "4C 8B DC 53 57 48 83 EC 68 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 48 48 8B 05 ?? ?? ?? ?? 48 8B D9 49 89 73 18 4D 89 63 E8 48 8B 90 B0 18 06 00";

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kOrderStart, "40 53 56 41 56 41 57 48 83 EC 48 45 0F B6 F8 45 0F B6 F1 45 33 C0 48 8B DA 48 8B F1 E8 ?? ?? ?? ??", "order start 0x1433B80A0"},
    {kOrderSuccess, "40 53 55 41 54 41 56 41 57 48 83 EC 40 45 0F B6 F8 48 8B E9 48 81 C1 A8 00 00 00 41 B0 FF 45 0F B6 E1 48 8B DA E8 ?? ?? ?? ??",
     "order success 0x1433B82D0"},
    {0x1433CD980, kListSig, "GetMainMissionIdArray 0x1433CD980 (the list +0x618B0)"},
};
// clang-format on

// GitHub issue #2 extra D2 (the order mirror): B (her game's thread starts the host's main order) reads the DSMissionSystem global
// GetMainMissionIdArray names, and waits while the start's own terminal branch would take the start (flow manager +0x58 bit 1:
// the first test of that branch, 0x1433B8173); A (her own start of his order passes the lock) tells the three terminal callers
// by their return addresses, so their call sites are checked. A miss turns off only its part.
constexpr std::uintptr_t kMsGlobal = 0x147C0AFF8, kFlowGlobal = 0x147C0D6C0, kCpMgrGlobal = 0x147BF4960;
constexpr std::uintptr_t kFlowTerminal = 0x58;
struct Rip {
    std::uintptr_t insn;
    unsigned rel_off, len;
    std::uintptr_t want;
    const char* name;
};
constexpr Rip kMirrorRips[] = {
    {0x1433CD998, 3, 7, kMsGlobal, "GetMainMissionIdArray names the DSMissionSystem global"},
    {0x1433B8173, 3, 7, kFlowGlobal, "the order start's terminal branch names the flow manager"},
    {0x1433B8184, 3, 7, kCpMgrGlobal, "the order start's terminal branch names the construction point manager"},
};
constexpr Site kMirrorSites[] = {
    {0x1433B8164, "48 B8 00 00 00 00 00 00 00 60 48 85 D8 75 39 48 8B 05 ?? ?? ?? ?? 0F B6 78 58 40 80 E7 01 74 28 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
                  "48 85 C0 74 17",
     "the order start's terminal branch 0x1433B8164 (flow +0x58 bit 1, the cp in use)"},
};
constexpr Site kTerminalSites[] = {
    {0x142DD2FB0, "E8 EB 50 5E 00", "the terminal's order start call 0x142DD2FB0 (returns to 0x142DD2FB5)"},
    {0x142DD06D1, "E8 0A 1E 00 00", "the terminal's call 0x142DD06D1 of 0x142DD24E0 (returns to 0x142DD06D6)"},
    {0x142DE0054, "E8 07 09 00 00", "the terminal's call 0x142DE0054 of 0x142DE0960 (returns to 0x142DE0059)"},
};

constexpr ULONGLONG kNoteMs = 8000;      // the banner after a refusal / at a terminal
constexpr double kCheckAfterMs = 5000;   // the story re-read after a delivery's refusal
constexpr double kTerminalPollMs = 250;

using FnOrder = std::uint8_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t, std::uint8_t);
FnOrder o_start = nullptr, o_success = nullptr;
std::atomic<bool> g_on{false};
std::atomic<int> g_bits{0};
std::atomic<unsigned> g_refused{0};
// Round 19 (B2, cut_stall_rescue): every refused order completion (any thread; cut_follow's DeadTick reads them on the game thread)
std::atomic<std::uint64_t> g_succ_refused_id{0};
std::atomic<std::uint32_t> g_succ_refused_n{0};
std::atomic<ULONGLONG> g_last_log{0};
std::atomic<std::uint64_t> g_last_id{0};
std::atomic<ULONGLONG> g_note_until{0};
std::atomic<int> g_note{0};  // sr::LockNote
// Round 39 (G47): the wide lock after a followed cutscene (cut_diff.cpp sets it).
std::atomic<ULONGLONG> g_wide_until{0};
std::atomic<const char*> g_wide_why{"after a followed cutscene"};
std::atomic<unsigned> g_wide_only{0}, g_wide_all{0};

// The refusals for Tick (the hook pushes, the game thread drains; both on the game's threads, never long under the lock).
struct Refusal {
    std::uint64_t id = 0;
    int order = 0;
    sr::LockKind kind = sr::LockKind::none;
    bool success = false;
};
SRWLOCK g_q_lock = SRWLOCK_INIT;
constexpr unsigned kQueue = 8;
Refusal g_q[kQueue];
unsigned g_q_n = 0;
unsigned g_q_lost = 0;

// GitHub issue #2 extra D2: the order mirror. The mode and its parts' checks (Install), A's allow-list (written by the game
// thread from the host's fresh ORD1, read by H_Start on any thread) and A's passes (any thread).
std::atomic<int> g_mirror_mode{0};
std::atomic<bool> g_mirror_b{false}, g_mirror_a{false};
constexpr int kAllow = 8;
std::atomic<std::uint64_t> g_allow[kAllow] = {};
std::atomic<ULONGLONG> g_allow_until{0};
std::atomic<std::uint64_t> g_passed[kAllow] = {};
std::atomic<std::uint32_t> g_passed_world[kAllow] = {};
std::atomic<unsigned> g_passed_n{0};
std::atomic<unsigned> g_mirror_starts{0}, g_mirror_passes{0};
std::atomic<ULONGLONG> g_pass_log{0};
std::atomic<std::uint64_t> g_pass_log_id{0};

// GitHub issue #37 (order_cargo_once): the host's orders in progress (every kind, not done; written by the game thread from his
// fresh ORD1, read by H_Start on any thread) and the refusals of her starts of them.
std::atomic<bool> g_once{false};
constexpr int kOnceIds = 16;
std::atomic<std::uint64_t> g_once_ids[kOnceIds] = {};
std::atomic<ULONGLONG> g_once_until{0};
std::atomic<unsigned> g_once_refused{0};
std::atomic<ULONGLONG> g_once_log{0};
std::atomic<std::uint64_t> g_once_log_id{0};
double g_once_next = 0;
std::uint64_t g_once_told[kOnceIds] = {};
int g_once_told_n = -1;

// Tick's state (game thread).
struct Check {
    bool on = false;
    Refusal r;
    double at = 0;
    bool have0 = false;
    std::uint32_t done_crc0 = 0;
    int completed0 = 0;
};
Check g_check;
double g_next_term = 0;
bool g_at_terminal = false;
unsigned g_terminals = 0;

void Note(sr::LockNote n) noexcept {
    g_note.store(static_cast<int>(n));
    g_note_until.store(GetTickCount64() + kNoteMs);
}

// The order's kind and Order No. from the main / sub list (none when the list is not readable or the id is not in it).
sr::LockKind Classify(std::uintptr_t ms, std::uint64_t id, int* order_out) noexcept {
    *order_out = 0;
    if (!ms || !id) return sr::LockKind::none;
    const std::uintptr_t list = mem::Q(ms + kMsList);
    std::int32_t n = 0;
    const std::uintptr_t items = list ? mem::Q(list + 8) : 0;
    if (!list || !items || !mem::Rd(list, n) || n <= 0 || n > 4096) return sr::LockKind::none;
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uintptr_t res = mem::Q(items + 8ull * static_cast<std::uintptr_t>(i));
        std::uint64_t rid = 0;
        if (!res || !mem::Rd(res + kResId, rid) || rid != id) continue;
        std::uint8_t kind = 0xFF;
        std::uint16_t cat = 0xFFFF;
        std::int32_t order = 0;
        if (!mem::Rd(res + kResKind, kind) || !mem::Rd(res + kResCat, cat) || !mem::Rd(res + kResOrder, order)) return sr::LockKind::none;
        *order_out = order;
        return sr::LockKindOf(kind, cat, order);
    }
    return sr::LockKind::none;
}

bool Refuse(std::uintptr_t ms, std::uint64_t id, bool success) noexcept {
    if (!g_on.load() || !coop::Active()) return false;
    // GitHub issue #3: a guest who co-started the host's New Game plays her own opening in her sandbox world (her saves redirected and
    // refused, the game server gated) until the host's first save comes; its scripted Order 1 start is what runs that opening, and the
    // host cannot lead a story of a world he is not in. The lock is back as soon as she loads (or adopts) his save.
    if (ngt::GuestCoStarted()) {
        static std::atomic<unsigned> s_logged{0};
        if (s_logged.fetch_add(1) < 8)
            Log("[story] guest lock: the game's %s of order id %llu runs: her own New Game opening (New Game together) is not the host's story",
                success ? "completion" : "start", static_cast<unsigned long long>(id));
        return false;
    }
    int order = 0;
    const sr::LockKind kind = Classify(ms, id, &order);
    const int bits = g_bits.load();
    const ULONGLONG t = GetTickCount64();
    const bool wide = t < g_wide_until.load();
    if (!(success ? sr::LockRefusesSuccessIn(bits, kind, wide) : sr::LockRefusesStartIn(bits, kind, wide))) return false;
    const bool by_bits = success ? sr::LockRefusesSuccess(bits, kind) : sr::LockRefusesStart(bits, kind);
    g_refused.fetch_add(1);
    if (success) {  // round 19 (B2): published before the log-rate check (every refusal counts)
        g_succ_refused_id.store(id);
        g_succ_refused_n.fetch_add(1);
    }
    if (wide) g_wide_all.fetch_add(1);
    if (wide && !by_bits) g_wide_only.fetch_add(1);
    Note(sr::LockNoteOf(success));
    if (g_last_id.exchange(id) != id || t - g_last_log.load() > 10000) {  // once per id per 10 s (the game may ask again)
        g_last_log.store(t);
        if (wide && !by_bits)
            Log("[story] guest lock (wide, %s): the game's %s of %s Order %d (id %llu) refused: every order waits %.0f s more (story_guest_lock=%d "
                "would let it run)",
                g_wide_why.load(), success ? "completion" : "start", sr::LockKindLabel(kind), order, static_cast<unsigned long long>(id),
                static_cast<double>(g_wide_until.load() - t) / 1000.0, bits);
        else {
            char also[96] = {};
            if (wide)
                std::snprintf(also, sizeof(also), "; the wide lock %s too (%.0f s more)", g_wide_why.load(),
                              static_cast<double>(g_wide_until.load() - t) / 1000.0);
            if (success)
                Log("[story] guest lock: the game's completion of %s Order %d (id %llu) refused: it counts on the host's game (story_guest_lock=%d)%s",
                    sr::LockKindName(kind), order, static_cast<unsigned long long>(id), bits, also);
            else
                Log("[story] guest lock: the game's start of %s Order %d (id %llu) refused: the host leads the story (story_guest_lock=%d)%s",
                    sr::LockKindName(kind), order, static_cast<unsigned long long>(id), bits, also);
        }
        AcquireSRWLockExclusive(&g_q_lock);
        if (g_q_n < kQueue) g_q[g_q_n++] = Refusal{id, order, kind, success};
        else ++g_q_lost;
        ReleaseSRWLockExclusive(&g_q_lock);
    }
    return true;
}

// D2 option A (story_guest_order_mirror=3), any thread: her own game's start of a main order the host has in progress passes,
// unless a terminal made it. Atomics and mem reads only (never orders::*: its state is the game thread's).
bool PassHostOrder(std::uintptr_t ms, std::uint64_t id, std::uintptr_t ret) noexcept {
    const int mode = g_mirror_mode.load();
    if (mode < sr::kOrderMirrorPass || !g_mirror_a.load() || !g_on.load() || !coop::Active() || !id) return false;
    const ULONGLONG t = GetTickCount64();
    bool listed = false;
    if (t < g_allow_until.load())
        for (int i = 0; i < kAllow && !listed; ++i) listed = g_allow[i].load() == id;
    if (!listed) return false;
    int order = 0;
    const sr::LockKind kind = Classify(ms, id, &order);
    const std::uint64_t ret_va = ret ? static_cast<std::uint64_t>(ret - mem::Base() + kImage) : 0;
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    const bool terminal_gs = !gs_ok || ((cur | req) & 0x3ull) != 0;  // unread: as a terminal (refused, as before)
    if (!sr::LockPassesHostOrder(mode, kind, listed, sr::TerminalStartReturn(ret_va), terminal_gs)) return false;
    g_mirror_passes.fetch_add(1);
    const unsigned slot = g_passed_n.fetch_add(1) % kAllow;
    g_passed[slot].store(id);
    g_passed_world[slot].store(coop::LocalWorldSerial());
    if (g_pass_log_id.exchange(id) != id || t - g_pass_log.load() > 10000) {
        g_pass_log.store(t);
        Log("[story] guest lock: her game's own start of main Order %d (id %llu) runs: the host's order in progress (D2, "
            "story_guest_order_mirror=%d; caller 0x%llX)",
            order, static_cast<unsigned long long>(id), mode, static_cast<unsigned long long>(ret_va));
    }
    return true;
}

// GitHub issue #37 (order_cargo_once), any thread: her game's start of an order the host has in progress is refused (its cargo
// exists once: his). Atomics and mem reads only.
bool RefuseHostOrder(std::uintptr_t ms, std::uint64_t id) noexcept {
    if (!g_once.load() || !g_on.load() || !coop::Active() || !id) return false;
    const ULONGLONG t = GetTickCount64();
    bool listed = false;
    if (t < g_once_until.load())
        for (int i = 0; i < kOnceIds && !listed; ++i) listed = g_once_ids[i].load() == id;
    if (!sr::OnceRefusesStart(true, listed, ngt::GuestCoStarted())) return false;
    int order = 0;
    const sr::LockKind kind = Classify(ms, id, &order);
    g_refused.fetch_add(1);
    g_once_refused.fetch_add(1);
    Note(sr::LockNote::host_has);
    if (g_once_log_id.exchange(id) != id || t - g_once_log.load() > 10000) {  // once per id per 10 s (the game may ask again)
        g_once_log.store(t);
        Log("[story] order cargo once: the game's start of %s Order %d (id %llu) refused: the host has it in progress: its cargo is his "
            "(order_cargo_once=1; he can hand it over)",
            kind == sr::LockKind::none ? "a" : sr::LockKindName(kind), order, static_cast<unsigned long long>(id));
    }
    return true;
}

std::uint8_t H_Start(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (PassHostOrder(ms, id, reinterpret_cast<std::uintptr_t>(_ReturnAddress()))) return o_start(ms, id, a, b);
    if (RefuseHostOrder(ms, id)) return 0;  // GitHub issue #37: before the lock's bits (a sub / standard order too)
    if (Refuse(ms, id, false)) return 0;
    return o_start(ms, id, a, b);
}
std::uint8_t H_Success(std::uintptr_t ms, std::uint64_t id, std::uint8_t a, std::uint8_t b) {
    if (Refuse(ms, id, true)) return 0;
    return o_success(ms, id, a, b);
}

bool Hook(std::uintptr_t va, void* detour, void** orig) {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[story] guest lock OFF: the hook on 0x%llX failed (%s)", static_cast<unsigned long long>(va), MH_StatusToString(st));
    }
    return st == MH_OK;
}

bool InProgress(const sr::Summary& s, std::uint64_t id) noexcept {
    for (int i = 0; i < s.progress_count; ++i)
        if (s.progress_id[i] == id) return true;
    return false;
}

// A refusal, on the game thread: what the relay (M9 G67) would send the host, and the story to compare 5 s later.
void Relay(const Refusal& r, double now) noexcept {
    if (!r.success) {
        Log("[story] guest lock: nothing to relay for the start of Order %d (id %llu): the host starts orders, story follow brings them", r.order,
            static_cast<unsigned long long>(r.id));
        return;
    }
    char pieces[400] = {};
    const int n = orders::OwnPiecesOf(static_cast<std::uint32_t>(r.id), pieces, sizeof(pieces));
    sr::Summary s;
    const bool have = story::ReadNow(&s) && s.valid;
    char story[120] = "her story unread";
    if (have) std::snprintf(story, sizeof(story), "her done crc 0x%08X, %d completed", s.done_crc, s.completed_count);
    Log("[story] guest lock: would relay to the host (not built: M9 G67): the delivery of Order %d (%s, id %llu); the order pieces her Sam "
        "carries for it: %s; %s",
        r.order, sr::LockKindName(r.kind), static_cast<unsigned long long>(r.id), n < 0 ? "not read" : pieces, story);
    g_check = Check{};
    g_check.on = true;
    g_check.r = r;
    g_check.at = now + kCheckAfterMs;
    g_check.have0 = have;
    g_check.done_crc0 = s.done_crc;
    g_check.completed0 = s.completed_count;
}

void CheckTick(double now) noexcept {
    if (!g_check.on || now < g_check.at) return;
    g_check.on = false;
    sr::Summary s;
    if (!story::ReadNow(&s) || !s.valid || !g_check.have0) {
        Log("[story] guest lock: %.0f s after the refusal of Order %d (id %llu): her story unread, not checked", kCheckAfterMs / 1000.0, g_check.r.order,
            static_cast<unsigned long long>(g_check.r.id));
        return;
    }
    const bool same = s.done_crc == g_check.done_crc0 && s.completed_count == g_check.completed0;
    Log("[story] guest lock: %.0f s after the refusal of Order %d (id %llu): %s here, done crc 0x%08X %s (%d completed)", kCheckAfterMs / 1000.0,
        g_check.r.order, static_cast<unsigned long long>(g_check.r.id), InProgress(s, g_check.r.id) ? "still in progress" : "not in progress",
        s.done_crc, same ? "unchanged" : "CHANGED", s.completed_count);
}

// Her terminal (TerminalOperation / TerminalOperationSimple, gs bits 0 / 1): the banner once per visit while deliveries are locked.
void TerminalTick(double now) noexcept {
    if (now < g_next_term) return;
    g_next_term = now + kTerminalPollMs;
    if (!(g_bits.load() & sr::kLockAll) || !coop::Active()) return;
    std::uint64_t cur = 0, req = 0;
    const bool at = game::ReadGameState(&cur, &req) && (cur & 0x3ull) != 0;
    if (at == g_at_terminal) return;
    g_at_terminal = at;
    if (!at) return;
    ++g_terminals;
    Note(sr::LockNote::terminal);
    Log("[story] guest lock: at a terminal (#%u, gs 0x%llX): her deliveries here count on the host's game (%s locked)", g_terminals,
        static_cast<unsigned long long>(cur & 0x3ull), sr::LockBitsText(g_bits.load()));
}

// ---------------------------------------------------------------- D2: the host's main order start mirrored (game thread)
// B: her game's thread starts the host's in-progress main order in HER world through the lock's trampoline (the game's own start
// 0x1433B80A0(MS, id, 0, 0), as the story graph's RequestDSMissionStart calls it). 1 queued, 0 the game refused it (CanStart),
// -1 a fault (the mirror off for the run), -2 her list does not say main Order `order` for it (not called).
int CallStart(std::uintptr_t ms, std::uint64_t id) noexcept {
    __try {
        return o_start(ms, id, 0, 0) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int MirrorStart(std::uint64_t id, int order) noexcept {
    std::uintptr_t ms = 0;
    if (!mem::Rd(A(kMsGlobal), ms) || !ms) return -2;
    int here = 0;
    if (Classify(ms, id, &here) != sr::LockKind::main || here != order) return -2;  // the pointer re-validated right before the call
    return CallStart(ms, id);
}

struct Track {
    std::uint64_t id = 0;
    int order = 0;
    int seqs = 0;
    std::uint16_t last_seq = 0;
    double seen_ms = 0;
    int tries = 0;
    double last_try_ms = -1;
    sr::MirrorGo go = sr::MirrorGo::no;
    const char* why = nullptr;
    char why_buf[160] = {};
    double logged_ms = -1e18;
    bool listed = false;  // in the newest ORD1
};
constexpr int kTracks = 8;
Track g_tr[kTracks];
std::uint32_t g_tr_world = 0;
std::uint64_t g_started[kTracks] = {};
int g_started_n = 0;
struct MirrorWatch {
    bool on = false;
    std::uint64_t id = 0;
    int order = 0;
    double t0 = 0, next = 0;
    bool started = false, at3 = false, at8 = false, at15 = false;
    std::uint16_t attempt = 0;
    int n0 = -1;                       // her pieces of the order at the start request (-1 not read)
    std::uint32_t before[16] = {};     // their baggage indices
    int deleted = 0;
    std::uint32_t world = 0;           // coop::LocalWorldSerial at the start request (a delete pass needs the same world)
    const char* held_why = nullptr;    // the delete pass's last logged hold (D2 review fix)
} g_mw;
double g_mirror_next = 0;
double g_ready_since = 0;
std::uint32_t g_ready_world = 0;
bool g_b_off_logged = false;

bool WasBefore(std::uint32_t idx) noexcept { return !sr::MirrorPieceNew(idx, g_mw.before, g_mw.n0 < 16 ? g_mw.n0 : 16); }
// Her pieces of the mirrored order: the new ones (not there at the start request) are her world's copy of the host's order
// cargo (the order's start made it in both worlds). `strip`: strip_order_cargo=1 deletes them through the game's own
// DeleteBaggage (cargo_strip.cpp's checked path; never a piece on her Sam, never a G69 proxy). Returns the new pieces left.
int MirrorPieces(const char* when, bool strip, bool final_check) noexcept {
    cargostrip::OrderPiece p[16];
    const int n = cargostrip::OrderPieces(static_cast<std::uint32_t>(g_mw.id), p, 16);
    if (n < 0) {
        Log("[story] order mirror: Order %d (id %llu) %s: its pieces in her world not read", g_mw.order, static_cast<unsigned long long>(g_mw.id), when);
        return 0;
    }
    // the start request's list must be whole (read, at most 16): else nothing is new and nothing is deleted
    const bool known = g_mw.n0 >= 0 && g_mw.n0 <= 16;
    int fresh = 0, held = 0;
    for (int i = 0; i < n && i < 16; ++i) {
        if (p[i].holder == 1) ++held;
        if (known && !WasBefore(p[i].idx)) ++fresh;
    }
    const int mode = cargostrip::StripModeNow();
    char tail[160] = "";
    if (!known) {
        std::snprintf(tail, sizeof(tail), ": not compared (the start request's list was not read whole)");
        strip = false;
    } else if (final_check) {
        const int dup = fresh;
        if (dup > 0)
            std::snprintf(tail, sizeof(tail), ": DUPLICATE: %d piece(s) her world made for the host's order are still there (strip_order_cargo=%d)", dup, mode);
        else std::snprintf(tail, sizeof(tail), ": no duplicate (%d copy(ies) of the host's order cargo deleted here)", g_mw.deleted);
    } else if (fresh > 0) {
        std::snprintf(tail, sizeof(tail), ": %d new: her world's copy of the host's order cargo", fresh);
    }
    Log("[story] order mirror: Order %d (id %llu) %s: its pieces in her world: %d (held by her Sam %d), %d at the start request%s", g_mw.order,
        static_cast<unsigned long long>(g_mw.id), when, n, held, g_mw.n0, tail);
    if (final_check || !known) return fresh;
    for (int i = 0; i < n && i < 16; ++i) {
        if (WasBefore(p[i].idx)) continue;
        const char* act = "kept (strip_order_cargo is not 1)";
        const char* why = nullptr;
        const bool proven = sr::MirrorDeleteProven(g_mw.order);
        if (strip && mode == 1 && !proven) act = "kept (the copy's delete is proven for Order 3 only: a cargo loss could fail her copy of this order)";
        if (strip && mode == 1 && proven) {
            if (cargostrip::MirrorDelete(p[i].idx, p[i].code, &why)) {
                ++g_mw.deleted;
                act = "deleted (DeleteBaggage)";
            } else {
                act = "NOT deleted";
            }
        }
        Log("[story] order mirror:   #%u: 0x%08X attr %u case %u order %llu state %u holder %u: %s%s%s", p[i].idx, p[i].code, p[i].attr, p[i].kase,
            static_cast<unsigned long long>(g_mw.id), p[i].use, p[i].holder, act, why ? ": " : "", why ? why : "");
    }
    return fresh;
}

void MirrorWatchTick(double now) noexcept {
    if (!g_mw.on || now < g_mw.next) return;
    g_mw.next = now + 500;
    const double t = (now - g_mw.t0) / 1000.0;
    storyjump::MirrorOrder mo;
    const bool read = storyjump::MirrorOrderOf(g_mw.id, &mo) && mo.info;
    if (read) {
        if (mo.attempt != g_mw.attempt) {
            Log("[story] order mirror: Order %d (id %llu) attempt %u -> %u here (%.1f s)", g_mw.order, static_cast<unsigned long long>(g_mw.id), g_mw.attempt,
                mo.attempt, t);
            g_mw.attempt = mo.attempt;
        }
        if (!g_mw.started && mo.attempt == sr::kStateProgress) {
            g_mw.started = true;
            Log("[story] order mirror: the host's Order %d (id %llu) started here: attempt 4 after %.1f s", g_mw.order, static_cast<unsigned long long>(g_mw.id), t);
        }
    }
    // the delete passes (+3 s, and +8 s for a copy not deletable then): each only while her world is clean and settled, checked
    // right before it (D2 review fix: a load of the host's save moves the world serial only at its end); postponed while blocked,
    // dropped after +13 s (her copy kept: the +15 s check logs DUPLICATE)
    const bool due3 = !g_mw.at3 && t >= 3, due8 = g_mw.at3 && !g_mw.at8 && t >= 8;
    if (due3 || due8) {
        sr::MirrorDeleteIn di;
        di.t_s = t;
        std::uint32_t counter = 0;
        di.world_ready = coop::WorldReady(&counter);
        di.same_world = coop::LocalWorldSerial() == g_mw.world;
        di.incoming = coop::HostSaveIncoming();
        di.clean = coop::StoryCleanBlock();
        std::uint64_t cur = 0, req = 0;
        di.gs_ok = game::ReadGameState(&cur, &req);
        di.gs = cur | req;
        const sr::MirrorDeleteOut dd = sr::MirrorDeleteDecide(di);
        char when[24];
        std::snprintf(when, sizeof(when), "+%.1f s", t);
        if (dd.go == sr::MirrorDelGo::go) {
            if (g_mw.held_why) Log("[story] order mirror: Order %d (id %llu) %s: her world is clean again: the delete pass runs", g_mw.order,
                                   static_cast<unsigned long long>(g_mw.id), when);
            g_mw.held_why = nullptr;
            if (due3) {
                g_mw.at3 = true;
                MirrorPieces(when, true, false);
            } else {
                g_mw.at8 = true;
                cargostrip::OrderPiece p[16];
                const int n = cargostrip::OrderPieces(static_cast<std::uint32_t>(g_mw.id), p, 16);
                bool left = false;
                for (int i = 0; i < n && i < 16 && !left && g_mw.n0 >= 0 && g_mw.n0 <= 16; ++i) left = !WasBefore(p[i].idx);
                if (left) MirrorPieces(when, true, false);
            }
        } else if (dd.go == sr::MirrorDelGo::drop) {
            Log("[story] order mirror: Order %d (id %llu) %s: the delete pass is DROPPED (%s for %.0f s): her copy of the order cargo is kept",
                g_mw.order, static_cast<unsigned long long>(g_mw.id), when, dd.why, sr::kMirrorDeleteLastS);
            g_mw.at3 = g_mw.at8 = true;
        } else if (g_mw.held_why != dd.why) {
            Log("[story] order mirror: Order %d (id %llu) %s: the delete pass waits: %s", g_mw.order, static_cast<unsigned long long>(g_mw.id), when, dd.why);
            g_mw.held_why = dd.why;
        }
    }
    if (!g_mw.at15 && t >= 15) {
        g_mw.at15 = true;
        MirrorPieces("+15 s", false, true);
        std::uint64_t cur = 0, req = 0;
        game::ReadGameState(&cur, &req);
        const bool over = ((cur | req) & ((1ull << 13) | (1ull << 14) | (1ull << 17))) != 0;  // GameOver, Faint, Annihilation
        if (g_mw.started)
            Log("[story] order mirror: Order %d (id %llu) +15 s: her copy attempt %u (%s)%s", g_mw.order, static_cast<unsigned long long>(g_mw.id),
                read ? mo.attempt : 0, read && mo.attempt == sr::kStateProgress ? "still running" : "BROKE: no longer running here",
                over ? "; her game is in a Game Over / faint state" : "");
    }
    if (!g_mw.started && now - g_mw.t0 >= sr::kMirrorWatchMs) {
        Log("[story] order mirror: Order %d (id %llu) stalled at attempt %u after 30 s here", g_mw.order, static_cast<unsigned long long>(g_mw.id), g_mw.attempt);
        g_mw.on = false;
        return;
    }
    if (g_mw.started && g_mw.at15) g_mw.on = false;
}

Track* TrackOf(std::uint64_t id, bool make) noexcept {
    for (Track& t : g_tr)
        if (t.id == id) return &t;
    if (!make) return nullptr;
    for (Track& t : g_tr)
        if (!t.id || !t.listed) {
            t = Track{};
            t.id = id;
            return &t;
        }
    return nullptr;
}

// GitHub issue #37 (order_cargo_once), game thread: the host's orders in progress (his fresh ORD1, every kind, not in his done
// list) into the atomic list H_Start reads (until 2 s from now). A change of the list is logged.
void OnceTick(double now) noexcept {
    if (!g_once.load() || now < g_once_next) return;
    g_once_next = now + 250;
    orderrules::Msg h;
    double age = 0;
    if (!orders::HostOrders(now, &h, &age)) {
        g_once_until.store(0);
        return;
    }
    std::uint64_t ids[kOnceIds] = {};
    int k = 0;
    for (int i = 0; i < h.n_orders && i < orderrules::kMaxOrders && k < kOnceIds; ++i) {
        bool done = false;
        for (int j = 0; j < h.n_done && j < orderrules::kMaxDone && !done; ++j) done = h.done[j] == h.orders[i].id;
        if (!done && h.orders[i].id) ids[k++] = h.orders[i].id;
    }
    for (int i = 0; i < kOnceIds; ++i) g_once_ids[i].store(ids[i]);
    g_once_until.store(GetTickCount64() + 2000);
    bool same = g_once_told_n == k;
    for (int i = 0; i < k && same; ++i) same = g_once_told[i] == ids[i];
    if (same) return;
    g_once_told_n = k;
    char list[200] = "";
    std::size_t at = 0;
    for (int i = 0; i < k; ++i) {
        g_once_told[i] = ids[i];
        int order_no = 0;
        bool main = false;
        for (int j = 0; j < h.n_orders && j < orderrules::kMaxOrders; ++j)
            if (h.orders[j].id == ids[i]) order_no = h.orders[j].order_no, main = h.orders[j].main;
        const int w = std::snprintf(list + at, sizeof(list) - at, "%sOrder %d (%s, id %llu)", i ? ", " : "", order_no, main ? "main" : "sub/standard",
                                    static_cast<unsigned long long>(ids[i]));
        if (w < 0 || static_cast<std::size_t>(w) >= sizeof(list) - at) break;
        at += static_cast<std::size_t>(w);
    }
    Log("[story] order cargo once: the host's orders in progress: %d%s%s: her game's start of any of them is refused", k, k ? ": " : "", list);
}

void MirrorTick(double now) noexcept {
    const int mode = g_mirror_mode.load();
    if (mode <= 0 || !g_on.load()) return;
    if (now < g_mirror_next) return;
    g_mirror_next = now + 250;
    const std::uint32_t world = coop::LocalWorldSerial();
    if (world != g_tr_world) {  // a load of the host's save: his state is hers again, every id counts from 0
        if (g_mw.on) Log("[story] order mirror: Order %d (id %llu): her world was reloaded; the watch ends", g_mw.order, static_cast<unsigned long long>(g_mw.id));
        for (Track& t : g_tr) t = Track{};
        g_started_n = 0;
        g_mw = MirrorWatch{};
        g_tr_world = world;
    }
    orderrules::Msg h;
    double age = 0;
    const bool fresh = orders::HostOrders(now, &h, &age);
    // A's allow-list: the host's main orders in progress, not in his done list (H_Start reads it until 2 s from now)
    if (fresh && g_mirror_a.load()) {
        int k = 0;
        for (int i = 0; i < h.n_orders && i < orderrules::kMaxOrders && k < kAllow; ++i) {
            if (!h.orders[i].main) continue;
            bool done = false;
            for (int j = 0; j < h.n_done && j < orderrules::kMaxDone && !done; ++j) done = h.done[j] == h.orders[i].id;
            if (!done) g_allow[k++].store(h.orders[i].id);
        }
        for (; k < kAllow; ++k) g_allow[k].store(0);
        g_allow_until.store(GetTickCount64() + 2000);
    } else {
        g_allow_until.store(0);
    }
    MirrorWatchTick(now);
    std::uint32_t counter = 0;
    const bool ready = coop::WorldReady(&counter);
    if (!ready) g_ready_since = 0;
    else if (g_ready_since <= 0 || g_ready_world != world) {
        g_ready_since = now;
        g_ready_world = world;
    }
    for (Track& t : g_tr) {  // the ids still in his list keep their track (a new id takes a free or an unlisted one)
        t.listed = false;
        for (int i = 0; fresh && t.id && i < h.n_orders && i < orderrules::kMaxOrders && !t.listed; ++i) t.listed = h.orders[i].id == t.id;
    }
    if (!fresh || g_mw.on) return;  // one start watched at a time
    for (int i = 0; i < h.n_orders && i < orderrules::kMaxOrders; ++i) {
        const orderrules::Order& o = h.orders[i];
        Track* tr = TrackOf(o.id, true);
        if (!tr) continue;
        tr->listed = true;
        if (tr->seqs == 0 || tr->last_seq != h.seq) {
            if (tr->seqs == 0) tr->seen_ms = now;
            ++tr->seqs;
            tr->last_seq = h.seq;
        }
        tr->order = o.order_no;
        sr::OrderMirrorIn in;
        in.mode = mode;
        in.guest = in.host_save = in.lock_on = true;  // Install: the lock is on only for the guest of a host-held save
        in.new_game_together = ngt::GuestCoStarted();
        in.now_ms = now;
        in.ord1_fresh = true;
        in.his_main = o.main;
        for (int j = 0; j < h.n_done && j < orderrules::kMaxDone; ++j)
            if (h.done[j] == o.id) in.his_done = true;
        in.his_order = o.order_no;
        in.seen_seqs = tr->seqs;
        in.seen_ms = tr->seen_ms;
        in.world_ready = ready;
        in.ready_ms = g_ready_since;
        in.tries = tr->tries;
        in.last_try_ms = tr->last_try_ms;
        storyjump::MirrorOrder mo;
        const char* busy = nullptr;
        char busy_buf[160] = {};
        if (o.main && !in.his_done && ready) {  // the reads only when his side and her world could go
            busy = coop::StoryCleanBlock();
            if (!busy) busy = coop::HostSaveIncoming();
            if (!busy && storyjump::FollowCutsceneRunning()) busy = "her followed cutscene runs";
            if (storyjump::MirrorOrderOf(o.id, &mo)) {
                in.story_read = true;
                in.listed_here = mo.listed;
                in.main_here = mo.main;
                in.info_here = mo.info;
                in.order_here = mo.order;
                in.order_state = mo.order_state;
                in.attempt = mo.attempt;
                in.order_episode = mo.episode;
                in.her_episode = mo.her_episode;
                in.point_area = mo.point_area;
                in.her_area = mo.her_area;
                in.in_progress_here = sr::AttemptRunning(mo.attempt);
                if (!busy && mo.gate[0]) {
                    std::snprintf(busy_buf, sizeof(busy_buf), "%s", mo.gate);
                    busy = busy_buf;
                }
            } else if (!busy) {
                std::snprintf(busy_buf, sizeof(busy_buf), "%s", mo.why[0] ? mo.why : "her order list is not read");
                busy = busy_buf;
            }
            std::uintptr_t flow = 0;
            std::uint8_t fb = 0;
            if (!mem::Rd(A(kFlowGlobal), flow) || !flow || !mem::Rd(flow + kFlowTerminal, fb)) {
                if (!busy) busy = "the flow manager is not read";
            } else {
                in.terminal_flag = (fb & 1) != 0;
            }
        }
        in.busy = busy;
        const sr::OrderMirrorOut d = sr::OrderMirrorDecide(in);
        const bool same = d.go == tr->go && tr->why && std::strcmp(tr->why, d.why) == 0;
        if (d.go != sr::MirrorGo::go) {
            if (!same && (d.go == sr::MirrorGo::no || tr->go != sr::MirrorGo::wait || now - tr->logged_ms >= 3000)) {
                Log("[story] order mirror: the host's Order %d (%s, id %llu): %s: %s", o.order_no, o.main ? "main" : "sub", static_cast<unsigned long long>(o.id),
                    d.go == sr::MirrorGo::no ? "not mirrored" : "waits", d.why);
                tr->logged_ms = now;
                tr->go = d.go;
                std::snprintf(tr->why_buf, sizeof(tr->why_buf), "%s", d.why);
                tr->why = tr->why_buf;
            }
            continue;
        }
        tr->go = d.go;
        tr->why = "";
        ++tr->tries;
        tr->last_try_ms = now;
        if (mode == sr::kOrderMirrorLog) {
            tr->tries = sr::kMirrorTries;  // once
            Log("[story] order mirror: the host's Order %d (main, id %llu) in progress (ORD1 #%u, %.1f s old): would start here (log only, "
                "story_guest_order_mirror=1)",
                o.order_no, static_cast<unsigned long long>(o.id), static_cast<unsigned>(h.seq), age / 1000.0);
            continue;
        }
        if (!g_mirror_b.load()) {
            if (!g_b_off_logged) Log("[story] order mirror: the host's Order %d (id %llu): not started here: the mirror's start is off (a byte check)", o.order_no,
                                     static_cast<unsigned long long>(o.id));
            g_b_off_logged = true;
            tr->tries = sr::kMirrorTries;
            continue;
        }
        cargostrip::OrderPiece before[16];
        const int n0 = cargostrip::OrderPieces(o.id, before, 16);
        const int r = MirrorStart(o.id, o.order_no);
        if (r == -1) {
            g_mirror_b.store(false);
            Log("[story] order mirror OFF for this run: the start of Order %d (id %llu) FAULTED", o.order_no, static_cast<unsigned long long>(o.id));
            return;
        }
        if (r == -2) {
            Log("[story] order mirror: the host's Order %d (id %llu): not started here: her mission system does not say main Order %d for it (try %d)",
                o.order_no, static_cast<unsigned long long>(o.id), o.order_no, tr->tries);
            continue;
        }
        if (r == 0) {
            Log("[story] order mirror: the host's Order %d (id %llu): the game refused the start here (CanStart: its conditions or a pending op; try %d)",
                o.order_no, static_cast<unsigned long long>(o.id), tr->tries);
            continue;
        }
        g_mirror_starts.fetch_add(1);
        if (g_started_n < kTracks) g_started[g_started_n++] = o.id;
        g_mw = MirrorWatch{};
        g_mw.on = true;
        g_mw.id = o.id;
        g_mw.order = o.order_no;
        g_mw.t0 = now;
        g_mw.next = now + 500;
        g_mw.attempt = in.attempt;
        g_mw.n0 = n0;
        g_mw.world = world;
        for (int k = 0; k < n0 && k < 16; ++k) g_mw.before[k] = before[k].idx;
        Log("[story] order mirror: the host's Order %d (main, id %llu) in progress (ORD1 #%u, %.1f s old): start requested here (her attempt %u, "
            "episode %d / hers %d; her pieces of it: %d)",
            o.order_no, static_cast<unsigned long long>(o.id), static_cast<unsigned>(h.seq), age / 1000.0, in.attempt, in.order_episode, in.her_episode, n0);
        return;
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    const int bits = cfg.story_guest_lock & sr::kLockAll;
    if (!bits) {
        if (cfg.role == Role::guest && cfg.host_save) Log("[story] guest lock off (story_guest_lock=0): her game may start and complete orders alone");
        return;
    }
    if (cfg.role != Role::guest || !cfg.host_save) {
        Log("[story] guest lock not used: %s", cfg.role != Role::guest ? "not a guest (the host leads the story)" : "host_save=0 (no host-held save)");
        return;
    }
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[story] guest lock OFF: %s (0x%llX) byte check failed", s.name, static_cast<unsigned long long>(s.va));
        return;
    }
    if (!Hook(kOrderStart, reinterpret_cast<void*>(&H_Start), reinterpret_cast<void**>(&o_start))) return;
    if (!Hook(kOrderSuccess, reinterpret_cast<void*>(&H_Success), reinterpret_cast<void**>(&o_success))) {
        MH_DisableHook(reinterpret_cast<void*>(A(kOrderStart)));
        MH_RemoveHook(reinterpret_cast<void*>(A(kOrderStart)));
        return;
    }
    g_bits.store(bits);
    g_on.store(true);
    // GitHub issue #37: her start of an order the host has in progress (any kind) refused too
    g_once.store(cfg.order_cargo_once);
    Log("[story] order cargo once (issue #37, order_cargo_once=%d): %s", cfg.order_cargo_once ? 1 : 0,
        cfg.order_cargo_once ? "on: her game's start of ANY order the host has in progress (his ORD1) is refused: its cargo is his"
                             : "off: only the lock's bits decide her starts");
    Log("[story] guest lock on (story_guest_lock=%d: %s): the game's order success 0x%llX of %s and the start 0x%llX of %s are refused in our "
        "game while the host-held session runs; the host leads the story",
        bits, sr::LockBitsText(bits), static_cast<unsigned long long>(kOrderSuccess), sr::LockBitsText(bits),
        static_cast<unsigned long long>(kOrderStart), (bits & sr::kLockMain) ? "main orders" : "nothing");
    // GitHub issue #2 extra D2: the order mirror (its parts' checks; the lock itself stays as above whatever they say)
    const int mode = cfg.story_guest_order_mirror;
    if (mode <= 0) {
        Log("[story] order mirror off (story_guest_order_mirror=0): the host's main order starts reach her world with his follow save");
        return;
    }
    bool b_ok = true, a_ok = mode >= sr::kOrderMirrorPass;
    for (const Rip& r : kMirrorRips) {
        if (mem::RipTarget(A(r.insn), r.rel_off, r.len) == A(r.want)) continue;
        Log("[story] order mirror: byte check FAILED: %s (0x%llX): its start is off", r.name, static_cast<unsigned long long>(r.insn));
        b_ok = false;
    }
    for (const Site& s : kMirrorSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[story] order mirror: byte check FAILED: %s: its start is off", s.name);
        b_ok = false;
    }
    if (a_ok)
        for (const Site& s : kTerminalSites) {
            if (mem::CodeMatches(A(s.va), s.sig)) continue;
            Log("[story] order mirror: byte check FAILED: %s: her own start of his order stays refused", s.name);
            a_ok = false;
        }
    g_mirror_b.store(b_ok);
    g_mirror_a.store(a_ok);
    g_mirror_mode.store(mode);
    Log("[story] order mirror on (story_guest_order_mirror=%d: %s): %s; %s; her success (delivery) of it stays refused, the host's world is never "
        "written",
        mode, sr::OrderMirrorText(mode),
        mode == sr::kOrderMirrorLog ? "log only (no start)"
        : b_ok                      ? "her game starts the host's main order in progress (his ORD1) in her world"
                                    : "her game's start is OFF (a byte check)",
        mode < sr::kOrderMirrorPass ? "her own start of it stays refused (3 lets it pass)"
        : a_ok                      ? "her own non-terminal start of it passes the lock"
                                    : "her own start of it stays refused (a byte check)");
}

bool Active() noexcept { return g_on.load(); }
bool WouldRefuseSuccess(std::uint64_t id) noexcept {
    if (!g_on.load() || !coop::Active() || !id || ngt::GuestCoStarted()) return false;
    std::uintptr_t ms = 0;
    if (!mem::Rd(A(kMsGlobal), ms) || !ms) return false;
    int order = 0;
    const sr::LockKind kind = Classify(ms, id, &order);
    const bool wide = GetTickCount64() < g_wide_until.load();
    return sr::LockRefusesSuccessIn(g_bits.load(), kind, wide);
}
int Bits() noexcept { return g_on.load() ? g_bits.load() : 0; }
unsigned RefusedCount() noexcept { return g_refused.load(); }
void SuccessRefusals(std::uint32_t* n, std::uint64_t* id) noexcept {
    if (n) *n = g_succ_refused_n.load();
    if (id) *id = g_succ_refused_id.load();
}
bool OnceOn() noexcept { return g_on.load() && g_once.load(); }
unsigned OnceRefusedCount() noexcept { return g_once_refused.load(); }

void SetWide(unsigned long long until_tick, const char* why) noexcept {
    if (why) g_wide_why.store(why);
    g_wide_until.store(static_cast<ULONGLONG>(until_tick));
}
bool WideNow() noexcept { return g_on.load() && GetTickCount64() < g_wide_until.load(); }
unsigned WideOnlyCount() noexcept { return g_wide_only.load(); }
unsigned WideRefusedCount() noexcept { return g_wide_all.load(); }

sr::LockNote CurrentNote() noexcept {
    if (!g_on.load() || GetTickCount64() >= g_note_until.load()) return sr::LockNote::none;
    return static_cast<sr::LockNote>(g_note.load());
}

int MirroredIds(std::uint64_t* out, int cap) noexcept {
    if (!out || cap <= 0) return 0;
    int n = 0;
    if (coop::LocalWorldSerial() == g_tr_world)
        for (int i = 0; i < g_started_n && n < cap; ++i) out[n++] = g_started[i];
    const std::uint32_t world = coop::LocalWorldSerial();
    for (int i = 0; i < kAllow && n < cap; ++i) {
        const std::uint64_t id = g_passed[i].load();
        if (id && g_passed_world[i].load() == world) out[n++] = id;
    }
    return n;
}
unsigned MirrorStartCount() noexcept { return g_mirror_starts.load(); }
unsigned MirrorPassCount() noexcept { return g_mirror_passes.load(); }

void Tick(double now_ms) noexcept {
    if (!g_on.load()) return;
    Refusal q[kQueue];
    unsigned n = 0, lost = 0;
    AcquireSRWLockExclusive(&g_q_lock);
    for (; n < g_q_n; ++n) q[n] = g_q[n];
    g_q_n = 0;
    lost = g_q_lost;
    g_q_lost = 0;
    ReleaseSRWLockExclusive(&g_q_lock);
    if (lost) Log("[story] guest lock: %u refusal(s) not listed (the queue was full)", lost);
    for (unsigned i = 0; i < n; ++i) Relay(q[i], now_ms);
    CheckTick(now_ms);
    TerminalTick(now_ms);
    OnceTick(now_ms);  // GitHub issue #37
    MirrorTick(now_ms);
}

}  // namespace st::storylock
