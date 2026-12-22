// REALLY STRANDED TOGETHER (native/mod/tether_rules.hpp): what the rope does to two players. No game.
#include <cstdio>

#include "tether_rules.hpp"

namespace {
int g_checks = 0, g_fail = 0;
}  // namespace

int main() {
    std::printf("tether_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
