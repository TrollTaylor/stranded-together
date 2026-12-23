// The drawn rope (native/mod/rope_rules.hpp): its curve and the model's joints on it. No game.
#include <cstdio>

#include "rope_rules.hpp"

namespace {
int g_checks = 0, g_fail = 0;
}  // namespace

int main() {
    std::printf("rope_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
