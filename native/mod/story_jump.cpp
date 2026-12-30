// Story jump tools, game side. See story_jump.hpp and docs/dev-tools.md "Story jump tools" for the evidence behind every
// address (round 32 static research: the decompiles of the order producers 0x1433B80A0 / 0x1433B82D0 / 0x1433B75E0,
// RequestAreaChange 0x1426368A0 and the area manager's arrival transform, the Scene start / stop 0x14241DEC0..DF40,
// CanStartCutscene 0x1433CB250, PlayMovie 0x143634F70, the StreamingRef copy / release 0x141DDB460 / 0x141DE4320).
#include "story_jump.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "automation.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "cut_follow.hpp"
#include "cut_mirror.hpp"
#include "debug_actions.hpp"
#include "dev_tools.hpp"
#include "game_actions.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "move_fade.hpp"
#include "partner_source.hpp"
#include "room_outfit_rules.hpp"
#include "save_guard.hpp"
#include "scene_rules.hpp"
#include "scene_sync.hpp"
#include "story_catalogue.hpp"
#include "order_relay.hpp"
#include "story_lock.hpp"
#include "story_state.hpp"

namespace st::storyjump {
namespace {
namespace mem = partner::mem;
namespace sr = storyrules;
namespace cat = storycat;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe DC, PE timestamp 1706443442)
constexpr std::uintptr_t kSessionGlobal = 0x147BE6318;  // the game session (RequestAreaChange's first argument; GameMovie at +0x880)
constexpr std::uintptr_t kAreaMgrGlobal = 0x147AE90E8;  // the area manager
constexpr std::uintptr_t kMgrState = 0x28, kMgrArea = 0x48, kMgrPending = 0x4C, kMgrA = 0xA0, kMgrB = 0xA4, kMgrValid = 0xA8, kMgrArrival = 0xA9;
constexpr std::uintptr_t kBusy = 0x1426303B0;           // u8 (session): a save / load queued or the area manager mid-change
constexpr std::uintptr_t kRequestArea = 0x1426368A0;    // u8 (session, i16 area, i32 -1, i32 -1)
constexpr std::uintptr_t kArrivalSet = 0x1432C86C0;     // (mgr, const 0x3C-byte WorldTransform*): +0xA9 = 1, the transform to +0x58
constexpr std::uintptr_t kArrivalClear = 0x1432C7060;   // (mgr): +0xA9 = 0
// orders: DSMissionSystem, its mission database +0xA8, the main / sub list +0x618B0
constexpr std::uintptr_t kMissionSystem = 0x147C0AFF8;
constexpr std::uintptr_t kInfoById = 0x14333B210;       // (MS+0xA8, u64 id, u8 0xFF) -> DSMissionInfo*
constexpr std::uintptr_t kOrderStart = 0x1433B80A0;     // u8 (MS, u64 id, u8 0, u8 0): CanStart, then the start queued (type 1)
constexpr std::uintptr_t kCanStart = 0x1433B0BC0;       // (MS, id, 0): the start's own check (byte-checked, not called)
constexpr std::uintptr_t kOrderSuccess = 0x1433B82D0;   // u8 (MS, u64 id, u8 0, u8 0): attempt 4 / 0x800 only, no pending op; queued (0x10)
constexpr std::uintptr_t kOrderFail = 0x1433B75E0;      // (MS, DSMissionInfo*)
constexpr std::uintptr_t kMsDb = 0xA8, kMsList = 0x618B0;
constexpr std::uintptr_t kResId = 0x38, kResOrder = 0x40, kResCat = 0x44, kResKind = 0x46, kResArea = 0x88, kResOrderPoint = 0xC0, kMainEpisode = 0x1A0;
constexpr std::uintptr_t kPointArea = 0x68, kPointTransform = 0x80;  // DSDeliveryPointInfoResource
constexpr std::uintptr_t kInfoOpen0 = 0x28, kInfoOpen1 = 0x29, kInfoOrderState = 0x2A, kInfoState = 0x2C, kInfoFlags = 0x30;
// the episode: [[[DSMissionSystemResource global] +0x28] +0x1F0] DSMissionGoalsResource, Episodes +0x40 / +0x48
constexpr std::uintptr_t kGoalsHolder = 0x147C0B000;
constexpr std::uintptr_t kSetEpisode = 0x14335F3A0;     // (GGUUID* = &episode resource +8)
constexpr std::uintptr_t kResData = 0x28, kDataGoals = 0x1F0, kEpCount = 0x40, kEpData = 0x48;
// cutscenes: the scene array {.. +0x20 i32 count, +0x28 Scene**}. A Scene (Decima's prefab scene) is only a container: +0x98
// ObjectUUID, +0x29A started, +0x29B content instantiated, +0x29C activated (computed: started, the ActivateCondition, the
// parent), +0x2EA start requested, +0x2EB stop requested, +0x330 forced activation (0 / 1 active / 2 inactive; streaming
// only), +0x300 / +0x308 its entity list (24-byte entries, entity = *entry - 0x20; read only). The cutscene itself is played by
// a SequenceNetworkInstance inside it. Run 20261128-121454: Scene Start on a started scene is a no-op (correctly), and Scene
// Stop would tear a scene the game started down; neither is called any more.
constexpr std::uintptr_t kSceneArrayGlobal = 0x147BC9218;
constexpr std::uintptr_t kCanStartCut = 0x1433CB250;    // u8 (): the gs mask 0x40008062240 clear and the phase
constexpr std::uintptr_t kGsGlobal = 0x147BF6E88;
constexpr std::uintptr_t kSceneGuid = 0x98, kSceneStarted = 0x29A, kSceneLoaded = 0x29B, kSceneActivated = 0x29C, kSceneStartReq = 0x2EA,
                         kSceneStopReq = 0x2EB, kSceneForcedFlag = 0x330, kSceneEntN = 0x300, kSceneEnts = 0x308;
// The streaming side (the per-scene update 0x142405610): +0x208 AutoStart, +0x220 stream state (0 unloaded, 1 streaming, 2
// placed), +0x22C ActivationRadius, +0x298 enabled, +0x2E8 content (3 idle, 0 spawning, 1 spawned, 2 destroying), +0x331
// resource (0 none, 1 loading, 2 loaded, 3 releasing). +0x29C "activated" ignores the radius: a demo scene far from Sam is
// activated with no content (run 20261128-133343: cs02_s00850's network was not in the registry). SetForcedActivation(scene, 1)
// skips the radius and the enabled flag in the streaming gate, so the content (the network's entity) spawns; the value saved
// before is put back at the end (0: the scene unloads again out of range, its started flag kept). Scene Stop is never called
// (it would un-start an AutoStart demo scene for good).
constexpr std::uintptr_t kSceneForced = 0x14241DEC0;  // (scene, u8): +0x330 = v, then UpdateActivation 0x14241C790
constexpr std::uintptr_t kSceneAutoStart = 0x208, kSceneStream = 0x220, kSceneRadius = 0x22C, kSceneEnabled = 0x298, kSceneContent = 0x2E8,
                         kSceneRes = 0x331;
// Only scenes the streaming manager ticks get that gate: the ones its spatial tree returns near the streaming focus (a box of
// the ActivationRadius + 160 m around the scene's origin, +0x20 / +0x28 / +0x30 doubles: RegisterScene 0x1424161B0) and its
// carry-over set (scenes already streaming). A far scene is never ticked, so forcing it does nothing (run 20261128-142701).
// story_cut 5 takes Sam to the origin instead (the game then streams the scene itself); nothing is written to the manager.
constexpr std::uintptr_t kScenePos = 0x20;
constexpr double kStreamMargin = 160;
// The SequenceNetworkInstance registry [0x147BD3050] {i32 n, Instance** +8, SRW lock +0x10} (its add 0x1424E8930). Instance
// +0x50 the SequenceNetworkResource (GUID +8, AutoStart +0x60, gated +0x65), +0xC8 its entity, +0x68 (i32) / +0xD8 / +0xE0 all
// zero while idle, +0x1A7 start request, +0x1F1 has started. The network update 0x1424E7CE0 starts the root sequence on the
// request (a gated one only when the gate 0x142E1FC20 says so).
constexpr std::uintptr_t kNetRegGlobal = 0x147BD3050;
constexpr std::uintptr_t kNetStart = 0x1424E8520;        // (inst): idle only: +0x1A7 = 1, +0x1F1 = 0, wakes the entity
constexpr std::uintptr_t kNetStop = 0x1424E8570;         // (inst)
constexpr std::uintptr_t kNetGate = 0x142E1FC20;         // u8 (): a gated network may start now
constexpr std::uintptr_t kNotifyStartSeq = 0x1433CA200;  // DSNotifyStartSequence(obj, flags): the gs 0x40 request (obj null: id 0xDEADBEEF)
constexpr std::uintptr_t kNotifyEndSeq = 0x1433CA170;    // DSNotifyEndSequence(obj): drops it
// Round 18 (B1, the dead-copy escape; docs/coop-session.md "The dead copy (r18)"; Ghidra, read only). The request maps at
// [DSMissionSystem 0x147C0AFF8] +8 +0x70 (Cutscene, the set's kind +0x18 = 0x40) and +0xB0 (InGameCutscene, 0x80000) are open-
// addressing (Robin Hood) hash maps: +0 the 16-byte entry array, +8 i32 the live count, +0xC i32 the capacity (a power of two),
// +0x10 an SRW lock, +0x18 u64 the kind, +0x38 a dirty byte. Entry: +0 u32 crc32(id) | 0x80000000 (0 = an empty slot), +4 u32 the
// id (the key: the request object's +0x20), +8 u16 the refcount (0 = one holder), +0xC u32 the add's flags. The drop 0x1433B68F0
// (map, id): found -> refcount 0 (or id 0x613CF446): the entry removed, else refcount - 1; an id not in the map: nothing. The
// thunks DSNotifyEndSequence 0x1433CA170 (+0x70) / DSNotifyEndInGameCutscene 0x1433CA140 (+0xB0) read the global and its +8
// unchecked (only the object pointer is): both are read non-zero first. The starts 0x1433CA200 / 0x1433CA1B0 jump to the add
// 0x14339B810 (map, id, flags), whose kind compare at 0x14339B8DF names the Cutscene set.
constexpr std::uintptr_t kReqDrop = 0x1433B68F0, kReqFind = 0x1422E80F0, kReqAdd = 0x14339B810, kNotifyEndInGame = 0x1433CA140;
constexpr std::uintptr_t kReqCut = 0x70, kReqInGame = 0xB0;
constexpr std::uint32_t kReqNullId = 0xDEADBEEFu, kDeadTestId = 0x5354DEADu;
constexpr std::uintptr_t kNetRes = 0x50, kNetEnt = 0xC8, kNetBusyA = 0x68, kNetBusyB = 0xD8, kNetBusyC = 0xE0, kNetStartReq = 0x1A7, kNetStarted = 0x1F1;
constexpr std::uintptr_t kNetResGuid = 0x8, kNetResAuto = 0x60, kNetResGated = 0x65;
// The play fact. Most demo networks AutoStart into a looping Wait_Sequence whose InterruptHandler (or InterruptNode) leads to
// a SequenceNetworkBooleanFactNode: false loops back to the wait, true runs on into the cutscene. The node polls the fact on
// each network update (0x1424EDE40), so one set is enough. The fact is found in the resource's Nodes array (+0x28 u32 count,
// +0x30 Node**): a node with the BooleanFact node vtable, its Fact (+0x20) a BooleanFact (vtable 0x143BBAF58) whose ObjectUUID
// (+8) is the catalogue's play fact. Every play fact is a Global one: the FactDatabase [0x145794720] bool setter 0x141AFD260
// (db, ctx GUID*, fact, u8) with the Global context GUID 0x1448887B0 (the game's own call at 0x1426168DB does exactly this),
// the getter 0x141AFCC10 (db, ctx, fact) for the value before. Not the goals context 0x144DD9600 (another store).
constexpr std::uintptr_t kFactDbGlobal = 0x145794720, kBoolSet = 0x141AFD260, kBoolGet = 0x141AFCC10, kGlobalCtx = 0x1448887B0,
                         kGlobalCtxGetter = 0x141B0A700, kBoolNodeVt = 0x143D3FAC0, kBoolFactVt = 0x143BBAF58;
constexpr std::uintptr_t kNetResNodesN = 0x28, kNetResNodes = 0x30, kBoolNodeFact = 0x20, kFactPersistent = 0x28, kFactDefault = 0x30, kNetCur = 0x70;
// movies: PlayMovie(GameMovie = session +0x880, MovieResource*), the resource through a StreamingRef
constexpr std::uintptr_t kPlayMovie = 0x143634F70;
constexpr std::uintptr_t kGameMovie = 0x880;
constexpr std::uintptr_t kRefCopy = 0x141DDB460;        // (dst field*, src field*): register (manager vt+0x10) and request the load
constexpr std::uintptr_t kRefRelease = 0x141DE4320;     // (field*): unload request, unregister
constexpr std::uintptr_t kRefRegister = 0x141DE3F30;    // the manager's vt+0x10
constexpr std::uintptr_t kMgrVtable = 0x143C1DEC8;      // the streaming manager's vtable
constexpr std::uintptr_t kStrCtor = 0x14190AA00, kStrDtor = 0x14190AD20;
constexpr std::uintptr_t kEntResRef = 0x58, kEntPos = 0xC8;  // the local player's resource StreamingRef; WorldTransform (pos doubles, rot floats)
constexpr std::size_t kTransformBytes = 0x3C;
// DSGameState bits
constexpr std::uint64_t kGsCutscene = 0x40, kGsMovie = 0x40000, kGsAreaChange = 0x20000000;
// The loading screen after an in-session area change waits for the player's Accept (run 20261128-120559: the switch finished,
// gs held Setup | SystemPause | WaitCloseLoadingScreen bit 41, i.e. EDSGameStateForScript2 0x400). The menu's OnPressAccept
// 0x143258EB0 clears bit 41 and unpauses (SetWaitCloseLoadingScreen 0x142DCF960(gs, 0)) when LoadBusy(ls) == 0.
constexpr std::uintptr_t kOnPressAccept = 0x143258EB0, kLoadBusy = 0x14324EE40, kUiRootGetter = 0x1430125A0, kUiRootGlobal = 0x147C00128;
constexpr std::uintptr_t kUiLoadingScreen = 0x2C8;       // ls = [UI root] + 0x2C8; ls +0x18 shown
constexpr std::uintptr_t kSessionLoadPending = 0x44C;    // session +0x44C (the wait node's check)
constexpr std::uint64_t kGsLoading = 0x400000, kGsWaitCloseLs = 1ull << 41;
// Round 35 rematch, story_scene: a mission's large scene. ActivateMissionLargeScene 0x1433C7010(const GGUUID* mission, u8 on)
// (the export 0x1433C98E0 jumps there): res = 0x14333B970(MS+0xA8, uuid) (the game's mission-by-GUID hash lookup; res +0x38
// the mission id); then, only when vt+0x148 (SceneActivationFact) != vt+0x150 (SceneUnloadingFact), the LargeScene GUID
// (*vt+0x158) is not zero and the activation fact is not null: the bool set 0x141AFD260([0x145794720], &0x144DD95F0, act, on)
// and, with an unloading fact, the same with !on. 0x144DD95F0 is the DSMissionSceneContext GUID (182b9aef-6257-af4d-9840-
// e1f426c1a1c2), not the Global one. IsRunningMissionLargeScene 0x1433CFCE0(uuid): 0x1433A84B0([MS+8], 1, *vt+0x158) +0x2E8
// == 1. The three virtuals are const getters the game itself calls on the same resource here (called only when the slot
// points into .text).
constexpr std::uintptr_t kActivateScene = 0x1433C7010, kSceneRunning = 0x1433CFCE0, kResByGuid = 0x14333B970, kSceneCtx = 0x144DD95F0;
constexpr std::uintptr_t kVtSceneFact = 0x148, kVtSceneUnload = 0x150, kVtLargeScene = 0x158, kResGuid = 0x8;
// 0x1433A84B0(q = [MS+8], 1, guid) starts with 0x1433A6F30(q, 1), which FILLS q+0x30 (a count, then the array at +0x38) from
// the scene list [0x147BC9218] when the count is 0: a lazy cache the game rebuilds itself (0x1433AFDE0 / 0x1433B9B40). The
// log reads IsRunning only when that count is already nonzero, so story_scene never runs the fill.
constexpr std::uintptr_t kSceneEntry = 0x1433A84B0, kSceneListFill = 0x1433A6F30, kMsScenes = 0x8, kSceneList1 = 0x30;
constexpr std::uint64_t kGsBossBattle = 1ull << 15, kGsHiggsFight = 1ull << 34;
// GitHub issue #2 r5 stage 1 (cut_mirror.hpp, story_cut 6 / 7, story_fact): the Scene condition walk (by exact vtable: each
// vtable's +0x68 slot must hold its checked fact collector, each fact vtable's +0x98 its checked listener notify), the
// IntegerFact get 0x141AFC710 (db, ctx GUID*, IntegerFact*) -> i32 (the fact's DefaultValue +0x30 when the store has none) and
// set 0x141AFCE50 (db, ctx GUID*, IntegerFact*, i32: the listeners notified synchronously through vt+0x98 under db+0x30), and
// the Scene condition-cache override's own code (UpdateActivation 0x14241C790: started, enabled, forced != 2, the streaming
// cache, the relation 0x14240F870, the parent's +0x29C; its recursion into the +0x1F0 children 0x14241C885).
constexpr std::uintptr_t kIntGet = 0x141AFC710, kIntSet = 0x141AFCE50;
constexpr std::uintptr_t kVtGraphCond = 0x143BBAB20, kVtBoolCond = 0x143BBA630, kVtIntCond = 0x143BBA958, kVtEnumCond = 0x143BBA718,
                         kVtAndCond = 0x143BBA360, kVtOrCond = 0x143BBA538, kIntFactVt = 0x143BB97E0;
constexpr std::uintptr_t kGraphCollect = 0x141AF87E0, kLeafCollect = 0x141AF7590, kListCollect = 0x141AF6800, kBoolNotify = 0x141AF96B0,
                         kIntNotify = 0x141AF5A00, kUpdateActivation = 0x14241C790;

enum Feature : unsigned {
    kFGate = 1u << 0,      // the world gate: busy predicate, the area manager global
    kFSave = 1u << 1,
    kFArea = 1u << 2,
    kFOrder = 1u << 3,     // log, go to, start
    kFOrderLab = 1u << 4,  // complete
    kFOrderFail = 1u << 5,
    kFEpisode = 1u << 6,
    kFCensus = 1u << 7,
    kFCut = 1u << 8,       // play / stop / restore
    kFMovie = 1u << 9,
    kFAccept = 1u << 10,   // the area jump presses the loading screen's Accept
    kFCutFact = 1u << 11,  // story_cut sets an AutoStart network's play fact (the FactDatabase bool setter)
    kFScene = 1u << 12,    // round 35 rematch: story_scene (ActivateMissionLargeScene, IsRunningMissionLargeScene, the bool get)
    kFSceneFields = 1u << 13,  // GitHub issue #2 stage 1: LogSceneFields (read only: a demo row's Scene fields at a cut's root)
    kFCond = 1u << 14,      // issue #2 r5 stage 1: the Scene condition walk (cut_mirror.hpp) and the widened scene fields (read only)
    kFIntFact = 1u << 15,   // issue #2 r5 stage 1: the IntegerFact get / set (story_fact; its own bit: a miss leaves the bool play fact on)
    kFForce = 1u << 16,     // issue #2 r5 stage 1: story_cut 7, the Scene condition-cache override (route R2's core)
    kFDead = 1u << 17,      // round 18 (B1): the request maps' reads and the dead-copy drop (with kFCut)
};
constexpr unsigned kFWrites =
    kFSave | kFArea | kFOrder | kFOrderLab | kFOrderFail | kFEpisode | kFCut | kFMovie | kFAccept | kFCutFact | kFScene | kFIntFact | kFForce;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned features;
};
// clang-format off
constexpr Site kSites[] = {
    {kBusy, "48 83 EC 28 48 81 C1 A0 02 00 00 E8 ?? ?? ?? ?? 84 C0 75 1C", "busy predicate 0x1426303B0", kFWrites},
    {kRequestArea, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 05 ?? ?? ?? ??", "RequestAreaChange 0x1426368A0", kFArea},
    {kArrivalSet, "C6 81 A9 00 00 00 01 C5 F8 10 02 C5 F8 11 41 58 C5 FB 10 4A 10 C5 FB 11 49 68", "arrival transform set 0x1432C86C0", kFArea},
    {kArrivalClear, "48 83 EC 68 C6 81 A9 00 00 00 00 48 8D 54 24 30", "arrival transform clear 0x1432C7060", kFArea},
    {kInfoById, "48 89 5C 24 18 57 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 38 48 89 54 24 30 41 0F",
     "mission info by id 0x14333B210", kFOrder | kFOrderLab | kFOrderFail},
    {kOrderStart, "40 53 56 41 56 41 57 48 83 EC 48 45 0F B6 F8 45 0F B6 F1 45 33 C0 48 8B DA 48 8B F1 E8 ?? ?? ?? ??", "order start 0x1433B80A0", kFOrder},
    {kCanStart, "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC B0 01 00 00", "order CanStart 0x1433B0BC0", kFOrder},
    {kOrderSuccess, "40 53 55 41 54 41 56 41 57 48 83 EC 40 45 0F B6 F8 48 8B E9 48 81 C1 A8 00 00 00 41 B0 FF 45 0F B6 E1 48 8B DA E8 ?? ?? ?? ??",
     "order success 0x1433B82D0", kFOrderLab},
    {kOrderFail, "48 89 5C 24 18 56 48 83 EC 30 48 8B F1 48 85 D2 0F 84 ?? ?? ?? ?? 48 8B 5A 38 48 8B D3 E8 ?? ?? ?? ?? 84 C0", "order fail 0x1433B75E0",
     kFOrderFail},
    {kSetEpisode, "48 89 74 24 10 57 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 33 F6 4C 8B D1 44 8B C6 48 8B 50 28 48 8B BA F0 01 00 00 48 63 47 40",
     "SetEpisode 0x14335F3A0", kFEpisode},
    // GitHub issue #2 stage 1 (LogSceneFields, read only): the Scene fields it logs, as the game's own code uses them. The
    // content test (cmp byte [rcx+0x2E8], 1; je) and UpdateActivation 0x14241C790's condition step (cmp qword [rcx+0x258], 0;
    // je; cmp byte [rcx+0x260], 0; jne; mov byte [rcx+0x29C], 0): the condition object, its cached result, the activated flag.
    {0x14240F8DE, "80 B9 E8 02 00 00 01 74 6F", "the Scene content test (+0x2E8 == 1) 0x14240F8DE", kFSceneFields},
    {0x14241C7E7, "48 83 B9 58 02 00 00 00 74 12 80 B9 60 02 00 00 00 75 09 C6 81 9C 02 00 00 00",
     "Scene UpdateActivation's condition (+0x258), its result (+0x260) and activated (+0x29C) 0x14241C7E7", kFSceneFields | kFForce},
    // issue #2 r5 stage 1, the condition walk (kFCond, read only): the collectors whose loops the walk repeats, the Scene's three
    // condition pointers as the game copies them from its resource and registers their listeners, the listener notify that
    // writes their caches, the relation and the spawn predicate (the +8 == 3 shutdown test), the fact classes' notifies.
    {kGraphCollect, "40 55 41 56 41 57 48 83 EC 30 45 33 FF 4C 8B F2 4C 89 3A 48 8B E9 4C 89 7A 08 4C 8B 41 30 4D 85 C0 0F 84 FA 00 00 00 49 8B 80 98 00 00 00",
     "the graph condition's fact collect 0x141AF87E0 (program +0x30, its node +0x98)", kFCond},
    {kGraphCollect + 0x50, "49 8B 90 98 00 00 00 48 8B 42 48 48 63 0C 30 48 6B C1 68 48 03 42 28 48 8B 58 38 48 85 DB 75 04 48 8B 58 30",
     "its loop: indices +0x48, parameters +0x28 (0x68 each), the fact +0x38 else +0x30 (0x141AF8830)", kFCond},
    {kLeafCollect, "40 53 48 83 EC 30 48 8B DA 45 33 C9 33 D2 48 89 54 24 20 48 89 13 48 89 53 08", "the Bool / Int condition's fact collect 0x141AF7590 (fact +0x30)", kFCond},
    {kListCollect, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 33 ED 48 8B FA 48 89 2A 48 89 6A 08 48 8B 59 38 48 63 41 30",
     "the And / Or condition's collect 0x141AF6800 (array +0x38, count +0x30)", kFCond},
    {0x142404F09, "48 8B 86 40 01 00 00 48 89 87 58 02 00 00", "the Scene's StreamingCondition copied to +0x258 0x142404F09", kFCond},
    {0x142404F3E, "48 8B 86 48 01 00 00 48 89 87 68 02 00 00 0F B6 86 3C 01 00 00 88", "the Scene's ActivateCondition to +0x268, the relation to +0x250 0x142404F3E", kFCond},
    {0x142404FE2, "4C 8B 83 68 02 00 00", "the listener registration reads +0x268 0x142404FE2", kFCond},
    {0x14240500E, "4C 8B 83 18 01 00 00", "the listener registration reads +0x118 0x14240500E", kFCond},
    {0x142405045, "4C 8B 83 58 02 00 00", "the listener registration reads +0x258 0x142405045", kFCond},
    {0x1424062E0, "48 39 91 A0 01 00 00 75 07 44 88 81 A8 01 00 00 48 39 91 B0 01 00 00 75 07 44 88 81 B8 01 00 00 48 3B 51 60 75 07 44 88 81 B9 01 00 00 48 81 C1 48 FF FF FF E9 ?? ?? ?? ??",
     "the condition listener notify 0x1424062E0 (+0x258 / +0x268 / +0x118 -> +0x260 / +0x270 / +0x271)", kFCond | kFForce},
    {0x14240F870, "80 B9 9B 02 00 00 00 75 26 0F BE 91 50 02 00 00 85 D2 74 1E 83 EA 01 74 0D 83 FA 01 75 11 0F B6 81 70 02 00 00 C3 80 B9 70 02 00 00 00 74 0C",
     "the Scene relation 0x14240F870 (+0x29B, +0x250, +0x270 / +0x271)", kFCond | kFForce},
    {0x14240F7E0, "48 8B 05 ?? ?? ?? ?? 83 78 08 03 74 6E 48 8B 81 E0 01 00 00 48 85 C0 74 09 80 B8 E8 02 00 00 01 75 59 48 83 B9 58 02 00 00 00 74 09 80 B9 60 02 00 00 00 74 46 80 B9 9B 02 00 00 00 75 3A",
     "the Scene spawn predicate 0x14240F7E0 (the array's +8 == 3, the parent +0x1E0)", kFCond | kFForce},
    {kBoolNotify, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 60 48 8B 05 ?? ?? ?? ??", "the BooleanFact's listener notify 0x141AF96B0", kFCond},
    {kIntNotify, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 60 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 50 49 8B 79 08", "the IntegerFact's listener notify 0x141AF5A00", kFCond},
    {0x142405B55, "8B B3 40 02 00 00 83 FE 02 75 13 48 8B 8B E0 01 00 00 48 85 C9 74 07 E8", "the Scene's OwnedByParent (+0x240 == 2) 0x142405B55", kFCond | kFForce},
    {0x142405699, "0F B6 83 20 02 00 00", "the Scene's stream state read (+0x220) 0x142405699", kFCond | kFForce},
    {0x142405814, "C6 83 20 02 00 00 01", "the Scene's stream state write (+0x220) 0x142405814", kFCond | kFForce},
    {0x14241C717, "4C 8B 83 70 03 00 00 4D 85 C0 74 15 48 8B 0D ?? ?? ?? ?? 48 8B D7 E8 ?? ?? ?? ?? 88 83 9C 03 00 00 4C 8B 83 78 03 00 00 4D 85 C0 74 15 48 8B 0D ?? ?? ?? ?? 48 8B D7 E8 ?? ?? ?? ?? 88 83 9D 03 00 00",
     "the force facts +0x370 / +0x378 read into +0x39C / +0x39D 0x14241C717", kFCond | kFForce},
    {0x14241C885, "48 63 83 E8 01 00 00 48 8B BB F0 01 00 00", "UpdateActivation's children loop (+0x1E8 / +0x1F0) 0x14241C885", kFCond | kFForce},
    // issue #2 r5 stage 1, the IntegerFact get / set (kFIntFact)
    {kIntGet, "48 89 5C 24 20 55 56 57 48 83 EC 20 48 8D 59 18 48 8B F9 48 8B CB 49 8B F0 48 8B EA FF 15 ?? ?? ?? ?? 84 C0 75 09 48 8B CB",
     "FactDatabase int get 0x141AFC710", kFIntFact},
    {kIntSet, "40 53 55 56 41 56 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8D 59 18 44 89 4C 24 38 48 8B E9 C6 44 24 30 00",
     "FactDatabase int set 0x141AFCE50", kFIntFact},
    // issue #2 r5 stage 1, story_cut 7's override (kFForce): UpdateActivation and its predicate, the stream gate, the caches'
    // constructor values (1, 1), the listener register. Scene Start 0x14241DEF0 is never called (critic C18) and not listed.
    {kUpdateActivation, "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 80 B9 9A 02 00 00 00 48 8B D9 0F B6 B1 9C 02 00 00 74 17",
     "Scene UpdateActivation 0x14241C790", kFForce},
    {0x14241C7AE, "80 B9 9A 02 00 00 00 48 8B D9 0F B6 B1 9C 02 00 00 74 17 80 B9 98 02 00 00 00 74 0E 80 B9 30 03 00 00 02 74 05 40 B7 01 EB 03 40 32 FF 40 88 B9",
     "UpdateActivation's started / enabled / forced test 0x14241C7AE", kFForce},
    {0x14240F8C0, "48 89 5C 24 08 57 48 83 EC 30 48 8B 05 ?? ?? ?? ?? 48 8B D9 83 78 08 03 0F 84 85 00 00 00 80 B9 E8 02 00 00 01 74 6F 80 B9 24 02 00 00 00",
     "the Scene stream gate 0x14240F8C0", kFForce},
    {0x14240BACD, "66 C7 83 70 02 00 00 01 01", "the Scene constructor's cache init (+0x270 / +0x271 = 1) 0x14240BACD", kFForce},
    {0x142406320, "48 39 91 A0 01 00 00 75 07 44 88 81 A8 01 00 00 48 39 91 B0 01 00 00 75 07 44 88 81 B8 01 00 00 48 3B 51 60 75 07 44 88 81 B9 01 00 00 C3",
     "the condition listener register 0x142406320", kFForce},
    {0x14241C6F0, "48 89 5C 24 08 57 48 83 EC 20 48 8B B9 88 03 00 00 48 8B D9 48 85 FF 75 0A", "the Scene's force-fact read 0x14241C6F0", kFForce},
    {0x14345B3D0, "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 4C 8B D9 4C 8B 40 28 48 63 40 20", "scene lookup 0x14345B3D0 (array +0x20 / +0x28)", kFCensus | kFCut},
    {kSceneForced, "48 85 C9 74 0B 88 91 30 03 00 00 E9 ?? ?? ?? ?? C3", "Scene SetForcedActivation 0x14241DEC0", kFCut | kFForce},
    {kNetStart, "48 85 C9 74 3B 83 79 68 00 75 35 48 83 B9 D8 00 00 00 00 75 2B 48 83 B9 E0 00 00 00 00 75 21 C6 81 A7 01 00 00 01 C6 81 F1 01 00 00 00",
     "SequenceNetwork Start 0x1424E8520", kFCut},
    {kNetStop, "48 85 C9 74 24 83 79 68 00 75 14 48 83 B9 D8 00 00 00 00 75 0A 48 83 B9 E0 00 00 00 00 74 0A BA 01 00 00 00 E9",
     "SequenceNetwork Stop 0x1424E8570", kFCut},
    {kNetGate, "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 83 B8 E0 05 00 00 02 74 3B 48 8B 05 ?? ?? ?? ?? 83 B8 4C 04 00 00 00 75 2B",
     "SequenceNetwork gate 0x142E1FC20", kFCut},
    {kNotifyStartSeq, "48 8B 05 ?? ?? ?? ?? 48 85 C9 74 06 44 8B 49 20 EB 08 33 D2 41 B9 EF BE AD DE 48 8B 48 08 44 8B C2 48 83 C1 70",
     "DSNotifyStartSequence 0x1433CA200", kFCut},
    {kNotifyEndSeq, "48 8B 05 ?? ?? ?? ?? 48 85 C9 74 10 8B 51 20 48 8B 48 08 48 83 C1 70 E9 ?? ?? ?? ?? 48 8B 48 08 BA EF BE AD DE 48 83 C1 70",
     "DSNotifyEndSequence 0x1433CA170", kFCut},
    {kCanStartCut, "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 B9 40 22 06 08 00 04 00 00 48 85 48 08 75 43", "CanStartCutscene 0x1433CB250", kFCut},
    // round 18 (B1): the request maps (the drop, its find, the add's kind compare) and the InGameCutscene end thunk (kFDead)
    {kReqDrop, "85 D2 0F 84 1C 01 00 00 55 53 56 48 8B EC 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 F8 48 8B D9 48 89 7C 24 70 48 8D 79 10 "
     "89 55 F0 48 8B CF 8B F2 FF 15 ?? ?? ?? ?? 84 C0 75 09", "the request drop 0x1433B68F0 (id 0 nothing; its +0x10 lock)", kFDead},
    {kReqDrop + 0x6F, "4C 63 F0 48 8B 03 4D 03 F6 42 83 3C F0 00 74 7A 81 FE F4 AC 93 79", "the drop's 16-byte entries (+0: 0 = empty) 0x1433B695F", kFDead},
    {kReqDrop + 0xB7, "48 8B 03 4A 8D 0C F0 42 0F B7 44 F0 08 66 85 C0 75 1D", "the drop's refcount (u16 +8) 0x1433B69A7", kFDead},
    {kReqFind, "48 89 5C 24 08 48 89 7C 24 10 4C 8B 01 4D 85 C0 0F 84 AE 00 00 00 44 8B 51 0C 33 DB 8B 3A 41 FF CA F2 0F 38 F1 DF 81 CB 00 00 00 80",
     "the request find 0x1422E80F0 (the capacity +0xC, crc32 | 0x80000000)", kFDead},
    {kReqAdd, "85 D2 0F 84 94 02 00 00 55 53 57 41 56 48 8B EC 48 83 EC 48", "the request add 0x14339B810", kFDead},
    {kReqAdd + 0xCF, "48 8B 47 18 48 83 F8 40 75 2D", "the request add's kind compare (+0x18 == 0x40, the Cutscene set) 0x14339B8DF", kFDead},
    {kNotifyEndInGame, "48 8B 05 ?? ?? ?? ?? 48 85 C9 74 05 8B 51 20 EB 05 BA EF BE AD DE 48 8B 48 08 48 81 C1 B0 00 00 00 E9",
     "DSNotifyEndInGameCutscene 0x1433CA140 (+0xB0)", kFDead},
    {kBoolSet, "40 53 55 56 41 56 48 83 EC 58 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 48 8D 59 18 44 88 4C 24 38", "FactDatabase bool set 0x141AFD260",
     kFCutFact | kFScene},
    {kBoolSet + 0x5F, "48 8D 88 90 00 00 00 0F B6 46 30", "the bool set's table (+0x90) and DefaultValue (+0x30)", kFCutFact | kFScene},
    {kBoolGet, "48 89 5C 24 20 55 56 57 48 83 EC 20 48 8D 59 18 48 8B F9 48 8B CB 49 8B F0 48 8B EA FF 15 ?? ?? ?? ??", "FactDatabase bool get 0x141AFCC10",
     kFCutFact | kFScene},
    {kBoolGet + 0x69, "48 81 C7 B0 00 00 00", "the bool get's table (+0xB0)", kFCutFact | kFScene},
    {kActivateScene, "40 53 57 41 56 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 48 8B F9 0F B6 DA 48 8B 0D ?? ?? ?? ?? 48 8B D7 48 81 C1 A8 00 00 00 "
     "E8 ?? ?? ?? ??", "ActivateMissionLargeScene 0x1433C7010", kFScene},
    {kActivateScene + 0x94, "FF 90 50 01 00 00 49 8B 16 49 8B CE 48 8B F8 FF 92 48 01 00 00 49 8B 16 49 8B CE 48 8B F0 FF 92 58 01 00 00",
     "ActivateMissionLargeScene's resource vtable +0x150 / +0x148 / +0x158", kFScene},
    {kSceneRunning, "40 53 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 81 C1 A8 00 00 00 48 8B D3 E8 ?? ?? ?? ??",
     "IsRunningMissionLargeScene 0x1433CFCE0", kFScene},
    {kSceneRunning + 0x93, "48 8B 00 FF 90 58 01 00 00 48 8B 0D ?? ?? ?? ?? B2 01 4C 8B C0 48 8B 49 08 E8 ?? ?? ?? ?? 48 85 C0 74 C8 80 B8 E8 02 00 00 01 0F 94 C0",
     "IsRunningMissionLargeScene's vtable +0x158 and +0x2E8 == 1", kFScene},
    {kResByGuid, "40 53 48 83 EC 20 48 8D 99 48 66 06 00 48 8B CB E8 ?? ?? ?? ?? 83 F8 FF 75 07", "mission resource by GUID 0x14333B970", kFScene},
    {kSceneListFill + 0xB4, "83 79 30 00 48 8D 69 30 0F 85", "the mission-scene list fill 0x1433A6F30: list 1 at +0x30, filled when its count is 0", kFScene},
    {kGlobalCtxGetter, "48 8D 05 ?? ?? ?? ?? C3", "GetGlobalFactContext 0x141B0A700", kFCutFact},
    {0x1424EDE40, "48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 30",
     "the BooleanFact node's successors 0x1424EDE40", kFCutFact},
    {kPlayMovie, "48 83 EC 28 48 85 C9 74 2B 48 83 3D ?? ?? ?? ?? 00 74 21 48 85 D2 74 1C 48 89 51 10 C7 41 18 01 00 00 00", "PlayMovie 0x143634F70", kFMovie},
    {0x1432DE20B, "48 81 C1 80 08 00 00", "the movie event's GameMovie (session +0x880)", kFMovie},
    {kRefCopy, "48 89 5C 24 10 48 89 7C 24 18 41 56 48 83 EC 20", "StreamingRef copy 0x141DDB460", kFMovie},
    {kRefRelease, "40 57 48 83 EC 20 48 8B 01 48 8B F9 48 83 38 00 74 ?? 48 8B 40 08 48 B9 FF FF FF FF FF FF 0F 00", "StreamingRef release 0x141DE4320", kFMovie},
    {kRefRegister, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57", "streaming register 0x141DE3F30", kFMovie},
    {kStrCtor, "40 53 48 83 EC 20 48 8B D9 48 C7 01 00 00 00 00", "String ctor 0x14190AA00", kFMovie},
    {kStrDtor, "40 53 48 83 EC 20 48 8B 19 48 8D 05 70 7F C5 02", "String dtor 0x14190AD20", kFMovie},
    {kOnPressAccept, "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 ?? ?? ?? ?? 48 8B 98 C8 02 00 00 48 8B CB E8 ?? ?? ?? ?? 84 C0 75 28 48 8B 0D ?? ?? ?? ?? "
     "48 85 C9 74 07 33 D2 E8 ?? ?? ?? ?? 80 7B 18 00 74 17 C6 43 28 01", "loading screen OnPressAccept 0x143258EB0", kFAccept},
    {kLoadBusy, "40 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 44 83 B9 4C 04 00 00 00 75 33 E8 ?? ?? ?? ?? 84 C0 75 2A 48 8B 05 ?? ?? ?? ??",
     "loading screen LoadBusy 0x14324EE40", kFAccept},
    {kUiRootGetter, "48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 D0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 1B", "UI root getter 0x1430125A0",
     kFAccept},
};
struct Rip {
    std::uintptr_t insn;
    unsigned rel_off, len;
    std::uintptr_t want;
    const char* name;
    unsigned features;
};
constexpr Rip kRips[] = {
    {0x1426368B4, 3, 7, kAreaMgrGlobal, "RequestAreaChange names the area manager global", kFWrites},
    {0x1433CD998, 3, 7, kMissionSystem, "GetMainMissionIdArray names the DSMissionSystem global", kFOrder | kFOrderLab | kFOrderFail},
    {0x14335F3AA, 3, 7, kGoalsHolder, "SetEpisode names the DSMissionSystemResource global", kFEpisode},
    {0x14345B3D4, 3, 7, kSceneArrayGlobal, "the scene lookup names the scene array global", kFCensus | kFCut},
    {0x1433CB254, 3, 7, kGsGlobal, "CanStartCutscene names the DSGameState global", kFCut},
    {0x1424E5B47, 3, 7, kNetRegGlobal, "the network start path names the network registry", kFCut},
    // round 18 (B1)
    {kNotifyEndSeq, 3, 7, kMissionSystem, "DSNotifyEndSequence reads the DSMissionSystem global", kFDead},
    {kNotifyEndSeq + 0x17, 1, 5, kReqDrop, "DSNotifyEndSequence jumps to the request drop", kFDead},
    {kNotifyEndInGame, 3, 7, kMissionSystem, "DSNotifyEndInGameCutscene reads the DSMissionSystem global", kFDead},
    {kNotifyEndInGame + 0x21, 1, 5, kReqDrop, "DSNotifyEndInGameCutscene jumps to the request drop", kFDead},
    {kNotifyStartSeq, 3, 7, kMissionSystem, "DSNotifyStartSequence reads the DSMissionSystem global", kFDead},
    {kNotifyStartSeq + 0x28, 1, 5, kReqAdd, "DSNotifyStartSequence jumps to the request add", kFDead},
    {0x141B0A700, 3, 7, kGlobalCtx, "GetGlobalFactContext names the Global context GUID", kFCutFact},
    {0x1426168DB, 1, 5, kGlobalCtxGetter, "the game's Global bool set calls GetGlobalFactContext", kFCutFact},
    {0x1426168E0, 3, 7, kFactDbGlobal, "the game's Global bool set names the FactDatabase global", kFCutFact},
    {0x1426168F1, 1, 5, kBoolSet, "the game's Global bool set calls 0x141AFD260", kFCutFact},
    {0x1424EDE7A, 3, 7, kFactDbGlobal, "the BooleanFact node names the FactDatabase global", kFCutFact},
    {0x143634F79, 3, 8, kSessionGlobal, "PlayMovie names the session global", kFMovie},
    {0x1432DE1FC, 3, 7, kSessionGlobal, "the movie event names the session global", kFMovie},
    {0x1430125B9, 3, 7, kUiRootGlobal, "the UI root getter names its global", kFAccept},
    {0x143258ED5, 3, 7, kGsGlobal, "OnPressAccept names the DSGameState global", kFAccept},
    {0x143258EBD, 1, 5, kUiRootGetter, "OnPressAccept calls the UI root getter", kFAccept},
    {0x143258ECC, 1, 5, kLoadBusy, "OnPressAccept calls LoadBusy", kFAccept},
    {0x143258EE3, 1, 5, 0x142DCF960, "OnPressAccept calls SetWaitCloseLoadingScreen", kFAccept},
    {0x1433C702E, 3, 7, kMissionSystem, "ActivateMissionLargeScene names the DSMissionSystem global", kFScene},
    {0x1433C703F, 1, 5, kResByGuid, "ActivateMissionLargeScene calls the mission-by-GUID lookup", kFScene},
    {0x1433C70DF, 3, 7, kFactDbGlobal, "ActivateMissionLargeScene names the FactDatabase global", kFScene},
    {0x1433C70E9, 3, 7, kSceneCtx, "ActivateMissionLargeScene names the DSMissionSceneContext GUID", kFScene},
    {0x1433C70FD, 1, 5, kBoolSet, "ActivateMissionLargeScene calls the bool set 0x141AFD260", kFScene},
    {0x1433CFCF8, 3, 7, kMissionSystem, "IsRunningMissionLargeScene names the DSMissionSystem global", kFScene},
    {0x1433CFD09, 1, 5, kResByGuid, "IsRunningMissionLargeScene calls the mission-by-GUID lookup", kFScene},
    {0x1433CFD8C, 1, 5, kSceneEntry, "IsRunningMissionLargeScene calls the scene entry lookup 0x1433A84B0", kFScene},
    {kSceneEntry + 0x27, 1, 5, kSceneListFill, "the scene entry lookup calls the list fill 0x1433A6F30", kFScene},
    // issue #2 r5 stage 1 (critic C4): the scene array global inside the spawn predicate and the stream gate (their +8 == 3
    // shutdown test), and SetForcedActivation's tail jump to UpdateActivation
    {0x14240F7E0, 3, 7, kSceneArrayGlobal, "the spawn predicate names the scene array global", kFCond | kFForce},
    {0x14240F8CA, 3, 7, kSceneArrayGlobal, "the stream gate names the scene array global", kFForce},
    {kSceneForced + 0xB, 1, 5, kUpdateActivation, "SetForcedActivation jumps to UpdateActivation", kFForce},
};
// clang-format on

// ---------------------------------------------------------------- state (game thread unless noted)
bool g_lab_cfg = false;
bool g_checked = false;
std::once_flag g_check_once;  // Check: once, on the bootstrap thread (story_guest_lock) or at the first use (game thread)
unsigned g_features = 0;
char g_off[160] = {};
devrules::Session g_session;
double g_now = 0, g_next_view = 0;
bool g_host_note = false;
double g_stand_since = 0;  // the world gate free (and a local player) since; 0 = not now
std::uintptr_t g_stand_player = 0;

char g_save_line[200] = {}, g_area_line[200] = {}, g_order_line[240] = {}, g_episode_line[160] = {}, g_cut_line[240] = {}, g_movie_line[200] = {};

struct SaveRun {
    bool on = false;
    bool posted = false;
    int type = 1;
    double t0 = 0, posted_at = 0;
    unsigned seen = 0;
} g_save;

struct Origin {
    bool held = false;
    int area = -1;
    std::uint8_t tf[kTransformBytes] = {};
} g_origin;
struct AreaRun {
    bool on = false;
    bool back = false;  // the return
    int from = -1, to = -1;
    double t0 = 0, arrived_since = 0;
    std::uintptr_t player0 = 0;
    double ls_wait_since = 0;  // bit 41 (WaitCloseLoadingScreen) seen since; 0 = not now
    bool accepted = false;     // OnPressAccept called (once per jump)
    bool placed = false;       // a forward jump set the arrival to sr::ArrivalPoint
    double target[3] = {};
} g_area;
// The landing check 5 s after a placed jump arrived (slow sinking through missing collision).
struct LandCheck {
    bool on = false;
    int area = -1;
    double at = 0, target[3] = {};
} g_land;

struct OrderRun {
    enum Kind : std::uint8_t { none, start, success, fail } kind = none;
    bool by_id = false;  // round 35 S2: story_order_id's start (polled by its mission id, its lines "order id <id>")
    int order = 0;
    std::uint64_t id = 0;
    double t0 = 0, next_poll = 0;
    std::uint16_t attempt = 0;
    std::uint8_t ostate = 0;
    std::uint32_t crc0 = 0;
} g_order;

struct CutRun {
    bool on = false;
    bool follow = false;        // round 33 S3: the guest's copy of the host's cutscene (FollowCutscene; no row, no scene)
    int row = -1;
    std::uintptr_t scene = 0;
    std::uintptr_t net = 0;     // the SequenceNetworkInstance we started
    bool notified = false;      // our DSNotifyStartSequence is held (DSNotifyEndSequence drops it)
    bool net_started = false, net_ran = false, slow_logged = false;
    enum Phase : std::uint8_t { spawning, waiting, playing } phase = playing;
    bool forced_set = false;     // we called SetForcedActivation(scene, 1); forced_was goes back at the end
    std::uint8_t forced_was = 0;
    bool wait_logged = false;
    double phase_t0 = 0;
    // the play fact path (an AutoStart network in its wait loop): the BooleanFact we set, its value before, put back once
    // the network has left its wait node (or at the end)
    std::uintptr_t fact = 0;
    bool fact_set = false, fact_moved = false;
    std::uint8_t fact_was = 0;
    std::uint64_t cur0 = 0;  // the network's current-node words at the set (kNetCur)
    double fact_at = 0, moved_at = -1;
    double t0 = 0, gs_at = -1, ended_at = -1;
    bool bound = false, gs_seen = false;
    std::uint32_t frame_min = 0xFFFFFFFFu, frame_max = 0;
    double next_poll = 0;  // the scene array read: 4 Hz
    // round 18 (B1, the dead-copy escape): a follow copy's record. The request maps just before her copy started (snap), a root
    // GUID seen here since, her network's instance +0x20 and its entity's +0x20 (the candidates for a leaked request's owner),
    // the hidden-run test (cut_dead_test) and when it raised its request
    bool root_seen = false;
    std::uint32_t inst_id = 0, ent_id = 0;
    std::uintptr_t net0 = 0;  // the instance it started on (net goes 0 when it left the registry)
    int dead_test = 0;
    double dead_test_at = 0;
    ReqSnap snap;
    // round 18 (B2a): the cut probe's row (the plan's demo row: g_cut.row stays -1 on the follow's fact path, critique C4) and
    // whether its start line was logged (its end line then comes in CutEnd)
    int probe_row = -1;
    bool probed = false;
    std::uintptr_t probe_fact[4] = {};  // the facts found at the start (re-used at the end only while the network is registered; re-validated)
} g_cut;
// round 18 (B1): the last follow copy's record, kept past its end (CutEnd) for cut_follow's dead-copy escape
FollowCopy g_last_copy;
int g_dead_test = 0;  // cut_dead_test (the guest, a hidden run; cut_follow.cpp's Install)
struct SamPose {
    bool held = false;
    int area = -1;  // the area it was taken in (story_cut 3 refuses another one)
    std::uint8_t tf[kTransformBytes] = {};
} g_cut_pose;
bool g_cut_restore = false;
bool g_cut_went = false;
bool g_cut_as_mission = false;  // story_cut 1 row 1: the play fact set without NoteFactStart (the watch's test)
// issue #2 r5 stage 7 (critic C22): story_cut 1 row 2, the guest only, lab tier in a hidden run: the play fact set as HER mission
// does, NOT marked as the mod's (t_mod_set), so her cut relay's bool set detour sees a mission set and may hold it
bool g_cut_as_her = false;
bool g_follow_cmd = false;  // FollowArea: the area jump without the tier gate (the caller's)
bool g_follow_sam = false;  // review fix: the last FollowArea was refused by WorldGate's Sam step (PlacementGate: a ride, a menu)
bool g_follow_force = false;  // round 35 S0 FollowAreaForced: the world gate without its Sam step (the guest down in a section)
// Round 33 S2 FollowAreaAt: the arrival transform given by the caller (the host's position), for that one AreaCmd call.
struct FollowPoseReq {
    bool on = false;
    double pos[3] = {};
    float rot[9] = {};
    const char* label = nullptr;  // round 41 FollowAreaAtPose: the arrival's name in the log (else "the host's position")
} g_follow_pose;
double g_tick_ms = -1;      // Tick ran at this time (FollowTick then does nothing this frame)  // story_cut 5 moved Sam: g_cut_pose is from before that
int g_census_scenes = -1;
std::uint64_t g_demo_loaded = 0;

struct MovieRun {
    enum Phase : std::uint8_t { idle, wait_menu, loading, playing } phase = idle;
    int row = -1;
    double t0 = 0, loaded_at = 0, played_at = 0, gs_at = -1;
    bool gs_seen = false;
} g_movie;
// Our movie StreamingRef, outside g_movie (a new request resets that): held, and the MovieResource PlayMovie was given (0
// before the play). A release the game's GameMovie still points at is put off (g_movie_ref_kept), retried at 2 Hz.
bool g_movie_ref_held = false, g_movie_ref_kept = false;
std::uintptr_t g_movie_res = 0;
// One page, never freed: our StreamingRef field and box, the temporary source field / box / proxy.
struct RefPage {
    std::uint64_t field;     // -> box
    std::uint64_t pad;
    std::uint64_t box[2];    // {proxy, mgr | prio << 52}
    std::uint64_t src_field; // -> src_box
    std::uint64_t pad2;
    std::uint64_t src_box[2];
    struct {
        void* str;
        std::int32_t hash;
        std::uint32_t pad;
        std::uint8_t guid[16];
        std::uint64_t obj;
        std::int32_t regs;
        std::int32_t pad2;
    } proxy;
};
static_assert(sizeof(RefPage::proxy) == 0x30, "proxy layout");
RefPage* g_ref = nullptr;

SRWLOCK g_view_lock = SRWLOCK_INIT;
View g_view;

void Put(char* out, std::size_t cap, const char* fmt, ...) {
    if (!out || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(out, cap, fmt, ap);
    va_end(ap);
}
// The log line and the page's line in one.
void Say(char* line, std::size_t cap, const char* fmt, ...) {
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    Log("[story] %s", b);
    Put(line, cap, "%s", b);
}
double Secs(double t0) { return (g_now - t0) / 1000.0; }

void CheckOnce() {
    g_checked = true;
    unsigned features = kFGate | kFWrites | kFCensus | kFSceneFields | kFCond | kFDead;
    int ok = 0, total = 0;
    auto fail = [&](unsigned f, const char* what) {
        Log("[story] jump byte check FAILED: %s", what);
        if (!g_off[0]) Put(g_off, sizeof(g_off), "story jump: %s", what);
        features &= ~f;
    };
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else fail(s.features, s.name);
    }
    for (const Rip& r : kRips) {
        ++total;
        if (mem::RipTarget(A(r.insn), r.rel_off, r.len) == A(r.want)) ++ok;
        else fail(r.features, r.name);
    }
    {  // data, not code (CodeMatches is .text only; run 20261128-151750): the Global fact context's 16 GUID bytes
        static constexpr std::uint8_t kGlobalGuid[16] = {0x62, 0xC1, 0x81, 0x14, 0xD2, 0xDD, 0x4C, 0x5F, 0xB3, 0x67, 0xC2, 0x0D, 0x1F, 0x63, 0xD2, 0x3F};
        std::uint8_t got[16] = {};
        ++total;
        if (mem::Read(A(kGlobalCtx), got, sizeof(got)) && std::memcmp(got, kGlobalGuid, sizeof(got)) == 0) ++ok;
        else fail(kFCutFact | kFIntFact, "the Global fact context GUID 0x1448887B0");
    }
    {  // round 35 rematch: the DSMissionSceneContext GUID (182b9aef-6257-af4d-9840-e1f426c1a1c2) ActivateMissionLargeScene sets in
        static constexpr std::uint8_t kSceneCtxGuid[16] = {0xEF, 0x9A, 0x2B, 0x18, 0x57, 0x62, 0x4D, 0xAF, 0x98, 0x40, 0xE1, 0xF4, 0x26, 0xC1, 0xA1, 0xC2};
        std::uint8_t got[16] = {};
        ++total;
        if (mem::Read(A(kSceneCtx), got, sizeof(got)) && std::memcmp(got, kSceneCtxGuid, sizeof(got)) == 0) ++ok;
        else fail(kFScene, "the DSMissionSceneContext GUID 0x144DD95F0");
    }
    ++total;
    if (mem::Q(A(kMgrVtable) + 0x10) == A(kRefRegister)) ++ok;
    else fail(kFMovie, "the streaming manager's vtable +0x10 is not its register 0x141DE3F30");
    {  // issue #2 r5 stage 1 (data, not code): each vtable constant the walk compares names its checked collector / notify
        struct Slot {
            std::uintptr_t vt, off, fn;
            const char* name;
        };
        static constexpr Slot kSlots[] = {
            {kVtGraphCond, 0x68, kGraphCollect, "the graph condition vtable 0x143BBAB20 +0x68"},
            {kVtBoolCond, 0x68, kLeafCollect, "the Bool condition vtable 0x143BBA630 +0x68"},
            {kVtIntCond, 0x68, kLeafCollect, "the Int condition vtable 0x143BBA958 +0x68"},
            {kVtEnumCond, 0x68, kLeafCollect, "the Enum condition vtable 0x143BBA718 +0x68"},
            {kVtAndCond, 0x68, kListCollect, "the And condition vtable 0x143BBA360 +0x68"},
            {kVtOrCond, 0x68, kListCollect, "the Or condition vtable 0x143BBA538 +0x68"},
            {kBoolFactVt, 0x98, kBoolNotify, "the BooleanFact vtable 0x143BBAF58 +0x98"},
            {kIntFactVt, 0x98, kIntNotify, "the IntegerFact vtable 0x143BB97E0 +0x98"},
        };
        for (const Slot& sl : kSlots) {
            ++total;
            if (mem::Q(A(sl.vt) + sl.off) == A(sl.fn)) ++ok;
            else fail(kFCond | kFForce, sl.name);
        }
    }
    if (!(features & kFWrites & ~kFSave)) features &= ~kFGate;
    g_features = features;
    Log("[story] story jump tools: %d/%d byte checks ok; save %s, area %s, order %s (lab %s, fail %s), episode %s, census %s, cut %s (play fact %s), movie %s, scene %s, scene fields %s, conditions %s, int fact %s, force %s, dead copy %s%s%s",
        ok, total, (features & kFSave) ? "on" : "OFF", (features & kFArea) ? "on" : "OFF", (features & kFOrder) ? "on" : "OFF", (features & kFOrderLab) ? "on" : "OFF",
        (features & kFOrderFail) ? "on" : "OFF", (features & kFEpisode) ? "on" : "OFF", (features & kFCensus) ? "on" : "OFF", (features & kFCut) ? "on" : "OFF",
        (features & kFCutFact) ? "on" : "OFF", (features & kFMovie) ? "on" : "OFF", (features & kFScene) ? "on" : "OFF", (features & kFSceneFields) ? "on" : "OFF",
        (features & kFCond) ? "on" : "OFF", (features & kFIntFact) ? "on" : "OFF", (features & kFForce) ? "on" : "OFF",
        (features & kFDead) ? "on" : "OFF", g_off[0] ? "; " : "", g_off);
}
void Check() { std::call_once(g_check_once, CheckOnce); }
bool Has(unsigned f, char* msg, std::size_t cap) {
    Check();
    if ((g_features & f) == f) return true;
    Put(msg, cap, "off (game build differs): %s", g_off[0] ? g_off : "story jump: a byte check");
    return false;
}

// ---------------------------------------------------------------- guarded game calls (no C++ objects inside)
int CallBusy(std::uintptr_t session) noexcept {  // 1 busy, 0 free, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t)>(A(kBusy))(session) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int CallRequestArea(std::uintptr_t session, int area) noexcept {  // 1 requested, 0 refused, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t, std::int16_t, std::int32_t, std::int32_t)>(A(kRequestArea))(session, static_cast<std::int16_t>(area), -1,
                                                                                                                             -1)
                   ? 1
                   : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallArrivalSet(std::uintptr_t mgr, const void* tf) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, const void*)>(A(kArrivalSet))(mgr, tf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int CallLoadBusy(std::uintptr_t ls) noexcept {  // 1 busy, 0 loaded, -1 fault
    __try {
        return reinterpret_cast<bool (*)(std::uintptr_t)>(A(kLoadBusy))(ls) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallAccept() noexcept {
    __try {
        reinterpret_cast<void (*)(void*)>(A(kOnPressAccept))(nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallArrivalClear(std::uintptr_t mgr) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t)>(A(kArrivalClear))(mgr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallInfo(std::uintptr_t msdb, std::uint64_t id, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t)>(A(kInfoById))(msdb, id, 0xFF);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int CallOrder(std::uintptr_t fn, std::uintptr_t ms, std::uint64_t id) noexcept {  // start / success: 1 queued, 0 refused, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t, std::uint64_t, std::uint8_t, std::uint8_t)>(fn)(ms, id, 0, 0) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallOrderFail(std::uintptr_t ms, std::uintptr_t info) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(A(kOrderFail))(ms, info);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallSetEpisode(std::uintptr_t guid) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t)>(A(kSetEpisode))(guid);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallPtr1(std::uintptr_t fn, std::uintptr_t arg) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t)>(fn)(arg);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int CallBoolGet(std::uintptr_t db, std::uintptr_t fact) noexcept {  // 0 / 1, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(A(kBoolGet))(db, A(kGlobalCtx), fact) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// GitHub issue #2: the guest's cut relay detours the bool set (cut_follow.cpp) and holds back her mission's set of an armed play
// fact; the mod's own sets (a followed cutscene's fact, its restore, story_cut's) are marked on their thread and pass through.
thread_local bool t_mod_set = false;
bool CallBoolSetRaw(std::uintptr_t db, std::uintptr_t fact, std::uint8_t v) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint8_t)>(A(kBoolSet))(db, A(kGlobalCtx), fact, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallBoolSet(std::uintptr_t db, std::uintptr_t fact, std::uint8_t v) noexcept {
    t_mod_set = true;
    const bool ok = CallBoolSetRaw(db, fact, v);
    t_mod_set = false;
    return ok;
}
// issue #2 r5 stage 4, the fact mirror's sets (cut_mirror.cpp): marked with the fact being set, NOT as a mod set, so the guest's
// bool set detour (cut_follow.cpp) passes exactly that pointer and still holds a listener's nested set of an armed play fact
// (critic C16; the blanket t_mod_set would let it through).
thread_local std::uintptr_t t_mirror_fact = 0;
bool CallBoolSetMirror(std::uintptr_t db, std::uintptr_t fact, std::uint8_t v) noexcept {
    t_mirror_fact = fact;
    const bool ok = CallBoolSetRaw(db, fact, v);
    t_mirror_fact = 0;
    return ok;
}
// issue #2 r5 stage 1: the IntegerFact get / set with the Global context (story_fact; stage 4's mirror)
int CallIntGet(std::uintptr_t db, std::uintptr_t fact, std::int32_t* out) noexcept {  // 1 read, -1 fault
    __try {
        *out = reinterpret_cast<std::int32_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(A(kIntGet))(db, A(kGlobalCtx), fact);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallIntSet(std::uintptr_t db, std::uintptr_t fact, std::int32_t v) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::int32_t)>(A(kIntSet))(db, A(kGlobalCtx), fact, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallIntSetMirror(std::uintptr_t db, std::uintptr_t fact, std::int32_t v) noexcept {
    t_mirror_fact = fact;  // a listener's nested bool set inside it is held as one inside a mirror set (critic C16)
    const bool ok = CallIntSet(db, fact, v);
    t_mirror_fact = 0;
    return ok;
}
// round 35 rematch (story_scene)
int CallBoolGetCtx(std::uintptr_t db, std::uintptr_t ctx, std::uintptr_t fact) noexcept {  // 0 / 1, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(A(kBoolGet))(db, ctx, fact) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallResByGuid(std::uintptr_t msdb, const std::uint8_t* guid, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, const std::uint8_t*)>(A(kResByGuid))(msdb, guid);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallGetter(std::uintptr_t fn, std::uintptr_t self, std::uintptr_t* out) noexcept {  // a resource's const virtual getter
    __try {
        *out = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fn)(self);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallActivateScene(const std::uint8_t* guid, std::uint8_t on) noexcept {
    __try {
        reinterpret_cast<void (*)(const std::uint8_t*, std::uint8_t)>(A(kActivateScene))(guid, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int CallSceneRunning(const std::uint8_t* guid) noexcept {  // 0 / 1, -1 fault
    __try {
        return reinterpret_cast<std::uint8_t (*)(const std::uint8_t*)>(A(kSceneRunning))(guid) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallForced(std::uintptr_t scene, std::uint8_t v) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uint8_t)>(A(kSceneForced))(scene, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallNotifyStart() noexcept {
    __try {
        reinterpret_cast<void (*)(void*, std::uint32_t)>(A(kNotifyStartSeq))(nullptr, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Round 18 (B1): DSNotifyStartSequence with a stand-in object (only its +0x20 id is read): cut_dead_test's request. The thunk
// reads [0x147C0AFF8] and its +8 unchecked (critique C3, the review fix): both non-zero first, as DropRequest checks (false: not called).
bool CallNotifyStartObj(void* obj) noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    if (!ms || !mem::Q(ms + 8)) return false;
    __try {
        reinterpret_cast<void (*)(void*, std::uint32_t)>(A(kNotifyStartSeq))(obj, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int CallNetGate() noexcept {
    __try {
        return reinterpret_cast<std::uint8_t (*)()>(A(kNetGate))() ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int CallCanStartCut() noexcept {
    __try {
        return reinterpret_cast<std::uint8_t (*)()>(A(kCanStartCut))() ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool CallPlayMovie(std::uintptr_t gm, std::uintptr_t res) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(A(kPlayMovie))(gm, res);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallStr(std::uintptr_t fn, void* str, const char* s) noexcept {  // ctor (s) or dtor (s null)
    __try {
        if (s) reinterpret_cast<void (*)(void*, const char*)>(fn)(str, s);
        else reinterpret_cast<void (*)(void*)>(fn)(str);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallRef(std::uintptr_t fn, void* a, void* b) noexcept {  // copy (a dst, b src) or release (a, b null)
    __try {
        if (b) reinterpret_cast<void (*)(void*, void*)>(fn)(a, b);
        else reinterpret_cast<void (*)(void*)>(fn)(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- reads
std::uintptr_t Session() { return mem::Q(A(kSessionGlobal)); }
std::uintptr_t AreaMgr() { return (g_features & kFGate) ? mem::Q(A(kAreaMgrGlobal)) : 0; }
std::uintptr_t Player() {
    game::Entity* e = nullptr;
    return game::TryGetLocalPlayer(&e) ? reinterpret_cast<std::uintptr_t>(e) : 0;
}
struct MgrState {
    bool ok = false;
    std::uint8_t valid = 0, arrival = 0;
    std::int32_t state = -1;
    std::uint16_t area = 0xFFFF, pending = 0xFFFF;
    std::int32_t a = 0, b = 0;
};
MgrState ReadMgr() {
    MgrState m;
    const std::uintptr_t mgr = AreaMgr();
    if (!mgr) return m;
    m.ok = mem::Rd(mgr + kMgrArea, m.area) && mem::Rd(mgr + kMgrPending, m.pending);
    mem::Rd(mgr + kMgrValid, m.valid);
    mem::Rd(mgr + kMgrArrival, m.arrival);
    mem::Rd(mgr + kMgrState, m.state);
    mem::Rd(mgr + kMgrA, m.a);
    mem::Rd(mgr + kMgrB, m.b);
    return m;
}
int CurrentArea() {
    const MgrState m = ReadMgr();
    return m.ok && m.valid ? static_cast<int>(m.area) : -1;
}
std::uint64_t Gs() {
    std::uint64_t cur = 0, req = 0;
    game::ReadGameState(&cur, &req);
    return cur | req;
}
bool ReadPos(std::uintptr_t player, double out[3]) { return player && mem::Read(player + kEntPos, out, 3 * sizeof(double)); }
double Dist(const double a[3], const double b[3]) {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Round 19 (B2): WorldGate's cutscene text (FollowCutscene's CutWaitWhy::cut_playing compares against it)
constexpr const char* kWhyCutPlaying = "a cutscene is playing";
// The world gate of every write tool: in a world, nothing loading or saving, the area manager idle, no cutscene (unless
// `cut_ok`; roomoutfit::CutsceneState: the playable private room keeps gs 0x40 with PrivateRoom 0x8 and StayPrivateRoom
// 1 << 39, and is not a cutscene; Movie / InGameCutscene are), Sam free (no ride, no menu: dev_goto's PlacementGate; `sam_ok` skips this one for the order calls, which do not
// move Sam: the private room of a story point holds that gate shut). nullptr when free.
const char* WorldGate(bool cut_ok, char* buf, std::size_t cap, bool sam_ok = false) {
    const std::uintptr_t session = Session();
    if (!session) return "at the title";
    if (!Player()) return "no local player (loading)";
    std::uint64_t state = 0;
    std::uint32_t load = 0;
    if (!game::ReadStopGates(&state, &load)) return "the game state is unreadable";
    if (load) return "the game is loading";
    if (!(g_features & kFGate)) return "the world gate's byte checks failed";
    const int busy = CallBusy(session);
    if (busy < 0) {
        g_features &= ~(kFGate | kFWrites);
        Put(g_off, sizeof(g_off), "story jump: the busy predicate faulted");
        return "the busy predicate faulted; the story jump tools are off for this run";
    }
    if (busy) return "busy (save/load)";
    const MgrState m = ReadMgr();
    if (!m.ok) return "the area manager is not there";
    const std::uint64_t gs = Gs();
    if (m.pending != sr::kNoArea || (gs & kGsAreaChange)) return "area manager mid-change";
    if (!cut_ok) {
        bool bound = false;
        game::LocalBoundToSequence(&bound);
        if (roomoutfit::CutsceneState(gs) || bound) return kWhyCutPlaying;
        char why[160] = {};
        if (!sam_ok && game::PlacementGate(why, sizeof(why)) != 0) {
            Put(buf, cap, "Sam is not free: %s", why);
            return buf;
        }
    }
    return nullptr;
}
// The page's / the action's tier gate, then the world gate.
// guest_lock_test (round 39 G41): story_order 2 on the guest of a host-held save, the lock's hidden-run stand-in for her delivery.
const char* Gate(sr::JumpTier tier, bool cut_ok, char* buf, std::size_t cap, bool sam_ok = false, bool guest_lock_test = false) {
    const devrules::Verdict v = sr::DecideJump(g_session, tier, automation::Enabled() || g_lab_cfg, guest_lock_test);
    if (!v.ok()) return v.why;
    return WorldGate(cut_ok, buf, cap, sam_ok);
}
void HostNote() {
    if (g_host_note || !sr::JumpIsHostOnly(g_session)) return;
    g_host_note = true;
    Log("[story] jump on the host: the guest's story does not follow until the next offered save (its area follows by the same area "
        "change: section_follow_area)");
}

// ---------------------------------------------------------------- story_save
bool SaveCmd(int type, char* msg, std::size_t cap) {
    if (type == 0) type = 1;
    if (!Has(kFSave | kFGate, msg, cap)) return false;
    char b[200];
    if (const char* why = Gate(sr::JumpTier::sandbox, false, b, sizeof(b))) return Say(g_save_line, sizeof(g_save_line), "save here: refused: %s", why), Put(msg, cap, "%s", why), false;
    if (type != 1 && type != 4) return Put(msg, cap, "type 1 (manual) or 4 (autosave)"), false;
    if (g_save.on) return Put(msg, cap, "a save here is still running"), false;
    HostNote();
    sr::Summary s;
    story::ReadNow(&s);
    g_save = SaveRun{};
    g_save.on = true;
    g_save.type = type;
    g_save.t0 = g_now;
    Say(g_save_line, sizeof(g_save_line), "save here: type %d requested (episode %d, area %d, crc 0x%08X)", type, s.valid ? s.episode : -1, CurrentArea(), s.crc);
    return Put(msg, cap, "%s", g_save_line), true;
}
unsigned long long g_save_post_ft = 0;  // story_save: the post time (FILETIME), for NewestSlotSince

void SaveTick() {
    if (!g_save.on) return;
    if (!g_save.posted) {
        char b[200];
        const char* why = Gate(sr::JumpTier::sandbox, false, b, sizeof(b));
        if (!why && g_stand_since > 0 && g_now - g_stand_since >= 3000) {
            char m[400] = {};
            if (!saveguard::StorySave(g_save.type, m, sizeof(m))) {
                Say(g_save_line, sizeof(g_save_line), "save here: %s", m);
                g_save.on = false;
                return;
            }
            g_save.seen = saveguard::FinishedCount();  // at the post: a game save finishing during the settle is not ours
            g_save.posted = true;
            g_save.posted_at = g_now;
            FILETIME ft{};
            GetSystemTimeAsFileTime(&ft);
            g_save_post_ft = ((static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) - 20000000ull;  // 2 s slack
            Log("[story] save here: posted after %.1f s (%s)", Secs(g_save.t0), m);
        } else if (Secs(g_save.t0) > 30) {
            Say(g_save_line, sizeof(g_save_line), "save here: refused: the world did not settle within 30 s (%s)", why ? why : "Sam not standing 3 s");
            g_save.on = false;
        }
        return;
    }
    int type = -1, index = -1;
    bool ok = false;
    if (saveguard::TakeFinished(&g_save.seen, &type, &index, &ok)) {
        char slot[40] = "slot unknown";  // the save system's slot fields unchecked (kResult off)
        if (type >= 0 && index >= 0) Put(slot, sizeof(slot), "%s%d", type == 4 ? "autosave" : type == 2 ? "quicksave" : "manualsave", index);
        else if (story::NewestSlotSince(g_save_post_ft, slot, sizeof(slot))) {}  // named by the newest checkpoint.dat (run 20261128-121153)
        if (ok) Say(g_save_line, sizeof(g_save_line), "save here: written to %s after %.1f s", slot, Secs(g_save.t0));
        else Say(g_save_line, sizeof(g_save_line), "save here: the save system's result is NOT ok (slot type %d index %d) after %.1f s", type, index, Secs(g_save.t0));
        story::RescanSlots();
        g_save.on = false;
    } else if (Secs(g_save.posted_at) > 60) {
        Say(g_save_line, sizeof(g_save_line), "save here: no finished save within 60 s of the post");
        g_save.on = false;
    }
}

// ---------------------------------------------------------------- story_area
void LogMgr(const char* head) {
    const MgrState m = ReadMgr();
    Log("[story] %s: area manager valid %u, area %u, pending %u, state (+0x28) %d, a/b %d %d, arrival flag %u; gs 0x%llX; origin %s", head, m.valid, m.area,
        m.pending, m.state, m.a, m.b, m.arrival, static_cast<unsigned long long>(Gs()), g_origin.held ? "held" : "none");
    if (g_origin.held) {
        double p[3];
        std::memcpy(p, g_origin.tf, sizeof(p));
        Log("[story] %s: origin area %d at %.1f %.1f %.1f", head, g_origin.area, p[0], p[1], p[2]);
    }
}
// preset (round 35 rematch): 0 the area's own ArrivalPoint (as before), else a named arrival (sr::ArrivalPresetPoint) for a
// forward jump only.
bool AreaCmd(int target, char* msg, std::size_t cap, int preset = 0) {
    if (target == -2) {
        if (!Has(kFGate, msg, cap)) return false;
        LogMgr("area");
        return Put(msg, cap, "area %d (pending %d)", CurrentArea(), ReadMgr().pending), true;
    }
    sr::ArrivalPose preset_pose{};
    if (preset != 0) {
        const char* pwhy = nullptr;
        if (target < 0) pwhy = "an arrival preset is for a forward jump only";
        else sr::ArrivalPresetPoint(target, preset, &preset_pose, &pwhy);
        if (pwhy) return Say(g_area_line, sizeof(g_area_line), "area jump refused: %s (preset %d)", pwhy, preset), Put(msg, cap, "%s", g_area_line), false;
    }
    if (!Has(kFArea | kFGate, msg, cap)) return false;
    char b[200];
    if (const char* why = g_follow_cmd ? WorldGate(false, b, sizeof(b), g_follow_force) : Gate(sr::JumpTier::sandbox, false, b, sizeof(b))) {
        // the caller retries: its own line, once per reason. WorldGate returns `b` only for its Sam step (Sam not free)
        if (g_follow_cmd) return g_follow_sam = why == b, Put(msg, cap, "%s", why), false;
        return Say(g_area_line, sizeof(g_area_line), "area jump refused: %s", why), Put(msg, cap, "%s", why), false;
    }
    if (g_area.on) return Put(msg, cap, "an area jump is still running"), false;
    const std::uintptr_t mgr = AreaMgr();
    const std::uintptr_t player = Player();
    const int cur = CurrentArea();
    const bool back = target == -1;
    if (back) {
        if (!g_origin.held) return Put(msg, cap, "no origin held (no jump made in this world)"), false;
        target = g_origin.area;
    }
    if (const char* why = sr::AreaJumpRefusal(target, cur)) {
        if (std::strcmp(why, "same area") == 0) Say(g_area_line, sizeof(g_area_line), "area jump refused: same area (already in area %d)", cur);
        else Say(g_area_line, sizeof(g_area_line), "area jump refused: %s (%d)", why, target);
        return Put(msg, cap, "%s", g_area_line), false;
    }
    double pos[3] = {};
    ReadPos(player, pos);
    Origin o;  // kept only once the game took the request
    sr::ArrivalPose ap{};
    const bool given = !back && g_follow_cmd && g_follow_pose.on;  // FollowAreaAt: the caller's pose (the host's position)
    if (given) {
        std::memcpy(ap.pos, g_follow_pose.pos, sizeof(ap.pos));
        std::memcpy(ap.rot, g_follow_pose.rot, sizeof(ap.rot));
        ap.locator = g_follow_pose.label ? g_follow_pose.label : "the host's position";
    }
    if (!given && preset != 0) ap = preset_pose;  // story_area <area> <preset>: the named locator instead of the area's own
    const bool placed = given || (!back && (preset != 0 || sr::ArrivalPoint(target, &ap)));
    if (back) {
        if (!CallArrivalSet(mgr, g_origin.tf)) {
            g_features &= ~kFArea;
            return Say(g_area_line, sizeof(g_area_line), "area jump: the arrival transform call FAULTED; area jumps off for this run"), Put(msg, cap, "%s", g_area_line), false;
        }
    } else {
        o.held = mem::Read(player + kEntPos, o.tf, sizeof(o.tf));
        o.area = cur;
        if (!o.held) return Put(msg, cap, "the local player's pose is unreadable"), false;
        static_assert(sizeof(ap.pos) + sizeof(ap.rot) == kTransformBytes, "arrival transform layout");
        std::uint8_t tf[kTransformBytes];
        std::memcpy(tf, ap.pos, sizeof(ap.pos));
        std::memcpy(tf + sizeof(ap.pos), ap.rot, sizeof(ap.rot));
        if (placed ? !CallArrivalSet(mgr, tf) : !CallArrivalClear(mgr)) {
            g_features &= ~kFArea;
            return Say(g_area_line, sizeof(g_area_line), "area jump: the arrival %s FAULTED; area jumps off for this run", placed ? "transform call" : "clear"),
                   Put(msg, cap, "%s", g_area_line), false;
        }
        if (placed) {
            std::uint8_t flag = 0;
            double rb[3] = {};
            const bool rd = mem::Rd(mgr + kMgrArrival, flag) && mem::Read(mgr + 0x58, rb, sizeof(rb));
            Log("[story] area jump: arrival set to %s (%.1f %.1f %.1f); read back flag %u at %.1f %.1f %.1f%s", ap.locator, ap.pos[0], ap.pos[1], ap.pos[2], flag,
                rb[0], rb[1], rb[2], rd ? "" : " (unreadable)");
        }
    }
    HostNote();
    const int r = CallRequestArea(Session(), target);
    if ((back || placed) && r <= 0) CallArrivalClear(mgr);  // our pose must not land the game's next area change
    if (r < 0) {
        g_features &= ~kFArea;
        return Say(g_area_line, sizeof(g_area_line), "area jump: RequestAreaChange FAULTED; area jumps off for this run"), Put(msg, cap, "%s", g_area_line), false;
    }
    if (r == 0) {
        const int busy = CallBusy(Session());
        const MgrState m = ReadMgr();
        Say(g_area_line, sizeof(g_area_line), "area jump refused: %s", busy > 0 ? "busy (save/load)" : (m.state != 0 && m.state != 5) ? "area manager mid-change"
                                                                        : target == m.area                         ? "same area"
                                                                                                                   : "not a known area (the game refused it)");
        return Put(msg, cap, "%s", g_area_line), false;
    }
    if (!back && !g_origin.held) g_origin = o;  // a chain of jumps returns to where the first one started
    g_area = AreaRun{};
    g_area.on = true;
    g_area.back = back;
    g_area.from = cur;
    g_area.to = target;
    g_area.t0 = g_now;
    g_area.player0 = player;
    g_area.placed = placed;
    if (placed) std::memcpy(g_area.target, ap.pos, sizeof(ap.pos));
    Say(g_area_line, sizeof(g_area_line), "area jump %d -> %d requested%s (origin pose %.1f %.1f %.1f)", cur, target, back ? " (return)" : "", pos[0], pos[1], pos[2]);
    return Put(msg, cap, "%s", g_area_line), true;
}
void LandTick() {
    if (!g_land.on || g_now < g_land.at) return;
    g_land.on = false;
    if (CurrentArea() != g_land.area) return Log("[story] area jump: 5 s later the world is area %d, not %d: no landing check", CurrentArea(), g_land.area);
    double p[3] = {};
    if (!ReadPos(Player(), p)) return Log("[story] area jump: 5 s later the player is unreadable");
    const bool fell = sr::ArrivalFell(g_land.target[2], p[2]);
    Log("[story] area jump: 5 s later in area %d at %.1f %.1f %.1f (%.1f m from the arrival pose, z %+.1f)%s", g_land.area, p[0], p[1], p[2],
        std::sqrt((p[0] - g_land.target[0]) * (p[0] - g_land.target[0]) + (p[1] - g_land.target[1]) * (p[1] - g_land.target[1])), p[2] - g_land.target[2],
        fell ? " - FELL (no ground there)" : " - standing");
}
void AreaTick() {
    LandTick();
    if (!g_area.on) return;
    const MgrState m = ReadMgr();
    const std::uint64_t gs = Gs();
    const int busy = Session() ? CallBusy(Session()) : 1;
    const std::uintptr_t player = Player();
    const bool there = m.ok && m.area == g_area.to && m.pending == sr::kNoArea && !(gs & kGsAreaChange) && busy == 0 && player && g_stand_since > 0;
    // The switch is done and the loading screen waits for Accept: press it once, after 2.5 s (a person's pace; the game itself
    // arms ls +0x49 2 s into the wait). Only with LoadBusy(ls) == 0: OnPressAccept's other branch is not ours.
    if (m.ok && m.area == g_area.to && m.pending == sr::kNoArea && !(gs & (kGsAreaChange | kGsLoading)) && (gs & kGsWaitCloseLs) && !g_area.accepted) {
        if (g_area.ls_wait_since <= 0) g_area.ls_wait_since = g_now;
        const std::uintptr_t ui = mem::Q(A(kUiRootGlobal));
        const std::uintptr_t ls = ui ? mem::Q(ui + kUiLoadingScreen) : 0;
        std::uint8_t shown = 0;
        std::uint32_t load_pending = 1;
        const bool readable = ls && mem::Rd(ls + 0x18, shown) && Session() && mem::Rd(Session() + kSessionLoadPending, load_pending);
        if ((g_features & kFAccept) && readable && shown && load_pending == 0 && g_now - g_area.ls_wait_since >= 2500) {
            const int lb = CallLoadBusy(ls);
            if (lb == 0) {
                const bool ok = CallAccept();
                g_area.accepted = true;
                std::uint64_t cur = 0, req = 0;
                game::ReadGameState(&cur, &req);
                Log("[story] area jump: the loading screen waited for Accept %.1f s; OnPressAccept %s (gs cur 0x%llX req 0x%llX)", Secs(g_area.ls_wait_since),
                    ok ? "called" : "FAULTED", static_cast<unsigned long long>(cur), static_cast<unsigned long long>(req));
                if (!ok) g_features &= ~kFAccept;
            } else if (lb < 0) {
                Log("[story] area jump: LoadBusy FAULTED; the Accept is off for this run");
                g_features &= ~kFAccept;
            }
        }
    }
    if (there && g_now - g_stand_since >= 3000) {
        double p[3] = {};
        ReadPos(player, p);
        Say(g_area_line, sizeof(g_area_line), "area jump: in area %d after %.1f s at %.1f %.1f %.1f (gs 0x%llX; player entity changed %s)%s", g_area.to, Secs(g_area.t0), p[0],
            p[1], p[2], static_cast<unsigned long long>(gs), player != g_area.player0 ? "yes" : "no",
            g_area.back        ? "; back at the origin"
            : g_area.to >= 500 ? " - a linear world entered this way has no mission: use story_area -1 to return"
                               : "");  // the open regions (0..400): their own world
        if (g_area.back) g_origin = Origin{};
        if (g_area.placed) {
            const bool fell = sr::ArrivalFell(g_area.target[2], p[2]);
            Log("[story] area jump: arrival %s; %.1f m from the pose, z %+.1f%s", m.arrival ? "NOT consumed (the spawn used another pose)" : "consumed by the spawn",
                std::sqrt((p[0] - g_area.target[0]) * (p[0] - g_area.target[0]) + (p[1] - g_area.target[1]) * (p[1] - g_area.target[1])), p[2] - g_area.target[2],
                fell ? " - FELL (no ground there)" : "");
            if (m.arrival) CallArrivalClear(AreaMgr());
            g_land = LandCheck{true, g_area.to, g_now + 5000, {g_area.target[0], g_area.target[1], g_area.target[2]}};
        }
        g_area.on = false;
    } else if (Secs(g_area.t0) > 110) {
        Say(g_area_line, sizeof(g_area_line), "area jump %d -> %d timed out (state: +0x28 %d +0x48 %u +0x4C %u; gs 0x%llX; Accept %s)", g_area.from, g_area.to,
            m.state, m.area, m.pending, static_cast<unsigned long long>(gs),
            g_area.accepted ? "pressed" : g_area.ls_wait_since > 0 ? "not pressed (the screen was not ready)" : "never asked");
        if (g_area.placed && m.arrival) CallArrivalClear(AreaMgr());  // an unused arrival must not place the next spawn
        g_area.on = false;
    }
}

// ---------------------------------------------------------------- story_order
struct OrderRes {
    std::uintptr_t res = 0, info = 0, point = 0;
    std::uint64_t id = 0;
    int order = 0;
    bool main = false;
    int episode = -1, area = -1, point_area = -1;
    double point_pos[3] = {};
    std::uint8_t open0 = 0, open1 = 0, ostate = 0;
    std::uint16_t attempt = 0;
    std::uint32_t flags = 0;
    const char* rtti = nullptr;  // the resource's RTTI name (G29: DSMainMissionResource, DSSubMissionResource, ...)
    bool ex = false;             // derives from DSExMissionResourceBase (a story order record: main / sub)
};
std::uintptr_t Ms() { return mem::Q(A(kMissionSystem)); }
// The main / sub list ({i32 n, i32 cap, Resource** data}), at most 1024 entries.
int ReadList(std::uintptr_t* out, int cap) {
    const std::uintptr_t ms = Ms();
    const std::uintptr_t list = ms ? mem::Q(ms + kMsList) : 0;
    std::int32_t n = 0;
    const std::uintptr_t items = list ? mem::Q(list + 8) : 0;
    if (!list || !mem::Rd(list, n) || n < 0 || n > cap || (n && !items)) return -1;
    if (n && !mem::Read(items, out, 8ull * static_cast<std::size_t>(n))) return -1;
    return n;
}
// false: `why` says why (the list is not there, no Order N, the info lookup faulted).
bool FillOrder(std::uintptr_t res, OrderRes* o, char* why, std::size_t cap) {
    *o = OrderRes{};
    o->res = res;
    std::uint16_t cat = 0xFFFF;
    std::int32_t order = 0;
    if (!mem::Rd(res + kResId, o->id) || !mem::Rd(res + kResOrder, order) || !mem::Rd(res + kResCat, cat)) return Put(why, cap, "the order resource is unreadable"), false;
    o->order = order;
    o->main = cat == 0;
    std::uint16_t area = 0xFFFF;
    if (mem::Rd(res + kResArea, area)) o->area = area;
    const char* rn = mem::RttiName(mem::RttiOf(res));
    o->rtti = rn;
    o->ex = rn && mem::DerivesFrom(mem::RttiOf(res), "DSExMissionResourceBase");
    std::int32_t ep = -1;
    if (o->main && rn && std::strcmp(rn, "DSMainMissionResource") == 0 && mem::Rd(res + kMainEpisode, ep)) o->episode = ep;
    const std::uintptr_t pt = mem::Q(res + kResOrderPoint);
    if (pt && mem::DerivesFrom(mem::RttiOf(pt), "DSDeliveryPointInfoResource")) {
        std::uint16_t pa = 0xFFFF;
        if (mem::Rd(pt + kPointArea, pa)) o->point_area = pa;
        if (mem::Read(pt + kPointTransform, o->point_pos, sizeof(o->point_pos))) o->point = pt;
    }
    if (!CallInfo(Ms() + kMsDb, o->id, &o->info)) {
        g_features &= ~(kFOrder | kFOrderLab | kFOrderFail);
        Put(g_off, sizeof(g_off), "story jump: the mission info lookup faulted");
        return Put(why, cap, "the mission info lookup faulted; the order tools are off for this run"), false;
    }
    if (o->info) {
        mem::Rd(o->info + kInfoOpen0, o->open0);
        mem::Rd(o->info + kInfoOpen1, o->open1);
        mem::Rd(o->info + kInfoOrderState, o->ostate);
        mem::Rd(o->info + kInfoState, o->attempt);
        mem::Rd(o->info + kInfoFlags, o->flags);
    }
    return true;
}
// G29 (round 37): every main / sub record with Order No. n, then sr::PickOrderRecord's pick (a running record, else the story
// order, never a DC nightmare rematch 20xxx / 25xxx that shares the Order No.: the old first match read Order 2 as 25320).
// `others` (optional) lists the records not picked: "; also with this Order No.: id I ([DC nightmare, ]rtti, area A, attempt T), ...".
bool FindOrder(int n, OrderRes* o, char* why, std::size_t cap, char* others = nullptr, std::size_t ocap = 0) {
    static std::uintptr_t list[1024];
    constexpr int kMaxCand = 8;
    static OrderRes cand[kMaxCand];
    sr::OrderCandidate pick[kMaxCand];
    if (others && ocap) others[0] = 0;
    const int count = ReadList(list, 1024);
    if (count < 0) return Put(why, cap, "the mission list is not there (not in a world)"), false;
    int nc = 0, more = 0;
    for (int i = 0; i < count; ++i) {
        std::uint8_t kind = 0xFF;
        std::int32_t order = 0;
        if (!list[i] || !mem::Rd(list[i] + kResKind, kind) || kind > 1 || !mem::Rd(list[i] + kResOrder, order) || order != n) continue;
        if (nc == kMaxCand) {
            ++more;
            continue;
        }
        const unsigned f0 = g_features;
        if (!FillOrder(list[i], &cand[nc], why, cap)) {
            if (f0 != g_features) return false;  // the info lookup faulted: the order tools are off, `why` says so
            continue;                            // this record is unreadable: the others still count
        }
        pick[nc].id = cand[nc].id;
        pick[nc].order_record = cand[nc].ex;
        pick[nc].has_info = cand[nc].info != 0;
        pick[nc].attempt = cand[nc].attempt;
        ++nc;
    }
    const int best = sr::PickOrderRecord(pick, nc);
    if (best < 0) return Put(why, cap, "no Order %d", n), false;
    *o = cand[best];
    if (others && ocap) {
        std::size_t len = 0;
        for (int i = 0; i < nc; ++i) {
            if (i == best || len + 1 >= ocap) continue;
            const int w = std::snprintf(others + len, ocap - len, "%s id %llu (%s%s, area %d, attempt %u)", len ? "," : "; also with this Order No.:",
                                        static_cast<unsigned long long>(cand[i].id), sr::NightmareMissionId(cand[i].id) ? "DC nightmare, " : "",
                                        cand[i].rtti ? cand[i].rtti : "?", cand[i].area, cand[i].attempt);
            if (w < 0) break;
            len += static_cast<std::size_t>(w) < ocap - len ? static_cast<std::size_t>(w) : ocap - len - 1;
        }
        if (more && len + 1 < ocap) std::snprintf(others + len, ocap - len, " and %d more", more);
    }
    return true;
}
// The running main orders (attempt 4 / 0x800): their count, the first one's Order No. other than `except`.
int RunningMain(int except, OrderRes* first) {
    static std::uintptr_t list[1024];
    const int count = ReadList(list, 1024);
    int n = 0;
    for (int i = 0; i < count; ++i) {
        std::uint8_t kind = 0xFF;
        std::uint16_t cat = 0xFFFF;
        if (!list[i] || !mem::Rd(list[i] + kResKind, kind) || kind > 1 || !mem::Rd(list[i] + kResCat, cat) || cat != 0) continue;
        OrderRes o;
        char why[120];
        if (!FillOrder(list[i], &o, why, sizeof(why)) || !o.info || !sr::AttemptRunning(o.attempt) || o.order == except) continue;
        if (n++ == 0 && first) *first = o;
    }
    return n;
}
void OrderText(const OrderRes& o, char* out, std::size_t cap) {
    char pt[96] = "no order point";
    if (o.point) Put(pt, sizeof(pt), "order point area %d at %.1f %.1f %.1f", o.point_area, o.point_pos[0], o.point_pos[1], o.point_pos[2]);
    Put(out, cap, "order %d: id %llu %s ep %d area %d; open 0x28=%u 0x29=%u order 0x2A=%u attempt 0x2C=%u flags 0x30=0x%X; %s%s", o.order,
        static_cast<unsigned long long>(o.id), o.main ? "main" : "sub", o.episode, o.area, o.open0, o.open1, o.ostate, o.attempt, o.flags, pt, o.info ? "" : " [no info]");
}
int CurrentEpisode() {
    sr::Summary s;
    return story::ReadNow(&s) ? s.episode : -1;
}
std::uintptr_t Goals() {
    const std::uintptr_t rs = mem::Q(A(kGoalsHolder));
    const std::uintptr_t data = rs ? mem::Q(rs + kResData) : 0;
    const std::uintptr_t goals = data ? mem::Q(data + kDataGoals) : 0;
    const char* n = goals ? mem::RttiName(mem::RttiOf(goals)) : nullptr;
    return n && std::strcmp(n, "DSMissionGoalsResource") == 0 ? goals : 0;
}
// &Episodes[i]->+8 (the episode resource's GUID), 0 when i is out of the array.
std::uintptr_t EpisodeGuid(int i) {
    const std::uintptr_t goals = Goals();
    std::int32_t n = 0;
    if (!goals || !mem::Rd(goals + kEpCount, n) || i < 0 || i >= n || n > 64) return 0;
    const std::uintptr_t ep = mem::Q(mem::Q(goals + kEpData) + 8ull * static_cast<unsigned>(i));
    return ep ? ep + 8 : 0;
}

// ---------------------------------------------------------------- story_order_id (round 35 S2, route C)
// A mission by its id rather than its Order No.: the post-game missions the Order No. list does not reach (the Higgs rematch,
// 20615). The info is the game's own lookup (0x14333B210, by id); the resource, when the main / sub list has one with that id,
// adds its order point and episode. Ops 0 log, 5 go to its order point, 1 start (0x1433B80A0(MS, id, 0, 0): its CanStart, then
// the start queued). Never a complete or a fail (no op 2 / 4), never on the guest, the same gates as story_order 1. It never
// sets the episode: a mission of a later episode is refused.
bool FindById(std::uint64_t id, OrderRes* o, char* why, std::size_t cap) {
    static std::uintptr_t list[1024];
    const int count = ReadList(list, 1024);
    if (count < 0) return Put(why, cap, "the mission list is not there (not in a world)"), false;
    for (int i = 0; i < count; ++i) {
        std::uint64_t rid = 0;
        if (!list[i] || !mem::Rd(list[i] + kResId, rid) || rid != id) continue;
        return FillOrder(list[i], o, why, cap);
    }
    *o = OrderRes{};  // not in the list: the info alone
    o->id = id;
    o->order = -1;
    const std::uintptr_t ms = Ms();
    if (!ms) return Put(why, cap, "no mission system (not in a world)"), false;
    if (!CallInfo(ms + kMsDb, id, &o->info)) {
        g_features &= ~(kFOrder | kFOrderLab | kFOrderFail);
        Put(g_off, sizeof(g_off), "story jump: the mission info lookup faulted");
        return Put(why, cap, "the mission info lookup faulted; the order tools are off for this run"), false;
    }
    if (o->info) {
        mem::Rd(o->info + kInfoOpen0, o->open0);
        mem::Rd(o->info + kInfoOpen1, o->open1);
        mem::Rd(o->info + kInfoOrderState, o->ostate);
        mem::Rd(o->info + kInfoState, o->attempt);
        mem::Rd(o->info + kInfoFlags, o->flags);
    }
    return true;
}
bool OrderIdCmd(int op, double idv, char* msg, std::size_t cap) {
    if (g_session.role == 2) return Put(msg, cap, "story_order_id: never on the guest (the host's or a solo sandbox only)"), false;
    if (!sr::OrderIdOpOk(op)) return Put(msg, cap, "story_order_id: 0 id log, 5 id go to its order point, 1 id start (no complete, no fail)"), false;
    if (!sr::OrderIdOk(idv)) return Put(msg, cap, "story_order_id: a mission id (1 .. 4294967295)"), false;
    const std::uint64_t id = static_cast<std::uint64_t>(idv);
    const unsigned long long idl = static_cast<unsigned long long>(id);
    char why[200] = {};
    OrderRes o;
    if (op == 0) {
        if (!Has(kFOrder, msg, cap)) return false;
        if (!FindById(id, &o, why, sizeof(why))) return Say(g_order_line, sizeof(g_order_line), "order id %llu: %s", idl, why), Put(msg, cap, "%s", why), false;
        if (!o.info && o.order < 0)
            return Say(g_order_line, sizeof(g_order_line), "order id %llu: no mission with that id in this world", idl), Put(msg, cap, "%s", g_order_line), false;
        char t[300], b[200];
        OrderText(o, t, sizeof(t));
        const char* w = (g_features & kFGate) ? Gate(sr::JumpTier::sandbox, false, b, sizeof(b), true) : "off (game build differs)";
        Say(g_order_line, sizeof(g_order_line), "order id %llu: %s; %s; start gate %s%s", idl, o.order >= 0 ? "in the Order list" : "not in the Order list", t,
            w ? ": " : "free", w ? w : "");
        return Put(msg, cap, "%s", g_order_line), true;
    }
    if (!Has(kFOrder | kFGate, msg, cap)) return false;
    char b[200];
    if (const char* w = Gate(sr::JumpTier::sandbox, false, b, sizeof(b), op != 5))
        return Say(g_order_line, sizeof(g_order_line), "order id %llu: refused: %s", idl, w), Put(msg, cap, "%s", w), false;
    if (g_order.kind != OrderRun::none) return Put(msg, cap, "order %d is still being watched", g_order.order), false;
    if (!FindById(id, &o, why, sizeof(why))) return Say(g_order_line, sizeof(g_order_line), "order id %llu: %s", idl, why), Put(msg, cap, "%s", why), false;
    if (!o.info) return Say(g_order_line, sizeof(g_order_line), "order id %llu: no mission info in this world", idl), Put(msg, cap, "%s", g_order_line), false;
    const int cur_area = CurrentArea();
    if (op == 5) {
        if (!o.point) return Say(g_order_line, sizeof(g_order_line), "order id %llu: no readable order point", idl), Put(msg, cap, "%s", g_order_line), false;
        if (o.point_area != cur_area) {
            Say(g_order_line, sizeof(g_order_line), "order id %llu starts in area %d (you are in %d): story_area %d first, or a story point there", idl, o.point_area,
                cur_area, o.point_area);
            return Put(msg, cap, "%s", g_order_line), false;
        }
        HostNote();
        const double v[3] = {o.point_pos[0], o.point_pos[1], o.point_pos[2]};
        char m[200] = {};
        const bool ok = dev::Command(dev::Op::go_to, v, m, sizeof(m));
        Say(g_order_line, sizeof(g_order_line), "order id %llu: go to its order point %.1f %.1f %.1f: %s", idl, v[0], v[1], v[2], m);
        return Put(msg, cap, "%s", m), ok;
    }
    // op 1: story_order 1's checks, then the start
    sr::OrderStartIn in;
    in.order_no = o.order;
    in.id = o.id;
    in.order_state = o.ostate;
    in.attempt = o.attempt;
    OrderRes other;
    if (RunningMain(o.order, &other) > 0) in.other_running_order = other.order;
    in.start_area = o.point ? o.point_area : -1;
    in.current_area = cur_area;
    if (!sr::OrderStartCheck(in, why, sizeof(why)))
        return Say(g_order_line, sizeof(g_order_line), "order id %llu start refused: %s", idl, why), Put(msg, cap, "%s", why), false;
    const int ep_now = CurrentEpisode();
    if (o.episode >= 0 && ep_now >= 0 && ep_now < o.episode)
        return Say(g_order_line, sizeof(g_order_line), "order id %llu start refused: it needs episode %d (now %d); story_order_id never sets the episode", idl,
                   o.episode, ep_now),
               Put(msg, cap, "%s", g_order_line), false;
    HostNote();
    const int r = CallOrder(A(kOrderStart), Ms(), o.id);
    if (r < 0) {
        g_features &= ~kFOrder;
        return Say(g_order_line, sizeof(g_order_line), "order id %llu: the start FAULTED; the order tools are off for this run", idl), Put(msg, cap, "%s", g_order_line),
               false;
    }
    if (r == 0)
        return Say(g_order_line, sizeof(g_order_line), "order id %llu: the game refused the start (CanStart: its conditions, a pending op or capacity)", idl),
               Put(msg, cap, "%s", g_order_line), false;
    g_order = OrderRun{};
    g_order.kind = OrderRun::start;
    g_order.by_id = true;
    g_order.order = o.order;
    g_order.id = o.id;
    g_order.t0 = g_now;
    g_order.attempt = o.attempt;
    g_order.ostate = o.ostate;
    Say(g_order_line, sizeof(g_order_line), "order id %llu start requested (Order %d, attempt %u, order state %u)", idl, o.order, o.attempt, o.ostate);
    return Put(msg, cap, "%s", g_order_line), true;
}

// ---------------------------------------------------------------- story_scene (round 35 rematch, route 1)
// A mission's large scene by its mission id: 0 log, 1 on (ActivateMissionLargeScene(&guid, 1)), 2 off (.., 0). The mission's
// GUID is its resource's ObjectUUID (+8) when the Order list has it, else storyrules::MissionGuidOf's table; either way the
// game's own GUID lookup must find a resource whose id (+0x38) is the one asked for. Never on the guest; every op on a sandboxed
// save only (story_order_id's tier), never while a load runs. 1 / 2 only for 615 / 20615 / 20610 (sr::SceneWriteRefusal): on
// only while the mission's own order runs in its area with BossBattle; off never during a cutscene, an order or a boss fight.
// Op 1 starts a 1 Hz watch for 60 s. The log is not strictly read only: it calls the resource's getters and the game's bool get,
// and IsRunning only when the game's scene list is already filled (see kSceneEntry).
char g_scene_line[240] = {};
struct SceneFacts {
    std::uintptr_t res = 0, act = 0, unload = 0;
    std::uint8_t large[16] = {};
    int act_v = -1, unload_v = -1, running = -1;  // -1 none / unreadable
};
struct SceneWatch {
    bool on = false;
    std::uint64_t id = 0;
    std::uint8_t guid[16] = {};
    double t0 = 0, next = 0;
};
SceneWatch g_scene_watch;
std::uintptr_t ResOfId(std::uint64_t id) {  // the Order list's resource with this id, 0 none (memory reads only)
    static std::uintptr_t list[1024];
    const int count = ReadList(list, 1024);
    for (int i = 0; i < count; ++i) {
        std::uint64_t rid = 0;
        if (list[i] && mem::Rd(list[i] + kResId, rid) && rid == id) return list[i];
    }
    return 0;
}
// The mission's GUID; `src` names where it came from. false: none known.
bool SceneGuid(std::uint64_t id, std::uint8_t (&g)[16], const char** src) {
    const std::uintptr_t res = ResOfId(id);
    if (res && mem::Read(res + kResGuid, g, sizeof(g))) {
        bool zero = true;
        for (std::uint8_t b : g) zero = zero && b == 0;
        if (!zero) return *src = "its Order list resource +8", true;
    }
    if (sr::MissionGuidOf(id, g)) return *src = "the table (not in the Order list)", true;
    return false;
}
// A virtual getter of the resource, called only when its vtable slot points into ds.exe's .text. false: not called / faulted.
bool ResGetter(std::uintptr_t res, std::uintptr_t off, std::uintptr_t* out) {
    const std::uintptr_t vt = mem::Q(res);
    const std::uintptr_t fn = vt ? mem::Q(vt + off) : 0;
    *out = 0;
    return fn && mem::InText(fn) && CallGetter(fn, res, out);
}
// A fault inside the game's FactDatabase code: the bool get 0x141AFCC10 holds the SRW lock at db+0x18 shared, the bool set
// 0x141AFD260 (and so ActivateMissionLargeScene, whose listeners run under it) holds it exclusive, then the critical section
// at db+0x30 around the listeners. The SEH unwind skips their release, so the lock may stay held and the game thread's next
// fact access may hang. Not a recovery: every fact-writing tool goes off and the log says to restart the game.
void FactDbFaulted(const char* what) {
    g_features &= ~(kFScene | kFCutFact | kFIntFact);
    Put(g_off, sizeof(g_off), "story jump: %s faulted (the FactDatabase may still be locked: restart the game)", what);
    Log("[story] %s FAULTED: the FactDatabase lock may still be held (the game may hang at its next fact access); story_scene and "
        "story_cut's play fact are off for this run: restart the game",
        what);
}
// The scene's facts now. false: `why` (no resource for the GUID, a wrong id, a getter not callable, a fault).
bool ReadSceneFacts(std::uint64_t id, const std::uint8_t (&g)[16], SceneFacts* f, char* why, std::size_t cap) {
    *f = SceneFacts{};
    const std::uintptr_t ms = Ms();
    if (!ms) return Put(why, cap, "no mission system (not in a world)"), false;
    if (!CallResByGuid(ms + kMsDb, g, &f->res)) {
        g_features &= ~kFScene;
        Put(g_off, sizeof(g_off), "story jump: the mission-by-GUID lookup faulted");
        return Put(why, cap, "the mission-by-GUID lookup FAULTED; story_scene is off for this run"), false;
    }
    if (!f->res) return Put(why, cap, "the game's GUID lookup (0x14333B970) has no mission resource for that GUID"), false;
    std::uint64_t rid = 0;
    if (!mem::Rd(f->res + kResId, rid)) return Put(why, cap, "the mission resource is unreadable"), false;
    if (rid != id) return Put(why, cap, "the resource that GUID finds is mission %llu, not %llu", static_cast<unsigned long long>(rid), static_cast<unsigned long long>(id)), false;
    std::uintptr_t large = 0;
    if (!ResGetter(f->res, kVtSceneFact, &f->act) || !ResGetter(f->res, kVtSceneUnload, &f->unload) || !ResGetter(f->res, kVtLargeScene, &large))
        return Put(why, cap, "the resource's scene getters (vtable +0x148 / +0x150 / +0x158) are not callable"), false;
    if (large) mem::Read(large, f->large, sizeof(f->large));
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (db && f->act) f->act_v = CallBoolGetCtx(db, A(kSceneCtx), f->act);
    if (db && f->unload) f->unload_v = CallBoolGetCtx(db, A(kSceneCtx), f->unload);
    if ((f->act && f->act_v < 0) || (f->unload && f->unload_v < 0)) {  // the bool get holds db+0x18 shared: a fault may leave it held
        FactDbFaulted("the DSMissionSceneContext bool get");
        return Put(why, cap, "the bool get FAULTED; the FactDatabase may be locked: story_scene and story_cut's play fact are off, restart the game"), false;
    }
    // IsRunning only when the game's scene list 1 ([MS+8]+0x30) is already filled: else 0x1433A6F30 would fill it (-2: not read)
    const std::uintptr_t q = mem::Q(ms + kMsScenes);
    std::int32_t n = 0;
    f->running = q && mem::Rd(q + kSceneList1, n) && n > 0 ? CallSceneRunning(g) : -2;  // -1: faulted (logged as such)
    return true;
}
bool LargeSet(const SceneFacts& f) {
    for (std::uint8_t b : f.large)
        if (b) return true;
    return false;
}
// The order's info now (attempt +0x2C, order state +0x2A, flags +0x30); false when unreadable.
bool OrderInfoNow(std::uint64_t id, std::uint16_t* attempt, std::uint8_t* ostate, std::uint32_t* flags) {
    const std::uintptr_t ms = Ms();
    std::uintptr_t info = 0;
    if (!ms || !(g_features & kFOrder) || !CallInfo(ms + kMsDb, id, &info) || !info) return false;
    return mem::Rd(info + kInfoState, *attempt) && mem::Rd(info + kInfoOrderState, *ostate) && mem::Rd(info + kInfoFlags, *flags);
}
void SceneStateText(std::uint64_t id, const SceneFacts& f, char* out, std::size_t cap) {
    const std::uint64_t gs = Gs();
    std::uint16_t attempt = 0;
    std::uint8_t ostate = 0;
    std::uint32_t flags = 0;
    char ord[96] = "order info unreadable";
    if (OrderInfoNow(id, &attempt, &ostate, &flags)) Put(ord, sizeof(ord), "order attempt %u state %u flags 0x%X", attempt, ostate, flags);
    const MgrState m = ReadMgr();
    Put(out, cap, "scene fact %d, unloading fact %d, running %d; BossBattle %d, HiggsFight %d; %s; area %d pending %u; gs 0x%llX", f.act_v, f.unload_v, f.running,
        (gs & kGsBossBattle) ? 1 : 0, (gs & kGsHiggsFight) ? 1 : 0, ord, m.ok && m.valid ? static_cast<int>(m.area) : -1, m.pending, static_cast<unsigned long long>(gs));
}
bool SceneCmd(int op, double idv, char* msg, std::size_t cap) {
    if (g_session.role == 2) return Put(msg, cap, "story_scene: never on the guest (the host's or a solo sandbox only)"), false;
    if (!sr::SceneOpOk(op)) return Put(msg, cap, "story_scene: 0 id log, 1 id large scene on, 2 id off"), false;
    if (!sr::OrderIdOk(idv)) return Put(msg, cap, "story_scene: a mission id (1 .. 4294967295)"), false;
    if (!Has(kFScene | kFGate, msg, cap)) return false;
    const std::uint64_t id = static_cast<std::uint64_t>(idv);
    const unsigned long long idl = static_cast<unsigned long long>(id);
    char b[200];
    // every op: the sandbox tier (as story_order_id 1). The log calls the resource's scene getters (not decompiled) and may
    // run during a cutscene; on / off never during one (off must not unload the scene under its own cutscene)
    const char* w = Gate(sr::JumpTier::sandbox, op == 0, b, sizeof(b), true);
    if (w) return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: refused: %s", idl, w), Put(msg, cap, "%s", w), false;
    if (op != 0) {  // on only inside the mission's own running order, in its area, with BossBattle; off never under an order / a fight
        sr::SceneWriteIn in;
        in.op = op;
        in.id = id;
        std::uint8_t ostate = 0;
        std::uint32_t flags = 0;
        in.info_ok = OrderInfoNow(id, &in.attempt, &ostate, &flags);
        in.current_area = CurrentArea();
        const std::uint64_t gs = Gs();
        in.boss_battle = (gs & kGsBossBattle) != 0;
        in.higgs_fight = (gs & kGsHiggsFight) != 0;
        if (const char* r = sr::SceneWriteRefusal(in))
            return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: refused: %s (order attempt %u, area %d, BossBattle %d, HiggsFight %d)", idl, r,
                       in.info_ok ? in.attempt : 0u, in.current_area, in.boss_battle ? 1 : 0, in.higgs_fight ? 1 : 0),
                   Put(msg, cap, "%s", g_scene_line), false;
    }
    std::uint8_t g[16] = {};
    const char* src = "";
    if (!SceneGuid(id, g, &src))
        return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: no GUID known (not in the Order list; the table has 615 20615 20610)", idl),
               Put(msg, cap, "%s", g_scene_line), false;
    char gt[40], why[200] = {};
    sr::GuidText(g, gt, sizeof(gt));
    SceneFacts f0;
    if (!ReadSceneFacts(id, g, &f0, why, sizeof(why)))
        return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu (%s from %s): %s", idl, gt, src, why), Put(msg, cap, "%s", g_scene_line), false;
    char lt[40], st[300];
    sr::GuidText(f0.large, lt, sizeof(lt));
    SceneStateText(id, f0, st, sizeof(st));
    Log("[story] scene id %llu: mission %s (from %s), resource %p (id %llu); activation fact %p, unloading fact %p, large scene %s (DSMissionSceneContext)", idl, gt,
        src, reinterpret_cast<void*>(f0.res), idl, reinterpret_cast<void*>(f0.act), reinterpret_cast<void*>(f0.unload), LargeSet(f0) ? lt : "none");
    if (op == 0) {
        Say(g_scene_line, sizeof(g_scene_line), "scene id %llu now: %s", idl, st);
        return Put(msg, cap, "%s", g_scene_line), true;
    }
    if (!f0.act || f0.act == f0.unload || !LargeSet(f0))
        return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: refused: ActivateMissionLargeScene would do nothing (activation fact %s, large scene %s)", idl,
                   !f0.act ? "none" : f0.act == f0.unload ? "the same as the unloading fact" : "set", LargeSet(f0) ? "set" : "none"),
               Put(msg, cap, "%s", g_scene_line), false;
    const std::uint8_t on = op == 1 ? 1 : 0;
    Log("[story] scene id %llu before %s: %s", idl, on ? "on" : "off", st);
    HostNote();
    if (!CallActivateScene(g, on)) {  // its fact set holds the FactDatabase lock and runs the listeners: not recoverable
        FactDbFaulted("ActivateMissionLargeScene");
        return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: ActivateMissionLargeScene FAULTED; the FactDatabase may be locked: restart the game", idl),
               Put(msg, cap, "%s", g_scene_line), false;
    }
    SceneFacts f1;
    if (!ReadSceneFacts(id, g, &f1, why, sizeof(why)))
        return Say(g_scene_line, sizeof(g_scene_line), "scene id %llu: %s called; the read after: %s", idl, on ? "on" : "off", why), Put(msg, cap, "%s", g_scene_line), true;
    SceneStateText(id, f1, st, sizeof(st));
    Say(g_scene_line, sizeof(g_scene_line), "scene id %llu %s: ActivateMissionLargeScene(%s, %u) called; scene fact %d -> %d, unloading fact %d -> %d, running %d -> %d", idl,
        on ? "on" : "off", gt, on, f0.act_v, f1.act_v, f0.unload_v, f1.unload_v, f0.running, f1.running);
    Log("[story] scene id %llu after %s: %s", idl, on ? "on" : "off", st);
    if (on) {
        g_scene_watch = SceneWatch{};
        g_scene_watch.on = true;
        g_scene_watch.id = id;
        std::memcpy(g_scene_watch.guid, g, sizeof(g));
        g_scene_watch.t0 = g_now;
        g_scene_watch.next = g_now + 1000;
        Log("[story] scene watch id %llu: 1 Hz for 60 s", idl);
    } else if (g_scene_watch.on && g_scene_watch.id == id) {
        g_scene_watch.on = false;
        Log("[story] scene watch id %llu: ended by story_scene 2", idl);
    }
    return Put(msg, cap, "%s", g_scene_line), true;
}
// 1 Hz after story_scene 1, for 60 s (the log's reads: no write, no lazy fill; skipped while no world or a load runs).
void SceneWatchTick() {
    if (!g_scene_watch.on || g_now < g_scene_watch.next) return;
    g_scene_watch.next += 1000;
    if (g_scene_watch.next < g_now) g_scene_watch.next = g_now + 1000;
    const double t = Secs(g_scene_watch.t0);
    const unsigned long long idl = static_cast<unsigned long long>(g_scene_watch.id);
    if (t > 60.5) {
        g_scene_watch.on = false;
        Log("[story] scene watch id %llu: done (60 s)", idl);
        return;
    }
    std::uint64_t state = 0;
    std::uint32_t load = 0;
    if (!(g_features & kFScene) || !Player() || !game::ReadStopGates(&state, &load) || load) return Log("[story] scene watch id %llu +%.0f s: no world now (a load or off)", idl, t);
    SceneFacts f;
    char why[200] = {}, st[300];
    if (!ReadSceneFacts(g_scene_watch.id, g_scene_watch.guid, &f, why, sizeof(why))) return Log("[story] scene watch id %llu +%.0f s: %s", idl, t, why);
    SceneStateText(g_scene_watch.id, f, st, sizeof(st));
    Log("[story] scene watch id %llu +%.0f s: %s", idl, t, st);
}

bool OrderCmd(int op, int n, char* msg, std::size_t cap) {
    char why[200] = {};
    OrderRes o;
    if (op == 0) {
        if (!Has(kFOrder, msg, cap)) return false;
        char also[240] = {};
        if (!FindOrder(n, &o, why, sizeof(why), also, sizeof(also))) return Say(g_order_line, sizeof(g_order_line), "order %d: %s", n, why), Put(msg, cap, "%s", why), false;
        char t[300], b[200];
        OrderText(o, t, sizeof(t));
        // the start's gate now (scenarios wait for "start gate free" with this read-only op)
        const char* w = (g_features & kFGate) ? Gate(sr::JumpTier::sandbox, false, b, sizeof(b), true) : "off (game build differs)";
        Say(g_order_line, sizeof(g_order_line), "%s; start gate %s%s", t, w ? ": " : "free", w ? w : "");
        // G29: which record "Order N" resolved to, and the others that share its Order No.
        Log("[story] order %d record: id %llu %s%s, attempt %u%s%s", n, static_cast<unsigned long long>(o.id), o.rtti ? o.rtti : "?",
            sr::NightmareMissionId(o.id) ? " (DC nightmare)" : "", o.attempt, sr::AttemptRunning(o.attempt) ? " (running)" : "", also);
        return Put(msg, cap, "%s", t), true;
    }
    const sr::JumpTier tier = op == 2 || op == 4 ? sr::JumpTier::lab : sr::JumpTier::sandbox;
    const unsigned need = op == 2 ? kFOrderLab : op == 4 ? kFOrderFail : kFOrder;
    if (op != 1 && op != 2 && op != 4 && op != 5) return Put(msg, cap, "story_order: 0 N log, 5 N go to its start, 1 N start; lab: 2 [N] complete, 4 N fail"), false;
    if (!Has(need | kFGate, msg, cap)) return false;
    char b[200];
    // Round 39 (G41): on the guest only a complete (op 2), only in a hidden run and only with the guest lock on (it refuses it).
    // GitHub issue #37 (order_cargo_once): a start (op 1) on the guest too, only in a hidden run with the refusal on, and only of an
    // order the host has in progress (checked below): the stand-in for her terminal's accept of his order (refused by the hook).
    const bool once_test = op == 1 && automation::Enabled() && storylock::OnceOn();
    const bool lock_test = (op == 2 && automation::Enabled() && storylock::Active()) || once_test;
    // (the guest's lock-test pass of the gate is the lab tier's: her saves redirected, a hidden run)
    if (const char* w = Gate(once_test && g_session.role == 2 ? sr::JumpTier::lab : tier, false, b, sizeof(b), op != 5, lock_test))
        return Say(g_order_line, sizeof(g_order_line), "order %d: refused: %s", n, w), Put(msg, cap, "%s", w), false;
    if (g_order.kind != OrderRun::none) return Put(msg, cap, "order %d is still being watched", g_order.order), false;
    if (op == 2 && n <= 0) {
        OrderRes first;
        const int running = RunningMain(-1, &first);
        if (running == 0) return Say(g_order_line, sizeof(g_order_line), "order complete refused: no order running"), Put(msg, cap, "no order running"), false;
        if (running > 1) return Say(g_order_line, sizeof(g_order_line), "order complete refused: two orders run, give N"), Put(msg, cap, "two orders run, give N"), false;
        n = first.order;
    }
    if (!FindOrder(n, &o, why, sizeof(why))) return Say(g_order_line, sizeof(g_order_line), "order %d: %s", n, why), Put(msg, cap, "%s", why), false;
    if (!o.info) return Put(msg, cap, "Order %d has no mission info in this world", n), false;
    const int cur_area = CurrentArea();
    if (op == 5) {
        if (!o.point) return Put(msg, cap, "Order %d has no readable order point", n), false;
        if (o.point_area != cur_area) {
            Say(g_order_line, sizeof(g_order_line), "Order %d starts in area %d (you are in %d): story_area %d first, or a story point there", n, o.point_area, cur_area,
                o.point_area);
            return Put(msg, cap, "%s", g_order_line), false;
        }
        HostNote();
        const double v[3] = {o.point_pos[0], o.point_pos[1], o.point_pos[2]};
        char m[200] = {};
        const bool ok = dev::Command(dev::Op::go_to, v, m, sizeof(m));
        Say(g_order_line, sizeof(g_order_line), "order %d: go to its order point %.1f %.1f %.1f: %s", n, v[0], v[1], v[2], m);
        return Put(msg, cap, "%s", m), ok;
    }
    const std::uintptr_t ms = Ms();
    if (op == 1) {
        sr::OrderStartIn in;
        in.order_no = n;
        in.id = o.id;
        in.order_state = o.ostate;
        in.attempt = o.attempt;
        OrderRes other;
        if (o.main && RunningMain(n, &other) > 0) in.other_running_order = other.order;
        in.start_area = o.point ? o.point_area : -1;  // no order point: +0x88 is not the start area (Order 4 read 510, run 20261128-121322)
        in.current_area = cur_area;
        if (!sr::OrderStartCheck(in, why, sizeof(why))) return Say(g_order_line, sizeof(g_order_line), "order %d start refused: %s", n, why), Put(msg, cap, "%s", why), false;
        HostNote();
        const int ep_now = CurrentEpisode();
        bool ep_set = false;
        if (o.episode >= 0 && ep_now >= 0 && ep_now < o.episode) {
            if (!(g_features & kFEpisode))
                return Say(g_order_line, sizeof(g_order_line), "order %d start refused: it needs episode %d (now %d) and SetEpisode is off", n, o.episode, ep_now),
                       Put(msg, cap, "%s", g_order_line), false;
            const std::uintptr_t g = EpisodeGuid(o.episode);
            if (!g) return Put(msg, cap, "Order %d's episode %d is not in the Episodes array", n, o.episode), false;
            if (!CallSetEpisode(g)) {
                g_features &= ~kFEpisode;
                return Say(g_order_line, sizeof(g_order_line), "order %d: SetEpisode FAULTED; the episode set is off for this run", n), Put(msg, cap, "%s", g_order_line), false;
            }
            ep_set = true;
            Log("[story] order %d: episode set %d -> %d first (SetEpisode)", n, ep_now, o.episode);
        }
        if (once_test && g_session.role == 2 && !orders::HostHasOrder(g_now, static_cast<std::uint32_t>(o.id), nullptr, nullptr))
            return Say(g_order_line, sizeof(g_order_line), "order %d start refused: on the guest only an order the host has in progress (the order cargo once test)", n),
                   Put(msg, cap, "%s", g_order_line), false;
        const unsigned once0 = storylock::OnceRefusedCount();
        const int r = CallOrder(A(kOrderStart), ms, o.id);
        if (r <= 0 && ep_set) {  // the start did not happen: the episode back as it was
            const std::uintptr_t g0 = EpisodeGuid(ep_now);
            const bool back = g0 && CallSetEpisode(g0);
            Log("[story] order %d: the start did not happen; episode %d -> %d %s", n, o.episode, ep_now, back ? "restored" : "NOT restored");
        }
        if (r == 0 && storylock::OnceRefusedCount() != once0)  // GitHub issue #37: the start hook refused it (the host has it in progress)
            return Say(g_order_line, sizeof(g_order_line), "order %d start: refused by order cargo once (id %llu): the host has it in progress, its cargo is his", n,
                       static_cast<unsigned long long>(o.id)),
                   Put(msg, cap, "%s", g_order_line), false;
        if (r < 0) {
            g_features &= ~kFOrder;
            return Say(g_order_line, sizeof(g_order_line), "order %d: the start FAULTED; the order tools are off for this run", n), Put(msg, cap, "%s", g_order_line), false;
        }
        if (r == 0) return Say(g_order_line, sizeof(g_order_line), "order %d: the game refused the start (CanStart: pending op or capacity)", n), Put(msg, cap, "%s", g_order_line), false;
        g_order = OrderRun{};
        g_order.kind = OrderRun::start;
        Say(g_order_line, sizeof(g_order_line), "order %d start requested (id %llu, episode %d)", n, static_cast<unsigned long long>(o.id), o.episode);
    } else if (op == 2) {
        if (!sr::AttemptRunning(o.attempt))
            return Say(g_order_line, sizeof(g_order_line), "order %d complete refused: attempt state %u is not running (4 / 0x800)", n, o.attempt), Put(msg, cap, "%s", g_order_line), false;
        sr::Summary s;
        story::ReadNow(&s);
        HostNote();
        const unsigned locked0 = storylock::RefusedCount();
        const int r = CallOrder(A(kOrderSuccess), ms, o.id);
        if (r == 0 && storylock::RefusedCount() != locked0)  // round 39 G41: the guest lock's hook answered (her copy did not complete)
            return Say(g_order_line, sizeof(g_order_line), "order %d complete: refused by the guest lock (id %llu, attempt %u): it counts on the host's game", n,
                       static_cast<unsigned long long>(o.id), o.attempt),
                   Put(msg, cap, "%s", g_order_line), false;
        if (r < 0) {
            g_features &= ~kFOrderLab;
            return Say(g_order_line, sizeof(g_order_line), "order %d: the success call FAULTED; complete is off for this run", n), Put(msg, cap, "%s", g_order_line), false;
        }
        if (r == 0) return Say(g_order_line, sizeof(g_order_line), "order %d: the game refused (pending op)", n), Put(msg, cap, "%s", g_order_line), false;
        g_order = OrderRun{};
        g_order.kind = OrderRun::success;
        g_order.crc0 = s.crc;
        Say(g_order_line, sizeof(g_order_line), "order %d complete requested (id %llu, attempt %u)", n, static_cast<unsigned long long>(o.id), o.attempt);
    } else {  // 4
        if (!sr::AttemptRunning(o.attempt))
            return Say(g_order_line, sizeof(g_order_line), "order %d fail refused: attempt state %u is not running (4 / 0x800)", n, o.attempt), Put(msg, cap, "%s", g_order_line), false;
        HostNote();
        if (!CallOrderFail(ms, o.info)) {
            g_features &= ~kFOrderFail;
            return Say(g_order_line, sizeof(g_order_line), "order %d: the fail call FAULTED; fail is off for this run", n), Put(msg, cap, "%s", g_order_line), false;
        }
        g_order = OrderRun{};
        g_order.kind = OrderRun::fail;
        Say(g_order_line, sizeof(g_order_line), "order %d fail requested (id %llu, attempt %u)", n, static_cast<unsigned long long>(o.id), o.attempt);
    }
    g_order.order = n;
    g_order.id = o.id;
    g_order.t0 = g_now;
    g_order.attempt = o.attempt;
    g_order.ostate = o.ostate;
    return Put(msg, cap, "%s", g_order_line), true;
}
void OrderTick() {
    if (g_order.kind == OrderRun::none || g_now < g_order.next_poll) return;
    g_order.next_poll = g_now + 500;  // 2 Hz
    OrderRes o;
    char why[200] = {};
    char head[48];  // "order N", or story_order_id's "order id N"
    if (g_order.by_id) Put(head, sizeof(head), "order id %llu", static_cast<unsigned long long>(g_order.id));
    else Put(head, sizeof(head), "order %d", g_order.order);
    // by its id, also for story_order: the watch stays on the record the op acted on (G29: an Order No. has several records)
    const bool found = FindById(g_order.id, &o, why, sizeof(why));
    if (!found || !o.info) {
        Say(g_order_line, sizeof(g_order_line), "%s: no longer readable after %.1f s (%s)", head, Secs(g_order.t0), why[0] ? why : "no info");
        g_order.kind = OrderRun::none;
        return;
    }
    const double t = Secs(g_order.t0);
    if (o.attempt != g_order.attempt || o.ostate != g_order.ostate) {
        Log("[story] %s attempt %u -> %u, order state %u -> %u (%.1f s)%s", head, g_order.attempt, o.attempt, g_order.ostate, o.ostate, t,
            o.attempt == sr::kStateProgress ? ": running" : "");
        g_order.attempt = o.attempt;
        g_order.ostate = o.ostate;
    }
    if (g_order.kind == OrderRun::start) {
        if (o.attempt == sr::kStateProgress) {
            Say(g_order_line, sizeof(g_order_line), "%s started: attempt 4 after %.1f s: running", head, t);
            g_order.kind = OrderRun::none;
        } else if (t > 30) {
            Say(g_order_line, sizeof(g_order_line), "%s stalled at %u after 30 s", head, o.attempt);
            g_order.kind = OrderRun::none;
        }
    } else if (g_order.kind == OrderRun::success) {
        if (o.ostate == sr::kOrderCompleted) {  // the attempt goes 4 -> 1, not to success (run 20261128-122903)
            sr::Summary s;
            story::ReadNow(&s);
            char gate[160] = {};
            const int pg = game::PlacementGate(gate, sizeof(gate));
            Say(g_order_line, sizeof(g_order_line),
                "order %d completed by request after %.1f s (done_crc 0x%08X -> 0x%08X; menu open %s; gs 0x%llX). graph tail skipped: no end cutscene, no next order "
                "opened, no episode change",
                g_order.order, t, g_order.crc0, s.crc, pg == 1 || pg == 2 ? "yes" : "no", static_cast<unsigned long long>(Gs()));
            if (pg) Log("[story] order %d: after the complete Sam is not free: %s", g_order.order, gate);
            g_order.kind = OrderRun::none;
        } else if (t > 15) {
            Say(g_order_line, sizeof(g_order_line), "order %d complete not seen within 15 s (order state %u, attempt %u)", g_order.order, o.ostate, o.attempt);
            g_order.kind = OrderRun::none;
        }
    } else if (g_order.kind == OrderRun::fail) {
        if (!sr::AttemptRunning(o.attempt)) {
            Say(g_order_line, sizeof(g_order_line), "order %d failed by request after %.1f s (attempt %u, order state %u)", g_order.order, t, o.attempt, o.ostate);
            g_order.kind = OrderRun::none;
        } else if (t > 15) {
            Say(g_order_line, sizeof(g_order_line), "order %d fail not seen within 15 s (attempt %u)", g_order.order, o.attempt);
            g_order.kind = OrderRun::none;
        }
    }
}

// ---------------------------------------------------------------- story_episode
bool EpisodeCmd(int e, char* msg, std::size_t cap) {
    if (!Has(kFEpisode | kFGate, msg, cap)) return false;
    char b[200];
    if (const char* w = Gate(sr::JumpTier::sandbox, false, b, sizeof(b)))
        return Say(g_episode_line, sizeof(g_episode_line), "episode set refused: %s", w), Put(msg, cap, "%s", w), false;
    if (!Goals()) return Put(msg, cap, "no mission goals (not in a world)"), false;
    const std::uintptr_t g = EpisodeGuid(e);
    if (!g) return Put(msg, cap, "episode %d is not in the Episodes array (0..15)", e), false;
    HostNote();
    const int e0 = CurrentEpisode();
    if (!CallSetEpisode(g)) {
        g_features &= ~kFEpisode;
        return Say(g_episode_line, sizeof(g_episode_line), "episode set: SetEpisode FAULTED; off for this run"), Put(msg, cap, "%s", g_episode_line), false;
    }
    sr::Summary s;
    story::ReadNow(&s);
    Say(g_episode_line, sizeof(g_episode_line), "episode set %d -> %d (index fact %d, hash 0x%08X; matched %d)", e0, e, s.index_fact, s.hash_fact, s.episode);
    return Put(msg, cap, "%s", g_episode_line), s.episode == e;
}

// ---------------------------------------------------------------- story_cut
struct SceneInfo {
    std::uintptr_t scene = 0;
    std::uint8_t guid[16] = {};
    std::uint8_t started = 0, loaded = 0, activated = 0, start_req = 0, stop_req = 0, forced = 0;
    std::uint8_t autostart = 0, stream = 0, enabled = 0, content = 0, res = 0;
    float radius = 0;
    double pos[3] = {};  // the scene's origin (world)
};
// The scene array: every readable Scene (RTTI checked), at most `cap`; -1 when the array is not there.
int ReadScenes(SceneInfo* out, int cap) {
    const std::uintptr_t holder = mem::Q(A(kSceneArrayGlobal));
    std::int32_t n = 0;
    const std::uintptr_t data = holder ? mem::Q(holder + 0x28) : 0;
    if (!holder || !mem::Rd(holder + 0x20, n) || n < 0 || n > 4096 || (n && !data)) return -1;
    static std::uintptr_t ptrs[4096];
    if (n && !mem::Read(data, ptrs, 8ull * static_cast<std::size_t>(n))) return -1;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        const std::uintptr_t sc = ptrs[i];
        if (!sc || !mem::DerivesFrom(mem::RttiOf(sc), "Scene")) continue;
        SceneInfo& s = out[k];
        s = SceneInfo{};
        s.scene = sc;
        if (!mem::Read(sc + kSceneGuid, s.guid, 16)) continue;
        mem::Rd(sc + kSceneStarted, s.started);
        mem::Rd(sc + kSceneLoaded, s.loaded);
        mem::Rd(sc + kSceneActivated, s.activated);
        mem::Rd(sc + kSceneStartReq, s.start_req);
        mem::Rd(sc + kSceneStopReq, s.stop_req);
        mem::Rd(sc + kSceneForcedFlag, s.forced);
        mem::Rd(sc + kSceneAutoStart, s.autostart);
        mem::Rd(sc + kSceneStream, s.stream);
        mem::Rd(sc + kSceneEnabled, s.enabled);
        mem::Rd(sc + kSceneContent, s.content);
        mem::Rd(sc + kSceneRes, s.res);
        mem::Rd(sc + kSceneRadius, s.radius);
        mem::Read(sc + kScenePos, s.pos, sizeof(s.pos));
        ++k;
    }
    return k;
}
SceneInfo g_scenes[4096];
// The loaded Scene of demo row `row`, 0 when not in the array. `rows` (cut_rows): a Scene GUID issue #2 r5 stage 0 added
// (DemoRow::since 4) counts only from that level (cat::DemoSceneAt); the dev ops pass kRowsMax (every known GUID).
std::uintptr_t SceneOfRow(int row, SceneInfo* info, int rows = cat::kRowsMax) {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return 0;
    const std::uint8_t* sg = cat::DemoSceneAt(*d, rows);
    if (cat::GuidZero(sg)) return 0;
    const int n = ReadScenes(g_scenes, 4096);
    for (int i = 0; i < n; ++i)
        if (std::memcmp(g_scenes[i].guid, sg, 16) == 0) {
            if (info) *info = g_scenes[i];
            return g_scenes[i].scene;
        }
    return 0;
}
const char* SceneWord(const SceneInfo& s) {
    return s.activated ? "activated" : s.started ? (s.loaded ? "started, not activated" : "started, content not loaded") : "not started";
}
// "stream 2 res 2 content 1 (spawned) enabled 1 autostart 1 forced 0 radius 400 m"
void SceneText(const SceneInfo& s, char* out, std::size_t cap) {
    const char* cw = s.content == 1 ? "spawned" : s.content == 0 ? "spawning" : s.content == 2 ? "destroying" : s.content == 3 ? "none" : "?";
    double sam[3] = {};
    const bool have = ReadPos(Player(), sam);
    std::snprintf(out, cap, "stream %u res %u content %u (%s) enabled %u autostart %u forced %u radius %.0f m; origin %.1f %.1f %.1f, %s%.0f m from Sam",
                  s.stream, s.res, s.content, cw, s.enabled, s.autostart, s.forced, s.radius, s.pos[0], s.pos[1], s.pos[2], have ? "" : "? ",
                  have ? Dist(sam, s.pos) : 0.0);
}
SceneInfo SceneNow(std::uintptr_t sc, bool* present) {
    const int n = ReadScenes(g_scenes, 4096);
    for (int i = 0; i < n; ++i)
        if (g_scenes[i].scene == sc) return *present = true, g_scenes[i];
    *present = false;
    return SceneInfo{};
}

// The sequence networks (read only, without the registry's lock: we are on the game thread, every read is guarded).
struct NetInfo {
    std::uintptr_t inst = 0, res = 0, ent = 0;
    std::uint8_t guid[16] = {};
    std::int32_t busy_a = 0;
    std::uint64_t busy_b = 0, busy_c = 0;
    std::uint8_t req = 0, started = 0, autos = 0, gated = 0;
    bool Idle() const { return busy_a == 0 && busy_b == 0 && busy_c == 0; }
};
bool ReadNet(std::uintptr_t inst, NetInfo* x) {
    *x = NetInfo{};
    x->inst = inst;
    if (!inst || !mem::Rd(inst + kNetRes, x->res) || !mem::Rd(inst + kNetEnt, x->ent)) return false;
    if (!mem::Rd(inst + kNetBusyA, x->busy_a) || !mem::Rd(inst + kNetBusyB, x->busy_b) || !mem::Rd(inst + kNetBusyC, x->busy_c)) return false;
    mem::Rd(inst + kNetStartReq, x->req);
    mem::Rd(inst + kNetStarted, x->started);
    if (x->res) {
        mem::Read(x->res + kNetResGuid, x->guid, 16);
        mem::Rd(x->res + kNetResAuto, x->autos);
        mem::Rd(x->res + kNetResGated, x->gated);
    }
    return true;
}
int ReadNets(NetInfo* out, int cap) {
    const std::uintptr_t reg = mem::Q(A(kNetRegGlobal));
    std::int32_t n = 0;
    const std::uintptr_t data = reg ? mem::Q(reg + 8) : 0;
    if (!reg || !mem::Rd(reg, n) || n < 0 || n > 4096 || (n && !data)) return -1;
    static std::uintptr_t ptrs[4096];
    if (n && !mem::Read(data, ptrs, 8ull * static_cast<std::size_t>(n))) return -1;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i)
        if (ReadNet(ptrs[i], &out[k])) ++k;
    return k;
}
NetInfo g_nets[1024];
// The scene's entities (entity = *entry - 0x20, 24-byte entries; the layout of its teardown 0x14241AFD0), at most `cap`; -1
// when unreadable.
int SceneEntities(std::uintptr_t sc, std::uintptr_t* out, int cap) {
    std::int32_t n = 0;
    std::uintptr_t data = 0;
    if (!mem::Rd(sc + kSceneEntN, n) || !mem::Rd(sc + kSceneEnts, data) || n < 0 || n > 65536 || (n && !data)) return -1;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        std::uintptr_t e = 0;
        if (mem::Rd(data + 24ull * static_cast<std::uintptr_t>(i), e) && e) out[k++] = e - 0x20;
    }
    return k;
}
std::uintptr_t g_scene_ents[8192];
// The networks of demo row `d`: indices into g_nets (filled by the caller) whose resource GUID is the row's root network
// (demo-scenes.txt column 6), at most `cap`. The scene's +0x300 list is no help here: it holds only entities spawned at
// runtime for the scene (its add 0x142417050 is called by spawners), not its prefab content, so it was empty for
// cs02_s00850 (run 20261128-131309). The registry also holds neighbouring scenes' networks, hence the exact GUID.
int NetsOfRow(const cat::DemoRow* d, int nets, int* idx, int cap) {
    if (!d || cat::GuidZero(d->net)) return 0;
    int k = 0;
    for (int i = 0; i < nets && k < cap; ++i)
        if (g_nets[i].res && std::memcmp(g_nets[i].guid, d->net, 16) == 0) idx[k++] = i;
    return k;
}
// The row's play fact in network instance inst's resource (0: not found). Read only.
std::uintptr_t PlayFactOf(std::uintptr_t inst, const std::uint8_t want[16]) {
    std::uintptr_t res = 0, data = 0;
    std::uint32_t n = 0;
    if (!inst || !mem::Rd(inst + kNetRes, res) || !res || !mem::Rd(res + kNetResNodesN, n) || !mem::Rd(res + kNetResNodes, data) || !data) return 0;
    if (n > 4096) return 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uintptr_t node = 0, vt = 0, fact = 0, fvt = 0;
        if (!mem::Rd(data + 8ull * i, node) || !node || !mem::Rd(node, vt) || vt != A(kBoolNodeVt)) continue;
        if (!mem::Rd(node + kBoolNodeFact, fact) || !fact || !mem::Rd(fact, fvt) || fvt != A(kBoolFactVt)) continue;
        std::uint8_t g[16] = {};
        if (mem::Read(fact + 8, g, 16) && std::memcmp(g, want, 16) == 0) return fact;
    }
    return 0;
}
// The network's current-node words (+0x70 / +0x78 and what they point at): a change means it left its wait node.
std::uint64_t NetCur(std::uintptr_t inst) {
    std::uint64_t a = 0, b = 0, da = 0, db = 0;
    mem::Rd(inst + kNetCur, a);
    mem::Rd(inst + kNetCur + 8, b);
    if (a > 0x10000) mem::Rd(a, da);
    if (b > 0x10000) mem::Rd(b, db);
    return a ^ (b * 3) ^ (da * 5) ^ (db * 7);
}
// ---------------------------------------------------------------- round 18 (B1): the request maps (read only) and the drop
// One map (kReqCut / kReqInGame) of [DSMissionSystem] +8: the layout of the add / drop / find (kSites). The whole entry array in one
// mem::Read (capacity x 16 B, at most 64 KiB); no lock (the game thread; a torn read only says not ok). ok: the layout is consistent
// (a power-of-two capacity, the occupied slots = the live count) and at most 16 ids (the first 16 kept, `more` set otherwise).
std::uint8_t g_req_buf[4096 * 16];
std::uintptr_t ReqMap(std::uintptr_t off) {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem));
    const std::uintptr_t sys = ms ? mem::Q(ms + 8) : 0;
    return sys ? sys + off : 0;
}
bool ReadReqSet(std::uintptr_t off, ReqSet* s) {
    *s = ReqSet{};
    const std::uintptr_t map = ReqMap(off);
    if (!map) return false;
    std::uintptr_t arr = 0;
    std::int32_t count = 0;
    std::uint32_t cap = 0;
    if (!mem::Rd(map, arr) || !mem::Rd(map + 8, count) || !mem::Rd(map + 0xC, cap)) return false;
    s->count = count;
    s->cap = static_cast<int>(cap);
    if (cap == 0) return s->ok = count == 0, s->ok;  // never used: empty
    if (cap > 4096 || (cap & (cap - 1)) != 0 || count < 0 || static_cast<std::uint32_t>(count) > cap || !arr) return false;
    if (!mem::Read(arr, g_req_buf, 16ull * cap)) return false;
    int occupied = 0;
    for (std::uint32_t i = 0; i < cap; ++i) {
        std::uint32_t h = 0, id = 0;
        std::uint16_t ref = 0;
        std::memcpy(&h, g_req_buf + 16ull * i, 4);
        if (!h) continue;
        std::memcpy(&id, g_req_buf + 16ull * i + 4, 4);
        std::memcpy(&ref, g_req_buf + 16ull * i + 8, 2);
        ++occupied;
        if (s->n < 16) {
            s->id[s->n] = id;
            s->ref[s->n] = ref;
            ++s->n;
        } else {
            s->more = true;
        }
    }
    s->ok = occupied == count && !s->more;
    return s->ok;
}
ReqSnap ReadRequestsNow() {
    ReqSnap r;
    if ((g_features & kFDead) != kFDead) return r;
    r.read = true;
    ReadReqSet(kReqCut, &r.cut);
    ReadReqSet(kReqInGame, &r.ingame);
    return r;
}
// The registered network that owns request `id` (its instance +0x20 = 1, its entity's +0x20 = 2; 0 none, -1 the registry
// unreadable); the instance `excl` (her own followed copy) is never an owner. guid: the owner's resource GUID.
int ReqOwnerOf(std::uint32_t id, std::uintptr_t excl, std::uint8_t (&guid)[16]) {
    std::memset(guid, 0, 16);
    const int nn = ReadNets(g_nets, 1024);
    if (nn < 0) return -1;
    for (int i = 0; i < nn; ++i) {
        const NetInfo& x = g_nets[i];
        if (!x.inst || x.inst == excl) continue;
        std::uint32_t a = 0, b = 0;
        const bool ra = mem::Rd(x.inst + 0x20, a), rb = x.ent && mem::Rd(x.ent + 0x20, b);
        if ((ra && a == id) || (rb && b == id)) {
            std::memcpy(guid, x.guid, 16);
            return ra && a == id ? 1 : 2;
        }
    }
    return 0;
}
// Her network's two owner candidates (instance +0x20, entity +0x20), kept while it is registered.
void NoteCopyIds(std::uintptr_t inst) {
    std::uint32_t a = 0, b = 0;
    std::uintptr_t ent = 0;
    if (inst && mem::Rd(inst + 0x20, a) && a) g_cut.inst_id = a;
    if (inst && mem::Rd(inst + kNetEnt, ent) && ent && mem::Rd(ent + 0x20, b) && b) g_cut.ent_id = b;
}

// Puts our play fact back to its value before (once). true: nothing of ours is set any more.
bool FactRestore(const char* when) {
    if (!g_cut.fact_set) return true;
    g_cut.fact_set = false;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    const bool ok = db && CallBoolSet(db, g_cut.fact, g_cut.fact_was);
    const cat::DemoRow* d = cat::Demo(g_cut.row);
    if (g_cut.follow)
        Log("[story] cut follow: the host's play fact back to %u (%s): %s", g_cut.fact_was, when, ok ? "ok" : db ? "FAULTED" : "no FactDatabase");
    else
        Log("[story] cut play row %d: the play fact %s back to %u (%s): %s", g_cut.row, d ? d->play_name : "?", g_cut.fact_was, when, ok ? "ok" : db ? "FAULTED" : "no FactDatabase");
    return ok;
}
// The fact path: sets the row's play fact true (the network's wait loop reads it on its next update). false: refused / faulted
// (the reason logged and in why).
// Round 33 S3: the play fact by its GUID (`play_name` and `what` only name it in the log): story_cut's row (FactStart) and the
// guest's cut follow (FollowCutscene, the host's play fact from its CUTPLAN).
bool FactSet(const std::uint8_t play[16], const char* play_name, const char* what, std::uintptr_t inst, char* why, std::size_t cap) {
    if (!(g_features & kFCutFact)) return Put(why, cap, "the play fact step is off (a byte check)"), false;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!db) return Put(why, cap, "no FactDatabase"), false;
    const std::uintptr_t fact = PlayFactOf(inst, play);
    if (!fact) return Put(why, cap, "its play fact %s is not among the network's BooleanFact nodes", play_name), false;
    const int was = CallBoolGet(db, fact);
    if (was < 0) {
        g_features &= ~kFCutFact;
        return Put(why, cap, "the bool get FAULTED (the play fact step off for this run)"), false;
    }
    std::uint8_t pers = 0, def = 0;
    mem::Rd(fact + kFactPersistent, pers);
    mem::Rd(fact + kFactDefault, def);
    g_cut.cur0 = NetCur(inst);
    if (!CallBoolSet(db, fact, 1)) {
        g_features &= ~kFCutFact;
        return Put(why, cap, "the bool set FAULTED (the play fact step off for this run)"), false;
    }
    g_cut.fact = fact;
    g_cut.fact_set = true;
    g_cut.fact_moved = false;
    g_cut.fact_was = static_cast<std::uint8_t>(was);
    g_cut.fact_at = g_now;
    g_cut.moved_at = -1;
    const int now_v = CallBoolGet(db, fact);
    Log("[story] cut play %s (row %d): the play fact %s (Global, persistent %u, default %u) set: %d -> %d; waiting for the network to leave its wait loop",
        what, g_cut.row, play_name, pers, def, was, now_v);
    return true;
}
// The fact path of story_cut's row `d`. On the host of a cut follow session the start goes to the guest (cutfollow: the
// cutscene that begins next carries it as its CUTPLAN).
bool FactStart(const cat::DemoRow* d, std::uintptr_t inst, char* why, std::size_t cap) {
    if (cat::GuidZero(d->play)) return Put(why, cap, "the network waits for a play fact, and the data has none for this row"), false;
    if (!FactSet(d->play, d->play_name, d->name, inst, why, cap)) return false;
    if (g_cut_as_mission)  // story_cut 1 row 1: not reported, as a mission's set (the host's play fact watch must see it)
        Log("[story] cut play %s (row %d): the play fact set as the mission does (not reported to the cut follow)", d->name, g_cut.row);
    else cutfollow::NoteFactStart(inst, d->play);
    return true;
}
// Round 33 S3, the host's watch of the mission's own play facts. A mission starts a demo cutscene by setting its network's
// play fact (no network Start, no DSNotifyStartSequence: the detours never see it). Four times a second the host reads, for
// each registered instance of a catalogued demo network with a play fact (resource GUID first: one read per instance), its
// play fact's value; a 0 -> 1 while the network runs its wait loop (started, busy) is the mission's start, reported to the
// cut follow as a fact start (NoteFactStart: the plan binds it to the cutscene that begins). An instance first seen with its
// fact already true is only recorded (it has played). Our own story_cut set is reported by FactStart already. Read only.
// GitHub issue #2 stage 2: one entry per (instance, bound row) (storycat::DemoRowsOfNet with cut_rows): a network holding
// several rows' play facts (37abf773: cs00_s00200 and cs00_s00220) has each of them watched, armed and planned. At most
// scenerules::kPlayWatchMax entries; the rest is left out with one log line when it starts.
struct FactWatch {
    std::uintptr_t inst = 0, fact = 0;
    int row = -1;
    std::uint8_t was = 0;
    bool seen = false;  // this pass
};
FactWatch g_fw[scenerules::kPlayWatchMax];
int g_fw_n = 0;
double g_fw_next = 0;
bool g_fw_pass_ok = false;  // issue #2: the last pass read the whole registry (g_fw is this world's)
int g_fw_dropped = 0;       // issue #2 stage 2: rows the last pass could not watch (the table full)
void WatchPlayFacts(double now_ms) {
    if (now_ms < g_fw_next) return;
    g_fw_next = now_ms + 250;
    g_fw_pass_ok = false;
    if ((g_features & (kFCut | kFCutFact)) != (kFCut | kFCutFact)) return;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    const std::uintptr_t reg = mem::Q(A(kNetRegGlobal));
    std::int32_t n = 0;
    const std::uintptr_t data = reg ? mem::Q(reg + 8) : 0;
    if (!db || !reg || !mem::Rd(reg, n) || n < 0 || n > 4096 || (n && !data)) return;
    static std::uintptr_t ptrs[4096];
    if (n && !mem::Read(data, ptrs, 8ull * static_cast<std::size_t>(n))) return;
    const int rows_key = cutfollow::CutRows();
    int dropped = 0;
    for (int k = 0; k < g_fw_n; ++k) g_fw[k].seen = false;
    for (int i = 0; i < n; ++i) {
        std::uintptr_t res = 0;
        std::uint8_t g[16] = {};
        if (!ptrs[i] || !mem::Rd(ptrs[i] + kNetRes, res) || !res || !mem::Read(res + kNetResGuid, g, 16)) continue;
        int rows[8];
        const int nr = cat::DemoRowsOfNet(g, rows_key, rows, 8);
        for (int r = 0; r < nr && r < 8; ++r) {
            const int row = rows[r];
            const cat::DemoRow* d = cat::Demo(row);
            if (!d || cat::GuidZero(d->play)) continue;
            int k = 0;
            while (k < g_fw_n && (g_fw[k].inst != ptrs[i] || g_fw[k].row != row)) ++k;
            if (k == g_fw_n) {  // first sight: its fact and its value now (no start)
                if (g_fw_n == scenerules::kPlayWatchMax) {
                    ++dropped;
                    continue;
                }
                FactWatch w;
                w.inst = ptrs[i];
                w.row = row;
                w.fact = PlayFactOf(ptrs[i], d->play);
                if (!w.fact) {  // its fact is not in this network: kept with fact 0 (not walked again each pass; dropped with the instance)
                    w.seen = true;
                    g_fw[g_fw_n++] = w;
                    continue;
                }
                const int v = CallBoolGet(db, w.fact);
                if (v < 0) return;
                w.was = static_cast<std::uint8_t>(v);
                w.seen = true;
                g_fw[g_fw_n++] = w;
                continue;
            }
            FactWatch& w = g_fw[k];
            w.seen = true;
            if (!w.fact) continue;  // a miss of PlayFactOf (above)
            const int v = CallBoolGet(db, w.fact);
            if (v < 0) return;
            const bool rose = w.was == 0 && v == 1;
            w.was = static_cast<std::uint8_t>(v);
            if (!rose || (g_cut.fact_set && g_cut.fact == w.fact && !g_cut_as_mission)) continue;  // ours: FactStart reported it
            if (g_cut.on && g_cut.follow && g_cut.fact == w.fact) continue;  // issue #2: the guest's held set, made at the host's plan
            NetInfo x;
            if (!ReadNet(w.inst, &x) || x.Idle() || !x.started) continue;  // not in its wait loop
            Log("[story] play fact watch: %s (row %d): the mission set its play fact %s (0 -> 1); its network leaves its wait loop", d->name, w.row, d->play_name);
            cutfollow::NoteFactStart(w.inst, d->play);
        }
    }
    int m = 0;  // instances gone from the registry
    for (int k = 0; k < g_fw_n; ++k)
        if (g_fw[k].seen) g_fw[m++] = g_fw[k];
    g_fw_n = m;
    if (dropped && !g_fw_dropped)
        Log("[story] play fact watch: the watch table is full (%d entries): %d play fact(s) of this world's demo networks are not watched "
            "(not planned, not armed) while it stays full", scenerules::kPlayWatchMax, dropped);
    else if (!dropped && g_fw_dropped)
        Log("[story] play fact watch: every play fact of this world's demo networks is watched again (%d entries)", g_fw_n);
    g_fw_dropped = dropped;
    g_fw_pass_ok = true;
}
// Is `inst` still in the registry? A torn-down network must not be read or stopped.
bool NetRegistered(std::uintptr_t inst) {
    const std::uintptr_t reg = inst ? mem::Q(A(kNetRegGlobal)) : 0;
    std::int32_t n = 0;
    const std::uintptr_t data = reg ? mem::Q(reg + 8) : 0;
    if (!reg || !mem::Rd(reg, n) || n <= 0 || n > 4096 || !data) return false;
    static std::uintptr_t ptrs[4096];
    if (!mem::Read(data, ptrs, 8ull * static_cast<std::size_t>(n))) return false;
    for (int i = 0; i < n; ++i)
        if (ptrs[i] == inst) return true;
    return false;
}
// GitHub issue #2, the guest's armed play facts: each watched play fact of an armable row (storycat::DemoArmable: not a boss
// fight's; a scanned row only when its mission graph alone references the fact) that read 0 in the last pass while its network
// waits in its loop (started, busy). The bool set detour (cut_follow.cpp, any thread, maybe inside another set's listener)
// compares a fact pointer against this table and nothing else: atomics only, written here. Stage 2: up to
// scenerules::kArmedMax facts; the rest is left out with one log line when it starts.
constexpr int kArmedN = scenerules::kArmedMax;
std::atomic<std::uintptr_t> g_armed[kArmedN];
int g_armed_dropped = 0;
void ClearArmed() {
    for (auto& a : g_armed) a.store(0, std::memory_order_release);
}
void PublishArmed() {
    const int rows_key = cutfollow::CutRows();
    std::uintptr_t eligible[scenerules::kPlayWatchMax];
    int ne = 0;
    for (int i = 0; i < g_fw_n && ne < scenerules::kPlayWatchMax; ++i) {
        const FactWatch& w = g_fw[i];
        if (w.was != 0 || !w.fact || !cat::DemoArmable(w.row, rows_key, cutfollow::ArmScript(), cutfollow::ArmBeats())) continue;
        if (cutfollow::RoomOwn() && cat::DemoRoomOwn(w.row)) continue;  // v1.5.3: the private room's demos are each player's own
        if (g_cut.on && g_cut.fact == w.fact) continue;  // the mod's own run of it
        NetInfo x;
        if (!ReadNet(w.inst, &x) || x.Idle() || !x.started) continue;  // not in its wait loop
        eligible[ne++] = w.fact;
    }
    std::uintptr_t out[kArmedN] = {};
    const scenerules::ArmFill f = scenerules::FillArmed(eligible, ne, out, kArmedN);
    for (int k = 0; k < kArmedN; ++k) g_armed[k].store(out[k], std::memory_order_release);
    if (f.dropped && !g_armed_dropped)
        Log("[story] cut relay: the armed table is full (%d play facts): %d more waiting play fact(s) are not armed (her mission's set of "
            "them is not held) while it stays full", kArmedN, f.dropped);
    else if (!f.dropped && g_armed_dropped)
        Log("[story] cut relay: every waiting play fact of an armable row is armed again (%d)", f.written);
    g_armed_dropped = f.dropped;
}
bool PutU8(std::uintptr_t va, std::uint8_t v) noexcept {
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(va) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// A start that never happened leaves +0x1A7 set: the network update would start it later on its own, unwatched and
// without our gs 0x40 request. Only the inner stop 0x1424E76B0 clears it, and that also tears the entity down, so the
// byte is written instead (an idle, unstarted instance only).
void WithdrawStart(std::uintptr_t inst) {
    NetInfo x;
    if (!NetRegistered(inst) || !ReadNet(inst, &x) || !x.Idle() || x.started || !x.req) return;
    Log("[story] cut play: our start request withdrawn (+0x1A7 = 0) %s", PutU8(inst + kNetStartReq, 0) ? "ok" : "FAULTED");
}
// "0x.. guid idle|busy started N req N auto N gated N at x y z"
void NetText(const NetInfo& x, char* out, std::size_t cap) {
    char gt[40];
    scenerules::GuidText(x.guid, gt, sizeof(gt));
    double p[3] = {};
    const bool pos = x.ent && mem::Read(x.ent + kEntPos, p, sizeof(p));
    const int l = std::snprintf(out, cap, "0x%llX %s %s started %u req %u auto %u gated %u", static_cast<unsigned long long>(x.inst), gt, x.Idle() ? "idle" : "busy",
                                x.started, x.req, x.autos, x.gated);
    if (pos && l > 0 && static_cast<std::size_t>(l) < cap) std::snprintf(out + l, cap - static_cast<std::size_t>(l), " at %.0f %.0f %.0f", p[0], p[1], p[2]);
}

bool Census(char* msg, std::size_t cap) {
    const int n = ReadScenes(g_scenes, 4096);
    if (n < 0) return Put(msg, cap, "the scene array is not there (not in a world)"), false;
    g_census_scenes = n;
    g_demo_loaded = 0;
    char known[1900] = {};  // Log's buffer is 2048
    std::size_t p = 0;
    int m = 0, unknown = 0;
    char unk[400] = {};
    std::size_t up = 0;
    for (int i = 0; i < n; ++i) {
        const SceneInfo& s = g_scenes[i];
        const int row = cat::FindDemo(s.guid);
        if (row >= 0) {
            ++m;
            if (row < 64) g_demo_loaded |= 1ull << row;
            if (p > sizeof(known) - 120) {  // a full line: log it and go on in a new one, so the whole list is in the log
                Log("[story] cut census: %d scenes, demo scenes known (part): %s", n, known);
                p = 0;
                known[0] = 0;
            }
            const int k = std::snprintf(known + p, sizeof(known) - p, "%s%s (row %d, started %u activated %u forced %u)", p ? " " : "", cat::kDemos[row].name, row,
                                        s.started, s.activated, s.forced);
            if (k > 0) p = static_cast<std::size_t>(k) < sizeof(known) - p ? p + static_cast<std::size_t>(k) : sizeof(known) - 1;
        } else {
            if (unknown++ < 8) {
                char gt[40];
                scenerules::GuidText(s.guid, gt, sizeof(gt));
                const int k = std::snprintf(unk + up, sizeof(unk) - up, "%s%s%s", unknown > 1 ? " " : "", gt, s.activated ? "(activated)" : "");
                if (k > 0) up = static_cast<std::size_t>(k) < sizeof(unk) - up ? up + static_cast<std::size_t>(k) : sizeof(unk) - 1;
            }
        }
    }
    Log("[story] cut census: %d scenes, %d demo scenes known: %s", n, m, m ? known : "none");
    Put(g_cut_line, sizeof(g_cut_line), "cut census: %d scenes, %d demo scenes known (the list is in the log)", n, m);
    if (unknown) Log("[story] cut census: %d scenes not in demo-scenes.txt; first: %s", unknown, unk);
    const int nn = ReadNets(g_nets, 1024);
    int idle = 0, started = 0;
    for (int i = 0; i < nn; ++i) {
        idle += g_nets[i].Idle() ? 1 : 0;
        started += g_nets[i].started ? 1 : 0;
    }
    Log("[story] cut census: %d sequence networks (%d idle, %d have started)%s", nn, idle, started, nn < 0 ? " - the registry is unreadable" : "");
    return Put(msg, cap, "%d scenes, %d demo scenes known", n, m), true;
}
// story_cut 4: the row, its scene and the scene's networks (all in the log; the page line is the summary).
void RowLog(int row) {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return;
    char gt[40];
    scenerules::GuidText(d->guid, gt, sizeof(gt));
    SceneInfo si;
    const std::uintptr_t sc = SceneOfRow(row, &si);
    if (!sc) {
        Say(g_cut_line, sizeof(g_cut_line), "cut row %d: %s, Order %d, episode %s, area %d, scene guid %s; not loaded", row, d->name, d->order, d->episode[0] ? d->episode : "?",
            d->area, gt);
        return;
    }
    const int nn = ReadNets(g_nets, 1024);
    int idx[32];
    const int k = nn > 0 ? NetsOfRow(d, nn, idx, 32) : 0;
    const int ents = SceneEntities(sc, g_scene_ents, 8192);
    char nt[40], st[200];
    scenerules::GuidText(d->net, nt, sizeof(nt));
    SceneText(si, st, sizeof(st));
    Log("[story] cut row %d scene: %s", row, st);
    Say(g_cut_line, sizeof(g_cut_line), "cut row %d: %s, Order %d, episode %s, area %d, scene guid %s; loaded, %s (start req %u, stop req %u, forced %u, %d spawned "
        "entities); network %s: %d of the %d in the registry", row, d->name, d->order, d->episode[0] ? d->episode : "?", d->area, gt, SceneWord(si), si.start_req,
        si.stop_req, si.forced, ents, cat::GuidZero(d->net) ? "none in the data" : nt, k, nn);
    for (int i = 0; i < k; ++i) {
        char t[200];
        NetText(g_nets[idx[i]], t, sizeof(t));
        Log("[story] cut row %d network %d: %s", row, i, t);
    }
    if (k == 0)  // none match: every registry network, with the resource's words at +0x10 too (which one holds the ObjectUUID)
        for (int i = 0; i < nn; ++i) {
            char t[200], g2[40] = "?";
            NetText(g_nets[i], t, sizeof(t));
            std::uint8_t alt[16] = {};
            if (g_nets[i].res && mem::Read(g_nets[i].res + 0x10, alt, 16)) scenerules::GuidText(alt, g2, sizeof(g2));
            Log("[story] cut registry %d: %s; res 0x%llX +0x10 %s", i, t, static_cast<unsigned long long>(g_nets[i].res), g2);
        }
}
bool ReadSam(std::uint8_t tf[kTransformBytes]) { return mem::Read(Player() + kEntPos, tf, kTransformBytes); }
// ---------------------------------------------------------------- issue #2 r5 stage 1: story_cut 7's override state
// The Scene condition-cache override (route R2's core, cut_mirror_rules.hpp SceneForceGate): the bytes story_cut 7 wrote, their
// values before, re-asserted at 4 Hz while the run is watched, put back at its end (a byte the game set to 0 itself stays).
// Never written again after a world change (coop::LocalWorldSerial) or once its Scene left the array.
struct ForceEntry {
    std::uintptr_t scene = 0;
    std::uint8_t guid[16] = {};  // review fix (r5 finding 2): its GUID (+0x98), checked again before every write
    std::uint8_t saved[3] = {};  // +0x260 / +0x270 / +0x271 before
    bool wrote[3] = {};
    std::uint8_t saved330 = 0;
};
struct ForceRun {
    bool on = false;
    int row = -1;
    std::uint32_t world = 0;
    int n = 0;          // e[0] the row's Scene, e[1..] its overridden ancestors (nearest first)
    ForceEntry e[cutmirror::kForceChainMax + 1];
    int reasserts = 0;
    // issue #2 r5 stage 5: the guest's follow made it (ForceFollowRow): cut_follow.cpp decides its end (critic C11), not CutEnd;
    // `ended` +0x330 is back and the re-assert stopped, the caches are left for the resync load
    bool follow = false;
    bool ended = false;
    double next_ms = 0;
    std::uintptr_t player = 0;  // review fix (r5 finding 2): the local player entity and the current area at the override
    int area = -1;
} g_force;
constexpr std::uintptr_t kCacheOff[3] = {cutmirror::kScStreamCache, cutmirror::kScInstCache, cutmirror::kScResCache};
std::int32_t ArrayState();
int CurrentArea();
// Review fix (r5 finding 2): is the override's world still this one (cut_mirror_rules.hpp ForceLiveDecide)?
cutmirror::ForceLive ForceLiveNow() {
    cutmirror::ForceLiveIn in;
    in.same_serial = coop::LocalWorldSerial() == g_force.world;
    in.player_was = g_force.player;
    in.player_now = Player();
    in.area_was = g_force.area;
    in.area_now = CurrentArea();
    std::uint64_t state = 0;
    std::uint32_t load = 0;
    in.loading = !game::ReadStopGates(&state, &load) || load != 0;
    const MgrState m = ReadMgr();
    in.area_pending = !m.ok || m.pending != sr::kNoArea;
    in.shutdown = ArrayState() == 3;
    return cutmirror::ForceLiveDecide(in);
}
bool g_force_world_gone = false;  // review fix (r5 finding 2): the last override was forgotten because its world went (ForceFollowWorldGone)
const char* ForceLiveText(cutmirror::ForceLive l) { return l == cutmirror::ForceLive::forget ? "the world changed" : "the world is busy (loading, an area change)"; }
// one saved Scene is still the Scene it was: a member of the array with its GUID
bool EntryLive(const ForceEntry& en) {
    std::uint8_t g[16] = {};
    const bool in = cutmirror::InArray(en.scene);
    return cutmirror::ForceEntryLive(in, in && mem::Read(en.scene + cutmirror::kScGuid, g, 16), en.guid, g);
}
// 4 Hz while the run is watched: a cache we wrote that reads 0 again (a condition notify) is written 1 again and the Scene's
// activation recomputed (SetForcedActivation with its own +0x330). A world change or a Scene out of the array: forgotten.
void ForceReassert() {
    if (!g_force.on) return;
    const cutmirror::ForceLive live = ForceLiveNow();
    if (live == cutmirror::ForceLive::forget) {
        Log("[story] cut force row %d: the world changed: the override is forgotten (nothing written again, nothing restored)", g_force.row);
        g_force = ForceRun{};
        g_force_world_gone = true;
        return;
    }
    if (live == cutmirror::ForceLive::skip) return;  // review fix (r5 finding 2): never written while the world is busy
    if (g_force.ended) return;  // issue #2 r5 stage 5: its end was made (+0x330 back): the caches wait for the resync, never re-asserted
    for (int i = 0; i < g_force.n; ++i) {
        const ForceEntry& en = g_force.e[i];
        if (!EntryLive(en)) continue;
        bool again = false;
        for (int k = 0; k < 3; ++k) {
            std::uint8_t now = 1;
            if (!en.wrote[k] || !mem::Rd(en.scene + kCacheOff[k], now) || now != 0) continue;
            if (!PutU8(en.scene + kCacheOff[k], 1)) {
                g_features &= ~kFForce;
                Log("[story] cut force row %d: a re-assert FAULTED: story_cut 7 is off for this run", g_force.row);
                return;
            }
            again = true;
            ++g_force.reasserts;
        }
        if (again) {
            std::uint8_t f330 = 0;
            mem::Rd(en.scene + cutmirror::kScForced, f330);
            CallForced(en.scene, f330);
            Log("[story] cut force row %d: a condition cache read 0 again: re-asserted (%d so far)", g_force.row, g_force.reasserts);
        }
    }
}
// The end: every byte we wrote that still reads 1 back to its value before, then the topmost overridden ancestor's activation
// recomputed with its own saved +0x330 (CutEnd puts the row's Scene's +0x330 back itself).
void ForceRelease(const char* when) {
    if (!g_force.on) return;
    const cutmirror::ForceLive live = ForceLiveNow();
    if (live != cutmirror::ForceLive::ok) {  // review fix (r5 finding 2): no write into a world that may not be the override's
        Log("[story] cut force row %d: %s: nothing restored (%s)", g_force.row, ForceLiveText(live), when);
        g_force = ForceRun{};
        g_force_world_gone = live == cutmirror::ForceLive::forget;
        return;
    }
    int put = 0, left = 0, gone = 0, wrote = 0;
    for (int i = g_force.n - 1; i >= 0; --i) {  // ancestors first (top-down), the Scene last
        const ForceEntry& en = g_force.e[i];
        if (!EntryLive(en)) {
            ++gone;
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            if (!en.wrote[k]) continue;
            ++wrote;
            std::uint8_t now = 0;
            if (!mem::Rd(en.scene + kCacheOff[k], now)) continue;
            if (cutmirror::RestoreByte(now, en.saved[k], true)) put += PutU8(en.scene + kCacheOff[k], en.saved[k]) ? 1 : 0;
            else ++left;
        }
    }
    bool top_ok = true;
    if (g_force.n > 1 && EntryLive(g_force.e[g_force.n - 1])) top_ok = CallForced(g_force.e[g_force.n - 1].scene, g_force.e[g_force.n - 1].saved330);
    // issue #2 r5 stage 5: the follow's override puts its Scene's own +0x330 back here (story_cut 7's: CutEnd, from g_cut)
    bool own_ok = true;
    if (g_force.follow && EntryLive(g_force.e[0])) own_ok = CallForced(g_force.e[0].scene, g_force.e[0].saved330);
    Log("[story] cut force row %d: caches restored (%d of %d bytes put back, %d left as the game set them%s); re-asserted %d time(s); %s%s (%s)", g_force.row, put, wrote,
        left, gone ? ", a Scene left the array" : "", g_force.reasserts, g_force.n > 1 ? (top_ok ? "its parent's forced state back: ok" : "its parent's forced state back: FAULTED") : "no parent overridden",
        g_force.follow ? (own_ok ? "; its forced state back: ok" : "; its forced state back: FAULTED") : "", when);
    g_force = ForceRun{};
}
void CutProbe(const char* when);  // round 18 (B2a), below
void DevDeadNote();               // round 18 (B2b), below
void CutEnd(const char* how) {
    if (!g_force.follow) ForceRelease(how);  // issue #2 r5 stage 5: a follow's override ends by cut_follow.cpp (critic C11)
    FactRestore("the end");
    if (g_cut.forced_set && g_cut.scene) {
        bool present = false;
        SceneNow(g_cut.scene, &present);
        const bool ok = present && CallForced(g_cut.scene, g_cut.forced_was);
        Log("[story] cut play row %d: the scene's forced state back to %u: %s", g_cut.row, g_cut.forced_was, ok ? "ok" : present ? "FAULTED" : "the scene is gone");
        g_cut.forced_set = false;
    }
    const bool dropped = g_cut.notified;
    if (g_cut.notified) CallPtr1(A(kNotifyEndSeq), 0);
    g_cut.notified = false;
    if (g_cut.probed) CutProbe("end");  // round 18 (B2a): after our own notice is dropped (what is left is the network's)
    if (!g_cut.follow) DevDeadNote();   // round 18 (B2b): a dev story_cut copy's dead-copy check
    double now_pos[3] = {}, was[3] = {};
    ReadPos(Player(), now_pos);
    std::memcpy(was, g_cut_pose.tf, sizeof(was));
    const double moved = g_cut_pose.held && !g_cut.follow ? Dist(now_pos, was) : 0;
    if (!g_cut.follow) g_cut_restore = g_cut_pose.held && moved > 30;  // a followed cutscene leaves the guest where it ends
    const cat::DemoRow* d = cat::Demo(g_cut.row);
    Say(g_cut_line, sizeof(g_cut_line), "cut play %s (row %d): network started %s, ran %s%s; gs 0x40 %s; bound %s; frames %u..%u; %s after %.1f s%s; Sam moved %.1f m%s",
        d ? d->name : g_cut.follow ? "(cut follow)" : "?", g_cut.row, g_cut.net_started ? "yes" : "no", g_cut.net_ran ? "yes" : "no",
        g_cut.fact ? (g_cut.fact_moved ? ", the play fact set, its wait loop left" : ", the play fact set, its wait loop never left") : "",
        g_cut.gs_seen ? "seen" : "never", g_cut.bound ? "yes" : "no",
        g_cut.frame_min == 0xFFFFFFFFu ? 0 : g_cut.frame_min, g_cut.frame_max, how, Secs(g_cut.t0), dropped ? " (our sequence notice dropped)" : "", moved,
        g_cut_restore ? " (story_cut 3 restores him)" : "");
    if (g_cut.follow) {  // round 18 (B1): kept for cut_follow's dead-copy escape
        g_last_copy = FollowCopy{};
        g_last_copy.any = true;
        g_last_copy.started_ms = g_cut.t0;
        g_last_copy.end_ms = g_now;
        g_last_copy.bound = g_cut.bound;
        g_last_copy.root_seen = g_cut.root_seen;
        g_last_copy.gs_seen = g_cut.gs_seen;
        g_last_copy.fact_moved = g_cut.fact_moved;
        g_last_copy.frame_max = g_cut.frame_max;
        g_last_copy.inst_id = g_cut.inst_id;
        g_last_copy.ent_id = g_cut.ent_id;
        g_last_copy.net = g_cut.net0;
        g_last_copy.dead_test = g_cut.dead_test;
        g_last_copy.snap = g_cut.snap;
        std::snprintf(g_last_copy.how, sizeof(g_last_copy.how), "%s", how ? how : "?");
    }
    g_cut.on = false;
}
bool CutCmd(int op, int row, char* msg, std::size_t cap);
bool g_force_even = false;  // story_cut 7 <row> 1: even if its AlreadyPlaying is set
// ---------------------------------------------------------------- issue #2 r5 stage 1: story_cut 6 / 7, story_fact
namespace cm = cutmirror;
const char* RelName(int rel) { return rel == 0 ? "And" : rel == 1 ? "Or" : rel == 2 ? "Override" : "?"; }
std::int32_t ArrayState() {
    const std::uintptr_t holder = mem::Q(A(kSceneArrayGlobal));
    std::int32_t st = -1;
    if (holder) mem::Rd(holder + 8, st);
    return st;
}
// A fact the walk found, re-validated (vtable + GUID) right before the get. 1 read (*v), 0 stale, -1 faulted (the fact tools go
// off: FactDbFaulted), -2 its get is off (a byte check).
int FactValue(std::uintptr_t fact, const std::uint8_t (&g)[16], int kind, std::int32_t* v) {
    if (!(g_features & (kind == cm::kFactInt ? kFIntFact : kFCutFact))) return -2;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!db) return -2;
    if (!cm::FactLive(fact, g, kind)) return 0;
    if (kind == cm::kFactInt) {
        std::int32_t x = 0;
        if (CallIntGet(db, fact, &x) < 0) return FactDbFaulted("the condition fact int get"), -1;
        *v = x;
        return 1;
    }
    const int b = CallBoolGet(db, fact);
    if (b < 0) return FactDbFaulted("the condition fact bool get"), -1;
    *v = b;
    return 1;
}
// ---------------------------------------------------------------- round 18 (B2a): the cut probe (read only, logging only)
// docs/coop-session.md "The cremation probe (r18)". At the start of every play-fact / idle copy (the guest's followed copy, the
// host's story_cut 1) and at its end (CutEnd): the network's current node and its type, the Cutscene / InGameCutscene request maps
// (the ids new since the copy started and their owner), the facts the row 10 network (sqn_sqcs01s00700, d80ceca7) reads, the row's
// order state and pieces, gs and the fade. It tells H1 (no bag / order step) from H2 (the terminal camera) from H3 (the model
// request) for the tester's cremation. Facts by GUID (tools/re/.cache/storyscan.json.gz, Windows GUID byte order); a fact found in
// no registered network's BooleanFact nodes and not in the mirror's allow-list logs "absent". fact_model_type / fact_no_bbpod_bag
// are graph-node constants of ds_player_facts, which the scan does not hold: "absent (no GUID in the scan)".
struct ProbeFact {
    const char* name;
    std::uint8_t guid[16];
    bool walk_all;  // looked for in every registered network too (the terminal's camera fact lives in the terminal's networks)
};
const ProbeFact kProbeFacts[] = {
    {"fact_is_cur_model_type_equal_to_requested", {0x6c, 0xe4, 0x6a, 0x75, 0x35, 0x1c, 0x49, 0xe1, 0xaa, 0xc4, 0x05, 0xf7, 0xac, 0x75, 0xb3, 0x9b}, false},
    {"ldf_common_term_MenuCameraHold", {0x02, 0x62, 0x90, 0x8a, 0xde, 0xfd, 0x49, 0x2e, 0x90, 0x86, 0x6a, 0x00, 0x21, 0x42, 0xff, 0x05}, true},
    {"ldfn_00030_play_sqCs01S00750", {0x8c, 0xd4, 0xac, 0xfe, 0xd5, 0xbf, 0x48, 0x4e, 0xb6, 0x46, 0x24, 0x7e, 0xf7, 0xf4, 0xca, 0x2d}, false},
};
NetInfo g_probe_nets[1024];
// A BooleanFact with GUID g in this world: the copy's own network first, then the mirror's allow-list, then (walk_all: nn > 0)
// every registered network.
std::uintptr_t ProbeFactOf(std::uintptr_t own, const std::uint8_t (&g)[16], int nn) {
    if (own && NetRegistered(own))
        if (const std::uintptr_t f = PlayFactOf(own, g)) return f;
    if (const std::uintptr_t f = cm::ListedFact(cat::FindMFact(g))) return f;
    for (int i = 0; i < nn; ++i)
        if (g_probe_nets[i].inst && g_probe_nets[i].inst != own)
            if (const std::uintptr_t f = PlayFactOf(g_probe_nets[i].inst, g)) return f;
    return 0;
}
void ProbeAppend(char* out, std::size_t cap, std::size_t* len, const char* fmt, ...) {
    if (*len >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const int w = std::vsnprintf(out + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (w > 0) *len = *len + static_cast<std::size_t>(w) < cap ? *len + static_cast<std::size_t>(w) : cap - 1;
}
bool ProbeInSet(const ReqSet& st, std::uint32_t id) {
    for (int i = 0; i < st.n; ++i)
        if (st.id[i] == id) return true;
    return false;
}
void CutProbe(const char* when) {
    const bool start = std::strcmp(when, "start") == 0;
    if (start) g_cut.probed = true;
    const cat::DemoRow* d = cat::Demo(g_cut.probe_row);
    const std::uintptr_t own = g_cut.net ? g_cut.net : g_cut.net0;
    const bool live = own && NetRegistered(own);
    // the network and its current node (+0x70 / +0x78: the node it waits in, or the one it left from)
    char head[300];
    std::size_t hl = 0;
    head[0] = 0;
    if (!live) {
        ProbeAppend(head, sizeof(head), &hl, "network %s", own ? "gone (left the registry)" : "none");
    } else {
        std::uint64_t a = 0, b = 0;
        mem::Rd(own + kNetCur, a);
        mem::Rd(own + kNetCur + 8, b);
        const char* ra = a > 0x10000 ? mem::RttiName(mem::RttiOf(a)) : nullptr;
        const char* rb = b > 0x10000 ? mem::RttiName(mem::RttiOf(b)) : nullptr;
        NetInfo x;
        const bool rd = ReadNet(own, &x);
        ProbeAppend(head, sizeof(head), &hl, "network 0x%llX (%s) node 0x%llX %s / 0x%llX %s", static_cast<unsigned long long>(own),
                    !rd ? "unreadable" : x.Idle() ? "idle" : "busy", static_cast<unsigned long long>(a), ra ? ra : "-", static_cast<unsigned long long>(b),
                    rb ? rb : "-");
    }
    // the request maps; the ids new since the copy started and their owner
    char req[700];
    std::size_t rl = 0;
    req[0] = 0;
    const ReqSnap now = ReadRequestsNow();
    if (!now.read) {
        ProbeAppend(req, sizeof(req), &rl, "requests unread (a byte check)");
    } else {
        const ReqSet* sets[2] = {&now.cut, &now.ingame};
        const ReqSet* was[2] = {&g_cut.snap.cut, &g_cut.snap.ingame};
        const char* names[2] = {"Cutscene", "InGameCutscene"};
        int fresh = 0;
        for (int k = 0; k < 2; ++k) {
            const ReqSet& st = *sets[k];
            ProbeAppend(req, sizeof(req), &rl, "%s%s %d%s", k ? " / " : "requests ", names[k], st.count, st.ok ? "" : st.more ? " (more than 16)" : " (torn)");
            for (int i = 0; i < st.n; ++i) ProbeAppend(req, sizeof(req), &rl, "%s0x%08X ref %u", i ? ", " : " (", st.id[i], static_cast<unsigned>(st.ref[i]));
            if (st.n) ProbeAppend(req, sizeof(req), &rl, ")");
        }
        for (int k = 0; k < 2; ++k) {
            const ReqSet& st = *sets[k];
            for (int i = 0; i < st.n; ++i) {
                const std::uint32_t id = st.id[i];
                if (!id || id == kReqNullId || !g_cut.snap.read || ProbeInSet(*was[k], id)) continue;
                std::uint8_t g[16];
                const int owner = id == g_cut.inst_id ? 1 : id == g_cut.ent_id ? 2 : ReqOwnerOf(id, 0, g) > 0 ? 3 : 0;
                char gt[40] = "";
                if (owner == 3) scenerules::GuidText(g, gt, sizeof(gt));
                ProbeAppend(req, sizeof(req), &rl, "%s0x%08X%s (owner %s%s)", fresh++ ? ", " : "; new since the start: ", id, k ? " InGameCutscene" : "",
                            owner == 1 ? "inst" : owner == 2 ? "entity" : owner == 3 ? "network " : "none", gt);
            }
        }
        if (!g_cut.snap.read) ProbeAppend(req, sizeof(req), &rl, "; no snapshot at the start");
        else if (!fresh) ProbeAppend(req, sizeof(req), &rl, "; nothing new since the start");
    }
    // the facts (read only: the game's own get, each fact re-validated right before it). Review fix: at the end, no game call while
    // there is no local player or a load / setup / area change runs (the end may come in a world change), and the start's fact
    // pointer is re-used only while its network is still registered (an AutoDestroyed network's facts may be freed)
    const std::uint64_t gs_now = Gs();
    const bool world_ok = start || (Player() != 0 && (gs_now & ((1ull << 22) | (1ull << 26) | (1ull << 29))) == 0);
    char facts[600];
    std::size_t fl = 0;
    facts[0] = 0;
    int nn = -2;  // read once, only for a walk_all fact
    auto put_fact = [&](int slot, const char* name, const std::uint8_t (&g)[16], bool walk_all) {
        if (!world_ok) return;
        if (walk_all && nn == -2) nn = ReadNets(g_probe_nets, 1024);
        std::uintptr_t f = ProbeFactOf(own, g, walk_all && nn > 0 ? nn : 0);
        const bool had = !f && !start && g_cut.probe_fact[slot];
        const bool kept = had && live;
        if (had && !live) {
            ProbeAppend(facts, sizeof(facts), &fl, "%s%s gone (network left)", fl ? ", " : "", name);
            return;
        }
        if (kept) f = g_cut.probe_fact[slot];  // the start's (FactValue re-validates its vtable and GUID first)
        if (start) g_cut.probe_fact[slot] = f;
        std::int32_t v = 0;
        const int r = f ? FactValue(f, g, cm::kFactBool, &v) : 0;
        if (!f) ProbeAppend(facts, sizeof(facts), &fl, "%s%s absent", fl ? ", " : "", name);
        else if (r == 1) ProbeAppend(facts, sizeof(facts), &fl, "%s%s %d%s", fl ? ", " : "", name, v, kept ? " (the start's fact)" : "");
        else ProbeAppend(facts, sizeof(facts), &fl, "%s%s %s", fl ? ", " : "", name, r == 0 ? (kept ? "gone" : "stale") : r == -1 ? "FAULTED" : "unread");
    };
    if (!world_ok) ProbeAppend(facts, sizeof(facts), &fl, "not read (no local player, or a load / setup / area change)");
    if (d) put_fact(0, d->play_name, d->play, false);
    for (int i = 0; i < 3; ++i) put_fact(i + 1, kProbeFacts[i].name, kProbeFacts[i].guid, kProbeFacts[i].walk_all);
    if (world_ok) ProbeAppend(facts, sizeof(facts), &fl, ", fact_model_type absent (no GUID in the scan), fact_no_bbpod_bag absent (no GUID in the scan)");
    // the row's order (its mission id) and its pieces in this world
    char ord[200] = "no order (not a catalogued row)";
    if (d && d->mission > 0 && !world_ok) Put(ord, sizeof(ord), "order id %d not read (no local player, or a load / setup / area change)", d->mission);
    else if (d && d->mission > 0) {
        OrderRes o;
        char why[120] = {};
        const bool found = FindById(static_cast<std::uint64_t>(d->mission), &o, why, sizeof(why));
        cargostrip::OrderPiece pc[16];
        const int n = cargostrip::OrderPieces(static_cast<std::uint32_t>(d->mission), pc, 16);
        int held = 0;
        for (int i = 0; i < n && i < 16; ++i) held += pc[i].holder == 1 ? 1 : 0;
        char pcs[80];
        if (n < 0) Put(pcs, sizeof(pcs), "its pieces not read");
        else Put(pcs, sizeof(pcs), "its pieces here %d (on Sam %d)", n, held);
        if (found) Put(ord, sizeof(ord), "order id %d (Order %d): attempt %u state %u; %s", d->mission, o.order, o.attempt, o.ostate, pcs);
        else Put(ord, sizeof(ord), "order id %d: %s; %s", d->mission, why[0] ? why : "not found", pcs);
    }
    bool bound = false;
    game::LocalBoundToSequence(&bound);
    Log("[story] cut probe (row %d, %s): %s; %s", g_cut.probe_row, when, head, req);
    Log("[story] cut probe (row %d, %s): facts %s; %s; gs 0x%llX; bound %s; fade %d; %s", g_cut.probe_row, when, facts, ord, static_cast<unsigned long long>(Gs()),
        bound ? "yes" : "no", movefade::FadeState(), g_cut.follow ? "her followed copy" : "a story_cut copy");
}

// ---------------------------------------------------------------- round 18 (B2b): the dead-copy drop for a dev story_cut copy
// docs/coop-session.md "The dead copy (r18)". The same CutDead signature on a story_cut copy (either role; a dev tool): its watch
// ended with nothing bound, no root, no frame, and gs still raised 2 s later: the ids new since its start (not 0xDEADBEEF, owned by
// no other live network) are dropped through the game's own end call and a black fade lifted. No follow, no resync, no quit: a
// dev tool's run must only not leave its game stuck. Rides cut_dead_escape (0: logged only).
struct DevDead {
    bool pending = false;
    double end_ms = 0, next_ms = 0, act_ms = 0;
    int row = -1;
    bool root = false, bound = false;
    std::uint32_t frame_max = 0;
    ReqSnap snap;
    std::uint32_t inst_id = 0, ent_id = 0;
    std::uintptr_t net = 0;
    bool acted = false, told = false;
} g_dev_dead;
bool g_dev_dead_on = true;  // cut_dead_escape (Install)
void DevDeadNote() {
    g_dev_dead = DevDead{};
    if (!g_cut.snap.read || !(g_features & kFDead)) return;  // no snapshot: nothing can be told new
    g_dev_dead.pending = true;
    g_dev_dead.end_ms = g_now;
    g_dev_dead.row = g_cut.row;
    g_dev_dead.root = g_cut.root_seen;
    g_dev_dead.bound = g_cut.bound;
    g_dev_dead.frame_max = g_cut.frame_max;
    g_dev_dead.snap = g_cut.snap;
    g_dev_dead.inst_id = g_cut.inst_id;
    g_dev_dead.ent_id = g_cut.ent_id;
    g_dev_dead.net = g_cut.net0;
}
void DevDeadTick() {
    if (!g_dev_dead.pending || g_now < g_dev_dead.next_ms) return;
    g_dev_dead.next_ms = g_now + 250;
    if (!(g_features & kFDead)) {
        g_dev_dead.pending = false;
        return;
    }
    const std::uint64_t gs = Gs();
    bool bound = false;
    game::LocalBoundToSequence(&bound);
    const scene::LocalCutView lc = scene::GetLocalCut();
    scenerules::CutDeadIn in;
    in.on = g_dev_dead_on;
    in.copy = true;
    in.root_ever = g_dev_dead.root;
    in.bound_ever = g_dev_dead.bound;
    in.frame_max = g_dev_dead.frame_max;
    in.root_now = !scenerules::GuidZero(lc.guid) || bound;
    in.gs_cut = scenerules::CutDeadGsCut(gs);
    in.leaked = true;
    in.excluded = scenerules::CutDeadExcluded(gs);
    in.watch_ended = true;
    in.end_ms = g_dev_dead.end_ms;
    in.acted = g_dev_dead.acted;
    in.act_ms = g_dev_dead.act_ms;
    in.told = g_dev_dead.told;
    in.now = g_now;
    const cat::DemoRow* d = cat::Demo(g_dev_dead.row);
    const char* nm = d ? d->name : "?";
    const scenerules::CutDeadStep st = scenerules::CutDead(in);
    using S = scenerules::CutDeadStep;
    if (st == S::done) {
        g_dev_dead.pending = false;
        Log("[story] cut play %s (row %d): dev copy cleared: the game left the cutscene state %.1f s after the drop", nm, g_dev_dead.row, (g_now - g_dev_dead.act_ms) / 1000.0);
        return;
    }
    if (st == S::quit) {
        g_dev_dead.pending = false;
        Log("[story] cut play %s (row %d): the dev copy NOT cleared %.1f s after the drop (gs 0x%llX): no quit for a dev tool (a load or the title clears it)", nm,
            g_dev_dead.row, (g_now - g_dev_dead.act_ms) / 1000.0, static_cast<unsigned long long>(gs));
        return;
    }
    if (st == S::none) {  // out of the cutscene state, or a sequence plays: nothing died
        g_dev_dead.pending = false;
        return;
    }
    if (st == S::wait) {
        if (!g_dev_dead.acted && g_now - g_dev_dead.end_ms > 60000) {
            g_dev_dead.pending = false;
            Log("[story] cut play %s (row %d): still in a cutscene state 60 s after the watch ended (gs 0x%llX; %s): the dev-copy check gives up", nm, g_dev_dead.row,
                static_cast<unsigned long long>(gs), in.excluded ? "an excluded state" : scenerules::CutDeadPlayed(in) ? "the copy played: never on the quiet" : "waiting");
        }
        return;
    }
    // log_only / act: the candidates (new since the start, never 0 / 0xDEADBEEF, owned by no other live network)
    const ReqSnap now = ReadRequestsNow();
    char ids[520];
    std::size_t len = 0;
    ids[0] = 0;
    int n = 0, dropped = 0, kept = 0;
    const bool readable = now.read && now.cut.ok && now.ingame.ok && g_dev_dead.snap.cut.ok && g_dev_dead.snap.ingame.ok;
    if (!readable) ProbeAppend(ids, sizeof(ids), &len, "the request maps are unreadable (or the snapshot): nothing dropped");
    for (int k = 0; readable && k < 2; ++k) {
        const ReqSet& cur = k ? now.ingame : now.cut;
        const ReqSet& old = k ? g_dev_dead.snap.ingame : g_dev_dead.snap.cut;
        for (int i = 0; i < cur.n; ++i) {
            const std::uint32_t id = cur.id[i];
            if (!id || id == kReqNullId || ProbeInSet(old, id)) continue;
            if (n++ >= 4) continue;
            std::uint8_t g[16];
            const int owner = ReqOwnerOf(id, g_dev_dead.net, g);
            ProbeAppend(ids, sizeof(ids), &len, "%s0x%08X (ref %u, owner %s%s)", n > 1 ? ", " : "ids ", id, static_cast<unsigned>(cur.ref[i]),
                        id == g_dev_dead.inst_id ? "inst" : id == g_dev_dead.ent_id ? "entity" : "none", k ? ", InGameCutscene" : "");
            if (owner > 0) {
                char gt[40];
                scenerules::GuidText(g, gt, sizeof(gt));
                ProbeAppend(ids, sizeof(ids), &len, " owned by network %s: kept", gt);
                ++kept;
                continue;
            }
            if (st == S::log_only) continue;
            bool gone = false;
            const int calls = DropRequest(k == 1, id, static_cast<int>(cur.ref[i]) + 1, &gone);
            if (calls < 0) ProbeAppend(ids, sizeof(ids), &len, " NOT dropped (%s)", calls == -1 ? "the drop FAULTED: off for this run" : "the drop is off");
            else if (gone) ProbeAppend(ids, sizeof(ids), &len, " dropped (%d call(s))", calls), ++dropped;
            else ProbeAppend(ids, sizeof(ids), &len, " still held after %d call(s)", calls);
        }
    }
    if (readable && n == 0) ProbeAppend(ids, sizeof(ids), &len, "no new id in the request maps: nothing dropped");
    else if (readable && n > 4) ProbeAppend(ids, sizeof(ids), &len, " (%d new ids: only the first 4 looked at)", n);
    if (st == S::log_only) {
        g_dev_dead.told = true;
        Log("[story] cut play %s (row %d): the dev copy died (watch ended, bound no, no root, gs 0x%llX 2 s later): %s: logged only (cut_dead_escape=0)", nm,
            g_dev_dead.row, static_cast<unsigned long long>(gs), ids);
        return;
    }
    g_dev_dead.acted = true;
    g_dev_dead.act_ms = g_now;
    Log("[story] cut play %s (row %d): the dev copy died (trigger: %s; watch ended %.1f s ago, bound no, no root, gs 0x%llX): %s; %d dropped, %d kept", nm, g_dev_dead.row,
        scenerules::CutDeadTriggerName(scenerules::CutDeadTriggerOf(in)), (g_now - g_dev_dead.end_ms) / 1000.0, static_cast<unsigned long long>(gs), ids, dropped, kept);
    const int fs = movefade::FadeState();
    if (fs == 1 || fs == 2) movefade::Lift("the dev copy died");
}

// The fact's name: the allow-list's (#index), a demo row's play / AlreadyPlaying fact, else its GUID. *listed: its index or -1.
void FactName(const std::uint8_t (&g)[16], char* out, std::size_t cap, int* listed) {
    const int idx = cat::FindMFact(g);
    if (listed) *listed = idx;
    if (idx >= 0) return Put(out, cap, "%s [#%d %c]", cat::kMirrorFacts[idx].name, idx, "CPFG"[cat::kMirrorFacts[idx].cls & 3]);
    for (int r = 0; r < cat::kDemoCount; ++r) {
        if (std::memcmp(cat::kDemos[r].play, g, 16) == 0) return Put(out, cap, "%s [play fact of row %d]", cat::kDemos[r].play_name, r);
        if (std::memcmp(cat::kDemos[r].already, g, 16) == 0) return Put(out, cap, "AlreadyPlaying of %s [row %d]", cat::kDemos[r].name, r);
    }
    char gt[40];
    std::uint8_t c[16];
    std::memcpy(c, g, 16);
    scenerules::GuidText(c, gt, sizeof(gt));
    Put(out, cap, "%s [not listed]", gt);
}
// "name=v, name=v, ...; graph 1 enum 0 unknown 0" for one condition slot; *facts / *listed counted.
void WalkText(const cm::CondWalk& w, char* out, std::size_t cap, int* facts, int* listed) {
    std::size_t p = 0;
    out[0] = 0;
    for (int i = 0; i < w.n; ++i) {
        char nm[120];
        int idx = -1;
        FactName(w.f[i].guid, nm, sizeof(nm), &idx);
        std::int32_t v = 0;
        const int r = FactValue(w.f[i].fact, w.f[i].guid, w.f[i].kind, &v);
        char vt[24];
        if (r == 1) Put(vt, sizeof(vt), "%d", v);
        else Put(vt, sizeof(vt), "%s", r == 0 ? "stale" : r == -1 ? "FAULTED" : "unread");
        ++*facts;
        if (idx >= 0) ++*listed;
        const int k = std::snprintf(out + p, cap - p, "%s%s=%s%s", p ? ", " : "", nm, vt, w.f[i].via == cm::kViaGraph ? " (graph)" : "");
        if (k <= 0 || static_cast<std::size_t>(k) >= cap - p) break;
        p += static_cast<std::size_t>(k);
    }
    if (p < cap) std::snprintf(out + p, cap - p, "%s(graphs %d, lists %d, enums %d, unknown %d, capped %d, unread %d, other facts %d, dropped %d)", p ? "; " : "",
                               w.graphs, w.lists, w.enums, w.unknown, w.capped, w.unread, w.other_facts, w.dropped);
}
// "act 0 (its activate condition is false ...) stream 2 content 3 ..." of one Scene
void FieldsText(const cm::SceneFields& f, bool parent_active, char* out, std::size_t cap) {
    const char* why = cm::InactiveWhy(f, parent_active);
    std::snprintf(out, cap,
                  "activated %u (predicted %u%s%s), started %u enabled %u forced %u, relation %s, conditions stream %s / activate %s / res %s, caches %u %u %u "
                  "(+0x260 / +0x270 / +0x271), +0x29B %u, content %u, res %u, stream %u, ForceUnload %u ForceDeactivate %u, owned %u, radius %.0f m, origin %.1f %.1f %.1f",
                  f.activated, cm::PredictActive(f, parent_active) ? 1 : 0, why[0] ? ": " : "", why, f.started, f.enabled, f.forced, RelName(f.rel),
                  f.stream_cond ? "set" : "none", f.inst_cond ? "set" : "none", f.res_cond ? "set" : "none", f.c260, f.c270, f.c271, f.shortc, f.content, f.res, f.stream,
                  f.unload, f.deact, f.owned, f.radius, f.pos[0], f.pos[1], f.pos[2]);
}
// The row's AlreadyPlaying here: -1 none / unknown, 0, 1 (its network's BooleanFact nodes, else the allow-list).
int AlreadyValue(const cat::DemoRow* d) {
    if (!d || cat::GuidZero(d->already) || !(g_features & kFCutFact)) return -1;
    static NetInfo nets[1024];
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    const int nn = cat::GuidZero(d->net) ? 0 : ReadNets(nets, 1024);
    std::uintptr_t fact = 0;
    for (int i = 0; i < nn && !fact; ++i)
        if (nets[i].res && std::memcmp(nets[i].guid, d->net, 16) == 0) fact = PlayFactOf(nets[i].inst, d->already);
    if (!fact) fact = cm::ListedFact(cat::FindMFact(d->already));
    if (!db || !fact) return -1;
    const int v = CallBoolGet(db, fact);
    if (v < 0) return FactDbFaulted("the AlreadyPlaying bool get"), -1;
    return v;
}
// The distinct Scene objects with the row's GUID (the array may name one Scene more than once).
int RowScenes(const cat::DemoRow* d, std::uintptr_t* out, int cap, int* entries) {
    std::uintptr_t all[32];
    const int n = cm::ScenesOfGuid(d->guid, all, 32);
    if (entries) *entries = n;
    int k = 0;
    for (int i = 0; i < n && k < cap; ++i) {
        bool dup = false;
        for (int j = 0; j < k && !dup; ++j) dup = out[j] == all[i];
        if (!dup) out[k++] = all[i];
    }
    return k;
}
// SceneForceGate's input for one copy of the row's Scene (no game call: memory reads, the bool get of its AlreadyPlaying).
void BuildForce(const cat::DemoRow* d, const cm::SceneFields& f, bool even, cm::ForceIn* in, bool host_live = false) {
    *in = cm::ForceIn{};
    in->manager_shutdown = ArrayState() == 3;
    in->in_array = cm::InArray(f.scene);
    in->scene = f;
    in->chain_n = cm::ReadChain(f, in->chain, cm::kForceChainMax, &in->chain_complete);
    for (int i = 0; i < in->chain_n; ++i)
        in->chain[i].allowed = !cat::GuidZero(d->allowed_parent) && std::memcmp(in->chain[i].f.guid, d->allowed_parent, 16) == 0;
    in->room_parent = d->room_parent != 0;
    in->boss = cat::DemoBoss(*d);
    in->force_safe = d->force_safe != 0;
    in->already = AlreadyValue(d);
    in->even_if_already = even;
    in->host_cut_live = host_live;  // issue #2 r5 stage 5: the follow's plan is for the host's cut of this row playing now
    // what the override would activate with it: its own children (critic C19) and, for each inactive ancestor it overrides, that
    // ancestor's other children
    in->flips_n = cm::PredictFlips(f, 0, in->flips, cm::kForceFlipsMax, 3);
    std::uintptr_t below = f.scene;
    for (int i = 0; i < in->chain_n && in->flips_n < cm::kForceFlipsMax; ++i) {
        if (!in->chain[i].in_array || in->chain[i].f.activated) break;
        in->flips_n += cm::PredictFlips(in->chain[i].f, below, in->flips + in->flips_n, cm::kForceFlipsMax - in->flips_n, 2);
        below = in->chain[i].f.scene;
    }
}
// The streaming focus of a Scene: its own origin and radius, or for an OwnedByParent one (+0x240 == 2) its first ancestor that is not.
bool InStreamRange(const cm::SceneFields& f, const cm::ForceIn& in, double* dist, double* reach) {
    const cm::SceneFields* at = &f;
    for (int i = 0; i < in.chain_n && at->owned == 2; ++i) at = &in.chain[i].f;
    double sam[3] = {};
    *dist = ReadPos(Player(), sam) ? Dist(sam, at->pos) : 1e9;
    *reach = static_cast<double>(at->radius) + kStreamMargin;
    return *dist <= *reach;
}

// story_cut 6 <row>: the probe (read only, both roles). Every distinct Scene of the row, its fields, its ancestor chain, the
// facts of each condition with this game's values, the predicted flips, and the two verdicts.
bool ProbeRow(int row, char* msg, std::size_t cap) {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return Put(msg, cap, "demo-scene row 0..%d", cat::kDemoCount - 1), false;
    if ((g_features & (kFCond | kFCensus)) != (kFCond | kFCensus)) return Has(kFCond | kFCensus, msg, cap);
    cm::ListStats ls;
    if (!cm::ResolveList(&ls)) return Put(msg, cap, "the scene array is not there (not in a world)"), false;
    Log("[story] cut probe: resolver: %d scenes walked, %d conditions, %d distinct facts, %d of them on the allow-list; %d of %d allow-list facts resolved "
        "(graphs %d, unknown nodes %d, capped %d, unread %d; world %u)",
        ls.scenes, ls.conds, ls.facts, ls.listed, ls.resolved, cat::kMFactCount, ls.graphs, ls.unknown, ls.capped, ls.unread, ls.world);
    if (cat::GuidZero(d->guid)) {
        Say(g_cut_line, sizeof(g_cut_line), "cut probe row %d %s: no Scene GUID in the data", row, d->name);
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    std::uintptr_t copies[8];
    int entries = 0;
    const int nc = RowScenes(d, copies, 8, &entries);
    if (!nc) {
        Say(g_cut_line, sizeof(g_cut_line), "cut probe row %d %s: its Scene is not in this world's scene array (area %d)", row, d->name, d->area);
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    Log("[story] cut probe row %d %s: %d Scene entr%s in the array, %d distinct Scene object%s (array state %d); room_parent %d force_safe %d boss %d; "
        "AlreadyPlaying %d",
        row, d->name, entries, entries == 1 ? "y" : "ies", nc, nc == 1 ? "" : "s", ArrayState(), d->room_parent, d->force_safe, cat::DemoBoss(*d) ? 1 : 0, AlreadyValue(d));
    char force_word[220] = {}, mirror_word[160] = {};
    int ok_copies = 0;
    for (int c = 0; c < nc; ++c) {
        cm::SceneFields f;
        if (!cm::ReadFields(copies[c], &f)) {
            Log("[story] cut probe row %d copy %d: the Scene 0x%llX did not read", row, c + 1, static_cast<unsigned long long>(copies[c]));
            continue;
        }
        static cm::ForceIn in;
        BuildForce(d, f, false, &in);
        bool act[cm::kForceChainMax] = {};
        cm::ChainActive(in, act, nullptr);
        char t[700];
        FieldsText(f, in.chain_n == 0 || act[0], t, sizeof(t));
        Log("[story] cut probe row %d copy %d/%d: Scene 0x%llX: %s", row, c + 1, nc, static_cast<unsigned long long>(f.scene), t);
        cm::MirrorIn mi;
        mi.room_parent = in.room_parent;
        mi.active = f.activated != 0;
        auto slots = [&](const cm::SceneFields& s, const char* who) {
            cm::CondWalk w[3];
            cm::WalkScene(s, w);
            const std::uintptr_t ptr[3] = {s.stream_cond, s.inst_cond, s.res_cond};
            for (int k = 0; k < 3; ++k) {
                if (!ptr[k]) continue;
                ++mi.conds;
                char ft[1500];
                WalkText(w[k], ft, sizeof(ft), &mi.facts, &mi.listed);
                mi.evaluable = mi.evaluable && w[k].Evaluable();
                Log("[story] cut probe row %d copy %d %s %s: %s", row, c + 1, who, cm::kSlotNames[k], ft);
            }
        };
        slots(f, "its Scene");
        for (int i = 0; i < in.chain_n; ++i) {
            char gt[40];
            scenerules::GuidText(in.chain[i].f.guid, gt, sizeof(gt));
            if (!in.chain[i].in_array) {
                Log("[story] cut probe row %d copy %d ancestor %d: 0x%llX is not in the scene array (not read)", row, c + 1, i + 1,
                    static_cast<unsigned long long>(in.chain[i].f.scene));
                continue;
            }
            const bool pa = i + 1 >= in.chain_n || act[i + 1];
            FieldsText(in.chain[i].f, pa, t, sizeof(t));
            Log("[story] cut probe row %d copy %d ancestor %d: %s%s%s: %s", row, c + 1, i + 1, gt, in.chain[i].room ? " (the private room's instances)" : "",
                in.chain[i].allowed ? " (the row's allowed parent)" : "", t);
            char who[32];
            std::snprintf(who, sizeof(who), "ancestor %d", i + 1);
            if (!act[i]) slots(in.chain[i].f, who);
        }
        for (int i = 0; i < in.flips_n; ++i) {
            char gt[40];
            scenerules::GuidText(in.flips[i].guid, gt, sizeof(gt));
            if (in.flips[i].row >= 0)
                Log("[story] cut probe row %d copy %d: predicted flip %d: %s (catalogued row %d %s)", row, c + 1, i + 1, gt, in.flips[i].row, cat::kDemos[in.flips[i].row].name);
            else Log("[story] cut probe row %d copy %d: predicted flip %d: %s (not catalogued)", row, c + 1, i + 1, gt);
        }
        cm::MirrorVerdict(mi, mirror_word, sizeof(mirror_word));
        const cm::ForceVerdict v = cm::SceneForceGate(in);
        double dist = 0, reach = 0;
        const bool in_range = InStreamRange(f, in, &dist, &reach);
        if (v.ok) ++ok_copies;
        Put(force_word, sizeof(force_word), "%s%s (Sam %.0f m from its focus: %s; it streams within %.0f m)", v.ok ? "" : "refuse: ", v.why, dist,
            in_range ? "in range" : "story_cut 5 first", reach);
        Log("[story] cut probe row %d copy %d: mirror would: %s; force would: %s; predicted flips %d", row, c + 1, mirror_word, force_word, in.flips_n);
    }
    Say(g_cut_line, sizeof(g_cut_line), "cut probe row %d %s: %d copies; mirror would: %s; force would: %s%s", row, d->name, nc, mirror_word, force_word,
        ok_copies > 1 ? " (more than one copy qualifies: story_cut 7 refuses unless only one is in range)" : "");
    return Put(msg, cap, "%s", g_cut_line), true;
}

// The override itself (story_cut 7 and, issue #2 r5 stage 5, the guest's follow): the copies of the row's Scene that pass
// SceneForceGate, of them the one whose streaming focus holds Sam (critic C3: two in range -> refused), its bytes written
// top-down (the topmost overridden ancestor first, the row's Scene last) only into caches whose condition pointer is non-null,
// then SetForcedActivation (the topmost ancestor with its own +0x330, the Scene with 1). g_force holds the bytes before.
// 1 forced (*scene, *was330 its Scene and its +0x330 before; `line` the log text), 0 already activated (nothing written),
// -1 refused, -2 Sam out of its streaming range (a wait for the follow), -3 a write or call FAULTED (kFForce off, restored).
int ForceScene(const cat::DemoRow* d, int row, bool even, bool host_live, bool follow, char* line, std::size_t cap, std::uintptr_t* scene, std::uint8_t* was330,
               std::uint8_t* act_after) {
    if (cat::GuidZero(d->guid)) return Put(line, cap, "no Scene GUID in the data"), -1;
    std::uintptr_t copies[8];
    int entries = 0;
    const int nc = RowScenes(d, copies, 8, &entries);
    if (!nc) return Put(line, cap, "its Scene is not in this world's scene array"), -1;
    // the copies that pass the gate; of them the ones whose streaming focus holds Sam (critic C3: two in range -> refused)
    static cm::ForceIn ins[8];
    static cm::SceneFields fs[8];
    int pick = -1, near_n = 0, ok_n = 0;
    char last_why[200] = "no copy read", range_why[200] = {};
    for (int c = 0; c < nc; ++c) {
        if (!cm::ReadFields(copies[c], &fs[c])) continue;
        BuildForce(d, fs[c], even, &ins[c], host_live);
        const cm::ForceVerdict v = cm::SceneForceGate(ins[c]);
        if (!v.ok) {
            Put(last_why, sizeof(last_why), "%s", v.why);
            continue;
        }
        ++ok_n;
        double dist = 0, reach = 0;
        if (!InStreamRange(fs[c], ins[c], &dist, &reach)) {
            Put(range_why, sizeof(range_why), "Sam is %.0f m from its streaming focus (it streams within %.0f m)%s", dist, reach, follow ? "" : ": story_cut 5 first");
            continue;
        }
        ++near_n;
        if (pick < 0) pick = c;
    }
    if (near_n > 1) return Put(line, cap, "%d copies of its Scene qualify within streaming range (which one is live is not known)", near_n), -1;
    if (pick < 0) return ok_n > 0 ? (Put(line, cap, "%s", range_why), -2) : (Put(line, cap, "%s", last_why), -1);
    cm::ForceIn& in = ins[pick];
    in.copies = nc;
    in.copies_ok = 1;
    const cm::ForceVerdict v = cm::SceneForceGate(in);
    if (!v.ok) return Put(line, cap, "%s", v.why), -1;
    if (v.nothing) return Put(line, cap, "its Scene is already activated: nothing to write"), 0;
    ForceRun fr;
    fr.row = row;
    fr.world = coop::LocalWorldSerial();
    fr.follow = follow;
    fr.n = 1 + (v.top + 1);
    fr.e[0].scene = in.scene.scene;
    fr.e[0].saved330 = in.scene.forced;
    std::memcpy(fr.e[0].guid, in.scene.guid, 16);
    for (int i = 0; i <= v.top; ++i) {
        fr.e[1 + i].scene = in.chain[i].f.scene;
        fr.e[1 + i].saved330 = in.chain[i].f.forced;
        std::memcpy(fr.e[1 + i].guid, in.chain[i].f.guid, 16);
    }
    fr.player = Player();
    fr.area = CurrentArea();
    char wt[400] = {};
    std::size_t wp = 0;
    bool fault = false;
    for (int i = fr.n - 1; i >= 0 && !fault; --i) {
        const cm::SceneFields& f = i == 0 ? in.scene : in.chain[i - 1].f;
        const cm::CacheWrites w = cm::PlanWrites(f);
        const bool want[3] = {w.c260, w.c270, w.c271};
        const std::uint8_t had[3] = {f.c260, f.c270, f.c271};
        for (int k = 0; k < 3 && !fault; ++k) {
            fr.e[i].saved[k] = had[k];
            if (!want[k]) continue;
            if (!PutU8(f.scene + kCacheOff[k], 1)) {
                fault = true;
                break;
            }
            fr.e[i].wrote[k] = true;
            const int n = std::snprintf(wt + wp, sizeof(wt) - wp, "%s%s+0x%X 0->1", wp ? ", " : "", i ? "parent " : "", static_cast<unsigned>(kCacheOff[k]));
            if (n > 0 && static_cast<std::size_t>(n) < sizeof(wt) - wp) wp += static_cast<std::size_t>(n);
        }
    }
    g_force = fr;
    g_force.on = true;
    g_force_world_gone = false;
    if (fault) {
        g_features &= ~kFForce;
        ForceRelease("a cache write FAULTED");
        return Put(line, cap, "a cache write FAULTED (the override is off for this run)"), -3;
    }
    bool ok = true;
    if (v.top >= 0) ok = CallForced(in.chain[v.top].f.scene, in.chain[v.top].f.forced);
    ok = ok && CallForced(in.scene.scene, 1);
    if (!ok) {
        g_features &= ~kFForce;
        ForceRelease("SetForcedActivation FAULTED");
        CallForced(in.scene.scene, in.scene.forced);
        return Put(line, cap, "SetForcedActivation FAULTED (the override is off for this run)"), -3;
    }
    cm::SceneFields after;
    cm::ReadFields(in.scene.scene, &after);
    Put(line, cap, "%s; SetForcedActivation ok; activated %u -> %u, content %u, caches %u %u %u (Scene 0x%llX, 1 of %d copies; %s)",
        wp ? wt : "no cache to write (every condition pointer null or its cache 1)", in.scene.activated, after.activated, after.content, after.c260, after.c270, after.c271,
        static_cast<unsigned long long>(in.scene.scene), nc, v.why);
    if (scene) *scene = in.scene.scene;
    if (was330) *was330 = in.scene.forced;
    if (act_after) *act_after = after.activated;
    return 1;
}

// story_cut 7 <row> [1]: force the row's Scene active by the condition-cache override, then story_cut 1's watch. [1]: even if its
// AlreadyPlaying is set. Sandbox tier (the guest: lab tier in a hidden run, as story_order 2's guest-lock test).
bool ForceRow(int row, bool even, char* msg, std::size_t cap) {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return Put(msg, cap, "demo-scene row 0..%d", cat::kDemoCount - 1), false;
    if (g_cut.on) return Put(msg, cap, "a play (row %d) is still being watched: story_cut 2 stops it", g_cut.row), false;
    if (g_force.on) return Put(msg, cap, "row %d's Scene is still forced (%s)", g_force.row, g_force.follow ? "the cut follow's override" : "story_cut 7"), false;
    char line[600];
    std::uintptr_t scene = 0;
    std::uint8_t was = 0, act = 0;
    const int r = ForceScene(d, row, even, false, false, line, sizeof(line), &scene, &was, &act);
    if (r < 0) {
        Say(g_cut_line, sizeof(g_cut_line), "cut force %s (row %d) refused: %s; no byte written", d->name, row, line);
        return Put(msg, cap, "%s", g_cut_line), false;
    }
    if (r == 0) {
        Log("[story] cut force %s (row %d): its Scene is already activated: nothing to write; story_cut 1's play instead", d->name, row);
        return CutCmd(1, row, msg, cap);
    }
    Log("[story] cut force %s (row %d): %s", d->name, row, line);
    // story_cut 1's watch: the network spawns (spawning), then its start or its play fact (waiting), then its end (CutEnd restores)
    HostNote();
    if (!g_cut_went || g_cut_pose.area != CurrentArea()) {
        g_cut_pose.held = ReadSam(g_cut_pose.tf);
        g_cut_pose.area = CurrentArea();
        g_cut_went = false;
    }
    g_cut_restore = false;
    g_cut = CutRun{};
    g_cut.on = true;
    g_cut.row = row;
    g_cut.scene = scene;
    g_cut.t0 = g_cut.phase_t0 = g_now;
    g_cut.phase = CutRun::spawning;
    g_cut.forced_set = true;
    g_cut.forced_was = was;
    Say(g_cut_line, sizeof(g_cut_line), "cut force %s (row %d): its Scene forced active (activated %u); waiting for its network", d->name, row, act);
    return Put(msg, cap, "%s", g_cut_line), true;
}

// ---------------------------------------------------------------- story_fact (issue #2 r5 stage 1)
// 0 the allow-list with this game's values (read only); 1 <index> <value> set one (host / solo: sandbox tier; the guest: lab tier
// in a hidden run only); 2 <index> one fact, its value and the loaded Scenes that read it. The index is the allow-list's
// (tools/testenv/mirror-facts.txt order, 0-based: the debug actions take numbers only); the log names the fact.
struct FactWatchRun {
    bool on = false;
    int idx = -1, step = 0;
    double t0 = 0;
} g_fact_watch;
void FactRowsLog(int idx, const char* when) {
    int rows[16], n = 0;
    for (int i = 0; i < cat::kMFactReaderCount && n < 16; ++i)
        if (cat::kMFactReaders[i].fact == idx) rows[n++] = cat::kMFactReaders[i].row;
    for (int i = 0; i < cat::kMFactOwnerCount && n < 16; ++i) {
        if (cat::kMFactOwners[i].fact != idx) continue;
        bool dup = false;
        for (int j = 0; j < n && !dup; ++j) dup = rows[j] == cat::kMFactOwners[i].row;
        if (!dup) rows[n++] = cat::kMFactOwners[i].row;
    }
    for (int i = 0; i < n; ++i) LogSceneFields(rows[i], when);
}
void FactWatchTick() {
    if (!g_fact_watch.on) return;
    static constexpr double kAt[3] = {100, 500, 2000};
    static constexpr const char* kWhen[3] = {"fact +0.1 s", "fact +0.5 s", "fact +2 s"};
    if (g_now - g_fact_watch.t0 < kAt[g_fact_watch.step]) return;
    FactRowsLog(g_fact_watch.idx, kWhen[g_fact_watch.step]);
    if (++g_fact_watch.step >= 3) g_fact_watch.on = false;
}
bool FactCmd(int op, int idx, double value, char* msg, std::size_t cap) {
    if (op != 0 && op != 1 && op != 2) return Put(msg, cap, "story_fact: 0 the allow-list's values, 1 <index> <value> set, 2 <index> one fact"), false;
    if (!Has(kFCond | kFCensus, msg, cap)) return false;
    cm::ListStats ls;
    if (!cm::ResolveList(&ls, op == 0)) return Put(msg, cap, "the scene array is not there (not in a world)"), false;
    if (op == 0) {
        char line[1800];
        std::size_t p = 0;
        int part = 0, have = 0;
        for (int i = 0; i < cat::kMFactCount; ++i) {
            const cat::MFactRow& m = cat::kMirrorFacts[i];
            const std::uintptr_t f = cm::ListedFact(i);
            char vt[24] = "-";
            if (f) {
                std::int32_t v = 0;
                const int r = FactValue(f, m.guid, m.kind, &v);
                if (r == 1) Put(vt, sizeof(vt), "%d", v), ++have;
                else Put(vt, sizeof(vt), "%s", r == 0 ? "stale" : r == -1 ? "FAULTED" : "unread");
            }
            if (p > sizeof(line) - 120) {
                Log("[story] story fact list (part %d): %s", ++part, line);
                p = 0;
            }
            const int k = std::snprintf(line + p, sizeof(line) - p, "%s#%d %s=%s", p ? " " : "", i, m.name, vt);
            if (k > 0) p = static_cast<std::size_t>(k) < sizeof(line) - p ? p + static_cast<std::size_t>(k) : sizeof(line) - 1;
        }
        if (p) Log("[story] story fact list (part %d): %s", ++part, line);
        Say(g_cut_line, sizeof(g_cut_line), "story fact list: %d facts on the allow-list (crc 0x%08X), %d resolved here, %d read (%d scenes, %d conditions, %d distinct facts, %d listed)",
            cat::kMFactCount, cat::kMirrorListCrc, ls.resolved, have, ls.scenes, ls.conds, ls.facts, ls.listed);
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    const cat::MFactRow* m = cat::MFact(idx);
    if (!m) return Put(msg, cap, "allow-list index 0..%d (story_fact 0 lists them)", cat::kMFactCount - 1), false;
    const std::uintptr_t f = cm::ListedFact(idx);
    const char* kind = m->kind == cat::kMFactInt ? "int" : "bool";
    if (!f) {
        Say(g_cut_line, sizeof(g_cut_line), "story fact #%d %s (%s, %s): not resolved here (no loaded Scene's condition reads it)", idx, m->name, kind, cat::MFactClassName(m->cls));
        return Put(msg, cap, "%s", g_cut_line), op == 2;
    }
    std::int32_t before = 0;
    const int r0 = FactValue(f, m->guid, m->kind, &before);
    if (r0 != 1) return Put(msg, cap, "story fact #%d %s: %s", idx, m->name, r0 == 0 ? "stale pointer" : r0 == -1 ? "the get FAULTED" : "its get is off (a byte check)"), false;
    if (op == 2) {
        Say(g_cut_line, sizeof(g_cut_line), "story fact #%d %s (%s, %s): %d; %d loaded Scene(s) read it", idx, m->name, kind, cat::MFactClassName(m->cls), before, cm::ListedReaders(idx));
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    // op 1: the set. Host / solo: sandbox tier; the guest: lab tier, only in a hidden run (her copy is sandboxed and replaced by
    // the host's next save: the guest_lock_test pattern of story_order 2)
    const bool guest = g_session.role == 2;
    char b[200];
    if (const char* w = Gate(guest ? sr::JumpTier::lab : sr::JumpTier::sandbox, false, b, sizeof(b), true, guest && automation::Enabled())) {
        Say(g_cut_line, sizeof(g_cut_line), "story fact #%d %s set refused: %s", idx, m->name, w);
        return Put(msg, cap, "%s", g_cut_line), false;
    }
    const std::int32_t want = static_cast<std::int32_t>(value);
    if (m->kind == cat::kMFactBool && want != 0 && want != 1) return Put(msg, cap, "a bool fact takes 0 or 1"), false;
    if (!(g_features & (m->kind == cat::kMFactInt ? kFIntFact : kFCutFact))) return Has(m->kind == cat::kMFactInt ? kFIntFact : kFCutFact, msg, cap);
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!db || !cm::FactLive(f, m->guid, m->kind)) return Put(msg, cap, "story fact #%d %s: no FactDatabase or a stale pointer", idx, m->name), false;
    const bool set_ok = m->kind == cat::kMFactInt ? CallIntSet(db, f, want) : CallBoolSet(db, f, static_cast<std::uint8_t>(want));
    if (!set_ok) {
        FactDbFaulted(m->kind == cat::kMFactInt ? "story_fact's int set" : "story_fact's bool set");
        return Put(msg, cap, "story fact #%d %s: the set FAULTED (the fact tools are off: restart the game)", idx, m->name), false;
    }
    std::int32_t after = -1;
    FactValue(f, m->guid, m->kind, &after);
    Say(g_cut_line, sizeof(g_cut_line), "story fact #%d %s (%s, %s) set: %d -> %d (read back %d); %d loaded Scene(s) read it; their rows' scene fields at 0.1, 0.5 and 2 s",
        idx, m->name, kind, cat::MFactClassName(m->cls), before, want, after, cm::ListedReaders(idx));
    FactRowsLog(idx, "fact +0 s");
    g_fact_watch = FactWatchRun{true, idx, 0, g_now};
    return Put(msg, cap, "%s", g_cut_line), true;
}
// issue #2 r5 stage 7 (critic C22), story_cut 1 <row> 2: the row's play fact set as HER mission does (the guest of a hidden run
// only, lab tier): through the bool set itself, NOT marked as the mod's (t_mod_set), so her cut relay's detour sees a mission set
// (a script-set row is held only with cut_arm_script=1). No watch of the mod's (g_cut stays off): the relay, the host's plan or
// her own network own what follows. Read back after it: 0 means the detour held it.
bool HerMissionSet(const cat::DemoRow* d, int row, const NetInfo& net, char* msg, std::size_t cap) {
    if (cat::GuidZero(d->play)) return Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s has no play fact in the data", d->name), Put(msg, cap, "%s", g_cut_line), false;
    if (!(g_features & kFCutFact)) return Say(g_cut_line, sizeof(g_cut_line), "cut refused: the play fact step is off (a byte check)"), Put(msg, cap, "%s", g_cut_line), false;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    const std::uintptr_t fact = db ? PlayFactOf(net.inst, d->play) : 0;
    if (!fact) {
        Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s", db ? "its play fact is not among the network's BooleanFact nodes" : "no FactDatabase");
        return Put(msg, cap, "%s", g_cut_line), false;
    }
    const int was = CallBoolGet(db, fact);
    if (was < 0) {
        g_features &= ~kFCutFact;
        return Say(g_cut_line, sizeof(g_cut_line), "cut refused: the bool get FAULTED (the play fact step off for this run)"), Put(msg, cap, "%s", g_cut_line), false;
    }
    if (was != 0) return Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s's play fact reads 1 already", d->name), Put(msg, cap, "%s", g_cut_line), false;
    if (!CallBoolSetRaw(db, fact, 1)) {  // not CallBoolSet: unmarked, as her mission's own set
        g_features &= ~kFCutFact;
        return Say(g_cut_line, sizeof(g_cut_line), "cut refused: the bool set FAULTED (the play fact step off for this run)"), Put(msg, cap, "%s", g_cut_line), false;
    }
    const int now_v = CallBoolGet(db, fact);
    char t[200];
    NetText(net, t, sizeof(t));
    Say(g_cut_line, sizeof(g_cut_line), "cut play %s (row %d): the play fact %s set as her mission does (not the mod's set; network %s): %d -> %d%s", d->name, row,
        d->play_name, t, was, now_v, now_v == 0 ? " (held back: her cut relay holds it)" : " (made: not held)");
    Log("[story] %s", g_cut_line);
    return Put(msg, cap, "%s", g_cut_line), true;
}
bool CutCmd(int op, int row, char* msg, std::size_t cap) {
    if (op == 0) return Has(kFCensus, msg, cap) && Census(msg, cap);
    if (op == 4) {
        if (!Has(kFCensus, msg, cap)) return false;
        if (!cat::Demo(row)) return Put(msg, cap, "demo-scene row 0..%d", cat::kDemoCount - 1), false;
        RowLog(row);
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    if (op == 6) {  // issue #2 r5 stage 1: the probe (read only, both roles)
        if (!Has(kFCensus | kFCond, msg, cap)) return false;
        return ProbeRow(row, msg, cap);
    }
    if (op == 7) {  // issue #2 r5 stage 1: the override (sandbox tier; the guest: lab tier in a hidden run only)
        if (!Has(kFCut | kFGate | kFCensus | kFCond | kFForce, msg, cap)) return false;
        const bool guest = g_session.role == 2;
        char b7[200];
        if (const char* w = Gate(guest ? sr::JumpTier::lab : sr::JumpTier::sandbox, false, b7, sizeof(b7), false, guest && automation::Enabled()))
            return Say(g_cut_line, sizeof(g_cut_line), "cut force refused: %s; no byte written", w), Put(msg, cap, "%s", w), false;
        return ForceRow(row, g_force_even, msg, cap);
    }
    if (op != 1 && op != 2 && op != 3 && op != 5)
        return Put(msg, cap, "story_cut: 0 census, 1 row play [1 as the mission, 2 as her mission], 2 stop, 3 restore Sam, 4 row log, 5 row go, 6 row probe, 7 row force [1]"), false;
    if (!Has(kFCut | kFGate, msg, cap)) return false;
    char b[200];
    // issue #2 r5 stage 7 (critic C22): story_cut 1 <row> 2 is the guest's (lab tier, a hidden run with redirected saves only)
    const bool as_her = op == 1 && g_cut_as_her;
    if (as_her && g_session.role != 2)
        return Say(g_cut_line, sizeof(g_cut_line), "cut refused: story_cut 1 <row> 2 is the guest's (her mission's set, for her cut relay)"), Put(msg, cap, "%s", g_cut_line), false;
    if (const char* w = as_her ? Gate(sr::JumpTier::lab, false, b, sizeof(b), false, automation::Enabled()) : Gate(sr::JumpTier::sandbox, op == 2, b, sizeof(b)))
        return Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s", w), Put(msg, cap, "%s", w), false;
    if (op == 1) {
        const cat::DemoRow* d = cat::Demo(row);
        if (!d) return Put(msg, cap, "demo-scene row 0..%d", cat::kDemoCount - 1), false;
        if (g_cut.on) return Put(msg, cap, "a play (row %d) is still being watched: story_cut 2 stops it", g_cut.row), false;
        SceneInfo si;
        const std::uintptr_t sc = SceneOfRow(row, &si);
        if (!sc) {
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s is not loaded in this world (its mission's area is %d; load a story point near Order %d)", d->name, d->area,
                d->order);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        // A scene that is not activated (its ActivateCondition false here, or its content not loaded) has no actors: refused.
        if (!si.activated) {
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s is loaded but %s (start req %u, stop req %u, forced %u): its condition is false here", d->name,
                SceneWord(si), si.start_req, si.stop_req, si.forced);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        const int nn = ReadNets(g_nets, 1024);
        if (nn < 0) return Say(g_cut_line, sizeof(g_cut_line), "cut refused: the sequence network registry is unreadable"), Put(msg, cap, "%s", g_cut_line), false;
        if (cat::GuidZero(d->net)) {
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s has no sequence network in the data (demo-scenes.txt column 6)", d->name);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        int idx[32];
        const int k = NetsOfRow(d, nn, idx, 32);
        int pick = -1, waiting = -1;
        for (int i = 0; i < k && pick < 0; ++i)
            if (g_nets[idx[i]].Idle() && !g_nets[idx[i]].started) pick = idx[i];
        // spawned and running: an AutoStart network in its wait loop (the mission's play fact is not set); the fact way
        for (int i = 0; i < k && pick < 0 && waiting < 0; ++i)
            if (!g_nets[idx[i]].Idle() && g_nets[idx[i]].started && g_nets[idx[i]].autos) waiting = idx[i];
        if (k > 0 && pick < 0 && (waiting < 0 || cat::GuidZero(d->play) || !(g_features & kFCutFact))) {
            char t[200];
            NetText(g_nets[idx[0]], t, sizeof(t));
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s's network already runs (%s): %s", d->name,
                waiting < 0 ? "not in a wait loop: busy or has already played"
                : cat::GuidZero(d->play) ? "its wait loop; no play fact in the data"
                                         : "its wait loop; the play fact step is off",
                t);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        if (!si.started) {
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s is not started (its mission has not started it)", d->name);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        // issue #2 r5 stage 7: her mission's set needs its network in its wait loop (a mission sets the fact only there)
        if (as_her) {
            if (waiting < 0) {
                Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s's network is not in its wait loop here (story_cut 1 <row> 2 sets its play fact as her mission does)", d->name);
                return Put(msg, cap, "%s", g_cut_line), false;
            }
            return HerMissionSet(d, row, g_nets[waiting], msg, cap);
        }
        const int can = CallCanStartCut();
        if (can < 0) {
            g_features &= ~kFCut;
            return Put(msg, cap, "CanStartCutscene FAULTED; cutscene play off for this run"), false;
        }
        if (!can) {
            Say(g_cut_line, sizeof(g_cut_line), "cut refused: the game refuses a cutscene now (gs 0x%llX, phase)", static_cast<unsigned long long>(Gs()));
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        const NetInfo net = pick >= 0 ? g_nets[pick] : NetInfo{};
        if (pick >= 0 && net.gated) {
            const int g = CallNetGate();
            if (g < 0) {
                g_features &= ~kFCut;
                return Put(msg, cap, "the sequence gate FAULTED; cutscene play off for this run"), false;
            }
            if (!g)
                return Say(g_cut_line, sizeof(g_cut_line), "cut refused: the game's sequence gate is shut (a movie, a load or a menu)"), Put(msg, cap, "%s", g_cut_line),
                       false;
        }
        if (k == 0 && si.stream == 0 && si.radius > 0) {
            double sam[3] = {};
            const double dist = ReadPos(Player(), sam) ? Dist(sam, si.pos) : 1e9;
            if (dist > si.radius + kStreamMargin) {
                Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s is out of streaming range: %.0f m from Sam (it streams within %.0f m: the radius + %.0f m): story_cut 5 %d takes Sam there",
                    d->name, dist, si.radius + kStreamMargin, kStreamMargin, row);
                return Put(msg, cap, "%s", g_cut_line), false;
            }
        }
        HostNote();
        // story_cut 5's pose (before its go) stays the one story_cut 3 goes back to
        if (!g_cut_went || g_cut_pose.area != CurrentArea()) {
            g_cut_pose.held = ReadSam(g_cut_pose.tf);
            g_cut_pose.area = CurrentArea();
            g_cut_went = false;
        }
        g_cut_restore = false;
        if (waiting >= 0) {
            // the network waits for its play fact: set it (the network leaves its wait loop on its next update)
            g_cut = CutRun{};
            g_cut.on = true;
            g_cut.row = row;
            g_cut.scene = sc;
            g_cut.net = g_cut.net0 = g_nets[waiting].inst;
            g_cut.t0 = g_cut.phase_t0 = g_now;
            g_cut.probe_row = row;
            g_cut.snap = ReadRequestsNow();  // round 18 (B2a / B2b): the request maps before the copy
            char t[200], why[160] = {};
            NetText(g_nets[waiting], t, sizeof(t));
            Log("[story] cut play %s (row %d): network %s (1 of %d matching) runs its wait loop; its play fact next", d->name, row, t, k);
            if (!FactStart(d, g_cut.net, why, sizeof(why))) {
                g_cut.on = false;
                Say(g_cut_line, sizeof(g_cut_line), "cut refused: %s: %s", d->name, why);
                return Put(msg, cap, "%s", g_cut_line), false;
            }
            g_cut.phase = CutRun::playing;
            g_cut.net_started = true;
            CutProbe("start");  // round 18 (B2a)
            Say(g_cut_line, sizeof(g_cut_line), "cut play %s (row %d): its play fact set; watching", d->name, row);
            return Put(msg, cap, "%s", g_cut_line), true;
        }
        if (k == 0) {
            // not spawned: the scene's content is out of range. Forced active, it spawns and the network registers itself.
            char st[200];
            SceneText(si, st, sizeof(st));
            if (!CallForced(sc, 1)) {
                g_features &= ~kFCut;
                return Say(g_cut_line, sizeof(g_cut_line), "cut play: SetForcedActivation FAULTED; cutscene play off for this run"), Put(msg, cap, "%s", g_cut_line), false;
            }
            g_cut = CutRun{};
            g_cut.on = true;
            g_cut.row = row;
            g_cut.scene = sc;
            g_cut.t0 = g_cut.phase_t0 = g_now;
            g_cut.phase = CutRun::spawning;
            g_cut.forced_set = true;
            g_cut.forced_was = si.forced;
            Log("[story] cut play %s (row %d): its network is not spawned (%s); the scene forced active, waiting for its content", d->name, row, st);
            Say(g_cut_line, sizeof(g_cut_line), "cut play %s (row %d): forced active; waiting for its network", d->name, row);
            return Put(msg, cap, "%s", g_cut_line), true;
        }
        // The mission's own order: the gs 0x40 request first (the network does not raise it), then the network's start.
        const ReqSnap snap0 = ReadRequestsNow();  // round 18 (B2a / B2b): the request maps before the copy
        if (!CallNotifyStart()) {
            g_features &= ~kFCut;
            return Say(g_cut_line, sizeof(g_cut_line), "cut play: DSNotifyStartSequence FAULTED; cutscene play off for this run"), Put(msg, cap, "%s", g_cut_line), false;
        }
        if (!CallPtr1(A(kNetStart), net.inst)) {
            CallPtr1(A(kNotifyEndSeq), 0);
            g_features &= ~kFCut;
            return Say(g_cut_line, sizeof(g_cut_line), "cut play: the network Start FAULTED; cutscene play off for this run"), Put(msg, cap, "%s", g_cut_line), false;
        }
        g_cut = CutRun{};
        g_cut.on = true;
        g_cut.row = row;
        g_cut.scene = sc;
        g_cut.net = g_cut.net0 = net.inst;
        g_cut.notified = true;
        g_cut.t0 = g_now;
        g_cut.snap = snap0;
        g_cut.probe_row = row;
        char t[200];
        NetText(net, t, sizeof(t));
        Log("[story] cut play %s (row %d): network %s (1 of %d matching) asked to start", d->name, row, t, k);
        CutProbe("start");  // round 18 (B2a)
        Say(g_cut_line, sizeof(g_cut_line), "cut play %s (row %d): network asked to start; watching", d->name, row);
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    if (op == 2) {
        // issue #2 r5 stage 1: nothing to stop is not a failure (a scripted stop after a play that may have ended by itself); a
        // run still waiting for its network (story_cut 7's force) ends here, its bytes restored
        if (!g_cut.on) return Put(msg, cap, "nothing to stop: no play of ours is running"), true;
        if (!g_cut.net) {
            CutEnd("stopped by request (before its network spawned)");
            return Put(msg, cap, "%s", g_cut_line), true;
        }
        if (!NetRegistered(g_cut.net)) {
            g_cut.net = 0;
            CutEnd("stopped by request (the network had left the registry)");
            return Put(msg, cap, "%s", g_cut_line), true;
        }
        NetInfo x;
        const bool idle = ReadNet(g_cut.net, &x) && x.Idle();
        if (idle) WithdrawStart(g_cut.net);
        if (!idle && !CallPtr1(A(kNetStop), g_cut.net)) {
            g_features &= ~kFCut;
            CutEnd("the network Stop FAULTED (cutscene play off for this run)");
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        CutEnd(idle ? "stopped by request (the network was idle)" : "stopped by request (network Stop)");
        return Put(msg, cap, "%s", g_cut_line), true;
    }
    if (op == 5) {
        // Sam to the row's scene origin (the ground under it): within its radius the game streams and activates it itself
        const cat::DemoRow* d = cat::Demo(row);
        if (!d) return Put(msg, cap, "demo-scene row 0..%d", cat::kDemoCount - 1), false;
        if (g_cut.on) return Put(msg, cap, "a play (row %d) is still being watched: story_cut 2 stops it", g_cut.row), false;
        SceneInfo si;
        if (!SceneOfRow(row, &si)) {
            Say(g_cut_line, sizeof(g_cut_line), "cut go refused: %s is not loaded in this world (its mission's area is %d; load a story point near Order %d)", d->name, d->area,
                d->order);
            return Put(msg, cap, "%s", g_cut_line), false;
        }
        double sam[3] = {};
        ReadPos(Player(), sam);
        const double was = Dist(sam, si.pos);
        if (!g_cut_went || g_cut_pose.area != CurrentArea()) {
            g_cut_pose.held = ReadSam(g_cut_pose.tf);
            g_cut_pose.area = CurrentArea();
        }
        const double v[3] = {si.pos[0], si.pos[1], 0};  // z 0: the ground under x, y
        char m[200] = {};
        const bool ok = dev::Command(dev::Op::go_to, v, m, sizeof(m));
        g_cut_went = ok || g_cut_went;
        g_cut_restore = g_cut_went && g_cut_pose.held;
        char st[240];
        SceneText(si, st, sizeof(st));
        Say(g_cut_line, sizeof(g_cut_line), "cut go %s (row %d): Sam to the scene's origin %.1f %.1f (the ground; %.0f m away, radius %.0f m; scene %s): %s", d->name, row,
            si.pos[0], si.pos[1], was, si.radius, st, m);
        return Put(msg, cap, "%s", g_cut_line), ok;
    }
    // 3: Sam back to the pose before our play (through dev_goto's tracker)
    if (!g_cut_pose.held) return Put(msg, cap, "no pose held (no play of ours in this world)"), false;
    if (g_cut_pose.area != CurrentArea())
        return Put(msg, cap, "the pose held is from area %d (you are in %d): not restored", g_cut_pose.area, CurrentArea()), false;
    double p[3];
    std::memcpy(p, g_cut_pose.tf, sizeof(p));
    const double v[3] = {p[0], p[1], p[2]};
    char m[200] = {};
    const bool ok = dev::Command(dev::Op::go_to, v, m, sizeof(m));
    Say(g_cut_line, sizeof(g_cut_line), "cut restore: Sam back to %.1f %.1f %.1f: %s", p[0], p[1], p[2], m);
    if (ok) g_cut_restore = g_cut_went = false;
    return Put(msg, cap, "%s", m), ok;
}
void CutTick() {
    if (!g_cut.on || g_now < g_cut.next_poll) return;
    g_cut.next_poll = g_now + 250;
    // the scene must still be in the array (a load drops it, and the network with it); a cut follow run has no scene of its
    // own (its network is found by GUID): the registry check below covers it
    if (g_cut.scene) {
        bool present = false;
        const int n = ReadScenes(g_scenes, 4096);
        for (int i = 0; i < n && !present; ++i) present = g_scenes[i].scene == g_cut.scene;
        if (!present) {
            g_cut.scene = g_cut.net = 0;
            CutEnd("the scene left the array");
            return;
        }
    } else if (!g_cut.follow) {
        g_cut.net = 0;
        CutEnd("the scene left the array");
        return;
    }
    ForceReassert();  // issue #2 r5 stage 1: story_cut 7's caches held while its run is watched
    if (g_cut.phase == CutRun::spawning) {
        const int nn = ReadNets(g_nets, 1024);
        int idx[4];
        const int k = nn > 0 ? NetsOfRow(cat::Demo(g_cut.row), nn, idx, 4) : 0;
        bool p2 = false;
        const SceneInfo si = SceneNow(g_cut.scene, &p2);
        char st[200];
        SceneText(si, st, sizeof(st));
        if (k > 0) {
            char t[200];
            NetText(g_nets[idx[0]], t, sizeof(t));
            g_cut.net = g_nets[idx[0]].inst;
            g_cut.phase = CutRun::waiting;
            g_cut.phase_t0 = g_now;
            Log("[story] cut play row %d: the network spawned after %.1f s: %s; scene %s", g_cut.row, Secs(g_cut.t0), t, st);
        } else if (Secs(g_cut.phase_t0) > 30) {
            Log("[story] cut play row %d: no network after 30 s; scene %s", g_cut.row, st);
            CutEnd("the network did not spawn within 30 s");
        } else if (!g_cut.slow_logged && Secs(g_cut.phase_t0) > 5) {
            g_cut.slow_logged = true;
            Log("[story] cut play row %d: 5 s forced active, no network yet; scene %s", g_cut.row, st);
        }
        return;
    }
    if (g_cut.phase == CutRun::waiting) {
        if (!NetRegistered(g_cut.net)) {
            g_cut.net = 0;
            CutEnd("the network left the registry while waiting");
            return;
        }
        NetInfo w;
        if (!ReadNet(g_cut.net, &w)) {
            CutEnd("the network is unreadable");
            return;
        }
        if (w.Idle() && !w.started) {
            // not AutoStart: start it the mission's way (the gs 0x40 request first)
            g_cut.snap = ReadRequestsNow();  // round 18 (B2a / B2b)
            if (!CallNotifyStart() || !CallPtr1(A(kNetStart), g_cut.net)) {
                g_features &= ~kFCut;
                CutEnd("the start FAULTED (cutscene play off for this run)");
                return;
            }
            g_cut.notified = true;
            g_cut.phase = CutRun::playing;
            g_cut.t0 = g_now;
            g_cut.net0 = g_cut.net;
            g_cut.probe_row = g_cut.row;
            Log("[story] cut play row %d: network asked to start", g_cut.row);
            CutProbe("start");  // round 18 (B2a)
            return;
        }
        if (!g_cut.wait_logged) {
            g_cut.wait_logged = true;
            char t[200];
            NetText(w, t, sizeof(t));
            Log("[story] cut play row %d: the network runs its wait loop (AutoStart): %s", g_cut.row, t);
        }
        if (w.started && !w.Idle()) {
            char why[160] = {};
            g_cut.snap = ReadRequestsNow();  // round 18 (B2a / B2b)
            if (!FactStart(cat::Demo(g_cut.row), g_cut.net, why, sizeof(why))) {
                Log("[story] cut play row %d: no play: %s", g_cut.row, why);
                CutEnd("the network waits for its play fact (not set: no play)");
                return;
            }
            g_cut.phase = CutRun::playing;
            g_cut.net_started = true;
            g_cut.t0 = g_now;
            g_cut.net0 = g_cut.net;
            g_cut.probe_row = g_cut.row;
            CutProbe("start");  // round 18 (B2a)
            return;
        }
        if (Secs(g_cut.phase_t0) > 15) CutEnd("the network neither started nor waits (no play)");
        return;
    }
    const std::uint64_t gs = Gs();
    bool bound = false;
    game::LocalBoundToSequence(&bound);
    if (bound) g_cut.bound = true;
    const scene::LocalCutView lc = scene::GetLocalCut();
    if (lc.kind) {
        if (lc.frame < g_cut.frame_min) g_cut.frame_min = lc.frame;
        if (lc.frame > g_cut.frame_max) g_cut.frame_max = lc.frame;
    }
    if ((gs & kGsCutscene) && !g_cut.gs_seen) {
        g_cut.gs_seen = true;
        g_cut.gs_at = g_now;
        Log("[story] cut play row %d: gs 0x40 after %.1f s; bound %s", g_cut.row, Secs(g_cut.t0), bound ? "yes" : "no");
    }
    if (!scenerules::GuidZero(lc.guid)) g_cut.root_seen = true;  // round 18 (B1; B2b: every run, a dev copy too)
    if (g_cut.net) NoteCopyIds(g_cut.net);
    if (g_cut.follow) {  // round 18 (B1): the dead-copy record
        if ((g_cut.dead_test == 1 || g_cut.dead_test == 2) && Secs(g_cut.dead_test_at) >= 0.3) {
            g_cut.net = 0;
            CutEnd("ended (cut_dead_test: the network treated as gone, a stand-in for the AutoDestroy end)");
            return;
        }
    }
    if (!NetRegistered(g_cut.net)) {
        g_cut.net = 0;
        CutEnd(g_cut.fact ? (g_cut.fact_moved || g_cut.gs_seen ? "ended (the network finished and left the registry: AutoDestroy)"
                                                                 : "the network left the registry before its wait loop was seen to end")
                          : "the network left the registry");
        return;
    }
    NetInfo x;
    if (!ReadNet(g_cut.net, &x)) {
        CutEnd("the network is unreadable");
        return;
    }
    if (g_cut.fact) {
        // the play fact way: the network was started and busy all along (its wait loop); watch it leave the wait node
        if (!x.Idle()) g_cut.net_ran = true;
        const std::uint64_t cur = NetCur(g_cut.net);
        if (!g_cut.fact_moved && cur != g_cut.cur0) {
            g_cut.fact_moved = true;
            g_cut.moved_at = g_now;
            Log("[story] cut play row %d: the network left its wait node %.2f s after the play fact; gs 0x40 %s; bound %s", g_cut.row, Secs(g_cut.fact_at),
                g_cut.gs_seen ? "seen" : "not yet", bound ? "yes" : "no");
        }
        // the fact back once the network is past it (a reset network must not replay at once), 1 s after the move or gs 0x40
        if (g_cut.fact_set && ((g_cut.moved_at >= 0 && Secs(g_cut.moved_at) > 1) || (g_cut.gs_seen && Secs(g_cut.gs_at) > 1))) FactRestore("past the wait loop");
        if (!g_cut.fact_moved && !g_cut.gs_seen && Secs(g_cut.fact_at) > 20) {
            CutEnd("the wait loop did not end within 20 s of the play fact");
            return;
        }
        if (x.Idle()) {
            CutEnd("ended (the network is idle again)");
        } else if (Secs(g_cut.t0) > 240) {
            CutEnd("no end within 240 s (the watch ends; the network is the mission's own: not stopped)");
        }
        return;
    }
    if (x.started && !g_cut.net_started) {
        g_cut.net_started = true;
        Log("[story] cut play row %d: the network started after %.1f s (busy %d / 0x%llX / 0x%llX)", g_cut.row, Secs(g_cut.t0), x.busy_a,
            static_cast<unsigned long long>(x.busy_b), static_cast<unsigned long long>(x.busy_c));
    }
    if (!x.Idle() && !g_cut.net_ran) {
        g_cut.net_ran = true;
        Log("[story] cut play row %d: the network runs after %.1f s; bound %s", g_cut.row, Secs(g_cut.t0), bound ? "yes" : "no");
    }
    if (!g_cut.net_started && !g_cut.slow_logged && Secs(g_cut.t0) > 5) {
        g_cut.slow_logged = true;
        Log("[story] cut play row %d: the network has not started after 5 s (request %u, idle %s, gated %u)", g_cut.row, x.req, x.Idle() ? "yes" : "no", x.gated);
    }
    if (g_cut.net_ran && x.Idle()) {
        CutEnd("ended (the network is idle again)");
    } else if (!g_cut.net_ran && Secs(g_cut.t0) > 20) {
        WithdrawStart(g_cut.net);
        CutEnd("the network never ran within 20 s");
    } else if (Secs(g_cut.t0) > 240 && g_cut.follow) {
        CutEnd("no end within 240 s (the watch ends; the host's cutscene is not stopped here)");
    } else if (Secs(g_cut.t0) > 240) {
        if (!x.Idle()) CallPtr1(A(kNetStop), g_cut.net);
        CutEnd("no end within 240 s (network Stop)");
    }
}

// ---------------------------------------------------------------- story_movie
// Releases our ref, unless the game's GameMovie (session +0x880) still points at the resource we gave PlayMovie (+0x10 ==
// res, +0x18 != 0; PlayMovie 0x143634F70 writes both and nothing seen clears them): the resource would unload under the
// movie view. Then the ref is kept (a leak is safer), logged once, and retried at 2 Hz. true: nothing held now.
bool MovieRelease() {
    if (!g_movie_ref_held || !g_ref) return true;
    const std::uintptr_t session = Session();
    if (g_movie_res && session) {
        std::uint64_t cur = 0;
        std::uint32_t mode = 0;
        const bool read = mem::Rd(session + kGameMovie + 0x10, cur) && mem::Rd(session + kGameMovie + 0x18, mode);
        if (!read || (cur == g_movie_res && mode != 0)) {
            if (!g_movie_ref_kept)
                Log("[story] movie: GameMovie +0x10 still points at the resource (+0x18 %u%s); the reference is kept until it moves on", mode,
                    read ? "" : ", unreadable");
            g_movie_ref_kept = true;
            return false;
        }
    }
    CallRef(A(kRefRelease), &g_ref->field, nullptr);
    g_ref->box[0] = g_ref->box[1] = 0;
    if (g_movie_ref_kept) Log("[story] movie: the kept reference is released (GameMovie +0x10 moved on)");
    g_movie_ref_held = g_movie_ref_kept = false;
    g_movie_res = 0;
    return true;
}
// Registers our StreamingRef {ds/movies/movie_list, GUID} at priority 7 (a temporary proxy, as real_body's StartByPath).
bool MovieRef(const cat::MovieRow& m, char* why, std::size_t cap) {
    if (!g_ref) {
        g_ref = static_cast<RefPage*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_ref) return Put(why, cap, "out of memory"), false;
        std::memset(g_ref, 0, sizeof(*g_ref));
    }
    const std::uintptr_t sam = Player();
    const std::uintptr_t sbox = sam ? mem::Q(sam + kEntResRef) : 0;
    std::uint64_t sblk[2] = {};
    if (!sbox || !mem::Read(sbox, sblk, sizeof(sblk))) return Put(why, cap, "the player's resource reference is unreadable"), false;
    const std::uintptr_t mgr = sblk[1] & 0xFFFFFFFFFFFFFull;
    if (!mgr || mem::Q(mgr) != A(kMgrVtable)) return Put(why, cap, "the streaming manager is not there"), false;
    std::uint8_t stop = 0;
    if (mem::Rd(mgr + 0x99, stop) && stop) return Put(why, cap, "the streaming manager refuses loads now (+0x99 set)"), false;
    std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
    g_ref->proxy.hash = -1;
    std::memcpy(g_ref->proxy.guid, m.guid, 16);
    if (!CallStr(A(kStrCtor), &g_ref->proxy.str, "ds/movies/movie_list") || !g_ref->proxy.str) {
        g_features &= ~kFMovie;
        return Put(why, cap, "the String ctor faulted; movies off for this run"), false;
    }
    const int prio = 7;
    g_ref->src_box[0] = reinterpret_cast<std::uint64_t>(&g_ref->proxy);
    g_ref->src_box[1] = (static_cast<std::uint64_t>(prio) << 52) | mgr;
    g_ref->src_field = reinterpret_cast<std::uint64_t>(g_ref->src_box);
    g_ref->box[0] = g_ref->box[1] = 0;
    g_ref->field = reinterpret_cast<std::uint64_t>(g_ref->box);
    const bool ok = CallRef(A(kRefCopy), &g_ref->field, &g_ref->src_field);
    CallStr(A(kStrDtor), &g_ref->proxy.str, nullptr);  // the manager copied the String (refcounted)
    std::memset(&g_ref->proxy, 0, sizeof(g_ref->proxy));
    g_ref->src_box[0] = g_ref->src_box[1] = 0;
    if (!ok) {
        g_features &= ~kFMovie;
        return Put(why, cap, "the StreamingRef copy faulted; movies off for this run"), false;
    }
    if (!g_ref->box[0]) return Put(why, cap, "the manager did not register the reference"), false;
    g_movie_ref_held = true;
    g_movie_res = 0;
    return true;
}
bool g_movie_cfg = false;  // story_movie=1 (default 0)
bool MovieCmd(int row, char* msg, std::size_t cap) {
    if (!g_movie_cfg)
        return Put(msg, cap, "story_movie is off (ini story_movie=1): its play request hung the game (run 20261128-121454)"), false;
    if (!Has(kFMovie | kFGate, msg, cap)) return false;
    const cat::MovieRow* m = cat::Movie(row);
    if (!m) return Put(msg, cap, "movie row 0..%d", cat::kMovieCount - 1), false;
    char b[200];
    if (const char* w = Gate(sr::JumpTier::sandbox, false, b, sizeof(b))) return Say(g_movie_line, sizeof(g_movie_line), "movie refused: %s", w), Put(msg, cap, "%s", w), false;
    if (g_movie.phase != MovieRun::idle) return Put(msg, cap, "a movie (row %d) is still running", g_movie.row), false;
    if (!MovieRelease())  // our one ref box is still the game's: a new ref would overwrite it
        return Say(g_movie_line, sizeof(g_movie_line), "movie refused: the last movie's resource is still the game's (GameMovie +0x10); its reference is kept"),
               Put(msg, cap, "%s", g_movie_line), false;
    HostNote();
    g_movie = MovieRun{};
    g_movie.row = row;
    g_movie.t0 = g_now;
    g_movie.phase = MovieRun::wait_menu;
    Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d) requested%s", m->name, row, debug::MenuOpen() ? ": waits for the debug menu to close" : "");
    return Put(msg, cap, "%s", g_movie_line), true;
}
void MovieTick() {
    if (g_movie.phase == MovieRun::idle) return;
    const cat::MovieRow* m = cat::Movie(g_movie.row);
    if (!m) {
        g_movie.phase = MovieRun::idle;
        return;
    }
    if (g_movie.phase == MovieRun::wait_menu) {
        if (debug::MenuOpen()) {
            if (Secs(g_movie.t0) > 30) {
                Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): the debug menu stayed open 30 s; not played", m->name, g_movie.row);
                g_movie.phase = MovieRun::idle;
            }
            return;
        }
        char b[200], why[200] = {};
        if (const char* w = WorldGate(false, b, sizeof(b))) {
            Say(g_movie_line, sizeof(g_movie_line), "movie refused: %s", w);
            g_movie.phase = MovieRun::idle;
            return;
        }
        if (!MovieRef(*m, why, sizeof(why))) {
            Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): %s", m->name, g_movie.row, why);
            g_movie.phase = MovieRun::idle;
            return;
        }
        g_movie.phase = MovieRun::loading;
        g_movie.loaded_at = g_now;
        return;
    }
    if (g_movie.phase == MovieRun::loading) {
        std::uint64_t blk[2] = {};
        mem::Read(reinterpret_cast<std::uintptr_t>(g_ref->box), blk, sizeof(blk));
        const bool loaded = blk[0] && static_cast<std::int8_t>(static_cast<std::uint8_t>(blk[1] >> 52)) < 0;
        const std::uintptr_t res = loaded ? mem::Q(blk[0] + 0x20) : 0;
        if (!res) {
            if (Secs(g_movie.loaded_at) > 10) {
                Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): resource not loaded after 10 s (box flags 0x%016llX)", m->name, g_movie.row,
                    static_cast<unsigned long long>(blk[1]));
                MovieRelease();
                g_movie.phase = MovieRun::idle;
            }
            return;
        }
        const char* rn = mem::RttiName(mem::RttiOf(res));
        if (!rn || std::strcmp(rn, "MovieResource") != 0) {
            Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): the loaded object is a %s, not a MovieResource", m->name, g_movie.row, rn ? rn : "?");
            MovieRelease();
            g_movie.phase = MovieRun::idle;
            return;
        }
        const std::uintptr_t session = Session();
        if (session) g_movie_res = res;  // from here a release checks GameMovie +0x10 first
        if (!session || !CallPlayMovie(session + kGameMovie, res)) {
            if (session) g_features &= ~kFMovie;
            Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): PlayMovie %s", m->name, g_movie.row, session ? "FAULTED; movies off for this run" : "refused: no session");
            MovieRelease();
            g_movie.phase = MovieRun::idle;
            return;
        }
        Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): resource after %.1f s; play requested", m->name, g_movie.row, Secs(g_movie.loaded_at));
        g_movie.phase = MovieRun::playing;
        g_movie.played_at = g_now;
        return;
    }
    // playing: the movie view raises gs 0x40000; the ref is held until it falls (or 15 s without it, 600 s at most)
    const bool on = (Gs() & kGsMovie) != 0;
    if (on && !g_movie.gs_seen) {
        g_movie.gs_seen = true;
        g_movie.gs_at = g_now;
        Log("[story] movie %s (row %d): view open yes; gs 0x40000 yes after %.1f s", m->name, g_movie.row, Secs(g_movie.played_at));
    }
    const double t = Secs(g_movie.played_at);
    if ((g_movie.gs_seen && !on) || (!g_movie.gs_seen && t > 15) || t > 600) {
        const bool released = MovieRelease();
        Say(g_movie_line, sizeof(g_movie_line), "movie %s (row %d): view open %s; gs 0x40000 %s; closed after %.1f s; reference %s", m->name, g_movie.row,
            g_movie.gs_seen ? "yes" : "no", g_movie.gs_seen ? "yes" : "no", t, released ? "released" : "kept (the game still points at it)");
        g_movie.phase = MovieRun::idle;
    }
}

// The world gate went off at run time (the busy predicate faulted): every run stops here, once, and leaves nothing behind:
// our forced activation cleared, the movie reference released (or kept while the game points at it). An area change the
// game took runs on (its arrival transform with it).
void AbandonRuns() {
    const bool movie = g_movie.phase != MovieRun::idle;
    if (!g_save.on && !g_area.on && g_order.kind == OrderRun::none && !g_cut.on && !movie && !g_force.follow) return;
    if (g_cut.on && g_cut.notified) CallPtr1(A(kNotifyEndSeq), 0);  // our gs 0x40 request must not outlive the run
    if (g_cut.on) FactRestore("the world gate is off");
    if (g_cut.on && g_cut.net && !g_cut.fact && NetRegistered(g_cut.net)) {  // a play fact run's network is the mission's own
        NetInfo x;
        if (ReadNet(g_cut.net, &x) && !x.Idle()) CallPtr1(A(kNetStop), g_cut.net);
        else WithdrawStart(g_cut.net);
    }
    if (g_area.on && g_area.placed && ReadMgr().arrival) CallArrivalClear(AreaMgr());
    if (g_cut.on || g_force.follow) ForceRelease("the world gate is off");
    if (g_cut.on && g_cut.forced_set && g_cut.scene) {
        bool present = false;
        SceneNow(g_cut.scene, &present);
        if (present) CallForced(g_cut.scene, g_cut.forced_was);
    }
    const bool released = MovieRelease();
    Log("[story] the world gate is off: running jobs dropped (save %s, area %s, order %s, cut %s, movie %s; movie reference %s)", g_save.on ? "yes" : "no",
        g_area.on ? "yes" : "no", g_order.kind != OrderRun::none ? "yes" : "no", g_cut.on ? "yes" : "no", movie ? "yes" : "no",
        released ? "none held" : "kept");
    g_save = SaveRun{};
    g_area = AreaRun{};
    g_order = OrderRun{};
    g_cut = CutRun{};
    g_movie = MovieRun{};
}

// ---------------------------------------------------------------- the view
void StandTick() {
    char b[200];
    const std::uintptr_t player = Player();
    const bool free = (g_features & kFGate) && !WorldGate(false, b, sizeof(b));
    if (!free || player != g_stand_player) g_stand_since = 0;
    if (free && g_stand_since == 0) g_stand_since = g_now;
    g_stand_player = player;
}
void FillView() {
    View v;
    v.checked = g_checked;
    v.features = g_features;
    const bool gate = (g_features & kFGate) != 0;
    v.save_ok = gate && (g_features & kFSave);
    v.area_ok = gate && (g_features & kFArea);
    v.order_ok = (g_features & kFOrder) != 0;
    v.order_lab_ok = gate && (g_features & kFOrderLab);
    v.episode_ok = gate && (g_features & kFEpisode);
    v.census_ok = (g_features & kFCensus) != 0;
    v.cut_ok = gate && (g_features & kFCut);
    v.movie_ok = gate && (g_features & kFMovie);
    Put(v.off, sizeof(v.off), "%s", g_off);
    const bool lab_ok = automation::Enabled() || g_lab_cfg;
    const devrules::Verdict s = sr::DecideJump(g_session, sr::JumpTier::sandbox, lab_ok);
    const devrules::Verdict l = sr::DecideJump(g_session, sr::JumpTier::lab, lab_ok);
    v.sandbox = s.ok();
    Put(v.sandbox_why, sizeof(v.sandbox_why), "%s", s.ok() ? "" : s.why);
    v.lab = l.ok();
    Put(v.lab_why, sizeof(v.lab_why), "%s", l.ok() ? "" : l.why);
    char b[200];
    const char* w = gate ? WorldGate(false, b, sizeof(b)) : "off (game build differs)";
    Put(v.gate, sizeof(v.gate), "%s", w ? w : "");
    v.area = CurrentArea();
    v.origin_held = g_origin.held;
    v.origin_area = g_origin.area;
    Put(v.save_line, sizeof(v.save_line), "%s", g_save_line);
    Put(v.area_line, sizeof(v.area_line), "%s", g_area_line);
    Put(v.order_line, sizeof(v.order_line), "%s", g_order_line);
    Put(v.episode_line, sizeof(v.episode_line), "%s", g_episode_line);
    Put(v.cut_line, sizeof(v.cut_line), "%s", g_cut_line);
    Put(v.movie_line, sizeof(v.movie_line), "%s", g_movie_line);
    v.census_scenes = g_census_scenes;
    v.demo_loaded = g_demo_loaded;
    v.cut_running = g_cut.on;
    v.cut_restore = g_cut_restore;
    AcquireSRWLockExclusive(&g_view_lock);
    v.serial = g_view.serial + 1;
    g_view = v;
    ReleaseSRWLockExclusive(&g_view_lock);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_lab_cfg = cfg.story_lab;
    g_dev_dead_on = cfg.cut_dead_escape;  // round 18 (B2b): the dev story_cut copy's drop rides cut_dead_escape
    g_movie_cfg = cfg.story_movie;
    // Review fix: story_lock.cpp hooks the order start 0x1433B80A0 and success 0x1433B82D0 next (story_guest_lock=1 on a
    // host_save=1 guest; dllmain installs it right after this). Their prologues are checked here first, before its JMPs are
    // in them: the first-use check would see the hooks and turn story_order / the lab tier off.
    if (cfg.story_guest_lock && cfg.role == Role::guest && cfg.host_save) Check();
}

void Tick(double now_ms, const devrules::Session& session) noexcept {
    g_now = now_ms;
    g_tick_ms = now_ms;
    g_session = session;
    const bool busy = g_save.on || g_area.on || g_order.kind != OrderRun::none || g_cut.on || g_movie.phase != MovieRun::idle || g_scene_watch.on || g_fact_watch.on || g_dev_dead.pending;
    if (!busy && !debug::MenuOpen() && now_ms < g_next_view) return;  // idle and the page closed: nothing to do (no reads)
    Check();
    // a load that is not ours (story_load, a death, a retry): the Return's origin and the cut pose belong to the old world
    if (!g_area.on && (g_origin.held || g_cut_pose.held) && !Player()) {
        g_origin = Origin{};
        g_cut_pose = SamPose{};
        g_cut_restore = g_cut_went = false;
    }
    if (g_movie_ref_held && g_movie.phase == MovieRun::idle && now_ms >= g_next_view) MovieRelease();  // a kept ref, at 2 Hz
    if (!(g_features & kFGate)) {
        AbandonRuns();
        g_scene_watch.on = false;
        if (now_ms >= g_next_view) g_next_view = now_ms + 500, FillView();
        return;
    }
    StandTick();
    SaveTick();
    AreaTick();
    OrderTick();
    CutTick();
    DevDeadTick();  // round 18 (B2b): a dev story_cut copy that died
    FactWatchTick();
    MovieTick();
    SceneWatchTick();
    if (now_ms >= g_next_view) {
        g_next_view = now_ms + 500;
        FillView();
    }
    // a census after every world change keeps the page's [loaded] tags true (read only, cheap): on a load the tags clear
    if (!Player()) g_census_scenes = -1, g_demo_loaded = 0;
}

bool Command(Op op, const double (&v)[3], char* msg, std::size_t cap) noexcept {
    if (!g_session.enabled) return Put(msg, cap, "%s", devrules::kOffReason), false;
    Check();
    const int a = static_cast<int>(v[0]), b = static_cast<int>(v[1]);
    bool ok = false;
    switch (op) {
        case Op::save: ok = SaveCmd(a, msg, cap); break;
        case Op::area: ok = AreaCmd(a, msg, cap, b); break;
        case Op::scene: ok = SceneCmd(a, v[1], msg, cap); break;
        case Op::order: ok = OrderCmd(a, b, msg, cap); break;
        case Op::order_id: ok = OrderIdCmd(a, v[1], msg, cap); break;
        case Op::episode: ok = EpisodeCmd(a, msg, cap); break;
        case Op::cut:
            if (a == 1) g_cut_as_mission = static_cast<int>(v[2]) == 1;
            if (a == 1) g_cut_as_her = static_cast<int>(v[2]) == 2;
            if (a == 7) g_force_even = static_cast<int>(v[2]) == 1;
            ok = CutCmd(a, b, msg, cap);
            break;
        case Op::fact: ok = FactCmd(a, b, v[2], msg, cap); break;
        case Op::movie: ok = MovieCmd(a, msg, cap); break;
    }
    FillView();
    return ok;
}

bool FollowArea(int area, char* msg, std::size_t cap) noexcept {
    Check();
    g_follow_sam = false;
    if (g_area.on) return Put(msg, cap, "an area change is still running"), false;
    const Origin keep = g_origin;
    if (area >= 0) g_origin = Origin{};  // each follow records its own pose before (the way back, -1)
    g_follow_cmd = true;
    const bool ok = AreaCmd(area, msg, cap);
    g_follow_cmd = false;
    if (!ok && area >= 0 && !g_origin.held) g_origin = keep;  // refused (AreaCmd keeps a pose only once the game took it): the old way back stays
    return ok;
}
bool FollowAreaAt(int area, const double pos[3], float yaw, char* msg, std::size_t cap) noexcept {
    g_follow_sam = false;
    if (area < 0) return Put(msg, cap, "no area"), false;
    if (!pos) return FollowArea(area, msg, cap);
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(pos[i]) || std::fabs(pos[i]) > 1.0e6) return Put(msg, cap, "the given position is not sane"), false;
    if (!std::isfinite(yaw)) yaw = 0.0f;
    const double p[3] = {pos[0], pos[1], pos[2]};
    FollowPoseReq req;
    scenerules::FollowTransform(p, yaw, req.pos, req.rot);
    req.on = true;
    g_follow_pose = req;
    const bool ok = FollowArea(area, msg, cap);
    g_follow_pose = FollowPoseReq{};
    return ok;
}
void FollowTick(double now_ms) noexcept {
    static double s_ran_ms = -1;  // scene_sync's section follow and the cut follow may both call it in one frame
    const bool cut = g_cut.on && g_cut.follow;
    if (g_tick_ms == now_ms || s_ran_ms == now_ms || (!g_area.on && !g_land.on && !cut)) return;  // the dev tools' Tick ran it, or nothing runs
    s_ran_ms = now_ms;
    g_now = now_ms;
    if (!(g_features & kFGate)) {
        if (cut) AbandonRuns();
        return;
    }
    StandTick();
    AreaTick();
    if (cut) CutTick();  // round 33 S3: the guest's copy of the host's cutscene (its play fact back, its end)
}
bool FollowBusy() noexcept { return g_area.on; }
bool FollowAreaForced(int area, const double pos[3], float yaw, char* msg, std::size_t cap) noexcept {
    g_follow_force = true;
    const bool ok = pos ? FollowAreaAt(area, pos, yaw, msg, cap) : FollowArea(area, msg, cap);
    g_follow_force = false;
    return ok;
}
bool FollowAreaAtPose(int area, const double pos[3], const float rot[9], const char* label, bool forced, char* msg,
                      std::size_t cap) noexcept {
    g_follow_sam = false;
    if (area < 0 || !pos || !rot) return Put(msg, cap, "no area or no pose"), false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(pos[i]) || std::fabs(pos[i]) > 1.0e6) return Put(msg, cap, "the given position is not sane"), false;
    FollowPoseReq req;
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(rot[i]) || std::fabs(rot[i]) > 1.01f) return Put(msg, cap, "the given rotation is not sane"), false;
        req.rot[i] = rot[i];
    }
    std::memcpy(req.pos, pos, sizeof(req.pos));
    req.label = label && label[0] ? label : "the given pose";
    req.on = true;
    g_follow_pose = req;
    g_follow_force = forced;
    const bool ok = FollowArea(area, msg, cap);
    g_follow_force = false;
    g_follow_pose = FollowPoseReq{};
    return ok;
}

void CheckNow() noexcept { Check(); }
void HostWatchPlayFacts(double now_ms) noexcept { WatchPlayFacts(now_ms); }
void GuestWatchPlayFacts(double now_ms, bool publish) noexcept {
    const double next = g_fw_next;
    WatchPlayFacts(now_ms);
    if (!publish) return ClearArmed();
    if (g_fw_next == next) return;  // no pass this tick: the table stands
    if (g_fw_pass_ok) PublishArmed();
    else ClearArmed();  // a load, the registry unreadable: no stale pointer stays armed
}
bool PlayFactArmed(std::uintptr_t fact) noexcept {
    if (!fact) return false;
    for (const auto& a : g_armed)
        if (a.load(std::memory_order_acquire) == fact) return true;
    return false;
}
bool ArmedFactOf(std::uintptr_t fact, std::uintptr_t* inst, int* row) noexcept {
    // issue #2 stage 2: one fact may be watched under more than one row (one entry per instance and row): the armable row's entry
    int any = -1;
    for (int i = 0; fact && i < g_fw_n; ++i) {
        if (g_fw[i].fact != fact) continue;
        if (any < 0) any = i;
        if (cat::DemoArmable(g_fw[i].row, cutfollow::CutRows(), cutfollow::ArmScript(), cutfollow::ArmBeats())) {
            any = i;
            break;
        }
    }
    if (any < 0) return false;
    if (inst) *inst = g_fw[any].inst;
    if (row) *row = g_fw[any].row;
    return true;
}
void DisarmFact(std::uintptr_t fact) noexcept {
    for (auto& a : g_armed) {
        std::uintptr_t want = fact;
        if (fact) a.compare_exchange_strong(want, 0, std::memory_order_acq_rel);
    }
}
bool ModSetting() noexcept { return t_mod_set; }
bool PlayFactStepOk() noexcept {
    Check();
    return (g_features & (kFCut | kFCutFact)) == (kFCut | kFCutFact);
}
bool NetInRegistry(std::uintptr_t inst) noexcept { return NetRegistered(inst); }

// ---------------------------------------------------------------- issue #2 r5 stage 4: the fact mirror's game calls
std::uintptr_t MirrorSetting() noexcept { return t_mirror_fact; }
bool MirrorCallsOk(bool ints) noexcept {
    Check();
    const unsigned need = kFCond | kFCensus | kFCutFact | (ints ? kFIntFact : 0u);
    return (g_features & need) == need;
}
const char* MirrorWorldGate() noexcept {
    Check();
    static char b[200];
    return WorldGate(true, b, sizeof(b), true);
}
int MirrorGet(int idx, std::int32_t* v) noexcept {
    const cat::MFactRow* m = cat::MFact(idx);
    if (!m || !v) return 0;
    if (!MirrorCallsOk(m->kind == cat::kMFactInt)) return -2;
    const std::uintptr_t f = cm::ListedFact(idx);  // re-validated (vtable + GUID) right before the get (critic C2)
    if (!f) return 0;
    return FactValue(f, m->guid, m->kind, v);
}
int MirrorSet(int idx, std::int32_t v) noexcept {
    const cat::MFactRow* m = cat::MFact(idx);
    if (!m) return 0;
    const bool is_int = m->kind == cat::kMFactInt;
    if (!MirrorCallsOk(is_int)) return -2;
    if (!is_int && v != 0 && v != 1) return 0;
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    const std::uintptr_t f = cm::ListedFact(idx);  // re-validated right before the set: a stale pointer never reaches the setter
    if (!db || !f) return 0;
    const bool ok = is_int ? CallIntSetMirror(db, f, v) : CallBoolSetMirror(db, f, static_cast<std::uint8_t>(v));
    if (!ok) {
        FactDbFaulted(is_int ? "the fact mirror's int set" : "the fact mirror's bool set");
        return -1;
    }
    return 1;
}
int RowNetState(int row) noexcept {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d || cat::GuidZero(d->net)) return 0;
    static NetInfo nets[1024];  // its own array: g_nets belongs to the jump runs
    const int nn = ReadNets(nets, 1024);
    if (nn < 0) return -1;
    int st = 0;
    for (int i = 0; i < nn; ++i) {
        const NetInfo& x = nets[i];
        if (!x.res || std::memcmp(x.guid, d->net, 16) != 0 || x.Idle()) continue;
        // an AutoStart network started and busy waits in its loop (its play fact not set) unless this game plays a cutscene
        bool bound = false;
        game::LocalBoundToSequence(&bound);
        const bool waiting = x.started && x.autos && !bound && !roomoutfit::CutsceneState(Gs());
        st = waiting ? (st > 1 ? st : 1) : 2;
    }
    return st;
}

// GitHub issue #2 stage 1 (log only): the demo row's Scene, read in ONE guarded structural read of [+0x20, +0x338) after the
// two byte checks above (kFSceneFields; the scene array through the census' checked lookup), and the row's play fact and
// AlreadyPlaying fact values through the FactDatabase bool get (kFCut | kFCutFact, the same reads as the play fact watch).
// Nothing is written. Only those two facts are resolvable here: the Scene's other condition facts are not in the catalogue.
void LogSceneFields(int row, const char* who) noexcept {
    const cat::DemoRow* d = cat::Demo(row);
    if (!d || cat::GuidZero(d->guid)) return;
    if (!who) who = "cut";
    Check();
    if ((g_features & (kFSceneFields | kFCensus)) != (kFSceneFields | kFCensus)) {
        Log("[scene] %s scene fields of %s (row %d): not read (a byte check failed: %s)", who, d->name, row, g_off[0] ? g_off : "story jump");
        return;
    }
    // its own arrays: g_scenes / g_nets belong to the jump runs (a run may hold indices into them between ticks)
    static SceneInfo scenes[4096];
    static NetInfo nets[1024];
    std::uintptr_t sc = 0;
    const int ns = ReadScenes(scenes, 4096);
    // issue #2 r5 stage 1 (critic C3): one GUID may name several array entries; the distinct Scene objects are logged below
    std::uintptr_t copies[4] = {};
    int entries = 0, distinct = 0;
    for (int i = 0; i < ns; ++i) {
        if (std::memcmp(scenes[i].guid, d->guid, 16) != 0) continue;
        ++entries;
        if (!sc) sc = scenes[i].scene;
        bool dup = false;
        for (int j = 0; j < distinct && j < 4 && !dup; ++j) dup = copies[j] == scenes[i].scene;
        if (!dup) {
            if (distinct < 4) copies[distinct] = scenes[i].scene;
            ++distinct;
        }
    }
    if (!sc) {
        Log("[scene] %s scene fields of %s (row %d): its Scene is not in this world's scene array", who, d->name, row);
        return;
    }
    constexpr std::uintptr_t kFrom = 0x20, kTo = 0x338;
    static std::uint8_t raw[kTo - kFrom];
    if (!mem::Read(sc + kFrom, raw, sizeof(raw))) {
        Log("[scene] %s scene fields of %s (row %d): the Scene 0x%llX did not read", who, d->name, row, static_cast<unsigned long long>(sc));
        return;
    }
    double pos[3];
    float radius = 0;
    std::uint64_t cond = 0;
    std::memcpy(pos, raw + (kScenePos - kFrom), sizeof(pos));
    std::memcpy(&radius, raw + (kSceneRadius - kFrom), sizeof(radius));
    std::memcpy(&cond, raw + (0x258 - kFrom), sizeof(cond));
    const unsigned cached = raw[0x260 - kFrom], activated = raw[kSceneActivated - kFrom], content = raw[kSceneContent - kFrom],
                   forced = raw[kSceneForcedFlag - kFrom];
    const char* cw = content == 1 ? "spawned" : content == 0 ? "spawning" : content == 2 ? "destroying" : content == 3 ? "idle" : "?";
    char facts[160] = "the play facts are not read (a byte check failed)";
    if ((g_features & (kFCut | kFCutFact)) == (kFCut | kFCutFact)) {
        const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
        const int nn = cat::GuidZero(d->net) ? 0 : ReadNets(nets, 1024);
        int k = 0;
        std::uintptr_t play = 0, already = 0;
        for (int i = 0; i < nn; ++i) {
            if (!nets[i].res || std::memcmp(nets[i].guid, d->net, 16) != 0) continue;  // NetsOfRow's test
            ++k;
            if (!play && !cat::GuidZero(d->play)) play = PlayFactOf(nets[i].inst, d->play);
            if (!already && !cat::GuidZero(d->already)) already = PlayFactOf(nets[i].inst, d->already);
        }
        const int pv = db && play ? CallBoolGet(db, play) : -2;
        const int av = db && already ? CallBoolGet(db, already) : -2;
        auto word = [](int v) { return v == -2 ? "not in its network" : v < 0 ? "FAULTED" : v ? "1" : "0"; };
        std::snprintf(facts, sizeof(facts), "play fact %s %s, AlreadyPlaying %s (%d network instance%s)", d->play_name, word(pv), word(av), k, k == 1 ? "" : "s");
    }
    double sam[3] = {};
    const bool have = ReadPos(Player(), sam);
    Log("[scene] %s scene fields of %s (row %d): origin %.1f %.1f %.1f (%s%.0f m from Sam), radius %.0f m, condition %s (+0x258), its result %u (+0x260), "
        "activated %u (+0x29C), content %u (%s, +0x2E8), forced %u (+0x330); %s; %d Scene entr%s, %d distinct",
        who, d->name, row, pos[0], pos[1], pos[2], have ? "" : "? ", have ? Dist(sam, pos) : 0.0, radius, cond ? "set" : "none", cached, activated, content, cw,
        forced, facts, entries, entries == 1 ? "y" : "ies", distinct);
    // issue #2 r5 stage 1: the widened fields of each distinct Scene (one guarded read of [+0x20, +0x3A0) each) and its ancestor
    // chain (each parent read only once it is a member of the array), behind the condition walk's byte checks
    if (!(g_features & kFCond)) return;
    for (int c = 0; c < distinct && c < 4; ++c) {
        cm::SceneFields f;
        if (!cm::ReadFields(copies[c], &f)) continue;
        cm::ForceAncestor chain[cm::kForceChainMax];
        bool complete = false;
        const int nch = cm::ReadChain(f, chain, cm::kForceChainMax, &complete);
        char t[700], pt[600] = {};
        FieldsText(f, nch == 0 || (chain[0].in_array && chain[0].f.activated), t, sizeof(t));
        std::size_t p = 0;
        for (int i = 0; i < nch && i < 4; ++i) {
            char gt[40];
            scenerules::GuidText(chain[i].f.guid, gt, sizeof(gt));
            const int k = chain[i].in_array
                              ? std::snprintf(pt + p, sizeof(pt) - p, "%s%s%s act %u started %u enabled %u forced %u caches %u %u %u%s", p ? " < " : "", gt,
                                              chain[i].room ? " (private room)" : "", chain[i].f.activated, chain[i].f.started, chain[i].f.enabled, chain[i].f.forced,
                                              chain[i].f.c260, chain[i].f.c270, chain[i].f.c271, chain[i].f.unload || chain[i].f.deact ? " (ForceUnload / Deactivate)" : "")
                              : std::snprintf(pt + p, sizeof(pt) - p, "%s0x%llX (not in the array)", p ? " < " : "", static_cast<unsigned long long>(chain[i].f.scene));
            if (k <= 0 || static_cast<std::size_t>(k) >= sizeof(pt) - p) break;
            p += static_cast<std::size_t>(k);
        }
        Log("[scene] %s scene chain of %s (row %d) copy %d/%d: Scene 0x%llX: %s; parents%s: %s", who, d->name, row, c + 1, distinct,
            static_cast<unsigned long long>(f.scene), t, complete ? "" : " (incomplete)", nch ? pt : "none");
    }
}
std::uintptr_t GlobalFactCtx() noexcept { return A(kGlobalCtx); }

int PressLoadingAccept() noexcept {
    Check();
    if (!(g_features & kFAccept)) return -1;
    const std::uint64_t gs = Gs();
    if ((gs & (kGsAreaChange | kGsLoading)) || !(gs & kGsWaitCloseLs)) return 0;
    const std::uintptr_t ui = mem::Q(A(kUiRootGlobal));
    const std::uintptr_t ls = ui ? mem::Q(ui + kUiLoadingScreen) : 0;
    std::uint8_t shown = 0;
    std::uint32_t load_pending = 1;
    if (!ls || !mem::Rd(ls + 0x18, shown) || !shown || !Session() || !mem::Rd(Session() + kSessionLoadPending, load_pending) || load_pending != 0) return 0;
    const int lb = CallLoadBusy(ls);
    if (lb != 0) {
        if (lb < 0) g_features &= ~kFAccept;
        return lb < 0 ? -1 : 0;
    }
    if (!CallAccept()) {
        g_features &= ~kFAccept;
        return -1;
    }
    return 1;
}

bool FollowRefusedOnSam() noexcept { return g_follow_sam; }

namespace {
// The registry's instances of network `net` (g_nets filled with `nn`): an idle one never started (pick), one running its
// wait loop (started, busy, AutoStart: waiting), any other (busy, or it has played).
struct NetsOfGuid {
    int k = 0, pick = -1, waiting = -1, other = -1;
};
NetsOfGuid FindNetsOfGuid(const std::uint8_t (&net)[16], int nn) {
    NetsOfGuid o;
    for (int i = 0; i < nn; ++i) {
        if (!g_nets[i].res || std::memcmp(g_nets[i].guid, net, 16) != 0) continue;
        ++o.k;
        if (g_nets[i].Idle() && !g_nets[i].started) {
            if (o.pick < 0) o.pick = i;
        } else if (g_nets[i].started && !g_nets[i].Idle() && g_nets[i].autos) {
            if (o.waiting < 0) o.waiting = i;
        } else if (o.other < 0) {
            o.other = i;
        }
    }
    return o;
}
}  // namespace

CutHere FollowCutsceneHere(const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], char* msg, std::size_t cap) noexcept {
    const int nn = ReadNets(g_nets, 1024);
    if (nn < 0) return Put(msg, cap, "the sequence network registry is unreadable"), CutHere::unknown;
    char gt[40];
    scenerules::GuidText(net, gt, sizeof(gt));
    const NetsOfGuid ng = FindNetsOfGuid(net, nn);
    if (ng.k == 0) return Put(msg, cap, "network %s is not in this game's registry (%d networks)", gt, nn), CutHere::absent;
    const bool fact = !scenerules::GuidZero(play);
    if ((ng.waiting >= 0 && fact) || ng.pick >= 0) return Put(msg, cap, "network %s is here and startable", gt), CutHere::present;
    char t[200];
    NetText(g_nets[ng.waiting >= 0 ? ng.waiting : ng.other], t, sizeof(t));
    if (ng.waiting >= 0) return Put(msg, cap, "network %s runs its wait loop here and the host sent no play fact (it started an idle one): %s", gt, t), CutHere::never;
    return Put(msg, cap, "network %s already runs here (busy, or it has already played): %s", gt, t), CutHere::never;
}

namespace {
// GitHub issue #2 r5 stage 2 (read only): the activation of demo row `row`'s Scene copies in this world. +0x29C is read in the
// stage 1 structural read of each copy (cutmirror::ReadFields; ReadProcessMemory, cannot fault), only with the scene fields'
// byte checks (kFSceneFields: UpdateActivation's +0x260 / +0x29C step 0x14241C7E7) and the census' checked scene array lookup
// (kFCensus); the ancestor's name also needs the condition walk's checks (kFCond: +0x1E0 parent, each ancestor a member of the
// array before it is read). Any check off: unknown (-1), and the follow keeps the mission rule.
SceneActivity ActivityOfRow(int row, int rows) noexcept {
    SceneActivity a;
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return Put(a.why, sizeof(a.why), "not a catalogued row"), a;
    const std::uint8_t* sg = cat::DemoSceneAt(*d, rows);
    if (cat::GuidZero(sg)) return Put(a.why, sizeof(a.why), "no Scene GUID"), a;
    Check();
    if ((g_features & (kFSceneFields | kFCensus)) != (kFSceneFields | kFCensus)) return Put(a.why, sizeof(a.why), "not read (a byte check failed)"), a;
    std::uint8_t g[16];
    std::memcpy(g, sg, 16);
    std::uintptr_t copies[8] = {};
    const int n = cutmirror::ScenesOfGuid(g, copies, 8);
    a.copies = n;
    if (n <= 0) return Put(a.why, sizeof(a.why), "its Scene is not in the scene array"), a;
    int read = 0, on = -1;
    cutmirror::SceneFields first;
    for (int i = 0; i < n; ++i) {
        cutmirror::SceneFields f;
        if (!cutmirror::ReadFields(copies[i], &f)) continue;
        a.streams |= static_cast<std::uint32_t>(f.stream & 0xF) << (4 * (i & 7));  // issue #2 r5 stage 5: +0x220 of each copy
        if (read++ == 0) first = f;
        if (f.activated && on < 0) {
            on = i;
            for (int k = 0; k < 3; ++k) a.pos[k] = f.pos[k];
            a.radius = f.radius;
        }
    }
    if (!read) return Put(a.why, sizeof(a.why), "its Scene did not read"), a;
    if (on >= 0) return a.active = 1, a;
    a.active = 0;
    for (int k = 0; k < 3; ++k) a.pos[k] = first.pos[k];
    a.radius = first.radius;
    if (!(g_features & kFCond)) return a;
    cutmirror::ForceAncestor chain[cutmirror::kForceChainMax];
    bool complete = false;
    const int nch = cutmirror::ReadChain(first, chain, cutmirror::kForceChainMax, &complete);
    for (int i = 0; i < nch; ++i) {
        if (!chain[i].in_array) break;
        if (chain[i].f.activated) continue;
        if (chain[i].room) {
            Put(a.parent, sizeof(a.parent), "the private room's instances");
        } else if (const cat::DemoRow* pd = cat::Demo(cat::FindDemo(chain[i].f.guid))) {
            Put(a.parent, sizeof(a.parent), "%s", pd->name);
        } else {
            scenerules::GuidText(chain[i].f.guid, a.parent, sizeof(a.parent));
        }
        break;
    }
    return a;
}
}  // namespace

SceneActivity RowSceneActivity(int row, int rows) noexcept { return ActivityOfRow(row, rows); }

bool FollowCutsceneScene(const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], double (&pos)[3], double* radius, char* msg, std::size_t cap,
                         SceneActivity* act) noexcept {
    const int row = cat::FindDemoNet(net, play, cutfollow::CutRows());
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return Put(msg, cap, "no demo scene of the catalogue has this network"), false;
    SceneInfo si;
    if (!SceneOfRow(row, &si, cutfollow::CutRows()))
        return Put(msg, cap, "%s (row %d) is not in this world's scene array (its mission's area is %d)", d->name, row, d->area), false;
    for (int i = 0; i < 3; ++i) pos[i] = si.pos[i];
    if (radius) *radius = si.radius;
    if (act) {
        *act = ActivityOfRow(row, cutfollow::CutRows());
        if (act->active >= 0) {  // the copy chosen (an activated one first): its origin and radius
            for (int i = 0; i < 3; ++i) pos[i] = act->pos[i];
            if (radius) *radius = act->radius;
        }
        char at[200];
        if (act->active < 0) Put(at, sizeof(at), "activation unknown: %s", act->why);
        else if (act->active == 1) Put(at, sizeof(at), "activated 1 (%d cop%s)", act->copies, act->copies == 1 ? "y" : "ies");
        else Put(at, sizeof(at), "activated 0 (%d cop%s)%s%s%s", act->copies, act->copies == 1 ? "y" : "ies", act->parent[0] ? ", parent " : "", act->parent,
                 act->parent[0] ? " inactive" : "");
        return Put(msg, cap, "%s (row %d), origin %.1f %.1f, radius %.0f m, %s", d->name, row, pos[0], pos[1], radius ? *radius : si.radius, at), true;
    }
    return Put(msg, cap, "%s (row %d), origin %.1f %.1f, radius %.0f m", d->name, row, si.pos[0], si.pos[1], si.radius), true;
}

namespace {
bool CallHeld(const HeldSet& h) noexcept {
    __try {
        h.call(h.db, h.ctx, h.fact, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

bool MakeHeldSet(const HeldSet& h, int* before, int* after, bool* global_too) noexcept {
    *before = CallBoolGet(h.db, h.fact);
    *global_too = false;
    if (!CallHeld(h)) return false;
    *after = CallBoolGet(h.db, h.fact);
    // the replay passes the static Global GUID, so this should read back 1; if it does not, the mod's own Global set (story_cut's
    // and the cut follow's proven one) makes it
    if (*after == 0) {
        *global_too = true;
        if (!CallBoolSet(h.db, h.fact, 1)) return false;
        *after = CallBoolGet(h.db, h.fact);
    }
    return true;
}

CutStart FollowCutscene(double now_ms, const std::uint8_t (&net)[16], const std::uint8_t (&play)[16], char* how, std::size_t how_cap, char* msg,
                        std::size_t cap, const HeldSet* held, CutWaitWhy* ww) noexcept {
    g_now = now_ms;
    if (ww) *ww = CutWaitWhy::none;
    Put(how, how_cap, "%s", "-");
    // round 35 puppet phase 2 (design-final 4.2): a boss-fight mission's cutscene (615 / 20615 / 20610) is never followed (cut_follow
    // holds it first; this is the second guard): no fact set, no network started. Issue #2 stage 2: the row's boss column.
    const int row = cat::FindDemoNet(net, play, cutfollow::CutRows());
    if (const cat::DemoRow* d = cat::Demo(row)) {
        if (cat::DemoBoss(*d)) {
            char t[200];
            scenerules::BossFightCutText(d->name, d->mission, t, sizeof(t));
            Log("[story] cut follow refused: %s", t);
            return Put(msg, cap, "refused: %s", t), CutStart::refused;
        }
    }
    Check();
    if (!Has(kFCut | kFGate, msg, cap)) return CutStart::refused;
    if (g_cut.on) {
        if (g_cut.follow && ww) *ww = CutWaitWhy::watch_busy;  // round 19 (B2): wait point (c)
        return g_cut.follow ? (Put(msg, cap, "the last followed cutscene is still being watched"), CutStart::wait)
                            : (Put(msg, cap, "a story_cut play (row %d) is being watched here", g_cut.row), CutStart::refused);
    }
    char b[200];
    // sam_ok: the cutscene binds Sam itself (as the mission's start does); a ride or a menu here is the game's own business.
    // Issue #2: a held set is her own mission's trigger: her in-game cutscene before it may still run (cut_ok)
    if (const char* w = WorldGate(held != nullptr, b, sizeof(b), true)) {
        if (ww) *ww = std::strcmp(w, kWhyCutPlaying) == 0 ? CutWaitWhy::cut_playing : CutWaitWhy::other;  // round 19 (B2): wait point (b)
        return Put(msg, cap, "%s", w), CutStart::wait;
    }
    const int nn = ReadNets(g_nets, 1024);
    if (nn < 0) return Put(msg, cap, "the sequence network registry is unreadable"), CutStart::wait;
    char gt[40], pt[40];
    scenerules::GuidText(net, gt, sizeof(gt));
    scenerules::GuidText(play, pt, sizeof(pt));
    const NetsOfGuid ng = FindNetsOfGuid(net, nn);
    const int k = ng.k, pick = ng.pick, waiting = ng.waiting, other = ng.other;
    if (k == 0) return Put(msg, cap, "network %s is not in this game's registry (%d networks): its scene is not streamed in here", gt, nn), CutStart::wait;
    const bool fact = !scenerules::GuidZero(play);
    if (held && waiting >= 0 && fact) {
        // issue #2: her mission's own set, held back until the host's plan: the same call now, nothing restored after it (her
        // mission asked for the fact; the watch below only follows the run)
        if (!(g_features & kFCutFact)) return Put(msg, cap, "the play fact step is off (a byte check)"), CutStart::refused;
        if (!held->call || !held->fact || !NetRegistered(held->inst)) return Put(msg, cap, "the held set's network is gone"), CutStart::refused;
        // the watch follows the instance that runs the wait loop now (the held one may have been replaced since the hold)
        const std::uintptr_t live = g_nets[waiting].inst;
        g_cut = CutRun{};
        g_cut.on = true;
        g_cut.follow = true;
        g_cut.net = live;
        g_cut.row = row;
        g_cut.t0 = g_cut.phase_t0 = g_now;
        g_cut.cur0 = NetCur(live);
        g_cut.net0 = live;
        g_cut.snap = ReadRequestsNow();  // round 18 (B1): the request maps before her copy
        NoteCopyIds(live);
        int before = -1, after = -1;
        bool global_too = false;
        if (!MakeHeldSet(*held, &before, &after, &global_too)) {
            g_cut = CutRun{};
            FactDbFaulted("the guest's held play fact set");
            return Put(msg, cap, "the held set FAULTED (the play fact step off for this run)"), CutStart::refused;
        }
        char nt[200];
        NetText(g_nets[waiting], nt, sizeof(nt));
        Log("[story] cut follow: her held play fact set made (%s%s): the fact read %d before, %d after; the network in its wait loop is "
            "%s (%d instance(s) of it here): %s",
            held->ctx == A(kGlobalCtx) ? "the Global context" : "ANOTHER context than the Global one",
            global_too ? "; it read 0 after it, so the mod's own Global set was made too" : "", before, after,
            live == held->inst ? "the held one" : "ANOTHER instance than the held one", k, nt);
        g_cut.fact = held->fact;
        g_cut.fact_set = false;  // hers: never put back
        g_cut.fact_at = g_now;
        g_cut.phase = CutRun::playing;
        g_cut.net_started = true;
        Put(how, how_cap, "her held play fact set released at the host's plan");
        g_cut.probe_row = row;
        CutProbe("start");  // round 18 (B2a)
        return Put(msg, cap, "her mission's set made; watching"), CutStart::started;
    }
    if (waiting >= 0 && fact) {
        // the host set the play fact its network waited for: the same one here (restored 1 s after the wait node is left)
        if (!(g_features & kFCutFact)) return Put(msg, cap, "the play fact step is off (a byte check)"), CutStart::refused;
        g_cut = CutRun{};
        g_cut.on = true;
        g_cut.follow = true;
        g_cut.net = g_cut.net0 = g_nets[waiting].inst;
        g_cut.t0 = g_cut.phase_t0 = g_now;
        g_cut.snap = ReadRequestsNow();  // round 18 (B1): the request maps before her copy
        NoteCopyIds(g_cut.net);
        if (g_dead_test > 0 && automation::Enabled() && (g_features & kFDead)) {
            // round 18 (B1), cut_dead_test (a hidden run, the guest): the play fact is NOT set; a test request (a stand-in whose +0x20
            // is kDeadTestId) raises gs 0x40 as her dead copy's network did; 1 / 2: a black fade too and the watch ends 0.3 s later
            // (CutTick); 3: the network stays in its wait loop and the watch runs on (only the host's skip ends it)
            alignas(8) std::uint8_t standin[0x28] = {};
            std::memcpy(standin + 0x20, &kDeadTestId, 4);
            if (!CallNotifyStartObj(standin)) {
                g_cut = CutRun{};
                g_features &= ~kFCut;
                Log("[story] cut_dead_test=%d: the test request FAULTED (cutscene play off for this run)", g_dead_test);
                return Put(msg, cap, "cut_dead_test: DSNotifyStartSequence FAULTED"), CutStart::refused;
            }
            g_cut.dead_test = g_dead_test;
            g_cut.dead_test_at = g_now;
            g_cut.phase = CutRun::playing;
            g_cut.net_started = true;
            Log("[story] cut_dead_test=%d: the test request 0x%08X raised (DSNotifyStartSequence with a stand-in); the play fact %s NOT set; %s", g_dead_test,
                kDeadTestId, pt, g_dead_test == 3 ? "the network stays in its wait loop and the watch runs on" : "the watch treats the network as gone 0.3 s from now");
            if (g_dead_test != 3) movefade::TestBlack("cut_dead_test");
            Put(how, how_cap, "cut_dead_test=%d (the play fact not set)", g_dead_test);
            return Put(msg, cap, "the test request raised; watching"), CutStart::started;
        }
        char why[160] = {};
        if (!FactSet(play, pt, "cut follow", g_cut.net, why, sizeof(why))) {
            g_cut = CutRun{};
            return Put(msg, cap, "%s", why), CutStart::refused;
        }
        g_cut.phase = CutRun::playing;
        g_cut.net_started = true;
        Put(how, how_cap, "play fact %s", pt);
        g_cut.probe_row = row;
        CutProbe("start");  // round 18 (B2a)
        return Put(msg, cap, "the play fact set; watching"), CutStart::started;
    }
    // GitHub issue #2 r5 stage 2 (cut_active_gate; run 20261208-011106): an AutoStart network the follow's teleport has just
    // streamed in is idle for a tick or two before it starts itself into its wait loop (its gate shut during the load). Its idle
    // start then only ran that wait loop (gs 0x40 raised, no root, never linked): with the host's play fact given, wait up to
    // kAutoWaitMs for the wait loop and set the fact there; after it, the idle start as before.
    if (pick >= 0 && fact && g_nets[pick].autos && cutfollow::ActiveGate()) {
        constexpr double kAutoWaitMs = 3000;
        static std::uintptr_t s_inst = 0;
        static double s_since = 0;
        if (s_inst != g_nets[pick].inst) s_inst = g_nets[pick].inst, s_since = g_now;
        if (g_now - s_since < kAutoWaitMs)
            return Put(msg, cap, "network %s is here, idle, and starts itself into its wait loop (AutoStart): the play fact is set there", gt), CutStart::wait;
    }
    if (pick >= 0) {
        // an idle network: the mission's own order (the host's too), the gs 0x40 request, then the network's Start
        const int can = CallCanStartCut();
        if (can < 0) {
            g_features &= ~kFCut;
            return Put(msg, cap, "CanStartCutscene FAULTED; cutscene play off for this run"), CutStart::refused;
        }
        if (!can) return Put(msg, cap, "the game refuses a cutscene now (gs 0x%llX)", static_cast<unsigned long long>(Gs())), CutStart::wait;
        const NetInfo x = g_nets[pick];
        if (x.gated) {
            const int g = CallNetGate();
            if (g < 0) {
                g_features &= ~kFCut;
                return Put(msg, cap, "the sequence gate FAULTED; cutscene play off for this run"), CutStart::refused;
            }
            if (!g) return Put(msg, cap, "the game's sequence gate is shut (a movie, a load or a menu)"), CutStart::wait;
        }
        const ReqSnap snap = ReadRequestsNow();  // round 18 (B1): the request maps before her copy
        if (!CallNotifyStart()) {
            g_features &= ~kFCut;
            return Put(msg, cap, "DSNotifyStartSequence FAULTED; cutscene play off for this run"), CutStart::refused;
        }
        if (!CallPtr1(A(kNetStart), x.inst)) {
            CallPtr1(A(kNotifyEndSeq), 0);
            g_features &= ~kFCut;
            return Put(msg, cap, "the network Start FAULTED; cutscene play off for this run"), CutStart::refused;
        }
        g_cut = CutRun{};
        g_cut.on = true;
        g_cut.follow = true;
        g_cut.net = g_cut.net0 = x.inst;
        g_cut.snap = snap;
        NoteCopyIds(x.inst);
        g_cut.notified = true;
        g_cut.phase = CutRun::playing;
        g_cut.t0 = g_now;
        Put(how, how_cap, "%s", fact ? "idle start; the host's play fact not needed here" : "idle start");
        g_cut.probe_row = row;
        CutProbe("start");  // round 18 (B2a)
        char t[200];
        NetText(x, t, sizeof(t));
        return Put(msg, cap, "asked to start (%s); watching", t), CutStart::started;
    }
    char t[200];
    NetText(g_nets[waiting >= 0 ? waiting : other], t, sizeof(t));
    if (waiting >= 0) return Put(msg, cap, "network %s runs its wait loop here and the host sent no play fact (it started an idle one): %s", gt, t), CutStart::refused;
    return Put(msg, cap, "network %s already runs here (busy, or it has already played): %s", gt, t), CutStart::refused;
}
bool FollowCutsceneRunning() noexcept { return g_cut.on && g_cut.follow; }

// ---------------------------------------------------------------- round 18 (B1): the dead-copy escape's game side
void SetCutDeadTest(int t) noexcept { g_dead_test = t >= 0 && t <= 3 ? t : 0; }
bool DeadCallsOk() noexcept {
    Check();
    return (g_features & (kFDead | kFCut)) == (kFDead | kFCut);
}
ReqSnap ReadRequests() noexcept {
    Check();
    return ReadRequestsNow();
}
int ReqOwner(std::uint32_t id, std::uintptr_t excl, std::uint8_t (&guid)[16]) noexcept { return ReqOwnerOf(id, excl, guid); }
FollowCopy FollowCopyView() noexcept {
    if (!(g_cut.on && g_cut.follow)) return g_last_copy;
    FollowCopy v;
    v.any = true;
    v.running = true;
    v.started_ms = g_cut.t0;
    v.bound = g_cut.bound;
    v.root_seen = g_cut.root_seen;
    v.gs_seen = g_cut.gs_seen;
    v.fact_moved = g_cut.fact_moved;
    v.frame_max = g_cut.frame_max;
    v.inst_id = g_cut.inst_id;
    v.ent_id = g_cut.ent_id;
    v.net = g_cut.net0;
    v.registered = g_cut.net && NetRegistered(g_cut.net);
    v.dead_test = g_cut.dead_test;
    v.snap = g_cut.snap;
    return v;
}
void FollowCopyAbandon(const char* why, bool stop) noexcept {
    if (!(g_cut.on && g_cut.follow)) return;
    char how[160];
    std::snprintf(how, sizeof(how), "ended (%s)", why ? why : "abandoned");
    if (stop && g_cut.net && NetRegistered(g_cut.net)) {
        NetInfo x;
        if (ReadNet(g_cut.net, &x) && !x.Idle()) {
            const bool ok = CallPtr1(A(kNetStop), g_cut.net);
            Log("[story] cut follow: her rootless copy's network stopped (%s): %s", why ? why : "?", ok ? "ok" : "FAULTED");
            std::snprintf(how, sizeof(how), "ended (%s; her network stopped)", why ? why : "abandoned");
        }
    }
    CutEnd(how);
}
int DropRequest(bool ingame, std::uint32_t id, int max, bool* gone) noexcept {
    *gone = false;
    if (!DeadCallsOk()) return -2;
    if (!id || id == kReqNullId) return 0;  // never the null-object id (every CallNotifyStart(nullptr), the game's own null calls)
    const std::uintptr_t off = ingame ? kReqInGame : kReqCut;
    const std::uintptr_t fn = A(ingame ? kNotifyEndInGame : kNotifyEndSeq);
    int calls = 0;
    for (;;) {
        ReqSet st;
        if (!ReadReqSet(off, &st)) return calls;  // unreadable or torn: stop
        bool in = false;
        for (int i = 0; i < st.n; ++i) in = in || st.id[i] == id;
        if (!in) {
            *gone = true;
            return calls;
        }
        if (calls >= max || calls >= 8) return calls;
        // the thunk reads [0x147C0AFF8] and its +8 unchecked (critique C3): both non-zero first
        const std::uintptr_t ms = mem::Q(A(kMissionSystem));
        if (!ms || !mem::Q(ms + 8)) return calls;
        alignas(8) std::uint8_t standin[0x28] = {};
        std::memcpy(standin + 0x20, &id, 4);
        if (!CallPtr1(fn, reinterpret_cast<std::uintptr_t>(standin))) {
            g_features &= ~kFDead;
            Log("[story] the request drop FAULTED (id 0x%08X): the dead-copy drop is off for this run", id);
            return -1;
        }
        ++calls;
    }
}

// Round 19 (B2): cut_req 2 / 3 (cut_follow.cpp's CutReqCommand; hidden runs or dev_tools; game thread): the stand-in request
// kDeadTestId in the Cutscene map (DSNotifyStartSequence with the 0x28-byte stand-in, as cut_dead_test raises it) and its drop.
int TestRequestRef() noexcept {
    if (!DeadCallsOk()) return -2;
    ReqSet st;
    if (!ReadReqSet(kReqCut, &st)) return -2;
    for (int i = 0; i < st.n; ++i)
        if (st.id[i] == kDeadTestId) return st.ref[i];
    return -1;
}
bool RaiseTestRequest(char* msg, std::size_t cap) noexcept {
    if (!DeadCallsOk()) return Put(msg, cap, "the request maps' byte checks failed (or a fault this run)"), false;
    alignas(8) std::uint8_t standin[0x28] = {};
    std::memcpy(standin + 0x20, &kDeadTestId, 4);
    if (!CallNotifyStartObj(standin)) return Put(msg, cap, "DSNotifyStartSequence not called (the mission system is not there) or FAULTED"), false;
    return Put(msg, cap, "DSNotifyStartSequence with a stand-in"), true;
}
std::uint32_t TestRequestId() noexcept { return kDeadTestId; }

// ---------------------------------------------------------------- issue #2 r5 stage 5: route R2 in the guest's follow
bool ForceFollowCallsOk() noexcept {
    Check();
    const unsigned need = kFCut | kFGate | kFCensus | kFCond | kFForce | kFSceneFields;
    return (g_features & need) == need;
}
ForceStep ForceFollowRow(double now_ms, int row, bool host_live, char* msg, std::size_t cap) noexcept {
    g_now = now_ms;
    const cat::DemoRow* d = cat::Demo(row);
    if (!d) return Put(msg, cap, "not a catalogued row"), ForceStep::refused;
    if (!ForceFollowCallsOk()) return Put(msg, cap, "the override is off (a byte check, or a fault this session)"), ForceStep::refused;
    if (!(coop::Active() && coop::SessionRole() == 2)) return Put(msg, cap, "not the guest of a co-op save session (the host's world is never written)"), ForceStep::refused;
    if (g_force.on) {
        if (!g_force.follow) return Put(msg, cap, "story_cut 7's override of row %d is held", g_force.row), ForceStep::wait;
        if (!g_force.ended) return Put(msg, cap, "the override of row %d is still held", g_force.row), ForceStep::wait;
        ForceRelease("a new override: the last one's caches put back (its resync load did not come yet)");
    }
    if (g_cut.on) return Put(msg, cap, "%s", g_cut.follow ? "the last followed cutscene is still being watched" : "a story_cut play is being watched here"), ForceStep::wait;
    char b[200];
    if (const char* w = WorldGate(false, b, sizeof(b), true)) return Put(msg, cap, "%s", w), ForceStep::wait;
    char line[600];
    std::uintptr_t scene = 0;
    std::uint8_t was = 0, act = 0;
    const int r = ForceScene(d, row, false, host_live, true, line, sizeof(line), &scene, &was, &act);
    switch (r) {
        case 1:
            Log("[story] cut force follow %s (row %d): %s", d->name, row, line);
            return Put(msg, cap, "activated %u (forced; was +0x330 %u)", act, was), ForceStep::forced;
        case 0: return Put(msg, cap, "%s", line), ForceStep::active;
        case -2: return Put(msg, cap, "%s", line), ForceStep::wait;
        default: break;
    }
    Log("[story] cut force follow %s (row %d) refused: %s; no byte written", d->name, row, line);
    return Put(msg, cap, "%s", line), ForceStep::refused;
}
bool ForceFollowTick(double now_ms) noexcept {
    if (!g_force.on || !g_force.follow) return false;
    if (now_ms < g_force.next_ms) return true;
    g_force.next_ms = now_ms + 250;
    if (!(g_features & kFForce)) {  // a fault elsewhere turned the override off: nothing is written again
        ForceRelease("the override went off");
        return false;
    }
    ForceReassert();
    return g_force.on;
}
bool ForceFollowHeld() noexcept { return g_force.on && g_force.follow; }
bool ForceFollowWorldGone() noexcept { return !g_force.on && g_force_world_gone; }
bool ForceFollowEnded() noexcept { return g_force.on && g_force.follow && g_force.ended; }
int ForceFollowReasserts() noexcept { return g_force.on && g_force.follow ? g_force.reasserts : 0; }
void ForceFollowEnd(const char* why) noexcept {
    if (!g_force.on || !g_force.follow || g_force.ended) return;
    const cutmirror::ForceLive live = ForceLiveNow();
    if (live == cutmirror::ForceLive::forget) {
        Log("[story] cut force row %d: the world changed: nothing to end (%s)", g_force.row, why);
        g_force = ForceRun{};
        g_force_world_gone = true;
        return;
    }
    if (live == cutmirror::ForceLive::skip) {  // review fix (r5 finding 2): nothing written now; its restore (or the resync load) puts it back
        g_force.ended = true;
        Log("[story] cut force row %d: ended (%s): the world is busy (loading, an area change): its forced state is left for its restore or the "
            "resync load",
            g_force.row, why);
        return;
    }
    bool top_ok = true, own_ok = true, own_in = EntryLive(g_force.e[0]);
    if (g_force.n > 1 && EntryLive(g_force.e[g_force.n - 1])) top_ok = CallForced(g_force.e[g_force.n - 1].scene, g_force.e[g_force.n - 1].saved330);
    if (own_in) own_ok = CallForced(g_force.e[0].scene, g_force.e[0].saved330);
    g_force.ended = true;
    if (!top_ok || !own_ok) g_features &= ~kFForce;
    Log("[story] cut force row %d: ended (%s): its forced state back to %u: %s%s; re-asserted %d time(s); its condition caches are left for the resync load",
        g_force.row, why, g_force.e[0].saved330, own_in ? (own_ok ? "ok" : "FAULTED") : "its Scene left the array",
        g_force.n > 1 ? (top_ok ? ", its parent's: ok" : ", its parent's: FAULTED") : "", g_force.reasserts);
}
void ForceFollowRestore(const char* why) noexcept {
    if (g_force.on && g_force.follow) ForceRelease(why);
}
int ForceSceneBusy(int row, char* msg, std::size_t cap) noexcept {
    Put(msg, cap, "%s", "");
    const cat::DemoRow* d = cat::Demo(row);
    const int rows = cutfollow::CutRows();
    if (!d) return 0;
    const std::uint8_t* sg = cat::DemoSceneAt(*d, rows);
    if (cat::GuidZero(sg)) return 0;
    int busy = 0;
    std::size_t p = 0;
    for (int r = 0; r < cat::kDemoCount; ++r) {
        const std::uint8_t* og = cat::DemoSceneAt(cat::kDemos[r], rows);
        if (cat::GuidZero(og) || std::memcmp(og, sg, 16) != 0) continue;
        const int st = RowNetState(r);
        if (st < 0) {
            ++busy;
            Put(msg, cap, "the network registry is unreadable");
            return busy;
        }
        if (st == 2 || (st == 1 && r != row)) {
            ++busy;
            const int k = std::snprintf(msg + p, cap - p, "%s%s (row %d) %s", p ? ", " : "", cat::kDemos[r].name, r, st == 2 ? "runs" : "waits in its loop");
            if (k > 0 && static_cast<std::size_t>(k) < cap - p) p += static_cast<std::size_t>(k);
        }
    }
    return busy;
}
int FollowOriginArea() noexcept { return g_origin.held ? g_origin.area : -1; }

// GitHub issue #2 extra D2 (story_lock.cpp, the order mirror): her copy of order `id` and her world's gate, read on the game thread
// with story_order_id's lookup (FindById: the main / sub list, then the game's own info lookup).
bool MirrorOrderOf(std::uint64_t id, MirrorOrder* out) noexcept {
    *out = MirrorOrder{};
    char why[200] = {};
    if (!Has(kFOrder | kFGate, why, sizeof(why))) {
        Put(out->why, sizeof(out->why), "%s", why);
        return false;
    }
    OrderRes o;
    if (!FindById(id, &o, why, sizeof(why))) {
        Put(out->why, sizeof(out->why), "%s", why);
        return false;
    }
    out->read = true;
    out->listed = o.order >= 0 && o.res != 0;
    out->info = o.info != 0;
    out->order = o.order;
    out->main = o.main;
    out->episode = o.episode;
    out->point_area = o.point ? o.point_area : -1;
    out->order_state = o.ostate;
    out->attempt = o.attempt;
    out->her_area = CurrentArea();
    out->her_episode = CurrentEpisode();
    char b[200];
    const char* g = WorldGate(false, b, sizeof(b), true);
    if (g) Put(out->gate, sizeof(out->gate), "%s", g);
    return true;
}

View GetView() noexcept {
    AcquireSRWLockShared(&g_view_lock);
    View v = g_view;
    ReleaseSRWLockShared(&g_view_lock);
    return v;
}

// ---------------------------------------------------------------- GitHub issue #2 extra D3 (movie_follow.cpp)
int FindNet(const std::uint8_t (&net)[16], NetWords* first) noexcept {
    Check();
    if ((g_features & (kFCut | kFCutFact)) != (kFCut | kFCutFact)) return -1;
    static NetInfo nets[1024];  // its own array: g_nets belongs to the jump runs
    const int nn = ReadNets(nets, 1024);
    if (nn < 0) return -1;
    int n = 0;
    for (int i = 0; i < nn; ++i) {
        const NetInfo& x = nets[i];
        if (!x.res || std::memcmp(x.guid, net, 16) != 0) continue;
        if (n++ == 0 && first) {
            *first = NetWords{};
            first->inst = x.inst;
            first->idle = x.Idle();
            first->started = x.started != 0;
            first->autos = x.autos != 0;
            first->req = x.req;
            first->cur = NetCur(x.inst);
        }
    }
    return n;
}
std::uintptr_t NetBoolFact(std::uintptr_t inst, const std::uint8_t (&fact)[16]) noexcept {
    Check();
    if ((g_features & (kFCut | kFCutFact)) != (kFCut | kFCutFact) || !NetRegistered(inst)) return 0;
    return PlayFactOf(inst, fact);
}
int BoolFactGet(std::uintptr_t fact) noexcept {
    Check();
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!(g_features & kFCutFact) || !db || !fact) return -1;
    std::uintptr_t vt = 0;
    if (!mem::Rd(fact, vt) || vt != A(kBoolFactVt)) return -1;  // re-validated right before the call
    return CallBoolGet(db, fact);
}
bool BoolFactSet(std::uintptr_t fact, std::uint8_t v) noexcept {
    Check();
    const std::uintptr_t db = mem::Q(A(kFactDbGlobal));
    if (!(g_features & kFCutFact) || !db || !fact) return false;
    std::uintptr_t vt = 0;
    if (!mem::Rd(fact, vt) || vt != A(kBoolFactVt)) return false;
    return CallBoolSet(db, fact, v ? 1 : 0);
}

}  // namespace st::storyjump
