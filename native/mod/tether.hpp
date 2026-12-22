// REALLY STRANDED TOGETHER (docs/coop-session.md "Fun modes"): the rope's pull on our own Sam, and MOON BOOTS (the same detour).
// The rule, the partner's state and the gate come from fun.hpp; the numbers from tether_rules.hpp.
#pragma once

#include <cstddef>

#include "fun.hpp"

namespace st::tether {

// fun::Install (start-up). `dev_tune`: session.ini fun_dev_tune ("<name>:<value>[,...]") in a hidden run or with dev tools, else "".
void Install(const Config& cfg, const char* dev_tune) noexcept;
// fun::Tick (game thread), every frame, before our frame goes out.
void Tick(const fun::TickIn& in) noexcept;
// fun::Tick: our side of the rope into the frame about to go out: its state bits (or'ed), mass, sides and wrap point.
void FillFrame(fun::StfFrame& f) noexcept;
void EmergencyStop() noexcept;
// The debug action tether (docs/debug-actions.md "Tether").
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::tether
