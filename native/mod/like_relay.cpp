// Round 48 (M14 G123): the guest's likes shown on the host, presentation only. See like_relay.hpp; the pure part is like_rules.hpp,
// unit-tested in tests/like_rules_tests.cpp.
#include "like_relay.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "audio_probe.hpp"
#include "automation.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "like_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"

namespace st::likes {
namespace {
namespace R = likerules;
namespace S = scenerules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- ds.exe (DC, PE timestamp 1706443442; Ghidra 2026-12-06)
// The host's side (showing). The likes manager: DSLikeCommand ReceiveLike's body 0x142E4EEB0 loads it at 0x142E4EF17
// (mov rcx, [rip + rel32]) for the like add 0x142E138E0 -> 0x142E13990 -> 0x142E07580. Its counter is +0x18 + +0x20 (i64 each;
// 0x142E07580 reads both at its start); its settings resource at +0x1480 (+0x38 the value the HUD record carries).
constexpr std::uintptr_t kLikesMgrGlobal = 0x147BF83B0;
constexpr std::uintptr_t kMgrLoad = 0x142E4EF17;
constexpr std::uintptr_t kLikeAdd = 0x142E07580;
constexpr std::uintptr_t kAddRecord = 0x142E0775E;  // mov rax,[rdi+0x1480] ... mov ecx,[rax+0x38]: the record's settings value
constexpr std::uintptr_t kAddCallHud = 0x142E077A1, kAddCallPop = 0x142E077AE;
constexpr std::uintptr_t kMgrCounterA = 0x18, kMgrCounterB = 0x20, kMgrSettings = 0x1480, kSettingsShown = 0x38;
// The HUD: the UISystem singleton (its getter 0x1430125A0 raises the game's fatal error when it is null: read directly, as
// native_ui does), +0x68 the like counter's HUD object (the getter 0x143088D60), its record queue at +0x420 (count, at most 0x20);
// the pop 0x143092810 (hud, record*) adds one record (or merges it into a waiting one with the same key).
constexpr std::uintptr_t kUiGetter = 0x1430125A0, kUiGlobalLoad = 0x1430125B9, kUiGlobal = 0x147C00128;
constexpr std::uintptr_t kHudGetter = 0x143088D60, kHudPop = 0x143092810;
constexpr std::uintptr_t kUiHud = 0x68, kHudCount = 0x420;
// The guest's side (reading her dropped likes). The sendLike sender 0x142E14820 (the gate's detour) looks its item up with
// 0x142E0BEB0 (mgr, item's first u32, out): {i32 n at mgr + 0, entry* at mgr + 8}, 0x70-byte entries, +0 the key; it copies
// +0x10 / +0x14 / +0x18 (given, sent, in flight).
constexpr std::uintptr_t kSenderLookupCall = 0x142E14886, kEntryLookup = 0x142E0BEB0;
constexpr std::uintptr_t kEntryScan = 0x142E0BED4, kEntryLoop = 0x142E0BEF0, kEntryCopy = 0x142E0BF4E;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kShowSites[] = {
    {kMgrLoad, "48 8B 0D ?? ?? ?? ?? 48 8D 44 24 68 33 D2 C7 44 24 68 FF FF FF FF", "the likes manager's load 0x142E4EF17"},
    {kLikeAdd, "40 53 55 56 57 41 56 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8B 71 18 33 DB 4C 8B 59 20",
     "the like add 0x142E07580 (its counter +0x18 / +0x20)"},
    {kAddRecord, "48 8B 87 80 14 00 00 66 83 FD 06 4C 89 44 24 28 C7 44 24 30 FF FF FF FF 8B 48 38",
     "the like add's HUD record 0x142E0775E (settings +0x1480, +0x38)"},
    {kAddCallHud, "E8 ?? ?? ?? ?? 48 8D 54 24 20 48 8B C8 E8", "the like add's HUD calls 0x142E077A1"},
    {kHudGetter, "48 83 EC 28 E8 ?? ?? ?? ?? 48 8B 40 68 48 83 C4 28 C3", "the like counter HUD getter 0x143088D60 (UISystem + 0x68)"},
    {kHudPop, "48 89 5C 24 10 56 48 83 EC 20 83 B9 20 04 00 00 20 48 8B F2 48 8B D9 0F 83", "the like counter pop 0x143092810 (+0x420 < 0x20)"},
    {kUiGetter, "48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B",
     "the UISystem getter 0x1430125A0"},
};
constexpr Site kSendSites[] = {
    {kSenderLookupCall, "E8 ?? ?? ?? ?? 84 C0 0F 84", "the sendLike sender's lookup call 0x142E14886"},
    {kEntryScan, "48 63 06 45 33 C9 85 C0 7E 25 4C 8B 46 08", "the like lookup's queue (n +0, entries +8) 0x142E0BED4"},
    {kEntryLoop, "39 38 74 31 41 FF C1 48 FF C1 48 83 C0 70", "the like lookup's 0x70-byte entries 0x142E0BEF0"},
    {kEntryCopy, "8B 47 10 41 89 46 10 8B 47 14 41 89 46 14 8B 47 18 41 89 46 18", "the like lookup's copy of +0x10 / +0x14 / +0x18 0x142E0BF4E"},
};
// clang-format on

int g_role = 0;
R::Gate g_gate = R::Gate::off_solo;
std::atomic<bool> g_show_ok{false}, g_send_ok{false};
const char* g_show_off = "not installed";
const char* g_send_off = "not installed";

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void PartnerName(char (&name)[64]) {
    std::uint32_t gen = 0;
    if (!link::PeerName(name, sizeof(name), &gen, nullptr) || !name[0]) std::snprintf(name, sizeof(name), g_role == 1 ? "your partner" : "the host");
}

// ---------------------------------------------------------------- the guest: her dropped likes (any thread -> the game thread)
R::Reported g_reported;  // NoteGameLike: per key, the likes already reported
SRWLOCK g_reported_lock = SRWLOCK_INIT;
std::atomic<std::uint32_t> g_note_calls{0}, g_note_likes{0}, g_note_zero{0}, g_note_unread{0}, g_note_taken{0};
std::atomic<std::uint32_t> g_note_last{0};  // the last item's likes (for the log)
R::Outbox g_out;
unsigned g_sent = 0, g_sent_likes = 0, g_unsent = 0, g_test_likes = 0;
bool g_no_peer_logged = false;
bool g_peer = false;

// ---------------------------------------------------------------- the host: shown here
R::Rx g_rx;
unsigned g_rx_n = 0, g_rx_dup = 0, g_shown = 0, g_shown_likes = 0, g_dropped_likes = 0, g_pop_fail = 0, g_line_asked = 0, g_explained = 0;
struct After {
    bool on = false;
    double at = 0;
    std::int64_t counter = 0;
    std::uint32_t hud_before = 0;
    unsigned no = 0;
} g_after;
unsigned g_after_same = 0, g_after_changed = 0;
bool g_was_up = false;

// ---------------------------------------------------------------- friendly visits: the host's thank-you, shown on the visitor
// (visit_rules.hpp ThanksLikes; the reverse of the relay above: host -> guest, only to a visitor game whose CAPS3 say
// kCap3VisitLike). The visitor shows it like the host shows hers: the game's own like-counter pop, presentation only.
std::atomic<bool> g_visit_show{false};  // a visitor game (visit=1) whose show path's byte checks passed
R::Rx g_vrx;
unsigned g_v_rx = 0, g_v_shown = 0, g_v_dropped = 0, g_thanks_sent = 0;

// ---------------------------------------------------------------- round 50 (r14, Discord "likes receipt"): the delivery's Likes
// The host: the Likes his game's completion of her relayed delivery added (the completion 0x143348F70 adds them with flags 0: no
// pop, no line) shown with the game's own like-counter pop, animating the counter from before the completion. The guest: the
// host's count as her receipt (LIKE with kLikeFlagDelivery, host -> guest, only to a guest whose CAPS3 say kCap3DeliveryLikes).
// delivery_likes_show=1 on the game; the show path's byte checks (kShowSites). Presentation only on both: nothing is added.
std::atomic<bool> g_dlv_show{false};
R::Rx g_drx;
unsigned g_d_shown = 0, g_d_rx = 0, g_d_dropped = 0, g_d_sent = 0, g_d_counted = 0;
int g_mgr_ok = -1;  // ReadCounter's own check of the likes manager's global (-1 not checked)

bool ShowChecks(const char** why) {
    for (const Site& s : kShowSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) return *why = s.name, false;
    if (mem::RipTarget(A(kMgrLoad), 3, 7) != A(kLikesMgrGlobal)) return *why = "the likes manager's global 0x147BF83B0", false;
    if (mem::RipTarget(A(kAddCallHud), 1, 5) != A(kHudGetter) || mem::RipTarget(A(kAddCallPop), 1, 5) != A(kHudPop))
        return *why = "the like add's calls to 0x143088D60 / 0x143092810", false;
    if (mem::RipTarget(A(kHudGetter + 4), 1, 5) != A(kUiGetter)) return *why = "the HUD getter's UISystem call", false;
    if (mem::RipTarget(A(kUiGlobalLoad), 3, 7) != A(kUiGlobal)) return *why = "the UISystem global 0x147C00128", false;
    return true;
}
bool SendChecks(const char** why) {
    for (const Site& s : kSendSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) return *why = s.name, false;
    if (mem::RipTarget(A(kSenderLookupCall), 1, 5) != A(kEntryLookup)) return *why = "the sendLike sender's lookup 0x142E0BEB0", false;
    return true;
}

// The likes manager's counter and the HUD record's settings value; false when unreadable.
bool ReadMgr(std::int64_t* counter, std::uint32_t* shown) {
    const std::uintptr_t mgr = mem::Q(A(kLikesMgrGlobal));
    std::int64_t a = 0, b = 0;
    if (!mgr || !mem::Rd(mgr + kMgrCounterA, a) || !mem::Rd(mgr + kMgrCounterB, b)) return false;
    if (counter) *counter = R::CounterOf(a, b);
    if (shown) {
        const std::uintptr_t set = mem::Q(mgr + kMgrSettings);
        if (!set || !mem::Rd(set + kSettingsShown, *shown)) return false;
    }
    return true;
}
std::uintptr_t Hud() {
    const std::uintptr_t ui = mem::Q(A(kUiGlobal));
    return ui ? mem::Q(ui + kUiHud) : 0;
}
bool CallPop(std::uintptr_t hud, R::PopRecord* rec) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, R::PopRecord*)>(A(kHudPop))(hud, rec);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WorldPlayed(bool local_ok) {
    if (!local_ok) return false;
    std::uint64_t flags = 0;
    std::uint32_t mask = 0;
    if (!game::ReadStopGates(&flags, &mask)) return false;
    return (flags & game::kStoppingGameEventMask) == 0 && mask == 0;
}

void Show(const R::Pop& p, game::Entity* local, double now, const char* side = "host") {
    char name[64];
    PartnerName(name);
    const bool test = (p.flags & S::kLikeFlagTest) != 0;
    std::int64_t counter = 0;
    std::uint32_t shown = 0;
    const std::uintptr_t hud = Hud();
    std::uint32_t q0 = 0, q1 = 0;
    const bool host_side = std::strcmp(side, "host") == 0;
    const bool dlv_side = std::strcmp(side, "guest") == 0;  // round 50: her delivery receipt
    std::atomic<bool>& path_ok = host_side ? g_show_ok : dlv_side ? g_dlv_show : g_visit_show;
    const char* no = !path_ok.load() ? "the show path is off"
                     : !ReadMgr(&counter, &shown) ? "the likes manager is not readable"
                     : !hud ? "the HUD is not there"
                     : !mem::Rd(hud + kHudCount, q0) ? "the HUD queue is not readable"
                     : q0 >= R::kHudQueueMax ? "the HUD queue is full"
                                             : nullptr;
    bool popped = false;
    if (!no) {
        R::PopRecord rec = R::MakePop(counter, p.likes, shown);
        if (!CallPop(hud, &rec)) {
            path_ok.store(false);
            if (host_side) g_show_off = "the pop call FAULTED";
            no = "the pop call FAULTED (the show path is off for this session)";
        } else {
            popped = true;
            mem::Rd(hud + kHudCount, q1);
        }
    }
    if (!popped) ++g_pop_fail;
    // Sam's own ReceivedLike line (the game's voice path; at most every 30 s)
    char line[160] = "not asked (the last one less than 30 s ago)";
    if (p.line) {
        ++g_line_asked;
        if (!audioprobe::TestSituation(local, 0, line, sizeof(line))) {
            char why[160];
            std::snprintf(why, sizeof(why), "NOT asked: %s", line);
            std::snprintf(line, sizeof(line), "%s", why);
        }
    }
    // once a session: one line in the game's info log
    const char* info = "not posted (once a session: already)";
    if (p.explain && host_side) {
        char text[192];
        std::snprintf(text, sizeof(text), "Likes from %s are shown on your counter; your own like count does not change.", name);
        info = nativeui::Post(text) ? "queued for the info log" : nativeui::Enabled() ? "not queued (the queue is full)" : "log only (the native notices are off)";
        ++g_explained;
    }
    ++g_shown;
    g_shown_likes += p.likes;
    Log("[like] %s: shown #%u: %u like(s) from %s%s: the like counter pop %s; Sam's ReceivedLike: %s; the info-log line %s", side, g_shown, p.likes, name,
        test ? " (test)" : "", popped ? "queued" : "NOT queued", line, info);
    if (popped) {
        Log("[like] %s: pop #%u: the counter %lld + %u (HUD queue %u -> %u, settings value %u); nothing added to the likes manager", side, g_shown,
            static_cast<long long>(counter), p.likes, q0, q1, shown);
        g_after.on = true;
        g_after.at = now + 3000.0;
        g_after.counter = counter;
        g_after.hud_before = q1;
        g_after.no = g_shown;
    } else {
        Log("[like] %s: the pop NOT queued: %s", side, no);
    }
}

void AfterCheck(double now) {
    if (!g_after.on || now < g_after.at) return;
    g_after.on = false;
    std::int64_t counter = 0;
    std::uint32_t q = 0;
    const std::uintptr_t hud = Hud();
    const bool ok = ReadMgr(&counter, nullptr);
    if (hud) mem::Rd(hud + kHudCount, q);
    const bool same = ok && counter == g_after.counter;
    (same ? g_after_same : g_after_changed) += 1;
    Log("[like] %s: 3 s after pop #%u: the likes manager's counter %s%lld (%s), the HUD queue %u -> %u", g_role == 1 ? "host" : "visitor", g_after.no, ok ? "" : "unreadable, ", static_cast<long long>(counter),
        !ok ? "not compared" : same ? "unchanged: presentation only" : "CHANGED (a like of the game's own in between?)", g_after.hud_before, q);
}

void HostTick(game::Entity* local, bool local_ok, double now) {
    const bool up = scene::PeerTakesLike();
    if (g_was_up && !up) {
        const unsigned n = R::RxDrop(g_rx);
        g_dropped_likes += n;
        if (n) Log("[like] host: the link to the guest is gone: %u waiting like(s) dropped", n);
    }
    g_was_up = up;
    const R::Pop p = R::PopStep(g_rx, now, WorldPlayed(local_ok));
    if (p.act == R::PopAct::show) Show(p, local, now);
    else if (p.act == R::PopAct::drop) {
        g_dropped_likes += p.likes;
        Log("[like] host: %u like(s) from the guest dropped: this world was not played for %.0f s (a menu, cutscene or load)", p.likes, R::kWaitMaxMs / 1000.0);
    }
    AfterCheck(now);
}

// The visitor: the host's thank-you, shown while her world is played (else dropped after R::kWaitMaxMs).
void VisitShowTick(game::Entity* local, bool local_ok, double now) {
    const R::Pop p = R::PopStep(g_vrx, now, WorldPlayed(local_ok));
    if (p.act == R::PopAct::show) {
        ++g_v_shown;
        Show(p, local, now, "visitor");
    } else if (p.act == R::PopAct::drop) {
        g_v_dropped += p.likes;
        Log("[like] visitor: %u thank-you like(s) from the host dropped: this world was not played for %.0f s", p.likes, R::kWaitMaxMs / 1000.0);
    }
    AfterCheck(now);
}

// Round 50: her receipt for a delivery the host's game completed: his count, shown while her world is played (presentation only).
void DeliveryShowTick(game::Entity* local, bool local_ok, double now) {
    const R::Pop p = R::PopStep(g_drx, now, WorldPlayed(local_ok));
    if (p.act == R::PopAct::show) {
        ++g_d_shown;
        Show(p, local, now, "guest");
        char host[64], text[192];
        PartnerName(host);
        R::DeliveryReceiptLine(host, p.likes, text, sizeof(text));
        const nativeui::PostVerdict v = nativeui::PostFrom("dlv-likes", text);
        Log("[like] guest: delivery receipt: %u like(s) %s's game counted for her delivery; native info log \"%s\": %s", p.likes, host, text, nativeui::PostVerdictText(v));
    } else if (p.act == R::PopAct::drop) {
        g_d_dropped += p.likes;
        Log("[like] guest: the host's delivery receipt (%u like(s)) dropped: this world was not played for %.0f s", p.likes, R::kWaitMaxMs / 1000.0);
    }
}

void GuestTick(double now) {
    // her dropped likes, read in the gate's detour
    const std::uint32_t calls = g_note_calls.load(), taken = g_note_taken.load();
    if (calls != taken) {
        const std::uint32_t likes = g_note_likes.exchange(0);
        g_note_taken.store(calls);
        R::OutAdd(g_out, likes, S::kLikeFlagGame);
        Log("[like] guest: her game's likes manager queued %u item(s) the gate dropped: %u like(s) (the last item %u; %u with none, %u unreadable in all)",
            calls - taken, likes, g_note_last.load(), g_note_zero.load(), g_note_unread.load());
    }
    const bool peer = scene::PeerTakesLike();
    if (peer != g_peer) {
        g_peer = peer;
        if (peer) g_no_peer_logged = false;
    }
    if (!g_out.pending) return;
    if (!peer) {
        if (!scene::PeerCapsKnown()) return;  // not yet: the host's CAPS come after its HELLO
        const unsigned n = R::OutDrop(g_out);
        ++g_unsent;
        if (!g_no_peer_logged) {
            g_no_peer_logged = true;
            Log("[like] guest: %u like(s) NOT sent: the host does not take LIKE (kCap2Like: an older build or like_relay=0 there); further ones dropped silently", n);
        }
        return;
    }
    S::LikeMsg m;
    if (!R::OutTake(g_out, now, &m)) return;
    m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise()));
    if (!scene::SendLike(m)) {
        ++g_unsent;
        R::OutAdd(g_out, m.likes, m.flags);  // the link refused it: again next time
        Log("[like] guest: the like message NOT sent (the link refused it): %u like(s) kept", static_cast<unsigned>(m.likes));
        return;
    }
    ++g_sent;
    g_sent_likes += m.likes;
    Log("[like] guest: sent #%u (id 0x%08X): %u like(s)%s", g_sent, m.id, static_cast<unsigned>(m.likes), (m.flags & S::kLikeFlagTest) ? " (test)" : "");
}

