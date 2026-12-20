// Story guest lock (round 32 D; round 39 M5 G41, docs/coop-session.md "Story follow" / "The guest lock"): with
// story_guest_lock (default 3: bits 1 main, 2 sub; the launcher writes it for a guest) the guest of a host_save=1 session
// cannot complete a main or sub order in her own game (her delivery counts on the host's game; the relay to the host is M9
// G67), nor start a main order (the host leads the story and the guest follows it: story follow). Two MinHook detours on the
// game's order producers, the start 0x1433B80A0 and the success 0x1433B82D0 (both u8 (DSMissionSystem*, u64 MissionId, u8,
// u8); callers: the order terminal, the mission system's delivery queue 0x1433B1410 (fed by the terminal's delivery
// evaluation 0x1433B28E0), the story graph's StartMission / CompleteMission wrappers 0x1433C9C30 / 0x1433C9C80). A refused
// call returns 0, the game's own "not queued" answer; every direct caller of the success ignores its result (round 39 RE:
// 0x142DD25C6, 0x142DDDC27, 0x1433B1558 / 160E / 167A, 0x1433C9CBF), so no caller waits on it. The kinds:
// storyrules::LockKindOf / LockRefusesSuccess / LockRefusesStart; standard orders (kind 2+) and sub starts run unchanged.
//
// A refusal is logged at once ("[story] guest lock: the game's completion of main Order 5 (id 60) refused: ..."); Tick (the
// game thread) then logs what would be relayed (the order, her order pieces of it, her done crc) and, 5 s later, whether her
// story moved. The guest's banner (coop_session.cpp: storyrules::LockBanner) for 8 s after a refusal and when she opens a
// terminal while her deliveries are locked.
//
// Byte checks at Install (mem::CodeMatches, call displacements wildcarded); a mismatch or a hook failure turns the lock off
// with one log line. Every read in the detour is mem::Rd (SEH-safe); the detour runs on the game's thread that called it.
#pragma once
#include "config.hpp"
#include "story_rules.hpp"

namespace st::storylock {

void Install(const Config& cfg) noexcept;
bool Active() noexcept;            // the detours are in (guest, host_save=1, story_guest_lock != 0)
// r15 B3 (delivery.cpp, the guest's evaluation detour; game thread): the lock would refuse order `id`'s completion now (its kind's
// bit, or the wide lock): her evaluation would consume her cargo first, so the detour takes that entry out.
bool WouldRefuseSuccess(std::uint64_t id) noexcept;
int Bits() noexcept;               // story_guest_lock's bits while Active (0 otherwise)
unsigned RefusedCount() noexcept;  // order starts / completions refused so far (any thread)
// Round 19 (B2, cut_stall_rescue; any thread): the order completions refused so far (n) and the newest one's MissionId (id).
// cut_follow.cpp's DeadTick (the stall rescue) watches the count during her followed copy.
void SuccessRefusals(std::uint32_t* n, std::uint64_t* id) noexcept;
// GitHub issue #37 (order_cargo_once): her start of an order the host has in progress is refused (any thread).
bool OnceOn() noexcept;
unsigned OnceRefusedCount() noexcept;
// The guest's lock banner now (8 s after a refusal or her terminal's opening), none otherwise (any thread).
storyrules::LockNote CurrentNote() noexcept;
// Game thread, every tick (player_sync.cpp, after orders::Tick): the refusals' relay lines and checks, the terminal note.
void Tick(double now_ms) noexcept;
// Round 39 (M5 G47, cut_diff.cpp; any thread): the wide lock after a followed cutscene: until `until_tick` (GetTickCount64; 0
// ends it) every order's start and success is refused (storyrules::LockRefusesSuccessIn / LockRefusesStartIn), whatever the
// bits, named in the refusal line by `why` (a static string). Only while Active (the detours are in).
void SetWide(unsigned long long until_tick, const char* why) noexcept;
bool WideNow() noexcept;
// Refusals made because of the wide lock alone (the bits would have let them run), and all refusals in a wide window (any thread).
unsigned WideOnlyCount() noexcept;
unsigned WideRefusedCount() noexcept;
// GitHub issue #2 extra D2 (story_guest_order_mirror; docs/coop-session.md "The host's order start mirrored (D2)"): Tick also
// starts the host's in-progress main order (his ORD1) in her world through the start's trampoline (B), and with value 3 H_Start
// lets her own non-terminal start of such an order through (A). Game thread: the ids B started and A let through in her current
// world (cut_diff.cpp: those starts are the host's state, not her graph running ahead). Returns the count written.
int MirroredIds(std::uint64_t* out, int cap) noexcept;
unsigned MirrorStartCount() noexcept;  // B's starts requested so far
unsigned MirrorPassCount() noexcept;   // A's passes so far (any thread)

}  // namespace st::storylock
