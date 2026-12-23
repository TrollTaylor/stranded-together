// Tests of the further players' gear rules (native/mod/extra_gear_rules.hpp): the distances, the nearest two and how they change, which
// items of a gear frame are drawn, the frame-cost budget.
#include <cmath>
#include <cstdio>

#include "extra_gear_rules.hpp"

using namespace st;
using namespace st::xgear;

namespace {
int g_fail = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                             \
        }                                                         \
    } while (0)

void TestTierOf() {
    CHECK(TierOf(30, Tier::none) == Tier::full && TierOf(30.1, Tier::none) == Tier::pack);
    CHECK(TierOf(34, Tier::full) == Tier::full && TierOf(35.1, Tier::full) == Tier::pack);
    CHECK(TierOf(34, Tier::pack) == Tier::pack);  // on the way in everything comes at 30 m
    CHECK(TierOf(60, Tier::none) == Tier::pack && TierOf(60.1, Tier::none) == Tier::none);
    CHECK(TierOf(64, Tier::pack) == Tier::pack && TierOf(64, Tier::full) == Tier::pack && TierOf(65.1, Tier::pack) == Tier::none);
    CHECK(TierOf(1e9, Tier::full) == Tier::none);
}

void TestLevelCap() {
    CHECK(LevelCap(3, 0) == Tier::full && LevelCap(3, 1) == Tier::full);
    CHECK(LevelCap(2, 0) == Tier::full && LevelCap(2, 1) == Tier::pack);
    CHECK(LevelCap(1, 0) == Tier::pack && LevelCap(1, 1) == Tier::pack);
    CHECK(LevelCap(0, 0) == Tier::pack && LevelCap(0, 1) == Tier::none);
    for (int l = 0; l <= kTopLevel; ++l) CHECK(LevelCap(l, 2) == Tier::none);
}

struct Sim {
    Tiers t;
    Near in[players::kMaxPlayers];
    double now = 1000;
    int level = kTopLevel;
    void Set(unsigned p, double d) { in[p].body = true, in[p].dist_m = d; }
    void Run(double ms) {
        for (double e = now + ms; now < e; now += 20) {
            t.Step(in, level, now);
            CHECK(t.Drawn() <= kGearPlayers);
        }
    }
};

void TestTiers() {
    Sim s;
    s.Run(3000);
    CHECK(s.t.Drawn() == 0);
    s.Set(2, 10);
    s.Run(900);
    CHECK(s.t.Of(2) == Tier::none);  // held for a second
    s.Run(300);
    CHECK(s.t.Of(2) == Tier::full);
    s.Set(3, 40);
    s.Set(5, 50);
    s.Run(1500);
    CHECK(s.t.Of(3) == Tier::pack && s.t.Of(5) == Tier::none && s.t.Drawn() == 2);
    // not enough nearer: the one who has it keeps it
    s.Set(5, 36);
    s.Run(3000);
    CHECK(s.t.Of(3) == Tier::pack && s.t.Of(5) == Tier::none);
    // more than 5 m nearer: she takes over
    s.Set(5, 34);
    s.Run(1500);
    CHECK(s.t.Of(3) == Tier::none && s.t.Of(5) == Tier::pack);
    // a moment nearer changes nothing
    s.Set(3, 5);
    s.Run(500);
    s.Set(3, 60);
    s.Run(2000);
    CHECK(s.t.Of(5) == Tier::pack && s.t.Of(3) == Tier::none);
    // her body goes: nothing at once, and the next one gets the place
    s.in[2].body = false;
    s.t.Step(s.in, s.level, s.now);
    CHECK(s.t.Of(2) == Tier::none);
    s.Run(1500);
    CHECK(s.t.Of(5) == Tier::pack && s.t.Of(3) == Tier::pack);
    // nobody but the nearest two, whoever else is about
    Sim all;
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) all.Set(p, 3.0 * p);
    all.Run(5000);
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) CHECK((all.t.Of(p) == Tier::full) == (p <= 2) && (p <= 2 || all.t.Of(p) == Tier::none));
    CHECK(all.t.Of(99) == Tier::none);
}

void TestTiersLevel() {
    Sim s;
    s.Set(1, 20);
    s.Set(4, 10);
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::full && s.t.Of(4) == Tier::full);
    s.level = 2;
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::pack && s.t.Of(4) == Tier::full);
    // the two change places only when one is 5 m nearer than the other
    s.Set(1, 7);
    s.Run(3000);
    CHECK(s.t.Of(1) == Tier::pack && s.t.Of(4) == Tier::full);
    s.Set(1, 4);
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::full && s.t.Of(4) == Tier::pack);
    s.level = 1;
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::pack && s.t.Of(4) == Tier::pack);
    s.level = 0;
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::pack && s.t.Of(4) == Tier::none);
    s.level = 3;
    s.Run(1500);
    CHECK(s.t.Of(1) == Tier::full && s.t.Of(4) == Tier::full);
}

wire::GearItem Item(wire::GearKind k, std::uint8_t parent = wire::kGearNoParent) {
    wire::GearItem it;
    it.kind = k;
    it.parent = parent;
    it.joint = 4;
    return it;
}
void Add(wire::GearFrame& f, const wire::GearItem& it) { f.items[f.count++] = it; }

