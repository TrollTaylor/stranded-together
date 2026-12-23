// The Fun modes' rows (fun_table.hpp).
#include "fun_table.hpp"

namespace st::fun {
namespace {

constexpr const char* kStrength[] = {"Soft", "Normal", "Strict"};

constexpr Option kTether[] = {
    {"fun_tether_length", "Rope length", OptType::slider, 3, 15, 6, 1, "m", nullptr},
    {"fun_tether_strength", "Rope strength", OptType::choice, 0, 2, 1, 1, "", kStrength},
    {"fun_tether_stumble", "A hard pull can make you stumble", OptType::toggle, 0, 1, 1, 1, "", nullptr},
};
constexpr Option kSpeed[] = {{"fun_speed_pace", "World speed", OptType::slider, 60, 140, 130, 10, "%", nullptr}};
constexpr Option kPain[] = {{"fun_pain_share", "Shared damage", OptType::slider, 25, 100, 50, 5, "%", nullptr}};
// The game's own falls run at four times the earth's gravity: 20 % of that is a little less than the earth's, 40 % still feels heavy.
constexpr Option kMoon[] = {{"fun_moon_gravity", "Gravity", OptType::slider, 10, 80, 20, 10, "%", nullptr}};

// The rope is for two players until a chain of three has passed its own hidden run (then max_players goes up to 8 here).
constexpr Mode kModes[] = {
    {"tether", "fun_tether", "REALLY STRANDED TOGETHER", "A real rope ties you together. Pull, brace, fall and haul each other out.", kBitTether, 2, 2, true, 0, kTether,
     3,
     "Hold both triggers (your balance keys) to stand firm. Walk away from the edge to haul a friend up. "
     "If you hang: let go of the triggers, then hold both a second to be let down."},
    {"bonk", "fun_bonk", "BONK", "Your punch knocks a friend flat. No health lost, but cargo can fall.", kBitBonk, 2, 8, false, 0, nullptr, 0},
    {"speed", "fun_speed", "OVERCAFFEINATED / MOLASSES", "The whole world runs too fast or too slow.", kBitSpeed, 2, 8, false, 0, kSpeed, 1},
    {"pain", "fun_pain", "SHARED PAIN", "When one gets hurt, everyone does. A share never kills you.", kBitPain, 2, 8, false, 0, kPain, 1},
    {"moon", "fun_moon", "MOON BOOTS", "You fall slowly, like on the moon, and landing no longer hurts.", kBitMoon, 2, 8, false, 0, kMoon, 1},
};

}  // namespace

const Mode* Modes(std::size_t* count) noexcept {
    if (count) *count = sizeof(kModes) / sizeof(kModes[0]);
    return kModes;
}

const Mode* FindByBit(unsigned bit) noexcept {
    for (const Mode& m : kModes)
        if (m.bit == bit) return &m;
    return nullptr;
}

const Mode* FindByKey(std::string_view key, const Option** opt) noexcept {
    if (opt) *opt = nullptr;
    for (const Mode& m : kModes) {
        if (key == m.key) return &m;
        for (unsigned i = 0; i < m.option_count; ++i)
            if (key == m.options[i].key) {
                if (opt) *opt = &m.options[i];
                return &m;
            }
    }
    return nullptr;
}

int ClampOption(const Option& o, int v) noexcept {
    if (v <= o.min) return o.min;
    if (v >= o.max) return o.max;
    if (o.step <= 1) return v;
    const int up = o.min + (v - o.min + o.step / 2) / o.step * o.step;
    return up > o.max ? o.max : up;
}

}  // namespace st::fun
