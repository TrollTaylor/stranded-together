// GitHub issue #2 extra D1: the private room together. See room_together.hpp and room_together_rules.hpp.
#include "room_together.hpp"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "player_sync.hpp"
#include "ride_together.hpp"
#include "room_outfit_rules.hpp"
#include "room_together_rules.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

namespace st::roomtogether {
namespace {
namespace mem = partner::mem;
namespace cat = storycat;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe DC; scratchpad r7 d1-room.txt)
// DSMissionSafetyHouseCommand WakeupPrivateRoomStateById(cp id): cp = 0x142C57350([0x147BF4960], id); if (cp) { cp+0xA8 |= 2;
// 0x143411C30([0x147C0D6C0], cp) } (a tail jump). 0x143411C30 starts the flow manager's record 1 (the private room flow) at
// once when it is idle (+0x14 bit 0 clear) and runs its first steps on the calling thread: the game thread only.
// Record 1 (vtable 0x143ED5140, made by 0x1434089A0; its +0x08 0x143407350 sets a 3-state table 0x144DE87F0 at +0xA0, the
// current state +0xAC, the next +0xB4) is the room's OWN state, not the way in: state 0 0x143419480 (enter: the current
// point's room sound 0x36B92B42, the point's facts; then state 1), state 1 0x14341ABA0 (idle: plays a queued room event +0xBC),
// state 2 0x143416FE0 (leave). Nothing in it loads the room or moves Sam: it expects her already there (the lift's area change
// loads the room, then starts it). Runs 20261208-093321 / -094509-room-together-wakeup: called from the open world (point 104,
// 2 m away) it took state 0 then sat in state 1, game state PrivateRoom, the HUD gone, the world drawn, no load for 30-45 s.
// So Route W cannot carry her in from the field: cut_room_together stays 0 (config.hpp) and the entry needs the area change.
constexpr std::uintptr_t kWakeupById = 0x1433CA730, kFlowRoomStart = 0x143411C30, kCpById = 0x142C57350;
constexpr std::uintptr_t kCpMgrGlobal = 0x147BF4960, kFlowMgrGlobal = 0x147C0D6C0;
constexpr std::uintptr_t kFlowRecords = 0x10, kFlowRoomRec = 0x08, kFlowFlags = 0x14;  // [[mgr+0x10]+8]+0x14 bit 0: running
// DSConstructionPointManager's live list (GetNearestConstructionPointId 0x142CD8A20 reads both): +0x56A258 i32 count,
// +0x56A260 the pointers; a point: +0x30 id, +0x38 u16 area, +0x40 position (doubles), +0xC0 its room (0x1FFFFF none).
constexpr std::uintptr_t kCpLiveCount = 0x56A258, kCpLiveData = 0x56A260;
constexpr std::uintptr_t kCpId = 0x30, kCpArea = 0x38, kCpPos = 0x40, kCpRoom = 0xC0;
constexpr std::uintptr_t kEntPos = 0xC8, kEntParent = 0x70;  // Entity: position (doubles), parent entity (a vehicle, a mount)

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kWakeupById, "48 83 EC 28 8B D1 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 1A 80 88 A8 00 00 00 02 48 8B D0 48 8B 0D ?? ?? ?? ?? "
                  "48 83 C4 28 E9 ?? ?? ?? ?? 48 83 C4 28 C3",
     "WakeupPrivateRoomStateById 0x1433CA730"},
    {kFlowRoomStart, "40 57 48 83 EC 40 48 8B 41 10 48 8B 78 08 F6 47 14 01 0F 85", "the private room flow's start 0x143411C30 (record 1, +0x14 bit 0)"},
    {kCpById, "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 30 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 28 8B DA 89 54 24 20 48 8B F9 48 8D 54 24 20 "
              "48 81 C1 28 2E 57 00", "the construction point by id 0x142C57350"},
    {0x142CD8A5C, "48 8B B0 60 A2 56 00 48 63 80 58 A2 56 00", "the construction point live list 0x142CD8A5C (+0x56A260 / +0x56A258)"},
};
// clang-format on
struct Rip {
    std::uintptr_t insn;
    unsigned rel_off, len;
    std::uintptr_t want;
    const char* name;
};
constexpr Rip kRips[] = {
    {0x1433CA736, 3, 7, kCpMgrGlobal, "the command names the construction point manager"},
    {0x1433CA73D, 1, 5, kCpById, "the command calls the point lookup"},
    {0x1433CA751, 3, 7, kFlowMgrGlobal, "the command names the flow manager"},
    {0x1433CA75C, 1, 5, kFlowRoomStart, "the command jumps to the private room flow's start"},
    {0x142CD8A28, 3, 7, kCpMgrGlobal, "the live list's reader names the construction point manager"},
};

