// The Fun modes that have no file of their own (fun.hpp): BIG HEADS, BONK, OVERCAFFEINATED / MOLASSES and SHARED PAIN.
#include "fun.hpp"

namespace st::fun::modes {

void Install(const Config&) noexcept {}
void Tick(const TickIn&) noexcept {}
void OnEvent(unsigned, const StfEvent&, const TickIn&) noexcept {}
void Stop() noexcept {}

}  // namespace st::fun::modes
