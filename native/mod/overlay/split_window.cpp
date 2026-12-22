// Split screen's window (split_window.hpp).
#include "split_window.hpp"

namespace st::overlay::splitwin {

void Configure(const split::SplitConfig&) noexcept {}
bool Active() noexcept { return false; }
void Attach(HWND) noexcept {}
bool OnMessage(HWND, UINT, WPARAM, LPARAM, LRESULT*) noexcept { return false; }
void Tick() noexcept {}

}  // namespace st::overlay::splitwin
