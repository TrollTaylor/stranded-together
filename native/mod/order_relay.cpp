// Round 39 (M5 G40 phase 1): the host's orders relayed to the guest (ORD1). See order_relay.hpp; the pure part (ORD1, the lines,
// round 40's done list, track mirror and order notices) is order_rules.hpp, unit-tested in tests/order_rules_tests.cpp.
#include "order_relay.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "cargo_rules.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "order_rules.hpp"
#include "order_timers.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "story_state.hpp"

namespace st::orders {
namespace {
namespace mem = partner::mem;
namespace R = orderrules;
static_assert(R::kMaxSize <= link::kOrdersMax, "an ORD1 must fit the link's channel 6 queue");

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the baggage manager (actor_census.cpp's sites and fields)
// [0x147BF4968]: DSBaggage2 pieces at +0x20 + i * 0x240 (7832 slots: the array ends at +0x44D620); a piece: +0x21 in use,
// +0x28 the DSGameBaggageListItem (its NameCode at +0x34), +0x80 == 1 held by Sam (the holder's kind byte), +0xB0 the order
// (DSBaggage2_GetMissionId 0x141FFF050).
constexpr std::uintptr_t kBagMgrGlobal = 0x147BF4968, kBagAddTemp = 0x142CD1380, kBagEnd = 0x142CA898B, kBagPlaceHeld = 0x142CD9107,
                         kBagMission = 0x141FFF050;
constexpr std::uintptr_t kBagArray = 0x20, kBagStride = 0x240, kBagUse = 0x21, kBagItem = 0x28, kBagHeld = 0x80, kBagMissionOff = 0xB0;
constexpr unsigned kBagMax = 7832;
constexpr std::uintptr_t kListCode = 0x34, kListAttr = 0x3A;  // +0x3A attribute, +0x3B case, +0x3C contents (cargo_rules.hpp)
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kBagAddTemp,   "40 53 48 83 EC 20 48 8B 1D DB 35 F2 04 81 E1 FF FF 1F 00 8B C1 81 F9 FF FF 1F 00 74 30 25 FF 1F 00 00 48 8D 04 C0 48 C1 E0 06 "
                    "80 7C 18 41 00 74 1C 48 8D 53 20 48 03 D0", "baggage array (+0x20, 0x240 each, +0x21 in use)"},
    {kBagPlaceHeld, "80 BB 80 00 00 00 01 75 2D 40 84 ED 74 76 48 8B 83 90 00 00 00 0F B6 48 01", "place step: +0x80 held"},
    {kBagMission,   "48 8B 81 B0 00 00 00 C3", "DSBaggage2_GetMissionId (+0xB0)"},
    {kBagEnd,       "49 63 88 20 D6 44 00 49 8D 98 30 D6 44 00", "baggage array end (+0x44D620)"},
};
// clang-format on

// ---------------------------------------------------------------- round 40: the order list's show / hide (verified in Ghidra)
// The hidden getter 0x1433423D0 (DSMissionInfo +0x30 bit 19) is what the host reads (directly: the bytes prove the bit). The
// setter 0x143344CE0(info, bool hide) sets / clears the bit and, when the order's 'hidden or not active' changes, refreshes the
// destination markers through 0x1433E1270(DSMissionSystem [+8] + 0x10, info) (its global read checked, its JMP's target and
// that function's start checked). Its two callers are the cuff order list's toggle (0x1431F9D10: the selected order, kind
// byte +0x46 not 0 and +0x30 bit 4 clear) and the HUD's own order display (0x14281B110: a show); neither holds a UI lock
// around it, the refresh takes its own SRW lock: the guest calls it on the game thread like they do. The marker count for the
// log: the marker manager [0x147BFD940] (dev_tools.cpp's map markers) +0x5EF8 (50 x 0x50: +0x2C bit 0 active, +0x2D type, 9
// a destination).
constexpr std::uintptr_t kHiddenGet = 0x1433423D0, kHiddenSet = 0x143344CE0, kMarkRefresh = 0x1433E1270;
constexpr std::uintptr_t kSetMsLoad = 0x143344D60, kSetRefreshJmp = 0x143344D79;
constexpr std::uintptr_t kMissionSystem = 0x147C0AFF8;
constexpr std::uintptr_t kMkGlobal = 0x147BFD940, kMkAccessorLoad = 0x142F400A9, kMkPool = 0x5EF8, kMkEntry = 0x50;
constexpr int kMkSlots = 50;
constexpr std::uint8_t kMkDestination = 9;
// clang-format off
constexpr Site kTrackSites[] = {
    {kHiddenGet,   "8B 41 30 C1 E8 13 24 01 C3", "the hidden getter (+0x30 bit 19)"},
    {kHiddenSet,   "44 8B 41 30 44 0F B6 CA 41 8B C0 48 8B D1 C1 E8 13 41 BA 00 02 00 00 41 BB FF FD 00 00 A8 01 75 1B 0F B7 41 2C 66 41 2B C2 "
                   "66 41 85 C3 74 0D 41 F7 C0 00 80 01 00 75 04 32 C9 EB 02 B1 01 41 8B C0 41 0F BA E8 13 0F BA F0 13 45 84 C9 44 0F 44 C0 "
                   "41 8B C0 44 89 42 30 C1 E8 13 A8 01 75 1B 0F B7 42 2C 66 41 2B C2 66 41 85 C3 74 0D 41 F7 C0 00 80 01 00 75 04 32 C0 EB "
                   "02 B0 01 3A C1 74 1E 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 12 48 8B 48 08 48 85 C9 74 09 48 83 C1 10 E9 ?? ?? ?? ?? C3",
                   "the hidden setter (+0x30 bit 19, the marker refresh)"},
    {kMarkRefresh, "48 85 D2 74 53 48 89 5C 24 18 57 48 83 EC 20 48 8B 02 48 8B DA 48 8B F9 48 85 C0 74 0F 80 78 46 01 75 09 F7 40 74 00 00 40 00 "
                   "75 22 48 8D 4A 10", "the destination marker refresh"},
};
constexpr Site kMkSites[] = {
    {0x142F40090, "48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B", "marker manager accessor"},
    {0x142F22D00, "48 89 5C 24 08 48 89 74 24 10 57 41 56 41 57 48 83 EC 20 43 8D 04 80 48 8B F1 48 8B 89 F8 5E 00 00 41 8D 04 41 48 98",
                  "marker pool (+0x5EF8)"},
    {0x142F36783, "44 0F B6 43 2C 41 80 E0 01 74 0F 80 7B 2D 06 75 09 48 8B 07 48 39 43 20", "marker entry (+0x2C active, +0x2D type)"},
};
// clang-format on

// ---------------------------------------------------------------- state (game thread)
constexpr double kReadMs = 1000.0;     // the host's read (and beat) period

bool g_on = false;
int g_role = 0;  // 1 host, 2 guest
bool g_checked = false, g_pieces_ok = false;
// Round 40: the hidden bit read (both), the setter (the guest's mirror, the test op), the marker count; the switch.
bool g_hidden_ok = false, g_setter_ok = false, g_markers_ok = false;
bool g_mirror = false;  // order_track_mirror=1 on a host_save=1 guest (R::MirrorGate)
bool g_notices_on = false;  // a host_save=1 guest (R::NoticeGate)
R::GuestOrderGate g_mirror_gate = R::GuestOrderGate::off_not_guest, g_notice_gate = R::GuestOrderGate::off_not_guest;
bool g_dev = false;     // dev_tools=1 or a hidden run (the test op)

// The host.
double g_next_read = 0, g_last_send = 0;
bool g_peer = false, g_peer_logged = false;
R::Msg g_cur, g_sent;
bool g_have_cur = false, g_have_sent = false, g_sent_logged = false;
std::uint16_t g_seq = 0;
unsigned g_sends = 0, g_send_fails = 0;
std::uintptr_t g_li_vt[8] = {};
bool g_li_ok[8] = {};
unsigned g_li_n = 0;
R::DoneTrack g_done;  // round 40: the orders that left his list, asked about until completed (kFlagDone)

// The guest.
std::uint32_t g_gen = 0;
R::Msg g_rx;
bool g_have_rx = false;
bool g_prog_logged = false;   // round 39 (G44): the host's world progress logged (once per change)
bool g_timers_logged = false; // round 39 (G46): the host's timers logged (once per change)
double g_rx_ms = 0;
unsigned g_rx_count = 0, g_rx_bad = 0;
struct Name {
    std::uint32_t id = 0;
    bool found = false, logged = false;
    double next_try = 0;
    char text[120] = {};
};
constexpr unsigned kNames = 16;
Name g_names[kNames];
unsigned g_name_n = 0;
double g_next_names = 0;
// Round 40: her order list follows his (order_track_mirror) and his order changes in her info log.
constexpr double kTrackMs = 500.0, kRecountMs = 2000.0;
double g_next_track = 0;
R::TrackMemo g_memo[R::kMaxOrders];
struct TrackSeen {  // the last outcome logged per order (a line on a change only)
    std::uint32_t id = 0;
    R::TrackAct act = R::TrackAct::none;
};
TrackSeen g_track_seen[R::kMaxOrders];
unsigned g_track_sets = 0, g_track_faults = 0;
double g_recount_at = 0;
int g_recount_was = -1;
std::uint32_t g_recount_id = 0;
R::NoticeBook g_book;  // lives as long as the game: a reconnect or a reload posts nothing twice
unsigned g_notices = 0;
// Round 40 (M6 G51-G53): the host's story cargo (body bags, bombs, living cargo) his Sam carried (kFlagCargo), and what the
// guest heard of it (a line per change; a gone body bag or bomb: her notice, once per piece for the game's life).
R::CargoTrack g_cargo_track;
R::CargoHeard g_cargo_heard;
unsigned g_cargo_notices = 0;

void Check() {
    if (g_checked) return;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[orders] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    ++total;
    if (mem::RipTarget(A(kBagAddTemp + 6), 3, 7) == A(kBagMgrGlobal)) ++ok;
    else Log("[orders] byte check FAILED: the baggage array names the baggage manager global");
    g_pieces_ok = ok == total;
    Log("[orders] %s: %d/%d byte checks ok; the order pieces Sam carries %s", g_role == 2 ? "guest" : "host", ok, total,
        g_pieces_ok ? "are read" : "are NOT read (this game build differs)");
    // Round 40: the order list's show / hide
    int tok = 0, ttot = 0;
    bool get_ok = false, set_ok = true;
    for (const Site& s : kTrackSites) {
        ++ttot;
        const bool m = mem::CodeMatches(A(s.va), s.sig);
        if (m) ++tok;
        else Log("[orders] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
        if (s.va == kHiddenGet) get_ok = m;
        else set_ok = set_ok && m;
    }
    ++ttot;
    if (mem::RipTarget(A(kSetMsLoad), 3, 7) == A(kMissionSystem)) ++tok;
    else {
        set_ok = false;
        Log("[orders] byte check FAILED: the hidden setter names the DSMissionSystem global");
    }
    ++ttot;
    if (mem::RipTarget(A(kSetRefreshJmp), 1, 5) == A(kMarkRefresh)) ++tok;
    else {
        set_ok = false;
        Log("[orders] byte check FAILED: the hidden setter jumps to the marker refresh");
    }
    int mok = 0, mtot = 0;
    for (const Site& s : kMkSites) {
        ++mtot;
        if (mem::CodeMatches(A(s.va), s.sig)) ++mok;
        else Log("[orders] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    ++mtot;
    if (mem::RipTarget(A(kMkAccessorLoad), 3, 7) == A(kMkGlobal)) ++mok;
    else Log("[orders] byte check FAILED: the marker manager accessor names its global");
    g_hidden_ok = get_ok;
    g_setter_ok = get_ok && set_ok;
    g_markers_ok = mok == mtot;
    Log("[orders] %s: order list show / hide: %d/%d byte checks ok; the hidden bit %s, the setter %s%s; destination marker count "
        "%s (%d/%d)",
        g_role == 2 ? "guest" : "host", tok, ttot, g_hidden_ok ? "read" : "NOT read", g_setter_ok ? "on" : "OFF",
        g_role == 2 ? (!g_mirror ? (g_mirror_gate == R::GuestOrderGate::off_own_save ? " (the mirror is off: host_save=0)" : " (order_track_mirror=0)")
                                 : g_setter_ok ? " (her orders follow his)" : " (her orders do NOT follow his)")
                    : "",
        g_markers_ok ? "on" : "OFF", mok, mtot);
}

// ---------------------------------------------------------------- round 40: the hidden setter and the marker count
bool CallSetHidden(std::uintptr_t info, bool hide) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(A(kHiddenSet))(info, hide);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The active destination markers (type 9) in the marker manager's pool; -1 when not read.
int DestinationMarkers() {
    if (!g_markers_ok) return -1;
    const std::uintptr_t mgr = mem::Q(A(kMkGlobal));
    const std::uintptr_t pool = mgr ? mem::Q(mgr + kMkPool) : 0;
    if (!pool) return -1;
    static std::uint8_t buf[kMkSlots * kMkEntry];
    if (!mem::Read(pool, buf, sizeof(buf))) return -1;
    int n = 0;
    for (int i = 0; i < kMkSlots; ++i) {
        const std::uint8_t* e = buf + kMkEntry * i;
        if ((e[0x2C] & 1) && e[0x2D] == kMkDestination) ++n;
    }
    return n;
}
// The game's setter on this game's copy of order `id`, after the checks the cuff makes (in progress; a hide only for an order
// the cuff hides). `why` says what stopped it. The setter's fault turns the setter off (one line).
bool SetHidden(std::uint32_t id, bool hide, std::uint32_t* before, std::uint32_t* after, const char** why) {
    *why = nullptr;
    if (!g_setter_ok) return *why = "the setter's byte checks failed", false;
    story::InfoView v;
    if (!story::MissionInfoOf(id, &v)) return *why = "no such order in this world", false;
    if (before) *before = v.flags;
    if (v.state != storyrules::kStateProgress) return *why = "not in progress in this game", false;
    if (hide && (!v.res_read || v.res_kind == 0 || (v.flags & R::kInfoNoToggleBit))) return *why = "not an order the cuff hides", false;
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    std::uint32_t f = 0;
    if (!ms || !mem::Rd(v.info + 0x30, f)) return *why = "the mission system is not there", false;
    if (!CallSetHidden(v.info, hide)) {
        g_setter_ok = false;
        ++g_track_faults;
        Log("[orders] the hidden setter faulted (id %u): the order list's show / hide is OFF for this run", static_cast<unsigned>(id));
        return *why = "the setter faulted (now off)", false;
    }
    if (after) {
        *after = 0;
        mem::Rd(v.info + 0x30, *after);
    }
    return true;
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

// Round 40 (M6 G51-G53): a piece's story cargo kind from its list item (attribute 0, cargorules::StoryOf case / contents); 0 none.
std::uint8_t StoryKind(std::uintptr_t li, std::uint32_t* code) {
    std::uint8_t f[3] = {};
    if (!ListItemOk(li) || !mem::Read(li + kListAttr, f, sizeof(f)) || f[0] != 0) return 0;
    const cargorules::Story k = cargorules::StoryOf(f[1], f[2]);
    if (k == cargorules::Story::none) return 0;
    if (code) mem::Rd(li + kListCode, *code);
    return static_cast<std::uint8_t>(k);  // R::CargoKind has cargorules::Story's numbers
}

// The order pieces Sam holds (+0x80 == 1 and an order): into m (sorted), flags kFlagPieces / kFlagPiecesCut. Round 40 (M6):
// with `seen`, also the story cargo pieces Sam holds (any order or none) and those the cargo track follows (held or not).
void ReadPieces(R::Msg& m, R::CargoSeen* seen = nullptr, int* n_seen = nullptr, int seen_cap = 0) {
    static_assert(static_cast<int>(cargorules::Story::body_bag) == R::kCargoBodyBag && static_cast<int>(cargorules::Story::bomb) == R::kCargoBomb &&
                      static_cast<int>(cargorules::Story::living) == R::kCargoLiving,
                  "ORD1's cargo kinds are cargorules::Story's");
    if (n_seen) *n_seen = 0;
    m.n_pieces = 0;
    m.flags = static_cast<std::uint8_t>(m.flags & ~(R::kFlagPieces | R::kFlagPiecesCut));
    if (!g_pieces_ok) return;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    if (!mgr) return;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kBagStride];
    bool cut = false, any_read = false;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kBagArray + kBagStride * base, buf, kBagStride * cnt)) continue;
        any_read = true;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kBagStride * j;
            if (!b[kBagUse]) continue;
            const unsigned idx = base + j;
            bool tracked = false;
            if (seen && b[kBagHeld] != 1)
                for (int t = 0; t < g_cargo_track.n && !tracked; ++t)
                    tracked = g_cargo_track.e[t].gone_ms <= 0 && g_cargo_track.e[t].c.index == idx;
            if (b[kBagHeld] != 1 && !tracked) continue;
            std::uint64_t mission = 0;
            std::uintptr_t li = 0;
            std::memcpy(&mission, b + kBagMissionOff, 8);
            std::memcpy(&li, b + kBagItem, 8);
            if (seen && n_seen && *n_seen < seen_cap) {
                std::uint32_t scode = 0;
                if (const std::uint8_t k = StoryKind(li, &scode); k && scode) {
                    R::CargoSeen& x = seen[(*n_seen)++];
                    x.code = scode;
                    x.mission = mission ? R::PieceMissionId(mission) : 0;
                    x.index = static_cast<std::uint16_t>(idx);
                    x.kind = k;
                    x.held = b[kBagHeld] == 1;
                }
            }
            if (b[kBagHeld] != 1 || !mission) continue;
            std::uint32_t code = 0;
            if (ListItemOk(li)) mem::Rd(li + kListCode, code);
            if (!R::AddPiece(m, code, R::PieceMissionId(mission))) cut = true;
        }
    }
    if (any_read) m.flags |= R::kFlagPieces;
    if (cut) m.flags |= R::kFlagPiecesCut;
}

