// The rope between the players as an object of the world (docs/coop-session.md "Fun modes"): the game's own ship rope model, spawned
// while the rope is on, laid along a simulated curve every frame (rope_rules.hpp), removed when it lets go. A picture only: nothing
// collides with it, and what the players feel is tether.hpp's. Without the model it is a plain line in the overlay.
#pragma once

#include <cstddef>

#include "fun.hpp"

namespace st::ropeview {

void Install(const Config& cfg) noexcept;         // fun::Install (start-up)
void Tick(const fun::TickIn& in) noexcept;        // fun::Tick (game thread), after tether::Tick
void EmergencyStop() noexcept;

// tether.cpp (game thread), every frame its rope between two players (p, neighbours in the line) is known better than from the
// rule: its length now in metres (reeled in, a brace) and whether it is tied (false: they were parted, it is not drawn). Nothing
// said for a second: the rule's own length, tied.
void SetLink(unsigned a, unsigned b, double len_m, bool tied) noexcept;

// The debug action rope (docs/debug-actions.md "Rope").
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::ropeview
