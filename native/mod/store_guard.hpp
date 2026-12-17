// Round 43 (M9 G70 + G72 phase 1, docs/coop-session.md "Lockers, posts and recycling"): the host_save=1 guest's lockers,
// postboxes, MULE posts and recycling refused in her sandbox.
//
// Her private locker, the shared locker, a postbox, a MULE post (camp loot) and the terminal's recycling are her sandbox's copy of
// the host's world: a take would duplicate his stored cargo, a store is lost at her next reload, a recycle adds materials to her
// terminal only. A detour on the cargo menu's move (the game's 0x142D1A590: every take, store and recycle of the menu at a terminal,
// a postbox or a MULE post goes through it; byte-checked, guest only, every read under __try) refuses a move that touches one of
// those boxes with the game's own "cannot move" return (3: nothing moves) and posts one line to her game's own info log
// (store_guard_rules.hpp Text(); the same box not again within 5 s). Her other moves (her Sam, her vehicles, the ground, a
// terminal's order and delivery shelves: G67 / G68 / G69) are not touched. The host is never touched (no hook in his game), and
// nothing is sent. Crediting the host for her recycling or her storing into his locker is the user's choice (not built).
// Only with store_guard=1 (default), the guest, host_save=1.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::storeguard {

// Bootstrap thread (dllmain): the gate, the byte checks, the guest's detour. Logged.
void Install(const Config& cfg) noexcept;
// Any thread: the guest's detour refuses her box moves now.
bool On() noexcept;
// Any thread (r14 fixer): its detour on the menu move 0x142D1A590 is installed (either role: the ride guard hooks it on the host
// too); a byte check of that function's first bytes then sees the detour's jump, not the game's code.
bool Hooked() noexcept;
// Debug action "Store guard" (debug_actions.cpp; game thread): 0 status; 1 the census of this game's cargo by box and its
// fingerprint over Sam and the private locker (read only; host and guest; a later census says whether they changed since the
// first); 2 <kind> the guest: a refused move driven through the game's own menu move (through
// the detour; sandboxed saves and dev tools only; nothing moves): 1 a take from her private locker, 2 a store into it, 3 a
// recycle, 4 a take from a postbox, 5 a take from a MULE post.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// r16 (B2, world_cargo 14's H5 proof; game thread; the caller checks dev tools and redirected saves): the cargo menu's own move
// 0x142D1A590 of one piece onto this Sam's backpack (a menu take; through the detour when it is hooked, so his game's can-move
// refusals apply). *res the move's reason (0 moved, 3 refused), *moved whether the piece's slot changed. False (with *why): the
// move's bytes were not checked in this game, no backpack slot, or a fault.
bool MenuTakeToPack(std::uintptr_t piece, std::uint64_t* res, bool* moved, const char** why) noexcept;

}  // namespace st::storeguard
