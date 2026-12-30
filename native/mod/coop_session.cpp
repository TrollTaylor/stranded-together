// The host-held save session, game side. See coop_session.hpp and docs/coop-session.md.
#include "coop_session.hpp"

#include <windows.h>

#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <new>
#include <string>
#include <vector>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_rules.hpp"
#include "debug_actions.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "net_stats_rules.hpp"
#include "log.hpp"
#include "move_fade.hpp"
#include "order_relay.hpp"
#include "cargo_strip.hpp"
#include "guest_cosmetics.hpp"
#include "guest_kit.hpp"
#include "guest_state.hpp"
#include "order_rules.hpp"
#include "overlay/overlay.hpp"
#include "overlay/overlay_input.hpp"
#include "partner_source.hpp"
#include "player_roster.hpp"
#include "player_sync.hpp"
#include "rescue_rules.hpp"
#include "ride_together.hpp"
#include "save_guard.hpp"
#include "save_xfer.hpp"
#include "scene_rules.hpp"
#include "section_content.hpp"
#include "scene_sync.hpp"
#include "steam_owner.hpp"
#include "story_lock.hpp"
#include "mission_watch.hpp"
#include "mission_rules.hpp"
#include "native_ui.hpp"
#include "newgame_together.hpp"
#include "notice_rules.hpp"
#include "order_timers.hpp"
#include "story_state.hpp"
#include "suit_colour.hpp"
#include "tether.hpp"
#include "title_wait.hpp"
#include "vehicle_drive.hpp"
#include "visit.hpp"
#include "world_share.hpp"

