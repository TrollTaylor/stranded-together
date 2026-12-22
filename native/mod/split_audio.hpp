// Split screen: this game's own volume (split_rules.hpp split_volume), so the two games on one PC can be told apart by ear. Nothing
// is installed without split_player.
#pragma once

#include "split_rules.hpp"

namespace st::splitaudio {

void Install(const split::SplitConfig& cfg) noexcept;       // dllmain, before the overlay
void SetVolume(int percent, bool mute) noexcept;            // any thread

}  // namespace st::splitaudio
