// Who is in the session, and in which order (docs/coop-session.md "More than two players"): p is 0 for the host and 1..7 for the
// guests' link slots. Pure (no game memory, no Windows): unit-tested in tests/player_roster_tests.cpp. The game side, and the
// host's message to his guests, are player_roster.cpp's.
#pragma once
#include <cstdint>

namespace st::roster {

inline constexpr unsigned kMaxPlayers = 8;
inline constexpr std::uint8_t kNobody = 0xFF;

struct View {
    unsigned me = 0;                    // our own p
    unsigned max = 2;                   // the session's max_players
    std::uint8_t connected = 0;         // bit p; bit 0 always
    std::uint8_t in_world = 0;          // bit p
    std::uint8_t order[kMaxPlayers] = {kNobody, kNobody, kNobody, kNobody, kNobody, kNobody, kNobody, kNobody};  // in line order, 0 first
    std::uint32_t epoch = 0;            // moves with any change
    bool known = false;                 // from the host's message (a two-player session needs none)
};

// A two-player session as each side sees it without any message.
inline View TwoPlayers(bool host) noexcept {
    View v;
    v.me = host ? 0u : 1u;
    v.connected = v.in_world = 3;
    v.order[0] = 0, v.order[1] = 1;
    return v;
}
inline unsigned Count(const View& v) noexcept {
    unsigned n = 0;
    for (unsigned p = 0; p < kMaxPlayers; ++p) n += (v.connected >> p) & 1u;
    return n;
}
// The players beside `p` in the line (-1: none). False: `p` is not in it.
inline bool NeighboursIn(const View& v, unsigned p, int* before, int* after) noexcept {
    if (before) *before = -1;
    if (after) *after = -1;
    for (unsigned i = 0; i < kMaxPlayers; ++i) {
        if (v.order[i] == kNobody) return false;
        if (v.order[i] != p) continue;
        if (before && i > 0) *before = v.order[i - 1];
        if (after && i + 1 < kMaxPlayers && v.order[i + 1] != kNobody) *after = v.order[i + 1];
        return true;
    }
    return false;
}

// Game thread (player_roster.cpp).
void Install(bool host) noexcept;  // dllmain
View Get() noexcept;
bool Neighbours(unsigned p, int* before, int* after) noexcept;  // NeighboursIn on Get()

}  // namespace st::roster