const char* TestRefusal() {
    if (automation::Enabled()) return nullptr;
    if (!dev::Enabled()) return "dev tools are off (dev_tools=1 or a hidden run)";
    if (dev::RealSaveRefusal()) return "this game's saves are not redirected (never on a real save)";
    return nullptr;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.like_relay);
    if (g_role == 0) return;
    const char* why = nullptr;
    g_drx.max = S::kDeliveryLikeMax;
    if (cfg.delivery_likes_show) {  // round 50 (r14): the delivery's likes (host: his count; guest: her receipt), own of like_relay
        const char* dwhy = nullptr;
        const bool ok = ShowChecks(&dwhy);
        g_dlv_show.store(ok);
        Log("[like] %s: the delivery's likes %s%s", RoleName(),
            ok ? (g_role == 1 ? "are shown here (the like counter pop of what his game's completion counted; byte checks ok)"
                              : "receipt is shown here (the like counter pop; byte checks ok; CAPS3 kCap3DeliveryLikes)")
               : "are NOT shown: byte check FAILED: ",
            ok ? "" : dwhy);
    }
    if (g_gate == R::Gate::sender && cfg.visit) {  // friendly visits: the visitor shows the host's thank-you (kCap3VisitLike)
        const char* vwhy = nullptr;
        const bool ok = ShowChecks(&vwhy);
        g_visit_show.store(ok);
        Log("[like] visitor: the host's thank-you likes %s", ok ? "are shown here (the like counter pop; byte checks ok; CAPS3 kCap3VisitLike)" : "are NOT shown: ");
        if (!ok) Log("[like] visitor: byte check FAILED: %s", vwhy);
    }
    if (g_gate == R::Gate::receiver) {
        const bool ok = ShowChecks(&why);
        g_show_ok.store(ok);
        g_show_off = ok ? "" : why;
        if (!ok) Log("[like] host: byte check FAILED: %s: the guest's likes are not shown (the CAPS do not say kCap2Like)", why);
    } else if (g_gate == R::Gate::sender) {
        const bool ok = SendChecks(&why);
        g_send_ok.store(ok);
        g_send_off = ok ? "" : why;
        if (!ok) Log("[like] guest: byte check FAILED: %s: her game's likes are not read (test likes still go)", why);
        g_out.salt = static_cast<std::uint32_t>(GetTickCount64() / 1000);
    }
    Log("[like] %s: the like relay %s%s", RoleName(), R::GateText(g_gate),
        g_gate == R::Gate::receiver ? (g_show_ok.load() ? "; the show path's byte checks ok (the like counter pop, the likes manager read only)" : "; the show path OFF")
        : g_gate == R::Gate::sender ? (g_send_ok.load() ? "; her likes manager's queue read in the gate's sendLike drop (byte checks ok)" : "; her likes are NOT read")
                                    : "");
}

