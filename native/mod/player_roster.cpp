// The session's players (player_roster.hpp): two of them, known without a message.
#include "player_roster.hpp"

namespace st::roster {
namespace {
View g_view = TwoPlayers(true);
}

void Install(bool host) noexcept { g_view = TwoPlayers(host); }
View Get() noexcept { return g_view; }
bool Neighbours(unsigned p, int* before, int* after) noexcept { return NeighboursIn(g_view, p, before, after); }

}  // namespace st::roster