void HostTick(double now) {
    const bool peer = scene::PeerTakesOrders();
    if (peer != g_peer) {
        g_peer = peer;
        if (peer) Log("[orders] host: the guest takes ORD1: sending the host's orders (1 Hz and on a change)");
        else if (g_peer_logged) Log("[orders] host: the guest no longer takes ORD1 (the link or her HELLO went away)");
        g_peer_logged = true;
        g_have_sent = false;  // a new partner hears the whole list at once
        g_next_read = 0;
    }
    if (static std::uint32_t s_epoch = 0; s_epoch != scene::StateEpoch()) {  // more than two players: a guest begins to listen
        s_epoch = scene::StateEpoch();
        g_have_sent = false;
        g_next_read = 0;
    }
    if (now < g_next_read) return;
    g_next_read = now + (g_peer ? kReadMs : 5 * kReadMs);  // without a partner that takes ORD1: the host's own log only
    Check();
    R::Msg m;
    storyrules::Summary s;
    if (story::ReadNow(&s)) R::FromSummary(m, s);
    else R::FromSummary(m, storyrules::Summary{});
    // Round 40 (M6 G51-G53): with the pieces, the story cargo his Sam carries (and the pieces the track follows).
    R::CargoSeen seen[32];
    int n_seen = 0;
    if (m.flags & R::kFlagStory) ReadPieces(m, seen, &n_seen, 32);
    // Round 39 (G42): the host's story follow waits for his save (an order edge armed it): the guest's banner says so.
    if (coop::StoryFollowWaiting()) m.flags |= R::kFlagFollowWait;
    // Round 39 (G44): his world progress (the connection levels, the Q-pid units): the guest's story follow verify compares it.
    if (m.flags & R::kFlagStory) {
        storyrules::Progress pr;
        if (story::ReadProgress(&pr) && pr.valid) {
            m.flags |= R::kFlagProgress;
            m.progress_crc = pr.crc;
            m.stars = R::Clamp16(pr.stars);
            m.joined = R::Clamp16(pr.joined);
        }
    }
    // Round 39 (G46): his order timers (the mission event timers, the scene count timers): the guest's log and hold read them.
    if (m.flags & R::kFlagStory) ordertimers::Read(m);
    // Round 40: each order's hidden bit (his cuff's show / hide: her order list follows it) and the orders he just completed.
    if ((m.flags & R::kFlagStory) && g_hidden_ok)
        for (int i = 0; i < m.n_orders; ++i) {
            story::InfoView v;
            if (!story::MissionInfoOf(m.orders[i].id, &v)) continue;
            m.orders[i].hidden_read = true;
            m.orders[i].hidden = R::InfoHidden(v.flags);
        }
    if (R::DoneStep(g_done, m, now) > R::kDoneBurst) Log("[orders] host: several orders left the list at once (a load): no completion sent");
    {
        std::uint32_t ask[R::DoneTrack::kSlots];
        const int k = R::DonePending(g_done, ask, R::DoneTrack::kSlots);
        for (int i = 0; i < k; ++i) {
            story::InfoView v;
            if (!story::MissionInfoOf(ask[i], &v) || v.order_state != storyrules::kOrderCompleted) continue;
            if (R::DoneMark(g_done, ask[i], now))
                Log("[orders] host: id %u left the list completed: ORD1 tells the guest for %.0f s", static_cast<unsigned>(ask[i]),
                    R::kDoneKeepMs / 1000.0);
        }
    }
    R::DoneFill(g_done, m);
    // Round 40 (M6 G51-G53): his story cargo (carried, put down, gone): a gone body bag or bomb is the guest's 'disposed' line.
    if (g_pieces_ok) {
        const int went = R::CargoStep(g_cargo_track, seen, n_seen, (m.flags & R::kFlagStory) != 0 && (m.flags & R::kFlagPieces) != 0, now);
        if (went > 0) Log("[orders] host: %d story cargo piece(s) gone from the baggage array: ORD1 tells the guest for %.0f s", went, R::kCargoKeepMs / 1000.0);
        R::CargoFill(g_cargo_track, m, true);
    }
    if ((m.flags & R::kFlagCargo) && (!g_have_cur || !R::SameCargo(m, g_cur))) {
        char cc[400];
        R::FormatCargo(m, cc, sizeof(cc));
        Log("[orders] host's own story cargo: %s%s", cc, scene::PeerTakesCargo() || !g_peer ? "" : " (the guest's build does not take it: not sent)");
    }
    if ((m.flags & R::kFlagFollowWait) != (g_have_cur ? (g_cur.flags & R::kFlagFollowWait) : 0))
        Log("[orders] host: %s", (m.flags & R::kFlagFollowWait) ? "the story follow waits for your save: ORD1 tells the guest"
                                                                 : "the story follow no longer waits for your save");
    const bool changed = !g_have_cur || !R::SameContent(m, g_cur);
    const bool prog_changed = (m.flags & R::kFlagProgress) && (!g_have_cur || !R::SameProgress(m, g_cur));
    const bool timers_changed = (m.flags & R::kFlagTimers) && (!g_have_cur || !R::SameTimers(m, g_cur));
    g_cur = m;
    g_have_cur = true;
    if (changed) {
        char o[320], p[400];
        R::FormatOrders(m, o, sizeof(o));
        R::FormatPieces(m, p, sizeof(p));
        Log("[orders] host's own: %s; pieces Sam carries: %s", o, p);
        if (prog_changed)
            Log("[orders] host's own world progress: crc 0x%08X, %u stars, %u Q-pid units joined", m.progress_crc, m.stars, m.joined);
        if (timers_changed) {
            char tt[400];
            R::FormatTimers(m, tt, sizeof(tt));
            Log("[orders] host's own timers: %s", tt);
        }
    }
    if (!g_peer) return;
    if (!scene::PeerTakesCargo()) R::CargoFill(g_cargo_track, m, false);  // an older guest refuses the flag
    const bool news = !g_have_sent || !R::SameContent(m, g_sent);
    if (!R::SendDue(static_cast<std::uint64_t>(now), static_cast<std::uint64_t>(g_last_send), news)) return;
    m.seq = ++g_seq;
    std::uint8_t b[R::kMaxSize];
    const std::size_t n = R::Encode(m, b, sizeof(b));
    if (!n || !link::SendCombat(b, n)) {
        if (++g_send_fails == 1 || g_send_fails % 60 == 0) Log("[orders] host: ORD1 not sent (%u so far)", g_send_fails);
        return;
    }
    g_last_send = now;
    ++g_sends;
    if (news || !g_sent_logged) {
        char o[320];
        R::FormatOrders(m, o, sizeof(o));
        Log("[orders] host: sent ORD1 #%u (%zu bytes): %s; %d piece(s)", static_cast<unsigned>(m.seq), n, o, m.n_pieces);
        g_sent_logged = true;
    }
    g_sent = m;
    g_have_sent = true;
}