bool Takes() noexcept { return g_gate == R::Gate::receiver && g_show_ok.load(); }
bool On() noexcept { return g_gate == R::Gate::receiver ? g_show_ok.load() : g_gate == R::Gate::sender; }

void NoteGameLike(std::uintptr_t mgr, const void* item) noexcept {
    if (g_gate != R::Gate::sender || !g_send_ok.load(std::memory_order_relaxed)) return;
    std::uint32_t key = 0;
    std::int32_t n = 0;
    std::uintptr_t arr = 0;
    unsigned likes = 0;
    bool read = mgr && item && mem::Rd(reinterpret_cast<std::uintptr_t>(item), key) && mem::Rd(mgr, n) && n >= 0 && n <= R::kEntryScanMax &&
                (arr = mem::Q(mgr + 8)) != 0;
    bool found = false;
    for (std::int32_t i = 0; read && i < n && !found; ++i) {
        const std::uintptr_t e = arr + static_cast<std::uintptr_t>(i) * R::kEntryStride;
        std::uint32_t k = 0;
        if (!mem::Rd(e, k)) {
            read = false;
            break;
        }
        if (k != key) continue;
        found = true;
        std::int32_t given = 0, sent = 0, flight = 0;
        read = mem::Rd(e + R::kEntryGiven, given) && mem::Rd(e + R::kEntrySent, sent) && mem::Rd(e + R::kEntryFlight, flight);
        if (read) {
            AcquireSRWLockExclusive(&g_reported_lock);
            likes = R::NewLikes(g_reported, key, given, sent, flight);  // only what was not reported before (the entry is cumulative)
            ReleaseSRWLockExclusive(&g_reported_lock);
        }
    }
    if (!read || !found) ++g_note_unread;
    else if (!likes) ++g_note_zero;
    g_note_last.store(likes);
    g_note_likes.fetch_add(likes);
    g_note_calls.fetch_add(1);
}

