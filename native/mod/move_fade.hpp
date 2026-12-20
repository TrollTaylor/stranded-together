// GitHub issue #27 ("Teleporting to other player randomly"; docs/coop-session.md "Fewer teleports (issue #27)"): the game's OWN
// screen fade over an automatic move of this game's Sam (move_fade=1). The fade is the one the game's mission scripts call:
// the DSUI node graph bindings FadeOutScreen (0x1430549A0) and FadeInScreen (0x143054950) (EDSUIFadeColorType Black 0 /
// White 1 / Auto 2; EDSUIFadeTimeType Short 0, Middle 1, Long 2, SuperLong 3, Immediately 4, Custom 5 with a float of
// seconds), on the UI's fade object ([0x147C00128] +0x3E8); its state (0 none, 1 fading out, 2 black, 3 fading in) through
// 0x142FFFCC0. No mod-drawn panel: native UI only. Byte-checked at install; a miss turns only the fade off (the moves go on).
#pragma once
#include <cstddef>

#include "config.hpp"

namespace st::movefade {

// Bootstrap thread: the key and the byte checks.
void Install(const Config& cfg) noexcept;
// Game thread, right before an automatic move of this game's Sam (`why`: a string literal for the log): the screen cut to black
// at once (Black, Immediately); Tick fades it back in (Middle) kHoldMs later. Nothing when move_fade=0, a byte check failed,
// the game's own fade runs (its state not 0) or the UI's fade object is not up. A cover that runs is extended, not stacked.
void Cover(const char* why) noexcept;
// Game thread, every tick: the fade in once the hold is over (only while the fade is still ours: black or fading out).
void Tick(double now_ms) noexcept;
// Round 18 (B1, the dead-copy escape; game thread): the game's fade lifted when it is out (black) or fading out and no cover of
// ours runs: FadeInScreen(Black, Middle). Not gated by move_fade (it is a repair, not a move's cover); the byte checks are. Logged
// "[fade] lifted (<why>): state S -> fading in". true: the fade in was called.
bool Lift(const char* why) noexcept;
// Round 18 (B1, hidden runs only: cut_dead_test): FadeOutScreen(Black, Immediately) with no fade in of ours ("[fade] test black").
bool TestBlack(const char* why) noexcept;
// The game's fade state now (0 none, 1 fading out, 2 black, 3 fading in; -1 not up / unreadable / a byte check failed).
int FadeState() noexcept;
// Round 18 (B2c, the black-screen lift): a move cover of ours runs (its own fade in comes; nothing else may lift it).
bool CoverRunning() noexcept;
// Debug action "Move fade" (game thread): v0 0 the status (the key, the byte checks, the fade state) to the log; 1 a test cover
// now (hidden runs or dev tools; whatever move_fade says), its states logged until it is faded in again.
bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::movefade