// The guest: the order's name in her own game (cached; looked up while she is in a world, again every 2 s until found: right
// after the load the name's text may not be there yet, run 20261204-042915).
const char* NameOf(std::uint32_t id, bool in_world, double now) {
    Name* n = nullptr;
    for (unsigned i = 0; i < g_name_n && !n; ++i)
        if (g_names[i].id == id) n = &g_names[i];
    if (!n) {
        n = &g_names[g_name_n < kNames ? g_name_n++ : id % kNames];  // full: reuse a slot (a cache, nothing more)
        *n = Name{};
        n->id = id;
    }
    if (!n->found && in_world && now >= n->next_try) {
        n->next_try = now + 2000.0;
        n->found = story::MissionName(id, n->text, sizeof(n->text));
        if (n->found) Log("[orders] guest: the name of id %u: \"%s\"", static_cast<unsigned>(id), n->text);
        else if (!n->logged) Log("[orders] guest: no name for id %u in this game yet (shown by its id)", static_cast<unsigned>(id));
        n->logged = true;
        if (!n->found) n->text[0] = 0;
    }
    return n->text;
}

// The guest: the names of the host's orders in her own game, for her log only (round 39 G40; the panel that showed them was
// removed at the user's request: native UI only, docs/coop-session.md).
void LogNames(double now, bool in_world) {
    if (!g_have_rx || !in_world) return;
    for (int i = 0; i < g_rx.n_orders && i < R::kMaxOrders; ++i) NameOf(g_rx.orders[i].id, in_world, now);
}

