// The rope between the players as an object of the world (docs/coop-session.md "Fun modes"): spawned while the rope is on, posed
// every frame, removed when it lets go. What the players feel is tether.hpp's.
#pragma once

#include "fun.hpp"

namespace st::ropeview {

void Install(const Config& cfg) noexcept;         // fun::Install (start-up)
void Tick(const fun::TickIn& in) noexcept;        // fun::Tick (game thread), after tether::Tick
void EmergencyStop() noexcept;

}  // namespace st::ropeview
