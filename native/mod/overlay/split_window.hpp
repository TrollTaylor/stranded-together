// Split screen: this game's window at its place on the monitor (split_rules.hpp split_rect), without a border, and whether a click may
// give it the keyboard. The overlay calls it; nothing here acts without split_player.
#pragma once
#include <windows.h>

#include "split_rules.hpp"

namespace st::overlay::splitwin {

void Configure(const split::SplitConfig& cfg) noexcept;  // dllmain, before the overlay
bool Active() noexcept;
void Attach(HWND hwnd) noexcept;                         // render thread: the game window was found
bool OnMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* out) noexcept;  // window thread; true: *out is the answer
void Tick() noexcept;                                    // render thread, once per presented frame

}  // namespace st::overlay::splitwin