void OnPartnerLike(const S::LikeMsg& m, std::uint32_t gen, double now_ms) noexcept {
    if (g_gate != R::Gate::receiver) return;
    const R::Verdict v = R::Accept(g_rx, m, gen, now_ms);
    if (v == R::Verdict::dup) {
        ++g_rx_dup;
        Log("[like] host: rx id 0x%08X again: %s", m.id, R::VerdictText(v));
        return;
    }
    ++g_rx_n;
    // the sender's clock is the low half of its QueryPerformanceCounter ms (as HEY1's): on one machine ours reads the same
    const std::int32_t d = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise())) - m.sender_ms);
    char when[48];
    if (d >= 0 && d < 600000) std::snprintf(when, sizeof(when), "%d ms after she sent it", static_cast<int>(d));
    else std::snprintf(when, sizeof(when), "her send time unknown here");
    Log("[like] rx %u (id 0x%08X, %s, rx #%u from the guest, %s): %s; shown while this world is played", static_cast<unsigned>(m.likes), m.id,
        (m.flags & S::kLikeFlagTest) ? "her test like" : "her game's like", g_rx_n, when, R::VerdictText(v));
}

void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept {
    if (g_gate == R::Gate::receiver) HostTick(local, local_ok, now_ms);
    else if (g_gate == R::Gate::sender) {
        GuestTick(now_ms);
        if (g_visit_show.load(std::memory_order_relaxed)) VisitShowTick(local, local_ok, now_ms);
    }
    if (g_role == 2 && g_dlv_show.load(std::memory_order_relaxed)) DeliveryShowTick(local, local_ok, now_ms);
}

