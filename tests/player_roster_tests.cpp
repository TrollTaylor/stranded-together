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
// Joining, leaving, coming back: the line keeps its order, the epoch moves with every change and with nothing else.
void TestUpdate() {
    View v = TwoPlayers(true);
    CHECK(Update(v, 8, 1, 1) && v.known && v.epoch == 1 && Count(v) == 1 && v.order[0] == 0 && v.order[1] == kNobody);
    CHECK(!Update(v, 8, 1, 1) && v.epoch == 1);
    CHECK(Update(v, 8, 0x09, 1) && Update(v, 8, 0x0B, 1) && Update(v, 8, 0x0F, 1));  // 3, then 1, then 2
    CHECK(v.epoch == 4 && v.order[1] == 3 && v.order[2] == 1 && v.order[3] == 2 && v.order[4] == kNobody);
    CHECK(Update(v, 8, 0x0F, 0x0F) && v.epoch == 5 && v.in_world == 0x0F && v.order[1] == 3);  // one enters the world: the line stays
    CHECK(Update(v, 8, 0x0D, 0x0F));                                                            // 1 leaves
    CHECK(v.in_world == 0x0D && v.order[1] == 3 && v.order[2] == 2 && v.order[3] == kNobody);
    int a = 0, b = 0;
    CHECK(NeighboursIn(v, 3, &a, &b) && a == 0 && b == 2 && !NeighboursIn(v, 1, &a, &b));
    CHECK(Update(v, 8, 0x0F, 0x0F) && v.order[1] == 3 && v.order[2] == 2 && v.order[3] == 1);  // and is last when back
    // the host is always in; a number the session does not have never is
    CHECK(Update(v, 3, 0xFE, 0xFF) && v.connected == 0x07 && v.in_world == 0x07 && v.max == 3 && Count(v) == 3 && v.order[3] == kNobody);
    // everybody at once
    View e = TwoPlayers(true);
    CHECK(Update(e, 8, 0xFF, 0) && Count(e) == 8);
    for (unsigned p = 0; p < 8; ++p) {
        CHECK(e.order[p] == p && NeighboursIn(e, p, &a, &b));
        CHECK(a == static_cast<int>(p) - 1 && b == (p == 7 ? -1 : static_cast<int>(p) + 1));
    }
}

View Of(unsigned me, unsigned max, std::uint8_t connected) {
    View v;
    Update(v, max, connected, connected);
    v.me = me;
    return v;
}
void TestWire() {
    std::uint8_t b[64], c[64];
    const View v = Of(2, 3, 0x07);
    CHECK(Encode(0x1234, v, b, sizeof(b)) == kWireSize && kWireSize == 24);
    static const std::uint8_t want[24] = {'S', 'C', 'N', '1', 1, 24, 0x34, 0x12, 2, 3, 7, 7, 0, 1, 2, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 1, 0, 0, 0};
    CHECK(std::memcmp(b, want, 24) == 0);
    View o;
    CHECK(Decode(b, 24, o) && o.known && o.me == 2 && o.max == 3 && o.connected == 7 && o.in_world == 7 && o.epoch == 1 && std::memcmp(o.order, v.order, 8) == 0);
    // every size but its own, and every part that does not fit the rest
    for (std::size_t n = 0; n < 40; ++n) CHECK(Decode(b, n, o) == (n == 24));
    CHECK(!Decode(nullptr, 24, o));
    const struct { unsigned at; std::uint8_t to; } bad[] = {
        {0, 'X'}, {4, 2}, {5, 23},                       // not a ROSTER
        {8, 0}, {8, 3}, {8, 255},                        // she is the host; not in the session; no player
        {9, 0}, {9, 2}, {9, 9},                          // two players need none; too many
        {10, 0x06}, {10, 0x03}, {10, 0x0F}, {10, 0x83},  // no host; she is not in it; more than max
        {11, 0x0F},                                      // in the world but not connected
        {12, 1}, {12, 0xFF}, {13, 0}, {13, 2}, {13, 8}, {14, 0xFF}, {15, 2}, {15, 3}, {19, 1},  // the line and the mask differ
        {20, 0},                                         // no epoch
    };
    for (const auto& x : bad) {
        std::memcpy(c, b, 24);
        c[x.at] = x.to;
        View keep = Of(1, 3, 3);
        const bool took = Decode(c, 24, keep);
        CHECK(!took && keep.me == 1 && keep.connected == 3);  // the old view stays
        if (took) std::printf("  byte %u = %u was taken\n", x.at, x.to);
    }
    // the sender's side: a view for nobody, a two-player one, no room
    CHECK(!Encode(1, Of(0, 3, 7), b, sizeof(b)) && !Encode(1, TwoPlayers(false), b, sizeof(b)) && !Encode(1, v, b, 23) && !Encode(1, v, nullptr, 24));
    for (unsigned max = 3; max <= 8; ++max)
        for (unsigned me = 1; me < max; ++me) {
            const View f = Of(me, max, 0xFF);
            CHECK(Encode(7, f, b, sizeof(b)) == 24 && Decode(b, 24, o) && Count(o) == max && o.me == me);
        }
}
}  // namespace

int main() {
    TestTwo();
    TestLine();
    TestUpdate();
    TestWire();
    std::printf("player_roster_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