void TestPlan() {
    using K = wire::GearKind;
    wire::GearFrame f;
    bool can[wire::kMaxGearItems];
    for (bool& c : can) c = true;
    CHECK(MakePlan(f, Tier::full, can).n == 0);
    Add(f, Item(K::entity));       // 0: loose on her
    Add(f, Item(K::backpack));     // 1
    Add(f, Item(K::weapon));       // 2: never drawn (can = false)
    Add(f, Item(K::cargo, 1));     // 3
    Add(f, Item(K::entity, 1));    // 4: on the backpack, no prop here
    Add(f, Item(K::entity, 4));    // 5: hangs on 4
    Add(f, Item(K::cargo));        // 6: at the hip
    can[2] = can[4] = false;
    CHECK(MakePlan(f, Tier::none, can).n == 0);
    const Plan a = MakePlan(f, Tier::full, can);
    CHECK(a.n == 6 && a.props == 5 && a.left_out == 0);
    const unsigned items[6] = {0, 1, 3, 4, 5, 6};
    const int parents[6] = {-1, -1, 1, 1, 3, -1};
    for (unsigned i = 0; i < 6; ++i) CHECK(a.item[i] == items[i] && a.parent[i] == parents[i] && a.draw[i] == (items[i] != 4) && a.parent[i] < static_cast<int>(i));
    const Plan b = MakePlan(f, Tier::pack, can);
    CHECK(b.n == 1 && b.props == 1 && b.item[0] == 1 && b.parent[0] == -1 && b.draw[0]);
    can[1] = false;  // no backpack prop: what hangs on it still hangs on its place
    const Plan c = MakePlan(f, Tier::full, can);
    CHECK(c.n == 6 && c.props == 4 && !c.draw[1]);
    CHECK(MakePlan(f, Tier::pack, can).n == 0);
    can[1] = true;
    CHECK(Rank(f, 0) == 3 && Rank(f, 1) == 0 && Rank(f, 3) == 1 && Rank(f, 5) == 2 && Rank(f, 6) == 1);
}

// too many: the loose things go first, then what hangs on the backpack, then cargo; the backpack never
void TestPlanCap() {
    using K = wire::GearKind;
    wire::GearFrame f;
    bool can[wire::kMaxGearItems];
    for (bool& c : can) c = true;
    for (unsigned i = 0; i < 10; ++i) Add(f, Item(K::entity));  // 0-9 loose
    Add(f, Item(K::backpack));                                  // 10
    for (unsigned i = 0; i < 25; ++i) Add(f, Item(K::entity, 10));
    for (unsigned i = 0; i < 20; ++i) Add(f, Item(K::cargo, 10));
    CHECK(f.count == wire::kMaxGearItems);
    const Plan p = MakePlan(f, Tier::full, can);
    CHECK(p.props == kMaxProps && p.n == kMaxProps && p.left_out == 56 - kMaxProps);
    unsigned pack = 0, cargo = 0, on = 0, loose = 0;
    for (unsigned i = 0; i < p.n; ++i) {
        const unsigned r = Rank(f, p.item[i]);
        ++(r == 0 ? pack : r == 1 ? cargo : r == 2 ? on : loose);
        CHECK(p.parent[i] < static_cast<int>(i));
    }
    CHECK(pack == 1 && cargo == 20 && on == 3 && loose == 0);
    static_assert(kMaxProps * kGearPlayers <= 64);  // real_body.cpp g_prop_freq_x
    // a parent that is no earlier item (never from DecodeGear): left out, no endless walk
    wire::GearFrame bad;
    Add(bad, Item(K::cargo, 0));
    Add(bad, Item(K::cargo, 2));
    Add(bad, Item(K::cargo, 1));
    CHECK(MakePlan(bad, Tier::full, can).n == 0);
}

struct Cost {
    Budget b;
    double now = 0;
    int changes = 0;
    void Run(double s, double us) {
        for (double e = now + s * 1000; now < e; now += 16) {
            b.Add(us);
            changes += b.Step(now);
        }
    }
};

void TestBudget() {
    Cost c;
    c.Run(60, 100);
    CHECK(c.b.level() == kTopLevel && c.changes == 0 && std::fabs(c.b.mean_us() - 100) < 1);
    CHECK(std::fabs(c.b.TakeMaxUs() - 100) < 1 && c.b.TakeMaxUs() == 0);
    c.Run(2.1, 700);
    c.Run(2.1, 700);
    CHECK(c.b.level() < kTopLevel);
    c.Run(20, 700);
    CHECK(c.b.level() == 0);  // never under 0
    c.Run(20, 100);
    CHECK(c.b.level() == 0);
    c.Run(20, 100);
    CHECK(c.b.level() == 1);
    c.Run(40, 400);  // between the two marks: no change either way
    CHECK(c.b.level() == 1);
    // a level that was wrong: the next wait is longer
    c.Run(36, 100);
    CHECK(c.b.level() == 2);
    c.Run(5, 700);
    CHECK(c.b.level() <= 1);
    const int low = c.b.level();
    c.Run(50, 100);
    CHECK(c.b.level() == low);
    c.Run(20, 100);
    CHECK(c.b.level() == low + 1);
    // few frames say nothing
    Budget f;
    f.Step(0);
    for (int i = 0; i < 5; ++i) f.Add(9000);
    CHECK(!f.Step(2100) && f.level() == kTopLevel);
}
}  // namespace

int main() {
    TestTierOf();
    TestLevelCap();
    TestTiers();
    TestTiersLevel();
    TestPlan();
    TestPlanCap();
    TestBudget();
    if (g_fail) return std::printf("%d failure(s)\n", g_fail), 1;
    std::printf("extra gear rules: all passed\n");
    return 0;
}