// ---- round 50 (r14): the delivery's Likes
bool ReadCounter(std::int64_t* counter) noexcept {
    if (g_mgr_ok < 0) g_mgr_ok = mem::CodeMatches(A(kMgrLoad), kShowSites[0].sig) && mem::RipTarget(A(kMgrLoad), 3, 7) == A(kLikesMgrGlobal) ? 1 : 0;
    return g_mgr_ok == 1 && ReadMgr(counter, nullptr);
}

bool ShowCounted(unsigned n, std::int64_t before, char* why, std::size_t cap) noexcept {
    const std::uintptr_t hud = Hud();
    std::int64_t counter = 0;
    std::uint32_t shown = 0, q0 = 0, q1 = 0;
    const char* no = g_role != 1                         ? "not the host"
                     : n == 0                            ? "no likes"
                     : !g_dlv_show.load()                ? "the show path is off (delivery_likes_show=0 or a byte check)"
                     : !ReadMgr(&counter, &shown)        ? "the likes manager is not readable"
                     : !hud                              ? "the HUD is not there"
                     : !mem::Rd(hud + kHudCount, q0)     ? "the HUD queue is not readable"
                     : q0 >= R::kHudQueueMax             ? "the HUD queue is full"
                                                         : nullptr;
    if (!no) {
        // the HUD animates from the counter before the completion to its value now (the completion added them already)
        R::PopRecord rec = R::MakePop(before, n, shown);
        if (!CallPop(hud, &rec)) {
            g_dlv_show.store(false);
            no = "the pop call FAULTED (the delivery's show path is off for this session)";
        } else {
            mem::Rd(hud + kHudCount, q1);
            ++g_d_counted;
        }
    }
    if (why) std::snprintf(why, cap, "%s", no ? no : "queued");
    Log("[like] host: the delivery's likes: %u like(s) his game counted (the counter %lld -> %lld now): the like counter pop %s%s (HUD queue %u -> %u); nothing added "
        "by the mod", n, static_cast<long long>(before), static_cast<long long>(counter), no ? "NOT queued: " : "queued", no ? no : "", q0, q1);
    return no == nullptr;
}

