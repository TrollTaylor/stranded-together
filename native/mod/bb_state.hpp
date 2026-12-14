// Round 42 (M8 G64, docs/coop-session.md "The partner's BB"): the BB state, the game side.
//
// Each game reads its own BB four times a second, read only (byte-checked once: the sites that prove each offset): the
// DSPlayerParamComponent [Sam + 0x54C0] (RTTI checked): the stress +0x4334 against its maximum +0xFB0, the game's danger flag
// +0x433C, at max +0x7F71 0x10, rising this frame +0x45DD 0x20; the pod (inventory [Sam + 0x54C8] +0x4D48, an entity with a
// DSBBPodComponent) and its blacked-out bit (inventory +0x4C81 0x08, what the game's SetBBPodBlackRequested sets). The state
// (percent, flags, tier: calm / uneasy / stressed / not working, bb_rules.hpp) goes to the partner as BBS1 (channel 6, 32 B; a
// change at once, at most twice a second, else every 5 s), only to a game whose SCN1 HELLO says kCapBb.
//
// The partner shows it ONLY on the partner body's pod (the pod prop's light: the emissive colour 0x0978E0A1 and intensity
// 0x2B11751D shader variables, set through gear_look on the prop, read back and logged): no panel, icon, banner or text on
// screen (the user's native-UI rule). Nothing is ever written to either game's own BB (the debug action's stress set aside:
// a test tool, only on a sandboxed guest).
//
// Pure part: bb_rules.hpp (tests/bb_rules_tests.cpp). session.ini bb_state (default 1; the launcher does not write it).
#pragma once
#include <cstddef>

#include "config.hpp"
#include "game_api.hpp"

namespace st::bbstate {

// Bootstrap thread (dllmain): the role and the switch, one log line.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes BBS1 (bb_state=1 and a co-op role): scene_sync's HELLO says kCapBb only then.
bool Takes() noexcept;
// Game thread, every tick (player_sync.cpp, after ledger::Tick): the received states, the 4 Hz read / send, the pod look, the watch.
void Tick(double now_ms, game::Entity* local) noexcept;
// Debug action "BB state" (debug_actions.cpp; game thread): 0 the state in the log; 1 the probe (every field read, the pods'
// shader variables: read only); 2 <s> <leg> watch this game's BB for s seconds (default 20; leg 1 control, 2 mirror: kept for
// 5), one line a second and a summary; 3 <pct> dev tools / a hidden run, a sandboxed guest only: her stress set through the
// game's SetBBStressByRate; 4 <0|1> send this game's real pod light (when its pod carries one) instead of the tier's;
// 5 <mirror on> the kAgitOnHost gate verdict from the two legs' watches.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 50 (r14, guest_state.cpp; game thread): her own BB as last read (false before the first read): the stress percent (-1
// unknown) and whether it works (a pod, not blacked out).
bool OwnStress(int* pct, bool* working) noexcept;
// Her stress put back (her saved state): the game's SetBBStressByRate(rate) (byte-checked; applied on its next player update).
// Only on a guest whose saves are redirected; false when refused, the check failed or the call faulted.
bool RestoreStress(float rate) noexcept;

}  // namespace st::bbstate