// Round 40: the host's order changes as the game's own info-log lines (order_rules.hpp NoticeStep): 'Order undertaken:
// "<name>."' for an order newly in his list, 'Order completed: "<name>."' for one in his done list she saw running. The name is
// her game's (her language); "Order N" until it is found.
void NoticeTick(double now, bool in_world) {
    if (!g_notices_on) return;  // a host_save=0 guest: his orders are not hers (R::NoticeGate, logged at Install)
    if (!g_have_rx || !R::Fresh(static_cast<std::uint64_t>(now), static_cast<std::uint64_t>(g_rx_ms))) return;
    const R::NoticeOut o = R::NoticeStep(g_book, g_rx, in_world);
    if (o.baseline) {
        char t[320];
        R::FormatOrders(g_rx, t, sizeof(t));
        Log("[orders] guest: order notices on: the host's orders already running are not posted (%s)", t);
    }
    if (o.skipped) Log("[orders] guest: %d orders new at once (a load): no notice for them", o.skipped);
    auto post = [&](std::uint32_t item, const char* what, std::uint32_t id, int order_no) {
        const char* name = NameOf(id, in_world, now);
        char arg[128];
        if (name && name[0]) std::snprintf(arg, sizeof(arg), "%s", name);
        else if (order_no > 0) std::snprintf(arg, sizeof(arg), "Order %d", order_no);
        else std::snprintf(arg, sizeof(arg), "Order id %u", static_cast<unsigned>(id));
        const bool ok = nativeui::PostLocalized(item, arg);
        ++g_notices;
        Log("[orders] guest: notice %s: \"%s\" (the host's Order %d, id %u)%s", what, arg, order_no, static_cast<unsigned>(id),
            ok ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
    };
    for (int i = 0; i < o.n_new; ++i) post(nativeui::rules::kItemOrderUndertaken, "Order undertaken", o.fresh[i].id, o.fresh[i].order_no);
    for (int i = 0; i < o.n_done; ++i) post(nativeui::rules::kItemOrderCompleted, "Order completed", o.done[i], 0);
}

// Round 40: her copy of each relayed order follows his hidden bit (order_track_mirror=1; order_rules.hpp TrackDecide).
R::TrackMemo* MemoFor(std::uint32_t id) {
    R::TrackMemo* empty = nullptr;
    for (R::TrackMemo& m : g_memo) {
        if (m.id == id) return &m;
        if (!empty && (!m.id || m.tries == 0)) empty = &m;
    }
    if (!empty) empty = &g_memo[id % R::kMaxOrders];
    *empty = R::TrackMemo{};
    return empty;
}
void TrackTick(double now, bool in_world) {
    if (g_recount_at > 0 && now >= g_recount_at) {
        g_recount_at = 0;
        Log("[orders] track: destination markers (type 9) %.0f s after the set of id %u: %d (before it: %d)", kRecountMs / 1000.0,
            static_cast<unsigned>(g_recount_id), DestinationMarkers(), g_recount_was);
    }
    // g_mirror: a host_save=1 guest with order_track_mirror=1 only (R::MirrorGate): never her own real save's bits.
    if (!g_mirror || !g_setter_ok || !in_world || !g_have_rx || now < g_next_track) return;
    if (!R::Fresh(static_cast<std::uint64_t>(now), static_cast<std::uint64_t>(g_rx_ms))) return;
    g_next_track = now + kTrackMs;
    for (int i = 0; i < g_rx.n_orders && i < R::kMaxOrders; ++i) {
        const R::Order& o = g_rx.orders[i];
        story::InfoView v;
        R::TrackIn in;
        in.host_read = o.hidden_read;
        in.host_hidden = o.hidden;
        in.found = story::MissionInfoOf(o.id, &v);
        in.state = v.state;
        in.flags = v.flags;
        in.res_kind = v.res_kind;
        in.res_read = v.res_read;
        R::TrackMemo* memo = MemoFor(o.id);
        const R::TrackAct act = R::TrackDecide(in, memo->id == o.id ? memo : nullptr, now);
        TrackSeen& seen = g_track_seen[i];
        const bool news = seen.id != o.id || seen.act != act;
        seen.id = o.id;
        seen.act = act;
        if (act == R::TrackAct::set) {
            const int mk = DestinationMarkers();
            std::uint32_t before = 0, after = 0;
            const char* why = nullptr;
            const bool ok = SetHidden(o.id, o.hidden, &before, &after, &why);
            R::TrackNote(*memo, o.id, o.hidden, now);
            if (ok) ++g_track_sets;
            Log("[orders] track: Order %u host hidden=%d guest hidden=%d -> set (id %u)%s%s; now hidden=%d; destination markers (type 9): "
                "%d -> %d",
                static_cast<unsigned>(o.order_no), o.hidden ? 1 : 0, R::InfoHidden(v.flags) ? 1 : 0, static_cast<unsigned>(o.id),
                ok ? "" : ": FAILED, ", ok ? "" : why, R::InfoHidden(ok ? after : before) ? 1 : 0, mk, DestinationMarkers());
            g_recount_at = now + kRecountMs;
            g_recount_was = mk;
            g_recount_id = o.id;
        } else if (news && act != R::TrackAct::none) {
            Log("[orders] track: Order %u host hidden=%s guest hidden=%s -> %s (id %u)", static_cast<unsigned>(o.order_no),
                o.hidden_read ? (o.hidden ? "1" : "0") : "?", in.found ? (R::InfoHidden(v.flags) ? "1" : "0") : "?", R::TrackActName(act),
                static_cast<unsigned>(o.id));
        }
    }
}

void GuestTick(double now, game::Entity* local) {
    std::uint8_t b[link::kOrdersMax];
    std::size_t n = 0;
    std::uint32_t gen = 0;
    while (link::PopOrders(b, sizeof(b), n, gen)) {
        if (gen != g_gen) {
            if (g_have_rx) Log("[orders] guest: a new link session: the host's orders start over");
            g_gen = gen;
            g_have_rx = false;
            g_prog_logged = false;
            g_timers_logged = false;
        }
        R::Msg m;
        if (!R::Decode(b, n, m)) {
            if (++g_rx_bad == 1 || g_rx_bad % 60 == 0) Log("[orders] guest: a bad ORD1 dropped (%zu bytes; %u so far)", n, g_rx_bad);
            continue;
        }
        ++g_rx_count;
        const bool first = !g_have_rx;
        const bool orders_changed = first || !R::SameOrders(m, g_rx);
        const bool pieces_changed = first || !R::SamePieces(m, g_rx);
        if (orders_changed) {
            char o[320];
            R::FormatOrders(m, o, sizeof(o));
            Log("[orders] host: %s", o);
        }
        if (pieces_changed) {
            char p[400];
            R::FormatPieces(m, p, sizeof(p));
            Log("[orders] host's pieces: %s", p);
        }
        if ((m.flags & R::kFlagFollowWait) != (first ? 0 : (g_rx.flags & R::kFlagFollowWait)))   // round 39 (G42)
            Log("[orders] host: %s", (m.flags & R::kFlagFollowWait) ? "waiting for his save: the story follow comes then (banner shown)"
                                                                     : "no longer waiting for his save");
        if ((m.flags & R::kFlagProgress) && (!g_prog_logged || !R::SameProgress(m, g_rx))) {   // round 39 (G44)
            Log("[orders] host's world progress: crc 0x%08X, %u stars, %u Q-pid units joined", m.progress_crc, m.stars, m.joined);
            g_prog_logged = true;
        }
        if ((m.flags & R::kFlagTimers) && (!g_timers_logged || !R::SameTimers(m, g_rx))) {   // round 39 (G46)
            char tt[400];
            R::FormatTimers(m, tt, sizeof(tt));
            Log("[orders] host's timers: %s", tt);
            g_timers_logged = true;
        }
        if (m.flags & R::kFlagCargo)  // round 40 (M6 G51-G53): the host's story cargo, a line per change
            for (int i = 0; i < m.n_cargo; ++i) {
                const R::Cargo& c = m.cargo[i];
                if (!R::CargoNews(g_cargo_heard, c)) continue;
                Log("[orders] host's story cargo: %s %u (#%u, order %u) %s", R::CargoKindName(c.kind), c.code, static_cast<unsigned>(c.index),
                    c.mission, R::CargoStateName(c.state));
                if (!R::CargoNotice(c)) continue;
                char name[64] = {};
                if (!link::PeerName(name, sizeof(name), nullptr, nullptr) || !name[0]) std::snprintf(name, sizeof(name), "Host");
                char text[160];
                R::CargoNoticeText(c, name, text, sizeof(text));
                const bool queued = g_notices_on && nativeui::Post(text);
                ++g_cargo_notices;
                Log("[orders] guest: notice: \"%s\" (the host's %s %u is gone)%s", text, R::CargoKindName(c.kind), c.code,
                    queued ? " (queued for the info log)" : !g_notices_on ? " (log only: a host_save=0 guest)" : " (log only: the native notices are off)");
            }
        g_rx = m;
        g_have_rx = true;
        g_rx_ms = now;
        g_next_names = 0;  // a news: its names now
    }
    // In a world: the session's own test (a guest's title has a player entity too, run 20261204-043103), else a local player.
    const bool in_world = local != nullptr && (!coop::Active() || coop::WorldReady(nullptr));
    if (in_world) Check();
    NoticeTick(now, in_world);
    TrackTick(now, in_world);
    if (now < g_next_names) return;
    g_next_names = now + 1000.0;
    LogNames(now, in_world);
}

}  // namespace

