// The rope's pull (tether.hpp).
#include "tether.hpp"

#include <cstdio>

namespace st::tether {

void Install(const Config&, const char*) noexcept {}
void Tick(const fun::TickIn&) noexcept {}
void FillFrame(fun::StfFrame&) noexcept {}
void EmergencyStop() noexcept {}
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "tether: not in this build"), false; }

}  // namespace st::tether
