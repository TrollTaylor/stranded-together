// Round 43 (M9 G73, docs/coop-session.md "MULE cargo theft"): a host MULE's grab at the guest steals one of her hand-over proxies
// into his MULE post; inside his camps her MULE mirrors never steal in her sandbox. The pure part: mule_theft_rules.hpp.
//
// The host: a grab engaged at her partner body (enemy_phit's grab detour, installed on the host for this; the grab's actor is
// her body) or the dev op 'mule_theft 2' picks her first carried proxy (a G69 hold whose proxy is on her, not dropped), reads his
// piece where the hand-over left it (on the ground in his world, its NameCode the hold's) and his nearest live MULE post (the
// construction point list; type 20; its carrier's slot 0x13 read as carrier 9 / slot 0x13), then:
//   1. asks the game to move his piece into that post (the script export AddBaggageToDeliveryPoint: a type 1 request naming the
//      post by its GGUUID and slot 0x13; the baggage manager's next update carries it out) and waits (5 s at most) until it sees
//      the piece there (its slot is the post's): nothing is made or deleted, the piece exists exactly once; not seen: nothing
//      else changes, the hand-over goes on;
//   2. ends the hold ("stolen": handover::EndForTheft; no give-back line, the table's grant released);
//   3. sends her THEFT (BAG1 type 9; only when her scene CAPS says kCap2MuleTheft, an older build gets nothing: no theft,
//      logged): her game deletes her proxy (handover::ProxyStolen, the game's DeleteBaggage). If THEFT is lost, her census check
//      (the grant ended) removes it; a link drop removes it too.
// A failed move changes nothing (the hold goes on). Her own pack is never stolen into his world (log only). One line in each
// game's own info log (native UI only).
// The guest: a detour on the game's baggage can-move check 0x142CD2390 (the menu and the MULE pack code ask it before they move)
// refuses (its own refusal: reason 3, return 0) a move into a MULE (carrier 8) or a MULE post (carrier 9) while her enemies are
// host-owned mirrors (enemy_sync's frozen mirrors; held 5 s): the theft step of her sandbox's MULEs inside his camps. Every read under SEH; a fault leaves the move to the game.
// Every ds.exe site is byte-checked first; a failed check turns this module off with a line.
// Review fix (round 43): the theft is OPT-IN (mule_theft=0 by default, set on both games to turn it on): it changes the host's
// real save outside the sanctioned G67 / G69 / G63 effects and needs the user's confirmation. Off: no grab detour for it on the
// host, a grab at her body changes nothing (log only), the guest says no kCap2MuleTheft. The guest's suppression has its own
// switch (mule_guard=1, the default): her sandbox only, independent of the theft.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::mtheft {

// Bootstrap thread (dllmain, after handover::Install): the gate, the byte checks, the guest's detour. Logged either way.
void Install(const Config& cfg) noexcept;
// enemy_phit's Install (bootstrap thread): the host puts its grab detour in for this module (role host, mule_theft, host_save,
// handover, world_cargo).
bool WantsGrab(const Config& cfg) noexcept;
// Any thread: this game takes THEFT (scene_sync's CAPS says kCap2MuleTheft only then).
bool Takes() noexcept;
// enemy_phit's drain (the host, game thread): a MULE's grab engaged at her partner body (`caller`: the grab's return address).
void OnGrab(std::uint64_t caller) noexcept;
// world_cargo's BAG1 chain (game thread): type 9 THEFT (the guest). False: not this module's.
bool OnBag(const std::uint8_t* b, std::size_t n, double now_ms) noexcept;
// Game thread, every tick (player_sync.cpp, after handover::Tick): the host's pending grab, the guest's camp flag.
void Tick(double now_ms) noexcept;
// Debug action "MULE theft" (debug_actions.cpp; game thread): 0 status; 1 the live MULE posts (read only); 2 [max m] the host: a
// simulated grab at her body (dev tools and redirected saves only); 3 the guest: the suppression through the detour (a forced
// host camp, one real piece of hers, a stand-in MULE post slot: refused before the game's mover runs; sandbox only).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// r15 (B2, world_cargo.cpp cargo_story_lock; the guest, bootstrap thread): a test run first in this module's detour on the game's
// can-move check 0x142CD2390 (true: the move is refused with the game's plain refusal, reason 3). The detour is installed here
// when mule_guard did not install it (one detour, an ordered dispatch). false (with why) when the site's byte checks failed.
using CanMovePre = bool (*)(void* list, void* dst) noexcept;
bool ShareCanMove(CanMovePre fn, const char** why) noexcept;

}  // namespace st::mtheft
