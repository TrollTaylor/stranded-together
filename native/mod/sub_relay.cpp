#include "sub_relay.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "config.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "partner_voice.hpp"
#include "scene_sync.hpp"
#include "story_jump.hpp"
#include "sub_rules.hpp"

namespace st::subrelay {
namespace {

namespace mem = partner::mem;
namespace R = subrules;
using mem::Q;
using mem::Rd;

static_assert(R::kMaxSize <= link::kSubMax, "SUB1 must fit the link's SUB1 queue");

// ---------------------------------------------------------------- ds.exe (RVAs at base 0x140000000)
// LocalizedTextResource: vtable 0x143C1E730 (slot 0 GetRTTI 0x141DEB510: lea rax, [RTTI 0x144A77F70]; ret); +0x8 GUID, +0x18 the
// refcount (low 22 bits; 0x1419F5E50 destroys at 1), +0x20 the text bytes, +0x28 their u16 length, +0x2A the subtitle mode
// (0x141DEBC10: movzx eax, byte [rcx+0x2A]; ret). The subtitles HUD's MsgShowSubtitle handler (0x1430C09F0) reads only these: the
// text through 0x141DEBD70 (+0x20 / +0x28 at 0x141DEBDBB), the mode, and compares the speaker pointer with a list (null is fine).
constexpr std::uintptr_t kLocVtable = 0x3C1E730, kLocRttiGet = 0x1DEB510, kLocRtti = 0x4A77F70;
constexpr const char* kLocRttiGetSig = "48 8D 05 ?? ?? ?? ?? C3";
constexpr std::uintptr_t kLocMode = 0x1DEBC10;
constexpr const char* kLocModeSig = "0F B6 41 2A C3";
constexpr std::uintptr_t kLocTextRead = 0x1DEBDBB;
constexpr const char* kLocTextReadSig = "48 8B 4F 20 48 85 C9 74 11 0F B7 57 28";
constexpr std::uintptr_t kLocGuid = 0x8, kLocRef = 0x18, kLocText = 0x20, kLocLen = 0x28, kLocModeOff = 0x2A;
// The subtitle owner (the request's `ui`, vtable 0x143F15208: slot 7 the request 0x14361A6C0, slot 8 the removal 0x143618BA0):
// [player 0 + 0xD0], as 0x1430064B0 reads it (mov rcx, [0x147BC7568]; xor edx, edx; call player(i) 0x1423C60B0; ...; mov rdx,
// [rax+0xD0]; mov rax, [rdx+0x610]). player(i): [mgr+0x40] the players, [mgr+0x38] their count, matched by +0x88.
constexpr std::uintptr_t kUiVtable = 0x3F15208, kUiShowSlot = 0x3F15240, kUiRemoveSlot = 0x3F15248, kShow = 0x361A6C0;
constexpr std::uintptr_t kUiSite = 0x30064C5, kUiCall = 0x30064D8, kPlayerMgr = 0x7BC7568, kPlayerFind = 0x23C60B0;
constexpr const char* kUiSiteSig = "48 8B 0D ?? ?? ?? ?? 33 D2";
constexpr const char* kUiCallSig = "E8 ?? ?? ?? ?? 48 8B 35 ?? ?? ?? ?? 48 8B 90 D0 00 00 00 48 8B 82 10 06 00 00";
constexpr const char* kPlayerFindSig = "48 8B 41 40 48 63 49 38 4C 8D 04 C8 49 3B C0";
constexpr std::uintptr_t kMgrPlayers = 0x40, kMgrCount = 0x38, kPlayerId = 0x88, kPlayerUi = 0xD0, kUiHud = 0x610;
// The removal: (ui, const u8[16]* key) sends MsgRemoveSubtitle (vtable 0x143F15270) with the key to [ui+0x610].
constexpr std::uintptr_t kRemove = 0x3618BA0, kRemoveMsgLea = 0x3618BC3, kRemoveMsgVtable = 0x3F15270;
constexpr const char* kRemoveSig = "48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8B 89 10 06 00 00 48 85 C9 74 2F C5 F8 10 02 48 8D 05";

int g_role = 0;  // 1 host, 2 guest, 0 other
bool g_on = false;         // sub_relay=1, cutscene_sync=1, a host or guest
bool g_checks_ok = false;  // the native path's byte checks (the request, the text resource, the owner path, the removal)
bool g_remove_hooked = false;
bool g_dev = false;
const char* g_off = "not installed";

// ---------------------------------------------------------------- the observer's ring (any thread -> game thread)
struct Rec {
    std::uint8_t type = 0;  // R::kTypeShow / kTypeRemove
    int filtered = 0;
    std::uintptr_t ui = 0;
    std::uint8_t key[16] = {}, text_guid[16] = {}, speaker_guid[16] = {};
    std::uint8_t mode = 0, ctx = 0, speaker_len = 0;
    std::uint16_t text_len = 0;
    std::uint32_t p5 = 0, p6 = 0;
    std::uint8_t text[R::kMaxText] = {};
    std::uint8_t speaker[R::kMaxSpeaker] = {};
};
constexpr unsigned kRing = 16;
SRWLOCK g_ring_lock = SRWLOCK_INIT;
Rec g_ring[kRing];
unsigned g_ring_head = 0, g_ring_count = 0;
std::atomic<std::uint32_t> g_obs_seen{0}, g_obs_dropped{0}, g_obs_removes{0};

void Push(const Rec& r) {
    AcquireSRWLockExclusive(&g_ring_lock);
    if (g_ring_count == kRing) {
        g_ring_head = (g_ring_head + 1) % kRing;
        --g_ring_count;
        g_obs_dropped.fetch_add(1, std::memory_order_relaxed);
    }
    g_ring[(g_ring_head + g_ring_count) % kRing] = r;
    ++g_ring_count;
    ReleaseSRWLockExclusive(&g_ring_lock);
}
bool Pop(Rec* r) {
    bool ok = false;
    AcquireSRWLockExclusive(&g_ring_lock);
    if (g_ring_count) {
        *r = g_ring[g_ring_head];
        g_ring_head = (g_ring_head + 1) % kRing;
        --g_ring_count;
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_ring_lock);
    return ok;
}

// A LocalizedTextResource's GUID, bytes (cut at a character to cap) and mode; fault-free. False when `obj` is not one.
bool ReadLoc(std::uintptr_t obj, std::uint8_t (&guid)[16], std::uint8_t* bytes, std::size_t cap, std::uint16_t* len, std::uint8_t* mode, bool* cut) {
    *len = 0, *cut = false;
    if (!obj || Q(obj) != mem::Base() + kLocVtable) return false;
    if (!mem::Read(obj + kLocGuid, guid, 16)) return false;
    std::uint16_t n = 0;
    std::uint8_t m = 0;
    const std::uintptr_t p = Q(obj + kLocText);
    if (!Rd(obj + kLocLen, n) || !Rd(obj + kLocModeOff, m)) return false;
    if (mode) *mode = m;
    if (!p || !n) return true;
    std::uint8_t tmp[R::kMaxText + 4] = {};
    const std::size_t want = n < sizeof(tmp) ? n : sizeof(tmp);
    if (!mem::Read(p, tmp, want)) return false;
    const std::size_t k = R::CutText(tmp, want, cap);
    std::memcpy(bytes, tmp, k);
    *len = static_cast<std::uint16_t>(k);
    *cut = k < n;
    return true;
}

// Any thread (partner_voice's subtitle hook): copies, never writes the game.
void Observe(void* ui, const void* text, const void* speaker, const void* key16, std::uint32_t p5, std::uint32_t p6, int filtered) {
    g_obs_seen.fetch_add(1, std::memory_order_relaxed);
    Rec r;
    r.type = R::kTypeShow;
    r.filtered = filtered;
    r.ui = reinterpret_cast<std::uintptr_t>(ui);
    r.p5 = p5, r.p6 = p6;
    if (key16) mem::Read(reinterpret_cast<std::uintptr_t>(key16), r.key, 16);
    bool cut = false, scut = false;
    ReadLoc(reinterpret_cast<std::uintptr_t>(text), r.text_guid, r.text, R::kMaxText, &r.text_len, &r.mode, &cut);
    std::uint16_t sl = 0;
    std::uint8_t sm = 0;
    ReadLoc(reinterpret_cast<std::uintptr_t>(speaker), r.speaker_guid, r.speaker, R::kMaxSpeaker, &sl, &sm, &scut);
    r.speaker_len = static_cast<std::uint8_t>(sl);
    r.ctx = cut ? R::kCtxCut : 0;
    Push(r);
}

// ---------------------------------------------------------------- the removal (host: hooked, relayed; guest: called)
using RemoveFn = void (*)(void*, const void*);
RemoveFn o_remove = nullptr;
void H_Remove(void* ui, const void* key16) {
    g_obs_removes.fetch_add(1, std::memory_order_relaxed);
    Rec r;
    r.type = R::kTypeRemove;
    r.ui = reinterpret_cast<std::uintptr_t>(ui);
    if (key16) mem::Read(reinterpret_cast<std::uintptr_t>(key16), r.key, 16);
    Push(r);
    o_remove(ui, key16);
}
bool CallRemoveGuarded(RemoveFn fn, void* ui, const void* key) {
    __try {
        fn(ui, key);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// 1 called, 0 not callable, -1 faulted.
int CallRemove(std::uintptr_t ui, const std::uint8_t (&key)[16]) {
    if (!g_checks_ok || !ui) return 0;
    const RemoveFn fn = g_remove_hooked ? o_remove : reinterpret_cast<RemoveFn>(mem::Base() + kRemove);
    return CallRemoveGuarded(fn, reinterpret_cast<void*>(ui), key) ? 1 : -1;
}

// ---------------------------------------------------------------- the subtitle owner
std::uintptr_t g_seen_ui = 0;  // the owner her own requests used (checked), the fallback
bool UiOk(std::uintptr_t ui) {
    const std::uintptr_t b = mem::Base();
    return ui && Q(ui) == b + kUiVtable && Q(ui + kUiHud) != 0;
}
std::uintptr_t FindUi() {
    const std::uintptr_t mgr = Q(mem::Base() + kPlayerMgr);
    std::int32_t n = 0;
    if (mgr && Rd(mgr + kMgrCount, n) && n > 0 && n <= 16) {
        std::uintptr_t players[16] = {};
        if (mem::Read(Q(mgr + kMgrPlayers), players, static_cast<std::size_t>(n) * 8))
            for (std::int32_t i = 0; i < n; ++i) {
                std::int32_t id = -1;
                if (!players[i] || !Rd(players[i] + kPlayerId, id) || id != 0) continue;
                const std::uintptr_t ui = Q(players[i] + kPlayerUi);
                if (UiOk(ui)) return ui;
                break;
            }
    }
    return UiOk(g_seen_ui) ? g_seen_ui : 0;
}

// ---------------------------------------------------------------- the fake text resources (game thread)
constexpr int kPool = 32;
struct Fake {
    alignas(16) std::uint8_t obj[0x40];
    std::uint8_t text[R::kMaxText + 16];
};
Fake g_pool[kPool];
double g_pool_last[kPool];
bool g_pool_init = false;

void* MakeFake(int slot, const std::uint8_t (&guid)[16], const std::uint8_t* text, std::uint16_t len) {
    Fake& f = g_pool[slot];
    std::memset(&f, 0, sizeof(f));
    const std::uintptr_t vt = mem::Base() + kLocVtable;
    std::memcpy(f.obj, &vt, 8);
    std::memcpy(f.obj + kLocGuid, guid, 16);
    const std::uint32_t ref = 0x100000;  // never 1 in the low 22 bits: the game's release never destroys it
    std::memcpy(f.obj + kLocRef, &ref, 4);
    const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(f.text);
    std::memcpy(f.obj + kLocText, &p, 8);
    std::memcpy(f.text, text, len);  // zero-padded after it
    std::memcpy(f.obj + kLocLen, &len, 2);
    f.obj[kLocModeOff] = R::kModeAlways;
    return f.obj;
}

// ---------------------------------------------------------------- state (game thread)
std::uint16_t g_tx_seq = 0;
std::uint32_t g_line_no = 0;
R::RateGate g_rate;
R::SentKeys g_sent;
R::SeenBook g_seen;
R::OnScreen g_screen;
std::uintptr_t g_screen_ui = 0;
std::uint32_t g_tx = 0, g_tx_removes = 0, g_tx_skipped = 0, g_tx_rate = 0, g_tx_fail = 0, g_tx_nopeer = 0;
std::uint32_t g_rx = 0, g_rx_removes = 0, g_rx_bad = 0, g_shown = 0, g_not_shown = 0, g_removed = 0, g_expired = 0, g_faults = 0, g_own = 0;
std::uint32_t g_why[static_cast<int>(R::Why::pool_busy) + 1] = {};
// the debug synthetic line (sub_relay 9, the host, hidden runs)
std::uint32_t g_syn_no = 0;
std::uint8_t g_syn_key[16] = {};
std::uint32_t g_syn_line = 0;
double g_syn_remove_at = 0;  // 0 none, -1 set on the next tick
double g_syn_secs = 8;
bool g_link_was_up = false;
double g_next_counts_ms = 0;
std::uint32_t g_counts_hash = 0;
// the debug test line
std::uint32_t g_test_no = 0;
std::uint8_t g_test_key[16] = {};
double g_test_remove_at = 0;  // 0 none, -1 set on the next tick (g_test_secs from then)
double g_test_secs = 4;
std::uintptr_t g_test_ui = 0;
double g_last_now = 0;  // the tick's clock (player_sync's now)
// Round 19 (B3, sub_stall_show): whether her cutscene state really plays something of her own (subrules::HerLive). Game thread.
bool g_stall_show = true;
double g_own_ms = -1;           // her game's last own subtitle request (GuestOwn; the tick's clock)
double g_rootless_since = -1;   // her rootless, unbound Cutscene state (kind 1) began, linked or not (the tick's clock; -1 none)
std::uint32_t g_stall_shown = 0;  // lines shown while her cutscene state played nothing of hers
bool GuidZero16(const std::uint8_t (&g)[16]) {
    for (std::uint8_t b : g)
        if (b) return false;
    return true;
}
// Her cutscene state's verdict now (subrules::HerLiveWhy); Live::none with no cutscene state. Game thread.
R::Live HerLiveNow(const scene::CutSync& cs, double now) {
    if (cs.kind == 0) return R::Live::none;
    R::LiveIn li;
    li.rule_on = g_stall_show;
    li.kind = cs.kind;
    li.root = !GuidZero16(cs.guid);
    li.bound = cs.bound;
    li.linked = cs.linked;
    li.now = now;
    li.own_ms = g_own_ms;
    li.rootless_since = g_rootless_since;
    if (g_stall_show && cs.kind == 1 && !li.root && !li.bound) {  // review fix (r19): linked or not
        const storyjump::FollowCopy fc = storyjump::FollowCopyView();
        li.copy_ms = fc.running ? fc.started_ms : -1;
    }
    return R::HerLiveWhy(li);
}

// Round 18: the text as UTF-8 (the r18 tester's Russian lines were mojibake through a byte-per-character decoder).
void Text(const std::uint8_t* b, std::size_t n, char* out, std::size_t cap) { R::TextForLog(b, n, out, cap); }


void GuidText(const std::uint8_t* g, char (&out)[37]) {
    std::snprintf(out, sizeof(out), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4], g[7],
                  g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

bool LinkUp() { return link::GetInfo().connected; }

void HostSend(const Rec& r, double now) {
    if (r.type == R::kTypeRemove) {
        std::uint32_t line = 0;
        if (!g_sent.Take(r.key, &line)) return;  // not a line we sent
        R::RemoveMsg m;
        m.seq = ++g_tx_seq;
        m.line_no = line;
        std::memcpy(m.key, r.key, 16);
        std::uint8_t b[R::kRemoveSize];
        const std::size_t n = R::EncodeRemove(m, b, sizeof(b));
        if (!n || !scene::PeerTakesSub() || !link::SendCombat(b, n)) {
            ++g_tx_fail;
            return;
        }
        ++g_tx_removes;
        Log("[sub] tx remove line %u", line);
        return;
    }
    if (!R::HostRelays(r.filtered != 0, r.text_len, r.mode)) {
        ++g_tx_skipped;
        return;
    }
    if (!scene::PeerTakesSub()) {
        ++g_tx_nopeer;
        return;
    }
    if (!g_rate.Take(now)) {
        ++g_tx_rate;
        Log("[sub] tx: a line over %d a second not sent", R::kMaxPerSecond);
        return;
    }
    R::ShowMsg m;
    m.seq = ++g_tx_seq;
    m.line_no = ++g_line_no;
    const scene::LocalCutView lc = scene::GetLocalCut();
    m.kind = static_cast<std::uint8_t>(lc.kind >= 0 && lc.kind <= 3 ? lc.kind : 0);
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    m.ctx = static_cast<std::uint8_t>(r.ctx | (((cur | req) & R::kGsCallingRadio) ? R::kCtxRadio : 0));
    m.mode = r.mode;
    m.p5 = r.p5, m.p6 = r.p6;
    std::memcpy(m.key, r.key, 16);
    std::memcpy(m.text_guid, r.text_guid, 16);
    std::memcpy(m.speaker_guid, r.speaker_guid, 16);
    m.text_len = r.text_len;
    m.speaker_len = r.speaker_len;
    std::memcpy(m.text, r.text, r.text_len);
    std::memcpy(m.speaker, r.speaker, r.speaker_len);
    std::uint8_t b[R::kMaxSize];
    const std::size_t n = R::EncodeShow(m, b, sizeof(b));
    char t[200], s[80], g[37];
    Text(m.text, m.text_len, t, sizeof(t));
    Text(m.speaker, m.speaker_len, s, sizeof(s));
    GuidText(m.text_guid, g);
    if (!n || !link::SendCombat(b, n)) {
        ++g_tx_fail;
        Log("[sub] tx line %u NOT sent (%s): \"%s\"", m.line_no, !n ? "encode failed" : "the reliable channel refused it", t);
        return;
    }
    ++g_tx;
    g_sent.Add(m.key, m.line_no);
    Log("[sub] tx line %u (%s%s, text %s, mode %u, %zu B): %s%s\"%s\"%s", m.line_no, R::KindText(m.kind, m.ctx),
        (m.kind && (m.ctx & R::kCtxRadio)) ? " + radio" : "", g, m.mode, n, s[0] ? s : "", s[0] ? ": " : "", t, (m.ctx & R::kCtxCut) ? " (cut)" : "");
}

void GuestOwn(const Rec& r, double now) {
    if (r.type != R::kTypeShow) return;
    ++g_own;
    g_own_ms = now;
    g_seen.Add(r.text_guid, now);
    if (UiOk(r.ui)) g_seen_ui = r.ui;
}

void RemoveLine(const std::uint8_t (&key)[16], std::uint32_t line, const char* why) {
    const int c = CallRemove(g_screen_ui ? g_screen_ui : FindUi(), key);
    if (c < 0) ++g_faults;
    Log("[sub] line %u removed (%s)%s", line, why, c > 0 ? "" : c == 0 ? ": NOT called (no subtitle owner)" : ": the removal FAULTED");
}

void GuestShow(const R::ShowMsg& m, double now) {
    ++g_rx;
    const scene::CutSync cs = scene::GetCutSync();
    const scene::View view = scene::GetView();
    std::uint64_t st = 0;
    std::uint32_t load = 0;
    game::ReadStopGates(&st, &load);
    const std::uintptr_t ui = g_checks_ok ? FindUi() : 0;
    if (!g_pool_init) {
        for (double& d : g_pool_last) d = -1;
        g_pool_init = true;
    }
    const int slot = R::PickSlot(g_pool_last, kPool, now);
    R::ShowIn in;
    in.text_len = m.text_len;
    in.mode = m.mode;
    in.host_kind = m.kind;
    in.radio = (m.ctx & R::kCtxRadio) != 0;
    in.held = view.hold;
    in.her_kind = cs.kind;
    // Round 19 (B3): a stalled rootless cutscene state of hers draws nothing: her_kind refuses only while something of hers plays
    R::Live live = R::Live::none;
    if (cs.kind != 0) {
        live = HerLiveNow(cs, now);
        in.her_live = live != R::Live::stalled;
    }
    in.dup = g_seen.Recent(m.text_guid, now);
    in.loading = load != 0;
    in.ui = ui != 0;
    in.slot = slot >= 0;
    R::Why why = R::Decide(in);
    char t[200], s[80];
    Text(m.text, m.text_len, t, sizeof(t));
    Text(m.speaker, m.speaker_len, s, sizeof(s));
    int called = 0;
    if (why == R::Why::shown) {
        void* fake = MakeFake(slot, m.text_guid, m.text, m.text_len);
        // p6 0: the line is in range whatever the host's distance was (the HUD compares it with its SubtitleMaxDist).
        called = pvoice::CallSubtitle(reinterpret_cast<void*>(ui), fake, nullptr, m.key, m.p5, 0);
        g_pool_last[slot] = now;
        if (called > 0) {
            ++g_shown;
            if (cs.kind != 0 && !in.her_live) ++g_stall_shown;
            g_screen.Add(m.key, m.line_no, now);
            g_screen_ui = ui;
        } else {
            ++g_faults;
            why = R::Why::no_ui;
        }
    }
    if (why != R::Why::shown) {
        ++g_not_shown;
        ++g_why[static_cast<int>(why)];
    }
    // round 19 (B3): a refusal for her cutscene names what of hers plays (sub_stall_show=1)
    char live_txt[72] = "";
    if (called <= 0 && why == R::Why::her_cut && g_stall_show) std::snprintf(live_txt, sizeof(live_txt), "; live: %s", R::LiveText(live));
    Log("[sub] rx %u: line %u (host: %s%s; seq %u) %s%s\"%s\"%s -> %s%s%s", g_rx, m.line_no, R::KindText(m.kind, m.ctx),
        (m.kind && (m.ctx & R::kCtxRadio)) ? " + radio" : "", m.seq, s[0] ? s : "", s[0] ? ": " : "", t, (m.ctx & R::kCtxCut) ? " (cut)" : "",
        called > 0 ? "shown in her game's own subtitles" : called < 0 ? "the subtitle request FAULTED: " : "not shown: ",
        called > 0 ? "" : R::WhyText(why), live_txt);
    if (called > 0)
        Log("[sub] line %u: her subtitle owner %p, text slot %d, %d line(s) up; held %d, her cutscene %d%s", m.line_no, reinterpret_cast<void*>(ui), slot,
            g_screen.Count(), view.hold ? 1 : 0, cs.kind, cs.kind != 0 && !in.her_live ? ", nothing of hers plays" : "");
}

void GuestRemove(const R::RemoveMsg& m) {
    ++g_rx_removes;
    std::uint32_t line = 0;
    if (!g_screen.Take(m.key, &line)) return;  // a line not shown here
    ++g_removed;
    RemoveLine(m.key, line, "the host's removal");
}

void LogCounts(const char* why) {
    std::uint64_t lrx = 0, ldrop = 0;
    link::SubCounts(&lrx, &ldrop);
    Log("[sub] %s: role %s, %s | observed %u requests, %u removals, %u ring drops | host: sent %u lines, %u removals; not sent: %u (his game "
        "dropped it / no text / never shown), %u (no guest taking SUB1), %u (rate), %u (the link) | guest: received %u lines, %u removals (link %llu "
        "in, %llu dropped, %u bad); shown %u, removed %u (+%u after 15 s), not shown %u (field %u, her cutscene %u, duplicate %u, loading %u, no "
        "path %u, pool %u, other %u), faults %u; her own requests %u; %d line(s) up; shown over her stalled cutscene state %u",
        why, g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo", g_on ? "on" : g_off, g_obs_seen.load(), g_obs_removes.load(), g_obs_dropped.load(), g_tx,
        g_tx_removes, g_tx_skipped, g_tx_nopeer, g_tx_rate, g_tx_fail, g_rx, g_rx_removes, static_cast<unsigned long long>(lrx),
        static_cast<unsigned long long>(ldrop), g_rx_bad, g_shown, g_removed, g_expired, g_not_shown, g_why[static_cast<int>(R::Why::field)],
        g_why[static_cast<int>(R::Why::her_cut)], g_why[static_cast<int>(R::Why::dup)], g_why[static_cast<int>(R::Why::loading)],
        g_why[static_cast<int>(R::Why::no_ui)], g_why[static_cast<int>(R::Why::pool_busy)],
        g_why[static_cast<int>(R::Why::empty)] + g_why[static_cast<int>(R::Why::never)], g_faults, g_own, g_screen.Count(), g_stall_shown);
    if (g_role == 2 && std::strcmp(why, "status") == 0) {  // review fix (r19): her cutscene state's verdict now (linked or not; sub_relay 0)
        const scene::CutSync cs = scene::GetCutSync();
        const double now = g_last_now;
        char age[48] = "";
        if (cs.kind == 1 && g_rootless_since >= 0) std::snprintf(age, sizeof(age), ", rootless %.1f s", (now - g_rootless_since) / 1000.0);
        Log("[sub] %s: her cutscene now: kind %d%s%s: %s", why, cs.kind, cs.linked ? ", linked" : "", age, R::LiveText(HerLiveNow(cs, now)));
    }
}

bool Check(bool ok, const char* what, const char** why) {
    if (!ok && !*why) *why = what;
    return ok;
}

void RunChecks() {
    const std::uintptr_t b = mem::Base();
    const char* why = nullptr;
    Check(pvoice::SubtitleCallable(), "the subtitle request 0x14361A6C0 (partner_voice's checks)", &why);
    Check(Q(b + kUiShowSlot) == b + kShow, "the owner's vtable slot 7 is not the request", &why);
    Check(Q(b + kLocVtable) == b + kLocRttiGet && mem::CodeMatches(b + kLocRttiGet, kLocRttiGetSig) && mem::RipTarget(b + kLocRttiGet, 3, 7) == b + kLocRtti,
          "LocalizedTextResource's vtable 0x143C1E730", &why);
    Check(mem::CodeMatches(b + kLocMode, kLocModeSig), "the text's mode getter 0x141DEBC10", &why);
    Check(mem::CodeMatches(b + kLocTextRead, kLocTextReadSig), "the text read 0x141DEBDBB (+0x20, +0x28)", &why);
    Check(mem::CodeMatches(b + kUiSite, kUiSiteSig) && mem::RipTarget(b + kUiSite, 3, 7) == b + kPlayerMgr, "the owner path 0x1430064C5 (the player manager)", &why);
    Check(mem::CodeMatches(b + kUiCall, kUiCallSig) && mem::RipTarget(b + kUiCall, 1, 5) == b + kPlayerFind, "the owner path 0x1430064D8 (player(0) +0xD0)", &why);
    Check(mem::CodeMatches(b + kPlayerFind, kPlayerFindSig), "player(i) 0x1423C60B0", &why);
    Check(Q(b + kUiRemoveSlot) == b + kRemove && mem::CodeMatches(b + kRemove, kRemoveSig) && mem::RipTarget(b + kRemoveMsgLea, 3, 7) == b + kRemoveMsgVtable,
          "the removal 0x143618BA0 (slot 8, MsgRemoveSubtitle)", &why);
    g_checks_ok = !why;
    if (why) Log("[sub] native subtitle path NOT usable: %s does not match; the relay is off (nothing is shown, no custom box)", why);
    else Log("[sub] native subtitle path: 9 byte checks ok (the request, LocalizedTextResource, the owner path, the removal)");
}

void InstallRemoveHook() {
    const std::uintptr_t b = mem::Base();
    void* target = reinterpret_cast<void*>(b + kRemove);
    MH_STATUS s = MH_CreateHook(target, reinterpret_cast<void*>(&H_Remove), reinterpret_cast<void**>(&o_remove));
    const MH_STATUS e = s == MH_OK ? MH_EnableHook(target) : s;
    if (e != MH_OK && s == MH_OK) MH_RemoveHook(target);
    g_remove_hooked = e == MH_OK;
    if (g_remove_hooked) Log("[sub] subtitle removal hook installed (ds.exe+0x%llX)", static_cast<unsigned long long>(kRemove));
    else Log("[sub] subtitle removal hook (ds.exe+0x%llX) NOT installed: %s; the guest's lines go after 15 s", static_cast<unsigned long long>(kRemove), MH_StatusToString(e));
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_dev = dev::Enabled();
    g_stall_show = cfg.sub_stall_show;
    const bool want = cfg.sub_relay && (((g_role == 1 || g_role == 2) && cfg.cutscene_sync) || g_dev);
    if (!want) {
        g_off = !cfg.sub_relay ? "off (sub_relay=0)" : !cfg.cutscene_sync ? "off (cutscene_sync=0)" : "off (not a host or guest)";
        if (g_role) Log("[sub] subtitle relay %s", g_off);
        return;
    }
    // review (round 39): partner_voice runs its byte checks (and sets SubtitleCallable) only when it installs the hook, which it
    // skips with voice_sync=0; ask for the hook first so its checks have run (once; the later call below is the same one)
    if (g_role == 1 || g_role == 2) pvoice::EnsureSubtitleHook();
    RunChecks();
    if (!g_checks_ok) {
        g_off = "off (a byte check failed)";
        return;
    }
    if (g_role == 1 || g_role == 2) {
        const bool hooked = pvoice::EnsureSubtitleHook();
        if (hooked) pvoice::SetSubtitleObserver(&Observe);
        if (g_role == 1) {
            if (!hooked) {
                g_off = "off (the subtitle hook is not installed)";
                Log("[sub] subtitle relay off: the host's subtitle hook is not installed (nothing to relay)");
                return;
            }
            InstallRemoveHook();
        }
        g_on = true;
        g_off = "on";
        Log("[sub] subtitle relay on (%s): %s", g_role == 1 ? "host" : "guest",
            g_role == 1 ? "each line his game shows goes to a guest taking SUB1 (with its removal)"
                        : "the host's lines are shown in her game's own subtitles (host in a cutscene, a movie or a radio call, or she is held)");
    } else {
        g_off = "solo (the test line only)";
        Log("[sub] subtitle relay: solo / dev tools: only the test line (action sub_relay 1)");
    }
}

bool Takes() noexcept { return g_on && (g_role == 1 || g_checks_ok); }

void Tick(double now_ms) noexcept {
    if (!g_checks_ok) return;
    g_last_now = now_ms;
    // her own (or his own) requests and removals
    Rec r;
    while (Pop(&r)) {
        if (!g_on) continue;
        if (g_role == 1) HostSend(r, now_ms);
        else if (g_role == 2) GuestOwn(r, now_ms);
    }
    if (g_on && g_role == 2) {
        // round 19 (B3): the age of her rootless, unbound Cutscene state (kind 1), before the host's lines are decided; review fix
        // (r19): linked or not (the presence stays linked through her real stall: subrules::kLinkedLiveMs bounds it)
        const scene::CutSync cs = scene::GetCutSync();
        const bool rootless = cs.kind == 1 && GuidZero16(cs.guid) && !cs.bound;
        if (!rootless) g_rootless_since = -1;
        else if (g_rootless_since < 0) g_rootless_since = now_ms;
        std::uint8_t b[link::kSubMax];
        std::size_t n = 0;
        std::uint32_t gen = 0;
        while (link::PopSub(b, sizeof(b), n, gen)) {
            const std::uint8_t type = R::TypeOf(b, n);
            if (type == R::kTypeShow) {
                static R::ShowMsg m;  // 400+ bytes: off the stack
                if (R::DecodeShow(b, n, m)) {
                    GuestShow(m, now_ms);
                    continue;
                }
            } else if (type == R::kTypeRemove) {
                R::RemoveMsg m;
                if (R::DecodeRemove(b, n, m)) {
                    GuestRemove(m);
                    continue;
                }
            }
            ++g_rx_bad;
            Log("[sub] rx: a bad SUB1 (%zu B) dropped", n);
        }
        // a line the host never removed, and every line when the link drops
        std::uint8_t key[16];
        std::uint32_t line = 0;
        while (g_screen.Expired(now_ms, key, &line) >= 0) {
            ++g_expired;
            RemoveLine(key, line, "no removal from the host in 15 s");
        }
        const bool up = LinkUp();
        if (g_link_was_up && !up)
            for (int i = 0; i < R::OnScreen::kN; ++i)
                if (g_screen.live[i]) {
                    g_screen.live[i] = false;
                    RemoveLine(g_screen.key[i], g_screen.line[i], "the link dropped");
                }
        g_link_was_up = up;
    }
    if (g_syn_remove_at < 0) g_syn_remove_at = now_ms + g_syn_secs * 1000.0;
    if (g_syn_remove_at > 0 && now_ms >= g_syn_remove_at) {
        g_syn_remove_at = 0;
        R::RemoveMsg m;
        m.seq = ++g_tx_seq;
        m.line_no = g_syn_line;
        std::memcpy(m.key, g_syn_key, 16);
        std::uint8_t b[R::kRemoveSize];
        const std::size_t n = R::EncodeRemove(m, b, sizeof(b));
        const bool sent = n && scene::PeerTakesSub() && link::SendCombat(b, n);
        Log("[sub] synthetic line %u: remove %s", g_syn_line, sent ? "sent" : "NOT sent");
    }
    if (g_test_remove_at < 0) g_test_remove_at = now_ms + g_test_secs * 1000.0;
    if (g_test_remove_at > 0 && now_ms >= g_test_remove_at) {
        g_test_remove_at = 0;
        const int c = CallRemove(g_test_ui, g_test_key);
        Log("[sub] test line #%u removed%s", g_test_no, c > 0 ? "" : ": the removal was NOT called or faulted");
    }
    if (g_on && now_ms >= g_next_counts_ms) {
        g_next_counts_ms = now_ms + 30000;
        const std::uint32_t h = g_obs_seen.load() * 31u + g_tx * 17u + g_rx * 7u + g_shown * 3u + g_removed + g_expired * 5u;
        if (h != g_counts_hash) {
            g_counts_hash = h;
            LogCounts("counts");
        }
    }
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        LogCounts("status");
        std::snprintf(msg, cap, "sub relay %s: sent %u, received %u, shown %u, not shown %u", g_on ? "on" : g_off, g_tx, g_rx, g_shown, g_not_shown);
        return true;
    }
    if (op == 1) {
        if (!g_dev) return std::snprintf(msg, cap, "sub_relay 1: dev tools only (dev_tools=1 or a hidden run)"), false;
        if (!g_checks_ok) return std::snprintf(msg, cap, "sub_relay 1: the native path is off (%s)", g_off), false;
        const std::uintptr_t ui = FindUi();
        if (!ui) return std::snprintf(msg, cap, "sub_relay 1: no subtitle owner (player 0 +0xD0) yet"), false;
        if (!g_pool_init) {
            for (double& d : g_pool_last) d = -1;
            g_pool_init = true;
        }
        const double now = g_last_now;
        const int slot = R::PickSlot(g_pool_last, kPool, now);
        if (slot < 0) return std::snprintf(msg, cap, "sub_relay 1: every text slot is in use"), false;
        if (g_test_remove_at != 0) CallRemove(g_test_ui, g_test_key);  // the previous test line
        ++g_test_no;
        char line[96];
        const int len = std::snprintf(line, sizeof(line), "Stranded Together: subtitle test #%u", g_test_no);
        std::uint8_t guid[16] = {0x53, 0x54, 0x53, 0x55, 0x42};  // "STSUB": never a real text's GUID
        guid[15] = static_cast<std::uint8_t>(g_test_no);
        std::memset(g_test_key, 0, 16);
        std::memcpy(g_test_key, "STSUBTEST", 9);
        g_test_key[15] = static_cast<std::uint8_t>(g_test_no);
        void* fake = MakeFake(slot, guid, reinterpret_cast<const std::uint8_t*>(line), static_cast<std::uint16_t>(len));
        const float dur = 3.0f;
        std::uint32_t p5 = 0;
        std::memcpy(&p5, &dur, 4);
        const int c = pvoice::CallSubtitle(reinterpret_cast<void*>(ui), fake, nullptr, g_test_key, p5, 0);
        g_pool_last[slot] = now;
        const double secs = v[1] > 0 && v[1] < 60 ? v[1] : 4.0;
        g_test_remove_at = 0;
        if (c > 0) {
            g_test_ui = ui;
            g_test_secs = secs;
            g_test_remove_at = -1;  // the removal is timed on the tick's clock from the next tick
        }
        Log("[sub] test line #%u \"%s\" -> %s (owner %p, text slot %d; removed after %.0f s)", g_test_no, line,
            c > 0 ? "shown in this game's own subtitles" : c < 0 ? "the subtitle request FAULTED" : "NOT called", reinterpret_cast<void*>(ui), slot, secs);
        return std::snprintf(msg, cap, "sub_relay 1: test line #%u %s", g_test_no, c > 0 ? "shown" : "failed"), c > 0;
    }
    if (op == 9) {
        // Round 18 (B3b): one synthetic SUB1 to the guest, a short Kana + Han text as a Japanese host's cutscene line (hidden runs,
        // the host): the screenshot of how her game draws it (critique C11; run 20261219-204028: glyphs in an English game).
        if (!automation::Enabled()) return std::snprintf(msg, cap, "sub_relay 9: hidden runs only"), false;
        if (g_role != 1 || !g_on) return std::snprintf(msg, cap, "sub_relay 9: the host with the relay on only (%s)", g_off), false;
        if (!scene::PeerTakesSub()) return std::snprintf(msg, cap, "sub_relay 9: the guest does not take SUB1"), false;
        R::ShowMsg m;
        m.seq = ++g_tx_seq;
        m.line_no = ++g_line_no;
        m.kind = 1;  // a cutscene of the host's (the guest shows it unless her own game is in one)
        m.mode = R::kModeAlways;
        const float dur = 6.0f;
        std::memcpy(&m.p5, &dur, 4);
        ++g_syn_no;
        std::memcpy(m.key, "STSUBSYN", 8);
        m.key[15] = static_cast<std::uint8_t>(g_syn_no);
        std::memcpy(m.text_guid, "STSUBKANA", 9);  // never a real text's GUID
        m.text_guid[15] = static_cast<std::uint8_t>(g_syn_no);
        char text[96];
        // "サムです。テストの字幕" (Katakana / Hiragana: the Japanese font) + the number
        const int len = std::snprintf(text, sizeof(text), "\xE3\x82\xB5\xE3\x83\xA0\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82\xE3\x83\x86"
                                                          "\xE3\x82\xB9\xE3\x83\x88\xE3\x81\xAE\xE5\xAD\x97\xE5\xB9\x95 #%u", g_syn_no);
        m.text_len = static_cast<std::uint16_t>(len > 0 && len < static_cast<int>(R::kMaxText) ? len : 0);
        std::memcpy(m.text, text, m.text_len);
        std::uint8_t b[R::kMaxSize];
        const std::size_t n = R::EncodeShow(m, b, sizeof(b));
        const bool sent = n && link::SendCombat(b, n);
        char t[200];
        Text(m.text, m.text_len, t, sizeof(t));
        g_syn_line = m.line_no;
        std::memcpy(g_syn_key, m.key, 16);
        g_syn_secs = v[1] > 0 && v[1] < 60 ? v[1] : 8.0;
        g_syn_remove_at = sent ? -1 : 0;
        if (sent) ++g_tx;
        Log("[sub] synthetic line %u (cutscene, Kana, %zu B): \"%s\" %s (removed after %.0f s)", m.line_no, n, t, sent ? "sent" : "NOT sent", g_syn_secs);
        return std::snprintf(msg, cap, "sub_relay 9: synthetic line %u %s", m.line_no, sent ? "sent" : "not sent"), sent;
    }
    std::snprintf(msg, cap, "ops: 0 status; 1 [s] a test line in this game's own subtitles (dev tools); 9 [s] the host: a synthetic Kana line to the guest (hidden runs)");
    return false;
}

}  // namespace st::subrelay
