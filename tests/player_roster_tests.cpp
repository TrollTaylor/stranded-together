// The session's players and their order (native/mod/player_roster.hpp). No game.
#include <cstdio>
#include <initializer_list>

#include "player_roster.hpp"

using namespace st::roster;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

// Two players know each other without a message.
void TestTwo() {
    for (const bool host : {true, false}) {
        const View v = TwoPlayers(host);
        CHECK(v.me == (host ? 0u : 1u) && v.max == 2 && v.connected == 3 && Count(v) == 2 && !v.known);
        int a = 9, b = 9;
        CHECK(NeighboursIn(v, 0, &a, &b) && a == -1 && b == 1);
        CHECK(NeighboursIn(v, 1, &a, &b) && a == 0 && b == -1);
        CHECK(!NeighboursIn(v, 2, &a, &b) && a == -1 && b == -1);
        CHECK(NeighboursIn(v, 0, nullptr, nullptr));
    }
}
void TestLine() {
    View v = TwoPlayers(true);
    const std::uint8_t order[kMaxPlayers] = {0, 2, 1, 7, 6, 5, 4, 3};
    for (unsigned i = 0; i < kMaxPlayers; ++i) v.order[i] = order[i];
    v.connected = 0xFF;
    CHECK(Count(v) == 8);
    int a = 0, b = 0;
    CHECK(NeighboursIn(v, 2, &a, &b) && a == 0 && b == 1);
    CHECK(NeighboursIn(v, 3, &a, &b) && a == 4 && b == -1);
}
}  // namespace

int main() {
    TestTwo();
    TestLine();
    std::printf("player_roster_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
