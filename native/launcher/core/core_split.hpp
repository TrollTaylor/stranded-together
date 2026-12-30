// Stranded Together launcher core: split screen, the part without Windows calls (docs/launcher.md "Split screen"). Two games on
// this PC, one window each, linked over UDP on 127.0.0.1:
//   player 1   the real save (a backup is made first), started through Steam like an online host; reads
//              stranded_together\session.ini, and its settings.cfg from stranded_together\split\host-settings.cfg (split_settings=1)
//   player 2   a guest without a save, started directly (Steam starts one game only); reads instances\split-guest\session.ini and
//              runs on sandbox\split-guest
// Here: where the two windows go and how large each game draws, the graphics files, the two session.ini, the checks before the start,
// the stored choices, the record that lets a reopened launcher find the two games again, and what to do next while they run. The model
// (core_model.cpp) does it; core_split_win.cpp has the Windows calls. Tested in tests/launcher_core_tests.cpp.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core_env.hpp"
#include "core_json.hpp"
#include "core_text.hpp"
#include "launcher_model.hpp"
#include "mod/split_rules.hpp"

namespace st::core {

inline constexpr int kSplitPortHost = kDefaultUdpPort, kSplitPortGuest = kDefaultUdpPort + 1;
inline constexpr wchar_t kSplitGuestInstance[] = L"split-guest";   // stranded_together\instances\split-guest
// streaming_memory_mb of the Low picture. ds.exe takes 1536 to 4096 (0x1419AA910); its own low preset has 2816, for one game.
inline constexpr int kSplitStreamingMb = 2048;

// ---- Where the pictures go ---------------------------------------------------------------
struct SplitPane {
    split::Rect rect;     // the window on the desktop (session.ini split_rect)
    split::Size render;   // what the game draws; the window scales it
    split::Rect window;   // the window settings.cfg must name: the pane's place with the picture's size (ds.exe's boot check)
};
struct SplitPlan {
    std::vector<SplitPane> pane;       // one per player; empty: nothing fits, `error` says why
    std::vector<MonitorRow> screens;   // the screens they are on
    std::string error;                 // a sentence for the player
    bool ok() const { return !pane.empty(); }
};
split::Rect VirtualDesktop(const std::vector<MonitorRow>& monitors);   // the box around all screens
// The largest window in a cell of the screen that ds.exe can fill (16:9 to 21:9, even sizes), in the middle of the cell.
split::Rect SplitPicture(const split::Rect& cell);
// Player 1 is left / above / on the chosen screen. `monitor`: MonitorRow::id, "" or an unknown one = the primary screen.
SplitPlan PlanSplit(const std::vector<MonitorRow>& monitors, SplitLayoutKind layout, const std::string& monitor, SplitQuality quality);
// The plan of two windows that are there already (a launcher that comes back to a running session).
SplitPlan PlanFromRects(const std::vector<MonitorRow>& monitors, const split::Rect& first, const split::Rect& second, SplitQuality quality);
// "Screen 1 (2560 x 1440, main)" for each monitor.
std::vector<SplitScreen> SplitScreens(const std::vector<MonitorRow>& monitors);

// ---- Graphics --------------------------------------------------------------------------------
// One player's settings.cfg. `own`: the text of the player's real settings.cfg ("" = none yet); it is never written. The result always
// has every key ds.exe asks for (with one missing it resets them all, to fullscreen).
std::string SplitSettingsCfg(const std::string& own, const SplitPane& pane, SplitQuality quality, int fps);

// ---- The stored choices ------------------------------------------------------------------------
// The choices of a player who never made one: Sam on keyboard and mouse, Fragile on the first connected controller; 30 frames per
// second on a graphics card that is too small for two games, else 60.
SplitOptions SplitDefaults(const std::vector<PadRow>& pads, const MemoryRow& memory);
SplitOptions ClampSplitOptions(SplitOptions options, const SplitOptions& defaults);   // field by field; never one device twice
SplitOptions SplitOptionsFromSettings(const json::Value& settings, const SplitOptions& defaults);
// "split" in launcher-settings.json; no "split" at all while the choices are the defaults.
void SplitOptionsToSettings(const SplitOptions& options, const SplitOptions& defaults, json::Value& settings);
// What the page asked for, seen from what was there: a player who takes the other one's device gives his own in return.
SplitOptions ChangeSplitOptions(const SplitOptions& now, SplitOptions want);
bool IsSplitDevice(const std::string& id);                  // kbm, xinput:0..3, ps:0..3
std::string SplitDeviceLabel(const std::string& id);        // "Keyboard and mouse", "Xbox controller 1"
std::vector<SplitDevice> SplitDevices(const std::vector<PadRow>& pads, const SplitOptions& options);   // connected ones and the picks
split::SplitPlayerCmd SplitCmd(const SplitPlayer& player);   // for the control block
bool SplitPlayerFollows(SplitPlayer& player, const split::Live& live);   // ... and back; false and nothing changed: no choice of ours

// ---- The two session.ini ------------------------------------------------------------------------
struct SplitIniParts {
    DebugOptions debug;
    SplitOptions options;
    SplitPlan plan;
    FunSettings fun;
    std::string name;      // player 1's name ("" = his Steam name); player 2 is "Player 2"
    std::string secret;    // "" = a new one
    std::string control;   // the control block's name, 8 lower-case hex digits
    std::string textures_dir, boots_look, room_outfit;
    bool textures_defaults = true;
};
void MakeSplitInis(const SplitIniParts& parts, SessionIni& host, SessionIni& guest);

// ---- The checks before the start ------------------------------------------------------------------
struct SplitFacts {
    std::string not_ready;       // why co-op cannot start from here at all ("" = it can)
    bool steam = false;          // Steam runs with a player logged in
    std::string steam_note;      // Wine / Proton: it cannot be told for sure (a warning)
    bool game_running = false;   // a ds.exe of this folder
    int busy_port = 0;           // a port of ours another program has
    bool save_found = true;      // the player has started the game before
    bool test_save_on = false;   // "Play with test save" is on for the other tabs
    MemoryRow memory;
    std::uint64_t disk_free = 0; // 0 = unknown
    std::vector<SplitDevice> devices;
    SplitOptions options;
    SplitPlan plan;
};
// Only what is not fine, the blocking ones first.
std::vector<SplitCheck> SplitPreflight(const SplitFacts& facts);

// ---- While it runs --------------------------------------------------------------------------------
enum class SplitAct {
    none,
    start_guest,       // start player 2's game
    close_guest,       // ask player 2's window to close
    close_host,        // ask player 1's window to close
    kill_guest,        // Reconnect player 2: her game did not close by itself (it has no save to lose)
    show,              // both windows are at their place: the black background is up, the launcher goes out of the way (once)
    finish,            // both games are gone: tidy up
};
struct SplitRun {
    SplitView::State state = SplitView::State::starting_host;
    std::int64_t started_ms = 0;
    std::int64_t host_seen_ms = 0;      // player 1's game was first seen (0 = Steam has not started it yet)
    std::int64_t host_gone_ms = 0;      // since when it is gone
    std::int64_t guest_started_ms = 0;  // the last start of player 2's game (0 = never)
    bool guest_seen = false;            // that start gave a process
    bool guest_failed = false;          // that start did not work
    std::int64_t all_gone_ms = 0;
    bool closing = false;               // Close both games was pressed
    bool shown = false;
    std::int64_t guest_close_ms = 0, host_close_ms = 0;   // when the window took our close
    std::int64_t guest_asked_ms = 0;    // the first try to close player 2's game, taken or not (a game that hangs may have no window)
    std::int64_t next_close_ms = 0;     // the next try after a window that did not take it
    bool reconnect = false;             // Reconnect player 2 was pressed: close her game, then start it again
    bool rejoining = false;             // ... and the new one is not linked yet
    std::int64_t guest_gone_ms = 0;     // ... since when the old one is gone
};
struct SplitNow {
    bool host_alive = false, guest_alive = false;
    bool host_placed = false, guest_placed = false;   // the mod's report: the window is where it belongs
    bool linked = false;                              // both link-status.json say connected
    bool session_over = false;                        // the session's record was ended elsewhere (the helper gave up waiting for Steam)
    bool guest_port_busy = false;                     // reconnecting: player 2's network port is not free yet
};
inline constexpr std::int64_t kSplitGuestAfterMs = 8000;     // player 2 starts this long after player 1's game at the latest
inline constexpr std::int64_t kSplitHostSettleMs = 4000;     // player 1's game must be gone this long (it may start itself again)
inline constexpr std::int64_t kSplitGuestAloneMs = 5000;     // player 1 is gone: player 2 is asked to close after this
inline constexpr std::int64_t kSplitStuckMs = 20000;         // a window that took the close and is still there after this
inline constexpr std::int64_t kSplitGoneMs = 3000;
inline constexpr std::int64_t kSplitPortWaitMs = 10000;       // reconnecting: the longest wait for the old game's port
inline constexpr std::int64_t kSplitSteamSlowMs = 180000;    // Steam should have started the game by now
// One step: moves run.state on and says what to do now. The caller reports what came of it with SplitDid.
SplitAct SplitAdvance(SplitRun& run, const SplitNow& now, std::int64_t now_ms);
void SplitDid(SplitRun& run, SplitAct act, bool ok, std::int64_t now_ms);
bool SplitCanRestartGuest(const SplitRun& run, const SplitNow& now);
bool SplitCanEndGuest(const SplitRun& run, const SplitNow& now, std::int64_t now_ms);
// Reconnect player 2: both games run and nothing closes them. SplitReconnectGuest asks for it; SplitAdvance does the rest.
bool SplitCanReconnectGuest(const SplitRun& run, const SplitNow& now);
void SplitReconnectGuest(SplitRun& run);

// The view's headline, detail and tone for a running session (can_end_guest must be set). guest_why: why player 2's game is not there.
void SplitTexts(SplitView& view, const SplitRun& run, const SplitNow& now, std::int64_t now_ms, const std::string& guest_why);

// ---- stranded_together\split\record.json: the two games of a session that runs --------------------
struct SplitRecord {
    std::string session_id, control;
    std::int64_t started_ms = 0;
    std::uint32_t host_pid = 0, guest_pid = 0;
    std::int64_t host_start_ms = 0, guest_start_ms = 0;   // the processes' own start times (0 = unknown)
};
std::string SplitRecordText(const SplitRecord& record);
bool ParseSplitRecord(const std::string& text, SplitRecord& out);

// ---- core_split_win.cpp ----------------------------------------------------------------------------
// The Windows calls behind Env's split screen members (Win32Env forwards to one of these). From the launcher's window thread only.
class SplitWin {
public:
    SplitWin();
    ~SplitWin();
    SplitWin(const SplitWin&) = delete;
    SplitWin& operator=(const SplitWin&) = delete;
    std::vector<MonitorRow> Monitors();
    std::vector<SplitAudioDevice> AudioOutputs();
    std::vector<PadRow> Pads();
    MemoryRow Memory();
    bool UdpPortFree(int port);
    void* MapBlock(const std::string& name, std::size_t size, bool create);
    void UnmapBlock(void* block);
    void Backdrop(const std::vector<MonitorRow>& screens);
    void ZOrder(const std::vector<std::uint32_t>& pids, bool release);
    bool PostCloseTo(std::uint32_t pid);
    bool EndProcess(std::uint32_t pid, std::int64_t start_ms);
    void MinimiseSelf();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace st::core
