// The rope between the players as an object of the world (docs/coop-session.md "Fun modes"): the game's own ship rope model, spawned
// while the rope is on, laid along a simulated curve every frame (rope_rules.hpp), removed when it lets go. A picture only: nothing
// collides with it, and what the players feel is tether.hpp's, which also says how long it is, whether it is tied and where it lies over
// an edge; for the rope between two others their own frames say it (STF1). Without the model it is a plain line in the overlay.
#pragma once

#include <cstddef>

#include "fun.hpp"

namespace st::ropeview {

void Install(const Config& cfg) noexcept;         // fun::Install (start-up)
void Tick(const fun::TickIn& in) noexcept;        // fun::Tick (game thread), after tether::Tick
void EmergencyStop() noexcept;

// The debug action rope (docs/debug-actions.md "Rope").
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::ropeview