// ---------------------------------------------------------------- state (game thread)
int g_mode = kModeOff;
bool g_return = false;
bool g_guest_cfg = false;  // role guest with host_save=1 (the session itself: coop::SessionRole)
bool g_checked = false, g_calls_ok = false;
char g_off_why[200] = {};  // why the entry went off this session ("" on)
double g_now = 0;

struct Entry {
    Watch w;
    bool dev = false;            // dev_room's (no resync, no visit)
    std::int32_t point = -1;
    unsigned visit = 0;          // the host's visit it was made for (0: dev)
    double made_ms = -1;         // the call (-1 none)
    bool reached = false;        // her room was playable
    bool saved = false;          // her place before it
    double pos[3] = {};
    int area = -1;
    bool returned = false;       // the way back made or given up
    char row[64] = {};           // the first pending row named in the decision
} g_e;
unsigned g_entered_visit = 0;
double g_last_entry_ms = -1e18;
// the decision's log (a reason per visit, waits again only when they change or after kEntryLogMs)
unsigned g_told_visit = 0;
const char* g_told_why = nullptr;
double g_told_ms = 0;
double g_pending_ms = -1e18;
int g_pending = -1;
// this game's room flag and the partner's visits (the link window, the owner hold)
double g_local_room_ms = -1e18, g_local_out_since = 0;
bool g_local_in = false;
double g_partner_room_ms = -1e18;

bool CheckOnce() noexcept {
    if (g_checked) return g_calls_ok;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
            continue;
        }
        Log("[room] together: byte check FAILED: %s", s.name);
        if (!g_off_why[0]) std::snprintf(g_off_why, sizeof(g_off_why), "a byte check failed (%s)", s.name);
    }
    for (const Rip& r : kRips) {
        ++total;
        if (mem::RipTarget(A(r.insn), r.rel_off, r.len) == A(r.want)) {
            ++ok;
            continue;
        }
        Log("[room] together: byte check FAILED: %s (0x%llX)", r.name, static_cast<unsigned long long>(r.insn));
        if (!g_off_why[0]) std::snprintf(g_off_why, sizeof(g_off_why), "a byte check failed (%s)", r.name);
    }
    g_calls_ok = ok == total;
    Log("[room] together: %d/%d byte checks ok: the room entry (WakeupPrivateRoomStateById) %s", ok, total, g_calls_ok ? "on" : "OFF");
    return g_calls_ok;
}

