// GitHub issue #2 extra D1 (docs/coop-session.md "Private room together (D1)"; cut_room_together): the private room's story rows
// played in each player's own room at the same time. The pure part: no game memory, no Windows; unit-tested in
// tests/room_together_rules_tests.cpp. The game side is room_together.cpp.
//
// When the host's game enters his private room (his hidden poses carry kPoseRoom: room_rules.hpp) and a story room row is
// pending in the guest's world (storycat::DemoRoomSync: her area, her episode, its AlreadyPlaying not set), her game puts her
// Sam into her OWN private room with the game's own story command DSMissionSafetyHouseCommand WakeupPrivateRoomStateById
// (0x1433CA730: the construction point's flag +0xA8 |= 2, then the flow manager's private room flow, record 1). Her own entry
// sets her per-player room facts (ldf_scene_active_privateroom), so the room rows' Scenes activate in her world by themselves and
// her game plays the row the host's game plays: the two copies link by their root GUID (a wider window than a cut's: her room is
// drawn some 25 s after her entry). Only her world is written (a throwaway copy of the host's save); never the host's, a real
// save or the game server (the room's create-road request stays dropped by the online gate's W3).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "room_rules.hpp"

namespace st::roomtogether {

// ---------------------------------------------------------------- the key
// cut_room_together: 0 off (each player's own room, round 48); 1 the guest's game enters her own room by the Wakeup command.
inline constexpr int kModeOff = 0, kModeWakeup = 1, kModeMax = 1;
inline int ClampMode(int v) noexcept { return v < kModeOff ? -1 : v > kModeMax ? -1 : v; }

// ---------------------------------------------------------------- the game state bits the watch reads (DSGameState)
inline constexpr std::uint64_t kGsLoading = 1ull << 22, kGsSetup = 1ull << 26;

// ---------------------------------------------------------------- the rows
// A demo row's episode column ("2", "11-12", "": unknown) holds `ep`. Unknown (either side) counts as a match.
inline bool EpisodeIn(const char* range, int ep) noexcept {
    if (!range || !range[0] || ep < 0) return true;
    char* end = nullptr;
    const long lo = std::strtol(range, &end, 10);
    if (end == range) return true;
    long hi = lo;
    if (end && *end == '-') {
        const char* h = end + 1;
        char* e2 = nullptr;
        hi = std::strtol(h, &e2, 10);
        if (e2 == h) hi = lo;
    }
    return ep >= lo && ep <= hi;
}
// One story room row in her world: nullptr pending (her game may play it once she is in her room), else why not.
struct RowIn {
    bool sync = false;        // storycat::DemoRoomSync
    int area = -1;            // the row's world (-1 unknown)
    const char* episode = ""; // the row's episode column
    int already = -1;         // its AlreadyPlaying here: 1 set, 0 clear, -1 none / unknown
};
inline const char* RowPendingWhy(const RowIn& r, int her_area, int her_episode) noexcept {
    if (!r.sync) return "not a story room row";
    if (r.area >= 0 && her_area >= 0 && r.area != her_area) return "another area's room";
    if (!EpisodeIn(r.episode, her_episode)) return "another episode's";
    if (r.already == 1) return "played here already (AlreadyPlaying)";
    return nullptr;
}

// ---------------------------------------------------------------- the guest's entry
inline constexpr double kEntryWindowMs = 60000;  // the host's visit began at most this long ago (his rows play early in it)
inline constexpr double kEntryGapMs = 120000;    // one entry per this long at most
inline constexpr double kEntryLogMs = 5000;      // a wait's reason is logged again at most this often
struct EntryIn {
    int mode = kModeOff;              // cut_room_together
    bool guest = false;               // the guest of a running host_save=1 session
    bool calls_ok = false;            // room_together.cpp's byte checks
    const char* off = nullptr;        // why the feature went off this session (a stall, a fault), nullptr on
    bool host_in_room = false;        // the host's room visit runs (his kPoseRoom poses, no live pose since)
    double visit_age_ms = -1;         // since that visit's first room pose
    unsigned visit = 0;               // its number (room_rules Visit::visits)
    unsigned entered_visit = 0;       // the visit an entry was made for (0 none)
    int pending = -1;                 // story room rows pending in her world (-1 her story is not read)
    bool world_ready = false;         // coop::WorldReady
    const char* incoming = nullptr;   // coop::HostSaveIncoming: a host save is on its way into her game
    double since_last_ms = 1e18;      // since this game's last entry
    const char* clean = nullptr;      // coop::StoryCleanBlock (a cutscene, a load, a terminal, a menu, the room, a ride, a fight)
    bool in_vehicle = false;          // her Sam has a parent entity (a vehicle, a mount)
    bool carried = false;             // ride::Carried (the partner's passenger)
    int flow_idle = -1;               // the room flow (record 1): 1 idle, 0 running, -1 unreadable
    bool point = false;               // a room point of her area was found
};
enum class EntryGo : std::uint8_t { no, wait, go };
struct EntryOut {
    EntryGo go = EntryGo::no;
    const char* why = "";
};
// no: not for this visit (or never); wait: not now, asked again next tick while the visit's window lasts; go: the Wakeup command.
inline EntryOut EntryDecide(const EntryIn& in) noexcept {
    if (in.mode == kModeOff) return {EntryGo::no, "cut_room_together=0"};
    if (!in.guest) return {EntryGo::no, "not the guest of a co-op save session"};
    if (!in.calls_ok) return {EntryGo::no, "the room entry is off (a byte check)"};
    if (in.off) return {EntryGo::no, in.off};
    if (!in.host_in_room) return {EntryGo::no, "the host is not in his private room"};
    if (in.entered_visit != 0 && in.entered_visit == in.visit) return {EntryGo::no, "entered already for this visit of his"};
    if (in.visit_age_ms < 0 || in.visit_age_ms > kEntryWindowMs) return {EntryGo::no, "his visit began over 60 s ago (his room rows play at its start)"};
    if (in.since_last_ms < kEntryGapMs) return {EntryGo::no, "an entry of hers within the last 120 s"};
    if (!in.world_ready) return {EntryGo::wait, "her world is not ready"};
    if (in.incoming) return {EntryGo::wait, "a host save is on its way into her game"};
    if (in.pending < 0) return {EntryGo::wait, "her story is not read"};
    if (in.pending == 0) return {EntryGo::no, "no story room row is pending in her world"};
    if (in.clean) return {EntryGo::wait, in.clean};
    if (in.in_vehicle) return {EntryGo::wait, "her Sam is on a vehicle"};
    if (in.carried) return {EntryGo::wait, "her Sam is carried"};
    if (in.flow_idle < 0) return {EntryGo::wait, "the room flow is unreadable"};
    if (in.flow_idle == 0) return {EntryGo::wait, "the room flow is running"};
    if (!in.point) return {EntryGo::no, "no construction point with a private room in her area"};
    return {EntryGo::go, "the host is in his private room and a story room row is pending here"};
}

// ---------------------------------------------------------------- the room point
// A live construction point as read: its id (+0x30), area (+0x38), room (+0xC0: 0x1FFFFF none) and position (+0x40).
inline constexpr std::uint32_t kNoRoom = 0x1FFFFF;
struct Cp {
    std::int32_t id = -1;
    int area = -1;
    std::uint32_t room = kNoRoom;
    double pos[3] = {};
};
inline bool CpHasRoom(const Cp& c) noexcept {
    return c.id > 0 && c.room != kNoRoom && c.room != 0 && std::isfinite(c.pos[0]) && std::isfinite(c.pos[1]) && std::isfinite(c.pos[2]) &&
           !(c.pos[0] == 0 && c.pos[1] == 0);
}
// The room point of `area` nearest `anchor` (flat), -1 none.
inline int PickPoint(const Cp* cps, int n, int area, const double (&anchor)[3]) noexcept {
    int best = -1;
    double bd = 0;
    for (int i = 0; i < n; ++i) {
        if (!CpHasRoom(cps[i]) || cps[i].area != area) continue;
        const double dx = cps[i].pos[0] - anchor[0], dy = cps[i].pos[1] - anchor[1];
        const double d = dx * dx + dy * dy;
        if (best < 0 || d < bd) best = i, bd = d;
    }
    return best;
}

// ---------------------------------------------------------------- the watch after the Wakeup command
// Her room is reached when her game is in StayPrivateRoom (bit 39: the playable room) with no load, setup or cutscene. A stall:
// the black of a load or setup that lasts kStallBlackMs (the sibling FastTravel flow stayed black in PrivateRoom|FastTravel|
// Setup 90 and 140 s from the open world: runs 20261204-155036 / -160842), or no playable room within kWatchCapMs outside a
// cutscene (her room's rows may play for minutes first). No room flag within kNoStartMs: the game did not take the command.
inline constexpr double kNoStartMs = 10000;
inline constexpr double kStallBlackMs = 45000;
inline constexpr double kWatchCapMs = 300000;
// The room flag without any progress (no load, setup, cutscene or the playable room) this long: stalled. Run
// 20261208-093321-room-together-wakeup: the command from a distribution centre's terminal room (point 104, 2 m away) left the
// game in PrivateRoom (current and requested), the HUD gone, the world drawn, nothing loading, for 45 s.
inline constexpr double kNoProgressMs = 30000;
struct Watch {
    bool on = false;
    double called_ms = 0;
    double room_ms = -1, playable_ms = -1, black_since = -1;
    bool moved = false;  // a load, setup or cutscene came after the room flag (the flow progresses)
};
struct WatchIn {
    double now = 0;
    bool gs_ok = false;
    std::uint64_t gs = 0;  // current | requested
    bool load = false;     // game::LoadOrSetup
    bool cut = false;      // roomoutfit::CutsceneState (a cutscene, an in-game cutscene, a movie)
};
enum class WatchEv : std::uint8_t { none, entered, playable, stall, not_started };
inline void WatchStart(Watch& w, double now) noexcept {
    w = Watch{};
    w.on = true;
    w.called_ms = now;
}
inline WatchEv WatchStep(Watch& w, const WatchIn& in) noexcept {
    if (!w.on || !in.gs_ok) return WatchEv::none;
    const bool room = (in.gs & roomrules::kGsRoomAny) != 0;
    const bool black = in.load || (in.gs & (kGsLoading | kGsSetup)) != 0;
    if (black) {
        if (w.black_since < 0) w.black_since = in.now;
    } else {
        w.black_since = -1;
    }
    if (room && w.room_ms < 0) {
        w.room_ms = in.now;
        return WatchEv::entered;
    }
    if (w.room_ms < 0) {
        if (in.now - w.called_ms >= kNoStartMs) {
            w.on = false;
            return WatchEv::not_started;
        }
        return WatchEv::none;
    }
    if (black || in.cut || (in.gs & roomrules::kGsStayRoom)) w.moved = true;
    if (!w.moved && in.now - w.room_ms >= kNoProgressMs) {
        w.on = false;
        return WatchEv::stall;
    }
    if ((in.gs & roomrules::kGsStayRoom) && !black && !in.cut) {
        w.playable_ms = in.now;
        w.on = false;
        return WatchEv::playable;
    }
    if ((w.black_since >= 0 && in.now - w.black_since >= kStallBlackMs) || (in.now - w.called_ms >= kWatchCapMs && !in.cut)) {
        w.on = false;
        return WatchEv::stall;
    }
    return WatchEv::none;
}

// ---------------------------------------------------------------- the way back (cut_room_return)
// After her room visit of a D1 entry (she left by the room's own exit prompt: the lift brings her up at THAT point's pad), her
// Sam back where she stood before the entry: once out of the room kReturnQuietMs, clean, the same area, more than kReturnMinM
// away. One try (a refusal is logged; she walks).
inline constexpr double kReturnQuietMs = 3000;
inline constexpr double kReturnMinM = 30;
inline constexpr double kReturnWindowMs = 1800000;  // the way back is offered within 30 min of the entry
struct ReturnIn {
    bool enabled = false;       // cut_room_return=1
    bool entered = false;       // a D1 entry reached her room (playable) and its way back is still open
    bool saved = false;         // her place before the entry is known
    double since_entry_ms = 0;
    double out_ms = 0;          // out of the room (no room flag) this long (0: in it)
    const char* clean = nullptr;
    bool same_area = false;
    double dist_m = -1;
};
enum class ReturnGo : std::uint8_t { no, wait, go, done };
struct ReturnOut {
    ReturnGo go = ReturnGo::no;
    const char* why = "";
};
inline ReturnOut ReturnDecide(const ReturnIn& in) noexcept {
    if (!in.enabled) return {ReturnGo::no, "cut_room_return=0"};
    if (!in.entered) return {ReturnGo::no, "no room entry of ours to come back from"};
    if (in.since_entry_ms > kReturnWindowMs) return {ReturnGo::done, "the entry was over 30 min ago"};
    if (in.out_ms < kReturnQuietMs) return {ReturnGo::wait, "she is in her room"};
    if (!in.saved) return {ReturnGo::done, "her place before the entry is not known"};
    if (in.clean) return {ReturnGo::wait, in.clean};
    if (!in.same_area) return {ReturnGo::done, "she is in another area now"};
    if (in.dist_m >= 0 && in.dist_m <= kReturnMinM) return {ReturnGo::done, "she is near her place already"};
    return {ReturnGo::go, "back where she stood before her room"};
}

// ---------------------------------------------------------------- the link and the fact mirror
// Both games' copies of a story room row link when their root GUIDs match within this window (her room is drawn ~25 s after
// her entry, his after his lift's cut: one may begin up to a minute or so before the other).
inline constexpr double kRoomLinkWindowMs = 120000;
inline constexpr double kRoomRecentMs = 600000;  // a room visit of either player ended at most this long ago counts
// The window for a cut whose root is a story room row: `on` cut_room_together on this game, `row_sync` storycat::DemoRoomSync of
// its root's row, `visit_recent` this game or the partner in a room visit now or within kRoomRecentMs. 0: not this rule.
inline double LinkWindowMs(bool on, bool row_sync, bool visit_recent) noexcept { return on && row_sync && visit_recent ? kRoomLinkWindowMs : 0; }
// The fact mirror holds a story room row's own facts (its AlreadyPlaying / Unload / finished: owner rows) while her D1 entry is
// pending or her room visit of it runs, until she played that row or kOwnerHoldMs passed (else his "played" unloads her Scene
// before she plays it).
inline constexpr double kOwnerHoldMs = 300000;
inline bool OwnerHeld(bool on, bool row_sync, bool entry_active, double since_entry_ms, bool played_here) noexcept {
    return on && row_sync && entry_active && since_entry_ms >= 0 && since_entry_ms < kOwnerHoldMs && !played_here;
}

}  // namespace st::roomtogether
