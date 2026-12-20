// Story jump tools (docs/dev-tools.md "Story jump tools"): jumps inside one loaded world for story-sync testing, all on a
// sandboxed save only (storyrules::DecideJump): save here as a new story point, jump to another area (WW1, WW2, Vietnam,
// the Beach, ...) and back, log / go to / start an order (and, lab tier, complete or fail it), set the episode, the census
// of the loaded demo scenes and play one, play a movie of ds/movies/movie_list.
//
// Threads: Tick and Command on the game thread (story::Tick, the debug actions); GetView on any thread. Every game address
// is byte-checked on the first use (kSites in story_jump.cpp); a failed check turns only its tool off, with one log line
// ("[story] jump byte check FAILED: <site>") and the reason on the page. Every game call is SEH-wrapped (seh_guard is in
// first) and made behind the world gate after every pointer was checked.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "story_rules.hpp"

namespace st::storyjump {

// Bootstrap thread: story_lab (session.ini, default 0) for the lab tier outside hidden runs. No hooks.
void Install(const Config& cfg) noexcept;
// story::Tick (game thread, every tick while the dev tools are on): the byte checks (once), the pending saves / jumps /
// orders / cutscenes / movies, the page's view (2 Hz).
void Tick(double now_ms, const devrules::Session& session) noexcept;

// The debug actions (docs/debug-actions.md "Story tools"):
//   story_save    [type]   1 manual (default) / 4 autosave: a save of this world now, once it stands 3 s
//   story_area    area     jump to that area at its own start; -1 back to the area and pose before the jump; -2 log
//   story_order   op N     0 log Order N, 5 go to its order point, 1 start; lab: 2 [N] complete the running one, 4 N fail
//   story_episode E        SetEpisode(E) (facts only)
//   story_cut     op row   0 census of the loaded scenes, 1 row play demo scene `row`, 2 stop it, 3 restore Sam, 4 row log,
//                          5 row go; issue #2 r5 stage 1: 6 row probe (read only, both roles: every Scene of the row, its ancestor
//                          chain, the facts of its conditions with this game's values, "mirror would" / "force would"), 7 row [1]
//                          force (the Scene condition-cache override, route R2's core, then 1's watch; [1] even if AlreadyPlaying;
//                          sandbox tier; the guest: lab tier in a hidden run only)
//   story_fact    op i v   issue #2 r5 stage 1: 0 the mirror allow-list with this game's values (read only), 1 i v set allow-list
//                          fact i (host / solo: sandbox tier; the guest: lab tier in a hidden run only), 2 i one fact
//   story_movie   row      play movie `row` of the catalogue
//   story_order_id op id   round 35 S2: a mission by its id (0 log, 5 go to its order point, 1 start; never complete / fail;
//                          never on the guest; the same gates as story_order 1; never sets the episode)
//   story_area    area p   round 35 rematch: p an arrival preset (storyrules::ArrivalPresetPoint; 1 b01 on the Beach); 0 none
//   story_scene   op id    round 35 rematch: a mission's large scene (ActivateMissionLargeScene 0x1433C7010): 0 log, 1 on,
//                          2 off; then a 1 Hz watch for 60 s (BossBattle, the order's attempt / state, the scene fact, running).
//                          Never on the guest; every op sandbox tier; 1 / 2 only 615 / 20615 / 20610: on only inside the
//                          mission's running order in its area with BossBattle, off never in a cutscene, an order or a fight
enum class Op : std::uint8_t { save, area, order, episode, cut, movie, order_id, scene, fact };
bool Command(Op op, const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Round 32 E, section follow into a flashback (scene_sync.cpp, the guest of a host-held save session only: its saves are
// always sandboxed). The game never saves in areas 500 / 510 / 520 (its save refusal 0x40, 0x142630260), so the guest takes
// the host's area change itself: story_area's jump (RequestAreaChange at the area's arrival point; -1 back to the pose
// before it) without the dev tools' tier gate (the caller's), behind the same world gate and byte checks. Game thread.
bool FollowArea(int area, char* msg, std::size_t cap) noexcept;
// Round 33 S2, the guest follows the host into every area (scene_sync.cpp AreaFollowTick): the same area change as FollowArea
// (same world gate, byte checks, Accept press and stand tick; area >= 0) but landing at a given pose instead of the area's
// arrival point: `pos` / `yaw` the host's own (Z up), the arrival transform scenerules::FollowTransform of it (1 m behind the
// host, 1 m up, turned its way). pos nullptr: FollowArea. Game thread.
bool FollowAreaAt(int area, const double pos[3], float yaw, char* msg, std::size_t cap) noexcept;
// Round 35 S0 (scene_sync.cpp, the guest down in a section for 20 s: KnotSpace / PlayerDied, which game::PlacementGate refuses):
// FollowAreaAt (pos nullptr: FollowArea) with the world gate's Sam step skipped; every other gate (a load, busy, the area
// manager mid-change, a cutscene) and byte check stays. Game thread.
bool FollowAreaForced(int area, const double pos[3], float yaw, char* msg, std::size_t cap) noexcept;
// Round 41 (M7 G58, scene_sync.cpp AreaFollowTick): the same area change as FollowAreaAt, landing at an exact arrival
// transform (`pos` Z up, `rot` Col0 Col1 Col2: beside the host's vehicle, a facility, Frange's start) named `label` in the
// log; `forced` as FollowAreaForced (the world gate without its Sam step). The pose is checked (finite, |pos| < 1e6, |rot| <=
// 1). Game thread.
bool FollowAreaAtPose(int area, const double pos[3], const float rot[9], const char* label, bool forced, char* msg,
                      std::size_t cap) noexcept;
// Every tick (scene_sync, cut_follow; game thread): the jump's own steps (the loading screen's Accept, the arrival) and a
// followed cutscene's watch (its play fact back, its end) when the dev tools' Tick does not run them this frame. Once a frame.
void FollowTick(double now_ms) noexcept;
bool FollowBusy() noexcept;  // a jump is under way (requested, not yet standing 3 s in the new area)
// The byte checks of every story_jump address now (once a run; Tick and the commands run them too). cut_follow.cpp's Install
// calls it first: its MinHook detours patch two of the same prologues (DSNotifyStartSequence 0x1433CA200, the network Start
// 0x1424E8520), which must be checked unpatched. Bootstrap thread.
void CheckNow() noexcept;
// Round 33 S3, the host of a cut follow session (cut_follow.cpp, game thread): 4 Hz, the catalogued demo networks' play facts;
// a 0 -> 1 set by the mission while its network waits is reported as cutfollow::NoteFactStart. Read only.
void HostWatchPlayFacts(double now_ms) noexcept;
// GitHub issue #2, the guest's cut relay (cut_follow.cpp): the same 4 Hz watch on the guest (its NoteFactStart is the host's
// only), and after each pass the armed table: the watched play facts that read 0 while their network waits in its loop (no
// boss-fight row, not the mod's own run). publish false (the hold gate shut), a load or an unreadable registry: the table empty.
// Game thread.
void GuestWatchPlayFacts(double now_ms, bool publish) noexcept;
// Any thread, the bool set detour: `fact` is in the armed table (atomics only: no game memory read, no FactDatabase call).
bool PlayFactArmed(std::uintptr_t fact) noexcept;
// Game thread: the watched instance and catalogue row of play fact `fact` (false: not watched now).
bool ArmedFactOf(std::uintptr_t fact, std::uintptr_t* inst, int* row) noexcept;
// Game thread: `fact` leaves the armed table now (a held set released or dropped; the next pass arms it again only while it
// still reads 0 with its network waiting).
void DisarmFact(std::uintptr_t fact) noexcept;
// Any thread: this thread is inside one of the mod's own bool sets (story_jump's FactSet / FactRestore): the detour passes it.
bool ModSetting() noexcept;
// The play fact step's byte checks passed (the checks run now if they have not; bootstrap or game thread).
bool PlayFactStepOk() noexcept;
// GitHub issue #2 r5 stage 4, the fact mirror's game calls (cut_mirror.cpp; game thread unless said). Allow-list index `idx`
// (storycat::kMirrorFacts) in this world: its fact pointer from the condition walk (cutmirror::ResolveList), re-validated
// (vtable + GUID) right before every get / set (critic C2). MirrorGet: 1 read (*v), 0 not resolved here / stale, -1 the get
// faulted (the fact tools go off: FactDbFaulted), -2 off (a byte check). MirrorSet: the game's own setter (bool 0x141AFD260 /
// int 0x141AFCE50) marked as the mirror's (MirrorSetting), 1 set, 0 not resolved / stale / not a bool value, -1 faulted (the
// fact tools and so the mirror go off for the session), -2 off. MirrorCallsOk: the byte checks they need (and no fault).
bool MirrorCallsOk(bool ints) noexcept;
int MirrorGet(int idx, std::int32_t* v) noexcept;
int MirrorSet(int idx, std::int32_t v) noexcept;
// Any thread (the bool set detour): the fact a mirror set is setting on this thread now (0: none). The detour passes exactly
// that pointer; a listener's nested set of an armed play fact inside it is held and marked as the mirror's (critic C16).
std::uintptr_t MirrorSetting() noexcept;
// The world gate with a cutscene and Sam allowed (not at the title, a player, nothing loading, no save / load, the area manager
// idle). nullptr: free.
const char* MirrorWorldGate() noexcept;
// Demo row `row`'s root network here (read only): -1 the registry unreadable, 0 absent or idle, 1 an AutoStart network in its
// wait loop (this game plays no cutscene), 2 it runs.
int RowNetState(int row) noexcept;
// The Global fact context's GUID (0x1448887B0, relocated): every play fact lives in that store; a set of the same fact with
// another context (the mission scene's, the goals') writes another store and is not what a demo network waits for.
std::uintptr_t GlobalFactCtx() noexcept;
// Game thread: `inst` is still in the network registry.
bool NetInRegistry(std::uintptr_t inst) noexcept;
// GitHub issue #2 stage 1 (log only; game thread): one "[scene] <who> scene fields" line for demo row `row`'s Scene (its
// origin, radius, condition +0x258 / +0x260, activated +0x29C, content +0x2E8, forced +0x330) and the row's play fact and
// AlreadyPlaying values. Two byte checks gate the read; when one failed, one line says the fields are not read.
void LogSceneFields(int row, const char* who) noexcept;
// Round 33 S3, the guest plays the host's cutscene (cut_follow.cpp, on the host's CUTPLAN; no dev-tools tier gate, the same
// world gate and byte checks as story_cut): finds the sequence network `net` in this game's registry [0x147BD3050] by GUID and
// starts it the way the host did. A network in its wait loop with a non-zero `play`: that play fact set (back 1 s after the
// network leaves its wait node, as story_cut 1's fact path); an idle network: DSNotifyStartSequence, then its Start. Then the
// run is watched (FollowTick) until the network is idle or gone; the guest stays where the cutscene leaves it.
// started: `how` names the way ("play fact <guid>" / "idle start"), msg the result; wait: not now (the network is not here
// yet, the world gate, the game's cutscene refusal; the caller retries); refused: never for this plan (msg why). Game thread.
enum class CutStart : std::uint8_t { started, wait, refused };
// GitHub issue #2: the guest's held play fact set (cut_follow.cpp's bool set detour kept her mission's call back): the call's
// own arguments, the network instance, and the original bool set (the detour's trampoline). FollowCutscene with `held` makes
// that call instead of its own fact set (no restore after it: her mission asked for the fact), with the world gate's cutscene
// step skipped (her own in-game cutscene may still run before the demo).
struct HeldSet {
    std::uintptr_t db = 0, ctx = 0, fact = 0, inst = 0;
    void (*call)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint8_t) = nullptr;
};
// Game thread: makes a held set (its own call, with the static Global GUID), reads the fact back and, if it still reads 0,
// makes the mod's own Global set too (`global_too`). False: a call faulted. `before` / `after`: 0 / 1, -1 unread.
bool MakeHeldSet(const HeldSet& h, int* before, int* after, bool* global_too) noexcept;
// Round 19 (B2, cut_stall_rescue): why a `wait` came (ww, optional): WorldGate's "a cutscene is playing" (cut_playing), "the last
// followed cutscene is still being watched" (watch_busy), any other (other); none for started / refused.
enum class CutWaitWhy : std::uint8_t { none, cut_playing, watch_busy, other };
CutStart FollowCutscene(double now_ms, const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], char* how, std::size_t how_cap, char* msg,
                        std::size_t cap, const HeldSet* held = nullptr, CutWaitWhy* ww = nullptr) noexcept;
bool FollowCutsceneRunning() noexcept;  // the FollowCutscene run is still watched
// Round 18 (B1, cut_dead_escape; docs/coop-session.md "The dead copy (r18)"; game thread). The game's Cutscene / InGameCutscene
// request maps ([DSMissionSystem] +8 +0x70 / +0xB0: open-addressing hash maps of u32 ids with a u16 refcount; story_jump.cpp
// kReqDrop), read with mem::Read only. ok: a consistent read of at most 16 ids (more: `more`, not ok).
struct ReqSet {
    std::uint32_t id[16] = {};
    std::uint16_t ref[16] = {};  // 0 = one holder
    int n = 0, count = 0, cap = 0;
    bool ok = false, more = false;
};
struct ReqSnap {
    bool read = false;  // the byte checks passed and both maps were asked
    ReqSet cut, ingame;
};
// Her followed copy (FollowCutscene's run): running, else the last one's record kept past its end (any false: none yet).
struct FollowCopy {
    bool any = false, running = false;
    double started_ms = 0, end_ms = 0;
    bool bound = false, root_seen = false, gs_seen = false, fact_moved = false, registered = false;
    std::uint32_t frame_max = 0;
    std::uint32_t inst_id = 0, ent_id = 0;  // her network's instance +0x20 and its entity's +0x20 (the owner candidates)
    std::uintptr_t net = 0;                 // the instance it started on
    int dead_test = 0;
    char how[160] = {};                     // the end text (CutEnd)
    ReqSnap snap;                           // the request maps just before her copy started
};
void SetCutDeadTest(int t) noexcept;      // cut_dead_test (cut_follow.cpp's Install; a hidden run's guest)
bool DeadCallsOk() noexcept;              // the request maps' byte checks (kFDead) and the cut tools' (kFCut), no fault since
ReqSnap ReadRequests() noexcept;
// The registered network owning request `id` (1 its instance +0x20, 2 its entity's +0x20; 0 none; -1 the registry unreadable);
// `excl` (her own followed copy's instance) is never an owner. guid: the owner's network GUID.
int ReqOwner(std::uint32_t id, std::uintptr_t excl, std::uint8_t (&guid)[16]) noexcept;
FollowCopy FollowCopyView() noexcept;
// Ends her followed copy's watch now (CutEnd "ended (<why>)": its play fact back, the end line). stop: her network is Stopped first
// when it is registered and busy (only for a copy that never played and that the mod's play-fact set moved out of its wait node).
void FollowCopyAbandon(const char* why, bool stop) noexcept;
// The game's own drop (DSNotifyEndSequence / DSNotifyEndInGameCutscene with a stand-in object whose +0x20 is `id`), repeated until
// `id` is gone, at most `max` (and 8) calls, the map re-read after each. Never 0 / 0xDEADBEEF. Returns the calls made; -1 a call
// faulted (the drop goes off for the run); -2 off (a byte check). gone: the id is no longer in the map.
int DropRequest(bool ingame, std::uint32_t id, int max, bool* gone) noexcept;
// Round 19 (B2): cut_req 2 / 3 (hidden runs or dev_tools; game thread). TestRequestRef: the stand-in id's refcount in the
// Cutscene map (0 = one holder), -1 not raised, -2 unread / off. RaiseTestRequest: DSNotifyStartSequence with the stand-in (the
// cut_dead_test raise; the mission system and its +8 read non-zero first). TestRequestId: 0x5354DEAD.
int TestRequestRef() noexcept;
bool RaiseTestRequest(char* msg, std::size_t cap) noexcept;
std::uint32_t TestRequestId() noexcept;
// Review fixes (cut_follow.cpp asks these before it teleports or starts anything; read only, game thread):
// whether network `net` is in this game's registry and startable the way the plan says (present: idle and never started, or
// in its wait loop with a play fact given; never: here but busy / played / its wait loop without a play fact; absent: not
// in the registry; unknown: the registry unreadable). msg: the line's reason.
enum class CutHere : std::uint8_t { present, absent, never, unknown };
CutHere FollowCutsceneHere(const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], char* msg, std::size_t cap) noexcept;
// The scene of the catalogued demo row whose root network is `net` (and play fact `play`, when non-zero): its origin and
// streaming radius when that scene is in this world's scene array. false: no catalogue row, or not in this world (msg why).
// GitHub issue #2 r5 stage 2 (cut_active_gate): with `act`, also the Scene's activation here, and pos / radius then come from
// an activated copy when one is (critic C3: one GUID may name several Scene copies at different places).
struct SceneActivity {
    int active = -1;       // 1 a copy is activated (+0x29C), 0 every copy read and none, -1 unknown (a byte check off, unread)
    int copies = 0;        // Scene copies with the row's GUID in the array
    char parent[96] = {};  // active 0: the first copy's nearest inactive ancestor ("" none, or not read: kFCond off)
    double pos[3] = {};    // the copy chosen (an activated one first)
    float radius = 0;
    char why[96] = {};     // active -1: why
    std::uint32_t streams = 0;  // issue #2 r5 stage 5: the copies' stream state +0x220, 4 bits each (the force step's settle)
};
bool FollowCutsceneScene(const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], double (&pos)[3], double* radius, char* msg, std::size_t cap,
                         SceneActivity* act = nullptr) noexcept;
