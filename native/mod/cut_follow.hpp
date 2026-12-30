// Round 33 S3: the guest plays the host's cutscenes (docs/coop-session.md "Cutscenes together", docs/real-partner-body.md
// section 47; the pure rules in scene_rules.hpp "cut follow").
//
// Host (host_save=1, cutscene_sync=1, cut_follow=1): two MinHook detours, byte-checked at Install (a mismatch turns the host
// side off, logged): DSNotifyStartSequence 0x1433CA200 (obj, flags) and the SequenceNetwork Start 0x1424E8520 (inst). An idle
// network's Start names its GUID (inst +0x50 the resource, its GUID at +8); story_cut's play fact path names the network and
// its play fact (NoteFactStart: it calls neither function). Every start is stamped when it happens and queued. When this
// game's own cutscene then begins, the host sends SCN1 CUTPLAN {cut_no, kind, area, network GUID, play fact GUID, its Sam's
// position} on link channel 6, to a partner whose SCN1 HELLO takes it (kCapCutPlan; an older build is never sent one), for
// the start scenerules::PickPlanStart names (review fix): only a catalogued demo scene's root network (storycat::FindDemoNet),
// a play fact start (up to 10 s before the begin) before an idle start (up to 2 s before it, its network still running);
// two different idle networks, none catalogued, or no position read: no plan.
//
// Guest (role 2 of a running co-op save session), on CUTPLAN: a network that is not a catalogued demo scene's is held; else it
// waits for its world (and an area change) as the gate says, then reads its own registry first (storyjump::FollowCutsceneHere,
// review fix): startable here -> started the same way within 3 s (storyjump::FollowCutscene: the play fact, or
// DSNotifyStartSequence + Start); here but not startable -> held; not here -> teleported once to the ground at the scene's
// origin (storyjump::FollowCutsceneScene; snap to ground, never the host's in-cutscene Sam) when outside the scene's radius,
// then it waits for the stream-in. Not startable within 3 s (from the plan or the teleport): held as before (the presence's
// banner and hold), logged. Once both play the same root sequence they are "linked" (within 30 s for a followed cutscene):
// the host alone skips, either pauses both (scene_sync's Stage C). A guest more than 30 frames behind the host's frame is
// only logged (review fix: the seek-all 0x1424AE820 is no frame seek; no catch-up is made). The followed run's watch runs
// as long as it lasts, also after its plan was replaced. The guest stays where its cutscene leaves it (the story follow and
// the teleport bring it back).
//
// GitHub issue #2. A: an in-game cutscene that runs straight into its demo is one cut, and the demo's play fact rises after
// the host's decision; the host opens the decision again once per demo segment (scenerules::PlanReopen) and the late play fact
// carries the CUTPLAN. B (phase 1, cut_relay=1): the guest's own trigger. A MinHook detour on the FactDatabase bool set
// 0x141AFD260 (byte-checked; the callee, not the mission's set node: its 79 call sites all pass here) keeps back her mission's
// set of an armed play fact (storyjump::PlayFactArmed: pointer compares only; the detour may run inside another set's listener)
// and she sends CUTASK; the host answers CUTANS from a read-only probe of his registry and posts one info-log line. The host's
// own trigger later sends his CUTPLAN, and her held set is made then (storyjump::FollowCutscene with the held call). Released
// alone (the set made now) on a refusal, cut_relay_wait_s, the link down, the host down or in another area; dropped on a load.
// The host's copy is never started for her and nothing is written to his save.
//
// GitHub issue #2 part A, the pull (both roles, cut_pull=1): a story trigger is a walk-in volume and a game makes its copy only
// at its own walk-in, so when the partner's in-game cutscene (kind 2) begins and this game plays none, this game's Sam is
// placed (TeleportMode::place) at the partner's pose at the begin plus cut_pull_lead_m along his heading; this game's own
// trigger then plays its own copy (scenerules::CutPullGate / CutPullPlace / CutPullWatch). No cut of its own within
// cut_pull_fire_s: put back. Kind 1 is never pulled (a death's cut is one; a demo is linked by the plan). The host also pulls
// on a CUTASK he answers wait. 3a: the guest's held set of a network the host's last plan names is made at once, and when
// the pull put her into his running cut her set waits for his plan without CUTASK. 3e: one plan per network per cut.
#pragma once

#include <cstdint>

#include "config.hpp"
#include "scene_rules.hpp"

