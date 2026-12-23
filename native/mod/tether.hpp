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
// Any thread: our Sam hangs on the rope or is let down by it (no save of ours now: coop_session.cpp).
bool OnRope() noexcept;
// Game thread, after Tick: our two ropes for the one that draws them (rope_view.cpp). `side`: 0 toward the previous player in the
// line, 1 toward the next.
struct RopeState {
    enum class Is : unsigned char {
        silent,  // the pull does not work in this game: it knows nothing
        rests,   // not tied now (a menu, a ladder, no news): it holds nobody
        tied,
        parted,  // too far apart
    } is = Is::silent;        // the rest only counts while it is tied
    unsigned p = 0;           // who is at the other end
    float len = 0;            // its length now, m
    float e = 0;              // how taut, 0 to 1
    bool bent = false;        // it lies over an edge ...
    double bend[3] = {};      // ... here
};
RopeState Rope(unsigned side) noexcept;
void EmergencyStop() noexcept;
// The debug action tether (docs/debug-actions.md "Tether").
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::tether