// The same for demo row `row` (the pull's root or CUTASK row; cut_rows `rows`). Read only, ReadProcessMemory, game thread.
SceneActivity RowSceneActivity(int row, int rows) noexcept;
// GitHub issue #2 r5 stage 5 (cut_force=1; docs/coop-session.md "The Scene override"; game thread, the guest of a co-op save
// session only: the host's world is never written). Route R2 in the follow: demo row `row`'s Scene in this world (a throwaway copy
// of the host's save) forced active by the condition-cache override (story_cut 7's core, cutmirror::SceneForceGate): of its copies
// the one whose streaming focus holds Sam; 1 written only into caches whose condition pointer is non-null (Scene, then its allowed
// parent), then SetForcedActivation. `host_live`: the host's copy of this row plays now (her AlreadyPlaying does not refuse).
// forced: written (msg "activated N ..."); active: already activated, nothing written; wait: not now (Sam out of its streaming
// range, the world gate, another override still held); refused: never for this plan (msg why; nothing written). Every byte is
// kept with its value before; a world change (coop::LocalWorldSerial) forgets them (never written again).
enum class ForceStep : std::uint8_t { forced, active, wait, refused };
ForceStep ForceFollowRow(double now_ms, int row, bool host_live, char* msg, std::size_t cap) noexcept;
bool ForceFollowCallsOk() noexcept;   // the override's byte checks (kFForce and the walk's, the scene fields', the world gate's)
// 4 Hz while held: a cache we wrote that reads 0 again is written 1 again (until ForceFollowEnd). false: no override held (never
// made, forgotten on a world change, or restored).
bool ForceFollowTick(double now_ms) noexcept;
bool ForceFollowWorldGone() noexcept;  // review fix (r5 finding 2): the override was forgotten because its world went (a load, an area change, a new player)
bool ForceFollowHeld() noexcept;      // the follow's override is held (re-asserted, or ended and its caches left for the resync)
bool ForceFollowEnded() noexcept;     // ... and its end was made
int ForceFollowReasserts() noexcept;
// The end (critic C11, cut_follow.cpp decides when): +0x330 back to its saved value (the Scene and its topmost overridden
// ancestor through SetForcedActivation), the re-assert stops; the caches stay for the resync load.
void ForceFollowEnd(const char* why) noexcept;
// Everything back (the caches that still read 1 and +0x330): no network came, the plan was held or replaced, no resync came.
void ForceFollowRestore(const char* why) noexcept;
// How many other catalogued networks of row `row`'s Scene are registered and busy (or row `row`'s own runs); msg names them.
int ForceSceneBusy(int row, char* msg, std::size_t cap) noexcept;
// The last FollowArea / FollowAreaAt was refused by the world gate's Sam step (game::PlacementGate: a ride, a menu, asleep,
// a ground snap): a reason only the player's own input clears (scene_sync's section follow then waits without a hold).
bool FollowRefusedOnSam() noexcept;
// The area of the pose held for the way back (FollowArea(-1): the pose before this world's first jump), -1 none. Game thread.
int FollowOriginArea() noexcept;
// GitHub issue #2 extra D2 (story_lock.cpp, the order mirror), game thread: her copy of order `id` (story_order_id's lookup:
// the main / sub list, the game's info by id) and the story tools' world gate (in a world, nothing loading or saving, the area
// manager idle, no cutscene; Sam's freedom not asked: the start does not move him). false when not read (`why` says why: the
// byte checks, not in a world, the info lookup faulted).
struct MirrorOrder {
    bool read = false;
    bool listed = false;           // in the main / sub list (its Order No.)
    bool info = false;             // the game's mission info for the id
    int order = -1;                // Order No. (-1 not listed)
    bool main = false;
    int episode = -1;              // a DSMainMissionResource's episode, -1 none
    int point_area = -1;           // its order point's area, -1 no order point
    std::uint8_t order_state = 0;  // info +0x2A
    std::uint16_t attempt = 0;     // info +0x2C
    int her_area = -1, her_episode = -1;
    char gate[160] = {};           // the world gate's reason ("" free)
    char why[160] = {};
};
bool MirrorOrderOf(std::uint64_t id, MirrorOrder* out) noexcept;