bool HostFollowWait(double now_ms) noexcept {
    return g_on && g_role == 2 && g_have_rx && (g_rx.flags & R::kFlagFollowWait) &&
           R::Fresh(static_cast<std::uint64_t>(now_ms), static_cast<std::uint64_t>(g_rx_ms));
}

bool HostProgress(double now_ms, std::uint32_t* crc, int* stars, int* joined) noexcept {
    if (!g_on || g_role != 2 || !g_have_rx || !(g_rx.flags & R::kFlagProgress)) return false;
    if (!R::Fresh(static_cast<std::uint64_t>(now_ms), static_cast<std::uint64_t>(g_rx_ms))) return false;
    if (crc) *crc = g_rx.progress_crc;
    if (stars) *stars = g_rx.stars;
    if (joined) *joined = g_rx.joined;
    return true;
}

bool HostHasOrder(double now_ms, std::uint32_t id, int* order_no, bool* main) noexcept {
    if (!g_on || g_role != 2 || !g_have_rx || !id) return false;
    if (!R::Fresh(static_cast<std::uint64_t>(now_ms), static_cast<std::uint64_t>(g_rx_ms))) return false;
    for (int i = 0; i < g_rx.n_orders && i < R::kMaxOrders; ++i) {
        if (g_rx.orders[i].id != id) continue;
        if (order_no) *order_no = g_rx.orders[i].order_no;
        if (main) *main = g_rx.orders[i].main;
        return true;
    }
    return false;
}

