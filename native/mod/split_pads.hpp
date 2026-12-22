// Split screen: which controller drives this game (split_rules.hpp split_pad). Nothing is installed without split_player.
#pragma once

#include "split_rules.hpp"

namespace st::splitpads {

void Install(const split::SplitConfig& cfg) noexcept;  // dllmain, before the overlay
void Assign(const split::Pad& pad) noexcept;           // any thread: another controller from now on

}  // namespace st::splitpads