// What the Dev tools page shows (a copy; published by Tick).
struct View {
    std::uint64_t serial = 0;
    bool checked = false;
    unsigned features = 0;           // the kF* bits whose byte checks passed (story_jump.cpp)
    bool save_ok = false, area_ok = false, order_ok = false, order_lab_ok = false, episode_ok = false, census_ok = false, cut_ok = false,
         movie_ok = false;
    char off[160] = {};              // "story jump: <site>" of the first failed check, "" when all passed
    bool sandbox = false;            // DecideJump sandbox tier
    char sandbox_why[220] = {};
    bool lab = false;                // DecideJump lab tier
    char lab_why[220] = {};
    char gate[160] = {};             // the world gate now ("" = free)
    int area = -1;                   // the area manager's current area
    bool origin_held = false;
    int origin_area = -1;
    char save_line[200] = {};
    char area_line[200] = {};
    char order_line[240] = {};       // the newest story_order result
    char episode_line[160] = {};
    char cut_line[240] = {};
    char movie_line[200] = {};
    int census_scenes = -1;          // -1 no census yet
    std::uint64_t demo_loaded = 0;   // bit r: demo-scene row r was in the newest census
    bool cut_running = false;        // a story_cut play is being watched
    bool cut_restore = false;        // Sam moved > 30 m in our play: story_cut 3 offered
};
View GetView() noexcept;

