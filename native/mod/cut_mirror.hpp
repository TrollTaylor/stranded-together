// GitHub issue #2 r5 stage 1, the Scene condition resolver (game side; docs/dev-tools.md "Scene conditions: story_cut 6 / 7,
// story_fact"). Read only: every Scene of the scene array [0x147BC9218] (+8 state, +0x20 count, +0x28 Scene**) is read in one
// guarded read (cut_mirror_rules.hpp ParseScene), its three condition pointers (+0x258 streaming -> cache +0x260, +0x268
// instance ActivateCondition -> +0x270, +0x118 resource ActivateCondition -> +0x271) are walked by exact vtable
// (cutmirror::WalkCondition) with ReadProcessMemory only, and the facts found are matched against the mirror allow-list
// (storycat::kMirrorFacts). Nothing here calls the game or writes memory: the value reads, sets and the override live in
// story_jump.cpp (behind its byte checks: kFCond for this walk, story_jump's CondChecked()).
//
// Threads: game thread only (story_jump's dev ops; stage 4's mirror). The pointers kept are dropped on every
// coop::LocalWorldSerial change and whenever the scene array's contents hash changes (critic C2: Scenes stream out and in at an
// equal count); a caller re-validates a fact pointer (its vtable and its GUID at +8, FactLive) right before each game call.
#pragma once
#include <cstddef>
#include <cstdint>

#include "cut_mirror_rules.hpp"

namespace st {
struct Config;
}
namespace st::scenerules {
struct FactsMsg;
}

namespace st::cutmirror {

// The condition / fact vtables, relocated (the byte checks tie each to its checked collector: story_jump.cpp kFCond).
WalkVt Vtables() noexcept;
// The scene array: raw Scene pointers (Scene RTTI checked), at most cap; its +8 state; -1 when it is not there.
int ReadArray(std::uintptr_t* out, int cap, std::int32_t* state) noexcept;
// One guarded read of [+0x20, +0x3A0). false: unreadable.
bool ReadFields(std::uintptr_t scene, SceneFields* out) noexcept;
// The three condition slots of a Scene: 0 streaming (+0x258 -> +0x260), 1 instance activate (+0x268 -> +0x270), 2 resource
// activate (+0x118 -> +0x271).
inline constexpr const char* kSlotNames[3] = {"stream +0x258", "activate +0x268", "res activate +0x118"};
void WalkScene(const SceneFields& s, CondWalk (&out)[3]) noexcept;
// A fact pointer is still the fact it was: its vtable is BooleanFact / IntegerFact (kind) and its GUID at +8 is `guid`. One
// ReadProcessMemory each; never faults.
bool FactLive(std::uintptr_t fact, const std::uint8_t (&guid)[16], int kind) noexcept;

// ---- the allow-list in this world (storycat::kMirrorFacts index -> the fact pointer a loaded Scene's condition holds)
struct ListStats {
    std::uint32_t world = 0;         // coop::LocalWorldSerial it was built in
    std::uint64_t hash = 0;          // SceneArrayHash it was built from
    int scenes = 0, conds = 0, facts = 0, listed = 0;  // Scenes walked, non-null conditions, distinct facts, of them listed
    int resolved = 0;                // allow-list entries with a pointer
    int graphs = 0, unknown = 0, capped = 0, unread = 0;
    bool fresh = false;              // rebuilt by this call
};
// Rebuilds the table when the world serial or the scene array hash moved (or `force`). false: no scene array.
bool ResolveList(ListStats* st, bool force = false) noexcept;
// The fact pointer of allow-list entry `idx` in this world (0: no loaded Scene reads it), re-validated now (FactLive).
std::uintptr_t ListedFact(int idx) noexcept;
// How many loaded Scenes (copies counted) read allow-list entry `idx` (from the last ResolveList).
int ListedReaders(int idx) noexcept;

// ---- one demo row
// Every Scene of the array whose GUID is `guid` (critic C3: the point-11 census held three Scenes per GUID for some rows).
int ScenesOfGuid(const std::uint8_t (&guid)[16], std::uintptr_t* out, int cap) noexcept;
// Whether `scene` is a member of the scene array now.
bool InArray(std::uintptr_t scene) noexcept;
// The ancestor chain of a Scene (+0x1E0, nearest first), each one checked a member of the array before it is read; at most
// kForceChainMax. complete: the walk reached a null parent.
int ReadChain(const SceneFields& s, ForceAncestor* out, int cap, bool* complete) noexcept;
// The private room's instances Scene (scn_private_room_instances 822c90bd-3048-b843-9196-d5807b6c5ca8).
bool IsRoomScene(const std::uint8_t (&guid)[16]) noexcept;
// Children of `parent` (+0x1F0 / +0x1E8) that would activate with it (WouldFlip), each a member of the array; `skip` is left
// out (the chain member itself). Recurses `depth` levels. Returns how many were written (at most cap).
int PredictFlips(const SceneFields& parent, std::uintptr_t skip, ForceFlip* out, int cap, int depth) noexcept;

// ---- GitHub issue #2 r5 stage 4: the fact mirror (docs/coop-session.md "The fact mirror"; game thread)
// The host reads the allow-list's facts in his world (ResolveList, then the game's own gets: read only) at cut_mirror_hz and
// sends FACTS on a change, every 2 s, on the guest's FACTREQ, when the guest's CAPS3 first say kCap3FactMirror and right before
// each CUTPLAN (MirrorFlush). The guest resolves the same list in her world and sets the facts that differ, by their class
// rules (cut_mirror_rules.hpp MirrorFactDecide), with the game's own setters (storyjump::MirrorSet); cut_mirror=1 logs "would
// set" only. A fault in a get or set turns the mirror off for the session.
void MirrorInstall(const Config& cfg) noexcept;
// This game runs the mirror (cut_mirror 1 or 2, host_save=1, cutscene_sync=1, a host or a guest): its CAPS3 say kCap3FactMirror.
bool MirrorTakes() noexcept;
// Every scene_sync tick (game thread), before the cut follow's.
void MirrorTick(double now_ms) noexcept;
// The guest: the host's FACTS (Drain). The host: the guest's FACTREQ.
void OnFacts(const scenerules::FactsMsg& m, double now_ms) noexcept;
void OnFactReq(std::uint32_t crc, double now_ms) noexcept;
// The host, right before a CUTPLAN: his facts read and sent now (the guest applies them before the plan's start).
void MirrorFlush(double now_ms, const char* why) noexcept;
// The guest: the host's CUTPLAN named demo row `row` as his cut #cut_no (the F class waits for that cut's end + 2 s).
void NotePlan(int row, std::uint32_t cut_no, double now_ms) noexcept;
// The guest (critic C17, the CUTPLAN's wait): how long the planned row `row` should still wait for the mirror (its Scene's
// chain reads a fact the mirror sets now, defers for a passing reason, or set less than 2 s ago); 0: nothing will move it.
double RowPendingMs(int row, double now_ms) noexcept;
// The guest (critic C16): the host's facts say he has row `row`'s own flag (an owner fact of it, AlreadyPlaying / *_end, true).
bool HostRowFlag(int row) noexcept;
// The guest: the newest applied set (-1 none); whether a hard event (a success fact set, a falling edge deferred) came at or after
// `t` (the resync's reason 1, critic C8).
double LastApplyMs() noexcept;
bool HardSince(double t) noexcept;
// A new link session: the old partner's facts and the FACTREQ state go.
void OnNewLink() noexcept;

}  // namespace st::cutmirror
