// The players past the first partner, for the modules that need their bodies (docs/coop-session.md "More than two players"). Implemented
// in player_sync.cpp. Game thread. `p`: 0 the host, 1..7 the guests (player_roster.hpp). The first partner is not here: his place and
// body are player_sync's own (sync::PartnerPosePlace; the first partner of the host is p 1, of every guest p 0).
#pragma once

namespace st::game {
using Entity = void;  // (game_api.hpp)
}

namespace st::extras {

game::Entity* Body(unsigned p) noexcept;                              // live and shown, else nullptr
bool Place(unsigned p, double (&pos)[3], double* age_ms) noexcept;    // the newest pose's place, with a body or not

}  // namespace st::extras
