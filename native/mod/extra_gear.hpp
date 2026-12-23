// The backpack and cargo of the players past the first partner, as still props on their bodies (docs/coop-session.md "More than two
// players"). The first partner's gear is partner_gear.hpp's.
#pragma once

namespace st {
struct Config;
}

namespace st::extragear {

void Install(const Config& cfg) noexcept;  // dllmain
void Tick(double now_ms) noexcept;         // player_sync (game thread), after gear::Tick
void EmergencyStop() noexcept;

}  // namespace st::extragear
