// Split screen: which controller drives this game (split_rules.hpp split_pad). Nothing is installed without split_player.
//
// ds.exe reads one pad per player slot in 0x1419B3090 and picks the device itself: whatever answers first. With two games on one PC
// both would take the same pad. So one byte-checked detour on that reader sets the device and the index before every read (its own
// fields: controller +0x28 device, +0x6C index, +0x66 "try the others"), for XInput and PlayStation pads alike, and gives "no pad" to
// a player without one. PlayStation pads reach the game without XInput, so the mod's own rules for the pad (the open menu, the waiting
// screen, a carried passenger, the buttons the mod itself reads) are applied here too, once, to what was read (split_pad_rules.hpp).
// In a hidden run the detour runs as well: XInput pad 0 is the run's virtual pad, and a real PlayStation pad is never read.
#pragma once

#include <cstddef>

#include "split_rules.hpp"

namespace st::splitpads {

void Install(const split::SplitConfig& cfg) noexcept;  // dllmain, before the overlay
void Assign(const split::Pad& pad) noexcept;           // any thread: another controller from now on
// The detour is on: the reader's first bytes are ours. Other byte checks of 0x1419B3090 ask this first.
bool ReaderHooked() noexcept;
// The game takes itself for the active program (it reads its controllers only then): 1, 0, or -1 when this ds.exe is not known.
int AppActive() noexcept;
// This game's part of the report to the launcher: state, xinput_mask, ps_mask, ps_active, errors (or'ed in).
void FillReport(split::SplitReport* r) noexcept;
// The debug action `split` (docs/debug-actions.md): v[0] 0 the status; 1 <kind 0|1|3> <index> this game's controller (0: keyboard and
// mouse); 2 <percent> <mute 0|1> the volume. 1 and 2 as if the launcher had asked.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::splitpads