namespace st::coop {
namespace {
namespace mem = partner::mem;
namespace sr = st::storyrules;
namespace nr = st::notice::rules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // the addresses below are ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe, Director's Cut)
constexpr std::uintptr_t kTitleFlow = 0x14327B1A0;     // DSUITitleMenuFunction OnStartGameFlowImpl(this): dispatch on this+0x130
constexpr std::uintptr_t kLoadDecide = 0x14324F4B0;    // the load page's decision (this)
constexpr std::uintptr_t kTitleLoad = 0x142624A70;     // load at the title (app, u8 type, s8 index): Continue = (0xF, -1)
constexpr std::uintptr_t kConvLoad = 0x142624C80;      // load the converted original-game save (app): quicksave newest
constexpr std::uintptr_t kNewWorld = 0x1426393E0;      // a new world (app, world): New Game
constexpr std::uintptr_t kWorldLoadReq = 0x14362D750;  // in-world load request (session+0x2A0, type, index, u8, reason, u32, u8)
constexpr std::uintptr_t kSlotName = 0x143635630;      // slot name from the slot cache (out string*, type, index, ...)
constexpr std::uintptr_t kStrRelease = 0x14190AD20;    // Decima string release (string*)
constexpr std::uintptr_t kSlotRefresh = 0x141A00DA0;   // rescan every registered slot ("Update cached slot info")
constexpr std::uintptr_t kHasSlot = 0x1426376E0;       // the slot exists in the cache (app, type, index)
constexpr std::uintptr_t kPauseLoad = 0x142636990;     // the pause menu's Load Game (app, type, index)
constexpr std::uintptr_t kQuitGame = 0x142642B20;      // GameModule.QuitGame: 0x142635B50([session], 1, 0)
constexpr std::uintptr_t kContinueLast = 0x142642A00;  // Application.ContinueLastSave: names the session and app globals
constexpr std::uintptr_t kBuildString = 0x141A13610;   // the game's build string (a Decima string: char* at +0)
constexpr std::uintptr_t kSaveVersion = 0x143635620;   // SaveGame version (mov al, 0x43)
constexpr std::uintptr_t kSaveFlags = 0x1436355A0;     // save flags (u8): called with 0
constexpr std::uintptr_t kRetryGuard = 0x14362B4A0;    // (session+0x2A0): a checkpoint exists (hidden tests: Command 7)
constexpr std::uintptr_t kSessionGlobal = 0x147BE6318; // the game session: 0 at the title
constexpr std::uintptr_t kAppGlobal = 0x147BE6330;     // the Application object
constexpr std::uintptr_t kInDanger = 0x14339DF50;      // round 39 (G43): the game's in-danger query: [kDangerGlobal] +0x60E || +0x60F
constexpr std::uintptr_t kDangerGlobal = 0x147BF83C0;  // its manager (+0x60E a BT catcher, +0x60F combat; refreshed by 0x142E19FB0)
constexpr std::uintptr_t kDangerCatcher = 0x60E, kDangerCombat = 0x60F;

// What each group of addresses turns on. A failed group turns its feature off for the run (one line in the log and on
// the overlay); the session needs kCommon plus kHostDetect (host) or kGate + kRefresh (guest).
enum Group : unsigned {
    kCommon = 1u,       // the session / app globals and the version functions
    kHostDetect = 2u,   // host: which save the host starts
    kGate = 4u,         // guest: the hard gate on the title menu
    kRefresh = 8u,      // guest: the slot cache refresh (the received save becomes visible)
    kLoadCall = 16u,    // guest: the direct load calls (else the hidden-run virtual-pad fallback)
    kQuit = 32u,        // guest: QuitGame (follow the host to the title)
    kTestRetry = 64u,   // hidden tests only: the checkpoint retry request (Command 7)
    kGuestReq = 128u,   // guest: her in-world load requests redirected to the host's save (round 38, G32)
    kDanger = 256u,     // guest: the story-follow gate's combat reason (round 39, G43; off: that reason is never given)
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned groups;
};
// clang-format off
constexpr Site kSites[] = {
    {kContinueLast, "48 83 3D 10 39 5A 05 00 75 11 41 B0 FF 48 8D 0D 1C 39 5A 05 B2 0F E9 55 20 FE FF C3", "ContinueLastSave (session and app globals)", kCommon},
    {kBuildString,  "40 53 48 83 EC 50 65 48 8B 04 25 58 00 00 00 8B 0D", "game build string", kCommon},
    {kSaveVersion,  "B0 43 C3", "SaveGame version", kCommon},
    {kSaveFlags,    "48 89 5C 24 08 57 48 83 EC 20 0F B6 D9 33 FF E8", "save flags", kCommon},
    {kTitleLoad,    "40 56 41 54 41 57 48 81 EC 90 00 00 00 48 8B 05", "title load", kHostDetect | kLoadCall},
    {kConvLoad,     "40 56 48 81 EC 80 00 00 00 48 8B 05 A0 C3 93 02", "converted load", kHostDetect | kGate},
    {kNewWorld,     "48 89 5C 24 18 48 89 6C 24 20 56 57 41 54 41 56 41 57 48 83 EC 30 80 B9", "new world", kHostDetect | kGate},
    {kWorldLoadReq, "48 89 5C 24 20 88 54 24 10 55 57 41 54 41 55 41 56 48 83 EC 30", "in-world load request", kHostDetect | kGuestReq},
    {kSlotName,     "40 55 53 56 57 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC A0 00 00 00", "slot name resolver", kHostDetect},
    {kStrRelease,   "40 53 48 83 EC 20 48 8B 19 48 8D 05", "string release", kHostDetect},
    {kTitleFlow,    "40 53 48 83 EC 20 48 8B D9 E8 F2 73 D9 FF BA 12 75 ED 63", "title menu start flow", kGate},
    {kLoadDecide,   "40 53 48 83 EC 20 48 8B D9 48 8B 89 B8 00 00 00", "load page decision", kGate},
    {kSlotRefresh,  "4C 8B DC 55 49 8D AB 28 FE FF FF 48 81 EC D0 02 00 00", "slot cache refresh", kRefresh},
    {kHasSlot,      "48 83 EC 68 48 8B 05 45 99 92 02 48 33 C4", "slot exists", kLoadCall},
    {kPauseLoad,    "48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 40 41 0F B6 F0 0F B6 EA", "pause-menu load", kLoadCall},
    {kQuitGame,     "48 8B 0D F1 37 5A 05 45 33 C0 41 8D 50 01 E9 1D 30 FF FF", "QuitGame", kQuit},
    {kRetryGuard,   "48 8B 81 C8 00 00 00 48 85 C0 74 19 80 78 24 00 75 10 66 83", "checkpoint exists (tests)", kTestRetry},
    {kInDanger,     "48 8B 05 ?? ?? ?? ?? 80 B8 0E 06 00 00 00 74 03 B0 01 C3 0F B6 80 0F 06 00 00 C3", "the game's in-danger query (+0x60E, +0x60F)", kDanger},
};
// clang-format on

// Round 38 (G32): the guest's in-world load requests by caller. Each is the game's own `call 0x14362D750` (E8 rel32, checked
// to name it); the hook tells them apart by its return address (call + 5). A failed check turns kGuestReq off.
struct ReqSite {
    std::uintptr_t call;
    rules::GuestReqCaller caller;
    const char* name;
};
constexpr ReqSite kReqSites[] = {
    {0x1433FE6FF, rules::GuestReqCaller::cont, "the Game Over Continue (0x1433FE6B0)"},
    {0x142DCACC6, rules::GuestReqCaller::retry, "the Game Over checkpoint Retry (0x142DCAC60)"},
    {0x142636A1A, rules::GuestReqCaller::load, "the pause / Game Over Load (0x142636990)"},
    {0x143420087, rules::GuestReqCaller::mission_retry, "a mission retry (0x143420020)"},
    {0x14263F98F, rules::GuestReqCaller::follow_up, "the load flow's follow-up (0x14263F560)"},
};

constexpr double kLinkLossMs = 60000;       // D1-5: a lost link this long sends the guest back to the title
constexpr double kHostTitleMs = 3000;       // the host at the title this long: the guest follows (D1-4)
constexpr double kQuitWaitMs = 30000;       // QuitGame must reach the title within this
constexpr double kLoadTimeoutMs = 150000;   // the guest's load must reach a player within this
constexpr double kTeleportOfferMs = 90000;  // D1-7: the one-time "Teleport to host" offer
constexpr double kNoReplyMs = 15000;        // connected this long without the partner's session messages: say so
constexpr unsigned kSlotBase = 5;           // the guest's slots: manualsave5 / manualsave6 (never an autosave)

// ---------------------------------------------------------------- function types
using FnVoid1 = void (*)(std::uintptr_t);
using FnTitleLoad = std::uint8_t (*)(std::uintptr_t, std::uint8_t, std::uint8_t);
using FnConvLoad = std::uint64_t (*)(std::uintptr_t);
using FnNewWorld = void (*)(std::uintptr_t, std::uintptr_t);
using FnWorldReq = std::uint64_t (*)(std::uintptr_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
using FnResolve = void* (*)(void*, std::uint8_t, std::uint8_t, std::uint8_t*, std::uint8_t*, std::uint16_t*, std::uint64_t*);
using FnHasSlot = std::uint8_t (*)(std::uintptr_t, std::uint8_t, std::uint8_t);
using FnPauseLoad = void (*)(std::uintptr_t, std::uint8_t, std::uint8_t);
using FnRefresh = void (*)(std::uintptr_t);
using FnQuit = void (*)();
using FnBuild = std::uintptr_t (*)();
using FnU8 = std::uint8_t (*)();
using FnFlags = std::uint32_t (*)(std::uint8_t);

FnVoid1 o_flow = nullptr, o_decide = nullptr;
FnTitleLoad o_tload = nullptr;
FnConvLoad o_conv = nullptr;
FnNewWorld o_newworld = nullptr;
FnWorldReq o_wreq = nullptr;

// ---------------------------------------------------------------- state
Config g_cfg;
int g_role = 0;  // 1 host, 2 guest
std::atomic<bool> g_active{false};
std::atomic<bool> g_hold_late_join{false};  // friendly visits (HoldLateJoin)
char g_off[220] = {};          // why the session is off ("" = on)
// host_save=0 for a host or a guest (the old mode: each player on their own save): nothing of the session is installed,
// only the notice that its features are off (NoticeTick; docs/coop-session.md "When the features are off").
int g_plain = 0;               // 1 host, 2 guest; 0 = a session (or not a host / guest)
struct PlainNotice {
    double next_ms = 0, world_since = 0, away_since = 0;
    bool shown = false, published = false;
    char text[200] = {};
    char scene[240] = {};  // round 32 B: the partner's cutscene banner as published
    char story[160] = {};  // round 32 D: "your story differs" as published (scene::View::story)
    double story_since = 0;
    bool story_banner = false;
} g_pn;
bool g_load_call = false;      // guest: the direct load calls passed their byte check
bool g_quit_ok = false;        // guest: QuitGame passed its byte check
bool g_test_retry_ok = false;  // hidden tests: the retry request's guard passed its byte check
bool g_danger_ok = false;      // round 39 (G43): the in-danger query and its manager passed (the gate's combat reason)
// Round 38 (G32): the guest's in-world load requests go to the host's save (H_wreq on the guest; kGuestReq + kLoadCall).
bool g_guest_wreq = false;
std::atomic<bool> g_own_wreq{false};         // the mod's own pause-menu load call runs (its request passes)
std::atomic<bool> g_test_req{false};         // hidden tests (Command 7 on the guest): the request is a test retry
std::atomic<bool> g_guest_load_busy{false};  // game thread: the guest's load state machine is not idle
std::atomic<unsigned> g_req_n{0};            // redirected requests (the log's #n)
std::atomic<unsigned> g_req_other_n{0};      // requests of a caller not known (logged a few times)
std::atomic<bool> g_qs_sweep{false};         // game thread -> worker: remove the game's own quick saves from the co-op folder
std::atomic<bool> g_allow{false};                // the mod's own world start is running (game thread)
std::atomic<long long> g_allow_until_ms{0};      // the hidden-run fallback: the gate open until then
std::atomic<unsigned> g_blocked{0};
std::atomic<bool> g_tick_player{false};          // a local player exists (last tick)

SRWLOCK g_mx = SRWLOCK_INIT;  // everything below shared by the game thread (hooks, Tick) and the worker
stx::GameVersion g_version;   // this game's (game thread, first tick)
bool g_version_ready = false;
std::string g_version_note;

std::uint32_t g_account = 0;   // the account the game runs as (steam::QuerySelfId, game thread): its save folder's name

// Host
struct HostEvent {
    int type = 0, index = 0;
    char slot[stx::kSlotNameChars + 1] = {};
    stx::Reason reason = stx::Reason::title_continue;
    bool approx = false;   // the newest autosave stands in (index -2)
    bool newest = false;   // the newest save of any kind (late join, "offer now")
    std::uint32_t load_counter = 0;
    double t = 0;
    std::uint64_t ft = 0;  // the wall clock (FILETIME) at detection: compared with the slots' write times
    stx::Story story;      // reason story_follow: the host's story at the save's start (sent as STORY before the OFFER)
    bool down = false;     // round 38 (G31): the partner is down and asked for the newest save: offered even when she has it
    // More than two players: who gets the offer (bit k: guest k + 1, link slot k). Every load of the host's (title / in-world loads,
    // New Game's first save, the debug "offer now") goes to everybody; the story follow to those who need it; a guest's own late
    // join and the first guest's down ask to that guest only: the others keep their places. `skip`: guests left out because they
    // need nothing; anybody else not in `to` gets the newest save by a late join of her own (GuestSession::missed).
    std::uint8_t to = 0xFF, skip = 0;
};
// The host's current world: the slot it was loaded from and when (title Continue / Load, in-world Load, New Game). "The
// newest save" (Retry, late join) is only ever a slot written since that load, else this slot itself
// (rules::NewestCandidates): never an older world's newer-looking autosave.
char g_world_slot[stx::kSlotNameChars + 1] = {};
std::uint64_t g_world_ft = 0;
std::deque<HostEvent> g_events;
std::uint32_t g_load_counter = 0;
// Round 32 D: the host's world counter (WorldReady: the world the shared vehicles, world share and BT sync compare across the
// link) apart from the offer counter (STX1's load_counter). Every real host load (title Continue / Load, New Game's first
// save, in-world Load, Retry, late join, Command 2) sets both; a story-follow offer moves only the offer counter, so the
// host's world stays and the guest that follows the story keeps the host's world counter (STORY.world_counter).
std::uint32_t g_world_counter = 0;
bool g_new_game = false;          // New Game: the first save is offered when it appears
bool g_new_game_baseline = false; // the worker takes the slots' write times first
char g_test_forget[stx::kSlotNameChars + 1] = {};  // hidden tests (Command 9): a slot dropped from the New Game baseline
double g_last_detect_ms = -1e18;
int g_last_detect_type = -100, g_last_detect_index = -100;
bool g_player_since_detect = true;
std::uintptr_t g_detect_player = 0;
game::Guid g_detect_guid;
bool g_detect_load = false, g_detect_gone = false;  // r25 (rules::LoadReachedWorld), since that detection
stx::HostPhase g_host_phase = stx::HostPhase::title;
bool g_host_load_pending = false;
double g_host_load_ms = 0;
std::uint32_t g_retry_counter = 0;   // round 38 (G34): the load # of the host's newest Retry (0 none)

// Guest (game thread <-> worker)
struct PendingLoad {
    bool ready = false;
    bool taken = false;  // the game thread copied it (its load runs): the worker may no longer replace it
    int slot = -1;
    stx::Offer offer;
    std::string title;   // the save's [Slot] Title
    std::uint32_t session = 0;  // the link session it came in: its STORY is of the same one (LoadedWorld)
};
PendingLoad g_pending;
// Round 38 (G32): the host save the guest's world came from (set when its load reached the world), and a redirected load
// request (H_wreq: the game's load of that save is already requested) for the tick's wait for the world.
PendingLoad g_world_job;
bool g_world_job_have = false;
struct Redirect {
    bool posted = false;
    bool from_pending = false;   // the save that waited for her (its RESULT goes to the host), else the one she was in
    PendingLoad job;
    std::uintptr_t player = 0;   // her player when the request came (the world is new once another one is stable)
    game::Guid guid;
    char kind[24] = {};
    unsigned n = 0;
};
Redirect g_redirect;
int g_load_result = -1;          // game thread -> worker: a stx::ResultCode
bool g_guest_world = false;      // the guest's game is in a world (session and player)
// Review fix (round 32 D): the guest's own load serial (LocalWorldSerial), moved by every load of a host save that reached
// the world (a story follow too). The guest's WorldReady counter is the host's world and stays across a story-follow load;
// what is keyed on "this game's world was rebuilt" (suit_colour) uses this one, as it used the load counter before.
std::uint32_t g_local_world = 0;
// The shared vehicles' notice (vehicle_share.cpp: "Summoning...", why the real vehicles are off): shown in the banner
// while no session notice is.
char g_vnotice[200] = {};
bool g_vnotice_warn = false;
double g_vnotice_until = 0;
bool g_guest_title = true;       // the guest's game session is 0
// Why the guest's title is not shown in the game's own menu (title_wait.cpp; "" = it is): the full-screen panel then.
char g_title_off[160] = {};

// What the screens show (worker -> game thread)
struct Ui {
    bool connected = false, ever_connected = false;
    double connected_since = 0;
    char peer_name[64] = {};
    // guest
    bool have_host_state = false;
    stx::State host_state;
    double last_host_msg_ms = 0;
    bool receiving = false;
    std::uint32_t have = 0, size = 0;
    char offer_slot[stx::kSlotNameChars + 1] = {};
    stx::Reason offer_reason = stx::Reason::title_continue;
    bool version_mismatch = false;
    char host_build[stx::kBuildChars + 1] = {};
    char refused[160] = {};
    // host
    bool have_gstate = false;
    stx::GState gstate;
    double last_gstate_ms = 0;
    bool have_guest_version = false;
    char guest_build[stx::kBuildChars + 1] = {};
    bool guest_version_mismatch = false;
    stx::Sender::Phase sender_phase = stx::Sender::Phase::idle;
    std::uint32_t sent = 0, offer_size = 0;
    std::uint32_t partner_loaded_counter = 0;
    double partner_loaded_ms = 0;
    char offer_problem[160] = {};   // why the last load could not be offered ("" = it was)
};
Ui g_ui;

// Round 32 D, story follow (docs/coop-session.md "Story follow"). Worker <-> game thread under g_mx:
rules::StoryBook g_story_rx;     // guest: the host's last STORYs (load_counter names the offer)
unsigned g_story_mismatch_n = 0; // guest, game thread -> worker: a verify found the story differs (GSTATE refused 7 for 3 s)
std::uint8_t g_story_rearm = 0;  // host, worker -> game thread: these guests' (bit k: link slot k) GSTATE said story_mismatch
// More than two players: what the game thread needs of each guest's save session (GuestSession; slot 0's from g_ui). Worker -> game
// thread. A two-player host does not read it.
struct SlotUi {
    bool connected = false, have_gstate = false, mismatch = false, busy = false;
    stx::GuestPhase phase = stx::GuestPhase::waiting;
    double gstate_ms = 0;
    double late_ms = -1e18;  // her last late join's offer
};
SlotUi g_slot_ui[link::kMaxGuests];
static_assert(rules::kGuestSlots == link::kMaxGuests);
bool Star() noexcept { return link::Players() > 2; }  // a host of more than two players
// Game thread only:
struct StoryHost {
    int ready = -1;               // -1 not checked yet, 0 off (a byte check failed), 1 on
    rules::StoryTrigger trig;
    std::uint32_t world = 0;      // the world counter the baseline belongs to
    double next_probe_ms = 0;
    bool was_busy = false;
    unsigned seen = 0;            // saveguard::FinishedCount as taken
    sr::Summary snap, queued, last, quick;  // quick: r25, the story of trig.quick
    std::uint32_t salt = 0;       // hidden tests (story_follow 9): a fake story change
    unsigned fakes = 0;
    // Re-arms after a guest's story_mismatch since the last real change (at most 2 each; two players: [0]). `only`: the arm (or the
    // save waiting) is for these guests alone, the others have that story (0: for everybody, any real change).
    std::uint8_t rearms[link::kMaxGuests] = {};
    std::uint8_t only = 0;
    void RealArm() noexcept {
        for (std::uint8_t& n : rearms) n = 0;
        only = 0;
    }
    double queued_ms = 0;         // more than two players: when the save that waits was written
    double held_since = 0;        // ... and since when it waits for a guest who is busy (0: it does not)
    double note_until = 0;        // the host's banner: the partner follows at the next save
    std::uint32_t last_offer = 0; // the last story-follow offer's load counter
    bool told_wait = false;
    std::uint32_t section_seen = 0;  // round 32 E: scene::GetSectionEvents().edges as taken
    std::uint64_t save_ft = 0;    // the save system went busy (FILETIME, 2 s early): a slot written since is that save's
    std::uint32_t down_told = 0;  // round 38 (G31): the partner's ask whose wait was logged
    std::uint32_t repat_done = 0;  // round 38 (G34): the Retry (its load #) whose next save is armed already (once per Retry)
    // Round 39 (M5 G42): the host's orders in progress at the last probe (the order edges) and the follow save (coop_rules.hpp).
    sr::Summary ord_prev;
    bool have_ord = false;
    rules::FollowSave fs;
    bool fs_off = false;          // the follow save's call failed its checks or faulted: never again this run (one line)
    char fs_told[192] = {};       // the follow save's last logged wait (each distinct one once)
    double fs_post_note = 0;      // the host's banner while a follow save of ours is written
    // Round 39 (M5 G44): the world progress (story::ReadProgress) last read in this world and the one before it (the arm's log).
    sr::Progress prog, prog_prev;
    bool have_prog = false;
    bool low_told = false;        // the armed trigger was logged as low priority (a story change joining it is logged once)
    // Round 44 (M10 G80): the auto-pavers seen complete in this world (road_rules.hpp), the ones newly complete since the last
    // probe's edge (HostRoadEdge) and the road part of the key (KeysOf).
    roadrules::Tracker roads;
    std::vector<std::uint32_t> road_new;
    bool road_unread_told = false;
    std::uint32_t postgame_seen = 0;  // round 47 (M13 G112): g_postgame_req as taken
    // GitHub issue #2 r5 stage 3: the guest's RESYNC (g_resync_req as taken), armed at the end of the host's own cutscene
    std::uint32_t resync_seen = 0;
    bool resync_pending = false, resync_told_wait = false;
    std::uint32_t resync_cut = 0;
    int resync_reason = 0;
    std::uint8_t resync_slots = 0;
    double resync_rx_ms = 0, resync_quiet_since = 0;
};
StoryHost g_sh;
// GitHub issue #2 r5 stage 3: the guest's RESYNC asks (HostCutResync, game thread; a counter so none is lost) and the newest one's
// host cut and reason
std::atomic<std::uint32_t> g_resync_req{0};
std::atomic<std::uint32_t> g_resync_cut{0};
std::atomic<int> g_resync_reason{0};
std::atomic<unsigned> g_resync_slots{0};  // bit k: link slot k asked
// Round 47 (M13 G112): section_content's post-game returns (HostPostGameReturn, game thread; a counter so none is lost) and the
// seconds since the staff roll's end of the newest.
std::atomic<std::uint32_t> g_postgame_req{0};
std::atomic<double> g_postgame_after{0};
struct StoryGuest {
    std::uint32_t counter = 0;    // the story-follow offer the gate is for (its load_counter)
    double since = 0, clean_since = 0;
    char reason[40] = {};         // the block logged last ("" = clean)
    bool waiting = false;         // the gate holds a received story-follow save (the banner)
    bool by_cap = false;          // the gate opened by the cap: the load call re-checks StoryCapBlock only (else StoryFollowBlock)
    bool by_down = false;         // round 35 S0: opened while she is down in a section (the Seam alone does not hold it then)
    double count_since = 0;       // round 39 (G43): the cap's 10 s countdown started then (0: none)
    char cap_told[40] = {};       // ... the cap's block logged last ("" = none)
    bool verify = false;         // after the load: compare our story with the host's STORY
    stx::Story want;
    double next_verify = 0, verify_until = 0;
    double tp_at = 0, tp_until = 0;   // the teleport to the host once its position is known
    const char* tp_what = "story follow";   // round 38 (G32): what the teleport follows (the log)
    bool tp_repat = false;        // round 38 (G34): the teleport after the host's Retry waits for his world (RepatriationTpStep)
    bool tp_repat_told = false;   // ... its wait logged
    double tp_held_since = 0;     // review fix (#27): the move guard refused this teleport first then (0: not held)
    bool tp_hold_told = false;    // ... its hold logged and told in her info log
    std::uint32_t repat_counter = 0;  // ... the Retry's load #
    char last[160] = {};          // the last verify, for the status
};
StoryGuest g_sg;
// Round 24 (r24, boss_end_follow; rules::BossEndStep / BossEndHeld): her boss state after the lock refused its order. Game thread.
rules::BossEndTrack g_boss_end;
rules::HostOrderBook g_host_book;  // ... and the host's orders as his ORD1s told them
struct BossEndRead {
    double next_ms = 0;            // her story read again (1 Hz while it matters)
    bool ok = false;
    storyrules::Summary s;
    bool hers_has = false;         // the refused order (main or sub) is in progress in her game
    std::uint32_t counter = 0;     // the waiting save the last line was for
    const char* told = "";         // the last line's reason ("" = none yet, nullptr = released)
    std::uint32_t stale = 0;       // this waiting save is from before the fight's end: given up (BossEndDrop)
} g_boss_read;
// Round 35 S0 (scene_sync.cpp SetStoryDownForce): the guest down (KnotSpace / PlayerDied) in a section for 20 s. Game thread.
bool g_story_down_force = false;
bool g_story_down_open = false;  // round 38 (G31): ... down 3 s in an open region instead

// Worker-only
stx::Sender g_sender;
stx::SandboxPartStore* g_store = nullptr;
stx::Receiver* g_rx = nullptr;
stx::SandboxTarget g_target;
std::uint32_t g_gen = 0;
HANDLE g_worker = nullptr;

struct Lock {
    Lock() noexcept { AcquireSRWLockExclusive(&g_mx); }
    ~Lock() { ReleaseSRWLockExclusive(&g_mx); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

const char* ReasonText(stx::Reason r) noexcept {
    switch (r) {
        case stx::Reason::title_continue: return "title Continue";
        case stx::Reason::title_load: return "title Load";
        case stx::Reason::new_game_first_save: return "the first save of a New Game";
        case stx::Reason::in_world_load: return "in-world Load";
        case stx::Reason::retry: return "Retry";
        case stx::Reason::late_join: return "late join";
        case stx::Reason::story_follow: return "story follow";
    }
    return "?";
}

std::string Hex8(const stx::Sha256& s) { return stx::ShaHex(s).substr(0, 16); }

// ---------------------------------------------------------------- byte checks
unsigned CheckSites() noexcept {
    unsigned failed = 0;
    for (const Site& s : kSites)
        if (!mem::CodeMatches(A(s.va), s.sig)) {
            Log("[coop] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
            failed |= s.groups;
        }
    // Round 38 (G32): the guest's load request callers name the function they call.
    if (!(failed & kGuestReq))
        for (const ReqSite& r : kReqSites)
            if (!mem::CodeMatches(A(r.call), "E8 ?? ?? ?? ??") || mem::RipTarget(A(r.call), 1, 5) != A(kWorldLoadReq)) {
                Log("[coop] byte check FAILED: %s at 0x%llX does not call the in-world load request", r.name, static_cast<unsigned long long>(r.call));
                failed |= kGuestReq;
                break;
            }
    // The globals as the game's own code names them (RIP-relative operands).
    if (!(failed & kCommon) && (mem::RipTarget(A(kContinueLast), 3, 8) != A(kSessionGlobal) ||
                                mem::RipTarget(A(kContinueLast + 0xD), 3, 7) != A(kAppGlobal))) {
        Log("[coop] byte check FAILED: ContinueLastSave does not name the session 0x%llX and app 0x%llX globals",
            static_cast<unsigned long long>(kSessionGlobal), static_cast<unsigned long long>(kAppGlobal));
        failed |= kCommon;
    }
    if (!(failed & kQuit) && mem::RipTarget(A(kQuitGame), 3, 7) != A(kSessionGlobal)) {
        Log("[coop] byte check FAILED: QuitGame does not name the session global");
        failed |= kQuit;
    }
    if (!(failed & kDanger) && mem::RipTarget(A(kInDanger), 3, 7) != A(kDangerGlobal)) {
        Log("[coop] byte check FAILED: the in-danger query does not name its manager 0x%llX", static_cast<unsigned long long>(kDangerGlobal));
        failed |= kDanger;
    }
    return failed;
}

std::uintptr_t Session() noexcept { return mem::Q(A(kSessionGlobal)); }

// ---------------------------------------------------------------- game calls (game thread, SEH; no C++ objects here)
bool CallResolve(std::uint8_t type, std::uint8_t index, char* out, std::size_t cap) noexcept {
    out[0] = 0;
    __try {
        std::uintptr_t str = 0;
        std::uint8_t a = 0, b = 0;
        std::uint16_t id = 0;
        std::uint64_t c = 0;
        reinterpret_cast<FnResolve>(A(kSlotName))(&str, type, index, &a, &b, &id, &c);
        if (str) {
            const char* p = reinterpret_cast<const char*>(str);
            std::size_t i = 0;
            for (; i + 1 < cap && p[i]; ++i) out[i] = p[i];
            out[i] = 0;
        }
        reinterpret_cast<FnVoid1>(A(kStrRelease))(reinterpret_cast<std::uintptr_t>(&str));
        return out[0] != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
        return false;
    }
}

bool CallVersion(char* build, std::size_t cap, std::uint32_t* version, std::uint32_t* flags) noexcept {
    build[0] = 0;
    __try {
        const std::uintptr_t s = reinterpret_cast<FnBuild>(A(kBuildString))();
        const char* p = s ? *reinterpret_cast<const char* const*>(s) : nullptr;
        if (p) {
            std::size_t i = 0;
            for (; i + 1 < cap && p[i]; ++i) build[i] = p[i];
            build[i] = 0;
        }
        *version = reinterpret_cast<FnU8>(A(kSaveVersion))();
        *flags = reinterpret_cast<FnFlags>(A(kSaveFlags))(0);
        return build[0] != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int CallRefreshAndHas(int slot) noexcept {  // 1 exists, 0 missing, -1 fault
    __try {
        reinterpret_cast<FnRefresh>(A(kSlotRefresh))(0);
        if (!g_load_call) return 1;  // fallback: no "exists" call
        return reinterpret_cast<FnHasSlot>(A(kHasSlot))(A(kAppGlobal), 1, static_cast<std::uint8_t>(slot)) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

int CallTitleLoad(int slot) noexcept {  // the call's u8 result, -1 fault
    __try {
        g_allow.store(true);
        const std::uint8_t r = o_tload ? o_tload(A(kAppGlobal), 1, static_cast<std::uint8_t>(slot)) : 0;
        g_allow.store(false);
        return r;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_allow.store(false);
        return -1;
    }
}

// The mod's own load call: its request to 0x14362D750 passes the guest's redirect (g_own_wreq).
bool CallPauseLoad(int slot) noexcept {
    __try {
        g_own_wreq.store(true);
        reinterpret_cast<FnPauseLoad>(A(kPauseLoad))(A(kAppGlobal), 1, static_cast<std::uint8_t>(slot));
        g_own_wreq.store(false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_own_wreq.store(false);
        return false;
    }
}

bool CallQuit() noexcept {
    __try {
        reinterpret_cast<FnQuit>(A(kQuitGame))();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Hidden tests only (Command 5): the pause menu's Load of (type, index) on this game.
bool CallPauseLoadAny(int type, int index) noexcept {
    __try {
        g_own_wreq.store(true);
        reinterpret_cast<FnPauseLoad>(A(kPauseLoad))(A(kAppGlobal), static_cast<std::uint8_t>(type), static_cast<std::uint8_t>(index));
        g_own_wreq.store(false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_own_wreq.store(false);
        return false;
    }
}

// Hidden tests only (Command 7): the checkpoint retry as the Game Over screen's caller 0x142DCAC60 makes it:
// 0x14362D750(session+0x2A0, 4, -2, 2, 5, -1, 1), only while 0x14362B4A0(session+0x2A0) says a checkpoint exists. Through
// the hook, so the host's detection sees it as it would see a real Retry. Mode 0: only with a checkpoint; 1: only ask;
// 2: request it even without one. Every other load request clears the checkpoint record (memset of session+0x2A0+0xC8),
// so a freshly loaded world has none until play passes a checkpoint (runs 20261119-072858 and -073105: absent for 3 minutes).
// With (index -2, reason 5) and no checkpoint, 0x14362D750 checks 0x14362B4A0 itself and returns without acting or
// clearing anything: mode 2 only lets the host's detection see a Retry. 1 requested, 2 requested without a checkpoint,
// 0 no checkpoint, -1 fault.
int CallRetry(int mode) noexcept {
    __try {
        const std::uintptr_t session = *reinterpret_cast<const std::uintptr_t*>(A(kSessionGlobal));
        if (!session) return 0;
        const bool have = reinterpret_cast<std::uint8_t (*)(std::uintptr_t)>(A(kRetryGuard))(session + 0x2A0) != 0;
        if (mode == 1) return have ? 1 : 0;
        if (!have && mode != 2) return 0;
        reinterpret_cast<FnWorldReq>(A(kWorldLoadReq))(session + 0x2A0, 4, 0xFE, 2, 5, 0xFFFFFFFFull, 1);
        return have ? 1 : 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// ---------------------------------------------------------------- host detection (hooks, game thread)
std::uint64_t NowFt() noexcept {
    FILETIME f{};
    GetSystemTimeAsFileTime(&f);
    return (static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}

// A load the host's game starts: named (the slot cache's resolver) and its detection noted for the follow-up rule, before
// the game's own function runs (a follow-up request may come from inside it).
HostEvent PrepareHostLoad(int type, int index, stx::Reason reason, bool approx) noexcept {
    HostEvent ev;
    ev.type = type;
    ev.index = index;
    ev.reason = reason;
    ev.approx = approx;
    ev.t = link::NowMsPrecise();
    ev.ft = NowFt();
    if (index >= -1) CallResolve(static_cast<std::uint8_t>(type), static_cast<std::uint8_t>(index), ev.slot, sizeof(ev.slot));
    game::Entity* pl = nullptr;
    game::TryGetLocalPlayer(&pl);
    game::Guid pg;
    if (pl && !game::TryReadGuid(pl, &pg)) pl = nullptr;
    Lock l;
    g_last_detect_ms = ev.t;
    g_last_detect_type = type;
    g_last_detect_index = index;
    g_player_since_detect = false;
    g_detect_player = reinterpret_cast<std::uintptr_t>(pl);
    g_detect_load = g_detect_gone = false;
    g_detect_guid = pl ? pg : game::Guid{};
    return ev;
}

// The load is on its way: it gets the next load counter and is offered (worker).
void CommitHostLoad(HostEvent ev, const char* where, std::uint64_t extra_reason) noexcept {
    {
        Lock l;
        ev.load_counter = ++g_load_counter;
        g_world_counter = g_load_counter;
        g_events.push_back(ev);
        g_new_game = false;
        g_host_load_pending = true;
        g_host_load_ms = ev.t;
        if (ev.reason == stx::Reason::title_continue || ev.reason == stx::Reason::title_load || ev.reason == stx::Reason::in_world_load) {
            std::memcpy(g_world_slot, ev.slot, sizeof(g_world_slot));   // a Retry stays in the same world
            g_world_ft = ev.ft;
        }
    }
    char rs[40] = "";
    if (extra_reason != ~0ull) std::snprintf(rs, sizeof(rs), ", reason %llu", static_cast<unsigned long long>(extra_reason));
    Log("[coop] host: %s (type 0x%X, index %d%s) -> %s (load #%u)", where, ev.type & 0xFF, ev.index, rs,
        ev.slot[0] ? ev.slot : ev.approx ? "the newest autosave of this world (it stands in for the in-memory checkpoint)" : "slot unknown",
        ev.load_counter);
}

void HostLoadSeen(int type, int index, stx::Reason reason, bool approx, const char* where, std::uint64_t extra_reason) noexcept {
    CommitHostLoad(PrepareHostLoad(type, index, reason, approx), where, extra_reason);
}

void GateBlocked(const char* what) noexcept {
    const unsigned n = g_blocked.fetch_add(1) + 1;
    if (n <= 20 || n % 50 == 0) Log("[coop] gate: BLOCKED %s #%u (the guest waits for the host's save)", what, n);
}
bool GateOpen() noexcept { return g_allow.load() || g_allow_until_ms.load() > static_cast<long long>(link::NowMsPrecise()); }
bool Guarding() noexcept { return g_role == 2 && g_active.load() && !GateOpen(); }

void H_flow(std::uintptr_t self) {
    if (Guarding()) {
        std::uint8_t sel = 0xEE;
        mem::Rd(self + 0x130, sel);
        // GitHub issue #3: the host's New Game together invite is open and she starts a New Game: her own, in her sandbox
        if (const std::uint32_t inv = ngt::GuestInvite(); inv && sel == 1) {
            Log("[coop] guest: New Game together #%u: the title's New Game start passes the gate (her own new world, saves redirected)", inv);
            ngt::GuestFlowPassed();
            o_flow(self);
            return;
        }
        char what[96];
        std::snprintf(what, sizeof(what), "the title menu's start (choice +0x130 = %u: %s)", sel,
                      sel == 0 ? "Continue" : sel == 1 ? "New Game" : sel == 3 ? "converted save" : "?");
        GateBlocked(what);
        return;
    }
    o_flow(self);
}

void H_decide(std::uintptr_t self) {
    if (Guarding()) {
        // Round 38 (G32): in the world (the pause menu's or the Game Over screen's Load) the decision goes on when her load
        // requests are redirected: the request it makes loads the host's save instead (H_wreq). At the title: blocked.
        if (g_guest_wreq && Session() != 0) {
            Log("[coop] guest: the load page's decision in the world: the load it requests goes to the host's save instead");
            o_decide(self);
            return;
        }
        GateBlocked("the load page's decision");
        return;
    }
    o_decide(self);
}

std::uint8_t H_tload(std::uintptr_t app, std::uint8_t type, std::uint8_t index) {
    if (Guarding()) {
        char what[80];
        std::snprintf(what, sizeof(what), "a title load (type 0x%X, index %d)", type, static_cast<std::int8_t>(index));
        GateBlocked(what);
        return 0;
    }
    const bool host = g_role == 1 && g_active.load();
    const bool cont = type == 0xF && static_cast<std::int8_t>(index) == -1;
    HostEvent ev;
    if (host) ev = PrepareHostLoad(type, static_cast<std::int8_t>(index), cont ? stx::Reason::title_continue : stx::Reason::title_load, false);
    const std::uint8_t r = o_tload(app, type, index);
    if (host) {
        // Offered only when the game took the load (0 = refused: the host stays at its title, so must the partner).
        if (r) CommitHostLoad(ev, cont ? "title Continue" : "title Load", ~0ull);
        Log("[coop] host: the title load returned %u%s", r, r ? "" : ": the game refused it, nothing is offered");
    }
    return r;
}

std::uint64_t H_conv(std::uintptr_t app) {
    if (Guarding()) {
        GateBlocked("the converted-save load");
        return 0;
    }
    if (g_role == 1 && g_active.load()) HostLoadSeen(2, -1, stx::Reason::title_load, false, "converted save (quicksave, newest)", ~0ull);
    return o_conv(app);
}

void H_newworld(std::uintptr_t app, std::uintptr_t world) {
    if (Guarding()) {
        // GitHub issue #3: the invite's ticket (taken once, right after H_flow passed its New Game start)
        std::uint32_t ng = 0;
        std::uint32_t serial = 0;
        {
            Lock l;
            serial = g_local_world;
        }
        if (ngt::GuestTakeTicket(&ng, serial)) {
            Log("[coop] guest: New Game together #%u: her own new world starts in the sandbox (saves redirected, her saves refused, the "
                "game server gated); she loads the host's first save once it comes",
                ng);
            // GitHub issue #6: a new playthrough starts in the starting suit: a pick she remembered from another save is not for it
            suitcol::ForgetPick("New Game together");
            o_newworld(app, world);
            return;
        }
        GateBlocked("New Game (a new world)");
        return;
    }
    if (g_role == 1 && g_active.load()) {
        const double now = link::NowMsPrecise();
        std::uint32_t counter = 0;
        {
            Lock l;
            g_new_game = true;
            g_new_game_baseline = true;
            g_host_load_pending = true;
            g_host_load_ms = now;
            g_last_detect_ms = now;
            g_last_detect_type = -1;
            g_last_detect_index = -1;
            g_player_since_detect = false;
            g_detect_player = 0;
            g_detect_load = g_detect_gone = false;
            g_world_slot[0] = 0;   // a new world: no slot yet (its first save names it)
            g_world_ft = NowFt();
            counter = g_load_counter;
        }
        // GitHub issue #3: a partner that takes it starts her own New Game alongside (the birthday pages wait for each other)
        const char* why = nullptr;
        if (ngt::HostInvite(counter, &why))
            Log("[coop] host: New Game together #%u: the partner is invited (her own New Game in her sandbox; the first cutscene waits for "
                "both; she loads your first save; the slots are watched read only, 1 Hz)",
                ngt::HostActive());
        else
            Log("[coop] host: New Game: the partner joins at your first save (the slots are watched read only, 1 Hz)%s%s", why ? "; no New Game together: " : "",
                why ? why : "");
    }
    o_newworld(app, world);
}

// Round 38 (G32, docs/coop-session.md "The guest's Game Over"): the guest's in-world load request. Her Game Over Continue,
// the checkpoint Retry, the Load page and a mission retry never load a save of her own copy: the host's save that waits for
// her (else the one she is in) is loaded instead through the game's own pause-menu load 0x142636990 (the same call the
// Game Over screen's Load makes), the game's request is dropped, and the tick waits for the new world and teleports her to
// the host. True: the request was handled here (the caller returns without calling the game's function).
bool GuestReqRedirect(std::uint64_t type, std::uint64_t index, std::uint64_t reason, std::uintptr_t ret) {
    const int t = static_cast<int>(type & 0xFF);
    const int i = static_cast<std::int8_t>(index & 0xFF);
    const unsigned rs = static_cast<unsigned>(reason & 0xFF);
    rules::GuestReqIn in;
    in.own = g_own_wreq.load();
    in.in_world = Session() != 0;
    in.caller = rules::GuestReqCaller::other;
    if (g_test_req.load()) in.caller = rules::GuestReqCaller::test_retry;
    else
        for (const ReqSite& r : kReqSites)
            if (ret == A(r.call) + 5) in.caller = r.caller;
    in.load_busy = g_guest_load_busy.load();
    {
        Lock l;
        in.pending = g_pending.ready && !g_pending.taken;
        in.current_slot = g_world_job_have ? g_world_job.slot : -1;
        if (g_redirect.posted) in.load_busy = true;
    }
    const rules::GuestReqAct act = rules::DecideGuestReq(in);
    const char* kind = rules::GuestReqCallerName(in.caller);
    if (act == rules::GuestReqAct::pass) {
        if (!in.own && in.in_world && in.caller == rules::GuestReqCaller::other) {
            const unsigned n = g_req_other_n.fetch_add(1) + 1;
            if (n <= 5)
                Log("[coop] guest: in-world load request (type 0x%X, index %d, reason %u) from 0x%llX (a caller not known): the game's own request goes on",
                    t, i, rs, static_cast<unsigned long long>(ret - mem::Base() + kImage));
        }
        return false;
    }
    if (act == rules::GuestReqAct::none) {
        Log("[coop] guest: in-world load request (%s: type 0x%X, index %d, reason %u): no host save to load instead; the game's own request goes on", kind, t,
            i, rs);
        return false;
    }
    if (act == rules::GuestReqAct::swallow) {
        Log("[coop] guest: in-world load request (%s: type 0x%X, index %d, reason %u) dropped: the host's save is already being loaded", kind, t, i, rs);
        return true;
    }
    bool from_pending = act == rules::GuestReqAct::pending;
    PendingLoad job;
    {
        Lock l;
        if (from_pending && g_pending.ready && !g_pending.taken) {
            g_pending.taken = true;
            job = g_pending;
        } else if (g_world_job_have) {
            from_pending = false;
            job = g_world_job;
        } else {
            return false;
        }
    }
    const auto untake = [&]() {
        if (!from_pending) return;
        Lock l;
        if (g_pending.taken && g_pending.offer.load_counter == job.offer.load_counter) g_pending.taken = false;
    };
    game::Entity* pl = nullptr;
    game::TryGetLocalPlayer(&pl);
    game::Guid pg;
    if (pl && !game::TryReadGuid(pl, &pg)) pl = nullptr;
    const int has = CallRefreshAndHas(job.slot);
    if (has <= 0) {
        Log("[coop] guest: in-world load request (%s: type 0x%X, index %d, reason %u): the host's save manualsave%d %s; the game's own request goes on", kind,
            t, i, rs, job.slot, has == 0 ? "is MISSING from the slot cache" : "check FAULTED");
        untake();
        return false;
    }
    if (!CallPauseLoad(job.slot)) {
        Log("[coop] guest: in-world load request (%s: type 0x%X, index %d, reason %u): the load of the host's save manualsave%d FAULTED; the game's own "
            "request goes on",
            kind, t, i, rs, job.slot);
        untake();
        return false;
    }
    const unsigned n = g_req_n.fetch_add(1) + 1;
    {
        Lock l;
        if (from_pending && g_pending.taken && g_pending.offer.load_counter == job.offer.load_counter) g_pending.ready = false;
        g_redirect.posted = true;
        g_redirect.from_pending = from_pending;
        g_redirect.job = job;
        g_redirect.player = reinterpret_cast<std::uintptr_t>(pl);
        g_redirect.guid = pl ? pg : game::Guid{};
        std::snprintf(g_redirect.kind, sizeof(g_redirect.kind), "%s", kind);
        g_redirect.n = n;
    }
    g_guest_load_busy.store(true);
    Log("[coop] guest: in-world load request #%u (%s: type 0x%X, index %d, reason %u) -> the host's newest save #%u (manualsave%d, %s) loads instead "
        "(0x142636990); then the teleport to the host",
        n, kind, t, i, rs, job.offer.load_counter, job.slot, from_pending ? "it was waiting for you" : "the one you are in");
    return true;
}

std::uint64_t H_wreq(std::uintptr_t s, std::uint64_t type, std::uint64_t index, std::uint64_t a, std::uint64_t reason, std::uint64_t c, std::uint64_t d) {
    if (g_role == 2) {
        if (g_guest_wreq && g_active.load() && GuestReqRedirect(type, index, reason, reinterpret_cast<std::uintptr_t>(_ReturnAddress()))) return 0;
        return o_wreq(s, type, index, a, reason, c, d);
    }
    if (g_role == 1 && g_active.load()) {
        const int t = static_cast<int>(type & 0xFF);
        const int i = static_cast<std::int8_t>(index & 0xFF);
        const double now = link::NowMsPrecise();
        bool follow_up = false;
        std::uint32_t counter = 0;
        {
            Lock l;
            follow_up = rules::IsFollowUp(Session() == 0, now, g_last_detect_ms, g_player_since_detect, t, i, g_last_detect_type, g_last_detect_index);
            counter = g_load_counter;
        }
        if (follow_up)
            Log("[coop] host: in-world load request (type 0x%X, index %d, reason %llu): the game's own follow-up of load #%u, not a new load", t, i,
                static_cast<unsigned long long>(reason & 0xFFFFFFFF), counter);
        else if (i == -2) {
            HostLoadSeen(t, -2, stx::Reason::retry, true, "Retry (the in-memory checkpoint)", reason & 0xFFFFFFFF);
            // Round 38 (G34, docs/coop-session.md "The host's Retry"): the repatriation. The newest autosave goes to the partner at
            // once (approx: the checkpoint has no file); she is teleported to you once you are back in the world, and your game's
            // next save is offered to her (HostStoryTick: repat_done), which brings her the mission state of your retry.
            std::uint32_t n = 0;
            {
                Lock l;
                n = g_retry_counter = g_load_counter;
            }
            Log("[coop] host: repatriation (load #%u): your Retry: the partner loads your newest autosave now and is teleported to you once you "
                "are back in the world; your game's next save is offered to her (none is forced)",
                n);
        } else
            HostLoadSeen(t, i, stx::Reason::in_world_load, false, "in-world Load", reason & 0xFFFFFFFF);
    }
    return o_wreq(s, type, index, a, reason, c, d);
}

bool HookOne(std::uintptr_t va, void* detour, void** orig, const char* name) noexcept {
    void* target = reinterpret_cast<void*>(A(va));
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) Log("[coop] hook %s (0x%llX) failed: %s", name, static_cast<unsigned long long>(va), MH_StatusToString(s));
    return s == MH_OK;
}

// ---------------------------------------------------------------- files (worker thread)
std::wstring EnvW(const wchar_t* name) {
    wchar_t buf[600] = {};
    const DWORD n = GetEnvironmentVariableW(name, buf, 600);
    return n > 0 && n < 600 ? std::wstring(buf, n) : std::wstring();
}

std::wstring Widen(const char* s) {
    std::wstring w;
    for (; s && *s; ++s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*s)));
    return w;
}

bool IsDigits(const wchar_t* s) {
    if (!s || !*s) return false;
    for (; *s; ++s)
        if (*s < L'0' || *s > L'9') return false;
    return true;
}

std::uint32_t Account() {
    Lock l;
    return g_account;
}

// The digit (account) folders below `root`.
std::vector<std::wstring> DigitDirs(const std::wstring& root) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsDigits(fd.cFileName))
            out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

// The host's account folder as the game spells it (%USERPROFILE%\AppData\Local\KojimaProductions\DeathStrandingDC\<id>; a
// hidden run's redirect maps that spelling to its scratch copy). The account the game runs as (Steam, asked on the game
// thread); not known yet (Steam not ready): the one account folder there is. Never a guess between several accounts:
// "" and *why then (another account's save never leaves the PC, and the partner never gets another world).
std::wstring HostAccountDir(std::string* why) {
    const std::wstring root = EnvW(L"USERPROFILE") + L"\\AppData\\Local\\KojimaProductions\\DeathStrandingDC";
    if (const std::uint32_t id = Account()) {
        const std::wstring dir = root + L"\\" + std::to_wstring(id);
        const DWORD a = GetFileAttributesW(dir.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT)) return dir;
        if (why) *why = "your account's save folder does not exist (no save yet?)";
        return std::wstring();
    }
    const std::vector<std::wstring> dirs = DigitDirs(root);
    if (dirs.size() == 1) return root + L"\\" + dirs[0];
    if (why) {
        if (dirs.empty()) *why = "no account folder below the save folder";
        else
            *why = std::to_string(dirs.size()) + " Steam accounts have Death Stranding saves on this PC and Steam has not said which one this game "
                                                 "runs as yet: nothing is sent rather than another account's save";
    }
    return std::wstring();
}

bool TempExists(const std::wstring& account, const std::wstring& slot) {   // the game is writing the slot
    return GetFileAttributesW((account + L"\\" + slot + L"\\checkpoint.dattemp").c_str()) != INVALID_FILE_ATTRIBUTES;
}

// A slot's checkpoint.dat write time (GetFileAttributesEx opens nothing: the game's temp + rename is never in the way).
bool SlotTime(const std::wstring& account, const std::wstring& slot, std::uint64_t* t) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW((account + L"\\" + slot + L"\\checkpoint.dat").c_str(), GetFileExInfoStandard, &a)) return false;
    *t = (static_cast<std::uint64_t>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
    return true;
}

struct SlotInfo {
    std::string name;
    std::uint64_t time = 0;
};
// Every slot folder with a checkpoint.dat; autosave_only: autosaveN only.
std::vector<SlotInfo> ListSlots(const std::wstring& account, bool autosave_only) {
    std::vector<SlotInfo> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((account + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        char name[64] = {};
        std::size_t i = 0;
        bool ascii = true;
        for (; fd.cFileName[i] && i + 1 < sizeof(name); ++i) {
            if (fd.cFileName[i] > 127) ascii = false;
            name[i] = static_cast<char>(fd.cFileName[i]);
        }
        if (!ascii || !stx::IsSlotName(name)) continue;
        if (autosave_only && std::strncmp(name, "autosave", 8) != 0) continue;
        SlotInfo s;
        s.name = name;
        if (SlotTime(account, fd.cFileName, &s.time)) out.push_back(s);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

FILETIME NowFileTime() {
    FILETIME f{};
    GetSystemTimeAsFileTime(&f);
    return f;
}
std::uint64_t Ft(const FILETIME& f) { return (static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

// Read a host slot (read only) once its write has settled: equal SHA-256 over two reads, then validated. Each read
// opens, reads and closes at once (save_xfer.hpp: an open handle makes the game's rename of checkpoint.dattemp fail),
// never while a checkpoint.dattemp is there.
bool ReadHostSlot(const std::wstring& account, const std::string& slot, std::vector<std::uint8_t>& out, stx::CheckpointInfo* info, std::string* why) {
    const std::wstring wslot = Widen(slot.c_str());
    std::uint64_t t0 = 0;
    for (int i = 0; i < 40; ++i) {  // up to 10 s for a write in progress to settle (2 s without a change, no .dattemp)
        if (!SlotTime(account, wslot, &t0)) return *why = "no checkpoint.dat in " + slot, false;
        if (Ft(NowFileTime()) - t0 >= 20000000ull && !TempExists(account, wslot)) break;
        Sleep(250);
    }
    if (TempExists(account, wslot)) return *why = "the game is still writing " + slot + " (checkpoint.dattemp)", false;
    const ULONGLONG start = GetTickCount64();
    const stx::ReadStatus rs = stx::ReadSaveSnapshot(account + L"\\" + wslot + L"\\checkpoint.dat", out, 400, 3);
    if (rs != stx::ReadStatus::ok) return *why = std::string("read ") + stx::ReadStatusName(rs), false;
    std::uint64_t t1 = 0;
    if (!SlotTime(account, wslot, &t1) || t1 != t0) return *why = "the game wrote the slot again while it was read", false;
    const stx::CheckpointError ce = stx::ValidateCheckpoint(out.data(), out.size(), info);
    if (ce != stx::CheckpointError::ok) return *why = std::string("not a valid checkpoint.dat: ") + stx::CheckpointErrorName(ce), false;
    Log("[coop] host: read %s read only: %zu bytes, sha256 %s, two equal reads in %.2f s ('%s')", slot.c_str(), out.size(),
        Hex8(stx::Sha256Of(out.data(), out.size())).c_str(), static_cast<double>(GetTickCount64() - start) / 1000.0, info ? info->title.c_str() : "");
    return true;
}

// ---------------------------------------------------------------- the worker: host
struct HostWorker {
    double last_state_ms = 0;
    stx::State last_state;
    bool baseline_taken = false;
    std::vector<SlotInfo> baseline;
    std::wstring baseline_account;   // the folder the baseline was taken from ("" = none known then)
    double next_poll_ms = 0;
    double offer_ms = 0;
    std::uint64_t chunks0 = 0, bytes0 = 0, resumes0 = 0, restarts0 = 0;   // the sender's counters when the offer was made
    double last_late_ms = -1e18;
    std::uint64_t retransmits0 = 0;
    stx::Sender::Phase last_phase = stx::Sender::Phase::idle;
    double gen_ms = 0;
    bool told_no_reply = false;
    std::vector<std::uint8_t> story_msg;   // the STORY of the current offer (sent again before a reannounce)
    bool story_pending = false;            // more than two players: not queued yet; the OFFER waits for it (GuestSession)
    bool missed = false;                   // more than two players: GuestSession::missed of the first guest
    rules::XferTurn turn;                  // more than two players: whose save data goes out
    unsigned turn_slot = rules::XferTurn::kNone;
};
HostWorker g_hw;

void SetOfferProblem(const char* text) {
    Lock l;
    std::snprintf(g_ui.offer_problem, sizeof(g_ui.offer_problem), "%s", text);
}

// ---- More than two players (docs/coop-session.md "More than two players"): every further guest (link slot 1 and up) gets the host's
// save too, with an STX1 sender of her own on her own channel 4: every load of the host's (title Continue / Load, New Game's first
// save, in-world Load, Retry, the story follow) is offered to her as to the first guest, and the late-join rule runs for her apart.
// The offers share one counter (g_load_counter); a late join never moves the host's world counter (rules::GuestWorldCounter). Her
// other save-channel messages (GSTATE, STATE, WANT / RESULT) are hers only; the first guest's g_ui stays the first guest's.
struct GuestSession {
    stx::Sender sender;
    std::uint32_t gen = 0;
    bool was_connected = false;
    stx::State last_state;
    double last_state_ms = 0;
    bool have_gstate = false;
    stx::GState gstate;
    double last_gstate_ms = 0;
    bool have_version = false, version_mismatch = false;
    double last_late_ms = -1e18;
    double offer_ms = 0;
    // The STORY that goes before the current offer (the story follow's, or the one that names the world of a late join). Without it
    // she would count herself into another world, so her OFFER is held back until it was queued, and it goes again before every
    // OFFER of a new link session, which lost whatever was on its way.
    std::vector<std::uint8_t> story_msg;
    bool story_pending = false;
    bool missed = false;  // an offer for everybody went out without her (she was away or at her title): the newest save is offered to her
    stx::Sender::Phase last_phase = stx::Sender::Phase::idle;
    unsigned offers = 0, results_ok = 0;
};
GuestSession g_gs[link::kMaxGuests];  // [0] unused: the first guest's session is g_sender, g_hw and g_ui

// More than two players: the STORY for this offer ({}: it needs none). A late join's says only which world the host is in.
std::vector<std::uint8_t> StoryMessage(const HostEvent& ev, std::uint32_t xfer) {
    stx::Story st;
    if (ev.reason == stx::Reason::story_follow) {
        st = ev.story;
    } else if (ev.reason == stx::Reason::late_join) {
        Lock l;
        st.world_counter = g_world_counter;
    } else {
        return {};  // a load of the host's own: the offer's number is the world's
    }
    st.load_counter = ev.load_counter;
    std::uint8_t b[stx::kHeaderSize + stx::kStoryBody];
    const std::size_t n = stx::EncodeStory(xfer, st, b, sizeof(b));
    if (!n) Log("[coop] host: load #%u: no STORY could be made for it (xfer %u, episode %u): the guest takes the offer's number for her world", ev.load_counter, xfer,
                static_cast<unsigned>(st.episode));
    return std::vector<std::uint8_t>(b, b + n);
}

void GuestOffer(unsigned slot, const HostEvent& ev, const std::string& name, const std::vector<std::uint8_t>& bytes, double now) {
    GuestSession& g = g_gs[slot];
    const unsigned who = slot + 1;
    if (!link::GuestSlotConnected(slot)) {
        g.missed = true;
        return;
    }
    if (ev.reason == stx::Reason::story_follow && !ev.down && g.have_gstate && g.gstate.phase == stx::GuestPhase::world &&
        g.gstate.loaded_sha == stx::Sha256Of(bytes.data(), bytes.size())) {
        g.missed = false;
        Log("[coop] host: load #%u: guest %u has %s already (same sha256): no story follow offer to her", ev.load_counter, who, name.c_str());
        return;
    }
    stx::Offer o;
    o.load_counter = ev.load_counter;
    o.slot_type = static_cast<std::uint8_t>(ev.type);
    o.slot_index = static_cast<std::int8_t>(ev.index);
    stx::SetSlotName(o, name.c_str());
    o.approx = ev.approx;
    o.reason = ev.reason;
    {
        Lock l;
        o.version = g_version;
    }
    if (!g.sender.Offer(o, bytes.data(), bytes.size())) {
        Log("[coop] host: load #%u: guest %u's transfer refused the offer of %s (an older load counter than #%u?)", ev.load_counter, who, name.c_str(),
            g.sender.load_counter());
        return;
    }
    g.missed = false;
    g.story_msg = StoryMessage(ev, g.sender.xfer_id());
    g.story_pending = !g.story_msg.empty();
    g.offer_ms = now;
    ++g.offers;
    Log("[coop] host: guest %u: offer #%u (xfer %u): %s for %s, %u bytes, sha256 %s", who, ev.load_counter, g.sender.xfer_id(), name.c_str(),
        ReasonText(ev.reason), g.sender.offer().size, Hex8(g.sender.offer().sha).c_str());
}

void SessionOnMessage(unsigned slot, const stx::Message& m, double now) {
    GuestSession& g = g_gs[slot];
    const unsigned who = slot + 1;
    switch (m.h.kind) {
        case stx::Kind::want:
        case stx::Kind::result:
        case stx::Kind::abort:
            g.sender.OnMessage(m);
            if (m.h.kind == stx::Kind::want)
                Log("[coop] host: guest %u wants xfer %u from byte %u%s", who, m.h.xfer_id, m.want.next_offset, m.want.next_offset ? " (resume)" : "");
            if (m.h.kind == stx::Kind::result && m.h.xfer_id == g.sender.xfer_id()) {
                if (m.result.ok) ++g.results_ok;
                Log("[coop] host: guest %u's RESULT for load #%u: %s (%s); %.1f s since the offer", who, g.sender.load_counter(), m.result.ok ? "ok" : "FAILED",
                    stx::ResultCodeName(m.result.code), (now - g.offer_ms) / 1000.0);
            }
            if (m.h.kind == stx::Kind::abort) Log("[coop] host: guest %u aborted xfer %u: %s", who, m.h.xfer_id, stx::AbortCodeName(m.abort.code));
            return;
        case stx::Kind::gstate: {
            const bool changed = !g.have_gstate || g.gstate.phase != m.gstate.phase || g.gstate.loaded_load_counter != m.gstate.loaded_load_counter;
            const auto differs = [](const stx::GState& s) {
                return s.phase == stx::GuestPhase::refused && s.refuse_reason == static_cast<std::uint16_t>(stx::ResultCode::story_mismatch);
            };
            if (differs(m.gstate) && !(g.have_gstate && differs(g.gstate))) {
                Lock l;
                g_story_rearm = static_cast<std::uint8_t>(g_story_rearm | (1u << slot));  // HostStoryTick re-arms
            }
            g.have_gstate = true;
            g.gstate = m.gstate;
            g.last_gstate_ms = now;
            if (changed)
                Log("[coop] host: guest %u is %s (loaded #%u%s%s)", who, m.gstate.phase == stx::GuestPhase::waiting     ? "waiting"
                                                                          : m.gstate.phase == stx::GuestPhase::receiving ? "receiving"
                                                                          : m.gstate.phase == stx::GuestPhase::loading   ? "loading"
                                                                          : m.gstate.phase == stx::GuestPhase::world     ? "in the world"
                                                                                                                         : "REFUSED",
                    m.gstate.loaded_load_counter, m.gstate.refuse_reason ? ", reason " : "",
                    m.gstate.refuse_reason ? stx::ResultCodeName(static_cast<stx::ResultCode>(m.gstate.refuse_reason)) : "");
            return;
        }
        case stx::Kind::state: {
            stx::GameVersion mine;
            {
                Lock l;
                mine = g_version;
            }
            const bool first = !g.have_version;
            g.have_version = true;
            g.version_mismatch = !stx::SameVersion(m.state.version, mine);
            if (first)
                Log("[coop] host: guest %u's game: build '%s': %s", who, m.state.version.build,
                    g.version_mismatch ? "DIFFERS from ours: nothing is offered to her (update both games)" : "same as ours");
            return;
        }
        default: return;   // New Game together and the rest: the first guest's only
    }
}

void HostOffer(const HostEvent& ev, double now);

// A late join's offer of the newest save to one guest. `late` is never none.
void OfferLateJoin(unsigned slot, rules::LateJoin late, double now) {
    HostEvent ev;
    ev.type = 4;
    ev.index = -1;
    ev.newest = true;
    ev.reason = stx::Reason::late_join;
    ev.to = static_cast<std::uint8_t>(1u << slot);   // her own: the other guests keep their places
    {
        Lock l;
        ev.load_counter = ++g_load_counter;
        // With two players the host counts himself into the joining guest's world. With more that would split the others from him: his
        // world keeps its number and her STORY names it (StoryMessage). 0: he is in no world he counted yet.
        if (!Star() || !g_world_counter) g_world_counter = g_load_counter;
        g_slot_ui[slot].late_ms = link::NowMsPrecise();
    }
    char who[24];
    std::snprintf(who, sizeof(who), slot ? "guest %u" : "the partner", slot + 1);
    Log("[coop] host: %s %s: offering %sthe newest save (late join, load #%u)", who,
        late == rules::LateJoin::older_world ? "is in an older world" : "is waiting while you are in the world", slot ? "her " : "", ev.load_counter);
    HostOffer(ev, now);
}

// More than two players: the STORY of a held offer first. True: the sender may send.
bool StoryGoesFirst(unsigned slot, const std::vector<std::uint8_t>& msg, bool& pending, const stx::Sender& sender) {
    if (!pending) return true;
    if (!link::SendSaveTo(slot, msg.data(), msg.size())) return false;  // no room or no line: tried again on the next pass
    pending = false;
    Log("[coop] host: STORY for guest %u's offer #%u (xfer %u) sent before it", slot + 1, sender.load_counter(), sender.xfer_id());
    return true;
}

// HostWork's tail (the worker thread): a further guest's link session, messages, late join, STATE and the sender's output.
void SessionWork(unsigned slot, stx::HostPhase phase, bool new_game, double now) {
    GuestSession& g = g_gs[slot];
    const unsigned who = slot + 1;
    std::uint32_t gen = 0;
    const bool connected = link::GuestSlotConnected(slot, &gen);
    if (connected && (gen != g.gen || !g.was_connected)) {
        const bool new_session = gen != g.gen;
        g.gen = gen;
        const stx::Reason r = g.sender.offer().reason;
        if (rules::StaleOnReconnect(phase, g.sender.phase() == stx::Sender::Phase::offered, r)) {
            g.sender.Cancel(stx::AbortCode::superseded);
            g.story_msg.clear();
            g.story_pending = false;
        } else if (g.sender.busy()) {
            g.story_pending = !g.story_msg.empty();
            g.sender.Reannounce();
        }
        g.last_state_ms = 0;
        g.last_state = stx::State{};
        g.last_state.phase = stx::HostPhase::quitting;  // forces a STATE now
        g.have_gstate = false;
        g.have_version = false;
        g.last_late_ms = -1e18;
        Log("[coop] host: guest %u %s (link session #%u): her own save session (STX1 sender %u) starts", who, new_session ? "connected" : "is back", gen, who);
    }
    g.was_connected = connected;
    std::uint8_t buf[stx::kMaxMessage];
    std::size_t size = 0;
    std::uint32_t mgen = 0;
    while (link::PopSaveFrom(slot, buf, sizeof(buf), size, mgen)) {
        if (gstate::IsWire(buf, size)) {  // round 50 (r14): GST1 (the guest's saved state) shares the save channel
            gstate::OnWire(slot, buf, size, now);
            continue;
        }
        stx::Message m;
        if (mgen == g.gen && stx::Decode(buf, size, m)) SessionOnMessage(slot, m, now);
    }
    const auto show = [&] {
        Lock l;
        SlotUi& u = g_slot_ui[slot];
        u.connected = connected;
        u.have_gstate = connected && g.have_gstate;
        u.mismatch = g.version_mismatch;
        u.busy = g.sender.busy();
        u.phase = g.gstate.phase;
        u.gstate_ms = g.last_gstate_ms;
    };
    if (!connected) return show();
    rules::LateJoinIn lj;
    lj.connected = connected;
    lj.have_gstate = g.have_gstate;
    lj.gstate_age_ms = now - g.last_gstate_ms;
    lj.host_phase = phase;
    lj.new_game_pending = new_game;
    lj.sender_busy = g.sender.busy();
    lj.sender_done = g.sender.phase() == stx::Sender::Phase::done && !g.missed;
    lj.current_counter = g.sender.load_counter();
    lj.current_sha = g.sender.offer().sha;
    lj.version_mismatch = g.version_mismatch;
    lj.gstate = g.gstate;
    lj.since_last_offer_ms = now - g.last_late_ms;
    if (const rules::LateJoin late = rules::WantLateJoin(lj); late != rules::LateJoin::none) {
        g.last_late_ms = now;
        OfferLateJoin(slot, late, now);
    }
    stx::State st;
    st.phase = phase;
    st.load_counter = g.sender.phase() == stx::Sender::Phase::idle ? 0 : g.sender.load_counter();
    st.current_save_sha = g.sender.offer().sha;
    st.offer_xfer_id = g.sender.busy() ? g.sender.xfer_id() : 0;
    {
        Lock l;
        st.version = g_version;
    }
    st.new_game_pending = new_game;
    const bool changed = st.phase != g.last_state.phase || st.load_counter != g.last_state.load_counter ||
                         st.offer_xfer_id != g.last_state.offer_xfer_id || st.new_game_pending != g.last_state.new_game_pending;
    if (changed || now - g.last_state_ms >= 1000) {
        const std::size_t n = stx::EncodeState(st, buf, sizeof(buf));
        if (n && link::SendSaveTo(slot, buf, n)) {
            g.last_state = st;
            g.last_state_ms = now;
        }
    }
    if (StoryGoesFirst(slot, g.story_msg, g.story_pending, g.sender)) {
        std::size_t n = 0;
        while ((g.sender.control_pending() || g_hw.turn_slot == slot) && link::SaveQueuedTo(slot) < 32 && (n = g.sender.Build(buf, sizeof(buf))) != 0 &&
               link::SendSaveTo(slot, buf, n))
            g.sender.Advance();
    }
    if (g.sender.phase() != g.last_phase) {
        if (g.sender.phase() == stx::Sender::Phase::ended)
            Log("[coop] host: guest %u: xfer %u sent completely in %.1f s; waiting for her RESULT", who, g.sender.xfer_id(), (now - g.offer_ms) / 1000.0);
        g.last_phase = g.sender.phase();
    }
    show();
}

void HostOffer(const HostEvent& ev, double now) {
    std::string account_why;
    const std::wstring account = HostAccountDir(&account_why);
    if (account.empty()) {
        Log("[coop] host: load #%u: nothing offered: %s", ev.load_counter, account_why.c_str());
        SetOfferProblem(account_why.c_str());
        return;
    }
    // The slot the game named; or, for "the newest" (Retry, late join, offer now), the newest slots of the host's current
    // world (written since its load; else the slot it was loaded from): one that cannot be read or validated is skipped
    // for the next newest (at most 3 tried).
    std::vector<std::string> candidates;
    if (ev.approx || ev.newest || !ev.slot[0]) {
        std::vector<rules::SlotTime> slots;
        for (const SlotInfo& s : ListSlots(account, false)) slots.push_back(rules::SlotTime{s.name, s.time});
        std::string world_slot;
        std::uint64_t world_ft = 0;
        {
            Lock l;
            world_slot = g_world_slot;
            world_ft = g_world_ft;
        }
        if (!ev.approx && !ev.newest) {
            // A load whose slot the resolver could not name (a title Continue loads the newest save): the newest of all.
            world_slot.clear();
            world_ft = 0;
        }
        bool own = false;
        candidates = rules::NewestCandidates(slots, ev.approx, world_ft, world_slot, &own);
        if (candidates.empty()) {
            Log("[coop] host: load #%u: no %s of the current world on disk (none written since its load%s%s): nothing offered", ev.load_counter,
                ev.approx ? "autosave" : "save", world_slot.empty() ? "" : ", and not ", world_slot.c_str());
            SetOfferProblem("no save of your current world on disk yet");
            return;
        }
        Log("[coop] host: load #%u: %s %s", ev.load_counter,
            own ? "nothing written since this world's load: its own slot," : ev.approx ? "the newest autosave of this world is" : "the newest save of this world is",
            candidates[0].c_str());
    } else {
        candidates.push_back(ev.slot);
    }
    std::string slot;
    std::vector<std::uint8_t> bytes;
    stx::CheckpointInfo info;
    for (const std::string& c : candidates) {
        std::string why;
        if (ReadHostSlot(account, c, bytes, &info, &why)) {
            slot = c;
            break;
        }
        Log("[coop] host: load #%u: %s could not be offered: %s%s", ev.load_counter, c.c_str(), why.c_str(),
            &c != &candidates.back() ? " (trying the next newest)" : "");
    }
    if (slot.empty()) {
        SetOfferProblem("your save could not be read (see the log)");
        return;
    }
    SetOfferProblem("");
    if (Star()) {
        // An event for one guest alone (her late join, the first guest's down ask) concerns nobody else.
        const bool single = ev.reason == stx::Reason::late_join ? ev.to != 0xFF : ev.down;
        for (unsigned k = 1; k < link::Slots(); ++k) {
            if (ev.to >> k & 1u) GuestOffer(k, ev, slot, bytes, now);
            else if (!single && !(ev.skip >> k & 1u)) g_gs[k].missed = true;
        }
        if (!(ev.to & 1) && !single && !(ev.skip & 1)) g_hw.missed = true;
    }
    if (!(ev.to & 1)) return;
    if (ev.reason == stx::Reason::story_follow) {
        bool known = false;
        stx::Sha256 have{};
        {
            Lock l;
            if (g_ui.have_gstate && g_ui.gstate.phase == stx::GuestPhase::world) {
                known = true;
                have = g_ui.gstate.loaded_sha;
            }
        }
        // round 38 (G31): the partner is down: the same save is offered again (its load is her way back)
        if (known && !ev.down && have == stx::Sha256Of(bytes.data(), bytes.size())) {
            g_hw.missed = false;
            Log("[coop] host: load #%u: the partner has %s already (same sha256): no story follow offer", ev.load_counter, slot.c_str());
            return;
        }
    }
    if (!ev.slot[0] && !ev.approx && !ev.newest) {
        Lock l;
        if (g_world_ft == ev.ft) std::snprintf(g_world_slot, sizeof(g_world_slot), "%s", slot.c_str());   // this world's slot, named now
    }
    stx::Offer o;
    o.load_counter = ev.load_counter;
    o.slot_type = static_cast<std::uint8_t>(ev.type);
    o.slot_index = static_cast<std::int8_t>(ev.index);
    stx::SetSlotName(o, slot.c_str());
    o.approx = ev.approx;
    o.reason = ev.reason;
    {
        Lock l;
        o.version = g_version;
    }
    if (!g_sender.Offer(o, bytes.data(), bytes.size())) {
        Log("[coop] host: load #%u: the transfer refused the offer of %s (an older load counter than #%u?)", ev.load_counter, slot.c_str(),
            g_sender.load_counter());
        return;
    }
    g_hw.missed = false;
    g_hw.story_msg.clear();
    g_hw.story_pending = false;
    if (Star()) {
        g_hw.story_msg = StoryMessage(ev, g_sender.xfer_id());  // the late join's too; HostWork sends it before the OFFER
        g_hw.story_pending = !g_hw.story_msg.empty();
    } else if (ev.reason == stx::Reason::story_follow) {
        // STORY right after Offer() and before the sender's OFFER goes out (HostWork's Build loop runs after this): the same
        // ordered channel, so the guest has it before the OFFER.
        stx::Story s = ev.story;
        s.load_counter = ev.load_counter;
        std::uint8_t sb[stx::kHeaderSize + stx::kStoryBody];
        const std::size_t sn = stx::EncodeStory(g_sender.xfer_id(), s, sb, sizeof(sb));
        if (sn) g_hw.story_msg.assign(sb, sb + sn);
        const bool sent = sn && link::SendSave(sb, sn);
        Log("[coop] host: STORY for offer #%u (xfer %u): episode %d, main %u, sub %u done, done crc 0x%08X, world #%u%s", ev.load_counter,
            g_sender.xfer_id(), s.episode == 0xFF ? -1 : static_cast<int>(s.episode), s.main_done, s.sub_done, s.done_crc, s.world_counter,
            sent ? "" : " (NOT sent: the partner cannot verify this load)");
    }
    g_hw.offer_ms = now;
    g_hw.retransmits0 = link::GetInfo().rel_retransmits;
    g_hw.chunks0 = g_sender.chunks_sent;
    g_hw.bytes0 = g_sender.bytes_sent;
    g_hw.resumes0 = g_sender.resumes;
    g_hw.restarts0 = g_sender.restarts;
    Log("[coop] host: offer #%u (xfer %u): %s for %s, %u bytes, sha256 %s%s", ev.load_counter, g_sender.xfer_id(), slot.c_str(),
        ReasonText(ev.reason), g_sender.offer().size, Hex8(g_sender.offer().sha).c_str(), ev.approx ? ", approx (stands in for the checkpoint)" : "");
}

void HostOnMessage(const stx::Message& m, double now) {
    switch (m.h.kind) {
        case stx::Kind::ngt: ngt::OnMessage(m.ngt, now); return;   // GitHub issue #3
        case stx::Kind::want:
        case stx::Kind::result:
        case stx::Kind::abort: {
            g_sender.OnMessage(m);
            if (m.h.kind == stx::Kind::want)
                Log("[coop] host: the partner wants xfer %u from byte %u%s", m.h.xfer_id, m.want.next_offset,
                    m.want.next_offset ? " (resume)" : "");
            if (m.h.kind == stx::Kind::result && m.h.xfer_id == g_sender.xfer_id()) {
                const auto li = link::GetInfo();
                Log("[coop] host: the partner's RESULT for load #%u: %s (%s); %llu chunks, %llu bytes sent, %.1f s since the offer, resumes %llu, "
                    "restarts %llu, link retransmits %llu",
                    g_sender.load_counter(), m.result.ok ? "ok" : "FAILED", stx::ResultCodeName(m.result.code),
                    static_cast<unsigned long long>(g_sender.chunks_sent - g_hw.chunks0), static_cast<unsigned long long>(g_sender.bytes_sent - g_hw.bytes0),
                    (now - g_hw.offer_ms) / 1000.0, static_cast<unsigned long long>(g_sender.resumes - g_hw.resumes0),
                    static_cast<unsigned long long>(g_sender.restarts - g_hw.restarts0), static_cast<unsigned long long>(li.rel_retransmits - g_hw.retransmits0));
                if (m.result.ok) {
                    ngt::HostPartnerLoaded(g_sender.load_counter());   // GitHub issue #3: she is in our world (her body shows again)
                    Lock l;
                    g_ui.partner_loaded_counter = g_sender.load_counter();
                    g_ui.partner_loaded_ms = now;
                }
            }
            if (m.h.kind == stx::Kind::abort) Log("[coop] host: the partner aborted xfer %u: %s", m.h.xfer_id, stx::AbortCodeName(m.abort.code));
            return;
        }
        case stx::Kind::gstate: {
            Lock l;
            const bool changed = !g_ui.have_gstate || g_ui.gstate.phase != m.gstate.phase || g_ui.gstate.loaded_load_counter != m.gstate.loaded_load_counter;
            const std::uint16_t kMismatch = static_cast<std::uint16_t>(stx::ResultCode::story_mismatch);
            if (m.gstate.phase == stx::GuestPhase::refused && m.gstate.refuse_reason == kMismatch &&
                !(g_ui.have_gstate && g_ui.gstate.phase == stx::GuestPhase::refused && g_ui.gstate.refuse_reason == kMismatch))
                g_story_rearm |= 1;   // the partner's story differs after a story-follow load (HostStoryTick re-arms)
            g_ui.have_gstate = true;
            g_ui.gstate = m.gstate;
            g_ui.last_gstate_ms = now;
            if (changed)
                Log("[coop] host: the partner is %s (loaded #%u%s)", m.gstate.phase == stx::GuestPhase::waiting     ? "waiting"
                                                                     : m.gstate.phase == stx::GuestPhase::receiving ? "receiving"
                                                                     : m.gstate.phase == stx::GuestPhase::loading   ? "loading"
                                                                     : m.gstate.phase == stx::GuestPhase::world     ? "in the world"
                                                                                                                    : "REFUSED",
                    m.gstate.loaded_load_counter, m.gstate.refuse_reason ? (std::string(", reason ") + stx::ResultCodeName(static_cast<stx::ResultCode>(m.gstate.refuse_reason))).c_str() : "");
            return;
        }
        case stx::Kind::state: {  // the guest's own game version (its STATE carries only that)
            Lock l;
            const bool first = !g_ui.have_guest_version || std::strcmp(g_ui.guest_build, m.state.version.build) != 0;
            g_ui.have_guest_version = true;
            std::snprintf(g_ui.guest_build, sizeof(g_ui.guest_build), "%s", m.state.version.build);
            g_ui.guest_version_mismatch = !stx::SameVersion(m.state.version, g_version);
            if (first)
                Log("[coop] host: the partner's game: build '%s', save version %u, flags 0x%X: %s", m.state.version.build,
                    m.state.version.savegame_version, m.state.version.save_flags,
                    g_ui.guest_version_mismatch ? "DIFFERS from ours: the session is refused (update both games)" : "same as ours");
            return;
        }
        default: return;
    }
}

void HostWork(double now) {
    // Loads the hooks saw, oldest first.
    for (;;) {
        HostEvent ev;
        {
            Lock l;
            if (g_events.empty()) break;
            ev = g_events.front();
            g_events.pop_front();
        }
        HostOffer(ev, now);
    }
    bool new_game = false, take_baseline = false;
    stx::HostPhase phase = stx::HostPhase::title;
    {
        Lock l;
        new_game = g_new_game;
        take_baseline = g_new_game_baseline;
        g_new_game_baseline = false;
        phase = g_host_phase;
    }
    // New Game: the first save of the new world (D1-3), polled read only at 1 Hz.
    if (take_baseline) {
        std::string why;
        const std::wstring account = HostAccountDir(&why);
        g_hw.baseline = account.empty() ? std::vector<SlotInfo>() : ListSlots(account, false);
        g_hw.baseline_account = account;
        g_hw.baseline_taken = true;
        if (account.empty()) Log("[coop] host: New Game: the first save cannot be found: %s", why.c_str());
        else Log("[coop] host: New Game: %zu existing slot(s) noted; waiting for the first new save", g_hw.baseline.size());
    }
    {
        char forget[sizeof(g_test_forget)] = {};
        {
            Lock l;
            std::memcpy(forget, g_test_forget, sizeof(forget));
            g_test_forget[0] = 0;
        }
        if (forget[0] && g_hw.baseline_taken) {
            std::size_t before = g_hw.baseline.size();
            for (std::size_t i = 0; i < g_hw.baseline.size();)
                if (g_hw.baseline[i].name == forget) g_hw.baseline.erase(g_hw.baseline.begin() + static_cast<std::ptrdiff_t>(i));
                else ++i;
            Log("[coop] test: %s %s the New Game baseline: the 1 Hz poll takes it for the first new save", forget,
                before != g_hw.baseline.size() ? "dropped from" : "was not in");
        }
    }
    if (new_game && g_hw.baseline_taken && now >= g_hw.next_poll_ms) {
        g_hw.next_poll_ms = now + 1000;
        const std::wstring account = HostAccountDir(nullptr);
        if (account != g_hw.baseline_account) {
            // The account became known only now (Steam was not ready at New Game): the baseline is taken again from its
            // folder, so no old slot is ever taken for the first save (a New Game's intro lasts minutes before it).
            g_hw.baseline = account.empty() ? std::vector<SlotInfo>() : ListSlots(account, false);
            g_hw.baseline_account = account;
            Log("[coop] host: New Game: the account folder is known now: %zu existing slot(s) noted; waiting for the first new save",
                g_hw.baseline.size());
        }
        const std::vector<SlotInfo> list = account.empty() ? std::vector<SlotInfo>() : ListSlots(account, false);
        const SlotInfo* best = nullptr;
        for (const SlotInfo& s : list) {
            bool old = false;
            for (const SlotInfo& b : g_hw.baseline)
                if (b.name == s.name && b.time >= s.time) old = true;
            if (!old && (!best || s.time > best->time)) best = &s;
        }
        if (best && Ft(NowFileTime()) - best->time >= 20000000ull) {
            HostEvent ev;
            ev.type = std::strncmp(best->name.c_str(), "autosave", 8) == 0 ? 4 : std::strncmp(best->name.c_str(), "quicksave", 9) == 0 ? 2 : 1;
            ev.index = std::atoi(best->name.c_str() + (ev.type == 4 ? 8 : ev.type == 2 ? 9 : 10));
            std::snprintf(ev.slot, sizeof(ev.slot), "%s", best->name.c_str());
            ev.reason = stx::Reason::new_game_first_save;
            {
                Lock l;
                ev.load_counter = ++g_load_counter;
                g_world_counter = g_load_counter;
                g_new_game = false;
                std::memcpy(g_world_slot, ev.slot, sizeof(g_world_slot));   // the new world's own slot from now on
            }
            Log("[coop] host: New Game: the first save is %s (load #%u)", ev.slot, ev.load_counter);
            ngt::HostFirstSave(ev.load_counter);   // GitHub issue #3: FIRST_SAVE before the OFFER (the same ordered channel)
            HostOffer(ev, now);
        }
    }
    // A partner without the current world (late join, back at its title after a lost link, a failed load): the newest
    // save, once per kReofferMs (D1-7).
    Ui ui;
    {
        Lock l;
        ui = g_ui;
    }
    rules::LateJoinIn lj;
    lj.connected = ui.connected;
    lj.have_gstate = ui.have_gstate;
    lj.gstate_age_ms = now - ui.last_gstate_ms;
    lj.host_phase = phase;
    lj.new_game_pending = new_game;
    lj.sender_busy = g_sender.busy();
    lj.sender_done = g_sender.phase() == stx::Sender::Phase::done && !g_hw.missed;
    lj.current_counter = g_sender.load_counter();
    lj.current_sha = g_sender.offer().sha;
    lj.version_mismatch = ui.guest_version_mismatch;
    lj.gstate = ui.gstate;
    lj.since_last_offer_ms = now - g_hw.last_late_ms;
    // friendly visits: the late join waits for the visit's fresh autosave (visit.cpp, HoldLateJoin)
    const rules::LateJoin late = g_hold_late_join.load() ? rules::LateJoin::none : rules::WantLateJoin(lj);
    if (late != rules::LateJoin::none) {
        g_hw.last_late_ms = now;
        OfferLateJoin(0, late, now);
    }
    // STATE on change and at 1 Hz.
    stx::State st;
    st.phase = phase;
    st.load_counter = g_sender.phase() == stx::Sender::Phase::idle ? 0 : g_sender.load_counter();
    st.current_save_sha = g_sender.offer().sha;
    st.offer_xfer_id = g_sender.busy() ? g_sender.xfer_id() : 0;
    {
        Lock l;
        st.version = g_version;
    }
    st.new_game_pending = new_game;
    const bool changed = st.phase != g_hw.last_state.phase || st.load_counter != g_hw.last_state.load_counter ||
                         st.offer_xfer_id != g_hw.last_state.offer_xfer_id || st.new_game_pending != g_hw.last_state.new_game_pending;
    if (ui.connected && (changed || now - g_hw.last_state_ms >= 1000)) {
        std::uint8_t buf[stx::kHeaderSize + stx::kStateBody];
        const std::size_t n = stx::EncodeState(st, buf, sizeof(buf));
        if (n && link::SendSave(buf, n)) {
            g_hw.last_state = st;
            g_hw.last_state_ms = now;
        }
    }
    link::SetSaveBurst(phase != stx::HostPhase::world);
    const bool star = Star();
    if (star) {  // whose save data goes out now
        rules::XferTurn::In in[rules::kGuestSlots];
        in[0].streaming = ui.connected && g_sender.phase() == stx::Sender::Phase::streaming;
        in[0].sent = g_sender.chunks_sent;
        for (unsigned k = 1; k < link::Slots(); ++k) {
            in[k].streaming = g_gs[k].was_connected && g_gs[k].sender.phase() == stx::Sender::Phase::streaming;
            in[k].sent = g_gs[k].sender.chunks_sent;
        }
        g_hw.turn_slot = g_hw.turn.Step(in, now);
    }
    // The sender's output (flow control: the channel's window).
    std::uint8_t buf[stx::kMaxMessage];
    std::size_t n = 0;
    if (!star || StoryGoesFirst(0, g_hw.story_msg, g_hw.story_pending, g_sender))
        while ((!star || g_sender.control_pending() || g_hw.turn_slot == 0) && link::SaveQueued() < 32 && (n = g_sender.Build(buf, sizeof(buf))) != 0 &&
               link::SendSave(buf, n))
            g_sender.Advance();
    if (g_sender.phase() != g_hw.last_phase) {
        if (g_sender.phase() == stx::Sender::Phase::ended)
            Log("[coop] host: xfer %u sent completely (%llu chunks, %llu bytes for this offer) in %.1f s; waiting for the partner's RESULT",
                g_sender.xfer_id(), static_cast<unsigned long long>(g_sender.chunks_sent - g_hw.chunks0),
                static_cast<unsigned long long>(g_sender.bytes_sent - g_hw.bytes0), (now - g_hw.offer_ms) / 1000.0);
        g_hw.last_phase = g_sender.phase();
    }
    {
        Lock l;
        g_ui.sender_phase = g_sender.phase();
        g_ui.sent = g_sender.send_offset();
        g_ui.offer_size = g_sender.offer().size;
    }
    if (star) {
        {
            Lock l;
            SlotUi& u = g_slot_ui[0];
            u.connected = g_ui.connected;
            u.have_gstate = g_ui.connected && g_ui.have_gstate;
            u.mismatch = g_ui.guest_version_mismatch;
            u.busy = g_sender.busy();
            u.phase = g_ui.gstate.phase;
            u.gstate_ms = g_ui.last_gstate_ms;
        }
        for (unsigned k = 1; k < link::Slots(); ++k) SessionWork(k, phase, new_game, now);
    }
    if (ui.connected && !ui.have_gstate && !ui.have_guest_version && now - g_hw.gen_ms > kNoReplyMs && !g_hw.told_no_reply) {
        g_hw.told_no_reply = true;
        Log("[coop] host: connected for %.0f s without a word from the partner's save session: is 'Host holds the save' off on their side?",
            (now - g_hw.gen_ms) / 1000.0);
    }
}

// ---------------------------------------------------------------- the worker: guest
struct GuestWorker {
    double last_gstate_ms = 0, last_vstate_ms = 0;
    stx::GState last_gstate;
    stx::Receiver::Phase last_phase = stx::Receiver::Phase::waiting;
    double recv_start_ms = 0;
    int next_slot = static_cast<int>(kSlotBase);
    bool local_set = false;
    bool told_mismatch = false;
    std::uint32_t logged_offer = 0;
    std::uint32_t logged_wait = 0;
    unsigned story_mm = 0;            // g_story_mismatch_n as seen
    double story_refuse_until = 0;    // GSTATE says refused (story_mismatch) until then
};
GuestWorker g_gw;

// The account folder the guest's game reads (below its redirected folder): the account the game runs as; not known yet,
// the one digit folder the launcher seeded there; several (never left by the launcher): 0, nothing is written.
std::uint32_t GuestAccount() {
    if (const std::uint32_t id = Account()) return id;
    const std::vector<std::wstring> dirs = DigitDirs(g_target.scratch_root + L"\\DeathStrandingDC");
    return dirs.size() == 1 ? static_cast<std::uint32_t>(std::wcstoul(dirs[0].c_str(), nullptr, 10)) : 0;
}

// Round 38 (G32): the game's own quick saves (type 2; the post-load quick save the no-save bit does not cover) removed from
// the guest's co-op folder: plain files directly in <scratch>\DeathStrandingDC\<account>\quicksave<N>\ only (no reparse
// point anywhere on the way), the folder itself kept. Never below a real save root (SandboxTargetProblem). Worker only.
void SweepQuickSaves() {
    const std::string problem = stx::SandboxTargetProblem(g_target);
    if (!problem.empty()) return;
    const std::uint32_t account = GuestAccount();
    if (!account) return;
    std::wstring base = g_target.scratch_root;
    while (base.size() > 3 && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    base += L"\\DeathStrandingDC\\" + std::to_wstring(account);
    const auto plain_dir = [](const std::wstring& p) {
        const DWORD a = GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
    };
    if (!plain_dir(g_target.scratch_root) || !plain_dir(base.substr(0, base.rfind(L'\\'))) || !plain_dir(base)) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((base + L"\\quicksave*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> dirs;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && rules::IsQuickSaveDirName(fd.cFileName))
            dirs.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const std::wstring& d : dirs) {
        const std::wstring dir = base + L"\\" + d;
        HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (f == INVALID_HANDLE_VALUE) continue;
        unsigned removed = 0, failed = 0;
        do {
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (DeleteFileW((dir + L"\\" + fd.cFileName).c_str())) ++removed;
            else ++failed;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
        if (removed || failed) {
            char name[32];
            std::snprintf(name, sizeof(name), "%ls", d.c_str());
            Log("[coop] guest: removed the game's own quick save %s from the co-op folder (%u file%s%s): only the host's saves load here", name, removed,
                removed == 1 ? "" : "s", failed ? ", some could NOT be removed" : "");
        }
    }
}

void GuestOnMessage(const stx::Message& m, double now) {
    if (m.h.kind == stx::Kind::gstate || m.h.kind == stx::Kind::want || m.h.kind == stx::Kind::result) return;  // ours, never the host's
    if (m.h.kind == stx::Kind::ngt) {   // GitHub issue #3
        ngt::OnMessage(m.ngt, now);
        Lock l;
        g_ui.last_host_msg_ms = now;
        return;
    }
    if (m.h.kind == stx::Kind::story) {
        Lock l;
        g_story_rx.Put(m.story, g_gen);
        g_ui.last_host_msg_ms = now;
        Log("[coop] guest: the host's story for offer #%u (xfer %u): episode %d, main %u, sub %u done, done crc 0x%08X, world #%u", m.story.load_counter,
            m.h.xfer_id, m.story.episode == 0xFF ? -1 : static_cast<int>(m.story.episode), m.story.main_done, m.story.sub_done, m.story.done_crc,
            m.story.world_counter);
        return;
    }
    const bool was_mismatch = g_rx->version_mismatch();
    g_rx->OnMessage(m);
    if (m.h.kind == stx::Kind::offer && m.h.xfer_id != g_gw.logged_offer) {
        g_gw.logged_offer = m.h.xfer_id;
        Log("[coop] guest: offer #%u (xfer %u) from the host: %s for %s, %u bytes, sha256 %s%s -> %s", m.offer.load_counter, m.h.xfer_id,
            m.offer.slot_name, ReasonText(m.offer.reason), m.offer.size, Hex8(m.offer.sha).c_str(), m.offer.approx ? ", approx" : "",
            stx::Receiver::PhaseName(g_rx->phase()));
    }
    if (!was_mismatch && g_rx->version_mismatch()) {
        const stx::GameVersion& hv = m.h.kind == stx::Kind::offer ? m.offer.version : m.state.version;
        Lock l;
        Log("[coop] guest: Game versions differ: host '%s' (save version %u, flags 0x%X) vs ours '%s' (%u, 0x%X): refused, nothing is written",
            hv.build, hv.savegame_version, hv.save_flags, g_version.build, g_version.savegame_version, g_version.save_flags);
        g_ui.version_mismatch = true;
        std::snprintf(g_ui.host_build, sizeof(g_ui.host_build), "%s", hv.build);
    }
    if (m.h.kind == stx::Kind::state) {
        Lock l;
        const bool changed = !g_ui.have_host_state || g_ui.host_state.phase != m.state.phase || g_ui.host_state.load_counter != m.state.load_counter ||
                             g_ui.host_state.new_game_pending != m.state.new_game_pending;
        g_ui.have_host_state = true;
        g_ui.host_state = m.state;
        g_ui.last_host_msg_ms = now;
        if (!g_ui.version_mismatch) std::snprintf(g_ui.host_build, sizeof(g_ui.host_build), "%s", m.state.version.build);
        if (changed)
            Log("[coop] guest: the host is %s (load #%u%s)", m.state.phase == stx::HostPhase::title     ? "at the title"
                                                             : m.state.phase == stx::HostPhase::loading ? "loading"
                                                             : m.state.phase == stx::HostPhase::world   ? "in the world"
                                                                                                        : "quitting",
                m.state.load_counter, m.state.new_game_pending ? ", New Game: you join at the host's first save" : "");
    } else {
        Lock l;
        g_ui.last_host_msg_ms = now;
    }
    if (m.h.kind == stx::Kind::abort) Log("[coop] guest: the host aborted xfer %u: %s", m.h.xfer_id, stx::AbortCodeName(m.abort.code));
}

void GuestWork(double now) {
    stx::Receiver& rx = *g_rx;
    const stx::Receiver::Phase ph = rx.phase();
    if (ph != g_gw.last_phase) {
        if (ph == stx::Receiver::Phase::receiving) g_gw.recv_start_ms = now;
        if (ph == stx::Receiver::Phase::complete)
            Log("[coop] guest: received %u bytes in %.1f s (%.0f KB/s), sha256 equal, checkpoint.dat valid; dropped chunks %llu, resumes %llu, sha "
                "retries %llu",
                rx.offer().size, (now - g_gw.recv_start_ms) / 1000.0, rx.offer().size / 1024.0 / ((now - g_gw.recv_start_ms) / 1000.0 + 1e-6),
                static_cast<unsigned long long>(rx.dropped_chunks), static_cast<unsigned long long>(rx.resumes),
                static_cast<unsigned long long>(rx.sha_retries));
        if (ph == stx::Receiver::Phase::failed) Log("[coop] guest: the transfer FAILED: %s (waiting for the next offer)", stx::ResultCodeName(rx.last_error()));
        g_gw.last_phase = ph;
    }
    // A complete save: written below the redirected folder only, then loaded by the game thread.
    bool busy = false;
    {
        Lock l;
        busy = g_pending.ready;
    }
    // Round 32 D: a story-follow save still waiting at the gate (the game thread has not taken it) gives way to a newer save
    // of the host's: its RESULT says load_refused (the host has moved on to the newer offer), the newer one is loaded.
    if (busy && ph == stx::Receiver::Phase::complete && rx.loading()) {
        std::uint32_t old_counter = 0;
        bool drop = false;
        {
            Lock l;
            if (g_pending.ready && !g_pending.taken && g_pending.offer.reason == stx::Reason::story_follow &&
                rx.offer().load_counter > g_pending.offer.load_counter) {
                drop = true;
                old_counter = g_pending.offer.load_counter;
                g_pending.ready = false;
            }
        }
        if (drop) {
            Log("[coop] guest: the story-follow save #%u was still waiting: the host's newer save #%u replaces it", old_counter, rx.offer().load_counter);
            rx.LoadDone(stx::ResultCode::load_refused);
            busy = false;
        }
    }
    if (ph == stx::Receiver::Phase::complete && (busy || rx.loading())) {
        // One load at a time (Receiver::TakeComplete): the newer save waits for the running load's result.
        if (g_gw.logged_wait != rx.xfer_id()) {
            g_gw.logged_wait = rx.xfer_id();
            Log("[coop] guest: the host's save #%u is here; it is loaded once the running load of #%u has its result", rx.offer().load_counter,
                g_pending.offer.load_counter);
        }
    } else if (ph == stx::Receiver::Phase::complete) {
        std::vector<std::uint8_t> bytes;
        stx::Offer offer;
        if (rx.TakeComplete(bytes, offer)) {
            stx::CheckpointInfo info;
            stx::ValidateCheckpoint(bytes.data(), bytes.size(), &info);
            const int slot = g_gw.next_slot;
            g_gw.next_slot = rules::NextGuestSlot(slot);
            const std::uint32_t account = GuestAccount();
            std::string why;
            const std::wstring rel = stx::ManualSlotRel(account, slot);
            if (rel.empty() || !stx::WriteGuestSaveFile(g_target, rel, bytes.data(), bytes.size(), &why)) {
                Log("[coop] guest: the host's save could NOT be written as manualsave%d (account ...%04u): %s", slot, account % 10000u,
                    rel.empty() ? "the game's account is not known (Steam not ready) and the co-op folder does not hold exactly one account folder"
                                : why.c_str());
                rx.LoadDone(stx::ResultCode::disk);
            } else {
                Log("[coop] guest: wrote the host's save #%u as manualsave%d (%zu bytes, read back sha256 equal) below the co-op folder only",
                    offer.load_counter, slot, bytes.size());
                Lock l;
                g_pending.ready = true;
                g_pending.taken = false;
                g_pending.slot = slot;
                g_pending.offer = offer;
                g_pending.title = info.title;
                g_pending.session = g_gen;
            }
        }
    }
    int result = -1;
    {
        Lock l;
        result = g_load_result;
        g_load_result = -1;
    }
    if (result >= 0) rx.LoadDone(static_cast<stx::ResultCode>(result));
    // GSTATE on change and at 1 Hz (the phase as this game really is: back at its title = waiting); our version every 5 s.
    stx::GState g = rx.Status();
    bool world = false, title = true, connected = false;
    {
        Lock l;
        world = g_guest_world;
        title = g_guest_title;
        connected = g_ui.connected;
        g_ui.receiving = ph == stx::Receiver::Phase::receiving;
        g_ui.have = rx.have_bytes();
        g_ui.size = rx.offer().size;
        std::snprintf(g_ui.offer_slot, sizeof(g_ui.offer_slot), "%s", rx.offer().slot_name);
        g_ui.offer_reason = rx.offer().reason;
    }
    g.phase = rules::GuestPhaseOf(g.phase, title, world);
    {
        unsigned mm = 0;
        {
            Lock l;
            mm = g_story_mismatch_n;
        }
        if (mm != g_gw.story_mm) {
            g_gw.story_mm = mm;
            g_gw.story_refuse_until = now + 3000;
        }
        if (now < g_gw.story_refuse_until && g.phase == stx::GuestPhase::world) {   // round 32 D: the host offers its next save
            g.phase = stx::GuestPhase::refused;
            g.refuse_reason = static_cast<std::uint16_t>(stx::ResultCode::story_mismatch);
        }
    }
    if (connected) {
        const bool changed = g.phase != g_gw.last_gstate.phase || g.loaded_load_counter != g_gw.last_gstate.loaded_load_counter;
        if (changed || now - g_gw.last_gstate_ms >= 1000) {
            std::uint8_t buf[stx::kHeaderSize + stx::kGStateBody];
            const std::size_t n = stx::EncodeGState(g, buf, sizeof(buf));
            if (n && link::SendSave(buf, n)) {
                g_gw.last_gstate = g;
                g_gw.last_gstate_ms = now;
            }
        }
        if (now - g_gw.last_vstate_ms >= 5000) {
            stx::State vs;
            {
                Lock l;
                vs.version = g_version;
            }
            std::uint8_t buf[stx::kHeaderSize + stx::kStateBody];
            const std::size_t n = stx::EncodeState(vs, buf, sizeof(buf));
            if (n && link::SendSave(buf, n)) g_gw.last_vstate_ms = now;
        }
    }
    std::uint8_t buf[stx::kMaxMessage];
    std::size_t n = 0;
    while (link::SaveQueued() < 32 && (n = rx.Build(buf, sizeof(buf))) != 0 && link::SendSave(buf, n)) rx.Advance();
}

// ---------------------------------------------------------------- the worker loop
// A new link session, or the same one back after an outage (the link keeps its session, and its reliable channels
// deliver what was queued, when the peer answers again within its handshake: run 20261119-080005 saw no new generation).
void OnLinkSession(double now) {
    if (g_role == 1) {
        stx::HostPhase phase;
        {
            Lock l;
            phase = g_host_phase;
        }
        const stx::Reason r = g_sender.offer().reason;
        if (rules::StaleOnReconnect(phase, g_sender.phase() == stx::Sender::Phase::offered, r)) {
            // Never answered, and the host has played on since: a late join gets the newest save instead (D1-7).
            Log("[coop] host: the unanswered offer #%u (%s) is stale now that you are in the world: the newest save is offered instead",
                g_sender.load_counter(), ReasonText(r));
            g_sender.Cancel(stx::AbortCode::superseded);
            g_hw.story_pending = false;
        } else if (g_sender.busy()) {
            Log("[coop] host: offer #%u announced again (the partner resumes it)", g_sender.load_counter());
            if (Star()) g_hw.story_pending = !g_hw.story_msg.empty();  // whatever the reason; HostWork sends it before the OFFER
            else if (r == stx::Reason::story_follow && !g_hw.story_msg.empty()) link::SendSave(g_hw.story_msg.data(), g_hw.story_msg.size());
            g_sender.Reannounce();
        }
        g_hw.last_state_ms = 0;
        g_hw.last_state = stx::State{};
        g_hw.last_state.phase = stx::HostPhase::quitting;  // forces a STATE now
        g_hw.gen_ms = now;
        g_hw.told_no_reply = false;
        g_hw.last_late_ms = -1e18;
        Lock l;
        g_ui.have_gstate = false;
        g_ui.have_guest_version = false;
    } else {
        g_gw.last_gstate_ms = 0;
        g_gw.last_vstate_ms = 0;
        g_gw.last_gstate.phase = stx::GuestPhase::refused;  // forces a GSTATE now
    }
}

void OnNewGeneration(std::uint32_t gen, double now) {
    Log("[coop] new link session #%u (%s)", gen, g_role == 1 ? "host" : "guest");
    if (g_role == 2 && g_rx) {
        // The host may be a restarted game whose load counters and transfers start over: the running transfer is
        // forgotten (its bytes stay for a resume of the same file), a running load and the loaded save are kept.
        const stx::Receiver::Phase before = g_rx->phase();
        g_rx->NewSession();
        if (before != g_rx->phase())
            Log("[coop] guest: new link session: the transfer state starts over (%s -> %s)", stx::Receiver::PhaseName(before),
                stx::Receiver::PhaseName(g_rx->phase()));
    }
    g_gen = gen;
    OnLinkSession(now);
}

DWORD WINAPI Worker(LPVOID) {
    for (;;) {
        const double now = link::NowMsPrecise();
        bool ready = false;
        {
            Lock l;
            ready = g_version_ready;
        }
        if (!ready || !g_active.load()) {   // not started yet, or stopped (EmergencyStop): nothing read, written or sent
            Sleep(50);
            continue;
        }
        if (g_role == 2 && !g_gw.local_set) {
            Lock l;
            g_rx->SetLocalVersion(g_version);
            g_gw.local_set = true;
        }
        const link::Info li = link::GetInfo();
        char peer_name[64] = {};
        link::PeerName(peer_name, sizeof(peer_name), nullptr, nullptr);
        {
            Lock l;
            if (li.connected && !g_ui.connected) g_ui.connected_since = now;
            g_ui.connected = li.connected;
            g_ui.ever_connected = g_ui.ever_connected || li.connected;
            std::snprintf(g_ui.peer_name, sizeof(g_ui.peer_name), "%s", peer_name);
        }
        const std::uint32_t gen = link::Generation();
        static bool was_connected = false;
        if (gen != g_gen && li.connected) OnNewGeneration(gen, now);
        else if (li.connected && !was_connected && g_gen != 0) {
            Log("[coop] the link is back (link session #%u kept): handled as a new session (%s)", g_gen, g_role == 1 ? "host" : "guest");
            OnLinkSession(now);
        }
        was_connected = li.connected;
        std::uint8_t buf[stx::kMaxMessage];
        std::size_t size = 0;
        std::uint32_t mgen = 0;
        static unsigned bad = 0;
        while (link::PopSave(buf, sizeof(buf), size, mgen)) {
            if (mgen != g_gen) OnNewGeneration(mgen, now);
            if (gstate::IsWire(buf, size)) {  // round 50 (r14): GST1 (the guest's saved state) shares the save channel
                gstate::OnWire(0, buf, size, now);
                continue;
            }
            stx::Message m;
            if (!stx::Decode(buf, size, m)) {
                if (++bad <= 5) Log("[coop] a save-channel message did not decode (%zu bytes): dropped", size);
                continue;
            }
            if (g_role == 1) HostOnMessage(m, now);
            else GuestOnMessage(m, now);
        }
        if (g_role == 1) HostWork(now);
        else GuestWork(now);
        gstate::WorkerTick(now, li.connected);  // round 50 (r14): the guest's saved state (the host's file, GST1 sends)
        if (g_role == 2 && g_qs_sweep.exchange(false)) SweepQuickSaves();
        Sleep(10);
    }
}

// ---------------------------------------------------------------- game thread
struct TickState {
    bool first = true;
    double first_tick_ms = 0;
    double title_since = 0;        // the session global 0 since then (0 = in a session)
    bool told_title_wait = false;
    double next_account_ms = 0;
    double next_view_ms = 0;
    std::uintptr_t prev_session = 0;
    // guest load
    enum class Load { idle, refresh, call, wait_world } load = Load::idle;
    PendingLoad job;
    double load_t = 0;
    bool load_at_title = false;
    std::uintptr_t start_player = 0;
    game::Guid start_guid;
    bool saw_gap = false;
    bool saw_load = false, saw_gone = false;  // r25 (rules::LoadReachedWorld): since the load call the game loaded, and had no player meanwhile
    bool title_accepted = false;   // the title load returned 1: the game's own loading screen is up
    std::uint32_t loaded_counter = 0;
    // Round 38 (G32): the load in wait_world is a redirected request of hers (H_wreq): no RESULT unless the save waited
    // for her (from_pending), and the teleport to the host once it is in the world.
    bool redirect = false;
    bool redirect_pending = false;
    char redirect_kind[24] = {};
    unsigned redirect_n = 0;
    double qs_sweep_at = 0;        // round 38 (G32): the next look for the game's own quick saves in the co-op folder
    // guest events
    double host_title_since = 0;
    double quit_at = 0;
    bool quit_unusable = false;
    const char* quit_why = "";
    double lost_since = 0;
    bool was_connected = false;
    double tp_offer_until = 0;
    bool tp_offered = false;
    double fallback_until = 0;
    // The local player entity is re-created a few times while a world loads (run 20261119-065746: 0 -> A -> 0 -> B -> 0 -> C
    // within ~5 s): a player counts only once it has been the same entity for kStableMs.
    std::uintptr_t seen_player = 0;
    game::Guid seen_guid;
    double seen_since = 0;
    bool hide_panel = false;       // hidden tests (Command 8): the panel is not drawn (the input block and the gate stay)
    bool lift_block = false;       // hidden tests (Command 8 2): the input block lifted too (the gate alone holds the title)
    bool title_test_off = false;   // hidden tests (Command 8 3): the game's own title menu back as well (title_wait off)
    double native_since = 0;       // since when the relabelled title page has been on screen (title_wait::Showing; 0 = not now)
    bool told_native_title = false;
    bool told_no_page = false;
    // The native title's run-time fallback: since when the title page is up but our label is not in it (title_wait::
    // LabelMissing; 0 = not now). After kNativeFallbackMs (or 45 s without any title page) the panel comes back, without
    // the input block, with the reason, until the relabel shows again.
    double label_missing_since = 0;
    bool native_fallback = false;  // the panel is up as the fallback (logged on each change)
};
TickState g_ts;
constexpr double kNativeFallbackMs = 2000;
constexpr double kNoTitlePageMs = 45000;

void PostLoadResult(stx::ResultCode code) {
    Lock l;
    g_load_result = static_cast<int>(code);
}

void FirstTick() {
    char build[64] = {};
    std::uint32_t version = 0, flags = 0;
    stx::GameVersion v;
    const bool ok = CallVersion(build, sizeof(build), &version, &flags);
    // "dsq 179/4027081 ..." -> the first two words, at most 24 characters.
    std::string b = build;
    std::size_t sp = b.find(' ');
    if (sp != std::string::npos) sp = b.find(' ', sp + 1);
    if (sp != std::string::npos) b.resize(sp);
    if (b.size() > stx::kBuildChars) b.resize(stx::kBuildChars);
    std::string note;
    if (!ok || !stx::SetBuild(v, b.c_str())) {
        stx::SetBuild(v, "unknown");
        note = "the game's build string could not be read";
    }
    v.savegame_version = version;
    v.save_flags = flags;
    if (!g_cfg.coop_test_build.empty()) {
        if (automation::Enabled() && stx::SetBuild(v, g_cfg.coop_test_build.c_str())) note = "coop_test_build: a FAKE build for the version test";
        else note = "coop_test_build ignored (hidden runs only)";
    }
    Lock l;
    g_version = v;
    g_version_ready = true;
    Log("[coop] this game: build '%s', save version %u, save flags 0x%X%s%s", v.build, v.savegame_version, v.save_flags, note.empty() ? "" : "; ",
        note.c_str());
}

// ---------------------------------------------------------------- story follow, guest (round 32 D)
// The gate for a received story-follow save (in the world): loaded once the game has been clean (no cutscene, menu, load,
// ride, ...: rules::StoryFollowBlock) for 3 s and the banner up for 5 s; at the latest after story_follow_wait_s, unless a
// cutscene or a load runs then (never cut into). Game thread; reads only.
struct StoryGs {
    const char* block = nullptr;  // rules::StoryFollowBlock: the clean gate's first reason
    const char* cap = nullptr;    // rules::StoryCapBlock: the never-cut-into set (the cap, the re-check after a cap)
    const char* cap_hard = nullptr;  // round 39 (G43): rules::StoryCapHardBlock: the hard part (her down load, StoryLoadWhileDown)
    const char* cap_rest = nullptr;  // round 35 S0 review fix: the hard part without KnotSpace (its first-bit reason masks the rest)
    std::uint8_t combat = 0;      // round 39 (G43): rules::kStoryCombat / kStoryCatcher (the game's in-danger flags)
};
// Round 39 (G43): the game's own in-danger flags (byte-checked kInDanger names the manager): plain reads, 0 when unknown.
std::uint8_t ReadDanger() noexcept {
    if (!g_danger_ok) return 0;
    const std::uintptr_t m = mem::Q(A(kDangerGlobal));
    std::uint8_t catcher = 0, combat = 0;
    if (!m || !mem::Rd(m + kDangerCatcher, catcher) || !mem::Rd(m + kDangerCombat, combat)) return 0;
    return static_cast<std::uint8_t>((combat ? rules::kStoryCombat : 0) | (catcher ? rules::kStoryCatcher : 0));
}
// Round 24 (r24): each guest tick: the host's orders into the book, the lock's refusals against her boss state (rules::BossEndStep).
void BossEndTick(double now) {
    if (!g_cfg.boss_end_follow) return;
    orderrules::Msg m;
    if (orders::HostOrders(now, &m, nullptr) && (m.flags & orderrules::kFlagStory)) {
        std::uint32_t open[orderrules::kMaxOrders] = {};
        int n_open = 0;
        for (int i = 0; i < m.n_orders && i < orderrules::kMaxOrders; ++i) open[n_open++] = m.orders[i].id;
        g_host_book.Note(m.done_crc, open, n_open, m.n_orders >= orderrules::kMaxOrders, m.done, (std::min)(m.n_done, orderrules::kMaxDone));
    }
    std::uint64_t cur = 0, req = 0;
    if (!game::ReadGameState(&cur, &req)) return;
    std::uint32_t n = 0;
    std::uint64_t id = 0;
    storylock::SuccessRefusals(&n, &id);
    if (rules::BossEndStep(g_boss_end, now, cur | req, LocalWorldSerial(), n, id))
        Log("[coop] guest: boss end: the lock refused order id %llu in her boss state (%s%s): only a load of the host's save ends that state",
            static_cast<unsigned long long>(id), (g_boss_end.bits & rules::kGsBoss) ? "BossBattle " : "", (g_boss_end.bits & rules::kGsBeatBoss) ? "AfterBeatBoss" : "");
}
// The game state the gate of the waiting save #counter sees: without the boss bits once her fight is over for certain.
std::uint64_t BossEndGate(double now, std::uint32_t counter, std::uint64_t gs) {
    if (!g_cfg.boss_end_follow || !(gs & (rules::kGsBoss | rules::kGsBeatBoss))) return gs;
    BossEndRead& r = g_boss_read;
    if (g_boss_end.id && now >= r.next_ms) {
        r.next_ms = now + 1000;
        r.ok = story::ReadNow(&r.s) && r.s.valid;
        // Her order itself, not the summary's list (cut at six). Kind 0 / 1: the main / sub list's (story_state.cpp ReadSummary).
        story::InfoView iv;
        r.hers_has = story::MissionInfoOf(g_boss_end.id, &iv) && iv.state == storyrules::kStateProgress && iv.res_read && iv.res_kind <= 1;
    }
    rules::BossEndIn in;
    in.now_ms = now;
    {
        Lock l;
        if (const stx::Story* st = g_story_rx.Find(counter)) {
            in.save_known = true, in.save_main = st->main_done, in.save_sub = st->sub_done;
            in.host = rules::HostOrderAt(g_host_book, g_boss_end.id, st->done_crc, &in.save);
        } else {
            in.host = rules::HostOrderAt(g_host_book, g_boss_end.id, 0, nullptr);
        }
    }
    orderrules::Msg m;
    if (orders::HostOrders(now, &m, nullptr) && (m.flags & orderrules::kFlagStory)) in.host_waits = (m.flags & orderrules::kFlagFollowWait) != 0;
    else in.host = rules::HostOrder::unknown;   // no fresh ORD1, or he loads
    in.hers_known = r.ok;
    in.hers_has = r.hers_has;
    in.her_main = r.s.main_done;
    in.her_sub = r.s.sub_done;
    const char* held = rules::BossEndHeld(g_boss_end, in);
    r.stale = rules::BossEndStale(g_boss_end, in) ? counter : 0;
    if (r.counter != counter || held != r.told) {
        r.counter = counter;
        r.told = held;
        if (held)
            Log("[coop] guest: boss end: her boss state still holds the host's save #%u: %s (order id %llu)", counter, held,
                static_cast<unsigned long long>(g_boss_end.id));
        else
            Log("[coop] guest: boss end: her fight is over: order id %llu was refused here %.1f s ago, the host has completed it, his save #%u is from after that "
                "(main %d, sub %d; hers %d, %d): her boss state no longer holds the load",
                static_cast<unsigned long long>(g_boss_end.id), (now - g_boss_end.refused_ms) / 1000.0, counter, in.save_main, in.save_sub, in.her_main, in.her_sub);
    }
    return held ? gs : rules::BossEndGs(gs);
}
// `gate_counter`: the story follow gate's reads name the save that waits (BossEndGate); every other caller sees the state as it is.
StoryGs ReadStoryGs(double now = 0, std::uint32_t gate_counter = 0) {
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    std::uint64_t gs = gs_ok ? (cur | req) : 0;
    bool boss_over = false;  // r25: her fight is over for certain: the game's in-danger flags of that fight no longer hold the save either
    if (gate_counter) {
        const std::uint64_t seen = gs;
        gs = BossEndGate(now, gate_counter, gs);
        boss_over = gs != seen;
    }
    std::uint64_t ls = 0;
    std::uint32_t mask = 0;
    const char* lo = game::LoadOrSetup(&ls, &mask);
    const bool carried = ride::Carried(), driving = vdrive::LocalDriving(nullptr);
    StoryGs r;
    r.combat = boss_over ? 0 : ReadDanger();
    r.block = rules::StoryFollowBlock(gs, gs_ok, lo != nullptr, carried, driving, r.combat);
    r.cap = rules::StoryCapBlock(gs, gs_ok, lo != nullptr, carried, driving);
    r.cap_hard = rules::StoryCapHardBlock(gs, gs_ok, lo != nullptr);
    r.cap_rest = rules::StoryCapHardBlock(gs & ~(1ull << 9), gs_ok, lo != nullptr);  // KnotSpace (bit 9) masked out
    return r;
}
bool StoryGateOpen(double now, std::uint32_t counter) {
    StoryGuest& s = g_sg;
    if (s.counter != counter || !s.waiting) {
        s.counter = counter;
        s.since = now;
        s.clean_since = 0;
        s.reason[0] = 0;
        s.count_since = 0;
        s.cap_told[0] = 0;
        s.waiting = true;
        Log("[coop] guest: the host's story moved on: its save #%u is loaded once your game is clear for %.0f s (never in a cutscene; at the "
            "latest after %d s)",
            counter, rules::kStoryCleanMs / 1000.0, g_cfg.story_follow_wait_s);
        g_ts.next_view_ms = 0;
    }
    const StoryGs st = ReadStoryGs(now, counter);
    const char* why = st.block;
    if (why) {
        s.clean_since = 0;
        if (std::strcmp(why, s.reason) != 0) {
            std::snprintf(s.reason, sizeof(s.reason), "%s", why);
            Log("[coop] guest: story follow waits (%s)", why);
        }
    } else {
        if (!s.clean_since) s.clean_since = now;
        if (s.reason[0]) {
            Log("[coop] guest: story follow: clear again after %s", s.reason);
            s.reason[0] = 0;
        }
    }
    // The cap never cuts into a cutscene, a load or a state that ends in the game's own load (rules::StoryCapBlock); without
    // the game state (its byte check failed, or no read) nothing is known, so the cap never loads either.
    // Round 35 S0: she is down in a section for 20 s (the Seam waits for an input and never loads a save of hers): the Seam
    // alone no longer holds the host's save (rescue::rules::StoryLoadWhileDown); a cutscene, a load or an area change still do
    // (review fix: tested with KnotSpace masked out, cap_rest, since the cap reason names only its first bit).
    // Round 39 (G43): the hard cap set only (StoryCapHardBlock): a boss fight, a menu or a ride never holds her down load.
    if (rescue::rules::StoryLoadWhileDown(g_story_down_force, st.cap_hard, st.cap_rest)) {
        Log("[coop] guest: story follow: loading the host's save #%u after %.1f s: she is down %s (%s) and the Seam never loads a save of hers",
            counter, (now - s.since) / 1000.0, g_story_down_open ? "in the open world" : "in a section", st.cap_hard);
        s.waiting = false;
        s.by_cap = true;
        s.by_down = true;
        s.count_since = 0;
        g_ts.next_view_ms = 0;
        return true;
    }
    // Round 39 (G43): past the cap, a 10 s countdown (her banner) before the load; a never-cut state (StoryCapBlock: now also a
    // boss fight, the result screen, a terminal, a menu, the private room, the cuff menu, a ride or a drive) holds it.
    const double cap_ms = g_cfg.story_follow_wait_s * 1000.0;
    const double count_was = s.count_since;
    const rules::StoryGate g = rules::StoryFollowGate(now, s.since, s.clean_since, cap_ms, st.cap != nullptr, false, &s.count_since);
    if (now - s.since >= cap_ms && st.cap) {
        if (std::strcmp(st.cap, s.cap_told) != 0) {
            std::snprintf(s.cap_told, sizeof(s.cap_told), "%s", st.cap);
            Log("[coop] guest: story follow: past the %d s wait cap, but a load never cuts into %s: it waits until that ends%s",
                g_cfg.story_follow_wait_s, st.cap, count_was > 0 ? " (the countdown stopped)" : "");
            g_ts.next_view_ms = 0;
        }
    } else if (s.cap_told[0] && g != rules::StoryGate::wait) {
        s.cap_told[0] = 0;
    }
    if (g == rules::StoryGate::countdown) {
        if (count_was <= 0)
            Log("[coop] guest: story follow: the %d s wait cap is over: the host's save #%u loads in %.0f s (countdown banner%s%s)",
                g_cfg.story_follow_wait_s, counter, rules::kStoryCapCountdownMs / 1000.0, why ? "; still " : "", why ? why : "");
        g_ts.next_view_ms = 0;
        return false;
    }
    if (g == rules::StoryGate::wait) return false;
    Log("[coop] guest: story follow: loading the host's save #%u after %.1f s (%s%s)", counter, (now - s.since) / 1000.0,
        g == rules::StoryGate::load ? "clear for 3 s" : "the wait cap and its 10 s countdown; still ", g == rules::StoryGate::load ? "" : (why ? why : "clear"));
    s.count_since = 0;
    s.waiting = false;
    s.by_cap = g == rules::StoryGate::load_cap;
    s.by_down = false;
    g_ts.next_view_ms = 0;
    return true;
}

// Just before the in-world load call (review fix): the gate opened at least 200 ms earlier (the slot cache refresh between),
// so it is checked again. Null: the load goes ahead. Else the gate waits again for this save (its banner time and cap kept).
const char* StoryGateRecheck(double now) {
    StoryGuest& s = g_sg;
    const StoryGs st = ReadStoryGs(now, s.counter);
    const char* why = s.by_down ? st.cap_hard : s.by_cap ? st.cap : st.block;   // round 39 (G43): down: the hard cap set only
    if (why && s.by_down && rescue::rules::StoryLoadWhileDown(g_story_down_force, why, st.cap_rest)) why = nullptr;  // round 35 S0: still down
    if (!why) return nullptr;
    Log("[coop] guest: story follow: the load of the host's save #%u waits again (%s came before the load call)", s.counter, why);
    std::snprintf(s.reason, sizeof(s.reason), "%s", why);
    s.clean_since = 0;
    s.waiting = true;   // same counter: StoryGateOpen goes on from here (no new "moved on", the cap counts from the first wait)
    g_ts.next_view_ms = 0;
    return why;
}

// The world she is in after a load that is no story follow (rules::GuestWorldCounter: the host's STORY names it for a late join in a
// session of more than two players).
std::uint32_t LoadedWorld(const PendingLoad& job) {
    const stx::Offer& offer = job.offer;
    std::uint32_t w = 0;
    bool named = false;
    {
        Lock l;
        const stx::Story* st = g_story_rx.Find(offer.load_counter, job.session);
        named = st && st->world_counter;
        w = rules::GuestWorldCounter(offer.reason, offer.load_counter, st);
    }
    if (offer.reason != stx::Reason::late_join) return w;
    if (named) Log("[coop] guest: in the host's world #%u (save #%u)", w, offer.load_counter);
    else if (roster::Get().max > 2)
        Log("[coop] guest: ERROR: the host did not say which world his save #%u is in: #%u is taken, and the shared world may stay apart until his next load",
            offer.load_counter, w);
    return w;
}

// The story-follow load reached the world: the host's world counter kept (its STORY; the host's world did not change), the
// teleport to the host, then the verify.
void StoryFollowLoaded(double now, const stx::Offer& offer) {
    StoryGuest& s = g_sg;
    bool have = false;
    {
        Lock l;
        if (const stx::Story* st = g_story_rx.Find(offer.load_counter)) {
            have = true;
            s.want = *st;
        }
    }
    if (have && s.want.world_counter) g_ts.loaded_counter = s.want.world_counter;
    else if (!g_ts.loaded_counter) g_ts.loaded_counter = offer.load_counter;
    Log("[coop] guest: story follow: in the host's world #%u again (save #%u)%s", g_ts.loaded_counter, offer.load_counter,
        have ? "" : "; no STORY from the host: not verified");
    s.verify = have;
    s.next_verify = now + 1000;
    s.verify_until = now + 20000;
    s.tp_at = now + 2000;
    s.tp_until = now + 17000;
    s.tp_repat = false;
    s.tp_held_since = 0, s.tp_hold_told = false;
}

// GitHub issue #27: her Sam's position now (false: not known), for the story follow teleport's near skip.
bool LocalSamPos(double (&out)[3]) {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return false;
    return mem::Read(reinterpret_cast<std::uintptr_t>(e) + 0xC8, out, sizeof(out));  // Entity +0xC8: its position (doubles)
}

// r16 (B1, follow_tp_beside; the Discord report "teleported back behind Sam"): the teleport to the host goes to his NEWEST pose
// (his newest received pose, under 1 s old) at his side (scenerules::SideOfHost: 1.5 m to his right on foot, beside his vehicle),
// not to his partner body (drawn interp_delay_ms late: behind him while he walks), through the debug queue's Teleport (place). A
// refused place (a wall, water) falls back to the partner body once; 1.5 s after it the run's check: where she stands from him.
constexpr double kSidePoseMaxMs = 1000, kSideCheckMs = 1500;
struct SideTp {
    std::uint32_t serial = 0;      // the queued Teleport (0: none watched)
    const char* what = "";
    double check_at = 0, until = 0;
    bool fallback = false;         // the body fallback was queued already
};
SideTp g_side;
// The teleport to the host now: at his side from his newest pose (true, `how` says so), else to his partner body. The serial.
std::uint32_t QueueTpToHost(const char* what, char* how, std::size_t cap) {
    double pos[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx_ms = 0;
    const double t = link::NowMsPrecise();
    if (g_cfg.follow_tp_beside && sync::PartnerNewestPose(pos, &yaw, &riding, &rx_ms) && t - rx_ms <= kSidePoseMaxMs) {
        double side[3];
        st::scenerules::SideOfHost(pos, yaw, riding, side);
        debug::Request r;
        r.action = debug::Action::teleport;
        r.v[0] = side[0], r.v[1] = side[1], r.v[2] = side[2];
        r.i = 0;  // place
        const std::uint32_t serial = debug::Queue(r);
        if (serial) {
            g_side = SideTp{};
            g_side.serial = serial, g_side.what = what, g_side.until = t + 10000;
            std::snprintf(how, cap, "debug action #%u: Teleport, at his side, his newest pose %.0f ms old, %s, to (%.1f, %.1f, %.1f)", serial, t - rx_ms,
                          riding ? "beside his vehicle" : "1.5 m to his right", side[0], side[1], side[2]);
            return serial;
        }
    }
    const std::uint32_t serial = debug::Queue(debug::Action::teleport_to_partner);
    std::snprintf(how, cap, "debug action #%u: Teleport to partner%s", serial,
                  g_cfg.follow_tp_beside ? ", his partner body: no pose of his under 1 s old" : "");
    return serial;
}
// Every tick: the side teleport's result (refused: the body once) and the check after it.
void SideTpTick(double now) {
    if (!g_side.serial) return;
    const double t = link::NowMsPrecise();
    if (!g_side.check_at) {
        debug::Result r;
        if (!debug::ResultFor(g_side.serial, &r)) {
            if (t > g_side.until) g_side = SideTp{};
            return;
        }
        if (!r.ok && !g_side.fallback) {
            g_side.fallback = true;
            const std::uint32_t serial = debug::Queue(debug::Action::teleport_to_partner);
            Log("[coop] guest: %s: the place at the host's side was refused (%s): teleport to his partner body instead (debug action #%u: Teleport to partner)", g_side.what,
                r.text, serial);
            g_side = SideTp{};
            return;
        }
        g_side.check_at = t + kSideCheckMs;
        return;
    }
    if (t < g_side.check_at) return;
    double pos[3] = {}, me[3] = {};
    float yaw = 0;
    bool riding = false;
    double rx_ms = 0;
    if (sync::PartnerNewestPose(pos, &yaw, &riding, &rx_ms) && LocalSamPos(me)) {
        const double d = std::sqrt((me[0] - pos[0]) * (me[0] - pos[0]) + (me[1] - pos[1]) * (me[1] - pos[1]));
        Log("[coop] guest: %s: after the teleport: %.1f m from the host's newest pose, %.0f degrees from his facing (90: at his side, 180: behind him)%s", g_side.what, d,
            st::scenerules::SideAngleDeg(pos, yaw, me), riding ? ", he rides" : "");
    }
    (void)now;
    g_side = SideTp{};
}

void StoryGuestTick(double now, bool in_world) {
    StoryGuest& s = g_sg;
    if (!in_world) return;
    SideTpTick(now);
    if (s.tp_at && s.tp_repat) {
        // Round 38 (G34): after the host's Retry: his post-retry position, once his STATE says he is in the world again.
        double p[3] = {};
        bool host_world = false;
        {
            Lock l;
            host_world = g_ui.have_host_state && g_ui.host_state.phase == stx::HostPhase::world && g_ui.host_state.load_counter >= s.repat_counter;
        }
        const bool pos = sync::DebugPartnerPosition(p);
        const rules::RepatTp step = rules::RepatriationTpStep(now, s.tp_at, s.tp_until, host_world, pos);
        if (step == rules::RepatTp::wait) {
            if (now >= s.tp_at && !s.tp_repat_told) {
                s.tp_repat_told = true;
                Log("[coop] guest: %s: waiting for the host (%s)", s.tp_what, !host_world ? "his retry load is not over yet" : "no position of his yet");
            }
        } else {
            s.tp_at = 0;
            s.tp_repat = false;
            if (step == rules::RepatTp::give_up) {
                Log("[coop] guest: %s: no position of the host within %.0f s: no teleport", s.tp_what, rules::kRepatTpMaxMs / 1000.0);
            } else if (const char* gw = scene::MoveGuard()) {
                // review fix (#27): the move guard and the fade apply to the Retry's teleport too; it is a move she expects, so it
                // waits for the guard (the branch below holds it) instead of being dropped
                s.tp_at = now, s.tp_until = now + 15000, s.tp_held_since = now, s.tp_hold_told = false;
                Log("[coop] guest: %s: the teleport to the host waits: %s", s.tp_what, gw);
            } else {
                movefade::Cover(s.tp_what);  // the game's own screen fade over the move (move_fade=1)
                char how[200];
                QueueTpToHost(s.tp_what, how, sizeof(how));  // r16 (B1, follow_tp_beside): at his side, his newest pose
                Log("[coop] guest: %s: teleport to the host%s at (%.1f, %.1f, %.1f) (%s)", s.tp_what,
                    step == rules::RepatTp::late ? " (his retry load did not end within 60 s here: his last known position)" : ", back in the world,",
                    p[0], p[1], p[2], how);
            }
        }
    }
    // Review fix (G34): never while the repatriation's teleport waits for the host's world (above): his position then is stale
    // (his body's or the last target, from before his Retry), and its own 'go' teleport would never come.
    if (s.tp_at && !s.tp_repat && now >= s.tp_at) {
        double p[3] = {};
        if (sync::DebugPartnerPosition(p)) {
            s.tp_at = 0;
            // GitHub issue #27: no story follow teleport when the load put her near him already (story_follow_near_m), nor any while a private room
            // is on either side (move_room_guard: a load into his room save): the move is dropped, never made later
            double me[3] = {};
            const double d = LocalSamPos(me) ? std::sqrt((me[0] - p[0]) * (me[0] - p[0]) + (me[1] - p[1]) * (me[1] - p[1]) + (me[2] - p[2]) * (me[2] - p[2])) : -1.0;
            if (std::strcmp(s.tp_what, "story follow") == 0 && st::scenerules::StoryTpNear(d, g_cfg.story_follow_near_m)) {
                Log("[coop] guest: %s: no teleport to the host: she is %.1f m from him already (story_follow_near_m=%.0f)", s.tp_what, d, g_cfg.story_follow_near_m);
            } else if (const char* gw = scene::MoveGuard()) {
                // review fix (#27, decision (b)): her own death's / the host's Retry's / New Game's teleport waits for the guard
                // (at most 5 min); the story follow's is dropped as before
                const bool expected = std::strcmp(s.tp_what, "story follow") != 0;
                if (!s.tp_held_since) s.tp_held_since = now;
                const auto g = st::scenerules::GuardedTpStep(true, expected, now - s.tp_held_since);
                if (g == st::scenerules::GuardedTp::hold) {
                    s.tp_at = now + 1000, s.tp_until = now + 16000;
                    if (!s.tp_hold_told) {
                        s.tp_hold_told = true;
                        Log("[coop] guest: %s: the teleport to the host waits: %s (%.0f m from him; at most %.0f s)", s.tp_what, gw, d,
                            st::scenerules::kGuardHoldMaxMs / 1000.0);
                        nativeui::Post("You join the host when he leaves his private room.");
                    }
                } else {
                    Log("[coop] guest: %s: no teleport to the host: %s (%.0f m from him%s)", s.tp_what, gw, d,
                        expected ? "; it waited 5 min" : "");
                    s.tp_held_since = 0, s.tp_hold_told = false;
                }
            } else {
                movefade::Cover(s.tp_what);  // the game's own screen fade over the move (move_fade=1)
                char how[200];
                QueueTpToHost(s.tp_what, how, sizeof(how));  // r16 (B1, follow_tp_beside): at his side, his newest pose
                Log("[coop] guest: %s: teleport to the host (%s) from %.0f m%s", s.tp_what, how, d, s.tp_held_since ? " (it waited for the move guard)" : "");
                s.tp_held_since = 0, s.tp_hold_told = false;
            }
        } else if (now > s.tp_until) {
            s.tp_at = 0;
            Log("[coop] guest: %s: no position of the host within 15 s: no teleport", s.tp_what);
        }
    }
    if (!s.verify || now < s.next_verify) return;
    s.next_verify = now + 1000;
    sr::Summary sum;
    if (story::ReadNow(&sum) && sum.valid) {
        s.verify = false;
        const int hep = s.want.episode == 0xFF ? -1 : static_cast<int>(s.want.episode);
        if (sum.done_crc == s.want.done_crc && sum.episode == hep) {
            std::snprintf(s.last, sizeof(s.last), "verified (episode %d, main %d, sub %d done, done crc 0x%08X)", sum.episode, sum.main_done, sum.sub_done,
                          sum.done_crc);
            // round 39 (G42): her orders in progress now (an order start or fail of the host's leaves done_crc as it was)
            orderrules::Msg om;
            orderrules::FromSummary(om, sum);
            char ob[320];
            orderrules::FormatOrders(om, ob, sizeof(ob));
            Log("[coop] guest: story follow %s; orders in progress here: %s", s.last, ob);
            // Round 39 (G44): her world progress (the connection levels, the Q-pid units) against the host's newest ORD1. His is
            // his now, not his save's: a difference is logged, never a mismatch (a change of his since arms his next follow).
            sr::Progress mine;
            std::uint32_t hcrc = 0;
            int hstars = 0, hjoined = 0;
            const bool have_mine = story::ReadProgress(&mine) && mine.valid;
            const bool have_his = orders::HostProgress(now, &hcrc, &hstars, &hjoined);
            char pb[200];
            if (have_mine) sr::FormatProgress(mine, pb, sizeof(pb));
            else std::snprintf(pb, sizeof(pb), "not read");
            if (have_mine && have_his && mine.crc == hcrc)
                Log("[coop] guest: story follow: world progress matches the host's (%s)", pb);
            else if (have_mine && have_his)
                Log("[coop] guest: story follow: world progress differs from the host's now (ours: %s; his: crc 0x%08X, %d stars, %d Q-pid units "
                    "joined): his next save brings it",
                    pb, hcrc, hstars, hjoined);
            else
                Log("[coop] guest: story follow: world progress not compared (ours: %s; the host's: %s)", pb,
                    have_his ? "read" : "not in his ORD1 (an older build, or not read)");
        } else {
            std::snprintf(s.last, sizeof(s.last), "MISMATCH (host episode %d, main %u, sub %u, crc 0x%08X; ours episode %d, main %d, sub %d, crc 0x%08X)", hep,
                          s.want.main_done, s.want.sub_done, s.want.done_crc, sum.episode, sum.main_done, sum.sub_done, sum.done_crc);
            Log("[coop] guest: story follow %s: the host offers its next save", s.last);
            Lock l;
            ++g_story_mismatch_n;
        }
    } else if (now > s.verify_until) {
        s.verify = false;
        std::snprintf(s.last, sizeof(s.last), "not verified (the story probe did not read for 20 s)");
        Log("[coop] guest: story follow %s", s.last);
    }
}

// GitHub issue #3 (newgame_together_adopt=1 only; game thread): the host's first save of a New Game together adopted without a load
// when her world is the same New Game (rules::ngt::Adopt: both birthday pages went on together, her world not reloaded since, the
// host's story crc equal to hers, playable now). The save stays written (manualsave5: her Retry and a rejoin load it); RESULT ok goes
// to the host. True: adopted. Anything else: false, and the save is loaded at the gate as always.
bool NgtAdopt(double now, bool playable) {
    if (!g_cfg.newgame_together_adopt) return false;
    PendingLoad job;
    {
        Lock l;
        if (!g_pending.ready || g_pending.taken) return false;
        job = g_pending;
    }
    ngt::AdoptFacts f;
    if (!ngt::GuestAdoptFacts(job.offer.load_counter, &f)) return false;
    sr::Summary sum;
    const bool have = story::ReadNow(&sum) && sum.valid;
    rules::ngt::AdoptIn a;
    a.key = true;
    a.host_allows = f.host_allows;
    a.same_id = f.same_id;
    a.released_together = f.released_together;
    {
        Lock l;
        a.world_unchanged = g_local_world == f.costart_serial;
    }
    a.host_story_crc = f.host_story_crc;
    a.my_story_crc = have ? sum.done_crc : 0;
    a.in_world_playable = playable && ReadStoryGs().block == nullptr;
    if (!rules::ngt::Adopt(a)) {
        static std::uint32_t told = 0;
        if (a.in_world_playable && told != job.offer.load_counter) {
            told = job.offer.load_counter;
            Log("[coop] guest: the host's first save #%u is not adopted (host allows %d, together %d, world unchanged %d, story crc host 0x%08X / "
                "ours 0x%08X): it is loaded at the gate",
                job.offer.load_counter, a.host_allows ? 1 : 0, a.released_together ? 1 : 0, a.world_unchanged ? 1 : 0, a.host_story_crc, a.my_story_crc);
        }
        return false;
    }
    {
        Lock l;
        if (!g_pending.ready || g_pending.taken || g_pending.offer.load_counter != job.offer.load_counter) return false;
        g_pending.ready = false;
        ++g_local_world;
        g_world_job = job;
        g_world_job_have = true;
    }
    g_ts.loaded_counter = job.offer.load_counter;
    g_sg.waiting = false;
    PostLoadResult(stx::ResultCode::ok);
    ngt::GuestJoined(true, job.offer.load_counter);
    g_sg.tp_what = "New Game together";
    g_sg.tp_at = now + 2000; g_sg.tp_held_since = 0, g_sg.tp_hold_told = false;
    g_sg.tp_until = now + 17000;
    g_sg.tp_repat = false;
    Log("[coop] guest: the host's first save #%u adopted without a load (the same New Game world; manualsave%d kept for a Retry)",
        job.offer.load_counter, job.slot);
    return true;
}

// Round 24 (r24): the save that waits is from before the end of her fight, and the host's newer one cannot be sent while it waits: given
// up. Its RESULT is ok, as for a save adopted without a load (NgtAdopt): load_refused would make her "waiting" for him, and he would send
// the same old save as a late join and forget the newer one (run 20261224-100355). True: dropped.
bool BossEndDrop(std::uint32_t counter) {
    if (!counter || g_boss_read.stale != counter) return false;
    g_boss_read.stale = 0;
    {
        Lock l;
        if (!g_pending.ready || g_pending.taken || g_pending.offer.load_counter != counter || g_pending.offer.reason != stx::Reason::story_follow) return false;
        g_pending.ready = false;
    }
    g_sg.waiting = false;
    PostLoadResult(stx::ResultCode::ok);
    Log("[coop] guest: boss end: the host's save #%u is from before the end of her fight and his newer one waits behind it: given up, the newer one comes",
        counter);
    return true;
}

void GuestLoadTick(double now, std::uintptr_t session, game::Entity* player, const game::Guid& guid, bool stable) {
    TickState& t = g_ts;
    switch (t.load) {
        case TickState::Load::idle: {
            // Round 38 (G32): a load request of hers went to the host's save (H_wreq): its load is already requested, so
            // straight to the wait for the new world.
            {
                Lock l;
                if (g_redirect.posted) {
                    g_redirect.posted = false;
                    t.job = g_redirect.job;
                    t.redirect = true;
                    t.redirect_pending = g_redirect.from_pending;
                    std::snprintf(t.redirect_kind, sizeof(t.redirect_kind), "%s", g_redirect.kind);
                    t.redirect_n = g_redirect.n;
                    t.start_player = g_redirect.player;
                    t.start_guid = g_redirect.guid;
                    t.saw_gap = !player || reinterpret_cast<std::uintptr_t>(player) != g_redirect.player;
                    t.saw_load = t.saw_gone = false;
                    t.load_at_title = false;
                    t.load = TickState::Load::wait_world;
                    t.load_t = now;
                    if (t.job.offer.reason == stx::Reason::story_follow) g_sg.waiting = false;
                    return;
                }
            }
            if (t.quit_at) return;  // QuitGame is on its way to the title: the save is loaded there
            bool story = false;
            std::uint32_t story_counter = 0;
            bool ngt_first = false;
            {
                Lock l;
                if (!g_pending.ready) {
                    g_sg.waiting = false;
                    return;
                }
                story = g_pending.offer.reason == stx::Reason::story_follow;
                story_counter = g_pending.offer.load_counter;
                ngt_first = g_pending.offer.reason == stx::Reason::new_game_first_save;
            }
            // GitHub issue #3: in her co-started New Game the host's first save waits at the same gate (never into her opening, a
            // prompt or a cutscene), unless it is adopted without a load (newgame_together_adopt=1, NgtAdopt).
            ngt_first = ngt_first && session != 0 && ngt::GuestCoStarted();
            if (ngt_first && NgtAdopt(now, player != nullptr && stable)) return;
            // Round 32 D: a story-follow save in the world waits at its gate (StoryGateOpen).
            if ((story || ngt_first) && session != 0 && !StoryGateOpen(now, story_counter)) {
                if (story) BossEndDrop(story_counter);  // round 24 (r24)
                return;
            }
            if (session == 0) g_sg.waiting = false;
            // At the title: only once its menu is up (rules::GuestTitleLoadReady: the relabelled title page on screen for
            // a moment, or, without it, the time rule past the boot screens / the teardown after QuitGame). Until then
            // the save waits; nothing of the game is called.
            if (session == 0 && !rules::GuestTitleLoadReady(now, t.first_tick_ms, true, t.title_since, t.native_since)) {
                if (!t.told_title_wait) {
                    t.told_title_wait = true;
                    Log("[coop] guest: the host's save is here; the title load waits until the title menu has been up for a while "
                        "(the game's own title page %.0f s on screen, or %.0f s after the start and %.0f s at the title)",
                        rules::kNativeTitleSettleMs / 1000.0, rules::kTitleBootMs / 1000.0, rules::kTitleSettleMs / 1000.0);
                }
                return;
            }
            if (session == 0)
                Log("[coop] guest: the title is ready for the load (%s)",
                    rules::NativeTitleReady(now, true, t.native_since) ? "the game's own title page is up" : "the time rule");
            t.told_title_wait = false;
            Lock l;
            // Checked again under the take's own lock (review fix): the worker may have dropped this save (a newer story
            // follow replaces one that waits) or refilled the slot with another since the check above. Then: the next tick.
            if (!g_pending.ready || g_pending.taken || g_pending.offer.load_counter != story_counter ||
                (g_pending.offer.reason == stx::Reason::story_follow) != story)
                return;
            g_pending.taken = true;
            t.job = g_pending;
            t.load = TickState::Load::refresh;
            t.load_t = now;
            return;
        }
        case TickState::Load::refresh: {
            const int has = CallRefreshAndHas(t.job.slot);
            Log("[coop] guest: slot cache refreshed (0x141A00DA0); manualsave%d %s", t.job.slot,
                has > 0 ? "exists" : has == 0 ? "is MISSING (the game's cache filter refused it)" : "check FAULTED");
            if (has <= 0) {
                PostLoadResult(stx::ResultCode::load_refused);
                Lock l;
                if (g_pending.taken && g_pending.offer.load_counter == t.job.offer.load_counter) g_pending.ready = false;   // ours only
                t.load = TickState::Load::idle;
                return;
            }
            t.load = TickState::Load::call;
            t.load_t = now + 200;  // the next tick after 200 ms (as the proof run)
            return;
        }
        case TickState::Load::call: {
            if (now < t.load_t) return;
            if (session == 0 && !rules::GuestTitleLoadReady(now, t.first_tick_ms, true, t.title_since, t.native_since)) return;   // left a world meanwhile
            // Review fix: a story-follow load in the world checks its gate again here (a cutscene trigger, a menu, a load may
            // have come since it opened): back to the gate with the save kept (not taken, so a newer one may replace it).
            if (session != 0 && (t.job.offer.reason == stx::Reason::story_follow || (t.job.offer.reason == stx::Reason::new_game_first_save && ngt::GuestCoStarted())) &&
                StoryGateRecheck(now)) {
                Lock l;
                if (g_pending.taken && g_pending.offer.load_counter == t.job.offer.load_counter) g_pending.taken = false;
                t.load = TickState::Load::idle;
                return;
            }
            t.load_at_title = session == 0;
            t.start_player = reinterpret_cast<std::uintptr_t>(player);
            t.start_guid = guid;
            t.saw_gap = player == nullptr;
            t.saw_load = t.saw_gone = false;
            bool ok = false;
            if (!g_load_call) {
                // Fallback (a load call failed its byte check): hidden runs only, a virtual pad A on CONTINUE with the gate open
                // (the session's slots were wiped at its start, so CONTINUE is the save just written).
                if (t.load_at_title && automation::Enabled()) {
                    g_allow_until_ms.store(static_cast<long long>(now + 20000));
                    overlay::input::PadState p;
                    p.connected = true;
                    p.buttons = 0x1000;  // XINPUT_GAMEPAD_A
                    overlay::input::SetVirtualPad(p);
                    t.fallback_until = now + 200;
                    ok = true;
                    Log("[coop] guest: FALLBACK: the direct load calls are unavailable; virtual pad A on CONTINUE (gate open 20 s)");
                } else {
                    Log("[coop] guest: the direct load calls are unavailable and this is %s: the save cannot be loaded",
                        t.load_at_title ? "not a hidden run" : "the world");
                }
            } else if (t.load_at_title) {
                const int r = CallTitleLoad(t.job.slot);
                Log("[coop] guest: title load of manualsave%d (0x142624A70, gate opened for this call) -> %d", t.job.slot, r);
                ok = r == 1;
                if (ok) t.title_accepted = true;
            } else {
                // Round 42 (M8 G62): her kit snapshotted while her world is still hers (guest_kit.hpp)
                guestkit::BeforeLoad(stx::ReasonName(t.job.offer.reason));
                guestcos::BeforeLoad(stx::ReasonName(t.job.offer.reason));  // GitHub issue #29: her look too
                gstate::BeforeLoad(stx::ReasonName(t.job.offer.reason));    // round 50 (r14): her saved state, a last time before the load
                ok = CallPauseLoad(t.job.slot);
                Log("[coop] guest: in-world load of manualsave%d (0x142636990) %s", t.job.slot, ok ? "requested" : "FAULTED");
            }
            {
                Lock l;
                if (g_pending.taken && g_pending.offer.load_counter == t.job.offer.load_counter) g_pending.ready = false;   // ours only
            }
            if (!ok) {
                PostLoadResult(stx::ResultCode::load_refused);
                t.load = TickState::Load::idle;
                return;
            }
            t.load = TickState::Load::wait_world;
            t.load_t = now;
            return;
        }
        case TickState::Load::wait_world: {
            if (t.fallback_until && now >= t.fallback_until) {
                overlay::input::SetVirtualPad(overlay::input::PadState{true});
                t.fallback_until = 0;
            }
            const bool differs = player && (reinterpret_cast<std::uintptr_t>(player) != t.start_player || guid != t.start_guid);
            if (!player || differs) t.saw_gap = true;
            if (game::LoadOrSetup(nullptr, nullptr)) t.saw_load = true;
            if (!player && t.saw_load) t.saw_gone = true;
            if (rules::LoadReachedWorld(stable, differs, t.saw_gone)) {
                if (!differs)
                    Log("[coop] guest: the new world's Sam has the address and GUID of the one before the load (0x%llX): the load is told by the game's own "
                        "loading and the time without a player",
                        static_cast<unsigned long long>(t.start_player));
                Log("[coop] guest: in the world after %.1f s: the host's save #%u (%s, '%s') is loaded", (now - t.load_t) / 1000.0, t.job.offer.load_counter,
                    t.job.offer.slot_name, t.job.title.c_str());
                const bool redirect = t.redirect;
                t.redirect = false;
                if (!redirect || t.redirect_pending) PostLoadResult(stx::ResultCode::ok);
                {
                    Lock l;
                    ++g_local_world;
                    g_world_job = t.job;
                    g_world_job_have = true;
                }
                t.qs_sweep_at = now + 10000;   // the game's post-load quick save, if any, is written by then
                g_sg.tp_what = "story follow";
                if (redirect)
                    Log("[coop] guest: in-world load request #%u (%s): the host's save #%u is loaded instead; the teleport to the host follows",
                        t.redirect_n, t.redirect_kind, t.job.offer.load_counter);
                if (t.job.offer.reason == stx::Reason::story_follow) StoryFollowLoaded(now, t.job.offer);
                else if (!redirect || t.redirect_pending) t.loaded_counter = LoadedWorld(t.job);
                if (ngt::GuestCoStarted()) {
                    // GitHub issue #3: the host's save in her co-started world: one world again; the teleport to the host (he played on
                    // since the save)
                    ngt::GuestJoined(false, t.job.offer.load_counter);
                    if (!redirect) {
                        g_sg.tp_what = "New Game together";
                        g_sg.tp_at = now + 2000; g_sg.tp_held_since = 0, g_sg.tp_hold_told = false;
                        g_sg.tp_until = now + 17000;
                        g_sg.tp_repat = false;
                    }
                }
                if (redirect) {
                    // The teleport to the host (StoryGuestTick: once his position is known, within 15 s).
                    g_sg.tp_what = "Game Over";
                    g_sg.tp_at = now + 2000; g_sg.tp_held_since = 0, g_sg.tp_hold_told = false;
                    g_sg.tp_until = now + 17000;
                    g_sg.tp_repat = false;
                } else if (t.job.offer.reason == stx::Reason::retry) {
                    // Round 38 (G34): the host's Retry (his newest autosave stands in for his checkpoint): the teleport to his
                    // post-retry position once his STATE says he is in the world again (StoryGuestTick, RepatriationTpStep).
                    g_sg.tp_what = "repatriation (the host's Retry)";
                    g_sg.tp_at = now + rules::kRepatTpDelayMs; g_sg.tp_held_since = 0, g_sg.tp_hold_told = false;
                    g_sg.tp_until = now + rules::kRepatTpMaxMs;
                    g_sg.tp_repat = true;
                    g_sg.tp_repat_told = false;
                    g_sg.repat_counter = t.job.offer.load_counter;
                    Log("[coop] guest: repatriation: the host's Retry (save #%u, %s, approx) is loaded: teleport to the host once he is back in "
                        "the world (%.0f s at most); his next save follows (it brings his mission state)",
                        t.job.offer.load_counter, t.job.offer.slot_name, rules::kRepatTpMaxMs / 1000.0);
                }
                t.title_accepted = false;
                if (t.job.offer.reason == stx::Reason::late_join && !t.tp_offered && visit::VisitorActive() && !redirect) {
                    // Friendly visits: the visitor lands next to the host at once (no hold-F offer), as the Game Over redirect does.
                    t.tp_offered = true;
                    g_sg.tp_what = "visit (late join)";
                    g_sg.tp_at = now + 2000; g_sg.tp_held_since = 0, g_sg.tp_hold_told = false;
                    g_sg.tp_until = now + 17000;
                    g_sg.tp_repat = false;
                    Log("[coop] guest: visit: the host's save is loaded: teleport next to the host (automatic, within 15 s)");
                } else if (t.job.offer.reason == stx::Reason::late_join && !t.tp_offered) {
                    t.tp_offered = true;
                    t.tp_offer_until = now + kTeleportOfferMs;
                    Log("[coop] guest: you joined while the host was playing: 'Teleport to host' is offered once (F9 menu) for %.0f s",
                        kTeleportOfferMs / 1000.0);
                }
                t.load = TickState::Load::idle;
                return;
            }
            if (now - t.load_t > kLoadTimeoutMs) {
                Log("[coop] guest: the load of manualsave%d did not reach the world within %.0f s: FAILED", t.job.slot, kLoadTimeoutMs / 1000.0);
                if (!t.redirect || t.redirect_pending) PostLoadResult(stx::ResultCode::load_failed);
                if (t.saw_gap) guestkit::LoadLost();  // r25: whose world she is in is not known: its Sam is never taken as hers
                t.redirect = false;
                t.title_accepted = false;
                t.load = TickState::Load::idle;
            }
            return;
        }
    }
}

// The guest's game back to its title (the host is there, or the link stayed lost): QuitGame, watched.
void GuestQuit(double now, const char* why) {
    TickState& t = g_ts;
    if (t.quit_at || t.quit_unusable) return;
    if (!g_quit_ok) {
        t.quit_unusable = true;
        Log("[coop] guest: %s, but QuitGame failed its byte check: staying in the world", why);
        return;
    }
    Log("[coop] guest: %s: QuitGame (0x142642B20) to go back to the title", why);
    t.quit_why = why;
    if (!CallQuit()) {
        t.quit_unusable = true;
        Log("[coop] guest: QuitGame FAULTED: staying in the world");
        return;
    }
    t.quit_at = now;
}

// ---------------------------------------------------------------- story follow, host (round 32 D)
// The host's story (story::ReadNow: works without the dev tools) at 1 Hz and at each save's start; a change arms the
// trigger, the game's own next save of that story is offered (reason 6). Never a forced save. Game thread; reads only (the
// story probe's two lookups and the save watch are byte-checked; a failed check turns story follow off with one line).
// Round 39 (M5 G42): the key also folds the orders in progress (rules::ProgressKey), so an order START or FAIL arms the
// trigger like a completion (coalesced with any change already armed, the same 20 s spacing).
std::uint32_t StoryKeyOf(const sr::Summary& s) {
    const int n = s.progress_count < sr::Summary::kMaxProgress ? s.progress_count : sr::Summary::kMaxProgress;
    return rules::StoryKey(s.done_crc ^ g_sh.salt ^ rules::ProgressKey(s.progress_id, n), s.episode);
}

// Round 39 (M5 G44, docs/coop-session.md "World progress"): the trigger's key folds the world progress too (each place's
// connection level and points, the Q-pid units: story::ReadProgress, read now; its last good read when a read fails); `major`
// is the key without it (StoryLow: an arm of the world progress alone is low priority). story_progress_gap_s=0: not folded.
struct StoryKeys {
    std::uint32_t full = 0, major = 0;
};
// Round 44 (M10 G80, docs/coop-session.md "Roads and signs"): the road part of the key: a newly completed auto-paver (a road
// built) is a story change of its own (a normal follow, not a low-priority one). The first read of a world is its baseline:
// a trigger taken before it is re-based (the same story, not a change). road_follow=0, or no read yet: nothing folded.
std::uint32_t RoadMix(StoryHost& h) {
    if (!g_cfg.road_follow) return 0;
    std::vector<roadrules::Paver> pv;
    if (wshare::Roads(&pv)) {
        const bool first = !h.roads.have;
        const std::vector<std::uint32_t> added = h.roads.Update(pv);
        if (first) {
            const roadrules::Summary rs = roadrules::Summarize(pv);
            Log("[coop] host: roads (world #%u): %zu auto-pavers, %zu complete (crc 0x%08X); a newly completed one arms the story follow (road_follow=1)", h.world,
                rs.n, rs.complete, static_cast<unsigned>(h.roads.crc));
            const std::uint32_t mix = roadrules::Mix(h.roads.crc);
            if (h.trig.have_base) h.trig.base ^= mix, h.trig.base_major ^= mix;
            if (h.trig.armed) h.trig.target ^= mix, h.trig.target_major ^= mix;
            if (h.trig.snap) h.trig.snap_story ^= mix;
        } else if (!added.empty()) {
            h.road_new.insert(h.road_new.end(), added.begin(), added.end());
        }
    } else if (!h.road_unread_told && !h.roads.have) {
        h.road_unread_told = true;
        Log("[coop] host: roads: the auto-pavers are not readable (world #%u): roads are not followed until they are", h.world);
    }
    return h.roads.have ? roadrules::Mix(h.roads.crc) : 0;
}

StoryKeys KeysOf(const sr::Summary& s) {
    StoryHost& h = g_sh;
    StoryKeys k;
    k.major = StoryKeyOf(s) ^ RoadMix(h);
    k.full = k.major;
    if (g_cfg.story_progress_gap_s <= 0) return k;
    sr::Progress p;
    if (story::ReadProgress(&p) && p.valid) {
        if (!h.have_prog) {
            char t[200];
            sr::FormatProgress(p, t, sizeof(t));
            Log("[coop] host: world progress (world #%u): %s; a change of it alone arms a low-priority story follow (min gap %d s)", h.world, t,
                g_cfg.story_progress_gap_s);
            h.prog_prev = p;
            // The baseline was taken before the first read of it (this world's first probes): the same story, not a change.
            if (h.trig.have_base && !h.trig.armed && h.trig.base == k.major) h.trig.base = k.major ^ sr::ProgressMix(p.crc);
        } else if (!sr::SameProgress(p, h.prog)) {
            h.prog_prev = h.prog;
        }
        h.prog = p;
        h.have_prog = true;
    }
    if (h.have_prog) k.full = k.major ^ sr::ProgressMix(h.prog.crc);
    return k;
}

// Round 39 (M5 G42, docs/coop-session.md "Order changes and the host's follow save"): an order edge at the 1 Hz probe (the
// trigger saw it already: StoryObserve's event e). With story_follow_quicksave=1 and a partner linked, the follow save starts
// (or a running one takes it): the game is asked for its own autosave at the host's next safe point (HostFollowSaveTick).
void HostOrderEdge(StoryHost& h, double now, const sr::Summary& s, rules::StoryEvent e, bool connected) {
    const sr::Summary prev = h.ord_prev;
    const bool had = h.have_ord;
    h.ord_prev = s;
    h.have_ord = true;
    if (!had) return;   // the first read of this world is its baseline
    const int nb = prev.progress_count < sr::Summary::kMaxProgress ? prev.progress_count : sr::Summary::kMaxProgress;
    const int na = s.progress_count < sr::Summary::kMaxProgress ? s.progress_count : sr::Summary::kMaxProgress;
    const rules::OrderEdge oe = rules::DiffOrders(prev.progress_id, nb, prev.done_crc, s.progress_id, na, s.done_crc);
    if (!rules::AnyOrderEdge(oe)) return;
    const std::uint64_t id = oe.started ? oe.start_id : oe.end_id;
    const sr::Summary& src = oe.started ? s : prev;
    int order_no = 0;
    bool main = false;
    for (int i = 0; i < (oe.started ? na : nb); ++i)
        if (src.progress_id[i] == id) order_no = src.progress_order[i], main = src.progress_main[i];
    char what[96];
    if (id) std::snprintf(what, sizeof(what), "Order %d (%s, id %llu)", order_no, main ? "main" : "sub", static_cast<unsigned long long>(id));
    else std::snprintf(what, sizeof(what), "an order");
    const char* how = rules::OrderEdgeName(oe);
    // GitHub issue #37 (follow_skip_order_start=1): an order start alone never makes the guest load (no follow save, no offer)
    if (g_cfg.follow_skip_order_start && h.road_new.empty() && rules::StorySkipOrderStart(h.trig, e, oe)) {
        Log("[coop] host: %s %s (%d in progress now, episode %d, %d completed): no story follow for an order start alone "
            "(follow_skip_order_start=1: the guest keeps playing; her game gets it with your next follow save from a completion or a fail; a sub or "
            "standard order has no marker or order-list entry in her game until then)",
            what, how, na, s.episode, s.completed_count);
        return;
    }
    if (!h.trig.armed) {
        Log("[coop] host: %s %s (%d in progress now, episode %d, %d completed): %s", what, how, na, s.episode, s.completed_count,
            e == rules::StoryEvent::back ? "the story is back to the partner's: nothing to follow" : "story follow not armed: nothing to follow");
        return;
    }
    const char* trig = e == rules::StoryEvent::armed ? "story follow armed" : e == rules::StoryEvent::coalesced ? "coalesced with the armed story follow"
                                                                                                                 : "story follow armed already";
    if (!g_cfg.story_follow_quicksave) {
        Log("[coop] host: %s %s (%d in progress now, episode %d, %d completed): %s; your game's next save is offered to the partner "
            "(story_follow_quicksave=0: no save is asked for)",
            what, how, na, s.episode, s.completed_count, trig);
    } else if (h.fs_off) {
        Log("[coop] host: %s %s: %s; your game's next save is offered to the partner (the follow save is off this run)", what, how, trig);
    } else if (!connected) {
        Log("[coop] host: %s %s: %s; no partner linked: no save is asked for", what, how, trig);
    } else {
        const bool running = h.fs.pending;
        rules::FollowSaveEdge(h.fs, now);
        if (!running) h.fs_told[0] = 0;
        Log("[coop] host: %s %s (%d in progress now, episode %d, %d completed): %s; %s", what, how, na, s.episode, s.completed_count, trig,
            running ? "the follow save already waiting takes it (coalesced)"
                    : "follow save: the game is asked for its own autosave at your next safe point (story_follow_quicksave=1)");
    }
}

// Round 44 (M10 G80): a newly completed auto-paver at the 1 Hz probe (KeysOf folded it, the trigger saw it: event e). Like an
// order edge: with story_follow_quicksave=1 and a partner linked, the follow save starts (or a running one takes it). The
// guest's only line is the native info line of the follow wait (ORD1's follow-wait flag): no banner.
void HostRoadEdge(StoryHost& h, double now, rules::StoryEvent e, bool connected) {
    if (h.road_new.empty()) return;
    std::vector<std::uint32_t> ids;
    ids.swap(h.road_new);
    std::vector<roadrules::Paver> pv;
    wshare::Roads(&pv);
    for (std::uint32_t id : ids) {
        std::int32_t road = -1;
        std::uint32_t level = 0;
        for (const roadrules::Paver& p : pv)
            if (p.id == id) road = p.road, level = p.level;
        char what[96];
        std::snprintf(what, sizeof(what), "road completed (auto-paver id %u, road %d, level %u)", id, road, level);
        if (!h.trig.armed) {
            Log("[coop] host: %s: %s", what, e == rules::StoryEvent::back ? "the story is back to the partner's: nothing to follow" : "story follow not armed: nothing to follow");
            continue;
        }
        const char* trig = e == rules::StoryEvent::armed ? "story follow armed" : e == rules::StoryEvent::coalesced ? "coalesced with the armed story follow"
                                                                                                                     : "story follow armed already";
        if (!g_cfg.story_follow_quicksave) {
            Log("[coop] host: %s: %s; your game's next save is offered to the partner (story_follow_quicksave=0: no save is asked for)", what, trig);
        } else if (h.fs_off) {
            Log("[coop] host: %s: %s; your game's next save is offered to the partner (the follow save is off this run)", what, trig);
        } else if (!connected) {
            Log("[coop] host: %s: %s; no partner linked: no save is asked for", what, trig);
        } else {
            const bool running = h.fs.pending;
            rules::FollowSaveEdge(h.fs, now);
            if (!running) h.fs_told[0] = 0;
            Log("[coop] host: %s: %s; %s", what, trig,
                running ? "the follow save already waiting takes it (coalesced)"
                        : "follow save: the game is asked for its own autosave at your next safe point (story_follow_quicksave=1)");
        }
        e = rules::StoryEvent::none;   // the next one of this probe joins it
    }
}

// GitHub issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"): the guest's RESYNC after a followed cutscene her
// copy may have diverged in. Armed whatever the story at the end of your own cutscene (kCutResyncQuietMs after it: a RESYNC that
// came while your chain runs waits for its last link), with the follow save (story_follow_quicksave=1, a partner linked): your
// game's own autosave is then offered to her at once and replaces her world. Game thread.
void HostResyncTick(StoryHost& h, double now, bool connected) {
    namespace SR = st::scenerules;
    if (const std::uint32_t rq = g_resync_req.load(); rq != h.resync_seen) {
        h.resync_seen = rq;
        const std::uint32_t cut = g_resync_cut.load();
        const int why = g_resync_reason.load();
        const char* name = SR::ResyncReasonName(static_cast<SR::ResyncReason>(why));
        if (!g_cfg.story_follow_quicksave) {
            Log("[coop] host: story follow: cut resync asked by the guest (her copy of your cut #%u: %s): not honoured: story_follow_quicksave=0 (her "
                "world follows at your next own save)",
                cut, name);
        } else if (h.fs_off) {
            Log("[coop] host: story follow: cut resync asked by the guest (her copy of your cut #%u: %s): not honoured: the follow save is off this run",
                cut, name);
        } else {
            if (h.resync_pending) Log("[coop] host: story follow: cut resync: the guest asks again (cut #%u): coalesced with the one waiting (cut #%u)", cut, h.resync_cut);
            else Log("[coop] host: story follow: cut resync asked by the guest (her copy of your cut #%u: %s): armed at the end of your cutscene", cut, name);
            h.resync_slots = static_cast<std::uint8_t>((h.resync_pending ? h.resync_slots : 0) | g_resync_slots.exchange(0));
            h.resync_pending = true;
            h.resync_cut = cut;
            h.resync_reason = why;
            h.resync_rx_ms = now;
            h.resync_quiet_since = 0;
            h.resync_told_wait = false;
        }
    }
    if (!h.resync_pending) return;
    if (now - h.resync_rx_ms > rules::kFollowSaveMaxMs) {
        h.resync_pending = false;
        Log("[coop] host: story follow: cut resync (cut #%u): your cutscene did not end within %.0f s of her ask: given up (your next own save carries it)",
            h.resync_cut, rules::kFollowSaveMaxMs / 1000.0);
        return;
    }
    const scene::CutSync cs = scene::GetCutSync();
    if (cs.kind != 0) {
        h.resync_quiet_since = 0;
        if (!h.resync_told_wait) {
            h.resync_told_wait = true;
            Log("[coop] host: story follow: cut resync (cut #%u): waits for the end of your cutscene (cut #%u)", h.resync_cut, cs.cut_no);
        }
        return;
    }
    if (h.resync_quiet_since <= 0) h.resync_quiet_since = now;
    if (now - h.resync_quiet_since < rules::kCutResyncQuietMs) return;
    sr::Summary s;
    if (!story::ReadNow(&s) || !s.valid) return;   // the next tick again (the 300 s cap ends it)
    h.resync_pending = false;
    const StoryKeys k = KeysOf(s);
    const std::uint8_t only = h.trig.armed || h.trig.queued ? h.only : 0xFF;  // 0: a save for everybody is under way already
    rules::StorySectionArm(h.trig, now, k.full, rules::SectionArm::cut_resync, k.major);
    h.RealArm();
    if (Star() && only) h.only = static_cast<std::uint8_t>((only == 0xFF ? 0 : only) | h.resync_slots);
    const char* fsw = nullptr;
    if (!connected) fsw = "no partner linked: no save is asked for";
    if (!fsw) {
        const bool running = h.fs.pending;
        rules::FollowSaveEdge(h.fs, now);
        if (!running) h.fs_told[0] = 0;
        fsw = running ? "the follow save already waiting takes it (coalesced)"
                      : "follow save: the game is asked for its own autosave at your next safe point (story_follow_quicksave=1)";
    }
    Log("[coop] host: story follow: cut resync: armed (the guest's copy of your cut #%u: %s; %.1f s after her ask): your game's next save is offered "
        "to her at once (none is forced); %s",
        h.resync_cut, SR::ResyncReasonName(static_cast<SR::ResyncReason>(h.resync_reason)), (now - h.resync_rx_ms) / 1000.0, fsw);
}

void FollowSaveNote(StoryHost& h, const char* text) {
    if (std::strcmp(text, h.fs_told) == 0) return;
    std::snprintf(h.fs_told, sizeof(h.fs_told), "%s", text);
    Log("[coop] host: follow save: %s", text);
}

// Round 39 (M5 G42): the follow save's step each tick while one waits (rules::FollowSaveTick): the safe point (FollowSaveBlock:
// no cutscene, menu, terminal, boss fight, load, ride, drive, ...; the game's own refusal reasons decide the rest, enemy
// territory and combat among them), then the game's own autosave request (saveguard::FollowSave, byte-checked). Game thread.
void HostFollowSaveTick(StoryHost& h, double now, bool connected) {
    if (!h.fs.pending) return;
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    // round 47 (M13 G112): the test stand-in staff roll (section_content 2 1) holds the safe point as the real one does
    const std::uint64_t gs = (gs_ok ? (cur | req) : 0) | content::TestGs();
    std::uint64_t ls = 0;
    std::uint32_t mask = 0;
    const char* lo = game::LoadOrSetup(&ls, &mask);
    const char* block = rules::FollowSaveBlock(gs, gs_ok, lo != nullptr, ride::Carried(), vdrive::LocalDriving(nullptr), tether::OnRope());
    const bool busy = saveguard::Busy();
    const bool posted = h.fs.posted_ms > 0;
    const rules::FollowSaveStep step = rules::FollowSaveTick(h.fs, now, h.trig.armed, connected, busy, block);
    char t[192];
    switch (step) {
        case rules::FollowSaveStep::idle: return;
        case rules::FollowSaveStep::done:
            h.fs_post_note = 0;
            if (h.trig.queued)
                Log("[coop] host: follow save: done after %.1f s: your save %s%d has the new story (%d request(s) of ours, %d refused by the game)",
                    (now - h.fs.edge_ms) / 1000.0, h.trig.q_type == 4 ? "autosave" : h.trig.q_type == 2 ? "quicksave" : "manualsave", h.trig.q_index, h.fs.posts, h.fs.refusals);
            else
                Log("[coop] host: follow save: done after %.1f s: nothing to follow any more (the story is back to the partner's or offered)",
                    (now - h.fs.edge_ms) / 1000.0);
            return;
        case rules::FollowSaveStep::give_up:
            h.fs_post_note = 0;
            Log("[coop] host: follow save: given up after %.0f s (%s; %d request(s), %d refused): your next own save carries the story follow",
                (now - h.fs.edge_ms) / 1000.0, connected ? "no save of the new story within 5 min" : "no partner linked", h.fs.posts, h.fs.refusals);
            return;
        case rules::FollowSaveStep::wait:
            if (posted && h.fs.posted_ms <= 0) {
                h.fs_post_note = 0;
                FollowSaveNote(h, "our request wrote no save of the new story (or the game dropped it): asked again later");
            } else if (!posted && busy) {
                FollowSaveNote(h, "waiting: a save of the game's own runs (it may be the one)");
            } else if (!posted && block) {
                std::snprintf(t, sizeof(t), "waiting for a safe point (%s)", block);
                FollowSaveNote(h, t);
            }
            return;
        case rules::FollowSaveStep::post: break;
    }
    char msg[200] = {};
    const saveguard::FollowSaveResult r = saveguard::FollowSave(msg, sizeof(msg));
    switch (r) {
        case saveguard::FollowSaveResult::posted:
            rules::FollowSavePosted(h.fs, now, true);
            h.fs_told[0] = 0;
            h.fs_post_note = now + 20000;
            Log("[coop] host: follow save: asking the game for its own autosave (request %d, %.1f s after the order change): %s", h.fs.posts,
                (now - h.fs.edge_ms) / 1000.0, msg);
            break;
        case saveguard::FollowSaveResult::busy:
        case saveguard::FollowSaveResult::refused:
            rules::FollowSavePosted(h.fs, now, false);
            Log("[coop] host: follow save: %s (refusal %d): asked again in %.0f s", msg, h.fs.refusals, rules::kFollowSaveRetryMs / 1000.0);
            break;
        case saveguard::FollowSaveResult::off:
        case saveguard::FollowSaveResult::fault:
            h.fs_off = true;
            h.fs = rules::FollowSave{};
            h.fs_post_note = 0;
            Log("[coop] host: follow save OFF for this run: %s; your game's next own save carries the story follow (as with story_follow_quicksave=0)",
                msg);
            break;
    }
}

void LogStoryEvent(rules::StoryEvent e, const sr::Summary& s, const char* when) {
    // Round 39 (G44): an arm by the world progress alone is low priority; a story change joining it makes it a normal one.
    StoryHost& h = g_sh;
    const bool low = rules::StoryLow(h.trig);
    if (low && (e == rules::StoryEvent::armed || e == rules::StoryEvent::coalesced)) {
        char a[200], b[200];
        sr::FormatProgress(h.prog_prev, a, sizeof(a));
        sr::FormatProgress(h.prog, b, sizeof(b));
        if (e == rules::StoryEvent::armed || !h.low_told)
            Log("[coop] host: world progress changed%s (%s -> %s) with done crc unchanged (0x%08X, episode %d, %d completed): low-priority story "
                "follow armed (min gap %d s; none is forced)",
                when, a, b, s.done_crc, s.episode, s.completed_count, g_cfg.story_progress_gap_s);
        else
            Log("[coop] host: world progress changed again%s (%s; %d changes coalesced): still low priority", when, b, h.trig.changes);
        h.low_told = true;
        return;
    }
    if (h.low_told && h.trig.armed && e == rules::StoryEvent::coalesced) {
        h.low_told = false;
        Log("[coop] host: story changed%s while a world-progress follow was armed (episode %d, %d completed, done crc 0x%08X): a normal story "
            "follow now (none is forced)",
            when, s.episode, s.completed_count, s.done_crc);
        return;
    }
    if (e != rules::StoryEvent::none) h.low_told = false;
    if (e == rules::StoryEvent::armed)
        Log("[coop] host: story changed%s (episode %d, %d completed, done crc 0x%08X%s): the game's next save is offered to the partner (none is forced)",
            when, s.episode, s.completed_count, s.done_crc, g_sh.salt ? ", TEST: faked" : "");
    else if (e == rules::StoryEvent::coalesced)
        Log("[coop] host: story changed again%s (%d changes coalesced; episode %d, %d completed): still waiting for the next save", when,
            g_sh.trig.changes, s.episode, s.completed_count);
    else if (e == rules::StoryEvent::back)
        Log("[coop] host: story back to the partner's%s: nothing to follow", when);
}

void HostStoryTick(double now) {
    StoryHost& h = g_sh;
    if (!g_cfg.story_follow) return;
    if (h.ready < 0) {
        const bool reads = saveguard::EnsureReads();
        const bool probe = story::ProbeOk();
        h.ready = reads && probe ? 1 : 0;
        if (h.ready)
            Log("[coop] host: story follow on: after a story change the game's own next save is offered to the partner (none is forced)%s",
                g_cfg.story_follow_quicksave ? "; story_follow_quicksave=1: after an order starts, completes or fails the game is asked for its own "
                                               "autosave at your next safe point"
                                             : "; story_follow_quicksave=0: no save is asked for");
        else
            Log("[coop] host: story follow OFF: %s", !probe ? "the story probe's byte check failed" : "the save watch's byte check failed");
        h.seen = saveguard::FinishedCount();
    }
    if (h.ready != 1) return;
    stx::HostPhase phase = stx::HostPhase::title;
    std::uint32_t world = 0, retry = 0;
    std::uint8_t rearm = 0;
    bool connected = false, partner_world = false, sender_busy = false, mismatch = false;
    const bool star = Star();
    rules::StoryGuestIn guests[rules::kGuestSlots];
    bool any = false;  // a guest is linked
    {
        Lock l;
        phase = g_host_phase;
        world = g_world_counter;
        retry = g_retry_counter;
        rearm = g_story_rearm;
        g_story_rearm = 0;
        connected = g_ui.connected;
        partner_world = g_ui.have_gstate && g_ui.gstate.phase == stx::GuestPhase::world;
        sender_busy = g_ui.sender_phase == stx::Sender::Phase::offered || g_ui.sender_phase == stx::Sender::Phase::streaming ||
                      g_ui.sender_phase == stx::Sender::Phase::ended;
        mismatch = g_ui.guest_version_mismatch;
        any = connected;
        for (unsigned k = 0; star && k < link::Slots(); ++k) {
            const SlotUi& u = g_slot_ui[k];
            guests[k] = {u.connected, u.have_gstate, u.mismatch, u.busy, u.phase, u.late_ms};
            any = any || u.connected;
        }
    }
    if (world != h.world) {   // a real host load: the partner gets that world anyway; the baseline is taken again in it
        if (h.trig.armed || h.trig.queued) Log("[coop] host: story follow: a new world (#%u): the pending story follow is dropped", world);
        h.world = world;
        const double last = h.trig.last_offer_ms;
        h.trig = rules::StoryTrigger{};
        h.trig.last_offer_ms = last;
        h.was_busy = false;
        h.RealArm();
        h.seen = saveguard::FinishedCount();
        h.section_seen = scene::GetSectionEvents().edges;  // the new world's own section is its load's (the M1 offer)
        h.have_ord = false;   // round 39 (G42): the new world's orders are its baseline; a waiting follow save goes with the trigger
        if (h.fs.pending) Log("[coop] host: follow save: a new world (#%u): dropped", world);
        h.fs = rules::FollowSave{};
        h.fs_post_note = 0;
        h.have_prog = false;   // round 39 (G44): the new world's progress is its baseline
        h.roads.Reset();       // round 44 (M10 G80): the new world's roads are their baseline
        h.road_new.clear();
        h.road_unread_told = false;
        h.low_told = false;
        if (h.resync_pending) Log("[coop] host: story follow: cut resync: a new world (#%u): dropped (the partner gets that world anyway)", world);
        h.resync_pending = false;   // GitHub issue #2 r5 stage 3
    }
    if (phase != stx::HostPhase::world) return;   // the state stays (a cutscene's player swap is no new world)
    // Round 38 (G34): back in the world after your Retry (its checkpoint has no file: the partner got your newest autosave): the
    // game's next save is armed whatever the story (no 20 s gap), so the mission state of your retry reaches her at that save.
    if (retry && retry == world && h.repat_done != retry) {   // (not in the world-change block: the hook sets retry after the world)
        sr::Summary s;
        if (story::ReadNow(&s) && s.valid) {
            const StoryKeys k = KeysOf(s);
            rules::StorySectionArm(h.trig, now, k.full, rules::SectionArm::repatriation, k.major);
            h.RealArm();
            h.note_until = now + 15000;
            Log("[coop] host: story follow: repatriation (load #%u): back in the world after your Retry: the game's next save is offered to the "
                "partner at once (none is forced; it brings her the mission state of your retry)",
                retry);
            h.repat_done = retry;
        }
    }
    // Round 32 E (design section 7): a linear section's start, end or move arms story follow at once, whatever the story: the
    // game's next save there is offered without the 20 s spacing (scene_sync.cpp's area tracker; none is forced).
    if (const scene::SectionEvents se = scene::GetSectionEvents(); se.edges != h.section_seen) {
        sr::Summary s;
        if (story::ReadNow(&s) && s.valid) {
            h.section_seen = se.edges;
            const rules::SectionArm kind = static_cast<rules::SectionArm>(se.edge);
            const char* name = rules::SectionArmName(kind);
            const std::uint16_t at = kind == rules::SectionArm::end ? se.to : se.section;  // entering: the target, not the old area
            const int area = at == 0xFFFF ? -1 : static_cast<int>(at);
            const char* where = kind == rules::SectionArm::end ? "the open world" : scene::SectionLabel(se.section);
            if (se.cancelled) {   // review fix: an announced entry that did not come is no load, and its start arm goes
                const bool dropped = rules::StorySectionCancel(h.trig, KeysOf(s).full);
                Log("[coop] host: story follow: section entry cancelled (%s, area %d): %s", scene::SectionLabel(se.section), area,
                    dropped ? (h.trig.armed ? "its start arm dropped (the story itself still differs: armed as a story change)"
                                            : "its start arm dropped: nothing to follow")
                            : "nothing was armed");
            } else if (!se.story) {
                Log("[coop] host: story follow: %s (%s, area %d) not followed: reached by a load (its own offer carries it)", name, where, area);
            } else {
                const StoryKeys k = KeysOf(s);
                rules::StorySectionArm(h.trig, now, k.full, kind, k.major);
                h.RealArm();
                if (kind != rules::SectionArm::end && st::scenerules::NoSaveArea(area))
                    Log("[coop] host: story follow: %s (%s, area %d): the game never saves there: the guest follows by the same area change; the game's "
                        "next save out of it is offered at once (none is forced)",
                        name, where, area);
                else  // round 33 S2: the guest follows every section by the same area change; the save brings the mission state
                    Log("[coop] host: story follow: %s (%s, area %d): the game's next save %s is offered at once (none is forced); the guest "
                        "follows by the same area change",
                        name, where, area, kind == rules::SectionArm::end ? "out of it" : "there");
            }
        }
    }
    // Round 47 (M13 G112, docs/coop-session.md "The post-game return"): section_content saw your staff roll end and then the
    // first clean moment out of the private room: your story follow is armed whatever the story (the partner lands in your
    // post-game world at that save) and, with story_follow_quicksave=1 and a partner linked, your game is asked for its own save.
    if (const std::uint32_t pg = g_postgame_req.load(); pg != h.postgame_seen) {
        h.postgame_seen = pg;
        const double after = g_postgame_after.load();
        sr::Summary s;
        if (!story::ReadNow(&s) || !s.valid) {
            Log("[coop] host: story follow: post-game return (%.1f s after the staff roll): your story was not read: nothing armed "
                "(your next own save carries it)",
                after);
        } else {
            const StoryKeys k = KeysOf(s);
            rules::StorySectionArm(h.trig, now, k.full, rules::SectionArm::postgame, k.major);
            h.RealArm();
            const char* fsw = nullptr;
            if (!g_cfg.story_follow_quicksave) fsw = "story_follow_quicksave=0: no save is asked for";
            else if (h.fs_off) fsw = "the follow save is off this run";
            else if (!any) fsw = "no partner linked: no save is asked for";
            if (!fsw) {
                const bool running = h.fs.pending;
                rules::FollowSaveEdge(h.fs, now);
                if (!running) h.fs_told[0] = 0;
                fsw = running ? "the follow save already waiting takes it (coalesced)"
                             : "follow save: the game is asked for its own autosave at your next safe point (story_follow_quicksave=1)";
            }
            Log("[coop] host: story follow: post-game return (%.1f s after the staff roll; episode %d, %d completed): armed whatever the "
                "story: your game's next save is offered at once; %s",
                after, s.episode, s.completed_count, fsw);
        }
    }
    HostResyncTick(h, now, any);   // GitHub issue #2 r5 stage 3
    if (rearm) {
        std::uint8_t again = 0;
        int most = 0;
        for (unsigned k = 0; k < link::kMaxGuests; ++k) {
            if (!(rearm >> k & 1u)) continue;
            if (h.rearms[k] < 2) again = static_cast<std::uint8_t>(again | (1u << k));
            if (h.rearms[k] > most) most = h.rearms[k];
        }
        sr::Summary s;
        if (again && story::ReadNow(&s) && s.valid) {
            for (unsigned k = 0; k < link::kMaxGuests; ++k)
                if (again >> k & 1u) ++h.rearms[k];
            // more than two players: for these guests only, unless a change for everybody waits already
            const bool idle = !h.trig.armed && !h.trig.queued;
            if (star && (idle || h.only)) h.only = static_cast<std::uint8_t>((idle ? 0 : h.only) | again);
            const StoryKeys k = KeysOf(s);
            rules::StoryRearm(h.trig, now, k.full, k.major);
            Log("[coop] host: the partner's story differs after the story-follow load: armed again (%d of 2): the next save is offered%s", most + 1,
                h.only ? " to that guest" : "");
        } else {
            Log("[coop] host: the partner's story still differs after %d story follows: it waits for the next story change", most);
        }
    }
    const bool busy = saveguard::Busy();
    if (busy && !h.was_busy) {
        h.save_ft = Ft(NowFileTime()) - 20000000ull;
        sr::Summary s;
        if (story::ReadNow(&s) && s.valid) {
            const StoryKeys k = KeysOf(s);
            const rules::StoryEvent e = rules::StorySaveStarted(h.trig, now, k.full, k.major);
            if (e == rules::StoryEvent::armed) h.RealArm();
            else if (e == rules::StoryEvent::coalesced) h.only = 0;
            LogStoryEvent(e, s, " at a save's start");
            if (h.trig.snap) h.snap = s;
        }
    }
    h.was_busy = busy;
    int type = -1, index = -1;
    bool ok = false;
    if (saveguard::TakeFinished(&h.seen, &type, &index, &ok)) {
        const bool armed = h.trig.armed, snap = h.trig.snap;
        // A save to a new slot (the menu's new save, the sandbox's story_save) leaves the save system's slot index at -1:
        // the slot is the one of that type written since the save started (run 20261128-145355).
        if (index < 0 && ok && (type == 1 || type == 4 || (type == 2 && g_cfg.story_follow_quick_s > 0)) && armed && h.save_ft) {
            const char* prefix = type == 4 ? "autosave" : type == 2 ? "quicksave" : "manualsave";
            const std::size_t pn = std::strlen(prefix);
            std::string best;
            std::uint64_t bt = 0;
            for (const SlotInfo& si : ListSlots(HostAccountDir(nullptr), type == 4))
                if (si.time >= h.save_ft && si.time > bt && si.name.compare(0, pn, prefix) == 0) best = si.name, bt = si.time;
            if (!best.empty()) {
                index = std::atoi(best.c_str() + pn);
                Log("[coop] host: story follow: the save system gave no slot index (type %d): %s was written since that save started", type, best.c_str());
            }
        }
        if (rules::StorySaveFinished(h.trig, ok, type, index)) {
            h.queued = h.snap;
            h.queued_ms = link::NowMsPrecise();
            h.held_since = 0;
            h.told_wait = false;
            h.low_told = false;
            char lowb[96] = {};
            if (h.trig.q_low)   // round 39 (G44)
                std::snprintf(lowb, sizeof(lowb), " (low priority: the world progress only; offered at most every %d s)", g_cfg.story_progress_gap_s);
            Log("[coop] host: story follow: your save %s%d has the new story (episode %d, %d completed): it is offered to the partner%s",
                type == 4 ? "autosave" : "manualsave", index, h.queued.episode, h.queued.completed_count, lowb);
        } else if (armed && type == 2 && h.trig.quick && h.trig.quick_index == index) {
            h.quick = h.snap;
            Log("[coop] host: story follow: your game's quick save quicksave%d has the new story: it is offered if no other save of it comes within %d s "
                "outside a cutscene (story_follow_quick_s)",
                index, g_cfg.story_follow_quick_s);
        } else if (armed) {
            Log("[coop] host: story follow: the save that finished (type %d, index %d, %s) is not the new story's%s: waiting for the next one", type, index,
                ok ? "ok" : "NOT ok", snap ? " (the story moved while it was written)" : " (it started before the change)");
        }
    }
    if (rules::StoryQuickDue(h.trig, now, g_cfg.story_follow_quick_s * 1000.0, busy || scene::GetCutSync().kind != 0)) {  // r25
        h.queued = h.quick;
        h.queued_ms = link::NowMsPrecise();
        h.held_since = 0;
        h.told_wait = false;
        h.low_told = false;
        Log("[coop] host: story follow: no other save of the new story came: your quick save quicksave%d (episode %d, %d completed) is offered to the partner",
            h.trig.q_index, h.queued.episode, h.queued.completed_count);
    }
    if (now >= h.next_probe_ms) {
        h.next_probe_ms = now + 1000;
        sr::Summary s;
        if (story::ReadNow(&s) && s.valid) {
            h.last = s;
            ngt::HostStoryCrc(s.done_crc);   // GitHub issue #3: FIRST_SAVE carries it (the guest's adoption check)
            const StoryKeys k = KeysOf(s);
            const rules::StoryEvent e = rules::StoryObserve(h.trig, now, k.full, k.major);
            if (e == rules::StoryEvent::armed) h.RealArm();
            else if (e == rules::StoryEvent::coalesced) h.only = 0;
            LogStoryEvent(e, s, "");
            HostOrderEdge(h, now, s, e, any);
            HostRoadEdge(h, now, e, any);   // round 44 (M10 G80)
        }
    }
    HostFollowSaveTick(h, now, any);
    if (!rules::StoryLow(h.trig) && rules::StoryNoSave(h.trig, now)) {   // round 39 (G44): not for the world progress alone
        Log("[coop] host: story follow: the story changed %.0f s ago and no save of it was written since: your partner follows at your next save "
            "(none is forced)",
            (now - h.trig.armed_ms) / 1000.0);
        h.note_until = now + 15000;
    }
    bool can = connected && partner_world && !sender_busy && !mismatch;
    std::uint8_t to = 0xFF, skip = 0;
    bool waits_busy = sender_busy;
    if (star && h.trig.queued) {
        const rules::StoryTargets t = rules::StoryTargetsOf(guests, h.queued_ms, h.only);
        if (t.NobodyNeedsIt()) {
            Log("[coop] host: story follow: every guest joined with this save or a newer one: nothing to offer");
            h.trig.queued = false;
            h.only = 0;
        }
        // One offer for all: a guest who loads something is waited for, but not for ever.
        waits_busy = t.wait != 0;
        if (!t.to || !t.wait) h.held_since = 0;
        else if (h.held_since <= 0) h.held_since = now;
        can = t.to && (!t.wait || now - h.held_since >= rules::kStoryBusyWaitMs);
        to = static_cast<std::uint8_t>(t.to | t.wait);
        skip = t.has;
    }
    // Round 38 (G31, docs/coop-session.md "The guest down in the open world"): the partner is down in the open world and asks
    // for your newest save (her SCN1 DOWN): a story save of yours already queued answers it; else your newest save of this world
    // is offered as a story follow (even when she has it: its load is her way back; your world stays), loaded in her Seam and
    // followed by her teleport to you. It waits while it cannot be offered (logged once per ask).
    if (const std::uint32_t ask = scene::GuestDownAsk(); ask) {
        if (!connected || !partner_world || mismatch) {
            if (h.down_told != ask) {
                h.down_told = ask;
                Log("[coop] host: the partner is down and asks for your newest save (ask #%u): it waits (%s)", ask,
                    !connected ? "not linked" : mismatch ? "game versions differ" : "the partner is not in the world");
            }
        } else if (sender_busy) {   // a save of yours is on its way to her: its load is her way back (no second offer after it)
            scene::GuestDownAskTaken(ask);
            Log("[coop] host: the partner is down and asks for your newest save (ask #%u): the save on its way to her answers it", ask);
        } else if (h.trig.queued) {
            scene::GuestDownAskTaken(ask);
            Log("[coop] host: the partner is down and asks for your newest save (ask #%u): your story save waiting to be offered answers it", ask);
        } else {
            scene::GuestDownAskTaken(ask);
            HostEvent ev;
            ev.type = 4;
            ev.index = -1;
            ev.newest = true;
            ev.down = true;
            ev.to = 1;   // the first guest's own down ask (more than two players: never the second guest's)
            ev.reason = stx::Reason::story_follow;
            ev.t = now;
            const sr::Summary& q = h.last;
            ev.story.episode = q.valid && q.episode >= 0 && q.episode <= 15 ? static_cast<std::uint8_t>(q.episode) : 0xFF;
            ev.story.main_done = static_cast<std::uint16_t>(q.main_done < 0 ? 0 : q.main_done > 0xFFFF ? 0xFFFF : q.main_done);
            ev.story.sub_done = static_cast<std::uint16_t>(q.sub_done < 0 ? 0 : q.sub_done > 0xFFFF ? 0xFFFF : q.sub_done);
            ev.story.done_crc = q.done_crc;
            {
                Lock l;
                ev.load_counter = ++g_load_counter;   // the offer counter only: the host's world stays
                ev.story.world_counter = g_world_counter;
                g_events.push_back(ev);
            }
            h.last_offer = ev.load_counter;
            Log("[coop] host: the partner is down (ask #%u): offering your newest save as a story follow (load #%u, world #%u): she loads it and "
                "comes to you",
                ask, ev.load_counter, ev.story.world_counter);
            return;
        }
    }
    if (h.trig.queued && !can && !h.told_wait) {
        h.told_wait = true;
        Log("[coop] host: story follow: the save waits (%s)", !any ? "not linked"
                                                             : mismatch && !star ? "game versions differ"
                                                             : waits_busy ? (star ? "a guest loads or receives something" : "a transfer runs")
                                                                          : "the partner is not in the world");
    }
    const bool low = h.trig.q_low;   // round 39 (G44): StoryDue clears it
    if (!rules::StoryDue(h.trig, now, can, g_cfg.story_progress_gap_s * 1000.0)) return;
    HostEvent ev;
    ev.type = h.trig.q_type;
    ev.index = h.trig.q_index;
    std::snprintf(ev.slot, sizeof(ev.slot), "%s%d", ev.type == 4 ? "autosave" : ev.type == 2 ? "quicksave" : "manualsave", ev.index);
    ev.reason = stx::Reason::story_follow;
    ev.to = to;
    ev.skip = skip;
    if (!h.trig.armed) h.only = 0;  // spent (a change that armed again meanwhile keeps its own)
    ev.t = now;
    const sr::Summary& q = h.queued;
    ev.story.episode = q.episode >= 0 && q.episode <= 15 ? static_cast<std::uint8_t>(q.episode) : 0xFF;
    ev.story.main_done = static_cast<std::uint16_t>(q.main_done < 0 ? 0 : q.main_done > 0xFFFF ? 0xFFFF : q.main_done);
    ev.story.sub_done = static_cast<std::uint16_t>(q.sub_done < 0 ? 0 : q.sub_done > 0xFFFF ? 0xFFFF : q.sub_done);
    ev.story.done_crc = q.done_crc;   // the real story (a test's fake change is the trigger's only)
    {
        Lock l;
        ev.load_counter = ++g_load_counter;   // the offer counter only: the host's world stays
        ev.story.world_counter = g_world_counter;
        g_events.push_back(ev);
    }
    h.last_offer = ev.load_counter;
    const char* sec = low ? "world progress, low priority" : rules::SectionArmName(h.trig.q_section);
    Log("[coop] host: story follow offer (%s%s%s): load #%u, world #%u, episode %d, %d completed", ev.slot, sec[0] ? ", " : "", sec, ev.load_counter,
        ev.story.world_counter, q.episode, q.completed_count);
    h.trig.q_section = rules::SectionArm::none;
}

// ---------------------------------------------------------------- Round 40: the notices as native info-log lines
// docs/coop-session.md "Notices as native info-log lines". Each channel (notice_rules.hpp) is one source of situations: the
// session's (the guest's / the host's notices, the session off), the partner's scene (cutscene, section, moment, down, faint,
// regroup) and, with host_save=0, the partner's scene and the story-differs note (NoticeTick). A new situation posts its stable
// text once (nativeui::Post: the game's info log, game thread); the end text of one that had one when the channel goes quiet.
// Every start is logged "[notice] <channel> started: ..." whether it reached the info log or not.
nr::Channel g_nc_session, g_nc_scene, g_nc_story;
nr::HoldAccept g_tp_hold;  // the late-join offer held (F / the pad's X)

void NoticeStep(nr::Channel& c, const char* name, const char* text, const char* end, double now) {
    char scratch[nr::kTextCap];
    const nr::StepOut o = nr::Step(c, text, end, now, scratch);
    if (o.act == nr::Act::none) return;
    if (o.act == nr::Act::start_quiet) {
        Log("[notice] %s: \"%s\" again within %.0f s: not posted again", name, text, nr::kRepostMs / 1000.0);
        return;
    }
    const bool ok = nativeui::Post(o.post);
    Log("[notice] %s %s: \"%s\"%s", name, o.act == nr::Act::end ? "ended" : "started", o.post,
        ok ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

void NoticeEvents(double now, const char* ev, const char* ev_end, const char* scene_ev, const char* scene_end) {
    NoticeStep(g_nc_session, "session", ev, ev_end, now);
    NoticeStep(g_nc_scene, "scene", scene_ev, scene_end, now);
}

// F or the pad's X down (the regroup offer's keys, scene_sync.cpp): the pad not in the Local test's host window (keyboard only).
bool OfferKeyDown(const char** how) {
    if (overlay::input::GetLocalMode() != overlay::input::LocalMode::host) {
        int idx = -1;
        if (overlay::input::RidePadButtons(500, &idx) & 0x4000u) {  // XINPUT_GAMEPAD_X
            if (how) *how = "the pad's X";
            return true;
        }
    }
    if (overlay::input::RideKeyDown()) {
        if (how) *how = "key F";
        return true;
    }
    return false;
}

void BuildView(double now, bool at_title, bool in_world) {
    overlay::CoopView v;
    v.active = true;
    Ui ui;
    {
        Lock l;
        ui = g_ui;
    }
    const char* host = ui.peer_name[0] ? ui.peer_name : "the host";
    const char* Host = ui.peer_name[0] ? ui.peer_name : "The host";  // at the start of a sentence
    const char* partner = ui.peer_name[0] ? ui.peer_name : "your partner";
    const char* Partner = ui.peer_name[0] ? ui.peer_name : "Your partner";
    const link::Info li = link::GetInfo();
    // Round 40 (native UI): each notice below is also a situation for the game's info log (NoticeEvents): its stable text
    // (no live counters) and, where useful, what to post when it ends. The banner itself is the developer view (overlay_banners=1).
    char ev[nr::kTextCap] = {}, ev_end[nr::kTextCap] = {};
    if (!g_off[0] && g_role == 2) {
        TickState& t = g_ts;
        const bool loading = t.load != TickState::Load::idle;
        // The game's own title menu carries the state (title_wait.cpp): NEW GAME's label, everything but EXIT GAME hidden.
        // Then there is no full-screen panel and no input block at all: the guest sees the game's own screens (the boot
        // logos, or nothing but black and the game's spinner while they are skipped), then its own title with the label;
        // the gate (Guarding) holds every start without the overlay. The panel is only the fallback when the native title
        // is off (its byte checks, or the hidden tests' Command 8 3 / coop_test_title_off).
        const bool native_title = title_wait::Installed() && !t.title_test_off;
        // Run-time fallback of the native title: the page is up but the label never got into it (a fault in the data
        // source write, the NEW GAME key not found, another data source), or no title page at all after 45 s. The panel
        // explains the wait again (no input block: the game's own screen stays usable); hidden as soon as the label shows.
        const char* native_fail = nullptr;
        if (native_title && at_title && !t.title_accepted) {
            if (t.label_missing_since && now - t.label_missing_since > kNativeFallbackMs)
                native_fail = title_wait::Faults() ? "its label write faulted" : "the label is not in the menu";
            else if (!title_wait::PageSeen() && t.first_tick_ms && now - t.first_tick_ms > kNoTitlePageMs)
                native_fail = "no title page yet";
        }
        if ((native_fail != nullptr) != t.native_fallback) {
            t.native_fallback = native_fail != nullptr;
            Log("[title] %s%s", t.native_fallback ? "the game's own title does not show the session: the waiting panel is back (no input block): "
                                                  : "the game's own title shows the session again: the waiting panel is hidden",
                native_fail ? native_fail : "");
        }
        v.block_input = at_title && !t.title_accepted && !t.lift_block && !native_title;
        v.waiting = at_title && !t.title_accepted && !t.hide_panel && (!native_title || native_fail);
        {
            rules::TitleLabelIn tl;
            tl.host = rules::SafeHostName(ui.peer_name);
            tl.connected = ui.connected;
            tl.ever_connected = ui.ever_connected;
            tl.version_mismatch = ui.version_mismatch;
            tl.reject = netstats::RejectTitle(li.reject);
            bool pending = false;   // received and written, our load call not started yet: "Loading" already
            {
                Lock l;
                pending = g_pending.ready;
            }
            tl.loading = loading || t.title_accepted || pending;
            tl.receiving = ui.receiving;
            tl.have = ui.have;
            tl.size = ui.size;
            tl.no_reply = ui.connected && !ui.have_host_state && now - ui.connected_since > kNoReplyMs;
            tl.have_host_state = ui.have_host_state;
            tl.host_phase = ui.host_state.phase;
            tl.new_game_pending = ui.have_host_state && ui.host_state.new_game_pending;
            tl.ngt_invited = ngt::GuestInvite() != 0;   // GitHub issue #3
            tl.ngt_autostarting = ngt::GuestAutoStarting();   // GitHub issue #5
            ngt::GuestHostStep(&tl.ngt_host_step, &tl.ngt_host_diff);
            // Kept through our own title load until the world is there: the title page fades out under it (never a flash
            // of the game's own items).
            // (A version mismatch: the label says "Game versions differ: update both games"; both builds are in the log.)
            const char* visit_label = visit::TitleLabel();  // friendly visits: "Looking for someone to visit..." and so on
            title_wait::Set((at_title || (t.title_accepted && !in_world)) && !t.title_test_off, visit_label ? visit_label : rules::TitleLabel(tl).c_str());
        }
        std::snprintf(v.title, sizeof(v.title), "Waiting for %s to start the game", host);
        if (!ui.connected) std::snprintf(v.lines[0], sizeof(v.lines[0]), "Link: %s", ui.ever_connected ? "reconnecting..." : "connecting...");
        else std::snprintf(v.lines[0], sizeof(v.lines[0]), "Link: connected (%u ms)", li.rtt_ms);
        if (ui.version_mismatch) {
            std::snprintf(v.lines[1], sizeof(v.lines[1]), "Game versions differ: %s vs %s. Update both games.", ui.host_build, g_version.build);
        } else if (ui.have_host_state) {
            const stx::State& s = ui.host_state;
            if (s.new_game_pending) std::snprintf(v.lines[1], sizeof(v.lines[1]), "%s started a new game. You join at their first save.", Host);
            else if (s.phase == stx::HostPhase::title) std::snprintf(v.lines[1], sizeof(v.lines[1]), "%s is at the title screen.", Host);
            else if (s.phase == stx::HostPhase::loading)
                std::snprintf(v.lines[1], sizeof(v.lines[1]), "%s is loading %s.", Host, ui.offer_slot[0] ? ui.offer_slot : "a save");
            else std::snprintf(v.lines[1], sizeof(v.lines[1]), "%s is in the game.", Host);
        } else if (ui.connected && now - ui.connected_since > kNoReplyMs) {
            std::snprintf(v.lines[1], sizeof(v.lines[1]), "No word from %s's save session: is 'Host holds the save' on for the host?", host);
        }
        if (ui.receiving && ui.size) {
            v.progress = static_cast<float>(ui.have) / static_cast<float>(ui.size);
            std::snprintf(v.progress_text, sizeof(v.progress_text), "Receiving %s's save: %.1f / %.1f MB", host, ui.have / 1048576.0, ui.size / 1048576.0);
        } else if (loading) {
            v.progress = 1.0f;
            std::snprintf(v.progress_text, sizeof(v.progress_text), "Loading %s's save...", host);
        }
        std::snprintf(v.lines[2], sizeof(v.lines[2]), "You play a copy of %s's world. Your own saves are not used.", host);
        if (g_title_off[0]) std::snprintf(v.lines[3], sizeof(v.lines[3]), "(The game's own title menu is not used: %s)", g_title_off);
        else if (native_fail) std::snprintf(v.lines[3], sizeof(v.lines[3]), "(The game's own title menu does not show the session: %s)", native_fail);
        v.leave = true;
        // In the world: notices.
        if (in_world || !at_title) {
            if (ui.version_mismatch) {
                std::snprintf(v.banner, sizeof(v.banner), "Game versions differ: %s vs %s. Update both games.", ui.host_build, g_version.build);
                v.banner_warn = true;
                nr::VersionText(ui.host_build, g_version.build, ev, sizeof(ev));
            } else if (t.lost_since) {
                const double left = (kLinkLossMs - (now - t.lost_since)) / 1000.0;
                std::snprintf(v.banner, sizeof(v.banner), "Connection to %s lost. Reconnecting... (back to the waiting screen in %.0f s)", host,
                              left > 0 ? left : 0.0);
                v.banner_warn = true;
                nr::GuestEventText(nr::GuestEv::link_lost, ui.peer_name, 0, ev, sizeof(ev));
                nr::LinkBackText(ui.peer_name, ev_end, sizeof(ev_end));
            } else if (ui.have_host_state && ui.host_state.phase == stx::HostPhase::title && in_world) {
                std::snprintf(v.banner, sizeof(v.banner), "%s is at the title screen.", Host);
                v.banner_warn = true;
                nr::GuestEventText(nr::GuestEv::host_title, ui.peer_name, 0, ev, sizeof(ev));
            } else if (const storyrules::LockNote ln = storylock::CurrentNote(); ln != storyrules::LockNote::none) {
                // round 39 (G41): her delivery / main order start refused, or her terminal while deliveries are locked (8 s)
                storyrules::LockBanner(ln, host, v.banner, sizeof(v.banner));
                std::snprintf(ev, sizeof(ev), "%s", v.banner);  // stable already
                static unsigned s_lock_shown = 0;  // the refusal / terminal count it was logged for
                const unsigned key = storylock::RefusedCount() * 2u + (ln == storyrules::LockNote::terminal ? 1u : 0u);
                if (key != s_lock_shown) {
                    s_lock_shown = key;
                    Log("[coop] guest: lock banner \"%s\" (8 s)", v.banner);
                }
            } else if (int hold_order = 0; missionwatch::CurrentNote(&hold_order)) {
                // round 39 (G45): a step of an order the host leads refused in her game (mission_hold=1; 8 s)
                missionrules::HoldBanner(host, hold_order, v.banner, sizeof(v.banner));
                std::snprintf(ev, sizeof(ev), "%s", v.banner);  // stable already
                static unsigned s_hold_shown = 0;  // the refusal count it was logged for
                if (missionwatch::RefusedCount() != s_hold_shown) {
                    s_hold_shown = missionwatch::RefusedCount();
                    Log("[coop] guest: mission hold banner \"%s\" (8 s)", v.banner);
                }
            } else if (int timer_order = 0; ordertimers::CurrentNote(&timer_order)) {
                // round 39 (G46): her copy of a timed order's timer waits for the host's (timer_hold=1); round 40: no banner
                // (not even the developer view): the hold is logged (order_timers.cpp) and is at most one info-log line
                orderrules::TimerHoldNotice(Host, timer_order, ev, sizeof(ev));
            } else if (unsigned cargo_note = 0; cargostrip::CurrentNote(Host, ev, sizeof(ev), &cargo_note)) {
                // round 40 (M6 G50): her copy of the host's order cargo stripped / locked after a load (8 s); no banner (not even
                // the developer view): one line in her game's own info log
                static unsigned s_cargo_shown = 0;  // the pass it was logged for
                if (cargo_note != s_cargo_shown) {
                    s_cargo_shown = cargo_note;
                    Log("[coop] guest: order cargo note \"%s\" (her info log)", ev);
                }
            } else if (g_sg.waiting && t.load == TickState::Load::idle && g_sg.count_since > 0) {
                // round 39 (G43): the cap's countdown (a warning: it goes over a cutscene banner of the host's)
                std::snprintf(v.banner, sizeof(v.banner), "%s", rules::StoryCountdownBanner(host, rules::StoryCountdownLeft(now, g_sg.count_since)).c_str());
                v.banner_warn = true;
                nr::GuestEventText(nr::GuestEv::story_countdown, ui.peer_name, static_cast<int>(rules::kStoryCapCountdownMs / 1000.0), ev, sizeof(ev));
            } else if (g_sg.waiting && t.load == TickState::Load::idle) {
                if (g_sg.reason[0]) std::snprintf(v.banner, sizeof(v.banner), "Syncing story with %s: once you are clear (%s)", host, g_sg.reason);
                else std::snprintf(v.banner, sizeof(v.banner), "Syncing story with %s...", host);
                nr::GuestEventText(nr::GuestEv::story_wait, ui.peer_name, 0, ev, sizeof(ev));  // the reason is in the log
            } else if (loading && t.job.offer.reason == stx::Reason::story_follow) {
                std::snprintf(v.banner, sizeof(v.banner), "Syncing story with %s: loading their save", host);
                nr::GuestEventText(nr::GuestEv::story_wait, ui.peer_name, 0, ev, sizeof(ev));  // the same situation: no second line
            } else if (orders::HostFollowWait(now) && t.load == TickState::Load::idle && !ui.receiving) {
                // round 39 (G42): the host's orders changed and his story follow waits for his save (ORD1 kFlagFollowWait)
                std::snprintf(v.banner, sizeof(v.banner), "%s", rules::FollowWaitBanner(host).c_str());
                nr::GuestEventText(nr::GuestEv::follow_wait, ui.peer_name, 0, ev, sizeof(ev));
            } else if ((ui.receiving && ui.offer_reason == stx::Reason::retry) || (loading && t.job.offer.reason == stx::Reason::retry) ||
                       (g_sg.tp_at && g_sg.tp_repat)) {
                // Round 38 (G34): the host's Retry (repatriation): his newest autosave, then the teleport to him.
                std::snprintf(v.banner, sizeof(v.banner), "%s retried from a checkpoint: you rejoin them (repatriation)", Host);
                nr::GuestEventText(nr::GuestEv::retry, ui.peer_name, 0, ev, sizeof(ev));
            } else if (ui.receiving && ui.size) {
                std::snprintf(v.banner, sizeof(v.banner), "%s loaded another save: receiving it (%.0f%%)", Host, 100.0 * ui.have / ui.size);
                nr::GuestEventText(nr::GuestEv::other_save, ui.peer_name, 0, ev, sizeof(ev));
            } else if (t.tp_offer_until > now && scene::GetCutSync().kind == 0) {  // round 33: never over a cutscene (a followed one)
                // round 40: hold F / the pad's X accepts it (LateJoinHold), the F9 menu's button too
                std::snprintf(v.banner, sizeof(v.banner), "You joined while %s was playing. Teleport to them: hold F / pad X, or F9 menu > Teleport to host (once)", host);
                v.teleport_offer = true;
                nr::GuestEventText(nr::GuestEv::late_join, ui.peer_name, 0, ev, sizeof(ev));
            }
        }
        std::snprintf(v.status, sizeof(v.status), "guest; %s; host %s; loaded #%u", ui.connected ? "linked" : "not linked",
                      !ui.have_host_state                                 ? "?"
                      : ui.host_state.phase == stx::HostPhase::title     ? "at the title"
                      : ui.host_state.phase == stx::HostPhase::loading   ? "loading"
                                                                         : "in the game",
                      t.loaded_counter);
    } else if (!g_off[0]) {
        title_wait::Set(false, "");
        // Host notices.
        bool new_game = false;
        stx::HostPhase host_phase = stx::HostPhase::title;
        std::uint32_t counter = 0;
        {
            Lock l;
            new_game = g_new_game;
            host_phase = g_host_phase;
            counter = g_load_counter;
        }
        if (ui.connected) {
            if (ui.guest_version_mismatch) {
                std::snprintf(v.banner, sizeof(v.banner), "Game versions differ: %s vs %s. Update both games.", g_version.build, ui.guest_build);
                v.banner_warn = true;
                nr::VersionText(g_version.build, ui.guest_build, ev, sizeof(ev));
            } else if (ui.offer_problem[0]) {
                std::snprintf(v.banner, sizeof(v.banner), "Your save could not be sent to %s: %s", partner, ui.offer_problem);
                v.banner_warn = true;
                nr::HostEventText(nr::HostEv::send_failed, ui.peer_name, ui.offer_problem, ev, sizeof(ev));
            } else if (ui.sender_phase == stx::Sender::Phase::streaming && ui.offer_size) {
                std::snprintf(v.banner, sizeof(v.banner), "Sending your save to %s: %.0f%%", partner, 100.0 * ui.sent / ui.offer_size);
                nr::HostEventText(nr::HostEv::joining, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (ui.sender_phase == stx::Sender::Phase::offered || ui.sender_phase == stx::Sender::Phase::ended) {
                std::snprintf(v.banner, sizeof(v.banner), "Partner joining: sending your save");
                nr::HostEventText(nr::HostEv::joining, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (ui.have_gstate && ui.gstate.phase == stx::GuestPhase::loading) {
                std::snprintf(v.banner, sizeof(v.banner), "Partner joining: %s is loading your save", partner);
                nr::HostEventText(nr::HostEv::joining, ui.peer_name, nullptr, ev, sizeof(ev));  // the same join: no second line
            } else if (new_game && !ngt::HostActive()) {   // GitHub issue #3: a New Game together has no "joins at your first save"
                std::snprintf(v.banner, sizeof(v.banner), "Your partner joins at your first save");
                nr::HostEventText(nr::HostEv::first_save, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (g_sh.fs_post_note > now && g_sh.fs.pending) {   // round 39 (G42): a follow save of ours is written
                std::snprintf(v.banner, sizeof(v.banner), "Saving so %s follows your story", partner);
                nr::HostEventText(nr::HostEv::follow_save, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (g_sh.note_until > now) {
                std::snprintf(v.banner, sizeof(v.banner), "%s follows your story at your next save", Partner);
                nr::HostEventText(nr::HostEv::follow_next, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (ui.partner_loaded_ms && now - ui.partner_loaded_ms < 8000) {
                std::snprintf(v.banner, sizeof(v.banner), "%s is in your world", Partner);
                nr::HostEventText(nr::HostEv::in_world, ui.peer_name, nullptr, ev, sizeof(ev));
            } else if (ui.connected_since && now - ui.connected_since < 10000 && host_phase == stx::HostPhase::title) {
                std::snprintf(v.banner, sizeof(v.banner), "%s connected: they join when you start the game", Partner);
                nr::HostEventText(nr::HostEv::connected, ui.peer_name, nullptr, ev, sizeof(ev));
            }
        }
        std::snprintf(v.status, sizeof(v.status), "host; %s; offer %s #%u; partner %s", ui.connected ? "linked" : "not linked",
                      stx::Sender::PhaseName(ui.sender_phase), counter,
                      !ui.have_gstate                                  ? "?"
                      : ui.gstate.phase == stx::GuestPhase::waiting    ? "waiting"
                      : ui.gstate.phase == stx::GuestPhase::receiving  ? "receiving"
                      : ui.gstate.phase == stx::GuestPhase::loading    ? "loading"
                      : ui.gstate.phase == stx::GuestPhase::world      ? "in the world"
                                                                       : "refused");
    }
    // Round 32 B (scene_sync.cpp, docs/real-partner-body.md section 44): the partner's cutscene. Its banner goes over a plain
    // notice, never over a warning; a guest whose host is in a cutscene is held (block_input: input::SetWaitBlock) until it is
    // over, the link drops or 10 min pass (scene::RefreshView makes the release immediate). The host is never held.
    const char* scene_ev = "";
    const char* scene_end = "";
    scene::View sv;
    if (!g_off[0]) {
        sv = scene::GetView();
        // Round 32 E: the host's section banner yields to the story follow's own ("Syncing story with ...").
        const bool story_sync = g_role == 2 && (g_sg.waiting || (g_ts.load != TickState::Load::idle && g_ts.job.offer.reason == stx::Reason::story_follow));
        if (!(sv.section && story_sync)) scene_ev = sv.event, scene_end = sv.event_end;  // round 40: its own channel
        if (sv.banner[0] && (!v.banner[0] || !v.banner_warn) && !(sv.section && story_sync)) {
            std::snprintf(v.banner, sizeof(v.banner), "%s", sv.banner);
            v.banner_warn = false;
            v.teleport_offer = false;
        }
        if (sv.hold && g_role == 2) v.block_input = true;
        if (sv.keep_offer && g_role == 2) v.keep_offer = true;  // round 38 (G33): the F9 menu's Keep playing
    }
    {
        Lock l;
        if (!v.banner[0] && g_vnotice[0] && now < g_vnotice_until) {
            std::snprintf(v.banner, sizeof(v.banner), "%s", g_vnotice);
            v.banner_warn = g_vnotice_warn;
        }
    }
    if (g_off[0]) {
        title_wait::Set(false, "");
        // The reason on screen for the first minute (then in the menu header only).
        static double first = 0;
        if (!first) first = now;
        std::snprintf(v.status, sizeof(v.status), "OFF: %s", g_off);
        if (now - first < 60000) std::snprintf(v.banner, sizeof(v.banner), "Co-op save session off: %s", g_off);
        v.banner_warn = true;
        nr::SessionOffText(g_off, ev, sizeof(ev));  // a real failure: one line ("... stopped: <reason>" after EmergencyStop)
        ev_end[0] = 0;
    }
    overlay::SetCoopView(v);
    NoticeEvents(now, ev, ev_end, scene_ev, scene_end);
}

}  // namespace

// ---------------------------------------------------------------- public
void Install(const Config& config) noexcept {
    g_cfg = config;
    if (config.role == Role::guest && !config.host_save && !automation::SavesRedirected()) {
        // The guest never has a save, whatever host_save says (sandbox.hpp Decide: DllMain refuses this already); a
        // session.ini read differently must still never leave a guest's game on its own saves.
        Log("[coop] host_save=0 guest WITHOUT the save redirect: ending ds.exe before it can touch your saves");
        automation::RefuseUnredirected("role=guest with host_save=0 but the save redirect is not active (coop::Install): the guest "
                                       "never has a save");
        return;
    }
    if (!config.host_save) {
        if (config.role == Role::host || config.role == Role::guest) {
            g_plain = config.role == Role::host ? 1 : 2;
            Log("[coop] host_save=0 (%s): the host-held save session is OFF, and with it the guest's waiting screen, the shared vehicles, "
                "riding together and vehicle hits; each player plays their own save (an overlay notice says so)",
                g_plain == 1 ? "host" : "guest");
        }
        return;
    }
    if (config.role != Role::host && config.role != Role::guest) {
        Log("[coop] host_save=1 ignored: role %s (only host and guest)", RoleName(config.role));
        return;
    }
    g_role = config.role == Role::host ? 1 : 2;
    if (g_role == 2 && !automation::SavesRedirected()) {
        // DllMain refuses this already (sandbox::Mode::refuse_host_save); a session.ini that DllMain read differently
        // (it never should: both strip a UTF-8 BOM) must still never leave the guest's game on its own saves.
        Log("[coop] host_save=1 guest WITHOUT the save redirect: ending ds.exe before it can touch your saves");
        automation::RefuseUnredirected("role=guest with host_save=1 but the save redirect is not active (coop::Install)");
        return;
    }
    const unsigned failed = CheckSites();
    // The guest's direct load calls are required outside hidden runs: without them the session could never load the
    // host's save (the virtual-pad fallback is for hidden runs only), so it is off with its reason instead.
    const unsigned need = kCommon | (g_role == 1 ? kHostDetect : (kGate | kRefresh | (automation::Enabled() ? 0u : kLoadCall)));
    const unsigned total = static_cast<unsigned>(sizeof(kSites) / sizeof(kSites[0]));
    if (failed & need) {
        std::snprintf(g_off, sizeof(g_off), "this game build differs (%s byte check failed)",
                      (failed & kCommon)        ? "session"
                      : (failed & kHostDetect)  ? "host detection"
                      : (failed & kGate)        ? "title gate"
                      : (failed & kRefresh)     ? "slot refresh"
                                                : "save load call");
        Log("[coop] host-held save session OFF (%s): %s", g_role == 1 ? "host" : "guest", g_off);
        overlay::CoopView v;
        v.active = true;
        std::snprintf(v.status, sizeof(v.status), "OFF: %s", g_off);
        std::snprintf(v.banner, sizeof(v.banner), "Co-op save session off: %s", g_off);
        v.banner_warn = true;
        overlay::SetCoopView(v);
        return;
    }
    g_load_call = !(failed & kLoadCall);
    g_quit_ok = !(failed & kQuit);
    g_test_retry_ok = !(failed & kTestRetry);
    g_danger_ok = !(failed & kDanger);
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        std::snprintf(g_off, sizeof(g_off), "MinHook init failed (%s)", MH_StatusToString(init));
        Log("[coop] host-held save session OFF: %s", g_off);
        return;
    }
    bool hooks = true;
    if (g_role == 1) {
        hooks = HookOne(kTitleLoad, reinterpret_cast<void*>(&H_tload), reinterpret_cast<void**>(&o_tload), "title load") &&
                HookOne(kConvLoad, reinterpret_cast<void*>(&H_conv), reinterpret_cast<void**>(&o_conv), "converted load") &&
                HookOne(kNewWorld, reinterpret_cast<void*>(&H_newworld), reinterpret_cast<void**>(&o_newworld), "new world") &&
                HookOne(kWorldLoadReq, reinterpret_cast<void*>(&H_wreq), reinterpret_cast<void**>(&o_wreq), "in-world load request");
    } else {
        hooks = HookOne(kTitleFlow, reinterpret_cast<void*>(&H_flow), reinterpret_cast<void**>(&o_flow), "title menu start flow") &&
                HookOne(kLoadDecide, reinterpret_cast<void*>(&H_decide), reinterpret_cast<void**>(&o_decide), "load page decision") &&
                HookOne(kConvLoad, reinterpret_cast<void*>(&H_conv), reinterpret_cast<void**>(&o_conv), "converted load") &&
                HookOne(kNewWorld, reinterpret_cast<void*>(&H_newworld), reinterpret_cast<void**>(&o_newworld), "new world");
        // The title load is the gate's second layer and the guest's own load call (through its trampoline).
        if (hooks && g_load_call)
            hooks = HookOne(kTitleLoad, reinterpret_cast<void*>(&H_tload), reinterpret_cast<void**>(&o_tload), "title load");
        // Round 38 (G32): her in-world load requests (Game Over Continue / Retry, the Load page, a mission retry) go to the
        // host's save. Optional: without it her Game Over is the game's own (the old behaviour), the session stays on.
        if (hooks) {
            if (failed & kGuestReq)
                Log("[coop] guest: in-world load redirect OFF: a byte check failed (her Game Over Continue / Retry / Load stay the game's own)");
            else if (!g_load_call)
                Log("[coop] guest: in-world load redirect OFF: the direct load calls are unavailable");
            else if (HookOne(kWorldLoadReq, reinterpret_cast<void*>(&H_wreq), reinterpret_cast<void**>(&o_wreq), "in-world load request")) {
                g_guest_wreq = true;
                Log("[coop] guest: in-world load redirect ON (0x14362D750; %zu callers byte-checked): her Game Over Continue / Retry, the Load page "
                    "and a mission retry load the host's newest save instead, then she is teleported to him",
                    sizeof(kReqSites) / sizeof(kReqSites[0]));
            } else {
                Log("[coop] guest: in-world load redirect OFF: its hook could not be installed");
            }
        }
    }
    if (!hooks) {
        std::snprintf(g_off, sizeof(g_off), "a hook could not be installed");
        Log("[coop] host-held save session OFF: %s", g_off);
        return;
    }
    // GitHub issue #3: New Game together (its own byte checks; off leaves the CAPS bit out: the guest joins at the first save)
    ngt::Install(config, g_role);
    // The guest's title in the game's own menu (its byte checks are its own: a mismatch leaves the full-screen panel).
    // Not with the hidden-run virtual-pad fallback: that one presses CONTINUE on the game's menu.
    if (g_role == 2) {
        if (!g_load_call) std::snprintf(g_title_off, sizeof(g_title_off), "the direct load calls are unavailable");
        else if (config.coop_test_title_off && automation::Enabled()) {
            std::snprintf(g_title_off, sizeof(g_title_off), "coop_test_title_off=1 (hidden test of the fallback)");
            Log("[title] the guest's title in the game's own menu is OFF (%s): the full-screen waiting panel is used", g_title_off);
        } else if (!title_wait::Install(g_title_off, sizeof(g_title_off), config.guest_skip_logos) && !g_title_off[0])
            std::snprintf(g_title_off, sizeof(g_title_off), "not installed");
        if (config.coop_test_title_off && !automation::Enabled()) Log("[title] coop_test_title_off ignored (hidden runs only)");
    }
    if (g_role == 2) {
        const wchar_t* root = automation::SavesScratchRoot();
        if (!root) {
            std::snprintf(g_off, sizeof(g_off), "the save redirect has no folder (nothing is ever written)");
            Log("[coop] host-held save session OFF: %s", g_off);
            return;
        }
        g_target.scratch_root = root;
        g_target.redirected = true;
        const std::wstring profile = EnvW(L"USERPROFILE"), local = EnvW(L"LOCALAPPDATA");
        if (!profile.empty()) g_target.real_roots.push_back(profile + L"\\AppData\\Local\\KojimaProductions");
        if (!local.empty()) g_target.real_roots.push_back(local + L"\\KojimaProductions");
        const std::string problem = stx::SandboxTargetProblem(g_target);
        if (!problem.empty()) {
            std::snprintf(g_off, sizeof(g_off), "the co-op folder is not usable: %s", problem.c_str());
            Log("[coop] host-held save session OFF: %s", g_off);
            return;
        }
        g_store = new (std::nothrow) stx::SandboxPartStore(g_target);
        g_rx = g_store ? new (std::nothrow) stx::Receiver(*g_store) : nullptr;
        if (!g_rx) {
            std::snprintf(g_off, sizeof(g_off), "out of memory");
            return;
        }
    }
    g_active.store(true);
    g_worker = CreateThread(nullptr, 0, &Worker, nullptr, 0, nullptr);
    Log("[coop] host-held save session ON (%s): %u byte checks, %s; hooks in; %s", g_role == 1 ? "host: your own saves, offered read only" : "guest: the title is gated",
        total, failed ? "some optional checks failed (see above)" : "all ok",
        g_role == 1 ? "the partner gets the save you start"
                    : g_load_call ? (g_quit_ok ? "loads by the game's own calls; follows the host to the title"
                                               : "loads by the game's own calls; QuitGame unavailable: stays in the world when the host quits")
                                  : "the direct load calls are unavailable: hidden-run virtual-pad fallback only");
    if (g_role == 2 && config.story_follow)   // round 39 (G43)
        Log("[coop] guest: story follow gate: wait cap %d s, then a %.0f s countdown; never cut into a cutscene, a load, a boss fight, the result "
            "screen, a terminal, a menu, the private room, a ride or a drive; combat reason %s",
            config.story_follow_wait_s, rules::kStoryCapCountdownMs / 1000.0,
            g_danger_ok ? "on (the game's in-danger flags 0x147BF83C0 +0x60E / +0x60F)" : "OFF (its byte check failed)");
    if (g_role == 2 && g_title_off[0]) {
        // The fallback only (the game's own title menu is not used): the full-screen panel from the start, the reason in it.
        overlay::CoopView v;
        v.active = true;
        v.waiting = true;
        v.block_input = true;
        v.leave = true;
        std::snprintf(v.title, sizeof(v.title), "Waiting for the host to start the game");
        std::snprintf(v.lines[0], sizeof(v.lines[0]), "Link: connecting...");
        std::snprintf(v.lines[2], sizeof(v.lines[2]), "You play a copy of the host's world. Your own saves are not used.");
        std::snprintf(v.lines[3], sizeof(v.lines[3]), "(The game's own title menu is not used: %s)", g_title_off);
        std::snprintf(v.status, sizeof(v.status), "guest; starting");
        overlay::SetCoopView(v);
    } else if (g_role == 2) {
        // The game's own screens from the start: no panel, no input block; the menu header's status only.
        Log("[coop] guest: no waiting panel: the game's own title menu shows the session (\"Waiting for <host> to start the game\", "
            "EXIT GAME); the gate holds every start");
        overlay::CoopView v;
        v.active = true;
        std::snprintf(v.status, sizeof(v.status), "guest; starting");
        overlay::SetCoopView(v);
        // GitHub issue #35: the coop tick's first BuildView comes only when the mod's other installs are done (~6 s after the
        // title page is up on the launcher's Local test files), and the game's own NEW GAME / CONTINUE / LOAD GAME / OPTIONS
        // showed until then. Wanted from here on, the title page's first update already carries the waiting title; the tick
        // takes over with the live label (the same "Connecting to the host..." until the link is up). Only after every
        // return above: a session that went OFF never asks for it (the game's own menu stays).
        if (config.guest_title_early && title_wait::Installed()) {
            const rules::TitleLabelIn tl;   // nothing known yet: no link, the host's name not heard
            title_wait::Set(true, rules::TitleLabel(tl).c_str());
            Log("[title] early waiting title (guest_title_early=1): wanted from the install on, before the title page and the coop "
                "tick: the game's own menu items are never shown");
        } else if (title_wait::Installed()) {
            Log("[title] early waiting title off (guest_title_early=0): the waiting title from the coop tick's first update");
        }
    }
}

bool Active() noexcept { return g_active.load(); }

const char* OffReason() noexcept {
    if (g_plain) return "host_save=0";
    return g_active.load() ? "" : (g_off[0] ? g_off : "not installed");
}

bool PlainNoticeWanted() noexcept { return g_plain != 0; }

void NoticeTick(const char* features_off, bool local_in_world, double now) noexcept {
    if (!g_plain || now < g_pn.next_ms) return;
    g_pn.next_ms = now + 500;
    // Shown at the title, while loading and for the first minute of each stay in the world; the menu header keeps it.
    if (local_in_world) {
        g_pn.away_since = 0;
        if (!g_pn.world_since) g_pn.world_since = now;
    } else {
        if (!g_pn.away_since) g_pn.away_since = now;
        if (now - g_pn.away_since > 3000) g_pn.world_since = 0;
    }
    const bool show = !g_pn.world_since || now - g_pn.world_since < 60000;
    const char* text = features_off && features_off[0] ? features_off : "host_save=0";
    // Round 32 B (scene_sync.cpp, section 44): the partner's cutscene, a banner only here (host_save=0 never holds), over the
    // OFF notice while it lasts; its seconds change, so it republishes without the notice's log line.
    const scene::View sv = scene::GetView();
    // Round 32 D (story_warn=1): the two games' stories differ: amber for a minute after each change, the status line always.
    if (std::strcmp(sv.story, g_pn.story) != 0) g_pn.story_since = sv.story[0] ? now : 0;
    const bool story_banner = sv.story[0] && now - g_pn.story_since < 60000;
    // Round 40 (native UI): the partner's scene and the stories' difference as info-log lines (the features-off text is
    // the log's and the menu header's only: a detail, nothing the player acts on).
    NoticeStep(g_nc_scene, "scene", sv.event, sv.event_end, now);
    NoticeStep(g_nc_story, "story", sv.story, "", now);
    const bool same =g_pn.published && show == g_pn.shown && std::strcmp(text, g_pn.text) == 0;
    if (same && std::strcmp(sv.banner, g_pn.scene) == 0 && std::strcmp(sv.story, g_pn.story) == 0 && story_banner == g_pn.story_banner) return;
    g_pn.published = true;
    g_pn.shown = show;
    std::snprintf(g_pn.text, sizeof(g_pn.text), "%s", text);
    std::snprintf(g_pn.scene, sizeof(g_pn.scene), "%s", sv.banner);
    std::snprintf(g_pn.story, sizeof(g_pn.story), "%s", sv.story);
    g_pn.story_banner = story_banner;
    overlay::CoopView v;
    v.active = true;   // the menu header's status line
    std::snprintf(v.status, sizeof(v.status), "OFF: %s%s", text, sv.story[0] ? "; your stories differ" : "");
    if (show) {
        std::snprintf(v.banner, sizeof(v.banner), "Co-op features OFF: %s", text);
        v.banner_warn = true;
    }
    if (story_banner) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", sv.story);
        v.banner_warn = true;
    }
    if (sv.banner[0]) {
        std::snprintf(v.banner, sizeof(v.banner), "%s", sv.banner);
        v.banner_warn = false;
    }
    overlay::SetCoopView(v);
    if (!same) Log("[coop] notice %s: co-op features OFF: %s", show ? "shown" : "hidden (the menu header keeps it)", text);
}

int SessionRole() noexcept { return g_active.load() ? g_role : 0; }

bool WorldReady(std::uint32_t* load_counter) noexcept {
    if (!g_active.load() || g_role == 0) return false;
    Lock l;
    if (g_role == 1) {
        if (g_host_phase != stx::HostPhase::world) return false;
        if (load_counter) *load_counter = g_world_counter;   // round 32 D: not moved by a story-follow offer
        return true;
    }
    if (!g_guest_world || g_ts.load != TickState::Load::idle || g_ts.loaded_counter == 0) return false;
    if (load_counter) *load_counter = g_ts.loaded_counter;
    return true;
}

bool GuestInWorld(unsigned slot) noexcept {
    if (!g_active.load() || g_role != 1 || slot >= link::kMaxGuests) return false;
    const double now = link::NowMsPrecise();
    Lock l;
    const SlotUi& u = g_slot_ui[slot];
    return u.connected && u.have_gstate && now - u.gstate_ms < 3000 && u.phase == stx::GuestPhase::world;
}

bool PartnerInWorld() noexcept {
    if (!g_active.load() || g_role != 1) return false;
    const double now = link::NowMsPrecise();
    Lock l;
    return g_ui.connected && g_ui.have_gstate && now - g_ui.last_gstate_ms < 3000 && g_ui.gstate.phase == stx::GuestPhase::world;
}

const char* HostSafeBlock() noexcept {
    if (!g_active.load() || g_role != 1) return "no session";
    std::uint64_t cur = 0, req = 0;
    const bool gs_ok = game::ReadGameState(&cur, &req);
    const std::uint64_t gs = (gs_ok ? (cur | req) : 0) | content::TestGs();
    std::uint64_t ls = 0;
    std::uint32_t mask = 0;
    const char* lo = game::LoadOrSetup(&ls, &mask);
    return rules::FollowSaveBlock(gs, gs_ok, lo != nullptr, ride::Carried(), vdrive::LocalDriving(nullptr), tether::OnRope());
}

void HoldLateJoin(bool on) noexcept {
    if (g_hold_late_join.exchange(on) != on) Log("[coop] host: late join %s (friendly visit: %s)", on ? "held" : "free again", on ? "the fresh autosave first" : "go");
}

void GuestQuitToTitle(double now, const char* why) noexcept {
    if (!g_active.load() || g_role != 2) return;
    GuestQuit(now, why);
}

std::uint32_t LocalWorldSerial() noexcept {
    Lock l;
    return g_role == 1 ? g_world_counter : g_local_world;
}

std::uint32_t AccountId() noexcept { return Account(); }

bool LoadedHostSave(std::uint32_t* serial, std::string* title, const char** reason) noexcept {
    Lock l;
    if (g_role != 2 || !g_world_job_have) return false;
    if (serial) *serial = g_local_world;
    if (title) *title = g_world_job.title;
    if (reason) *reason = stx::ReasonName(g_world_job.offer.reason);
    return true;
}

void SetStoryDownForce(bool on, bool open_world) noexcept {
    if (on != g_story_down_force && (on || g_sg.waiting))
        Log("[coop] guest: story follow: %s",
            !on        ? "she is up again (or out of the section): the Seam holds a story-follow save again"
            : open_world ? "she is down in the open world for 3 s: a story-follow save of the host's loads even in the Seam (KnotSpace)"
                         : "she is down in a section for 20 s: a story-follow save of the host's loads even in the Seam (KnotSpace)");
    g_story_down_force = on;
    g_story_down_open = on && open_world;
}

const char* HostSaveIncoming() noexcept {
    if (!g_active.load() || g_role != 2) return nullptr;
    if (g_ts.load != TickState::Load::idle) return "a load of the host's save runs";   // game thread only
    if (g_sg.waiting) return "the host's story-follow save waits at its gate";
    Lock l;
    if (g_pending.ready) return "a received save of the host's waits to load";
    if (g_ui.receiving) return g_ui.offer_reason == stx::Reason::story_follow ? "a story-follow save of the host's is arriving" : "a save of the host's is arriving";
    return nullptr;
}

const char* StoryCleanBlock() noexcept { return ReadStoryGs().block; }

void RefreshView() noexcept {
    g_ts.next_view_ms = 0;
    g_pn.next_ms = 0;
}

bool StoryFollowWaiting() noexcept {
    // Round 39 (G42): a story change (an order edge, a completion) waits for the host's save, or its save waits to be offered;
    // not a section's or a Retry's arm (their own banners speak). Game thread (order_relay's HostTick).
    if (g_role != 1 || !g_cfg.story_follow || g_sh.ready != 1) return false;
    // Round 39 (G44): nor a low-priority one (the world progress alone: no save is asked for, the guest plays on).
    return (g_sh.trig.armed && g_sh.trig.section == rules::SectionArm::none && !rules::StoryLow(g_sh.trig)) ||
           (g_sh.trig.queued && g_sh.trig.q_section == rules::SectionArm::none && !g_sh.trig.q_low);
}

void SetVehicleNotice(const char* text, bool warn, double until_ms) noexcept {
    Lock l;
    std::snprintf(g_vnotice, sizeof(g_vnotice), "%s", text ? text : "");
    g_vnotice_warn = warn;
    g_vnotice_until = until_ms;
}

void EmergencyStop(const char* reason) noexcept {
    if (g_role == 0 || !g_active.exchange(false)) return;   // never on, or stopped already
    g_allow.store(false);
    g_allow_until_ms.store(0);
    std::snprintf(g_off, sizeof(g_off), "stopped: %s", reason ? reason : "?");
    Log("[coop] host-held save session STOPPED (%s): %s; the gate is open, the waiting screen and its input block are gone",
        g_role == 1 ? "host" : "guest", reason ? reason : "?");
    if (g_ts.fallback_until) overlay::input::SetVirtualPad(overlay::input::PadState{true});   // the hidden-run fallback's A released
    title_wait::Set(false, "");   // the game's own title menu back at its next update
    overlay::CoopView v;
    v.active = true;
    v.waiting = false;
    v.block_input = false;
    std::snprintf(v.status, sizeof(v.status), "OFF: %s", g_off);
    std::snprintf(v.banner, sizeof(v.banner), "Co-op save session stopped: %s", reason ? reason : "?");
    v.banner_warn = true;
    overlay::SetCoopView(v);
}

void Tick(double now) noexcept {
    if (g_role == 0) return;
    if (!g_active.load()) {
        if (g_off[0] && now >= g_ts.next_view_ms) {
            g_ts.next_view_ms = now + 1000;
            BuildView(now, true, false);
        }
        return;
    }
    TickState& t = g_ts;
    if (t.first) {
        t.first = false;
        t.first_tick_ms = now;
        FirstTick();
    }
    const std::uintptr_t session = Session();
    if (session) t.title_since = 0;
    else if (!t.title_since) t.title_since = now;
    // The account the game runs as (its save folder's name), from the game's own steam_api, until known.
    if (now >= t.next_account_ms) {
        bool known = false;
        {
            Lock l;
            known = g_account != 0;
        }
        if (!known) {
            t.next_account_ms = now + 2000;
            const std::uint64_t id = steam::QuerySelfId();
            if (id & 0xFFFFFFFFull) {
                Lock l;
                g_account = static_cast<std::uint32_t>(id & 0xFFFFFFFFull);
            }
            // review M15: the account number is the SteamID3 ([U:1:N]): log only its last 4 digits
            if (id) Log("[coop] the game runs as Steam account ...%04u: its save folder is DeathStrandingDC\\<account>",
                        static_cast<unsigned>((id & 0xFFFFFFFFull) % 10000u));
        } else {
            t.next_account_ms = 1e300;
        }
    }
    game::Entity* player = nullptr;
    game::TryGetLocalPlayer(&player);
    game::Guid guid;
    if (player && !game::TryReadGuid(player, &guid)) player = nullptr;
    if (reinterpret_cast<std::uintptr_t>(player) != t.seen_player || (player && guid != t.seen_guid)) {
        t.seen_player = reinterpret_cast<std::uintptr_t>(player);
        t.seen_guid = player ? guid : game::Guid{};
        t.seen_since = now;
    }
    const bool stable = player != nullptr && now - t.seen_since >= rules::kStableMs;
    g_tick_player.store(stable);
    const bool in_world = session != 0 && stable;
    const bool at_title = session == 0;
    const bool loading = g_role == 1 && game::LoadOrSetup(nullptr, nullptr) != nullptr;
    bool connected = false;
    stx::State hs;
    bool have_hs = false;
    {
        Lock l;
        connected = g_ui.connected;
        hs = g_ui.host_state;
        have_hs = g_ui.have_host_state;
        if (g_role == 1) {
            if (!g_player_since_detect) {
                if (loading) g_detect_load = true;
                if (!player && g_detect_load) g_detect_gone = true;
            }
            if (!g_player_since_detect &&
                rules::LoadReachedWorld(stable, player && (reinterpret_cast<std::uintptr_t>(player) != g_detect_player || guid != g_detect_guid), g_detect_gone)) {
                g_player_since_detect = true;
                if (g_host_load_pending) Log("[coop] host: in the world (load #%u) after %.1f s", g_load_counter, (now - g_host_load_ms) / 1000.0);
                g_host_load_pending = false;
            }
            if (g_host_load_pending && now - g_host_load_ms > 180000) g_host_load_pending = false;
            const stx::HostPhase before = g_host_phase;
            g_host_phase = rules::HostPhaseOf(session != 0, stable, g_host_load_pending);
            if (before != g_host_phase && g_host_phase == stx::HostPhase::title && t.prev_session) {
                g_new_game = false;
                Log("[coop] host: back at the title (the game session ended)");
                ngt::HostCancel("you went back to the title");   // GitHub issue #3 (takes its own lock only)
            }
        } else {
            g_guest_world = in_world;
            g_guest_title = at_title;
        }
    }
    if (g_role == 2) {
        // The relabelled title page on screen (the native title's "title menu is up" signal for the load rule).
        if (at_title && title_wait::Showing(now)) {
            if (!t.native_since) {
                t.native_since = now;
                if (!t.told_native_title) {
                    t.told_native_title = true;
                    Log("[coop] guest: the game's own title page shows the session %.1f s after the first tick", (now - t.first_tick_ms) / 1000.0);
                }
            }
        } else {
            t.native_since = 0;
        }
        if (at_title && title_wait::LabelMissing(now)) {
            if (!t.label_missing_since) t.label_missing_since = now;
        } else {
            t.label_missing_since = 0;
        }
        if (at_title && title_wait::Installed() && !title_wait::PageSeen() && !t.told_no_page && now - t.first_tick_ms > kNoTitlePageMs) {
            t.told_no_page = true;
            Log("[title] no title page 45 s after the start (the game still in its boot screens, or a notice before them?): the waiting "
                "panel explains the wait (no input block); the gate holds; the load waits for the title (the time rule is the backstop)");
        }
        BossEndTick(now);  // round 24 (r24)
        GuestLoadTick(now, session, player, guid, stable);
        g_guest_load_busy.store(t.load != TickState::Load::idle);
        // Round 38 (G32): the game's own quick saves in the co-op folder (the post-load one): looked for 10 s after each
        // load reached the world, then every 60 s in the world, never while the save system is busy (the worker removes them).
        if (in_world && t.qs_sweep_at && now >= t.qs_sweep_at && !saveguard::Busy()) {
            t.qs_sweep_at = now + 60000;
            g_qs_sweep.store(true);
        }
        // The host is at the title: follow it there (D1-4), once the guest's own world is up.
        if (have_hs && connected && hs.phase == stx::HostPhase::title && in_world && t.load == TickState::Load::idle) {
            if (!t.host_title_since) t.host_title_since = now;
            if (now - t.host_title_since >= kHostTitleMs) GuestQuit(now, "the host went back to the title");
        } else {
            t.host_title_since = 0;
        }
        // A lost link (D1-5): the banner, then back to the title after 60 s; the host's state decides on reconnect.
        if (!connected && t.was_connected && session && !t.lost_since) {
            t.lost_since = now;
            Log("[coop] guest: the link to the host is lost: reconnecting (back to the waiting screen after %.0f s)", kLinkLossMs / 1000.0);
        }
        if (connected && t.lost_since) {
            Log("[coop] guest: the link is back after %.1f s: the host compares (load counter, save) and offers again if they differ",
                (now - t.lost_since) / 1000.0);
            t.lost_since = 0;
        }
        if (t.lost_since && now - t.lost_since >= kLinkLossMs && session) {
            GuestQuit(now, "the link stayed lost for 60 s");
            t.lost_since = 0;
        }
        if (!session) t.lost_since = 0;
        t.was_connected = connected;
        if (t.quit_at) {
            if (!session) {
                Log("[coop] guest: back at the title %.1f s after QuitGame (%s): the waiting screen again", (now - t.quit_at) / 1000.0, t.quit_why);
                t.quit_at = 0;
            } else if (now - t.quit_at > kQuitWaitMs) {
                Log("[coop] guest: QuitGame did not reach the title within %.0f s: staying in the world (a notice says where the host is)",
                    kQuitWaitMs / 1000.0);
                t.quit_at = 0;
                t.quit_unusable = true;
            }
        }
        if (t.prev_session && !session) t.title_accepted = false;
        const unsigned req = overlay::TakeCoopRequests();
        if (req & overlay::kCoopLeave) Log("[coop] guest: Leave pressed on the waiting screen: the game closes (the overlay posted WM_CLOSE)");
        if (req & overlay::kCoopKeep) scene::KeepPlaying("the F9 menu");  // round 38 (G33): logged by the scene tick
        if ((req & overlay::kCoopTeleport) && t.tp_offer_until > now) {
            t.tp_offer_until = 0;
            const std::uint32_t serial = debug::Queue(debug::Action::teleport_to_partner);
            Log("[coop] guest: Teleport to host accepted (debug action #%u: Teleport to partner)", serial);
        }
        // Round 40 (native UI): the offer's info-log line says "hold F or the pad's X": held as long as the regroup offer's
        // (scenerules::kRegroupHoldMs) while she is in the world, not loading and not in or held behind a cutscene.
        if (t.tp_offer_until > now) {
            const char* how = nullptr;
            const bool down = OfferKeyDown(&how);
            const bool can = in_world && t.load == TickState::Load::idle && scene::GetCutSync().kind == 0 && !scene::GetView().hold;
            if (g_tp_hold.Step(down, can, now, st::scenerules::kRegroupHoldMs)) {
                t.tp_offer_until = 0;
                const std::uint32_t serial = debug::Queue(debug::Action::teleport_to_partner);
                Log("[coop] guest: Teleport to host accepted (%s held %.1f s; debug action #%u: Teleport to partner)", how ? how : "?",
                    st::scenerules::kRegroupHoldMs / 1000.0, serial);
            }
        } else {
            g_tp_hold.Reset();
        }
        if (t.tp_offer_until && now > t.tp_offer_until) {
            t.tp_offer_until = 0;
            Log("[coop] guest: the teleport offer ended unused");
        }
    }
    t.prev_session = session;
    ngt::Tick(now, session != 0, in_world);   // GitHub issue #3
    if (g_role == 1) HostStoryTick(now);
    else StoryGuestTick(now, in_world);
    if (now >= t.next_view_ms) {
        t.next_view_ms = now + 100;
        BuildView(now, at_title, in_world);
    }
}

// Hidden solo runs only (bt-r31-probe-b3): the pause menu's Load of the run's own newest save without a session. Solo
// has no host-held save session, so the load sites are byte-checked here once; the save redirect must be active (the
// run's scratch saves only). Game thread (a debug action), SEH-guarded call.
static bool SoloPauseLoad(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    static int checked = -1;  // -1 not yet, 0 failed, 1 ok
    if (!automation::Enabled() || !automation::SavesRedirected())
        return std::snprintf(msg, cap, "solo: hidden runs with the save redirect only"), false;
    if (checked < 0) checked = (CheckSites() & (kCommon | kLoadCall)) ? 0 : 1;
    if (checked != 1) return std::snprintf(msg, cap, "solo: the load call's byte check failed"), false;
    if (!Session()) return std::snprintf(msg, cap, "solo: in the world only"), false;
    const int type = static_cast<int>(v[1]), index = static_cast<int>(v[2]);
    const bool ok = CallPauseLoadAny(type, index);
    std::snprintf(msg, cap, "test: pause-menu Load (0x142636990) of type %d index %d %s (solo)", type, index, ok ? "requested" : "FAULTED");
    Log("[coop] %s", msg);
    return ok;
}

bool Command(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (op == 5 && g_role == 0 && g_cfg.role == Role::solo) return SoloPauseLoad(v, msg, cap);
    if (g_role == 0) return std::snprintf(msg, cap, "no host-held save session (host_save=0 or role %s)", RoleName(g_cfg.role)), false;
    if (!g_active.load()) return std::snprintf(msg, cap, "the host-held save session is OFF: %s", g_off), false;
    const double now = link::NowMsPrecise();
    switch (op) {
        case 0: {
            Ui ui;
            {
                Lock l;
                ui = g_ui;
            }
            if (g_role == 1)
                std::snprintf(msg, cap, "host: phase %d, load #%u, offer %s (%u/%u), partner %s phase %d loaded #%u, version '%s'%s, gate n/a",
                              static_cast<int>(g_host_phase), g_load_counter, stx::Sender::PhaseName(ui.sender_phase), ui.sent, ui.offer_size,
                              ui.connected ? "linked" : "not linked", ui.have_gstate ? static_cast<int>(ui.gstate.phase) : -1,
                              ui.have_gstate ? ui.gstate.loaded_load_counter : 0, g_version.build,
                              ui.guest_version_mismatch ? " (the partner's DIFFERS)" : "");
            else
                std::snprintf(msg, cap, "guest: host %s phase %d load #%u, receiving %u/%u, loaded #%u, gate blocks %u, version '%s'%s",
                              ui.connected ? "linked" : "not linked", ui.have_host_state ? static_cast<int>(ui.host_state.phase) : -1,
                              ui.host_state.load_counter, ui.have, ui.size, g_ts.loaded_counter, g_blocked.load(), g_version.build,
                              ui.version_mismatch ? " (the host's DIFFERS)" : "");
            Log("[coop] status: %s", msg);
            if (g_role == 2) {
                char tw[220];
                title_wait::Describe(tw, sizeof(tw));
                Log("[coop] status: %s%s%s", tw, g_title_off[0] ? "; off: " : "", g_title_off);
            }
            return true;
        }
        case 1: {
            if (!automation::Enabled()) return std::snprintf(msg, cap, "the test link blackout is for hidden runs only"), false;
            const double ms = v[1] < 0 ? 0 : v[1] > 600000 ? 600000 : v[1];
            link::TestBlackout(static_cast<std::uint32_t>(ms));
            std::snprintf(msg, cap, "test blackout: every received datagram is dropped for %.0f ms (dropped so far %llu)", ms,
                          static_cast<unsigned long long>(link::TestBlackoutDropped()));
            Log("[coop] %s", msg);
            return true;
        }
        case 2: {
            if (g_role != 1) return std::snprintf(msg, cap, "host only"), false;
            HostEvent ev;
            ev.type = 4;
            ev.index = -1;
            ev.newest = true;
            ev.reason = stx::Reason::late_join;
            ev.t = now;
            Lock l;
            ev.load_counter = ++g_load_counter;
            if (!Star() || !g_world_counter) g_world_counter = g_load_counter;  // as in OfferLateJoin
            g_events.push_back(ev);
            std::snprintf(msg, cap, "the newest save is offered as load #%u", ev.load_counter);
            return true;
        }
        case 3: {
            if (g_role != 2) return std::snprintf(msg, cap, "guest only"), false;
            if (g_ts.tp_offer_until <= now) return std::snprintf(msg, cap, "no teleport offer now"), false;
            g_ts.tp_offer_until = 0;
            const std::uint32_t serial = debug::Queue(debug::Action::teleport_to_partner);
            std::snprintf(msg, cap, "Teleport to host accepted (debug action #%u: Teleport to partner)", serial);
            Log("[coop] guest: %s", msg);
            return true;
        }
        case 4: {
            if (g_role != 1) return std::snprintf(msg, cap, "host only"), false;
            const std::wstring account = HostAccountDir(nullptr);
            const std::vector<SlotInfo> list = account.empty() ? std::vector<SlotInfo>() : ListSlots(account, false);
            std::string all;
            for (const SlotInfo& s : list) all += s.name + " ";
            Log("[coop] host: %zu slot(s): %s", list.size(), all.c_str());
            std::snprintf(msg, cap, "%zu slot(s) logged", list.size());
            return true;
        }
        case 5: {  // hidden tests: the pause menu's Load of (type v1, index v2) on the host (the proof's in-world load)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 1 || !g_load_call || !Session()) return std::snprintf(msg, cap, "host in the world only (and the load call byte-checked)"), false;
            const int type = static_cast<int>(v[1]), index = static_cast<int>(v[2]);
            const bool ok = CallPauseLoadAny(type, index);
            std::snprintf(msg, cap, "test: pause-menu Load (0x142636990) of type %d index %d %s", type, index, ok ? "requested" : "FAULTED");
            Log("[coop] %s", msg);
            return ok;
        }
        case 6: {  // hidden tests: QuitGame on this game (the host back to its title)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (!g_quit_ok || !Session()) return std::snprintf(msg, cap, "in the world only (and QuitGame byte-checked)"), false;
            const bool ok = CallQuit();
            std::snprintf(msg, cap, "test: QuitGame (0x142642B20) %s", ok ? "called" : "FAULTED");
            Log("[coop] %s", msg);
            return ok;
        }
        case 7: {  // hidden tests: the checkpoint retry request (as the Game Over screen's Retry)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (!g_test_retry_ok || (g_role != 1 && !(g_role == 2 && g_guest_wreq)))
                return std::snprintf(msg, cap, "host, or a guest with her load requests redirected (and the guard byte-checked)"), false;
            // 7: retry with a checkpoint; 7 1: only ask whether one exists (always ok, for polling); 7 2: request it even
            // without one (the game ignores it then; the host's detection still sees a Retry). Round 38 (G32): on the guest
            // the request is her Retry as the redirect sees it (the host's save loads instead, then the teleport).
            const int mode = v[1] == 1 ? 1 : v[1] == 2 ? 2 : 0;
            g_test_req.store(g_role == 2);
            const int r = CallRetry(mode);
            g_test_req.store(false);
            if (g_role == 1 && r == 2) {
                // Round 38 (G34): the game ignored the request (no checkpoint), so the host never leaves the world: his load is
                // not pending (his STATE says world again at once, as after a real Retry's load), else his phase reads
                // "loading" for 180 s and the partner's repatriation teleport waits that long.
                std::uint32_t n = 0;
                {
                    Lock l;
                    g_host_load_pending = false;
                    g_player_since_detect = true;
                    n = g_load_counter;
                }
                Log("[coop] host: TEST: the Retry without a checkpoint is ignored by the game: you stay in the world (load #%u not pending)", n);
            }
            if (mode == 1)
                std::snprintf(msg, cap, "test: checkpoint %s (0x14362B4A0)", r > 0 ? "PRESENT" : r == 0 ? "absent" : "check FAULTED");
            else
                std::snprintf(msg, cap, "test: checkpoint retry (0x14362D750 with index -2, reason 5) %s",
                              g_role == 2 && r > 0 ? "requested (the guest: redirected to the host's save, see the log)"
                              : r == 1             ? "requested"
                              : r == 2 ? "requested WITHOUT a checkpoint (the game ignores it; only the detection is tested)"
                              : r == 0 ? "not requested: no checkpoint"
                                       : "FAULTED");
            Log("[coop] %s", msg);
            return mode == 1 ? r >= 0 : r > 0;
        }
        case 9: {  // hidden tests: a New Game's first save stood in for by an existing slot (type v1, index v2): it is dropped
                   // from the baseline, so the read-only poll offers it (the intro outlasts a hidden run; nothing is written)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 1) return std::snprintf(msg, cap, "host only"), false;
            const int type = static_cast<int>(v[1]), index = static_cast<int>(v[2]);
            const char* base = type == 4 ? "autosave" : type == 2 ? "quicksave" : type == 1 ? "manualsave" : nullptr;
            if (!base || index < 0 || index > 99) return std::snprintf(msg, cap, "type 4/2/1 and index 0..99"), false;
            Lock l;
            if (!g_new_game) return std::snprintf(msg, cap, "no New Game pending"), false;
            std::snprintf(g_test_forget, sizeof(g_test_forget), "%s%d", base, index);
            std::snprintf(msg, cap, "test: %s stands in for the New Game's first save (dropped from the baseline)", g_test_forget);
            return true;
        }
        case 8: {  // hidden tests: the waiting panel not drawn (1; 2: the input block lifted too; 3: and the game's own title menu
                   // back, title_wait off: the gate alone holds the title) / everything as it was (0)
            if (!automation::Enabled()) return std::snprintf(msg, cap, "hidden runs only"), false;
            if (g_role != 2) return std::snprintf(msg, cap, "guest only"), false;
            g_ts.hide_panel = v[1] != 0;
            g_ts.lift_block = v[1] >= 2;
            g_ts.title_test_off = v[1] >= 3;
            g_ts.next_view_ms = 0;
            if (title_wait::Installed() && !g_ts.title_test_off)   // the native title: there is no panel to hide or draw
                std::snprintf(msg, cap, "test: the native waiting title is on (no panel, no input block; the gate stays)");
            else
                std::snprintf(msg, cap, "test: the waiting panel is %s (%s)", g_ts.hide_panel ? "hidden" : "drawn",
                              g_ts.title_test_off ? "the input block lifted and the game's own title menu back: the gate alone holds the title"
                              : g_ts.lift_block   ? "the input block lifted too: the gate alone holds the title"
                                                  : "the input block and the gate stay");
            Log("[coop] %s", msg);
            return true;
        }
        case 10:  // GitHub issue #3: New Game together: 0 the status; 1 (hidden runs) the HDR / SDR settings page finishes at its next update
            return ngt::TestCommand(static_cast<int>(v[1]), msg, cap);
        default: break;
    }
    return std::snprintf(msg, cap, "coop_session: 0 log, 1 ms blackout, 2 offer the newest save (host), 3 teleport (guest), 4 slots (host), 5 t i load, "
                                   "6 quit, 7 [1|2] retry [query|forced], 8 0/1/2/3 panel, 9 t i New Game first save, 10 [0|1] New Game together "
                                   "status / finish the HDR-SDR page (5-9, 10 1 and 1: hidden tests)"),
           false;
}

void HostPostGameReturn(double after_s) noexcept {
    g_postgame_after.store(after_s);
    g_postgame_req.fetch_add(1);
}

void HostCutResync(std::uint32_t cut_no, int reason, unsigned slot) noexcept {
    if (slot < link::kMaxGuests) g_resync_slots.fetch_or(1u << slot);
    g_resync_cut.store(cut_no);
    g_resync_reason.store(reason);
    g_resync_req.fetch_add(1);
}

bool StoryFollowCommand(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept {
    (void)v;
    if (g_role == 0) return std::snprintf(msg, cap, "story follow: no host-held save session (host_save=0 or role %s)", RoleName(g_cfg.role)), false;
    if (!g_active.load()) return std::snprintf(msg, cap, "story follow: the host-held save session is OFF: %s", g_off), false;
    if (!g_cfg.story_follow) return std::snprintf(msg, cap, "story follow is off (story_follow=0)"), op == 0;
    switch (op) {
        case 0: {
            if (g_role == 1) {
                const StoryHost& h = g_sh;
                std::snprintf(msg, cap,
                              "host: story follow %s; world #%u; %s%s; target 0x%08X (%d changes); queued %s; last offer #%u; last read episode %d, %d "
                              "completed, done crc 0x%08X%s",
                              h.ready == 1 ? "on" : h.ready == 0 ? "OFF (byte check)" : "not checked yet", h.world, h.trig.have_base ? "" : "no baseline, ",
                              h.trig.armed ? "ARMED" : "idle", h.trig.target, h.trig.changes,
                              h.trig.queued ? (h.trig.q_type == 4 ? "autosave" : h.trig.q_type == 2 ? "quicksave" : "manualsave") : "none", h.last_offer, h.last.episode,
                              h.last.completed_count, h.last.done_crc, h.salt ? " (test: faked)" : "");
                // round 39 (G42): its own line (the action's reply is short)
                Log("[coop] story follow: host: follow save %s%s (%d request(s), %d refused; this wait: %d order edge(s))",
                    !g_cfg.story_follow_quicksave ? "off (story_follow_quicksave=0)" : h.fs_off ? "OFF (this run)" : h.fs.pending ? "WAITING" : "idle",
                    h.fs.posted_ms > 0 ? ", a request of ours in the game's hands" : "", h.fs.posts, h.fs.refusals, h.fs.edges);
                // round 39 (G44): the world progress (its own line)
                char pb[200];
                if (h.have_prog) sr::FormatProgress(h.prog, pb, sizeof(pb));
                else std::snprintf(pb, sizeof(pb), "%s", g_cfg.story_progress_gap_s <= 0 ? "not followed (story_progress_gap_s=0)" : "not read yet");
                Log("[coop] story follow: host: world progress %s; %s; min gap %d s", pb,
                    rules::StoryLow(h.trig) ? "a low-priority follow ARMED" : h.trig.queued && h.trig.q_low ? "a low-priority save QUEUED" : "no low-priority follow",
                    g_cfg.story_progress_gap_s);
            } else {
                const StoryGuest& s = g_sg;
                std::snprintf(msg, cap, "guest: story follow gate %s%s%s%s; loaded world #%u; last verify: %s", s.waiting ? "WAITING for save #" : "idle",
                              s.waiting ? std::to_string(s.counter).c_str() : "", s.reason[0] ? (std::string(" (") + s.reason + ")").c_str() : "",
                              s.waiting && s.count_since > 0 ? "; cap countdown running" : "", g_ts.loaded_counter, s.last[0] ? s.last : "none");
                // round 39 (G43): the gate's combat reason (its own line)
                const std::uint8_t d = ReadDanger();
                Log("[coop] story follow: guest: combat reason %s (combat %d, BT catcher %d); wait cap %d s, countdown %.0f s",
                    g_danger_ok ? "on" : "OFF (byte check)", (d & rules::kStoryCombat) ? 1 : 0, (d & rules::kStoryCatcher) ? 1 : 0,
                    g_cfg.story_follow_wait_s, rules::kStoryCapCountdownMs / 1000.0);
            }
            Log("[coop] story follow: %s", msg);
            return true;
        }
        case 9: {
            if (!automation::Enabled()) return std::snprintf(msg, cap, "story follow 9: hidden runs only"), false;
            if (g_role != 1) return std::snprintf(msg, cap, "story follow 9: host only"), false;
            if (g_sh.ready != 1) return std::snprintf(msg, cap, "story follow 9: story follow is not on here"), false;
            ++g_sh.fakes;
            g_sh.salt = 0x5A170000u + g_sh.fakes;
            g_sh.next_probe_ms = 0;
            std::snprintf(msg, cap, "test: a fake story change (#%u): the trigger sees the story's key change at the next read; the next save is offered",
                          g_sh.fakes);
            Log("[coop] %s", msg);
            return true;
        }
        default: break;
    }
    return std::snprintf(msg, cap, "story_follow: 0 status, 9 a fake story change (hidden runs, host)"), false;
}

}  // namespace st::coop

namespace st::game {
bool CoopSessionCommand(int op, const double (&v)[3], char* msg, std::size_t cap) noexcept { return coop::Command(op, v, msg, cap); }
}  // namespace st::game