bool HostOrders(double now_ms, R::Msg* out, double* age_ms) noexcept {
    if (!g_on || g_role != 2 || !g_have_rx) return false;
    if (!R::Fresh(static_cast<std::uint64_t>(now_ms), static_cast<std::uint64_t>(g_rx_ms))) return false;
    if (out) *out = g_rx;
    if (age_ms) *age_ms = now_ms > g_rx_ms ? now_ms - g_rx_ms : 0.0;
    return true;
}

int OwnPiecesOf(std::uint32_t id, char* out, std::size_t cap) noexcept {
    if (out && cap) out[0] = 0;
    Check();
    R::Msg all;
    ReadPieces(all);
    R::Msg mine;
    mine.flags = all.flags;
    for (int i = 0; i < all.n_pieces; ++i)
        if (all.pieces[i].mission == id) R::AddPiece(mine, all.pieces[i].code, all.pieces[i].mission);
    if (out && cap) R::FormatPieces(mine, out, cap);
    return (all.flags & R::kFlagPieces) ? mine.n_pieces : -1;
}

bool SamHeld(int* held, int* order_pieces, std::uint32_t* crc) noexcept {
    if (held) *held = 0;
    if (order_pieces) *order_pieces = 0;
    if (crc) *crc = 0;
    Check();
    if (!g_pieces_ok) return false;
    const std::uintptr_t mgr = mem::Q(A(kBagMgrGlobal));
    if (!mgr) return false;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kBagStride];
    bool any_read = false;
    int n = 0, op = 0;
    std::uint32_t sum = 0;
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kBagArray + kBagStride * base, buf, kBagStride * cnt)) continue;
        any_read = true;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kBagStride * j;
            if (!b[kBagUse] || b[kBagHeld] != 1) continue;
            std::uint64_t mission = 0;
            std::uintptr_t li = 0;
            std::memcpy(&mission, b + kBagMissionOff, 8);
            std::memcpy(&li, b + kBagItem, 8);
            std::uint32_t code = 0;
            if (ListItemOk(li)) mem::Rd(li + kListCode, code);
            ++n;
            if (mission) ++op;
            sum += storyrules::HeldPieceHash(code, mission ? R::PieceMissionId(mission) : 0u);
        }
    }
    if (!any_read) return false;
    if (held) *held = n;
    if (order_pieces) *order_pieces = op;
    if (crc) *crc = sum;
    return true;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    Check();
    if (op == 0) {
        const storyrules::Summary s = story::GetSummary();
        if (!s.valid) return std::snprintf(msg, cap, "order_track: not in a world (or the story probe is off)"), true;
        const int mk = DestinationMarkers();
        Log("[orders] track status (%s): hidden bit %s, setter %s, mirror %s; destination markers (type 9): %d; %u set(s), %u fault(s), "
            "%u notice(s)",
            g_role == 2 ? "guest" : g_role == 1 ? "host" : "solo", g_hidden_ok ? "read" : "NOT read", g_setter_ok ? "on" : "OFF",
            g_role != 2 ? "-" : R::GuestOrderGateName(g_mirror_gate), mk, g_track_sets, g_track_faults, g_notices);
        for (int i = 0; i < s.progress_count && i < storyrules::Summary::kMaxProgress; ++i) {
            story::InfoView iv;
            const std::uint64_t id = s.progress_id[i];
            if (!story::MissionInfoOf(id, &iv)) {
                Log("[orders]   Order %d (id %llu): no info", s.progress_order[i], static_cast<unsigned long long>(id));
                continue;
            }
            const char* host = "";
            if (g_role == 2 && g_have_rx)
                for (int k = 0; k < g_rx.n_orders; ++k)
                    if (g_rx.orders[k].id == id) host = !g_rx.orders[k].hidden_read ? "; the host's: not read" : g_rx.orders[k].hidden ? "; the host's: hidden" : "; the host's: shown";
            Log("[orders]   Order %d (%s, id %llu): state %u, hidden %d, flags 0x%08X, kind %d%s%s", s.progress_order[i], s.progress_main[i] ? "main" : "sub",
                static_cast<unsigned long long>(id), static_cast<unsigned>(iv.state), R::InfoHidden(iv.flags) ? 1 : 0, iv.flags,
                iv.res_read ? static_cast<int>(iv.res_kind) : -1, (iv.flags & R::kInfoNoToggleBit) ? ", never toggled" : "", host);
        }
        return std::snprintf(msg, cap, "order_track: %d order(s) in progress, destination markers %d", s.progress_count, mk), true;
    }
    if (op != 1) return std::snprintf(msg, cap, "order_track: 0 status; 1 <mission id> <1 hide | 0 show> (sandbox)"), false;
    if (!g_dev) return std::snprintf(msg, cap, "order_track 1: dev_tools=1 or a hidden run only"), false;
    if (const char* r = dev::RealSaveRefusal()) return std::snprintf(msg, cap, "order_track 1: %s", r), false;
    const double idv = v[1];
    if (!(idv >= 1 && idv <= 4294967295.0)) return std::snprintf(msg, cap, "order_track 1: a mission id (1 .. 4294967295)"), false;
    const std::uint32_t id = static_cast<std::uint32_t>(idv);
    const bool hide = v[2] != 0;
    const int mk = DestinationMarkers();
    std::uint32_t before = 0, after = 0;
    const char* why = nullptr;
    const bool ok = SetHidden(id, hide, &before, &after, &why);
    if (!ok) {
        Log("[orders] track test: id %u %s refused: %s", static_cast<unsigned>(id), hide ? "hide" : "show", why ? why : "?");
        return std::snprintf(msg, cap, "order_track 1: %s", why ? why : "refused"), false;
    }
    ++g_track_sets;
    Log("[orders] track test: id %u: hidden %d -> %d (the game's setter, %s); destination markers (type 9): %d -> %d", static_cast<unsigned>(id),
        R::InfoHidden(before) ? 1 : 0, R::InfoHidden(after) ? 1 : 0, hide ? "hide" : "show", mk, DestinationMarkers());
    g_recount_at = 0;
    return std::snprintf(msg, cap, "order_track: id %u hidden %d", static_cast<unsigned>(id), R::InfoHidden(after) ? 1 : 0), true;
}

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mirror_gate = R::MirrorGate(g_role == 2, cfg.host_save, cfg.order_track_mirror);
    g_notice_gate = R::NoticeGate(g_role == 2, cfg.host_save);
    g_mirror = g_mirror_gate == R::GuestOrderGate::on;
    g_notices_on = g_notice_gate == R::GuestOrderGate::on;
    g_dev = cfg.dev_tools || automation::Enabled();
    g_on = (g_role == 1 || g_role == 2) && cfg.cutscene_sync && cfg.order_relay;
    if (g_role == 0) return;
    Log("[orders] host's orders relay %s (role %s, order_relay=%d, order_track_mirror=%d)",
        !g_on ? (!cfg.cutscene_sync ? "off: cutscene_sync=0" : "off")
        : g_role == 1 ? "on: the host sends his orders in progress, their show / hide and the order pieces Sam carries (ORD1, 1 Hz and on a change)"
                      : "on: the guest logs the host's orders (her order list mirror and her order lines: the next line)",
        g_role == 1 ? "host" : "guest", cfg.order_relay ? 1 : 0, cfg.order_track_mirror ? 1 : 0);
    if (g_on && g_role == 2)
        Log("[orders] guest (host_save=%d): her order list follows his show / hide: %s; his order changes in her info log: %s",
            cfg.host_save ? 1 : 0, R::GuestOrderGateName(g_mirror_gate), R::GuestOrderGateName(g_notice_gate));
}

void Tick(double now_ms, game::Entity* local) noexcept {
    if (!g_on) return;
    if (g_role == 1) HostTick(now_ms);
    else GuestTick(now_ms, local);
}

}  // namespace st::orders