namespace st::cutfollow {

// Bootstrap thread, after MH_Initialize and scene::Install (dllmain). The host's detours (storyjump::CheckNow first: they patch
// two of story_jump's checked prologues), one log line either way.
void Install(const Config& cfg) noexcept;
// Game thread, from scene::Tick (its end, cut_follow=1 only): the host's start capture and plan, the guest's start, its watch
// and its drift line.
void Tick(double now_ms) noexcept;
// Game thread, scene_sync's SCN1 drain (a guest only): the host's plan.
void OnPlan(const scenerules::CutPlanMsg& m, double now_ms) noexcept;
// GitHub issue #2 (game thread, scene_sync's SCN1 drain): the host: the guest's CUTASK (answered at once, read only); the
// guest: the host's CUTANS.
void OnAsk(const scenerules::CutAskMsg& m, double now_ms) noexcept;
void OnAns(const scenerules::CutAnsMsg& m, double now_ms) noexcept;
// This game takes CUTASK / CUTANS (its CAPS say kCap2CutRelay): cut follow on, cut_relay=1, and its side in (the host's
// detours, the guest's bool set detour). Any thread.
bool TakesRelay() noexcept;
// Game thread, story_jump's play fact path (story_cut 1 / 5 on a network in its wait loop): `inst` left its wait loop on
// `play`. Queued with the detours' starts; the host's next cutscene carries it as a play fact CUTPLAN.
void NoteFactStart(std::uintptr_t inst, const std::uint8_t play[16]) noexcept;
// Game thread, scene_sync's presence: the linked window for these two cut numbers (local, partner): kFollowLinkWindowMs for a
// cutscene the cut follow started on both (the host sent its plan, the guest started it), else kLinkWindowMs.
double LinkWindowMs(std::uint32_t local_cut_no, std::uint32_t partner_cut_no) noexcept;
// GitHub issue #2 stage 2 (any thread; set once at Install): the cut_rows key, the demo rows the cut follow binds
// (storycat::DemoInRows; story_jump's play fact watch, armed table and follow use the same set).
int CutRows() noexcept;
// GitHub issue #2 r5 stage 2 (any thread; set once at Install): cut_active_gate (story_jump's FollowCutscene waits for an AutoStart
// network's wait loop instead of idle-starting it).
bool ActiveGate() noexcept;
// GitHub issue #2 r5 stage 7 (any thread; set once at Install): cut_arm_script on this guest's cut relay (story_jump's armed table
// takes the script-set rows, storycat::DemoArmable's `script`).
bool ArmScript() noexcept;
// GitHub issue #2 extra D4 (any thread; set once at Install): cut_arm_beats with cut_pull_beats and ArmScript (story_jump's armed
// table takes the cs50 NXT beats 189-194 too, storycat::DemoArmable's `beats`). Off by default: no run has held one of them yet.
bool ArmBeats() noexcept;
// v1.5.3 (any thread; set once at Install): cut_room_own (story_jump's armed table leaves the private room's rows out,
// storycat::DemoRoomOwn).
bool RoomOwn() noexcept;
// GitHub issue #2 r5 stage 4 (game thread; cut_mirror.cpp's owner-row suppression and critic C14): demo row `row` is followed
// here now (the host's plan for it pending or her copy running) or its follow ended less than 5 s ago. The guest only.
bool RowFollowBusy(int row, double now_ms) noexcept;

// Friendly visits (hidden runs, the visitor: visit.cpp Command op 2): a forged CUTASK to the host, as a modified visitor would
// send it; the host must answer it refused (visit_rules.hpp Rule::cutask).
bool VisitProbeAsk(char* msg, std::size_t cap) noexcept;

// Round 18 (B1, cut_dead_escape; docs/coop-session.md "The dead copy (r18)"; game thread). scene_sync's OnRemoteSkip, when the
// host's SKIP finds "no root GUID here": her followed copy of host cut `cut_no` (its chain included) has no root and no Sam binding
// NOW, her game is in a cutscene state and it started at least 1 s ago: the dead-copy escape's host-skip trigger is set (true;
// ago_s: since her start). false: not such a copy (the "ignored here" line stays).
bool DeadHostSkip(std::uint32_t cut_no, double now_ms, double* ago_s) noexcept;
// The debug action cut_req (docs/debug-actions.md "Cut requests"): 0 the game's Cutscene / InGameCutscene request maps to the log
// (any build, read only); 1 (hidden runs or dev tools) the dead-copy escape's act now on her current followed copy (refused when
// scenerules::CutDead would not act). Round 19 (B2, hidden runs or dev tools, either role): 2 [1] the stall stand-in 0x5354DEAD
// raised in the Cutscene map (a rootless cutscene state with no follow change; 1: the test black too, refused while a sequence
// plays here); 3 it dropped (the game's own end call) and a black fade lifted. Refused out of a world, in a load, or when the
// stand-in is already raised (2) / not raised (3).
bool CutReqCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Split screen (game thread, scene_sync's word for the other game): what this game knows about its own copy of a shared cutscene.
// shared: the host's plan for cut `cut_no` went out / the guest's copy of the host's cut runs here. coming: this game's Sam is on the way
// into the partner's cutscene (the host's plan waits for its place, or a pull has put him at its trigger).
struct SplitCut {
    bool shared = false, coming = false;
};
SplitCut SplitState(std::uint32_t cut_no) noexcept;

}  // namespace st::cutfollow
