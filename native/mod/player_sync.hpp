// Per-frame player sync, run on the game's main thread from the
// SteamAPI_RunCallbacks hook:
//   local player transform -> pose frames (send_hz)
//   received pose frames   -> interpolation ring -> partner body transform
// The partner's body is a non-player entity we drive by writing its
// WorldTransform every frame: by default the game's welcome/collectors
// hologram (partner_holo.cpp), falling back to a trace-point prop and then the
// invisible echo (partner_source.cpp). See docs/partner-hologram.md.
// Milestone 1: position + rotation only.
#pragma once
#include <cstddef>
#include <string>

#include "config.hpp"

namespace st::debug {
struct Snapshot;
}

namespace st::sync {

void Init(const Config& config, const std::wstring& mod_dir) noexcept;
void Tick() noexcept;  // game thread, every frame

// Log wording only (bodies::CharacterWord): "Sam", "Fragile", ... for this player's own character
// (my_character, either role) and for the partner's (the body shown for its STJ1 body_id). Before
// the partner's first joint frame (or from a hologram game) the launcher's default for its role
// is named: Sam for a host, Fragile for a guest. Any thread.
const char* OwnCharacterWord() noexcept;
const char* PartnerCharacterWord(bool partner_is_host) noexcept;

// ---- In-game debug menu (debug_actions.cpp). Game thread only: the menu
// queues requests and Tick drains them (debug::OnTick) at the end of a frame.
void FillDebugSnapshot(debug::Snapshot& s) noexcept;
void DebugRespawnPartner() noexcept;                 // what F7 does; also lifts a Remove hold
bool DebugRemovePartner() noexcept;                  // remove + hold spawning; true if there was one
bool DebugSetPartnerVisible(bool visible) noexcept;  // false: no live partner / SetVisible missing
// Character choice D5 i (cut_follow.cpp; game thread): the mod has just committed this game to a cutscene the game has not
// flagged yet (the follow start of the host's network, a pull to the partner's trigger place). The cutscene rule is on at once
// for up to `ms` (realbody::ForceCutscene): Sam shown, the partner body hidden, in this frame. `why`: a string literal.
void ForceCutscene(double ms, const char* why) noexcept;
void DebugSetEchoTuning(float delay_s, float offset_m) noexcept;
void DebugSetVerbose(bool on) noexcept;
void DebugLogPositions() noexcept;                   // what F6 does
bool DebugLogPartner() noexcept;
bool DebugPartnerPosition(double (&out)[3]) noexcept;  // live partner entity, else newest remote sample
// Round 33 S2 (scene_sync.cpp, the guest's section follow; game thread): the newest valid pose received from the partner over
// the link (host / guest only, never the echo's): its position, its yaw (atan2 of its right row, scenerules::YawOfRows), whether
// it is a vehicle's (kPoseInVehicle) and when it arrived (link::NowMsPrecise's clock, as scene::Tick's now). False: none in
// this link session.
bool PartnerNewestPose(double (&pos)[3], float* yaw, bool* riding, double* rx_ms) noexcept;
// GitHub issue #27 (scene_sync.cpp's move guard; game thread): the partner's private room visits as this game tracks them
// (room_rules Visit; its kPoseRoom poses, partner_room_hide=1 on both): `in` a visit runs, `visits` how many this link session,
// `since_ms` the newest one's first room pose (PartnerNewestPose's clock). False: none this link session. PartnerRoomLeftMs:
// when the newest visit ended (its first live pose after; 0 none).
bool PartnerRoomVisit(bool* in, unsigned* visits, double* since_ms) noexcept;
double PartnerRoomLeftMs() noexcept;
// Round 45 (M11 G94, game thread): the partner's stop state (pose_wire.hpp kPoseStopped: its pause menu, cuff map or system
// pause) is fresh (a stop pose within wire::kStopFreshMs; link sessions only). last_rx_ms: the newest stop pose (0: none);
// since_ms: when its current run began (0: none). Both on link::NowMsPrecise's clock.
bool PartnerStopped(double* last_rx_ms, double* since_ms) noexcept;
// Round 45 (M11 G94): this game is in a stop state now (sent on our poses).
bool LocalStopped() noexcept;
// Round 13 (the hologram report; docs/debug-actions.md "Body chain"): the partner body chain's status line and its test ops
// (game thread; the debug action body_chain).
bool BodyChainCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Collision tests (action collision 3): the partner body stands still `dist_m` ahead of Sam (along
// the camera's forward, else his last walking direction), facing him, holding its last pose; 0 = it follows the stream again.
// dz_m: the partner this far above (+) or below (-) Sam (tests: Sam on a ledge above it), -10..10.
// away (action collision 6): turned the way Sam faces, its back to him and the camera (back shots).
bool DebugPinPartner(double dist_m, double dz_m, char* msg, std::size_t cap, bool away = false) noexcept;

}  // namespace st::sync