// ---------------------------------------------------------------- guarded calls
bool CallCpById(std::uintptr_t mgr, std::int32_t id, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, std::int32_t)>(A(kCpById))(mgr, id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallWakeup(std::int32_t id) noexcept {
    __try {
        reinterpret_cast<void (*)(std::int32_t)>(A(kWakeupById))(id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- reads
// The private room flow (record 1): 1 idle, 0 running, -1 unreadable. Read through ReadProcessMemory each time (re-validated
// right before the call).
int FlowIdle(std::uint32_t* flags_out = nullptr) noexcept {
    const std::uintptr_t mgr = mem::Q(A(kFlowMgrGlobal));
    const std::uintptr_t recs = mgr ? mem::Q(mgr + kFlowRecords) : 0;
    const std::uintptr_t rec = recs ? mem::Q(recs + kFlowRoomRec) : 0;
    std::uint32_t f = 0;
    if (!rec || !mem::Rd(rec + kFlowFlags, f)) return -1;
    if (flags_out) *flags_out = f;
    return (f & 1u) ? 0 : 1;
}
struct Sam {
    bool ok = false;
    double pos[3] = {};
    bool vehicle = false;
};
Sam ReadSam() noexcept {
    Sam s;
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return s;
    const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(e);
    s.ok = mem::Read(p + kEntPos, s.pos, sizeof(s.pos)) && std::isfinite(s.pos[0]) && std::isfinite(s.pos[1]) && std::isfinite(s.pos[2]);
    s.vehicle = mem::Q(p + kEntParent) != 0;
    return s;
}
int AreaNow() noexcept {
    std::uint16_t a = 0;
    return game::ReadArea(&a) ? static_cast<int>(a) : -1;
}
std::uint64_t GsNow(bool* ok) noexcept {
    std::uint64_t cur = 0, req = 0;
    *ok = game::ReadGameState(&cur, &req);
    return cur | req;
}
// The live room points (a copy; none kept past the caller).
bool LivePoints(std::vector<Cp>* out) noexcept {
    const std::uintptr_t mgr = mem::Q(A(kCpMgrGlobal));
    std::int32_t n = 0;
    std::uintptr_t data = 0;
    if (!mgr || !mem::Rd(mgr + kCpLiveCount, n) || !mem::Rd(mgr + kCpLiveData, data) || n <= 0 || n > 8192 || !data) return false;
    std::vector<std::uintptr_t> ptrs(static_cast<std::size_t>(n));
    if (!mem::Read(data, ptrs.data(), ptrs.size() * 8)) return false;
    out->clear();
    for (std::uintptr_t cp : ptrs) {
        Cp c;
        std::uint16_t area = 0xFFFF;
        if (!cp || !mem::Rd(cp + kCpRoom, c.room) || c.room == kNoRoom || c.room == 0) continue;
        if (!mem::Rd(cp + kCpId, c.id) || !mem::Rd(cp + kCpArea, area) || !mem::Read(cp + kCpPos, c.pos, sizeof(c.pos))) continue;
        c.area = area;
        out->push_back(c);
    }
    return true;
}
// The point the command will take, checked as the game will look it up: found, its id, this area, a room. false + why.
bool PointOk(std::int32_t id, int area, double (&pos)[3], const char** why) noexcept {
    const std::uintptr_t mgr = mem::Q(A(kCpMgrGlobal));
    if (!mgr) return *why = "the construction point manager is not there", false;
    std::uintptr_t cp = 0;
    if (!CallCpById(mgr, id, &cp)) {
        std::snprintf(g_off_why, sizeof(g_off_why), "the point lookup faulted (point %d)", id);
        return *why = "the point lookup faulted: the room entry is off for this session", false;
    }
    std::int32_t got = -1;
    std::uint16_t a = 0xFFFF;
    std::uint32_t room = kNoRoom;
    if (!cp || !mem::Rd(cp + kCpId, got) || got != id) return *why = "no construction point with this id", false;
    if (!mem::Rd(cp + kCpArea, a) || static_cast<int>(a) != area) return *why = "the point is in another area", false;
    if (!mem::Rd(cp + kCpRoom, room) || room == kNoRoom || room == 0) return *why = "the point has no private room (+0xC0)", false;
    if (!mem::Read(cp + kCpPos, pos, sizeof(pos)) || !std::isfinite(pos[0]) || !std::isfinite(pos[1])) return *why = "the point's position is unreadable", false;
    return true;
}
// The room point of this area nearest `anchor` (-1 none; *count the room points of the area).
std::int32_t NearestPoint(int area, const double (&anchor)[3], double (&pos)[3], int* count) noexcept {
    std::vector<Cp> cps;
    *count = 0;
    if (!LivePoints(&cps)) return -1;
    for (const Cp& c : cps)
        if (c.area == area && CpHasRoom(c)) ++*count;
    const int i = PickPoint(cps.data(), static_cast<int>(cps.size()), area, anchor);
    if (i < 0) return -1;
    std::memcpy(pos, cps[static_cast<std::size_t>(i)].pos, sizeof(pos));
    return cps[static_cast<std::size_t>(i)].id;
}

// The story room rows pending in her world (-1: her story is not read); `first` the first one's name.
int PendingRows(char* first, std::size_t cap) noexcept {
    if (first && cap) first[0] = 0;
    const storyrules::Summary s = story::GetSummary();
    const int area = AreaNow();
    if (!s.valid || area < 0) return -1;
    int n = 0;
    for (int i = 0; i < cat::kDemoCount; ++i) {
        if (!cat::DemoRoomSync(i)) continue;
        const cat::DemoRow& d = cat::kDemos[i];
        RowIn r;
        r.sync = true;
        r.area = d.area;
        r.episode = d.episode;
        if (RowPendingWhy(r, area, s.episode)) continue;  // the cheap tests first, AlreadyPlaying (a registry walk) last
        r.already = storyjump::RowAlreadyPlaying(i);
        if (RowPendingWhy(r, area, s.episode)) continue;
        if (n == 0 && first && cap) std::snprintf(first, cap, "row %d %s", i, d.name);
        ++n;
    }
    return n;
}

// ---------------------------------------------------------------- the entry
// Every check, then the command. `anchor`: the place the point is picked near (the host's last live pose, else Sam's).
// true: called (the watch runs); false + msg why not.
bool Enter(std::int32_t id, bool dev, const double* anchor, unsigned visit, char* msg, std::size_t cap) noexcept {
    if (!CheckOnce()) return std::snprintf(msg, cap, "the room entry is off: %s", g_off_why), false;
    if (g_off_why[0]) return std::snprintf(msg, cap, "the room entry is off this session: %s", g_off_why), false;
    if (g_e.w.on) return std::snprintf(msg, cap, "an entry is under way (point %d, %.0f s ago)", g_e.point, (g_now - g_e.made_ms) / 1000.0), false;
    const Sam sam = ReadSam();
    if (!sam.ok) return std::snprintf(msg, cap, "no local player"), false;
    if (const char* why = coop::StoryCleanBlock()) return std::snprintf(msg, cap, "not clean: %s", why), false;
    if (sam.vehicle) return std::snprintf(msg, cap, "Sam is on a vehicle"), false;
    if (ride::Carried()) return std::snprintf(msg, cap, "Sam is carried"), false;
    const int area = AreaNow();
    if (area < 0) return std::snprintf(msg, cap, "the area is unknown"), false;
    const int idle = FlowIdle();
    if (idle != 1) return std::snprintf(msg, cap, "the room flow is %s", idle == 0 ? "running" : "unreadable"), false;
    double pos[3] = {};
    int count = 0;
    if (id <= 0) {
        double a[3] = {sam.pos[0], sam.pos[1], sam.pos[2]};
        if (anchor) a[0] = anchor[0], a[1] = anchor[1], a[2] = anchor[2];
        id = NearestPoint(area, a, pos, &count);
        if (id <= 0) return std::snprintf(msg, cap, "no construction point with a private room in area %d (%d room points listed)", area, count), false;
    }
    const char* why = "";
    if (!PointOk(id, area, pos, &why)) return std::snprintf(msg, cap, "point %d: %s", id, why), false;
    // re-validated right before the call: the flow still idle, the world still clean
    if (FlowIdle() != 1 || coop::StoryCleanBlock()) return std::snprintf(msg, cap, "the room flow or the world changed before the call"), false;
    const double dx = pos[0] - sam.pos[0], dy = pos[1] - sam.pos[1];
    g_e = Entry{};
    g_e.dev = dev;
    g_e.point = id;
    g_e.visit = visit;
    g_e.made_ms = g_now;
    g_e.saved = true;
    std::memcpy(g_e.pos, sam.pos, sizeof(g_e.pos));
    g_e.area = area;
    if (!CallWakeup(id)) {
        std::snprintf(g_off_why, sizeof(g_off_why), "the Wakeup command faulted (point %d)", id);
        Log("[room] together: the Wakeup command FAULTED (point %d): the room entry is off for this session", id);
        g_e.made_ms = -1;
        return std::snprintf(msg, cap, "the Wakeup command faulted; the room entry is off for this session"), false;
    }
    WatchStart(g_e.w, g_now);
    g_last_entry_ms = g_now;
    std::uint32_t f = 0;
    FlowIdle(&f);
    Log("[room] together: %s: WakeupPrivateRoomStateById(%d) called (point %d in area %d at %.1f %.1f %.1f, %.0f m from Sam at %.1f %.1f %.1f; "
        "the room flow's flags now 0x%X)",
        dev ? "dev_room" : "her own room", id, id, area, pos[0], pos[1], pos[2], std::sqrt(dx * dx + dy * dy), sam.pos[0], sam.pos[1], sam.pos[2], f);
    return std::snprintf(msg, cap, "room entry: point %d (area %d), %.0f m away", id, area, std::sqrt(dx * dx + dy * dy)), true;
}

const char* GsNames(std::uint64_t gs, char* out, std::size_t cap) noexcept {
    struct Bit {
        int bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {{3, "PrivateRoom"}, {6, "Cutscene"}, {12, "FastTravel"}, {18, "Movie"}, {19, "InGameCutscene"}, {22, "Loading"},
                                    {26, "Setup"},      {28, "SystemPause"}, {29, "AreaChanging"}, {30, "DirectIntoPrivateRoom"}, {39, "StayPrivateRoom"}, {41, "WaitCloseLoadingScreen"}};
    std::size_t k = 0;
    out[0] = 0;
    for (const Bit& b : kBits)
        if ((gs & (1ull << b.bit)) && k < cap) k += static_cast<std::size_t>(std::snprintf(out + k, cap - k, "%s%s", k ? "|" : "", b.name));
    if (!k) std::snprintf(out, cap, "none");
    return out;
}

// Read only, the entry's watch: the room flow's record (its vtable as an image VA, its RTTI name) and its first 0x80 bytes after
// the vtable, logged when they change (at most once a second): what its steps wait on when it does not move.
void FlowDump(double now) noexcept {
    static double s_next = 0;
    static std::uint8_t s_last[0x80] = {};
    if (now < s_next) return;
    s_next = now + 1000;
    const std::uintptr_t mgr = mem::Q(A(kFlowMgrGlobal));
    const std::uintptr_t recs = mgr ? mem::Q(mgr + kFlowRecords) : 0;
    const std::uintptr_t rec = recs ? mem::Q(recs + kFlowRoomRec) : 0;
    std::uint8_t b[0x80] = {};
    if (!rec || !mem::Read(rec + 8, b, sizeof(b)) || std::memcmp(b, s_last, sizeof(b)) == 0) return;
    std::memcpy(s_last, b, sizeof(b));
    const std::uintptr_t vt = mem::Q(rec);
    const std::uintptr_t rtti = mem::RttiOf(rec);
    const char* name = rtti ? mem::RttiName(rtti) : nullptr;
    char hex[0x80 * 3 + 1] = {};
    for (int i = 0; i < 0x80; ++i) std::snprintf(hex + i * 3, 4, "%02X ", b[i]);
    Log("[room] together: +%.1f s room flow record vtable 0x%llX (%s) +0x08: %s", (now - g_e.made_ms) / 1000.0,
        static_cast<unsigned long long>(vt ? vt - mem::Base() + kImage : 0), name ? name : "?", hex);
}

void WatchTick(double now) noexcept {
    if (!g_e.w.on) return;
    FlowDump(now);
    bool ok = false;
    const std::uint64_t gs = GsNow(&ok);
    std::uint64_t ls = 0;
    std::uint32_t mask = 0;
    WatchIn in;
    in.now = now;
    in.gs_ok = ok;
    in.gs = gs;
    in.load = game::LoadOrSetup(&ls, &mask) != nullptr;
    in.cut = roomoutfit::CutsceneState(gs);
    static std::uint64_t s_last = ~0ull;
    if (ok && gs != s_last) {
        s_last = gs;
        char n[200];
        Log("[room] together: +%.1f s game state %s (0x%llX)%s", (now - g_e.made_ms) / 1000.0, GsNames(gs, n, sizeof(n)), static_cast<unsigned long long>(gs),
            in.load ? " (loading)" : "");
    }
    const WatchEv ev = WatchStep(g_e.w, in);
    const double t = (now - g_e.made_ms) / 1000.0;
    switch (ev) {
        case WatchEv::none: break;
        case WatchEv::entered: Log("[room] together: +%.1f s the private room flow runs (point %d)", t, g_e.point); break;
        case WatchEv::playable:
            g_e.reached = true;
            Log("[room] together: +%.1f s her private room is playable (StayPrivateRoom, no load or cutscene; point %d)%s", t, g_e.point,
                g_e.dev ? "" : ": the room rows play here by her own room facts");
            break;
        case WatchEv::not_started:
            Log("[room] together: +%.1f s no private room flag: the game did not take the command (point %d)", t, g_e.point);
            break;
        case WatchEv::stall: {
            std::snprintf(g_off_why, sizeof(g_off_why), "the room entry STALLED at +%.0f s (point %d)", t, g_e.point);
            char n[200];
            Log("[room] together: STALL: +%.1f s black or not playable (game state %s): the room entry is off for this session", t, GsNames(gs, n, sizeof(n)));
            if (!g_e.dev && coop::SessionRole() == 2) {
                const char* why = nullptr;
                scenerules::ResyncMsg m;
                m.reason = scenerules::ResyncReason::stuck;
                if (scene::PeerTakesResync() && scene::SendResync(m, &why))
                    Log("[room] together: STALL: a resync asked (RESYNC stuck): the host's newest save loads here");
                else
                    Log("[room] together: STALL: no resync (%s): the story follow's next host save brings her out", why ? why : "the host does not take RESYNC");
            }
            break;
        }
    }
}

// The guest's decision while the host's room visit is young.
char g_first_row[64] = {};
void EntryTick(double now) noexcept {
    if (g_mode == kModeOff || !g_guest_cfg) return;
    bool in = false;
    unsigned visits = 0;
    double since = 0;
    if (!sync::PartnerRoomVisit(&in, &visits, &since)) return;
    if (!in || visits == g_entered_visit) return;
    const double age = now - since;
    EntryIn e;
    e.mode = g_mode;
    e.guest = coop::SessionRole() == 2;
    e.calls_ok = CheckOnce();
    e.off = g_off_why[0] ? g_off_why : nullptr;
    e.host_in_room = in;
    e.visit_age_ms = age;
    e.visit = visits;
    e.entered_visit = g_entered_visit;
    e.since_last_ms = now - g_last_entry_ms;
    e.world_ready = coop::WorldReady(nullptr);
    e.incoming = coop::HostSaveIncoming();
    if (now - g_pending_ms >= 1000) {  // the rows' registry walk once a second at most
        g_pending_ms = now;
        g_pending = e.world_ready ? PendingRows(g_first_row, sizeof(g_first_row)) : -1;
    }
    e.pending = g_pending;
    e.clean = coop::StoryCleanBlock();
    const Sam sam = ReadSam();
    e.in_vehicle = sam.ok && sam.vehicle;
    e.carried = ride::Carried();
    e.flow_idle = FlowIdle();
    e.point = true;  // the live list is walked only for a go (below)
    EntryOut o = EntryDecide(e);
    double host[3] = {}, pos[3] = {};
    bool have_host = false;
    int count = 0, area = -1;
    std::int32_t id = -1;
    if (o.go == EntryGo::go) {
        have_host = sync::PartnerNewestPose(host, nullptr, nullptr, nullptr);
        area = AreaNow();
        if (area >= 0 && sam.ok) {
            const double a[3] = {have_host ? host[0] : sam.pos[0], have_host ? host[1] : sam.pos[1], have_host ? host[2] : sam.pos[2]};
            id = NearestPoint(area, a, pos, &count);
        }
        e.point = id > 0;
        o = EntryDecide(e);
    }
    const bool fresh = g_told_visit != visits || g_told_why != o.why;
    if (o.go == EntryGo::no) {
        if (fresh) Log("[room] together: the host's room visit #%u (%.1f s): not entering her own room: %s", visits, age / 1000.0, o.why);
        g_told_visit = visits, g_told_why = o.why, g_told_ms = now;
        // final for this visit: the window is over, nothing pending, an entry made lately, no point; the others may change
        if (age > kEntryWindowMs || e.pending == 0 || !e.point || e.since_last_ms < kEntryGapMs) g_entered_visit = visits;
        return;
    }
    if (o.go == EntryGo::wait) {
        if (fresh || now - g_told_ms >= kEntryLogMs) {
            Log("[room] together: the host's room visit #%u (%.1f s): her own room waits: %s", visits, age / 1000.0, o.why);
            g_told_visit = visits, g_told_why = o.why, g_told_ms = now;
        }
        return;
    }
    char msg[260] = {};
    Log("[room] together: the host's room visit #%u (%.1f s): %d story room row(s) pending here (first %s); her own room at point %d "
        "(%s, %d room point(s) in area %d)",
        visits, age / 1000.0, g_pending, g_first_row[0] ? g_first_row : "?", id, have_host ? "the nearest to the host's last live pose" : "the nearest to her",
        count, area);
    const bool called = Enter(id, false, have_host ? host : nullptr, visits, msg, sizeof(msg));
    std::snprintf(g_e.row, sizeof(g_e.row), "%s", g_first_row);
    g_entered_visit = visits;
    g_told_visit = visits, g_told_why = nullptr, g_told_ms = now;
    if (!called) Log("[room] together: the host's room visit #%u: her own room NOT entered: %s", visits, msg);
}

// cut_room_return: her Sam back where she stood once she left her room.
void ReturnTick(double now) noexcept {
    if (!g_return || g_e.made_ms < 0 || g_e.returned) return;
    ReturnIn r;
    r.enabled = g_return;
    r.entered = g_e.reached;
    r.saved = g_e.saved;
    r.since_entry_ms = now - g_e.made_ms;
    r.out_ms = g_local_in ? 0 : (g_local_out_since > 0 ? now - g_local_out_since : 0);
    r.clean = coop::StoryCleanBlock();
    const int area = AreaNow();
    r.same_area = area >= 0 && area == g_e.area;
    const Sam sam = ReadSam();
    if (sam.ok) {
        const double dx = sam.pos[0] - g_e.pos[0], dy = sam.pos[1] - g_e.pos[1], dz = sam.pos[2] - g_e.pos[2];
        r.dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    const ReturnOut o = ReturnDecide(r);
    if (o.go == ReturnGo::no || o.go == ReturnGo::wait) return;
    g_e.returned = true;
    if (o.go == ReturnGo::done) {
        Log("[room] together: the way back not made: %s", o.why);
        return;
    }
    char msg[200] = {};
    const bool ok = game::TeleportLocalPlayer(g_e.pos[0], g_e.pos[1], g_e.pos[2], game::TeleportMode::place, msg, sizeof(msg));
    Log("[room] together: the way back (cut_room_return=1): %.0f m to %.1f %.1f %.1f: %s%s", r.dist_m, g_e.pos[0], g_e.pos[1], g_e.pos[2], ok ? "" : "REFUSED: ", msg);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_mode = cfg.cut_room_together;
    g_return = cfg.cut_room_return;
    g_guest_cfg = cfg.role == Role::guest && cfg.host_save;
    if (cfg.role == Role::host || cfg.role == Role::guest) {
        if (g_mode == kModeOff) Log("[room] together off (cut_room_together=0: each player's own private room)");
        else
            Log("[room] together on (cut_room_together=%d: %s; story room rows link within %.0f s; cut_room_return=%d)", g_mode,
                g_guest_cfg ? "her own private room when the host enters his and a story room row is pending here (WakeupPrivateRoomStateById)"
                            : "the host's side: his room rows link with her copies",
                kRoomLinkWindowMs / 1000.0, g_return ? 1 : 0);
    }
}

void Tick(double now_ms) noexcept {
    g_now = now_ms;
    bool ok = false;
    const std::uint64_t gs = GsNow(&ok);
    const bool in = roomrules::InRoom(ok, gs, 0);
    if (in) g_local_room_ms = now_ms, g_local_out_since = 0;
    else if (g_local_in) g_local_out_since = now_ms;
    g_local_in = in;
    bool pin = false;
    if (sync::PartnerRoomVisit(&pin, nullptr, nullptr) && pin) g_partner_room_ms = now_ms;
    WatchTick(now_ms);
    EntryTick(now_ms);
    ReturnTick(now_ms);
}

bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op < 0) {  // the status (read only, any session)
        CheckOnce();
        std::uint32_t f = 0;
        const int idle = FlowIdle(&f);
        const Sam sam = ReadSam();
        const int area = AreaNow();
        double pos[3] = {};
        int count = 0;
        const std::int32_t id = sam.ok && area >= 0 ? NearestPoint(area, sam.pos, pos, &count) : -1;
        char row[64] = {};
        const int pend = PendingRows(row, sizeof(row));
        const double d = id > 0 ? std::sqrt((pos[0] - sam.pos[0]) * (pos[0] - sam.pos[0]) + (pos[1] - sam.pos[1]) * (pos[1] - sam.pos[1])) : -1;
        std::snprintf(msg, cap,
                      "room together: checks %s%s%s; room flow %s (flags 0x%X); area %d: %d room point(s), nearest %d (%.0f m); story room rows pending here %d%s%s; "
                      "cut_room_together=%d",
                      g_calls_ok ? "ok" : "OFF", g_off_why[0] ? "; off: " : "", g_off_why, idle == 1 ? "idle" : idle == 0 ? "RUNNING" : "unreadable", f, area,
                      count, id, d, pend, row[0] ? " (first " : "", row[0] ? row : "", g_mode);
        if (row[0]) std::strncat(msg, ")", cap - std::strlen(msg) - 1);
        Log("[room] %s", msg);
        return true;
    }
    if (!dev::DecideNow(devrules::Tool::world).ok()) return std::snprintf(msg, cap, "dev_room refused: %s", dev::DecideNow(devrules::Tool::world).why), false;
    if (const char* why = dev::RealSaveRefusal()) return std::snprintf(msg, cap, "dev_room refused: %s", why), false;
    const std::int32_t id = v[0] >= 1 && v[0] < 2147483647.0 ? static_cast<std::int32_t>(v[0]) : 0;
    char m[260] = {};
    const bool ok = Enter(id, true, nullptr, 0, m, sizeof(m));
    if (!ok) Log("[room] together: dev_room refused: %s", m);
    std::snprintf(msg, cap, "%s%s", ok ? "" : "dev_room refused: ", m);
    return ok;
}

double LinkWindowMs(const std::uint8_t (&guid)[16], double now_ms) noexcept {
    if (g_mode == kModeOff) return 0;
    const cat::RootRow* r = cat::Root(cat::FindRoot(guid));
    if (!r) return 0;
    const bool recent = now_ms - g_local_room_ms <= kRoomRecentMs || now_ms - g_partner_room_ms <= kRoomRecentMs;
    return roomtogether::LinkWindowMs(true, cat::DemoRoomSync(r->row), recent);
}

bool OwnerHeld(int row, double now_ms) noexcept {
    if (g_mode == kModeOff || !g_guest_cfg) return false;
    // her D1 entry pending (the host's visit young, a story room row pending here, not decided yet) or made and her room visit
    // not over yet
    bool pin = false;
    unsigned visits = 0;
    double since = 0;
    const bool pending = sync::PartnerRoomVisit(&pin, &visits, &since) && pin && visits != g_entered_visit && now_ms - since <= kEntryWindowMs && g_pending > 0;
    const bool made = g_e.made_ms >= 0 && !g_e.dev && (g_e.w.on || g_local_in);
    const double since_entry = made ? now_ms - g_e.made_ms : pending ? 0 : -1;
    return roomtogether::OwnerHeld(true, cat::DemoRoomSync(row), pending || made, since_entry, false);
}

}  // namespace st::roomtogether
