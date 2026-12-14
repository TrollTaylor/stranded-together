// The mod's notices through the game's own info log. See native_ui.hpp.
#include "native_ui.hpp"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "config.hpp"
#include "dev_tools.hpp"
#include "loc_rules.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::nativeui {
namespace {
namespace mem = partner::mem;
namespace nr = rules;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

constexpr std::uintptr_t kInfoLogPost = 0x1430929F0;  // void (mgr, u32 item hash, FmtArg* a0, a1, a2, a3)
constexpr std::uintptr_t kInfoLogMgr = 0x14307A4F0;   // returns *(UISystem getter() + 0x48): checked for the +0x48 only
constexpr std::uintptr_t kUiGetter = 0x1430125A0;     // UISystem getter: reads the global below (raises a fatal error when null)
constexpr std::uintptr_t kUiGlobalLoad = 0x1430125B9; // its "mov rax, [rip + rel32]" of the global
constexpr std::uintptr_t kUiGlobal = 0x147C00128;     // the UISystem singleton
constexpr std::uintptr_t kRingPush = 0x143084D10;     // the ring push (mgr + 0x28): its count at +0xFA0 (mgr + 0xFC8)
constexpr std::uintptr_t kStrFromUtf16 = 0x14191CA20; // WString* (WString* out, const u16* text): *out = 0, then built
constexpr std::uintptr_t kStrEmpty = 0x14191CAA0;     // WString* (WString* out): the shared empty string, its count + 1
constexpr std::uintptr_t kStrRelease = 0x14191CAD0;   // void (WString*): count - 1, freed at 0
constexpr std::uintptr_t kStrAssign = 0x14191CAF0;    // WString* (WString* dst, const WString* src): the copy the game makes
constexpr std::uintptr_t kGameCaller = 0x142DDF05A;   // the game's own "{0}" post: a0 type 6, assign, hash 0x3F549218
constexpr std::uintptr_t kUiMgr = 0x48;               // UISystem + 0x48: the info log manager
constexpr std::uintptr_t kTable = 0x20;               // mgr + 0x20: the info-log table resource
constexpr std::uintptr_t kTableCount = 0x20, kTableItems = 0x28;  // its {i32 n} and item**
constexpr std::uintptr_t kItemHash = 0x20, kItemText = 0x28;      // an item's hash and localized text

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    // the post: its prologue, then mgr + 0x20 (the table), table + 0x28 (items) and + 0x20 (count), the hash compare's register
    {kInfoLogPost, "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E9 48 81 EC D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 "
                   "48 89 45 0F 48 8B 45 7F 4D 8B F8 4C 8B 6D 77 4C 8B F1 48 89 45 97 4D 8B E1 48 8B 41 20 8B DA 4C 8B 40 28 48 63 40 20",
     "info log post 0x1430929F0"},
    {kInfoLogMgr, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 40 48 48 83 C4 28 C3", "info log manager getter 0x14307A4F0 (UISystem + 0x48)"},
    {kUiGetter, "48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B",
     "UISystem getter 0x1430125A0"},
    {kRingPush, "44 88 4C 24 20 44 89 44 24 18 48 89 54 24 10 53 55 56 41 54 41 55 41 56 41 57 48 83 EC 30 44 8B B9 A0 0F 00 00",
     "info log ring push 0x143084D10 (count at +0xFA0)"},
    {kStrFromUtf16, "40 53 48 83 EC 20 45 33 C0 48 8B D9 4C 89 01 66 44 39 02 74 18", "WString from UTF-16 0x14191CA20"},
    {kStrEmpty, "B8 01 00 00 00 F0 0F C1 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8B C1 48 89 11 C3", "WString empty 0x14191CAA0"},
    {kStrRelease, "48 8B 09 B8 FF FF FF FF F0 0F C1 01 83 F8 01 0F 84 ?? ?? ?? ?? C3", "WString release 0x14191CAD0"},
    {kStrAssign, "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 8B FA", "WString assign 0x14191CAF0"},
    // the game's own "{0}" post (0x142DDF05A..0x142DDF070): a0's type 6, the assign, then mov edx, 0x3F549218
    {kGameCaller, "C6 45 B7 06 48 8D 4D BF E8 ?? ?? ?? ?? 48 8D 45 C7 BA 18 92 54 3F", "the game's \"{0}\" info log caller 0x142DDF05A"},
};
// The two spans of 0x1430929F0 that hold the manager's lock (mgr + 0xFD0), from its acquire's return to its release call: the
// item-not-found path 0x143092AEB..0x143092B41 and the found path 0x143092BB4..0x143092CF4 (Ghidra 2026-12-04). A fault is
// ours to unlock only when the post's own frame was inside one of them. Checked apart: a mismatch only means never unlocking.
constexpr std::uintptr_t kPostEnd = 0x143092D00;
constexpr std::uintptr_t kSpanA0 = 0x143092AEB, kSpanA1 = 0x143092B41, kSpanB0 = 0x143092BB4, kSpanB1 = 0x143092CF4;
constexpr Site kLockSites[] = {
    {0x143092AE5, "FF 15 ?? ?? ?? ?? 84 C0 75 09 48 8B CF FF 15", "lock acquire (item not found) 0x143092AE5"},
    {0x143092B3E, "48 8B CF FF 15", "lock release (item not found) 0x143092B41"},
    {0x143092BAE, "FF 15 ?? ?? ?? ?? 84 C0 75 09 48 8B CE FF 15", "lock acquire (item found) 0x143092BAE"},
    {0x143092CF1, "48 8B CE FF 15", "lock release (item found) 0x143092CF4"},
};
// clang-format on
bool g_spans_ok = false;

// The game's format argument (0x18 bytes).
struct FmtArg {
    std::uint64_t num;
    std::uint8_t type;
    std::uint8_t pad[7];
    void* str;  // WString
};
static_assert(sizeof(FmtArg) == nr::kFmtArgSize, "FmtArg is 0x18 bytes");
static_assert(offsetof(FmtArg, type) == nr::kFmtArgType && offsetof(FmtArg, str) == nr::kFmtArgStr, "FmtArg layout");

using FnPost = void (*)(std::uintptr_t mgr, std::uint32_t hash, FmtArg*, FmtArg*, FmtArg*, FmtArg*);
using FnFrom16 = void** (*)(void** out, const char16_t* text);
using FnEmpty = void** (*)(void** out);
using FnRelease = void (*)(void** s);
using FnAssign = void** (*)(void** dst, void* const* src);

std::atomic<bool> g_on{false};
bool g_dev = false;

// Round 48 (M14 G124): the game's written language (loc_rules.hpp): GetWrittenLanguage 0x1435882E0 = [0x14577D3F0] -> vtable +0xB0,
// which is 0x141A12F50 "mov eax, [rcx+0xB0]; ret" on the text-language manager (vtable 0x143BA6488); read, never called.
constexpr std::uintptr_t kLangGetter = 0x1435882E0, kLangGlobal = 0x14577D3F0, kLangVtable = 0x143BA6488, kLangImpl = 0x141A12F50;
constexpr std::uintptr_t kLangField = 0xB0;
bool g_lang_ok = false;
int g_lang_forced = -1;   // session.ini notice_language (-1 auto)
int g_lang_game = -1;     // the game's, as last read (-1 unknown)
int g_lang_used = loc::kEnglish;
double g_lang_next_ms = 0;
FnPost g_post = nullptr;
FnFrom16 g_from16 = nullptr;
FnEmpty g_empty = nullptr;
FnRelease g_release = nullptr;
FnAssign g_assign = nullptr;

std::atomic<std::uint32_t> g_queued{0}, g_posted{0}, g_dups{0}, g_stale{0}, g_refused{0}, g_faults{0};

// The queue (any thread pushes, the game thread drains).
struct Entry {
    std::uint32_t hash = 0;
    double at = 0;
    char text[256] = {};
};
constexpr unsigned kQueue = 16;
SRWLOCK g_q_lock = SRWLOCK_INIT;
Entry g_q[kQueue];
unsigned g_q_head = 0, g_q_n = 0, g_q_full = 0;

// Game thread only.
nr::Limiter g_lim;
const nr::Limits kLimits{};
double g_dup_log_at = -1e300;
std::uint32_t g_dup_unlogged = 0;
unsigned g_test_n = 0;
double g_held_at = -1;  // the queued line the "held" line was logged for
double g_busy_at = -1;  // the queued line the "busy" (the manager's lock held) line was logged for

double NowMs() noexcept { return static_cast<double>(GetTickCount64()); }

bool Enqueue(std::uint32_t hash, const char* utf8) noexcept {
    if (!g_on.load()) return false;
    if (!utf8 || !*utf8) return false;
    bool ok = false;
    AcquireSRWLockExclusive(&g_q_lock);
    if (g_q_n < kQueue) {
        Entry& e = g_q[(g_q_head + g_q_n) % kQueue];
        e.hash = hash;
        e.at = NowMs();
        std::strncpy(e.text, utf8, sizeof(e.text) - 1);
        e.text[sizeof(e.text) - 1] = 0;
        ++g_q_n;
        ok = true;
    } else {
        ++g_q_full;
    }
    ReleaseSRWLockExclusive(&g_q_lock);
    if (ok) g_queued.fetch_add(1);
    return ok;
}

// ---- the game's side (game thread)

struct Mgr {
    std::uintptr_t ui = 0, mgr = 0, table = 0, items = 0;
    std::int32_t n = 0;
    std::uint32_t count = 0;  // the ring's total count
    std::uint32_t supp = 0;   // the HUD's suppression mask (mgr + 0xFD8)
    std::uint8_t reason = 0;  // its first reason (mgr + 0xFE0)
};

// The manager and its table, read only. false + why when anything is not readable yet (title, loading).
bool ReadMgr(Mgr* m, const char** why) noexcept {
    *m = Mgr{};
    m->ui = mem::Q(A(kUiGlobal));
    if (!m->ui) return *why = "no UISystem yet", false;
    m->mgr = mem::Q(m->ui + kUiMgr);
    if (!m->mgr) return *why = "no info log manager (UISystem + 0x48)", false;
    if (!mem::Rd(m->mgr + nr::kRingCount, m->count)) return *why = "the ring count is not readable", false;
    std::uint64_t lock = 0;
    if (!mem::Rd(m->mgr + nr::kLock, lock)) return *why = "the manager's lock is not readable", false;
    mem::Rd(m->mgr + nr::kSuppressMask, m->supp);
    mem::Rd(m->mgr + nr::kSuppressReason, m->reason);
    m->table = mem::Q(m->mgr + kTable);
    if (!m->table) return *why = "no info log table (mgr + 0x20)", false;
    m->items = mem::Q(m->table + kTableItems);
    if (!mem::Rd(m->table + kTableCount, m->n) || !m->items || m->n <= 0 || m->n > 8192) return *why = "the info log table is not readable", false;
    return true;
}

// The table's item for this hash (its localized text set), or 0.
std::uintptr_t FindTableItem(const Mgr& m, std::uint32_t hash) noexcept {
    for (std::int32_t i = 0; i < m.n; ++i) {
        const std::uintptr_t it = mem::Q(m.items + 8ull * static_cast<std::uintptr_t>(i));
        std::uint32_t h = 0;
        if (!it || !mem::Rd(it + kItemHash, h) || h != hash) continue;
        return mem::Q(it + kItemText) ? it : 0;
    }
    return 0;
}

// The game's call, mirrored from its own caller 0x142DDF06B, in three guarded stages. 0 ok, 1 faulted in the string setup or
// release (the lock is not involved), 2 faulted inside the post with its own frame in a locked span (the lock is ours and
// held), 3 faulted inside the post outside the spans or its frame was not found (never touch the lock).
struct PostFault {
    std::uintptr_t rip = 0;  // the post's own frame address at the fault (0: not found)
    bool in_span = false;
};
// The exception filter: unwind a copy of the faulting context (the stack is intact while a filter runs) up to the post's frame.
int PostFilter(EXCEPTION_POINTERS* ep, PostFault* f) noexcept {
    f->rip = 0;
    f->in_span = false;
    if (!ep || !ep->ContextRecord) return EXCEPTION_EXECUTE_HANDLER;
    CONTEXT ctx = *ep->ContextRecord;
    const std::uintptr_t lo = A(kInfoLogPost), hi = A(kPostEnd);
    for (int depth = 0; depth < 32; ++depth) {
        const std::uintptr_t rip = static_cast<std::uintptr_t>(ctx.Rip);
        if (rip >= lo && rip < hi) {
            f->rip = rip;
            f->in_span = g_spans_ok && ((rip >= A(kSpanA0) && rip <= A(kSpanA1)) || (rip >= A(kSpanB0) && rip <= A(kSpanB1)));
            break;
        }
        DWORD64 base = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
        if (!fn) break;  // a leaf or unknown code: stop, never guess
        void* handler_data = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fn, &ctx, &handler_data, &establisher, nullptr);
        if (!ctx.Rip) break;
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
__declspec(noinline) int CallPost(std::uintptr_t mgr, std::uint32_t hash, const char16_t* text, PostFault* f) noexcept {
    void* src = nullptr;
    FmtArg a[4];
    std::memset(a, 0, sizeof(a));
    __try {
        g_from16(&src, text);
        for (FmtArg& x : a) g_empty(&x.str);
        a[0].type = nr::kArgString;
        g_assign(&a[0].str, &src);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
    __try {
        g_post(mgr, hash, &a[0], &a[1], &a[2], &a[3]);
    } __except (PostFilter(GetExceptionInformation(), f)) {
        return f->in_span ? 2 : 3;
    }
    __try {
        for (FmtArg& x : a) g_release(&x.str);
        g_release(&src);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
    return 0;
}

// The manager's lock word (mgr + 0xFD0). 0x1430929F0 takes it exclusive (Ghidra 2026-12-04: TryAcquireSRWLockExclusive, else
// AcquireSRWLockExclusive, on mgr + 0xFD0 in both its paths) before it reads the item, formats the text and pushes, and releases
// it only on its normal return: a fault inside, caught by CallPost's __except, would leave it held and the game's next info-log
// post (312 callers) would block forever. false when not readable.
bool LockWord(std::uintptr_t mgr, std::uint64_t* w) noexcept {
    *w = 0;
    return mem::Rd(mgr + nr::kLock, *w);
}

// After a fault inside the post whose own frame was in a locked span (PostFilter): this thread took the lock and never released
// it, so release it. 1 released, 0 the word was already free (nothing done), 3 not readable / the release faulted.
__declspec(noinline) int ReleaseStuckLock(std::uintptr_t mgr) noexcept {
    std::uint64_t w = 0;
    if (!LockWord(mgr, &w)) return 3;
    if (!w) return 0;
    __try {
        ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(mgr + nr::kLock));
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

// A ring entry's hash, flags and text (read only, for the log lines). count = the total count up to and with this entry.
void ReadSlot(std::uintptr_t mgr, std::uint32_t count, std::uint32_t* hash, char* text, std::size_t cap, std::uint32_t* flags = nullptr) noexcept {
    *hash = 0;
    if (cap) text[0] = 0;
    const std::uintptr_t slot = mgr + nr::kRingBase + nr::RingSlot(count) * nr::kRingEntrySize;
    mem::Rd(slot + nr::kRingEntryHash, *hash);
    if (flags) {
        *flags = 0;
        mem::Rd(slot + nr::kRingEntryFlags, *flags);
    }
    const std::uintptr_t ws = mem::Q(slot);
    std::int32_t len = 0;
    if (!ws || !mem::Rd(ws + 8, len) || len <= 0) return;
    char16_t buf[160] = {};
    const std::size_t units = static_cast<std::size_t>(len) < 159 ? static_cast<std::size_t>(len) : 159;
    if (!mem::Read(ws + 0x10, buf, units * sizeof(char16_t))) return;
    nr::ToAsciiLog(buf, units, text, cap);
}

void TurnOff(const char* why) noexcept {
    if (!g_on.exchange(false)) return;
    Log("[nativeui] notices OFF: %s (the info log is not used again this session)", why);
}

// One line to the game's info log. true: posted (or dropped for good); false: not now (the manager not ready, or the HUD's
// suppression hides this item now), keep it queued until it goes stale.
bool PostNow(const Entry& e) noexcept {
    const nr::Item* item = nr::FindItem(e.hash);
    if (!item) {
        g_refused.fetch_add(1);
        Log("[nativeui] refused: item 0x%08X is not one the mod posts", e.hash);
        return true;
    }
    char16_t text[nr::kMaxUnits + 1] = {};
    if (!nr::ToUtf16(e.text, text, sizeof(text) / sizeof(text[0]))) {
        g_refused.fetch_add(1);
        Log("[nativeui] refused: nothing to show in \"%s\"", e.text);
        return true;
    }
    Mgr m;
    const char* why = "";
    if (!ReadMgr(&m, &why)) return false;
    const std::uintptr_t table_item = FindTableItem(m, e.hash);
    if (!table_item) {
        g_refused.fetch_add(1);
        Log("[nativeui] refused: item 0x%08X (%s) is not in the game's info log table (%d items)", e.hash, item->name, m.n);
        return true;
    }
    std::uint8_t show[16] = {};
    const std::uint32_t mask = mem::Read(table_item + nr::kItemShowBytes, show, sizeof(show)) ? nr::ShowMaskOf(show) : 1u;
    if (!nr::MayShowNow(mask, m.reason)) {
        if (g_held_at != e.at) {
            g_held_at = e.at;
            Log("[nativeui] held: the HUD's suppression 0x%X (reason %u) hides item 0x%08X (show mask 0x%X): \"%s\" waits in the queue", m.supp,
                static_cast<unsigned>(m.reason), e.hash, mask, e.text);
        }
        return false;
    }
    // The manager's lock must be free: the game thread is the only poster, so a held word is another thread's moment (try
    // again next tick) and a free one before the call lets a fault inside be told apart (ReleaseStuckLock).
    std::uint64_t lock = 0;
    if (!LockWord(m.mgr, &lock)) return false;
    if (lock) {
        if (g_busy_at != e.at) {
            g_busy_at = e.at;
            Log("[nativeui] busy: the info log manager's lock (mgr + 0xFD0) is held (0x%llX): \"%s\" waits in the queue",
                static_cast<unsigned long long>(lock), e.text);
        }
        return false;
    }
    const std::uint32_t before = m.count;
    PostFault pf;
    if (const int fr = CallPost(m.mgr, e.hash, text, &pf)) {
        g_faults.fetch_add(1);
        const int r = fr == 2 ? ReleaseStuckLock(m.mgr) : -1;
        Log("[nativeui] the game's info log call faulted (%s, frame 0x%llX): the manager's lock (mgr + 0xFD0) %s",
            fr == 1   ? "in the string setup or release"
            : fr == 2 ? "inside the post, in a locked span"
                      : "inside the post, outside the locked spans",
            static_cast<unsigned long long>(pf.rip ? pf.rip - A(kInfoLogPost) + kInfoLogPost : 0),
            fr != 2  ? "is not ours: left alone"
            : r == 1 ? "was left held by this thread: released (ReleaseSRWLockExclusive), so the game's own posts go on"
            : r == 0 ? "was already free"
                     : "could not be read or released (the game's next info log post may block)");
        TurnOff("the game's info log call faulted");
        return true;
    }
    std::uint32_t after = 0;
    mem::Rd(m.mgr + nr::kRingCount, after);
    std::uint32_t slot_hash = 0;
    char shown[160] = {};
    ReadSlot(m.mgr, after, &slot_hash, shown, sizeof(shown));
    g_posted.fetch_add(1);
    Log("[nativeui] post: %s 0x%08X \"%s\": ring count %u -> %u, newest slot %u item 0x%08X \"%s\"; the HUD's suppression 0x%X (reason %u)",
        item->name, e.hash, e.text, before, after, nr::RingSlot(after), slot_hash, shown, m.supp, static_cast<unsigned>(m.reason));
    return true;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_dev = cfg.dev_tools || automation::Enabled();
    {
        // round 48 (M14 G124): the language read's byte checks (independent of native_notices: the notices' words follow it)
        g_lang_forced = cfg.notice_language;
        const char* why = nullptr;
        if (!mem::CodeMatches(A(kLangGetter), "48 8B 0D ?? ?? ?? ?? 48 8B 01 48 FF A0 B0 00 00 00")) why = "GetWrittenLanguage 0x1435882E0";
        else if (mem::RipTarget(A(kLangGetter), 3, 7) != A(kLangGlobal)) why = "GetWrittenLanguage's global (not 0x14577D3F0)";
        else if (!mem::CodeMatches(A(kLangImpl), "8B 81 B0 00 00 00 C3")) why = "the language getter 0x141A12F50";
        else {
            std::uintptr_t slot = 0;
            if (!mem::Rd(A(kLangVtable) + 0xB0, slot) || slot != A(kLangImpl)) why = "the language manager's vtable slot +0xB0";
        }
        g_lang_ok = !why;
        if (why) Log("[nativeui] the game's language is not read (%s does not match): notices in English%s", why,
                     g_lang_forced > 0 ? " unless notice_language says otherwise" : "");
        if (g_lang_forced > 0) {
            loc::SetLang(g_lang_forced);
            g_lang_used = g_lang_forced;
            Log("[nativeui] notice_language=%s: the notices use %s", g_lang_forced == loc::kJapanese ? "ja" : "en", loc::LangName(g_lang_forced));
        }
    }
    if (!cfg.native_notices) {
        Log("[nativeui] notices off (native_notices=0): nothing goes to the game's info log");
        return;
    }
    for (const Site& s : kSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        Log("[nativeui] notices OFF: %s byte check failed", s.name);
        return;
    }
    g_spans_ok = true;
    for (const Site& s : kLockSites) {
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        g_spans_ok = false;
        Log("[nativeui] %s byte check failed: a fault inside the post never unlocks (notices stay on)", s.name);
        break;
    }
    const std::uintptr_t global = mem::RipTarget(A(kUiGlobalLoad), 3, 7);
    if (global != A(kUiGlobal)) {
        Log("[nativeui] notices OFF: the UISystem getter reads 0x%llX, not the global 0x%llX", static_cast<unsigned long long>(global),
            static_cast<unsigned long long>(A(kUiGlobal)));
        return;
    }
    g_post = reinterpret_cast<FnPost>(A(kInfoLogPost));
    g_from16 = reinterpret_cast<FnFrom16>(A(kStrFromUtf16));
    g_empty = reinterpret_cast<FnEmpty>(A(kStrEmpty));
    g_release = reinterpret_cast<FnRelease>(A(kStrRelease));
    g_assign = reinterpret_cast<FnAssign>(A(kStrAssign));
    g_on.store(true);
    Log("[nativeui] notices on (native_notices=1): %u byte checks ok; the game's info log 0x%llX, item 0x%08X \"{0}\" for text, "
        "%zu localized items; the same line not within %.0f s, at most %d lines in %.0f s",
        static_cast<unsigned>(sizeof(kSites) / sizeof(kSites[0])), static_cast<unsigned long long>(kInfoLogPost), nr::kItemText,
        nr::kItemCount - 1, kLimits.dedup_ms / 1000.0, kLimits.burst, kLimits.window_ms / 1000.0);
}

bool Enabled() noexcept { return g_on.load(); }

int GameLanguage() noexcept { return g_lang_game; }

bool Post(const char* utf8) noexcept { return Enqueue(nr::kItemText, utf8); }

// Round 50 (r14): the shared per-source limit (native_ui_rules.hpp SourceLimiter) in front of the queue.
SRWLOCK g_src_lock = SRWLOCK_INIT;
nr::SourceLimiter g_src;
std::atomic<std::uint32_t> g_src_limited{0};
PostVerdict PostFrom(const char* source, const char* utf8) noexcept {
    if (!g_on.load() || !utf8 || !*utf8) return PostVerdict::off;
    AcquireSRWLockExclusive(&g_src_lock);
    const bool allow = g_src.Allow(source, NowMs());
    ReleaseSRWLockExclusive(&g_src_lock);
    if (!allow) {
        g_src_limited.fetch_add(1);
        return PostVerdict::limited;
    }
    return Enqueue(nr::kItemText, utf8) ? PostVerdict::queued : PostVerdict::full;
}
const char* PostVerdictText(PostVerdict v) noexcept {
    switch (v) {
        case PostVerdict::queued: return "queued";
        case PostVerdict::limited: return "not posted: this source posted a line within 10 s";
        case PostVerdict::full: return "not queued: the queue is full";
        case PostVerdict::off: return "log only: the native notices are off";
    }
    return "?";
}

bool PostLocalized(std::uint32_t item_hash, const char* arg_utf8) noexcept {
    if (!nr::FindItem(item_hash)) {
        g_refused.fetch_add(1);
        return false;
    }
    return Enqueue(item_hash, arg_utf8);
}

// Round 48 (M14 G124): every 2 s, the game's written language; the notices follow it (loc::SetLang) unless forced.
static void LanguageTick(double now) noexcept {
    if (!g_lang_ok || now < g_lang_next_ms) return;
    g_lang_next_ms = now + 2000;
    const std::uintptr_t mgr = partner::mem::Q(A(kLangGlobal));
    std::uintptr_t vt = 0;
    std::uint32_t v = 0;
    if (!mgr || !mem::Rd(mgr, vt) || vt != A(kLangVtable) || !mem::Rd(mgr + kLangField, v) || v >= static_cast<std::uint32_t>(loc::kLangCount)) return;
    const int lang = static_cast<int>(v);
    if (lang == g_lang_game) return;
    g_lang_game = lang;
    const int used = g_lang_forced > 0 ? g_lang_forced : lang;
    g_lang_used = used;
    loc::SetLang(used);
    Log("[nativeui] the game's written language: %s (%d); the mod's notices use %s%s", loc::LangName(lang), lang,
        loc::LangName(loc::CurrentLang()), g_lang_forced > 0 ? " (notice_language)" : loc::CurrentLang() != lang ? " (no table for it yet)" : "");
}

void Tick(double) noexcept {
    const double now = NowMs();
    LanguageTick(now);
    if (!g_on.load()) return;
    // at most one post a tick; duplicates and stale lines are dropped on the way
    for (int guard = 0; guard < static_cast<int>(kQueue); ++guard) {
        Entry e;
        unsigned full = 0;
        AcquireSRWLockExclusive(&g_q_lock);
        const bool have = g_q_n > 0;
        if (have) e = g_q[g_q_head];
        full = g_q_full;
        g_q_full = 0;
        ReleaseSRWLockExclusive(&g_q_lock);
        if (full) Log("[nativeui] %u line(s) not queued (the queue of %u was full)", full, kQueue);
        if (!have) return;
        bool pop = true;
        bool posted = false;
        if (nr::Stale(e.at, now, kLimits)) {
            g_stale.fetch_add(1);
            Log("[nativeui] dropped (queued %.1f s ago, not shown): \"%s\"", (now - e.at) / 1000.0, e.text);
        } else {
            const std::uint64_t key = nr::KeyOf(e.hash, e.text);
            const nr::Verdict v = g_lim.Check(key, now, kLimits);
            if (v == nr::Verdict::duplicate) {
                g_dups.fetch_add(1);
                if (now - g_dup_log_at > 2000) {
                    Log("[nativeui] dropped (the same line within %.0f s): \"%s\"%s", kLimits.dedup_ms / 1000.0, e.text,
                        g_dup_unlogged ? " (and earlier ones not listed)" : "");
                    g_dup_log_at = now;
                    g_dup_unlogged = 0;
                } else {
                    ++g_dup_unlogged;
                }
            } else if (v == nr::Verdict::wait) {
                return;  // its turn comes in a later tick
            } else {
                pop = PostNow(e);
                if (pop) {
                    g_lim.Note(key, now);
                    posted = true;
                }
            }
        }
        if (!pop) return;  // the manager is not ready: keep it (until it goes stale)
        AcquireSRWLockExclusive(&g_q_lock);
        if (g_q_n > 0) {
            g_q_head = (g_q_head + 1) % kQueue;
            --g_q_n;
        }
        ReleaseSRWLockExclusive(&g_q_lock);
        if (posted || !g_on.load()) return;
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Mgr m;
        const char* why = "";
        const bool ok = g_on.load() && ReadMgr(&m, &why);
        const Stats s = GetStats();
        if (!g_on.load()) why = "the notices are off (see the [nativeui] lines at start)";
        const bool text_item = ok && FindTableItem(m, nr::kItemText) != 0;
        int found = 0;
        for (const nr::Item& it : nr::kItems)
            if (ok && FindTableItem(m, it.hash)) ++found;
        Log("[nativeui] status: %s; manager 0x%llX, table %d items, \"{0}\" item %s, %d/%zu of the mod's items found, ring count %u; "
            "queued %u, posted %u, duplicates %u, stale %u, refused %u, faults %u",
            ok ? "ready" : why, static_cast<unsigned long long>(m.mgr), m.n, text_item ? "found" : "NOT found", found, nr::kItemCount, m.count,
            s.queued, s.posted, s.duplicates, s.stale, s.refused, s.faults);
        if (ok) {
            Log("[nativeui] status: the HUD's suppression 0x%X (reason %u); the newest entries (flags: 1 in use, 2 handed to the HUD, 4 done):",
                m.supp, static_cast<unsigned>(m.reason));
            for (std::uint32_t k = 0; k < 6 && k < m.count && k < nr::kRingEntries; ++k) {
                std::uint32_t h = 0, fl = 0;
                char t[160] = {};
                ReadSlot(m.mgr, m.count - k, &h, t, sizeof(t), &fl);
                std::uint32_t mask = 0;
                mem::Rd(m.mgr + nr::kRingBase + nr::RingSlot(m.count - k) * nr::kRingEntrySize + nr::kRingEntryShowMask, mask);
                Log("[nativeui]   #%u slot %u item 0x%08X flags 0x%X show mask 0x%X \"%s\"", m.count - k, nr::RingSlot(m.count - k), h, fl, mask, t);
            }
        }
        std::snprintf(msg, cap, "native ui: %s, ring count %u, %u posted", ok ? "ready" : why, m.count, s.posted);
        return true;
    }
    if (!g_dev) return std::snprintf(msg, cap, "dev_infolog %d: dev_tools=1 or a hidden run only", op), false;
    if (const char* r = dev::RealSaveRefusal()) return std::snprintf(msg, cap, "dev_infolog %d: %s", op, r), false;
    if (!g_on.load()) return std::snprintf(msg, cap, "dev_infolog: the notices are off"), false;
    char line[96];
    switch (op) {
        case 1:
        case 3: {
            const int n = v[1] > 0 ? static_cast<int>(v[1]) : static_cast<int>(++g_test_n);
            std::snprintf(line, sizeof(line), "Stranded Together: native info log test #%d", n);
            const bool a = Post(line);
            const bool b = op == 3 ? Post(line) : true;
            Log("[nativeui] dev_infolog %d: queued \"%s\"%s", op, line, op == 3 ? " twice (the second must drop as a duplicate)" : "");
            std::snprintf(msg, cap, "dev_infolog: %s", a && b ? "queued" : "not queued");
            return a && b;
        }
        case 2: {
            const int which = static_cast<int>(v[1]);
            if (which < 0 || which + 1 >= static_cast<int>(nr::kItemCount))
                return std::snprintf(msg, cap, "dev_infolog 2: item 0..%zu", nr::kItemCount - 2), false;
            const nr::Item& it = nr::kItems[which + 1];
            const char* arg = it.hash == nr::kItemDelivered || it.hash == nr::kItemConnection ? "Fragile" : "Stranded Together test order";
            const bool a = PostLocalized(it.hash, arg);
            Log("[nativeui] dev_infolog 2: queued %s 0x%08X with \"%s\" (%s)", it.name, it.hash, arg, it.text);
            std::snprintf(msg, cap, "dev_infolog: %s %s", it.name, a ? "queued" : "not queued");
            return a;
        }
        default:
            return std::snprintf(msg, cap, "dev_infolog: 0 status, 1 [n] test line, 2 <item> localized line, 3 the same line twice"), false;
    }
}

Stats GetStats() noexcept {
    Stats s;
    s.enabled = g_on.load();
    s.queued = g_queued.load();
    s.posted = g_posted.load();
    s.duplicates = g_dups.load();
    s.stale = g_stale.load();
    s.refused = g_refused.load();
    s.faults = g_faults.load();
    return s;
}

}  // namespace st::nativeui
