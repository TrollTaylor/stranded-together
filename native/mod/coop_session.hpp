// The host-held save session, game side (docs/coop-session.md; design milestone M1). Active only with
// session.ini host_save=1 for role host or guest; otherwise nothing here is installed.
//
// "The host holds the save, the guest never has the save." The host's game plays on the host's own saves; the guest's
// game runs on its redirected co-op folder (DllMain refuses it otherwise, sandbox.hpp) and waits on its title screen,
// whose own menu then shows only "Waiting for <host> to start the game" and Quit Game (title_wait.hpp; the full-screen
// waiting panel covers the boot screens and stands in when the game's menu cannot be used), until the host starts a
// world. Then:
//
//   host (game thread, hooks)   the title load / converted load / New Game / in-world load request (Retry, pause-menu
//                                Load) are detected; the slot is named through the game's own slot cache.
//   host (worker thread)        that slot's checkpoint.dat is read READ ONLY (save_xfer_io.cpp: two reads ~400 ms apart,
//                                equal SHA-256, up to 3 tries), validated and offered over the link's channel 4 (STX1).
//   guest (worker thread)        receives it into <co-op folder>\incoming\<sha>.part, checks the SHA-256 and the file,
//                                writes it as manualsave5 / manualsave6 (alternating) below the redirected folder only.
//   guest (game thread)          refreshes the game's slot cache, checks the slot exists, and loads it: at the title
//                                through the title load (the gate opened for that one call), in the world through the
//                                pause menu's Load.
//
// The guest's hard gate: the title menu's start flow, the load page's decision, the title load, the converted load and
// the new world are detoured; each returns without acting unless the mod's own load call is running (game thread).
// Every game address is byte-checked at start-up (kSites in coop_session.cpp); a mismatch turns the session off with
// a one-line reason in the log and on the overlay. Game calls run on the game thread under SEH.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

#include "config.hpp"