// Round 38 (G35), the dev faint's loading screen (dev_tools.cpp; the dev faint is a sandbox / hidden-run test switch): when the
// world waits on the loading screen's Accept (gs WaitCloseLoadingScreen bit 41, no load, the screen shown, the session's load
// done, LoadBusy 0), the menu's OnPressAccept, as story_area's jump presses it. 1 pressed, 0 not ready, -1 off (the Accept's
// byte checks failed, or a call faulted: then off for the run). Game thread.
int PressLoadingAccept() noexcept;

// GitHub issue #2 extra D3 (movie_follow.cpp; game thread). The network registry by resource GUID (read only; the cut tools'
// registry check): -1 unreadable or the checks off, else how many instances of `net` are registered, *first the first one's
// words (its busy words idle or not, AutoStart, started, the start request, the current-node hash: a change means it left its
// wait node).
struct NetWords {
    std::uintptr_t inst = 0;
    bool idle = false, started = false, autos = false;
    std::uint8_t req = 0;
    std::uint64_t cur = 0;
};
int FindNet(const std::uint8_t (&net)[16], NetWords* first) noexcept;
// The BooleanFact `fact` that one of network instance `inst`'s BooleanFact nodes reads (vtables and GUID checked; 0 none).
std::uintptr_t NetBoolFact(std::uintptr_t inst, const std::uint8_t (&fact)[16]) noexcept;
// The FactDatabase bool get / set with the Global context (the cut tools' checked calls): get 1 / 0, -1 off or faulted; set
// marked as the mod's own (the guest's bool set detour passes it), false off or faulted.
int BoolFactGet(std::uintptr_t fact) noexcept;
bool BoolFactSet(std::uintptr_t fact, std::uint8_t v) noexcept;

}  // namespace st::storyjump