bool TakesDeliveryLikes() noexcept { return g_role == 2 && g_dlv_show.load(std::memory_order_relaxed); }
bool ShowsDeliveryLikes() noexcept { return g_dlv_show.load(std::memory_order_relaxed); }

bool SendDeliveryLikes(unsigned likes, std::uint32_t dlv, const char** why) noexcept {
    const char* no = g_role != 1                       ? "not the host"
                     : likes == 0                      ? "no likes"
                     : !scene::PeerTakesDeliveryLike() ? "the guest does not take it (no kCap3DeliveryLikes: an older build or delivery_likes_show=0 there)"
                                                       : nullptr;
    S::LikeMsg m;
    if (!no) {
        m.id = 0xFFD00000u | (dlv & 0xFFFFFu);
        if ((m.id & 0xFFFFFu) == 0) m.id |= 1;
        m.likes = static_cast<std::uint16_t>(likes > S::kDeliveryLikeMax ? S::kDeliveryLikeMax : likes);
        m.flags = S::kLikeFlagGame | S::kLikeFlagDelivery;
        m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise()));
        if (!scene::SendDeliveryLike(m)) no = "the link refused it";
    }
    if (why) *why = no;
    if (!no) ++g_d_sent, Log("[like] host: the delivery's likes to the guest: %u like(s) (id 0x%08X) sent", static_cast<unsigned>(m.likes), m.id);
    return no == nullptr;
}

