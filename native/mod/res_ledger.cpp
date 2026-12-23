// Round 42 (M8 G63): the resource ledger, the game side. See res_ledger.hpp; the pure part (the gate, the LDG1 codec, each id
// once, the clamp at zero, the piece match, the resend rule, the text) is ledger_rules.hpp, unit-tested in
// tests/ledger_rules_tests.cpp.
#include "res_ledger.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "cargo_rules.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "ledger_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "random_nonce.hpp"
#include "road_rules.hpp"
#include "save_guard.hpp"
#include "visit.hpp"
#include "scene_sync.hpp"
#include "world_share.hpp"

namespace st::ledger {
namespace {
namespace mem = partner::mem;
namespace L = ledgerrules;
namespace RR = roadrules;
static_assert(L::kMaxSize <= link::kLedgerMax && L::kAckRoadSize <= link::kLedgerMax, "an LDG1 (round 45: a road spend / answer) must fit the link's queue");

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- what the game does (Ghidra, ds.exe; round 42)
// The terminal's contribution commit 0x142CF98E0 (vtable 0x143DE11C0 slot 3) gets its request in rsi: the amounts are the
// int32[6] at +0x54 (AddOwn 0x142C41540 is called with rdx = rsi + 0x54 at 0x142CF9961; its return 0x142CF996D is
// world_share's kTerminalAddOwnRet), the material pieces it consumes the array at +0x70 (i32 count, +0x78 the data: the
// pointers to the baggage manager's slots, each handed to 0x142C31080 after the AddOwn). The repair commit 0x142D32AA0
// (vtable 0x143DE7218 slot 3): the amounts at +0x2C (AddRepair 0x142C41CB0 at 0x142D32B8E, return 0x142D32B97), the pieces at
// +0x48 (count) / +0x50 (data). The request builder 0x142D10D40.. sums each piece into the amounts: the slot's list item
// (+0x28), its material descriptor (item +0x40, type DSGameRawMaterialtListItem: 0x14343BA30) and index (+0x48 < 6), and the
// slot's amount (f32 +0x100). So the guest's pieces are read in the commit, before the game takes them off her Sam.
constexpr std::uintptr_t kTermCommit = 0x142CF98E0, kTermVt = 0x143DE11C0, kTermCall = 0x142CF9961, kTermList = 0x142CF9978;
constexpr std::uintptr_t kRepCommit = 0x142D32AA0, kRepVt = 0x143DE7218, kRepCall = 0x142D32B8E, kRepList = 0x142D32BC0;
constexpr std::uintptr_t kTermAddOwnRet = 0x142CF996D, kRepAddRepairRet = 0x142D32B97;
constexpr std::uintptr_t kMatSum = 0x142D10D4F, kMatAmount = 0x142D10D74, kMatGet = 0x14343BA30;
constexpr std::uintptr_t kTermM = 0x54, kTermCount = 0x70, kTermData = 0x78, kRepM = 0x2C, kRepCount = 0x48, kRepData = 0x50;
constexpr std::uintptr_t kSlotItem = 0x28, kSlotAmount = 0x100, kItemCode = 0x34, kItemMat = 0x40, kMatIndex = 0x48;
constexpr std::uintptr_t kBagMgrGlobal = 0x147BF4968, kBagArray = 0x20, kBagStride = 0x240;
constexpr unsigned kBagMax = 7832;
// DSPlayerSystem_sExportedAddChiralCrystalCount(int) 0x1426E6530 (cut_diff.cpp / dev_tools.cpp): mov rbx, [0x147BE7980] (the
// player system); the count at +0x1B7C, clamped to 0..[+0x1B80].
constexpr std::uintptr_t kAddChiral = 0x1426E6530, kAddChiralLoad = 0x1426E653A, kPlayerSystem = 0x147BE7980, kCrystals = 0x1B7C;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kReadSites[] = {
    {kTermCall,   "48 8D 56 54 49 8B CF E8", "the terminal commit: AddOwn(cp, request + 0x54)"},
    {kTermList,   "4C 8D 6E 70 41 83 7D 00 00", "the terminal commit: the consumed pieces (request + 0x70)"},
    {kRepCall,    "48 8D 57 2C E8", "the repair commit: AddRepair(cp, request + 0x2C)"},
    {kRepList,    "4C 8B 77 50 4C 8D 6F 48", "the repair commit: the consumed pieces (request + 0x48 / + 0x50)"},
    {kMatSum,     "48 8B 4E 28 E8 ?? ?? ?? ?? 48 85 C0 74 27 0F B7 40 48 66 83 F8 06 73 1D", "the request builder: the piece's material (item, +0x48 < 6)"},
    {kMatAmount,  "C5 FA 58 86 00 01 00 00", "the request builder: the piece's amount (slot + 0x100)"},
    {kMatGet,     "40 53 48 83 EC 20 48 8B 59 40 48 85 DB 74 48 48 8B 03 48 8B CB FF 10", "the material descriptor (item + 0x40)"},
};
constexpr const char* kChiralSig =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 1D ?? ?? ?? ?? 8B F9 E8 ?? ?? ?? ?? 4C 8B C0 48 85 C0 74 2D 8B 93 7C 1B 00 00 03 D7 79 04 "
    "33 D2 EB 0B 8B 83 80 1B 00 00 3B D0 0F 4F D0 89 93 7C 1B 00 00";
// clang-format on

// ---------------------------------------------------------------- state
bool g_on = false;   // Install's gate (role, host_save, resource_ledger)
bool g_dev = false;  // dev_tools=1 or a hidden run: the debug action's 1 / 2
int g_role = 0;
int g_guest_kit = 1;
L::Mode g_mode = L::Mode::host_pays;
std::atomic<bool> g_checked{false};
bool g_read_ok = false, g_chiral_ok = false;
SRWLOCK g_check_lock = SRWLOCK_INIT;
double g_now = 0;

// guest: her spends, from the commit (any thread) to the Tick
struct Inbox {
    L::Spend s;
    char what[96];
    std::int32_t crystals_before;
};
SRWLOCK g_in_lock = SRWLOCK_INIT;
Inbox g_in[16];
unsigned g_in_n = 0, g_in_lost = 0;
std::atomic<unsigned> g_builds{0}, g_dev_builds{0};

std::uint32_t g_nonce = 0, g_seq = 0;
L::PendingSpend g_pend[L::kMaxPending];
L::Totals g_sent_tot, g_ans_tot;  // guest: what she sent; what the host answered he paid / was short
unsigned g_resends = 0, g_not_paid = 0, g_seen_answers = 0;
bool g_old_peer_told = false, g_no_sandbox_told = false, g_pcc_kit_told = false;
L::Spend g_last_acked;  // the newest answered spend (the debug resend)
bool g_have_last_acked = false;
std::int32_t g_his_after = -1;          // the host's crystals after his newest answer
std::uint32_t g_his_after_serial = 0;   // her world serial when it came
std::uint32_t g_his_after_seq = 0;
bool g_verdict_due = false;
std::uint32_t g_seen_serial = 0;
double g_serial_since = 0;

// guest, guest_kit=0: her PCCs around a build
struct PccCache {
    cargostrip::HeldPiece p[24];
    int n = 0;
    bool ok = false;
    double at = 0;
};
PccCache g_pcc;
unsigned g_builds_seen = 0;
double g_pcc_diff_at = 0;

// Round 45 (M10 G80 phase B): road devotes. session.ini road_contrib (both games): the guest sends her paver devotes as
// Kind::road; the host applies them to his paver (world_share's HostRoadDevote) and pays them, or refuses them.
bool g_road_cfg = true;
unsigned g_road_applied = 0, g_road_refused = 0, g_road_unsent = 0;
// guest: his paver after his newest applied road devote (her follow load compares hers)
struct RoadAfter {
    bool due = false;
    std::uint32_t paver = 0, level = 0, seq = 0, serial = 0;
    std::int32_t inv[L::kMats] = {};
} g_road_after;

// host
L::Applied g_applied;
L::Totals g_paid_tot;
L::SpendQueue g_hq;
unsigned g_refused = 0, g_resent_seen = 0, g_faults = 0;
struct PieceVerify {
    std::uint32_t idx[L::kMaxTake] = {}, code[L::kMaxTake] = {};
    int n = 0;
    double at = 0;
    std::uint32_t seq = 0;
} g_pverify;

void Check() {
    if (g_checked.load(std::memory_order_acquire)) return;
    AcquireSRWLockExclusive(&g_check_lock);
    if (!g_checked.load(std::memory_order_relaxed)) {
        int ok = 0, total = 0;
        for (const Site& s : kReadSites) {
            ++total;
            if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
            else Log("[kit] ledger byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
        }
        const struct {
            std::uintptr_t at, want;
            const char* name;
        } slots[] = {{kTermVt + 0x18, kTermCommit, "the terminal commit's vtable slot"}, {kRepVt + 0x18, kRepCommit, "the repair commit's vtable slot"}};
        for (const auto& s : slots) {
            ++total;
            if (mem::Q(A(s.at)) == A(s.want)) ++ok;
            else Log("[kit] ledger byte check FAILED: %s", s.name);
        }
        ++total;
        if (mem::RipTarget(A(kMatSum + 4), 1, 5) == A(kMatGet)) ++ok;
        else Log("[kit] ledger byte check FAILED: the request builder calls the material descriptor getter");
        g_read_ok = ok == total;
        g_chiral_ok = mem::CodeMatches(A(kAddChiral), kChiralSig) && mem::RipTarget(A(kAddChiralLoad), 3, 7) == A(kPlayerSystem);
        if (!g_chiral_ok) Log("[kit] ledger byte check FAILED: AddChiralCrystalCount and its player system global");
        Log("[kit] ledger byte checks: the commits' requests and pieces %d/%d (%s); AddChiralCrystalCount %s; the piece debits use cargo_strip's "
            "DeleteBaggage checks",
            ok, total, g_read_ok ? "ok" : "OFF: amounts only, no pieces", g_chiral_ok ? "ok" : "OFF: no crystal debit, no crystal read");
        g_checked.store(true, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&g_check_lock);
}

std::int32_t Crystals() {
    if (!g_chiral_ok) return -1;
    const std::uintptr_t ps = mem::Q(A(kPlayerSystem));
    std::int32_t c = -1;
    if (!ps || !mem::Rd(ps + kCrystals, c)) return -1;
    return c;
}
bool CallChiral(int n) noexcept {
    __try {
        reinterpret_cast<void (*)(int)>(A(kAddChiral))(n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Who a spend is from / an answer is for: the first guest or, on a host of more than two players, the guest in that slot.
const char* PeerLabel(char* out, std::size_t cap, unsigned slot = 0) {
    std::uint32_t gen = 0;
    if (slot ? link::PeerName(slot, out, cap, &gen) && out[0] : link::PeerName(out, cap, &gen, nullptr) && out[0]) return out;
    if (slot) std::snprintf(out, cap, "guest %u", slot + 1);
    else std::snprintf(out, cap, "%s", g_role == 1 ? "the guest" : "the host");
    return out;
}

// ---------------------------------------------------------------- guest: her payment, read in the commit (any thread)
// The request's consumed pieces: each a slot of the baggage manager (its index), the list item's NameCode, the material and
// the amount. false when a read failed (then the amounts go without pieces).
bool ReadPieces(std::uintptr_t req, bool repair, L::Spend& s) {
    std::int32_t count = 0;
    if (!mem::Rd(req + (repair ? kRepCount : kTermCount), count) || count < 0 || count > L::kMaxPieces) return false;
    const std::uintptr_t data = mem::Q(req + (repair ? kRepData : kTermData));
    if (count && !data) return false;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    for (std::int32_t i = 0; i < count; ++i) {
        const std::uintptr_t slot = mem::Q(data + 8 * static_cast<std::uintptr_t>(i));
        const std::uintptr_t li = slot ? mem::Q(slot + kSlotItem) : 0;
        const std::uintptr_t mat = li ? mem::Q(li + kItemMat) : 0;
        if (!mat || !mem::DerivesFrom(mem::RttiOf(mat), "DSGameRawMaterialtListItem")) return false;
        L::Piece& p = s.p[s.n];
        std::uint16_t res = 0;
        if (!mem::Rd(li + kItemCode, p.code) || !mem::Rd(mat + kMatIndex, res) || res >= L::kMats || !mem::Rd(slot + kSlotAmount, p.amount)) return false;
        p.res = static_cast<std::uint8_t>(res);
        p.idx = 0xFFFFFFFFu;
        if (mgr && slot >= mgr + kBagArray && (slot - mgr - kBagArray) % kBagStride == 0 && (slot - mgr - kBagArray) / kBagStride < kBagMax)
            p.idx = static_cast<std::uint32_t>((slot - mgr - kBagArray) / kBagStride);
        ++s.n;
    }
    return true;
}

void Push(const L::Spend& s, const char* what, std::int32_t before) {
    AcquireSRWLockExclusive(&g_in_lock);
    if (g_in_n < sizeof(g_in) / sizeof(g_in[0])) {
        Inbox& b = g_in[g_in_n++];
        b.s = s;
        std::snprintf(b.what, sizeof(b.what), "%s", what);
        b.crystals_before = before;
    } else {
        ++g_in_lost;
    }
    ReleaseSRWLockExclusive(&g_in_lock);
}

// ---------------------------------------------------------------- guest: send, resend, answers (game thread)
void Enqueue(const Inbox& in) {
    int slot = -1;
    for (int i = 0; i < L::kMaxPending && slot < 0; ++i)
        if (!g_pend[i].used || g_pend[i].acked) slot = i;
    if (slot < 0) {
        int oldest = 0;  // all unanswered: the oldest goes (logged): the ring never blocks a new spend
        for (int i = 1; i < L::kMaxPending; ++i)
            if (g_pend[i].s.seq < g_pend[oldest].s.seq) oldest = i;
        Log("[kit] guest: %d spends unanswered: spend #%u is dropped (the host never paid it)", L::kMaxPending, g_pend[oldest].s.seq);
        ++g_not_paid;
        slot = oldest;
    }
    L::PendingSpend& p = g_pend[slot];
    p = L::PendingSpend{};
    p.used = true;
    p.s = in.s;
    p.s.nonce = g_nonce;
    p.s.seq = ++g_seq;
    char amt[160];
    L::AmountsText(p.s.a, amt, sizeof(amt));
    const std::int32_t after = p.s.a[0] > 0 ? Crystals() : -1;
    char cr[64] = "";
    if (in.crystals_before >= 0 && after >= 0) std::snprintf(cr, sizeof(cr), " (her chiral crystals %d -> %d)", in.crystals_before, after);
    else if (after >= 0) std::snprintf(cr, sizeof(cr), " (her chiral crystals now %d)", after);
    Log("[kit] guest: spend #%u, %s%s: %s%s, %d piece(s) -> the host pays", p.s.seq, L::KindName(p.s.kind), in.what, amt, cr, p.s.n);
    std::int32_t none[L::kRes] = {};
    L::AddTo(g_sent_tot, p.s.a, none);
}

bool SendSpend(L::Spend s, bool retry) {
    if (retry) s.flags |= L::kFlagRetry;
    std::uint8_t b[L::kMaxSize];
    const std::size_t n = L::EncodeSpend(s, b, sizeof(b));
    return n && link::SendCombat(b, n);
}

void OnAck(const L::Ack& a) {
    L::PendingSpend* p = nullptr;
    for (L::PendingSpend& q : g_pend)
        if (q.used && q.s.nonce == a.nonce && q.s.seq == a.seq) p = &q;
    if (a.nonce != g_nonce) return;
    char paid[160], sh[160];
    L::AmountsText(a.paid, paid, sizeof(paid));
    L::AmountsText(a.short_, sh, sizeof(sh));
    if (a.result == L::Result::seen) ++g_seen_answers;
    const bool first = p && !p->acked;
    Log("[kit] guest: spend #%u answered by the host: %s: paid %s; short %s; his chiral crystals now %d%s", a.seq, L::ResultName(a.result), paid, sh,
        a.crystals_after, first ? "" : " (a resend's answer)");
    // round 45 (G80 phase B): a road devote's answer: refused -> her ONE native info-log line; applied -> his paver's numbers
    if (p && p->s.kind == L::Kind::road && first) {
        if (a.result == L::Result::refused || a.result == L::Result::off) {
            const RR::DevoteWhy w = a.result == L::Result::off ? RR::DevoteWhy::off : static_cast<RR::DevoteWhy>(a.why);
            char host[64], line[160];
            PeerLabel(host, sizeof(host));
            RR::FormatRefusal(w, host, line, sizeof(line));
            ++g_road_refused;
            const bool shown = nativeui::Post(line);
            Log("[kit] guest: road contribution (spend #%u, auto-paver id %u) REFUSED by the host: %s; nothing applied or paid in his world (her own paver keeps "
                "it until the follow); native info log: \"%s\"%s",
                a.seq, p->s.road.paver, RR::DevoteWhyName(w), line, shown ? "" : " (not shown: the native notices are off)");
        } else if (a.flags & L::kAckRoad) {
            ++g_road_applied;
            char inv[64];
            std::snprintf(inv, sizeof(inv), "%d/%d/%d/%d/%d/%d", a.inv_after[0], a.inv_after[1], a.inv_after[2], a.inv_after[3], a.inv_after[4], a.inv_after[5]);
            Log("[kit] guest: road contribution (spend #%u) applied to the host's auto-paver id %u: his paver invested %s, level %u", a.seq, a.paver, inv,
                a.level_after);
            g_road_after.due = true;
            g_road_after.paver = a.paver, g_road_after.level = a.level_after, g_road_after.seq = a.seq;
            g_road_after.serial = coop::LocalWorldSerial();
            std::memcpy(g_road_after.inv, a.inv_after, sizeof(g_road_after.inv));
        }
    }
    if (p) {
        if (first) {
            p->acked = true;
            L::AddTo(g_ans_tot, a.paid, a.short_);
        }
        g_last_acked = p->s;
        g_have_last_acked = true;
    }
    if (a.crystals_after >= 0 && (a.result == L::Result::applied || a.result == L::Result::seen)) {
        g_his_after = a.crystals_after;
        g_his_after_serial = coop::LocalWorldSerial();
        g_his_after_seq = a.seq;
        g_verdict_due = true;
    }
}

void GuestPcc(double now) {
    const unsigned b = g_builds.load(std::memory_order_acquire);
    const bool build = b != g_builds_seen;
    if (build) {
        g_builds_seen = b;
        if (g_guest_kit != 0) {
            if (!g_pcc_kit_told) {
                g_pcc_kit_told = true;
                Log("[kit] guest: a PCC build: her PCCs are her own kit (guest_kit=%d keeps them across loads): the host does not pay for it", g_guest_kit);
            }
            return;
        }
        g_pcc_diff_at = now + 1500.0;
        return;
    }
    if (g_guest_kit != 0) return;
    if (g_pcc_diff_at > 0 && now >= g_pcc_diff_at) {
        g_pcc_diff_at = 0;
        cargostrip::HeldPiece all[96];
        int n = 0, total = 0;
        if (!g_pcc.ok || !cargostrip::ReadSamPieces(all, 96, &n, &total)) {
            Log("[kit] guest: a PCC build: her PCCs were not read before / after: not sent");
            return;
        }
        L::Spend s;
        s.kind = L::Kind::pcc;
        for (int i = 0; i < g_pcc.n && s.n < L::kMaxPieces; ++i) {
            bool still = false;
            for (int k = 0; k < n && !still; ++k) still = all[k].idx == g_pcc.p[i].idx && all[k].code == g_pcc.p[i].code;
            if (still) continue;
            s.p[s.n++] = {g_pcc.p[i].idx, g_pcc.p[i].code, static_cast<std::uint8_t>(L::kPcc), 1.f};
            ++s.a[L::kPcc];
        }
        g_pcc.ok = false;
        if (!s.n) return;  // the build did not take a PCC from her Sam (a dev build, or a refused one)
        Inbox in;
        in.s = s;
        std::snprintf(in.what, sizeof(in.what), " (a structure from her PCC)");
        in.crystals_before = -1;
        Enqueue(in);
        return;
    }
    if (g_pcc_diff_at == 0 && now - g_pcc.at >= 1000.0) {  // the cache before the next build
        g_pcc.at = now;
        cargostrip::HeldPiece all[96];
        int n = 0, total = 0;
        g_pcc.ok = cargostrip::ReadSamPieces(all, 96, &n, &total);
        g_pcc.n = 0;
        for (int i = 0; i < n && g_pcc.n < 24; ++i)
            if (all[i].item_ok && L::IsPcc(all[i].code)) g_pcc.p[g_pcc.n++] = all[i];
    }
}

void GuestTick(double now) {
    // her payments from the commits
    Inbox in[16];
    unsigned n = 0, lost = 0;
    AcquireSRWLockExclusive(&g_in_lock);
    n = g_in_n;
    std::memcpy(in, g_in, sizeof(Inbox) * n);
    g_in_n = 0;
    lost = g_in_lost;
    g_in_lost = 0;
    ReleaseSRWLockExclusive(&g_in_lock);
    if (lost) Log("[kit] guest: %u spend(s) lost (more than 16 in one tick)", lost);
    for (unsigned i = 0; i < n; ++i) {
        if (!automation::SavesRedirected()) {
            if (!g_no_sandbox_told) {
                g_no_sandbox_told = true;
                Log("[kit] guest: her saves are not redirected: her spends are not sent (never on a real save)");
            }
            continue;
        }
        Enqueue(in[i]);
    }
    if (coop::Active()) GuestPcc(now);
    // send / resend until answered
    const bool takes = scene::PeerTakesLedger();
    const bool known = scene::PeerHelloKnown();
    const std::uint32_t gen = link::Generation();
    for (L::PendingSpend& p : g_pend) {
        if (!p.used || p.acked) continue;
        // round 45 (G80 phase B): a road devote goes only to a host that takes it (kCap2Roads); else it is not sent and not
        // paid (her paver keeps it until the next load), one native info-log line
        if (p.s.kind == L::Kind::road && known && takes && !scene::PeerTakesRoads()) {
            char host[64], line[160];
            PeerLabel(host, sizeof(host));
            RR::FormatRefusal(RR::DevoteWhy::off, host, line, sizeof(line));
            nativeui::Post(line);
            Log("[kit] guest: road contribution (spend #%u, auto-paver id %u) UNSENT: the host's game does not take road contributions (no kCap2Roads: an "
                "older build or road_contrib=0 there); not paid, nothing in his world; native info log: \"%s\"",
                p.s.seq, p.s.road.paver, line);
            p.acked = true;
            ++g_not_paid;
            ++g_road_unsent;
            continue;
        }
        if (!takes) {
            if (!known) continue;  // no link (yet): kept, sent when the host's HELLO says kCapLedger
            if (!g_old_peer_told) {
                g_old_peer_told = true;
                Log("[kit] guest: the host's game does not take the resource ledger (an older build, or resource_ledger=0 / host_save=0 there): "
                    "what she spends is NOT paid by the host (it refills at her next load)");
            }
            p.acked = true;  // dropped: nothing is debited on an old host
            ++g_not_paid;
            continue;
        }
        if (!L::SendDue(p, now, gen)) continue;
        const bool again = p.sent;
        if (!SendSpend(p.s, again)) continue;
        if (again && ++g_resends <= 8) Log("[kit] guest: spend #%u resent (no answer yet)", p.s.seq);
        p.sent = true;
        p.sent_at = now;
        p.sent_gen = gen;
    }
    // after her next load: her crystals against his
    const bool ready = coop::Active() && coop::WorldReady(nullptr);
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (serial != g_seen_serial) g_seen_serial = serial, g_serial_since = now;
    if (g_road_after.due && ready && serial != g_road_after.serial && now - g_serial_since >= 8000.0) {
        g_road_after.due = false;
        std::int32_t inv[L::kMats] = {};
        std::uint32_t level = 0, max_level = 0;
        if (wshare::PaverRead(g_road_after.paver, inv, &level, &max_level)) {
            Log("[kit] guest: after load #%u her auto-paver id %u invested %d/%d/%d/%d/%d/%d level %u/%u, the host's after spend #%u %d/%d/%d/%d/%d/%d level %u: %s", serial,
                g_road_after.paver, inv[0], inv[1], inv[2], inv[3], inv[4], inv[5], level, max_level, g_road_after.seq, g_road_after.inv[0], g_road_after.inv[1],
                g_road_after.inv[2], g_road_after.inv[3], g_road_after.inv[4], g_road_after.inv[5], g_road_after.level,
                RR::PaverVerdict(inv, level, g_road_after.inv, g_road_after.level));
        } else {
            Log("[kit] guest: after load #%u her auto-paver id %u was not read (the host's after spend #%u: level %u)", serial, g_road_after.paver, g_road_after.seq,
                g_road_after.level);
        }
    }
    if (g_verdict_due && ready && serial != g_his_after_serial && now - g_serial_since >= 8000.0) {
        g_verdict_due = false;
        const std::int32_t hers = Crystals();
        Log("[kit] guest: after load #%u her chiral crystals %d, the host's after spend #%u %d: %s", serial, hers, g_his_after_seq, g_his_after,
            L::StockVerdict(hers, g_his_after));
    }
}

// ---------------------------------------------------------------- host: each spend once (game thread)
void Answer(const L::Ack& a, unsigned slot) {
    std::uint8_t b[L::kAckRoadSize];  // round 45: a road answer carries his paver's numbers
    const std::size_t n = L::EncodeAck(a, b, sizeof(b));
    if (!n || !link::SendCombatTo(slot, b, n)) Log("[kit] host: the answer to spend #%u was not sent (the guest resends; it is answered then)", a.seq);
}

void Apply(const L::Spend& s, unsigned slot, double now) {
    char who[64];
    PeerLabel(who, sizeof(who), slot);
    L::Ack a;
    a.nonce = s.nonce, a.seq = s.seq;
    const bool road = s.kind == L::Kind::road;
    if (road) a.flags |= L::kAckRoad, a.paver = s.road.paver;
    if ((s.flags & L::kFlagDev) && !automation::SavesRedirected()) {
        a.result = L::Result::refused;
        a.why = road ? static_cast<std::uint8_t>(RR::DevoteWhy::dev_real) : 0;
        a.crystals_after = Crystals();
        g_applied.Add(a);
        ++g_refused;
        Log("[kit] host: spend #%u from %s is a dev test spend and his saves are real: refused (not debited)", s.seq, who);
        Answer(a, slot);
        return;
    }
    // round 45 (G80 phase B): her road devote is applied to HIS paver first (the game's own AddOthers / Status / QueueLevelUp,
    // world_share.cpp HostRoadDevote); refused there: nothing applied, nothing debited, the reason answered. Applied: he pays
    // what his paver took (the excess it did not need is not paid).
    L::Spend pay = s;
    if (road) {
        RR::DevoteIn in;
        in.paver = s.road.paver, in.road = s.road.road, in.seq = s.seq;
        for (int k = 0; k < 3; ++k) in.pos[k] = s.road.pos[k];
        for (int k = 0; k < L::kMats; ++k) in.m[k] = s.a[k];
        RR::DevoteOut out;
        if (!g_road_cfg) out.why = RR::DevoteWhy::off;
        else wshare::HostRoadDevote(in, &out, who);
        if (out.why != RR::DevoteWhy::ok) {
            a.result = L::Result::refused;
            a.why = static_cast<std::uint8_t>(out.why);
            a.crystals_after = Crystals();
            g_applied.Add(a);
            ++g_refused;
            ++g_road_refused;
            Log("[kit] host: spend #%u from %s (a road contribution%s on auto-paver id %u) REFUSED: %s; nothing applied, not debited", s.seq, who,
                (s.flags & L::kFlagDev) ? ", a dev devote" : "", s.road.paver, RR::DevoteWhyName(out.why));
            Answer(a, slot);
            return;
        }
        ++g_road_applied;
        a.level_after = out.level;
        std::memcpy(a.inv_after, out.inv_after, sizeof(a.inv_after));
        const int dropped = L::TrimToApplied(pay, out.applied);
        bool excess = false;
        for (int k = 0; k < L::kMats; ++k) excess = excess || out.excess[k] > 0;
        if (excess || dropped)
            Log("[kit] host: spend #%u: his auto-paver took less than she gave: paid for what it took (%d piece(s) of hers not paid)", s.seq, dropped);
    }
    // chiral crystals: the game's own AddChiralCrystalCount, never below zero
    const std::int32_t have = Crystals();
    std::int32_t after = have;
    if (pay.a[0] > 0) {
        if (have < 0) {
            a.short_[0] = pay.a[0];
            Log("[kit] host: spend #%u: his chiral crystals were not read (AddChiralCrystalCount checks %s): %d not debited", s.seq, g_chiral_ok ? "ok" : "OFF", pay.a[0]);
        } else {
            const L::Debit d = L::CrystalDebit(pay.a[0], have);
            if (d.take > 0 && !CallChiral(-d.take)) {
                ++g_faults;
                Log("[kit] host: spend #%u: the AddChiralCrystalCount call faulted: not debited", s.seq);
                a.short_[0] = pay.a[0];
            } else {
                after = Crystals();
                const std::int32_t took = after >= 0 && after <= have ? have - after : 0;
                a.paid[0] = took;
                a.short_[0] = pay.a[0] - took;
                if (took != d.take) Log("[kit] host: spend #%u: AddChiralCrystalCount(-%d) took %d (his %d -> %d)", s.seq, d.take, took, have, after);
            }
        }
    }
    // material / PCC pieces: the matching pieces his Sam carries, through the game's DeleteBaggage
    int deleted = 0;
    bool any_pieces = false;
    for (int r = 1; r < L::kRes; ++r) any_pieces = any_pieces || pay.a[r] > 0;
    L::Plan pl;
    if (any_pieces) {
        static cargostrip::HeldPiece held[96];
        static L::HostPiece his[96];
        int n = 0, total = 0, k = 0;
        if (cargostrip::ReadSamPieces(held, 96, &n, &total))
            for (int i = 0; i < n; ++i)
                // never his order cargo or a hazard (body bag, bomb): the game's own terminal would not take them as payment,
                // and losing one breaks his delivery. A spend that only such a piece matches is the logged shortfall.
                if (held[i].item_ok &&
                    !cargorules::HostOwned(cargorules::Classify(held[i].attr, held[i].kase, held[i].mission, held[i].contents)))
                    his[k++] = {held[i].idx, held[i].code, held[i].amount};
        pl = L::MatchPieces(pay.p, pay.n, his, k);
        g_pverify = PieceVerify{};
        for (int i = 0; i < pl.n; ++i) {
            const L::HostPiece& h = his[pl.take[i]];
            const char* why = nullptr;
            if (cargostrip::KitDelete(h.idx, h.code, &why)) {
                ++deleted;
                g_pverify.idx[g_pverify.n] = h.idx, g_pverify.code[g_pverify.n] = h.code, ++g_pverify.n;
                continue;
            }
            // not taken: that piece's worth is short
            for (int j = 0; j < pay.n; ++j)
                if (pay.p[j].code == h.code) {
                    const std::int32_t v = pay.p[j].res == L::kPcc ? 1 : static_cast<std::int32_t>(h.amount + 0.5f);
                    pl.paid[pay.p[j].res] -= v;
                    break;
                }
            Log("[kit] host: spend #%u: his piece %u (NameCode %u) not deleted: %s", s.seq, h.idx, h.code, why ? why : "?");
        }
        if (g_pverify.n) g_pverify.at = now + 2000.0, g_pverify.seq = s.seq;
        for (int r = 1; r < L::kRes; ++r) {
            a.paid[r] = pl.paid[r] > 0 ? pl.paid[r] : 0;
            a.short_[r] = pay.a[r] > a.paid[r] ? pay.a[r] - a.paid[r] : 0;
        }
    }
    a.result = L::Result::applied;
    a.crystals_after = after;
    g_applied.Add(a);
    L::AddTo(g_paid_tot, a.paid, a.short_);
    char spent[160], paid[160], sh[160], tot_paid[200], tot_sh[200];
    L::AmountsText(s.a, spent, sizeof(spent));
    L::AmountsText(a.paid, paid, sizeof(paid));
    L::AmountsText(a.short_, sh, sizeof(sh));
    L::AmountsText(g_paid_tot.paid, tot_paid, sizeof(tot_paid));
    L::AmountsText(g_paid_tot.short_, tot_sh, sizeof(tot_sh));
    Log("[kit] host paid for %s: spend #%u (%s%s): she spent %s; he paid %s (his chiral crystals %d -> %d; %d piece(s) deleted: %d exact, %d same "
        "NameCode, %d smaller); short %s; session total %u spend(s): paid %s, short %s",
        who, s.seq, L::KindName(s.kind), (s.flags & L::kFlagDev) ? ", a dev test spend" : "", spent, paid, have, after, deleted, pl.exact, pl.same_code,
        pl.partial, sh, g_paid_tot.spends, tot_paid, tot_sh);
    Answer(a, slot);
}

void HostTick(double now) {
    bool pverify_pending = false;  // round 19 (B1, K5): a deferred delete (a cargo screen up) is pending, not "still held"
    for (int i = 0; g_pverify.at > 0 && now >= g_pverify.at && i < g_pverify.n && !pverify_pending; ++i)
        pverify_pending = cargostrip::DeletePending(g_pverify.idx[i], g_pverify.code[i]);
    if (pverify_pending) g_pverify.at = now + 1000.0;
    if (g_pverify.at > 0 && now >= g_pverify.at) {
        static cargostrip::HeldPiece held[96];
        int n = 0, total = 0, still = 0;
        g_pverify.at = 0;
        if (cargostrip::ReadSamPieces(held, 96, &n, &total)) {
            for (int i = 0; i < g_pverify.n; ++i)
                for (int k = 0; k < n; ++k)
                    if (held[k].idx == g_pverify.idx[i] && held[k].code == g_pverify.code[i]) ++still;
            Log("[kit] host: spend #%u: %d of %d deleted piece(s) gone from his Sam%s", g_pverify.seq, g_pverify.n - still, g_pverify.n,
                still ? " (some STILL held: the game did not take the request)" : "");
        } else {
            Log("[kit] host: spend #%u: his pieces were not read for the check", g_pverify.seq);
        }
    }
    if (!g_hq.Size()) return;
    if (!coop::Active() || !coop::WorldReady(nullptr)) return;
    if (saveguard::ReadsOk() && saveguard::Busy()) return;  // never in the middle of a save: the next tick
    L::SpendQueue::Item it;
    g_hq.Take(&it);
    const L::Spend& s = it.s;
    if (const L::Ack* seen = g_applied.Find(s.nonce, s.seq)) {  // queued twice before the first was applied
        L::Ack a = *seen;
        a.result = L::Result::seen;
        a.crystals_after = Crystals();
        Answer(a, it.slot);
        return;
    }
    Apply(s, it.slot, now);
}

void OnSpend(const L::Spend& s, unsigned slot) {
    char who[64];
    PeerLabel(who, sizeof(who), slot);
    // Friendly visits (visit_rules.hpp Rule::ledger): the host never pays for a visitor, whatever her game sent; her spending
    // stays in her sandbox. Answered refused (nothing applied, nothing debited).
    if (visit::RulesOn()) {
        L::Ack a;
        a.nonce = s.nonce, a.seq = s.seq;
        a.result = L::Result::refused;
        if (s.kind == L::Kind::road) a.flags |= L::kAckRoad, a.paver = s.road.paver;
        a.crystals_after = Crystals();
        ++g_refused;
        char d[96];
        std::snprintf(d, sizeof(d), "spend #%u, %s, %d chiral crystal(s): not debited", s.seq, L::KindName(s.kind), s.a[0]);
        visit::Refused(visit::Rule::ledger, d);
        Answer(a, slot);
        return;
    }
    if (const L::Ack* seen = g_applied.Find(s.nonce, s.seq)) {
        L::Ack a = *seen;
        if (a.result == L::Result::applied) a.result = L::Result::seen;
        a.flags = static_cast<std::uint8_t>((a.flags & L::kAckRoad) | L::kFlagRetry);  // round 45: a road answer keeps its tail
        a.crystals_after = Crystals();
        ++g_resent_seen;
        Log("[kit] host: spend #%u from %s seen before (a resend): not debited again (his chiral crystals %d)", s.seq, who, a.crystals_after);
        Answer(a, slot);
        return;
    }
    // already waiting: answered when applied
    if (g_hq.Add(s, slot, link::Slots() > 1 ? L::SpendQueue::kPerGuest : L::SpendQueue::kAlone) == L::SpendQueue::Put::full)
        Log("[kit] host: %u spends wait for his world: spend #%u from %s waits for her resend", g_hq.Size(), s.seq, who);
}

void Drain() {
    std::uint8_t b[link::kLedgerMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopLedger(b, sizeof(b), n, gen)) {
        const int t = L::TypeOf(b, n);
        if (t == 1 && g_role == 1) {
            L::Spend s;
            if (L::DecodeSpend(b, n, &s)) OnSpend(s, link::RxSlot());
            else Log("[kit] host: a malformed spend record (%zu bytes): dropped", n);
        } else if (t == 2 && g_role == 2) {
            L::Ack a;
            if (L::DecodeAck(b, n, &a)) OnAck(a);
            else Log("[kit] guest: a malformed answer (%zu bytes): dropped", n);
        }
    }
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mode = L::ModeOf(cfg.resource_ledger);
    g_guest_kit = cfg.guest_kit;
    g_road_cfg = cfg.road_contrib;
    g_dev = cfg.dev_tools || automation::Enabled();
    g_nonce = RandomNonce();
    if (g_role == 0) return;
    // her redirect is checked again at each spend (automation::SavesRedirected); here the role, host_save and the switch
    const char* off = L::Gate(g_role, cfg.host_save, true, g_mode);
    g_on = off == nullptr;
    if (g_on)
        Log("[kit] resource ledger (%s): %s (resource_ledger=%d)", g_role == 1 ? "host" : "guest",
            g_role == 1 ? "the host pays for what the guest spends: each of her spends is debited once from his stock" : "what she spends is sent to the host, who pays for it",
            cfg.resource_ledger);
    else
        Log("[kit] resource ledger off (%s): %s", g_role == 1 ? "host" : "guest", off);
    if (g_on)
        Log("[kit] road contributions (%s): %s (road_contrib=%d)", g_role == 1 ? "host" : "guest",
            !g_road_cfg     ? "off: her auto-paver devotes stay in her sandbox"
            : g_role == 1   ? "her auto-paver devotes are applied to his paver (the game's own path) and paid by him, once per spend id"
                            : "her auto-paver devotes go to the host as requests (his paver gets them, he pays)",
            g_road_cfg ? 1 : 0);
}

bool Takes() noexcept { return g_on; }
bool TakesRoads() noexcept { return g_on && g_road_cfg; }

void OnCommit(bool repair, const std::int32_t* m, std::uintptr_t ret_va, bool dev, const L::RoadRef* road) noexcept {
    if (!g_on || g_role != 2 || !m || dev) return;  // a dev MATS moves no inventory: nothing spent
    if (ret_va != (repair ? kRepAddRepairRet : kTermAddOwnRet)) return;  // only the terminal's own commits
    Check();
    L::Spend s;
    s.kind = repair ? L::Kind::repair : L::Kind::contribution;
    // round 45 (G80 phase B): her devote at an auto-paver: a request the host applies to his paver and pays (road_contrib=1)
    if (road && !repair && g_road_cfg) s.kind = L::Kind::road, s.road = *road;
    std::int32_t mm[L::kMats] = {};
    if (!mem::Read(reinterpret_cast<std::uintptr_t>(m), mm, sizeof(mm))) return;
    for (int i = 0; i < L::kMats; ++i) s.a[i] = mm[i] > 0 && mm[i] <= L::kMaxAmount ? mm[i] : 0;
    if (!L::AnySpent(s.a)) return;
    char what[96] = "";
    if (g_read_ok) {
        const std::uintptr_t req = reinterpret_cast<std::uintptr_t>(m) - (repair ? kRepM : kTermM);
        if (mem::Q(req) != A(repair ? kRepVt : kTermVt)) {
            std::snprintf(what, sizeof(what), " (its request not recognised: amounts only)");
        } else if (!ReadPieces(req, repair, s) || !L::PiecesMatchAmounts(s.p, s.n, mm)) {
            s.n = 0;
            std::snprintf(what, sizeof(what), " (its pieces not read: amounts only)");
        }
    }
    if (s.kind == L::Kind::road) {
        const std::size_t k = std::strlen(what);
        std::snprintf(what + k, sizeof(what) - k, " (auto-paver id %u, road %d)", s.road.paver, s.road.road);
    }
    Push(s, what, -1);
}

bool PushRoadDev(const L::RoadRef& road, const std::int32_t (&m)[6], const L::Piece* p, int n, const char** why) noexcept {
    if (!g_on || g_role != 2) return *why = "the resource ledger is off here (a host_save=1 guest with resource_ledger=1 only)", false;
    if (!g_road_cfg) return *why = "road_contrib=0 here", false;
    L::Spend s;
    s.kind = L::Kind::road;
    s.flags = L::kFlagDev;
    s.road = road;
    for (int i = 0; i < L::kMats; ++i) s.a[i] = m[i] > 0 && m[i] <= L::kMaxAmount ? m[i] : 0;
    for (int i = 0; i < n && s.n < L::kMaxPieces; ++i) s.p[s.n++] = p[i];
    if (!L::AnySpent(s.a)) return *why = "nothing spent", false;
    char what[96];
    std::snprintf(what, sizeof(what), " (a dev devote, sandbox; auto-paver id %u, road %d)", road.paver, road.road);
    Push(s, what, -1);
    return true;
}

int SamMaterials(int res, L::Piece* out, int cap) noexcept {
    Check();
    if (!g_read_ok) return -1;
    static cargostrip::HeldPiece held[160];
    int n = 0, total = 0, k = 0;
    if (!cargostrip::ReadSamPieces(held, 160, &n, &total)) return -1;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    if (!mgr) return -1;
    for (int i = 0; i < n && k < cap; ++i) {
        const cargostrip::HeldPiece& h = held[i];
        if (!h.item_ok || cargorules::HostOwned(cargorules::Classify(h.attr, h.kase, h.mission, h.contents))) continue;
        if (h.idx >= kBagMax) continue;
        const std::uintptr_t slot = mgr + kBagArray + static_cast<std::uintptr_t>(h.idx) * kBagStride;
        const std::uintptr_t li = mem::Q(slot + kSlotItem);
        const std::uintptr_t mat = li ? mem::Q(li + kItemMat) : 0;
        if (!mat || !mem::DerivesFrom(mem::RttiOf(mat), "DSGameRawMaterialtListItem")) continue;
        std::uint16_t r = 0;
        float amount = 0;
        if (!mem::Rd(mat + kMatIndex, r) || r == 0 || r >= L::kMats || (res && r != res) || !mem::Rd(slot + kSlotAmount, amount) || !(amount > 0) ||
            amount > L::kMaxAmount)
            continue;
        out[k++] = {h.idx, h.code, static_cast<std::uint8_t>(r), amount};
    }
    for (int i = 1; i < k; ++i)  // the largest first
        for (int j = i; j > 0 && out[j].amount > out[j - 1].amount; --j) {
            const L::Piece t = out[j];
            out[j] = out[j - 1], out[j - 1] = t;
        }
    return k;
}

void OnLocalBuild(std::uint8_t /*type*/, bool dev) noexcept {
    if (!g_on || g_role != 2) return;
    (dev ? g_dev_builds : g_builds).fetch_add(1, std::memory_order_acq_rel);
}

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    Check();
    Drain();
    if (g_role == 2) GuestTick(now_ms);
    else HostTick(now_ms);
}

bool VisitProbe(char* msg, std::size_t cap) noexcept {
    // a modified visitor's spend: 1 chiral crystal, no pieces, sent straight to the link (her own ledger is off in a visit)
    L::Spend s;
    s.nonce = g_nonce ? g_nonce : 1u;
    s.seq = 0xF00000u | (++g_seq & 0xFFFFu);
    s.kind = L::Kind::contribution;
    s.a[0] = 1;
    const bool sent = SendSpend(s, false);
    Log("[visit] probe: a forged LDG1 spend #%u (1 chiral crystal) %s", s.seq, sent ? "sent to the host" : "NOT sent (no link)");
    return std::snprintf(msg, cap, "ledger probe %s", sent ? "sent" : "not sent"), sent;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    Check();
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        std::uint64_t rx = 0, drop = 0;
        link::LedgerCounts(&rx, &drop);
        const std::int32_t c = Crystals();
        char a[200], b[200];
        if (g_role == 1) {
            L::AmountsText(g_paid_tot.paid, a, sizeof(a));
            L::AmountsText(g_paid_tot.short_, b, sizeof(b));
            Log("[kit] ledger status (host%s): resource_ledger=%d (%s); the guest takes it %s; %u spend(s) paid: %s; short %s; %u resend(s) answered "
                "seen before; %u refused; %u fault(s); %u waiting; LDG1 received %llu, dropped %llu; his chiral crystals %d; road devotes applied %u, refused %u "
                "(road_contrib=%d, the guest sends them %s)",
                g_on ? "" : ", off", static_cast<int>(g_mode), L::ModeName(g_mode), scene::PeerTakesLedger() ? "yes" : "no", g_paid_tot.spends, a, b,
                g_resent_seen, g_refused, g_faults, g_hq.Size(), static_cast<unsigned long long>(rx), static_cast<unsigned long long>(drop), c, g_road_applied,
                g_road_refused, g_road_cfg ? 1 : 0, scene::PeerTakesRoads() ? "yes" : "no");
            return std::snprintf(msg, cap, "resource_ledger: host paid %u spend(s); crystals %d", g_paid_tot.spends, c), true;
        }
        unsigned open = 0;
        for (const L::PendingSpend& p : g_pend) open += p.used && !p.acked;
        L::AmountsText(g_sent_tot.paid, a, sizeof(a));
        L::AmountsText(g_ans_tot.paid, b, sizeof(b));
        Log("[kit] ledger status (%s): resource_ledger=%d (%s); the host takes it %s; %u spend(s) sent: %s; answered %u: the host paid %s; %u open, %u "
            "resend(s), %u answered seen before, %u not paid; LDG1 received %llu, dropped %llu; her chiral crystals %d (the host's after spend #%u: %d); road "
            "devotes applied %u, refused %u, unsent %u (road_contrib=%d, the host takes them %s)",
            g_role == 2 ? (g_on ? "guest" : "guest, off") : "solo", static_cast<int>(g_mode), L::ModeName(g_mode), scene::PeerTakesLedger() ? "yes" : "no",
            g_sent_tot.spends, a, g_ans_tot.spends, b, open, g_resends, g_seen_answers, g_not_paid, static_cast<unsigned long long>(rx),
            static_cast<unsigned long long>(drop), c, g_his_after_seq, g_his_after, g_road_applied, g_road_refused, g_road_unsent, g_road_cfg ? 1 : 0,
            scene::PeerTakesRoads() ? "yes" : "no");
        return std::snprintf(msg, cap, "resource_ledger: sent %u, answered %u; crystals %d", g_sent_tot.spends, g_ans_tot.spends, c), true;
    }
    if (op == 3) {
        // round 45 (G80 phase B): the material pieces Sam carries (read only, any role): per resource the count and the sum
        L::Piece p[64];
        const int n = SamMaterials(0, p, 64);
        if (n < 0) return std::snprintf(msg, cap, "resource_ledger 3: Sam's pieces were not read (no world, or the byte checks)"), false;
        int cnt[L::kMats] = {};
        double sum[L::kMats] = {};
        for (int i = 0; i < n; ++i) ++cnt[p[i].res], sum[p[i].res] += p[i].amount;
        char line[300];
        std::size_t w = 0;
        line[0] = 0;
        for (int r = 1; r < L::kMats; ++r) {
            const int k = std::snprintf(line + w, sizeof(line) - w, "%s%s %d piece(s) %.0f", w ? ", " : "", L::ResName(r), cnt[r], sum[r]);
            if (k < 0 || static_cast<std::size_t>(k) >= sizeof(line) - w) break;
            w += static_cast<std::size_t>(k);
        }
        Log("[kit] material pieces on Sam (%s): %s (%d in all, order cargo and hazards left out)", g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo", line, n);
        for (int i = 0; i < n && i < 16; ++i)
            Log("[kit]   piece %u: NameCode %u, %s %.0f", p[i].idx, p[i].code, L::ResName(p[i].res), static_cast<double>(p[i].amount));
        return std::snprintf(msg, cap, "resource_ledger 3: %d material piece(s) on Sam", n), true;
    }
    if (op != 1 && op != 2)
        return std::snprintf(msg, cap, "resource_ledger: 0 status; 1 resend the newest answered spend; 2 <n> a test spend of n crystals (guest); 3 the material pieces on Sam"),
               false;
    if (!g_on || g_role != 2) return std::snprintf(msg, cap, "resource_ledger %d: a host_save=1 guest with resource_ledger=1 only", op), false;
    if (!g_dev) return std::snprintf(msg, cap, "resource_ledger %d: dev_tools=1 or a hidden run only", op), false;
    if (!automation::SavesRedirected()) return std::snprintf(msg, cap, "resource_ledger %d: her saves are not redirected", op), false;
    if (!coop::Active() || !coop::WorldReady(nullptr)) return std::snprintf(msg, cap, "resource_ledger %d: not in the host's world", op), false;
    if (op == 1) {
        if (!g_have_last_acked) return std::snprintf(msg, cap, "resource_ledger 1: no answered spend yet"), false;
        if (!scene::PeerTakesLedger()) return std::snprintf(msg, cap, "resource_ledger 1: the host does not take the ledger"), false;
        if (!SendSpend(g_last_acked, true)) return std::snprintf(msg, cap, "resource_ledger 1: not sent (no link)"), false;
        Log("[kit] guest: spend #%u resent (debug action): the host must answer seen before, never a second debit", g_last_acked.seq);
        return std::snprintf(msg, cap, "resource_ledger: spend #%u resent", g_last_acked.seq), true;
    }
    const int n = static_cast<int>(v[1]);
    if (n < 1 || n > 9999) return std::snprintf(msg, cap, "resource_ledger 2 <n>: n 1..9999"), false;
    if (!g_chiral_ok) return std::snprintf(msg, cap, "resource_ledger 2: AddChiralCrystalCount's byte checks failed"), false;
    const std::int32_t before = Crystals();
    if (before < n) return std::snprintf(msg, cap, "resource_ledger 2: she has %d chiral crystals", before), false;
    if (!CallChiral(-n)) return std::snprintf(msg, cap, "resource_ledger 2: the call faulted"), false;
    const std::int32_t after = Crystals();
    Inbox in;
    in.s.kind = L::Kind::test;
    in.s.flags = L::kFlagDev;
    in.s.a[0] = before - after;
    std::snprintf(in.what, sizeof(in.what), " (debug action, sandbox)");
    in.crystals_before = before;
    Enqueue(in);
    return std::snprintf(msg, cap, "resource_ledger: test spend #%u of %d crystals (%d -> %d)", g_seq, before - after, before, after), true;
}

}  // namespace st::ledger
