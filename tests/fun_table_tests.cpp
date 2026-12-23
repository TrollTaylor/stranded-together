// The Fun modes' table (native/mod/fun_table.hpp), which the mod and the launcher share: every key and bit once, the texts fit their
// card, the defaults lie in their ranges, one large card. No game.
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "fun_table.hpp"

using namespace st::fun;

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

// Plain ASCII, no em dash and no second space: the launcher's font and the game's info log both show it.
bool Plain(const char* s) {
    if (!s || !*s) return false;
    for (const char* p = s; *p; ++p)
        if (*p < 0x20 || *p > 0x7E || (p[0] == ' ' && p[1] == ' ')) return false;
    return true;
}

void TestRows() {
    std::size_t n = 0;
    const Mode* const m = Modes(&n);
    CHECK(n == 5 && n == kBitCount - 1  /* bit 1 has no row */);
    static_assert(kBitTether == 0 && kBitBigHead == 1 && kBitBonk == 2 && kBitSpeed == 3 && kBitPain == 4 && kBitMoon == 5, "the wire's bits");
    std::set<std::string> ids, keys;
    std::uint32_t bits = 0;
    unsigned top = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const Mode& r = m[i];
        CHECK(ids.insert(r.id).second && keys.insert(r.key).second);
        CHECK(std::string(r.key) == std::string("fun_") + r.id);
        CHECK(r.bit < 32 && !(bits & Mask(r.bit)));
        bits |= Mask(r.bit);
        CHECK(Plain(r.title) && std::strlen(r.title) <= 32);
        CHECK(Plain(r.line) && std::strlen(r.line) <= 90);
        CHECK(!r.how || (Plain(r.how) && std::strlen(r.how) <= 180));  // two short lines on the large card
        CHECK(r.min_players == 2 && r.max_players >= r.min_players && r.max_players <= 8);
        CHECK(!(r.excludes & Mask(r.bit)) && !(r.excludes & ~kAllModes));
        CHECK((r.options != nullptr) == (r.option_count != 0));
        top += r.top ? 1 : 0;
        for (unsigned k = 0; k < r.option_count; ++k) {
            const Option& o = r.options[k];
            CHECK(keys.insert(o.key).second);
            CHECK(std::string(o.key).rfind(std::string(r.key) + "_", 0) == 0);
            CHECK(Plain(o.label) && std::strlen(o.label) <= 40);
            CHECK(o.min < o.max && o.def >= o.min && o.def <= o.max && o.step >= 1);
            CHECK((o.max - o.min) % o.step == 0 && (o.def - o.min) % o.step == 0);  // a slider reaches its end and starts on a step
            CHECK(ClampOption(o, o.def) == o.def);
            CHECK(o.unit != nullptr);
            CHECK((o.type == OptType::choice) == (o.choices != nullptr));
            if (o.type == OptType::toggle) CHECK(o.min == 0 && o.max == 1);
            if (o.type == OptType::choice) {
                CHECK(o.min == 0);
                for (int c = 0; c <= o.max; ++c) CHECK(Plain(o.choices[c]));
            }
        }
    }
    CHECK(bits == kAllModes);
    CHECK(top == 1 && m[0].top && m[0].bit == kBitTether);
    CHECK(m[0].how && std::strstr(m[0].how, "both triggers"));  // nothing in the game says how to brace on the rope
}

void TestFind() {
    const Option* o = nullptr;
    const Mode* m = FindByKey("fun_tether", &o);
    CHECK(m && m->bit == kBitTether && !o);
    m = FindByKey("fun_tether_length", &o);
    CHECK(m && m->bit == kBitTether && o && o->min == 3 && o->max == 15 && o->def == 6);
    m = FindByKey("fun_moon_gravity", nullptr);
    CHECK(m && m->bit == kBitMoon);
    for (const char* bad : {"", "fun_", "fun_tether_", "fun_tether_len", "fun_hey", "fun_switch", "fun_tag", "fun_roulette", "fun_bighead", "fun_bighead_size", "fun_expected", "tether", "FUN_TETHER"}) {
        o = reinterpret_cast<const Option*>(1);
        CHECK(!FindByKey(bad, &o) && !o);
    }
    for (unsigned b = 0; b < kBitCount; ++b) CHECK(b == kBitBigHead ? !FindByBit(b) : FindByBit(b) && FindByBit(b)->bit == b);
    CHECK(!(kAllModes & Mask(kBitBigHead)) && !FindByBit(kBitCount) && !FindByBit(31) && Mask(32) == 0);
}

void TestClamp() {
    const Option* o = nullptr;
    FindByKey("fun_speed_pace", &o);  // 60..140 step 10
    CHECK(o && ClampOption(*o, 0) == 60 && ClampOption(*o, -5) == 60 && ClampOption(*o, 999) == 140 && ClampOption(*o, 100) == 100);
    CHECK(ClampOption(*o, 64) == 60 && ClampOption(*o, 65) == 70 && ClampOption(*o, 139) == 140);
    FindByKey("fun_tether_length", &o);  // step 1
    CHECK(o && ClampOption(*o, 2) == 3 && ClampOption(*o, 7) == 7 && ClampOption(*o, 16) == 15);
}
}  // namespace

int main() {
    TestRows();
    TestFind();
    TestClamp();
    std::printf("fun_table_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