namespace st::coop {

// Bootstrap thread, right after LoadConfig and BEFORE the overlay waits for the game's d3d12 (the title menu must never
// be reachable before the guest's gate is in): byte checks, hooks (MinHook), the worker thread, the first screen.
// No-op unless host_save=1 and the role is host or guest.
void Install(const Config& config) noexcept;
// A host-held save session is running on this game (installed, byte checks passed).
bool Active() noexcept;
// Why it is not ("" while Active): "host_save=0", the byte check / hook that failed, "stopped: ...", "not installed".
const char* OffReason() noexcept;
// host_save=0 for a host or a guest: nothing of the session runs, but the log and the F9 menu header say so (NoticeTick;
// round 40: no banner for players). The overlay is installed for it even with debug_menu=0 and name_tags=0.
bool PlainNoticeWanted() noexcept;
// Game thread, every tick (sync::Tick), with the co-op features this game has off ("" = none; player_sync.cpp
// FeaturesOff): with host_save=0 the line "[coop] notice shown: co-op features OFF: <text>" in the log at the title, while
// loading and for the first minute in the world (again after each return to the title), and the menu header's status
// line; round 40: no info-log line (a detail, nothing the player acts on) and the banner box only with overlay_banners=1
// (developers). The partner's scene and a story difference post info-log lines (the "scene" / "story" channels). A
// running session has its own notices (BuildView's channels; SetVehicleNotice: the developer box); nothing here then.
void NoticeTick(const char* features_off, bool local_in_world, double now_ms) noexcept;
// 1 host, 2 guest while a session is running (Active), else 0.
int SessionRole() noexcept;
// Game thread. This game is in the session's world: the host in its phase "world", the guest with the host's save loaded,
// its player stable and no load of its own running. `load_counter` = that world's load number (the host's counter; the
// guest: the loaded save's). False at the title, while loading, or without a session. vehicle_share.cpp asks the host for
// its vehicles each time the guest's counter changes.
bool WorldReady(std::uint32_t* load_counter) noexcept;
// ---- Friendly visits (visit.cpp; docs/coop-session.md "Friendly visits"). Game thread.
// The host: its partner's GSTATE says "in the world" (fresh: under 3 s old) on a connected link.
bool PartnerInWorld() noexcept;
// More than two players: the same for the guest of link slot `slot` (0: the first guest). A two-player host: always false.
bool GuestInWorld(unsigned slot) noexcept;
// The host: the first reason this is no safe point for a save now (the follow save's FollowSaveBlock: a cutscene, menu,
// terminal, boss fight, load, ride, drive, ...), nullptr when safe; "no session" off the host of a running session.
const char* HostSafeBlock() noexcept;
// The host: while on, the late join's offer of the newest save waits (a visit's fresh autosave is not written yet).
void HoldLateJoin(bool on) noexcept;
// The guest: QuitGame to the title (byte-checked, watched), as the host's return to the title does.
void GuestQuitToTitle(double now, const char* why) noexcept;
// Any thread. This game's own world serial: the host's world counter; the guest's own count of host saves it loaded into
// the world (a story-follow load too, which keeps WorldReady's counter: the host's world did not change). State that
// belongs to this game's rebuilt world (suit_colour.cpp) is keyed on it.
std::uint32_t LocalWorldSerial() noexcept;
// Round 50 (r14, guest_state.cpp; any thread): the Steam account the game runs as (0 until known).
std::uint32_t AccountId() noexcept;
// Round 50 (r14, guest_state.cpp; any thread): the guest: the host save her world came from (set when its load reached the world):
// her world serial (LocalWorldSerial), the save's [Slot] Title ("... - H:MM:SS") and the load's reason name. False before her first.
bool LoadedHostSave(std::uint32_t* serial, std::string* title, const char** reason) noexcept;
// Game thread. Round 33 S2 (scene_sync.cpp, the guest's section follow): a save of the host's is on its way into this guest's
// game (being received, received and waiting to load, waiting at the story-follow gate, or loading): what, else nullptr (and
// always nullptr off the guest of a running session). The follow then waits: that load brings this game to the host anyway.
const char* HostSaveIncoming() noexcept;
// Game thread. GitHub issue #2 extra D2 (story_lock.cpp, the order mirror): the first reason this game is not clean for a story
// change now (rules::StoryFollowBlock, as the story-follow load's clean gate reads it: a cutscene, a load, a terminal, a menu,
// the private room, a ride, a fight, ...), nullptr when clean. Reads only.
const char* StoryCleanBlock() noexcept;
// Game thread. Round 35 S0 (scene_sync.cpp, the guest down in a section for 20 s: rescue::rules::DownStep): while on, a
// story-follow save of the host's that only the Seam holds (StoryCapBlock "KnotSpace") loads at once (logged). Round 38
// (G31): open_world: she is down 3 s in an open region (down_rejoin=1; the logs name it).
void SetStoryDownForce(bool on, bool open_world = false) noexcept;
// Game thread. Round 39 (M5 G42): the host of a running session whose story follow waits for a save of his new story (an
// order started, completed or failed, the episode: not a section edge alone), armed or written and not offered yet; ORD1
// carries it (kFlagFollowWait) for the guest's banner "Waiting for <host> to save". False off the host.
bool StoryFollowWaiting() noexcept;
// The shared vehicles' notice in the co-op banner (any thread): shown until `until_ms` (the tick clock) while no session
// notice is. "" clears it. Round 40: the banner box is the developer view only (overlay_banners=1) and the F9 menu header;
// a player sees nothing from it: a notice a player acts on also posts nativeui::Post (once per situation).
void SetVehicleNotice(const char* text, bool warn, double until_ms) noexcept;
// Game thread. Round 32 B (scene_sync.cpp): the co-op view (BuildView, or NoticeTick with host_save=0) is rebuilt on the next
// tick instead of at its 100 / 500 ms cadence (a cutscene hold's release at once).
void RefreshView() noexcept;
// Game thread, every tick (sync::Tick): the game's phase, the guest's load calls, the session events, the screens.
void Tick(double now_ms) noexcept;
// Everything Tick maintains, undone when Tick will never run again (the per-frame tick faulted, or Bootstrap stopped
// before the frame pump was hooked): the session OFF (the guest's gate open, the worker idle), the waiting screen and
// its input block gone, an amber banner "Co-op save session stopped: <reason>", one log line. Any thread; idempotent.
void EmergencyStop(const char* reason) noexcept;
// Debug action "Coop session" (debug_actions.cpp; game thread): 0 log the status, 1 <ms> hidden tests: drop every
// received datagram for ms (the link-loss scenario), 2 host: offer the newest save now, 3 guest: accept the teleport
// offer, 4 host: log the save slots; hidden tests: 5..9 (8 <0..3>: the waiting panel / input block / the game's own
// title menu back for a gate test).
bool Command(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Debug action "Story follow" (round 32 D; docs/coop-session.md "Story follow"; game thread): 0 the state to the log; 9 hidden
// runs, host: a fake story change (the host's trigger sees its story's key change: it arms, and the game's next save is
// offered; the STORY message keeps the real story, so the guest's verify still compares the real one).
bool StoryFollowCommand(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 47 (M13 G112, docs/coop-session.md "The post-game return"; game thread, section_content.cpp): the host's staff roll ended
// `after_s` seconds ago and his game is now out of the private room, cutscenes and loads: his story follow is armed whatever the
// story and, with story_follow_quicksave=1 and a partner linked, his game is asked for its own autosave (the follow save). Logged.
void HostPostGameReturn(double after_s) noexcept;
// GitHub issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"; game thread, scene_sync.cpp's SCN1 drain): the guest
// asks for a resync after a followed cutscene of the host's cut `cut_no` (`reason`: scenerules::ResyncReason). At the end of
// his own cutscene (a chain's last link) his story follow is armed whatever the story (SectionArm::cut_resync) and, with
// story_follow_quicksave=1 and a partner linked, his game is asked for its own autosave (the follow save). Logged.
// `slot`: the link slot of the guest who asks; with more than two players the save goes to those who asked, unless one for everybody waits.
void HostCutResync(std::uint32_t cut_no, int reason, unsigned slot = 0) noexcept;

}  // namespace st::coop
