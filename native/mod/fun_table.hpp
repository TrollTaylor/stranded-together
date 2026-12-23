// The Fun modes (docs/coop-session.md "Fun modes"): one table of what exists, with the texts, the options and their ranges. Pure
// data, no Windows and no game code: the mod (config.cpp, fun.cpp) and the launcher (its Fun page, its session.ini writer) compile
// the same file, so a range or a name is never written down twice. Unit-tested in tests/fun_table_tests.cpp.
//
// Every mode is off by default. The host decides for everybody: his session.ini gets fun_<id>=1 for a mode that is on, and then
// that mode's options as fun_<id>_<option>=<integer>. Without any fun_ key nothing of this runs.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace st::fun {

// The modes' bits in the host's rule (fun_rules.hpp Rule::modes). They go over the link: never renumber one. Bit 1 was planned for
// big heads, which the game does not let us have (docs/coop-session.md "The rope and the mover"): it has no row and is never set.
enum Bit : unsigned { kBitTether = 0, kBitBigHead = 1, kBitBonk = 2, kBitSpeed = 3, kBitPain = 4, kBitMoon = 5, kBitCount = 6 };
inline constexpr std::uint32_t Mask(unsigned bit) noexcept { return bit < 32 ? 1u << bit : 0u; }
inline constexpr std::uint32_t kAllModes = ((1u << kBitCount) - 1u) & ~Mask(kBitBigHead);

enum class OptType : std::uint8_t { toggle, slider, choice };
struct Option {
    const char* key;      // "fun_tether_length"
    const char* label;    // what the launcher shows
    OptType type;
    int min, max, def, step;
    const char* unit;                   // "m", "%", "" (none)
    const char* const* choices;         // OptType::choice: max + 1 names for the values 0..max; else nullptr
};
struct Mode {
    const char* id;       // "tether"
    const char* key;      // "fun_tether"
    const char* title;
    const char* line;     // one plain sentence or two for the card
    std::uint8_t bit;
    std::uint8_t min_players, max_players;  // the host leaves a mode out of his rule while the session has more players than this
    bool top;             // the launcher's one large card
    std::uint32_t excludes;  // Mask bits of modes that cannot be on together with this one
    const Option* options;
    std::uint8_t option_count;
    const char* how = nullptr;  // the controls, for the card, where the game itself never explains them; nullptr: none
};

const Mode* Modes(std::size_t* count) noexcept;
const Mode* FindByBit(unsigned bit) noexcept;
// "fun_tether" (then *opt is nullptr) or "fun_tether_length". nullptr: no such key. `opt` may be null.
const Mode* FindByKey(std::string_view key, const Option** opt) noexcept;
// Into the option's range, then to its nearest step.
int ClampOption(const Option& o, int v) noexcept;

}  // namespace st::fun
