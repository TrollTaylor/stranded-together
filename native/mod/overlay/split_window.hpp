// Split screen: this game's window at its place on the monitor (split_rules.hpp split_rect), without a border, and whether a click may
// give it the keyboard; the launcher's control block (stcoop/split_control.hpp) read and answered. The overlay calls it; nothing here
// acts without split_player.
//
// While both players are in the same story cutscene the two halves are one screen (split_rules.hpp "one screen"): player 1's window
// covers the split area in front of player 2's, whose game is silent and takes no mouse clicks. Player 1's game decides and says so in
// the control block; player 2's follows, and comes back by itself when player 1's game stops answering. Without a control block (the
// launcher's) nothing of this happens.
//
// The window work runs on the window's own thread, by a registered message (from the render thread it stopped both games once: hidden
// run 20261116-160909). ds.exe is per-monitor DPI aware (its manifest), so every number here is a physical pixel.
#pragma once
#include <windows.h>

#include <cstddef>

#include "split_rules.hpp"

struct IDXGISwapChain;

namespace st::overlay::splitwin {

// The controllers, the sound and what only the mod knows about the game (the overlay's test harness has none of them).
struct Parts {
    void (*assign)(const split::Pad&) = nullptr;
    void (*volume)(int percent, bool mute) = nullptr;
    void (*report)(split::SplitReport*) = nullptr;  // adds its state, masks and errors
    int (*app_active)() = nullptr;                  // the game takes itself for the active program: 1, 0, -1 not known
    std::uint32_t (*scene)() = nullptr;             // what this player is in now (split_control.hpp kScene*)
    void (*cover)(bool covered) = nullptr;          // one screen: player 2's game silent, and heard again
};

void Configure(const split::SplitConfig& cfg, const Parts& parts) noexcept;  // dllmain, before the overlay
bool Active() noexcept;
bool Covered() noexcept;                                 // one screen, and this game's window is behind the other player's
void Attach(HWND hwnd) noexcept;                         // render thread: the game window was found
bool OnMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* out) noexcept;  // window thread; true: *out is the answer
void Tick(IDXGISwapChain* chain) noexcept;               // render thread, once per presented frame
split::Live CurrentLive() noexcept;
// Any thread: input, controller and volume from now on. `who` names it in the log.
void ApplyLive(const split::Live& live, const char* who) noexcept;
void Describe(char* out, std::size_t cap) noexcept;

}  // namespace st::overlay::splitwin