bool TakesVisitThanks() noexcept { return g_visit_show.load(std::memory_order_relaxed); }
bool VisitShows() noexcept { return g_visit_show.load(std::memory_order_relaxed); }

void OnHostThanks(const S::LikeMsg& m, std::uint32_t gen, double now_ms) noexcept {
    if (m.flags & S::kLikeFlagDelivery) {  // round 50: the host's count for her delivery (her receipt)
        if (!g_dlv_show.load()) return;
        const R::Verdict v = R::Accept(g_drx, m, gen, now_ms);
        if (v == R::Verdict::dup) return;
        ++g_d_rx;
        Log("[like] guest: rx the host's delivery receipt: %u like(s) (id 0x%08X): %s; shown while this world is played", static_cast<unsigned>(m.likes), m.id,
            R::VerdictText(v));
        return;
    }
    if (!g_visit_show.load()) return;
    const R::Verdict v = R::Accept(g_vrx, m, gen, now_ms);
    if (v == R::Verdict::dup) return;
    ++g_v_rx;
    Log("[like] visitor: rx %u thank-you like(s) from the host (id 0x%08X): %s; shown while this world is played", static_cast<unsigned>(m.likes), m.id,
        R::VerdictText(v));
}

bool SendVisitThanks(unsigned likes, const char** why) noexcept {
    const char* no = g_role != 1                        ? "not the host"
                     : likes == 0                       ? "no likes"
                     : !scene::PeerTakesVisitLike()     ? "the visitor does not take it (no kCap3VisitLike: an older build or its show path is off)"
                                                        : nullptr;
    S::LikeMsg m;
    if (!no) {
        m.id = 0xFFE00000u | (++g_thanks_sent & 0xFFFFFu);
        m.likes = static_cast<std::uint16_t>(likes > R::kLikeMax ? R::kLikeMax : likes);
        m.flags = S::kLikeFlagGame;
        m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise()));
        if (!scene::SendVisitLike(m)) no = "the link refused it";
    }
    if (why) *why = no;
    if (!no) Log("[like] host: the thank-you to the visitor: %u like(s) (id 0x%08X) sent", static_cast<unsigned>(m.likes), m.id);
    return no == nullptr;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 1 || op == 2) {
        const bool want_guest = op == 1;
        if (want_guest ? g_gate != R::Gate::sender : g_gate != R::Gate::receiver)
            return std::snprintf(msg, cap, "like_relay %d: %s only (this game: %s)", op, want_guest ? "the guest" : "the host", R::GateText(g_gate)), false;
        if (const char* no = TestRefusal()) {
            Log("[like] %s: test refused: %s", RoleName(), no);
            return std::snprintf(msg, cap, "like_relay %d: %s", op, no), false;
        }
        int n = static_cast<int>(v[1]);
        if (n < 1) n = 1;
        if (n > static_cast<int>(R::kLikeMax)) n = R::kLikeMax;
        if (want_guest) {
            R::OutAdd(g_out, static_cast<unsigned>(n), S::kLikeFlagTest);
            g_test_likes += static_cast<unsigned>(n);
            Log("[like] guest: test: %d like(s) queued as hers (like_relay 1)", n);
        } else {
            S::LikeMsg m;
            m.id = 0xFFF00000u | (++g_test_likes & 0xFFFFFu);
            m.likes = static_cast<std::uint16_t>(n);
            m.flags = S::kLikeFlagTest;
            m.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(link::NowMsPrecise()));
            Log("[like] host: test: %d like(s) shown here as if the guest sent them (like_relay 2)", n);
            OnPartnerLike(m, g_rx.gen, link::NowMsPrecise());
        }
        return std::snprintf(msg, cap, "like_relay %d: %d like(s)", op, n), true;
    }
    if (op != 0) return std::snprintf(msg, cap, "like_relay: 0 status (log), 1 [n] the guest's test likes, 2 [n] the host shows test likes"), false;
    Log("[like] status (%s): %s; partner takes LIKE: %s; show path %s%s%s; read path %s%s%s; guest: %u dropped item(s) read (%u with none, %u unreadable), "
        "%u sent (%u like(s)), %u not sent, %u waiting, %u dropped, %u test; host: %u rx, %u duplicate, %u shown (%u like(s)), %u pop(s) not queued, "
        "%u ReceivedLike asked, %u info-log line(s), %u like(s) dropped, counter after the pop: %u unchanged, %u changed",
        RoleName(), R::GateText(g_gate), scene::PeerTakesLike() ? "yes" : "no",
        g_gate != R::Gate::receiver ? "n/a" : g_show_ok.load() ? "ok" : "OFF", g_gate == R::Gate::receiver && g_show_off[0] ? " - " : "",
        g_gate == R::Gate::receiver ? g_show_off : "", g_gate != R::Gate::sender ? "n/a" : g_send_ok.load() ? "ok" : "OFF",
        g_gate == R::Gate::sender && g_send_off[0] ? " - " : "", g_gate == R::Gate::sender ? g_send_off : "", g_note_calls.load(), g_note_zero.load(), g_note_unread.load(), g_sent,
        g_sent_likes, g_unsent, g_out.pending, g_out.dropped, g_test_likes, g_rx_n, g_rx_dup, g_shown, g_shown_likes, g_pop_fail, g_line_asked, g_explained,
        g_dropped_likes, g_after_same, g_after_changed);
    Log("[like] status: the delivery's likes (round 50): show path %s; host: %u counted pop(s), %u receipt(s) sent; guest: %u receipt(s) rx, %u shown, %u like(s) dropped",
        g_dlv_show.load() ? "on" : "off", g_d_counted, g_d_sent, g_d_rx, g_d_shown, g_d_dropped);
    return std::snprintf(msg, cap, "like_relay: %u sent, %u rx, %u shown", g_sent, g_rx_n, g_shown), true;
}

}  // namespace st::likes
