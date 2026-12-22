// Catcher fights after a capture, the pure part (native/mod/bt_catlink_rules.hpp; round 46 M12 G105). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "boss_share_rules.hpp"
#include "bt_catlink_rules.hpp"

using namespace st::btrules::catlink;
namespace B = st::boss;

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

Cat C(std::uint32_t key, std::uint8_t class1, double x, double y, double z) {
    Cat c;
    c.key = key, c.class1 = class1, c.active = true, c.pos_ok = true;
    c.pos[0] = x, c.pos[1] = y, c.pos[2] = z;
    c.hp = 100;
    return c;
}

void TestClasses() {
    CHECK(BossClassOf(2) == B::Class::quad);
    CHECK(BossClassOf(1) == B::Class::catcher_base && BossClassOf(3) == B::Class::catcher_base && BossClassOf(0) == B::Class::catcher_base);
    CHECK(TakesClass(B::Class::quad) && TakesClass(B::Class::catcher_base));
    CHECK(!TakesClass(B::Class::cliff) && !TakesClass(B::Class::higgs) && !TakesClass(B::Class::none));
    CHECK(TakesClass(B::Class::titan));  // round 47 (M13 G108): the Titan link answers BHT1 class titan
    CHECK(st::bshare::ProfileOf(B::Class::titan) == nullptr);  // boss_share never applies it as a mirror
    // boss_share has no profile for them (its drain hands them over; a profile would make it apply them as a mirror class)
    CHECK(st::bshare::ProfileOf(B::Class::quad) == nullptr && st::bshare::ProfileOf(B::Class::catcher_base) == nullptr);
    // the BHT1 codec carries them (IsBoss)
    st::bshare::Bht h;
    h.cls = B::Class::quad, h.actor_id = 0xE001, h.hit_seq = 1, h.kind = 4, h.flags = st::bshare::kBhtMeasured, h.amount = 5;
    std::uint8_t b[st::bshare::kBhtSize];
    st::bshare::Bht g;
    CHECK(st::bshare::EncodeBht(h, b, sizeof(b)) == st::bshare::kBhtSize && st::bshare::DecodeBht(b, sizeof(b), g));
    CHECK(g.cls == B::Class::quad && g.actor_id == 0xE001 && g.amount == 5.0f && (g.flags & st::bshare::kBhtMeasured));
    // the result bytes line up with bshare::HitR
    using st::bshare::HitR;
    CHECK(HitRByte(HostR::applied) == static_cast<std::uint8_t>(HitR::applied));
    CHECK(HitRByte(HostR::off) == static_cast<std::uint8_t>(HitR::not_shared));
    CHECK(HitRByte(HostR::no_catcher) == static_cast<std::uint8_t>(HitR::wrong_id));
    CHECK(HitRByte(HostR::gone) == static_cast<std::uint8_t>(HitR::dead));
    CHECK(HitRByte(HostR::values) == static_cast<std::uint8_t>(HitR::values));
    CHECK(HitRByte(HostR::rate) == static_cast<std::uint8_t>(HitR::rate));
    CHECK(HitRByte(HostR::floor) == static_cast<std::uint8_t>(HitR::lethal));
    CHECK(HitRByte(HostR::failed) == static_cast<std::uint8_t>(HitR::failed));
    CHECK(HitRByte(HostR::test_off) == static_cast<std::uint8_t>(HitR::test_off));
    CHECK(HitRByte(HostR::not_measured) == static_cast<std::uint8_t>(HitR::kind));
    CHECK(HitRByte(HostR::dup) == static_cast<std::uint8_t>(HitR::no_change));
    for (unsigned i = 0; i < static_cast<unsigned>(HostR::count); ++i) CHECK(std::strlen(HostRText(static_cast<HostR>(i))) > 3);
}

void TestPair() {
    Pair p[8];
    // the b2 bring: both worlds number E001..E003; the keys coincide but the places are swapped (design35b X1): paired by place
    Cat host[3] = {C(0xE001, 2, 0, 0, 0), C(0xE002, 2, 30, 0, 0), C(0xE003, 2, 60, 0, 0)};
    Cat her[3] = {C(0xE001, 2, 61, 0, 0), C(0xE002, 2, 31, 0, 0), C(0xE003, 2, 1, 0, 0)};
    int n = PairCatchers(host, 3, her, 3, p, 8);
    CHECK(n == 3);
    CHECK(FindHost(p, n, 0xE001) >= 0 && p[FindHost(p, n, 0xE001)].her_key == 0xE003);
    CHECK(FindHost(p, n, 0xE002) >= 0 && p[FindHost(p, n, 0xE002)].her_key == 0xE002);
    CHECK(FindHost(p, n, 0xE003) >= 0 && p[FindHost(p, n, 0xE003)].her_key == 0xE001);
    CHECK(FindHer(p, n, 0xE003) == FindHost(p, n, 0xE001));
    for (int i = 0; i < n; ++i) CHECK(std::fabs(p[i].dist_m - 1.0) < 1e-9);
    // the same place for all three (the bring's records start at one point [P]): one to one, ties by key
    Cat hs[3] = {C(0xE003, 2, 5, 5, 5), C(0xE001, 2, 5, 5, 5), C(0xE002, 2, 5, 5, 5)};
    Cat gs[3] = {C(0xE002, 2, 5, 5, 5), C(0xE003, 2, 5, 5, 5), C(0xE001, 2, 5, 5, 5)};
    n = PairCatchers(hs, 3, gs, 3, p, 8);
    CHECK(n == 3 && p[0].host_key == 0xE001 && p[0].her_key == 0xE001 && p[1].host_key == 0xE002 && p[2].host_key == 0xE003);
    // the class must match; beyond 60 m none; inactive / unpositioned / key 0 / class 0 never
    Cat h1[1] = {C(0xE001, 2, 0, 0, 0)};
    Cat g1[1] = {C(0xE001, 1, 0, 0, 0)};
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    g1[0] = C(0xE001, 2, 60.5, 0, 0);
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    g1[0] = C(0xE001, 2, 59.5, 0, 0);
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 1 && p[0].class1 == 2);
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8, 50.0) == 0);
    g1[0].active = false;
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    g1[0] = C(0xE001, 2, 1, 0, 0), g1[0].pos_ok = false;
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    g1[0] = C(0, 2, 1, 0, 0);
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    g1[0] = C(0xE001, 0, 1, 0, 0);
    h1[0].class1 = 0;
    CHECK(PairCatchers(h1, 1, g1, 1, p, 8) == 0);
    // more on one side: the nearest ones pair, the rest stay unpaired
    Cat h2[2] = {C(0xE001, 2, 0, 0, 0), C(0xE002, 2, 40, 0, 0)};
    Cat g2[1] = {C(0xE005, 2, 35, 0, 0)};
    n = PairCatchers(h2, 2, g2, 1, p, 8);
    CHECK(n == 1 && p[0].host_key == 0xE002 && p[0].her_key == 0xE005 && std::fabs(p[0].dist_m - 5.0) < 1e-9);
    // greedy nearest first: (A,b) 2 m beats (A,a) 3 m even though B then pairs a at 10 m
    Cat h3[2] = {C(1, 2, 0, 0, 0), C(2, 2, 13, 0, 0)};
    Cat g3[2] = {C(10, 2, 3, 0, 0), C(11, 2, -2, 0, 0)};
    n = PairCatchers(h3, 2, g3, 2, p, 8);
    CHECK(n == 2 && p[0].host_key == 1 && p[0].her_key == 11 && p[1].host_key == 2 && p[1].her_key == 10);
    // at most kPairMax and cap; bad inputs
    Cat h5[5] = {C(1, 2, 0, 0, 0), C(2, 2, 100, 0, 0), C(3, 2, 200, 0, 0), C(4, 2, 300, 0, 0), C(5, 2, 400, 0, 0)};
    Cat g5[5] = {C(1, 2, 0, 1, 0), C(2, 2, 100, 1, 0), C(3, 2, 200, 1, 0), C(4, 2, 300, 1, 0), C(5, 2, 400, 1, 0)};
    CHECK(PairCatchers(h5, 5, g5, 5, p, 8) == kPairMax);
    CHECK(PairCatchers(h5, 5, g5, 5, p, 2) == 2);
    CHECK(PairCatchers(nullptr, 5, g5, 5, p, 8) == 0 && PairCatchers(h5, 0, g5, 5, p, 8) == 0 && PairCatchers(h5, 5, g5, 5, p, 0) == 0);
    Cat nanc = C(9, 2, NAN, 0, 0);
    CHECK(PairCatchers(&nanc, 1, &g5[0], 1, p, 8) == 0);
}

void TestKeep() {
    Pair prev[3], p[8];
    // run 20261206-054022: three Quads at one place in each world; a pair stays a pair while both records stay pairable
    Cat host[3] = {C(0xE001, 2, 0, 0, 0), C(0xE002, 2, 0, 0, 0), C(0xE003, 2, 0, 0, 0)};
    Cat her[3] = {C(0xE001, 2, 0, 0, 0), C(0xE002, 2, 0, 0, 0), C(0xE003, 2, 0, 0, 0)};
    int n = KeepPairs(nullptr, 0, host, 3, her, 3, prev, 3);
    CHECK(n == 3 && prev[0].host_key == 0xE001 && prev[0].her_key == 0xE001);
    // the places move by centimetres: the plain greedy rule would swap partners; KeepPairs does not
    host[0].pos[0] = 3.9, her[2].pos[0] = 3.9, her[0].pos[0] = 1.4;
    CHECK(PairCatchers(host, 3, her, 3, p, 8) == 3 && FindHost(p, 3, 0xE001) >= 0 && p[FindHost(p, 3, 0xE001)].her_key == 0xE003);
    n = KeepPairs(prev, 3, host, 3, her, 3, p, 8);
    CHECK(n == 3);
    for (int k = 0; k < 3; ++k) CHECK(FindHost(p, n, prev[k].host_key) >= 0 && p[FindHost(p, n, prev[k].host_key)].her_key == prev[k].her_key);
    CHECK(std::fabs(p[FindHost(p, n, 0xE001)].dist_m - 2.5) < 1e-9);
    // a kept pair goes when one side is gone or beyond 60 m; the freed records pair again by the greedy rule
    her[0].active = false;
    n = KeepPairs(prev, 3, host, 3, her, 3, p, 8);
    CHECK(n == 2 && FindHer(p, n, 0xE001) < 0 && FindHost(p, n, 0xE001) < 0);
    her[0].active = true, her[0].pos[0] = 100;
    n = KeepPairs(prev, 3, host, 3, her, 3, p, 8);
    CHECK(n == 2 && FindHer(p, n, 0xE001) < 0);
    // a new record of hers pairs with his free one
    Cat her4[4] = {C(0xE001, 2, 100, 0, 0), C(0xE002, 2, 0, 0, 0), C(0xE003, 2, 3.9, 0, 0), C(0xE004, 2, 4, 0, 0)};
    n = KeepPairs(prev, 3, host, 3, her4, 4, p, 8);
    CHECK(n == 3 && FindHost(p, n, 0xE001) >= 0 && p[FindHost(p, n, 0xE001)].her_key == 0xE004);
    // a previous pair whose classes no longer match is dropped; bad inputs
    host[1].class1 = 1;
    n = KeepPairs(prev, 3, host, 3, her, 3, p, 8);
    CHECK(FindHost(p, n, 0xE002) < 0);
    CHECK(KeepPairs(prev, 3, nullptr, 3, her, 3, p, 8) == 0 && KeepPairs(prev, 3, host, 3, her, 3, p, 0) == 0);
    CHECK(KeepPairs(prev, 3, host, 3, her, 3, p, 1) == 1);
}

void TestFollow() {
    CHECK(FollowLife(100, 100) == 100.0f);
    CHECK(FollowLife(85, 100) == 85.0f);
    CHECK(FollowLife(42.5f, 200) == 85.0f);
    CHECK(FollowLife(0.3f, 100) == 1.0f);     // never below 1: her copy never runs its own death
    CHECK(FollowLife(0, 100) == 1.0f);
    CHECK(FollowLife(130, 100) == 100.0f);
    CHECK(FollowLife(-1, 100) < 0 && FollowLife(NAN, 100) < 0 && FollowLife(50, 0) < 0 && FollowLife(50, NAN) < 0 && FollowLife(50, 2e6f) < 0);
    CHECK(FollowDue(100, 85) && FollowDue(85.6f, 85) && !FollowDue(85.4f, 85) && !FollowDue(85, 85));
    CHECK(!FollowDue(100, -1) && !FollowDue(NAN, 85));
}

void TestMeasure() {
    Measured m = Measure(100, 95);
    CHECK(m.why == MeasureWhy::ok && std::fabs(m.d - 5.0f) < 1e-5f);
    m = Measure(100, 0.01f);  // the apply's own floor: d 99.99, still alive
    CHECK(m.why == MeasureWhy::ok && m.d > 99.9f);
    CHECK(Measure(100, 100).why == MeasureWhy::none);
    CHECK(Measure(100, 99.9995f).why == MeasureWhy::none);
    CHECK(Measure(100, 0).why == MeasureWhy::one_shot && Measure(100, -3).why == MeasureWhy::one_shot);
    CHECK(Measure(0, 5).why == MeasureWhy::values && Measure(NAN, 5).why == MeasureWhy::values && Measure(100, NAN).why == MeasureWhy::values);
    CHECK(Measure(2e6f, 5).why == MeasureWhy::values);
    CHECK(Measure(100, 95).d > 0 && Measure(100, 100).d == 0);
    for (MeasureWhy w : {MeasureWhy::ok, MeasureWhy::none, MeasureWhy::one_shot, MeasureWhy::values}) CHECK(std::strlen(MeasureWhyText(w)) > 3);
}

HostIn Hin() {
    HostIn h;
    h.on = true, h.measured = true, h.test = false, h.tools = false, h.found = true, h.active = true;
    h.life = 100, h.max = 100, h.amount = 5, h.dup = false, h.rate_ok = true, h.lethal = false;
    return h;
}

void TestHost() {
    CHECK(HostGate(Hin()) == HostR::applied);
    HostIn h = Hin();
    h.on = false;
    CHECK(HostGate(h) == HostR::off);
    h = Hin(), h.dup = true;
    CHECK(HostGate(h) == HostR::dup);
    h = Hin(), h.measured = false;
    CHECK(HostGate(h) == HostR::not_measured);
    h = Hin(), h.test = true;
    CHECK(HostGate(h) == HostR::test_off);
    h.tools = true;
    CHECK(HostGate(h) == HostR::applied);
    h = Hin(), h.found = false;
    CHECK(HostGate(h) == HostR::no_catcher);
    h = Hin(), h.active = false;
    CHECK(HostGate(h) == HostR::gone);
    h = Hin(), h.life = NAN;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.max = 0;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.life = 150;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.amount = 0;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.amount = -2;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.amount = INFINITY;
    CHECK(HostGate(h) == HostR::values);
    h = Hin(), h.life = 1.0f;
    CHECK(HostGate(h) == HostR::floor);
    h.lethal = true;
    CHECK(HostGate(h) == HostR::applied);
    h.life = 0.01f;  // round 47 D2: with boss_hits_lethal=1 a catcher at 0.01 still takes a hit (its finish)
    CHECK(HostGate(h) == HostR::applied);
    h.life = 0.0f;  // dead already
    CHECK(HostGate(h) == HostR::floor);
    h = Hin(), h.rate_ok = false;
    CHECK(HostGate(h) == HostR::rate);
    // the cap: 25 points and a quarter of max
    CHECK(CapAmount(5, 100) == 5.0f && CapAmount(40, 100) == 25.0f && CapAmount(40, 60) == 15.0f && CapAmount(40, NAN) == 25.0f);
    CHECK(CapAmount(0, 100) < 0 && CapAmount(NAN, 100) < 0 && CapAmount(-1, 100) < 0);
    // the floor: a relayed hit never kills
    CHECK(HostApply(100, 5, false) == 95.0f && HostApply(3, 5, false) == 1.0f && HostApply(3, 5, true) == kFloorLethal);
    CHECK(HostApply(100, 25, false) == 75.0f);
    CHECK(Floor(false) == 1.0f && Floor(true) == kFloorLethal);
    // three test hits of 5 on a full catcher: 100 -> 85 (the two-game proof's numbers)
    float life = 100;
    for (int i = 0; i < 3; ++i) life = HostApply(life, CapAmount(5, 100), false);
    CHECK(std::fabs(life - 85.0f) < 1e-4f);
}

// Round 47 (M13 D2): her relayed hit may finish his catcher (boss_hits_lethal=1), through the game's own hit.
// Round 20: hers ends with his (catcher_end).
void TestHisEnd() {
    HisLife s;
    CHECK(!HisEnded(s, 0.0f, 0, false, 0) && s.zero_ms < 0);  // never seen alive: not an end
    CHECK(!HisEnded(s, 60.0f, 0, false, 100) && s.alive);
    CHECK(!HisEnded(s, 0.01f, 0, false, 200) && !HisEnded(s, 0.01f, 0, false, 5000));   // waiting for the finish: not an end
    CHECK(!HisEnded(s, 0.00001f, 0, false, 5100) && !HisEnded(s, -1.0f, 0, false, 5200) && s.zero_ms < 0);
    CHECK(!HisEnded(s, 0.0f, 0, false, 6000) && !HisEnded(s, 0.0f, 100, false, 6499) && HisEnded(s, 0.0f, 100, false, 6500));
    CHECK(!HisEnded(s, 5.0f, 0, false, 6600) && s.zero_ms < 0);  // up again: from the start
    CHECK(!HisEnded(s, 0.0f, 0, false, 7000) && !HisEnded(s, 0.0f, kEndFreshMs + 1, false, 9000) && s.zero_ms < 0);  // a stale record proves nothing
    CHECK(!HisEnded(s, 0.0f, -1, false, 9100) && !HisEnded(s, std::numeric_limits<float>::quiet_NaN(), 0, false, 9200));
    HisLife d;
    CHECK(HisEnded(d, -1.0f, 0, true, 0) && HisEnded(d, 0.01f, 9999, true, 0));  // his DEFEAT: at once
    // her side of it: 0x168, then the hematic grenade; a life of kEndLife is not over yet
    CHECK(FinishAttackOf(0, 0) == 0x168 && FinishAttackOf(0, 1) == 0x0E && kEndLife > 0);
    FinishIn f;
    f.present = f.active = true, f.life = kEndLife;
    CHECK(FinishNext(f) == FinishAct::deliver);
}
void TestFinish() {
    // the plan: boss_hits_lethal=0 never finishes (floor 1); =1 finishes at 0.01 or below
    HostPlan p = HostPlanOf(100, 25, false);
    CHECK(p.life == 75.0f && !p.finish);
    p = HostPlanOf(20, 25, false);
    CHECK(p.life == kFloorSafe && !p.finish);
    p = HostPlanOf(1.0f, 25, false);
    CHECK(p.life == kFloorSafe && !p.finish);
    p = HostPlanOf(100, 25, true);
    CHECK(p.life == 75.0f && !p.finish);
    p = HostPlanOf(25, 25, true);  // exactly to 0: a finish
    CHECK(p.life == kFloorLethal && p.finish);
    p = HostPlanOf(20, 25, true);
    CHECK(p.life == kFloorLethal && p.finish);
    p = HostPlanOf(25.005f, 25, true);  // to 0.005: below 0.01, a finish
    CHECK(p.life == kFloorLethal && p.finish);
    p = HostPlanOf(25.5f, 25, true);  // to 0.5: no finish
    CHECK(std::fabs(p.life - 0.5f) < 1e-4f && !p.finish);
    p = HostPlanOf(0.01f, 5, true);  // already at 0.01: a finish, nothing lower written
    CHECK(p.life == kFloorLethal && p.finish);
    p = HostPlanOf(0.004f, 5, true);  // below 0.01 (the game's own floor can never leave this; kept as read)
    CHECK(p.life == 0.004f && p.finish);
    CHECK(HostApply(20, 25, true) == kFloorLethal && HostApply(20, 25, false) == kFloorSafe);
    // four test hits of 25 on a full catcher with lethal: 75, 50, 25, then the finish (the two-game run's numbers)
    float life = 100;
    int finishes = 0;
    for (int i = 0; i < 4; ++i) {
        const HostPlan q = HostPlanOf(life, CapAmount(25, 100), true);
        life = q.life, finishes += q.finish ? 1 : 0;
    }
    CHECK(life == kFloorLethal && finishes == 1);
    // the gate: a finish on its way refuses the next hit (lethal only); a spent finish at 0.01 refuses; above 0.01 a new one may start
    HostIn h = Hin();
    h.lethal = true, h.finishing = true;
    CHECK(HostGate(h) == HostR::finishing);
    h.lethal = false;  // (never set without lethal; the plain gate then)
    CHECK(HostGate(h) == HostR::applied);
    h = Hin(), h.lethal = true, h.finish_spent = true, h.life = 0.01f;
    CHECK(HostGate(h) == HostR::finish_spent);
    h.life = 30.0f;
    CHECK(HostGate(h) == HostR::applied);
    h = Hin(), h.lethal = true, h.finishing = true, h.dup = true;  // a resend is a dup first
    CHECK(HostGate(h) == HostR::dup);
    h = Hin(), h.lethal = true, h.finishing = true, h.active = false;  // gone before the finish check
    CHECK(HostGate(h) == HostR::gone);
    CHECK(HitRByte(HostR::finishing) == 4 && HitRByte(HostR::finish_spent) == 11 && HitRByte(HostR::game_hit) == 0);
    CHECK(std::strstr(HostRText(HostR::finishing), "finish") != nullptr && std::strstr(HostRText(HostR::finish_spent), "his own hit") != nullptr);
    CHECK(std::strstr(HostRText(HostR::floor), "boss_hits_lethal=0") != nullptr);
    // the attack: hers first (a real hit's), then 0x168, 0x0E in turn; a test hit (attack 0) starts at 0x168
    CHECK(FinishAttackOf(0x0F, 0) == 0x0F && FinishAttackOf(0x0F, 1) == 0x168 && FinishAttackOf(0x0F, 2) == 0x0E && FinishAttackOf(0x0F, 3) == 0x168);
    CHECK(FinishAttackOf(0, 0) == 0x168 && FinishAttackOf(0, 1) == 0x0E && FinishAttackOf(0, 2) == 0x168);
    CHECK(FinishAttackOf(0x200, 0) == 0x168);  // out of the registry's range: not hers
    CHECK(HematicAttack(0x0E) && HematicAttack(0x10) && HematicAttack(0x168) && HematicAttack(0x16A) && !HematicAttack(0x11) && !HematicAttack(0x167) &&
          !HematicAttack(0));
    for (unsigned a = 0; a < 8; ++a) CHECK(FinishAttackOf(0, a) != 0);
    // the steps
    FinishIn f;
    f.present = true, f.active = true, f.life = 0.01f, f.tries = 0, f.now_ms = 1000, f.next_ms = 1000;
    CHECK(FinishNext(f) == FinishAct::deliver);
    f.tries = 1, f.next_ms = 2000;
    CHECK(FinishNext(f) == FinishAct::wait);
    f.now_ms = 2000;
    CHECK(FinishNext(f) == FinishAct::deliver);
    f.tries = kFinishTries;
    CHECK(FinishNext(f) == FinishAct::gave_up);
    f.life = 0.0f;  // the game ended it: done before anything else
    CHECK(FinishNext(f) == FinishAct::done);
    f.active = false;  // dead and already inactive with life 0: still done
    CHECK(FinishNext(f) == FinishAct::done);
    f.life = 0.01f;  // inactive (retreated / gone) without its life at 0: gone
    CHECK(FinishNext(f) == FinishAct::gone);
    f.present = false, f.life = 0.0f;  // the record (or its component) is not there: gone (its life is not this catcher's)
    CHECK(FinishNext(f) == FinishAct::gone);
    f = FinishIn{};
    f.present = true, f.active = true, f.life = NAN;  // unreadable life: not done
    CHECK(FinishNext(f) == FinishAct::deliver);
    CHECK(std::strcmp(FinishActName(FinishAct::gave_up), "gave_up") == 0 && std::strcmp(FinishActName(FinishAct::done), "done") == 0);
    // the Titan: only at its phase floor with lethal, at most one a second
    CHECK(TitanGameHitDue(true, TitanWhy::at_floor, 5000, 3000) && !TitanGameHitDue(true, TitanWhy::at_floor, 3500, 3000));
    CHECK(!TitanGameHitDue(false, TitanWhy::at_floor, 5000, 0) && !TitanGameHitDue(true, TitanWhy::ok, 5000, 0) && !TitanGameHitDue(true, TitanWhy::clamped, 5000, 0));
    CHECK(TitanGameHitDue(true, TitanWhy::at_floor, 0, -1e18));
}

void TestRings() {
    SeqRing r;
    CHECK(!r.Seen(1));
    r.Add(1);
    CHECK(r.Seen(1) && !r.Seen(2));
    for (std::uint32_t s = 2; s <= kSeqRing; ++s) r.Add(s);
    CHECK(r.Seen(1) && r.Seen(kSeqRing));
    r.Add(kSeqRing + 1);  // the oldest goes
    CHECK(!r.Seen(1) && r.Seen(2) && r.Seen(kSeqRing + 1));
    r.Clear();
    CHECK(!r.Seen(2) && r.n == 0);
    Rate q;
    for (unsigned i = 0; i < kHitsPerSecond; ++i) {
        CHECK(q.Ok(1000.0 + i));
        q.Note(1000.0 + i);
    }
    CHECK(!q.Ok(1500.0));
    CHECK(q.Ok(2000.0));  // the oldest is a second old
}

void TestRetreat() {
    CHECK(RetreatDue(false, true, true, false, false));   // his is gone: hers retreats
    CHECK(RetreatDue(true, false, true, false, false));   // the link dropped
    CHECK(!RetreatDue(true, true, true, false, false));   // both live
    CHECK(!RetreatDue(false, true, false, false, false)); // hers gone already
    CHECK(!RetreatDue(false, true, true, true, false));   // hers retreating already
    CHECK(!RetreatDue(false, true, true, false, true));   // sent once
}

void TestTarget() {
    Pair p[1];
    p[0].host_key = 0xE002, p[0].her_key = 0xE003;
    Cat host[3] = {C(0xE001, 2, 0, 0, 0), C(0xE002, 2, 100, 0, 0), C(0xE003, 2, 10, 0, 0)};
    const double me[3] = {9, 0, 0};
    CHECK(PickTarget(p, 1, host, 3, me, true) == 1);    // the pair's host key
    CHECK(PickTarget(p, 0, host, 3, me, true) == 2);    // else the nearest to her Sam
    host[2].active = false;
    CHECK(PickTarget(p, 0, host, 3, me, true) == 0);
    CHECK(PickTarget(p, 0, host, 0, me, true) == -1);
    CHECK(PickTarget(p, 0, host, 3, me, false) >= 0);
}

// ---- round 47 (M13 G106 / G107)
void TestTypes() {
    CHECK(BossClassOf(kClass1Titan) == B::Class::titan && BossClassOf(kClass1Octopus) == B::Class::catcher_base && BossClassOf(kClass1Whale) == B::Class::catcher_base &&
          BossClassOf(kClass1Ghost) == B::Class::catcher_base && BossClassOf(kClass1Quad) == B::Class::quad);
    CHECK(TakesClass(BossClassOf(kClass1Titan)) && !Linkable(kClass1Titan, kTypesAll));  // G108: answered, never paired
    for (std::uint8_t c = 1; c <= 5; ++c) {
        const TypeInfo* t = TypeOf(c);
        CHECK(t && t->class1 == c && t->cls == BossClassOf(c));
        CHECK(!t || ((t->body_path != nullptr) == ((TypeBit(c) & kTypesPuppet) != 0)));
        CHECK(!t || ((t->body_path != nullptr) == (t->body_guid != nullptr)));
        CHECK(!t || t->base_life == ((TypeBit(c) & kTypesLinkable) != 0));
    }
    CHECK(TypeOf(0) == nullptr && TypeOf(6) == nullptr && TypeOf(255) == nullptr);
    CHECK(TypeBit(0) == 0 && TypeBit(9) == 0 && TypeBit(2) == 4);
    // the default: the Quad and, since round 20, the Octopus (the two whose two-game pair runs passed)
    CHECK(kTypesDefault == (TypeBit(kClass1Quad) | TypeBit(kClass1Octopus)) && kTypesDefault == 0x6u);
    // an Octopus only with a host that takes hits on one (kCap3OctopusLink); the Quad as before
    CHECK(PairType(kClass1Octopus, kTypesDefault, true) && !PairType(kClass1Octopus, kTypesDefault, false) && PairType(kClass1Quad, kTypesDefault, false));
    CHECK(!PairType(kClass1Octopus, TypeBit(kClass1Quad), true) && !PairType(kClass1Whale, kTypesDefault, true));
    CHECK(Linkable(kClass1Quad, kTypesDefault) && Linkable(kClass1Octopus, kTypesDefault) && !Linkable(kClass1Whale, kTypesDefault));
    CHECK(!Linkable(kClass1Titan, kTypesAll) && Linkable(kClass1Ghost, kTypesAll) && Linkable(kClass1Whale, kTypesAll));
    CHECK(PuppetType(kClass1Quad, kTypesDefault) && !PuppetType(kClass1Titan, kTypesDefault) && PuppetType(kClass1Titan, kTypesAll));
    CHECK(!PuppetType(kClass1Whale, kTypesAll) && !PuppetType(kClass1Ghost, kTypesAll));
    CHECK(!Linkable(0, kTypesAll) && !PuppetType(0, kTypesAll));
    unsigned bad = 9;
    CHECK(ParseTypes("quad", &bad) == TypeBit(kClass1Quad) && bad == 0);
    CHECK(ParseTypes("Quad, OCTOPUS;whale ghost", &bad) == (TypeBit(2) | TypeBit(1) | TypeBit(3) | TypeBit(5)) && bad == 0);
    CHECK(ParseTypes("lion,octpus", &bad) == (TypeBit(2) | TypeBit(1)) && bad == 0);
    CHECK(ParseTypes("all", &bad) == kTypesAll && bad == 0);
    CHECK(ParseTypes("none", &bad) == 0 && bad == 0);
    CHECK(ParseTypes("", &bad) == 0 && bad == 0);
    CHECK(ParseTypes(nullptr, &bad) == 0 && bad == 0);
    CHECK(ParseTypes("quad,cliff,averyveryverylongword", &bad) == TypeBit(2) && bad == 2);
    char t[64];
    TypesText(TypeBit(2) | TypeBit(1), t, sizeof(t));
    CHECK(std::strcmp(t, "octopus,quad") == 0);
    TypesText(0, t, sizeof(t));
    CHECK(std::strcmp(t, "none") == 0);
    TypesText(kTypesAll, t, sizeof(t));
    CHECK(std::strcmp(t, "octopus,quad,whale,titan,ghost") == 0);
    CHECK(ParseTypes(t) == kTypesAll);
    char s[6];
    TypesText(kTypesAll, s, sizeof(s));
    CHECK(std::strlen(s) == 5);
    // the bodies: the cutscene catcher bodies read from the packfiles (DSControlledEntityResource GUIDs)
    CHECK(std::strcmp(TypeOf(kClass1Quad)->body_path, "ds/entities/cinematics/demo_ctq_main_def") == 0);
    CHECK(std::strcmp(TypeOf(kClass1Quad)->body_guid, "80a45cda-726e-fd40-ae8b-2de2d7112596") == 0);
}

void TestTypeGate() {
    HostIn h;
    h.on = true, h.measured = true, h.found = true, h.active = true, h.life = 100, h.max = 100, h.amount = 5;
    CHECK(HostGate(h) == HostR::applied);
    h.type_ok = false;
    CHECK(HostGate(h) == HostR::type_off && HitRByte(HostR::type_off) == 1);
    CHECK(std::strstr(HostRText(HostR::type_off), "catcher_link_types") != nullptr);
    h.found = false;
    CHECK(HostGate(h) == HostR::no_catcher);  // an unknown key is named first
}

void TestCensusLife() {
    // the Quad: the base component
    CensusLife c = CensusLifeOf(kClass1Quad, true, 85, 100, false, 0, 0, 85);
    CHECK(c.health == 85.0f && c.max == 100.0f && std::strcmp(c.src, "base +0x13C") == 0);
    // no base component: the record's percent
    c = CensusLifeOf(kClass1Whale, false, -1, -1, false, 0, 0, 60);
    CHECK(c.health == 60.0f && c.max == 100.0f && std::strcmp(c.src, "record +0xF4 %") == 0);
    // the Titan: its damage component first, then the base, then the record
    c = CensusLifeOf(kClass1Titan, true, 100, 100, true, 30000, 40000, 75);
    CHECK(c.health == 30000.0f && c.max == 40000.0f);
    c = CensusLifeOf(kClass1Titan, true, 100, 100, false, 0, 0, 75);
    CHECK(c.health == 100.0f && c.max == 100.0f);
    // a bad base value falls through
    c = CensusLifeOf(kClass1Quad, true, NAN, 100, false, 0, 0, 50);
    CHECK(c.health == 50.0f);
    c = CensusLifeOf(kClass1Quad, true, 150, 100, false, 0, 0, -1);
    CHECK(c.health < 0 && c.max < 0 && std::strcmp(c.src, "none") == 0);
    c = CensusLifeOf(kClass1Quad, true, 50, 0, false, 0, 0, 200);
    CHECK(c.health < 0);
    CHECK(LifeOk(0, 100) && LifeOk(100, 100) && !LifeOk(-1, 100) && !LifeOk(1, 0) && !LifeOk(1, 2e6f) && !LifeOk(INFINITY, 100));
}

void TestLinkMode() {
    CHECK(LinkModeOf(true, true, true) == LinkMode::pair);
    CHECK(LinkModeOf(false, true, true) == LinkMode::puppet);
    CHECK(LinkModeOf(false, false, true) == LinkMode::local);
    CHECK(LinkModeOf(false, false, false) == LinkMode::host_only);
    CHECK(std::strcmp(LinkModeName(LinkMode::puppet), "puppet") == 0 && std::strcmp(LinkModeName(LinkMode::host_only), "host_only") == 0);
    const Cat h = C(0xE001, 2, 0, 0, 0);
    Cat g[2] = {C(0xE001, 2, 70, 0, 0), C(0xE002, 1, 5, 0, 0)};
    CHECK(!HersNear(h, g, 2));  // the same key is not the same catcher; the Octopus is another class
    g[0].pos[0] = 50;
    CHECK(HersNear(h, g, 2));
    g[0].active = false;
    CHECK(!HersNear(h, g, 2));
    CHECK(!HersNear(h, nullptr, 0));
}

// Round 47 F0 (review lesson 10): his catcher places are compared with hers only in the same area.
void TestArea() {
    CHECK(AreaMatchOf(5, 5, 5) == AreaMatch::same);
    CHECK(AreaMatchOf(5, 5, -1) == AreaMatch::same && AreaMatchOf(5, -1, 5) == AreaMatch::same);
    CHECK(AreaMatchOf(5, 7, -1) == AreaMatch::differ && AreaMatchOf(5, -1, 7) == AreaMatch::differ);
    CHECK(AreaMatchOf(5, 5, 7) == AreaMatch::differ);  // either source naming another area wins
    CHECK(AreaMatchOf(5, -1, -1) == AreaMatch::unknown && AreaMatchOf(5, 0xFFFF, 0xFFFF) == AreaMatch::unknown);
    CHECK(AreaMatchOf(-1, 5, 5) == AreaMatch::unknown && AreaMatchOf(0xFFFF, 5, 5) == AreaMatch::unknown);
    CHECK(AreaMatchOf(0, 0, -1) == AreaMatch::same);  // area 0 is a real area
    CHECK(PlacesComparable(AreaMatch::same) && !PlacesComparable(AreaMatch::differ) && !PlacesComparable(AreaMatch::unknown));
    CHECK(std::strstr(AreaMatchText(AreaMatch::differ), "another area") != nullptr);
    // the same places: a puppet and a pair only in the same area
    const double me[3] = {0, 0, 0};
    Cat host[3] = {C(0xE001, 2, 177, 0, 0), C(0xE002, 2, 177, 0.5, 0), C(0xE003, 2, 177, 0, 0.5)};
    int out[4] = {-1, -1, -1, -1};
    CHECK(PickPuppetsIn(AreaMatch::same, host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 1);
    CHECK(PickPuppetsIn(AreaMatch::differ, host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 0);
    CHECK(PickPuppetsIn(AreaMatch::unknown, host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 0);
    const std::uint32_t prev_key[1] = {0xE001};
    CHECK(PickPuppetsIn(AreaMatch::differ, host, 3, nullptr, 0, nullptr, 0, prev_key, 1, me, true, kTypesDefault, out, 4) == 0);  // not sticky
    Cat her[1] = {C(0xE00A, 2, 180, 0, 0)};
    Pair p[4];
    CHECK(KeepPairsIn(AreaMatch::same, nullptr, 0, host, 3, her, 1, p, 4) == 1);
    Pair prev[1] = {p[0]};
    CHECK(KeepPairsIn(AreaMatch::same, prev, 1, host, 3, her, 1, p, 4) == 1);
    CHECK(KeepPairsIn(AreaMatch::differ, prev, 1, host, 3, her, 1, p, 4) == 0);  // the held pair ends too
    CHECK(KeepPairsIn(AreaMatch::unknown, nullptr, 0, host, 3, her, 1, p, 4) == 0);
}

void TestPuppets() {
    const double me[3] = {0, 0, 0};
    // a bring: three Quads at one place 177 m away; she has none: one body for the cluster
    Cat host[4] = {C(0xE001, 2, 177, 0, 0), C(0xE002, 2, 177, 0.5, 0), C(0xE003, 2, 177, 0, 0.5), C(0xE004, 1, 0, 250, 0)};
    int out[4] = {-1, -1, -1, -1};
    int n = PickPuppets(host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4);
    CHECK(n == 1 && out[0] == 0);
    // the Octopus too once its type is in the mask (two bodies at most; nearest first)
    n = PickPuppets(host, 4, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesAll, out, 4);
    CHECK(n == 2 && out[0] == 0 && out[1] == 3);
    // the default draws no Octopus (its body was never seen in a run: catcher_puppet=2), though it is linked
    CHECK(PuppetMask(kTypesDefault, 1) == TypeBit(kClass1Quad) && PuppetMask(kTypesDefault, 2) == kTypesDefault && PuppetMask(kTypesAll, 0) == 0);
    n = PickPuppets(host + 3, 1, nullptr, 0, nullptr, 0, nullptr, 0, me, true, PuppetMask(kTypesDefault, 1), out, 4);
    CHECK(n == 0);
    // her Sam too far (300 m), unless it is already up (350 m)
    const double far[3] = {177 + 320, 0, 0};
    CHECK(PickPuppets(host, 3, nullptr, 0, nullptr, 0, nullptr, 0, far, true, kTypesDefault, out, 4) == 0);
    const std::uint32_t prev[1] = {0xE002};
    n = PickPuppets(host, 3, nullptr, 0, nullptr, 0, prev, 1, far, true, kTypesDefault, out, 4);
    CHECK(n == 1 && out[0] == 1);  // sticky: the key already up keeps it
    const double gone[3] = {177 + 360, 0, 0};
    CHECK(PickPuppets(host, 3, nullptr, 0, nullptr, 0, prev, 1, gone, true, kTypesDefault, out, 4) == 0);
    // her Sam unknown: nothing
    CHECK(PickPuppets(host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, false, kTypesDefault, out, 4) == 0);
    // she has one of that class within 60 m: she pairs or fights her own (no body)
    Cat her[1] = {C(0xE001, 2, 200, 0, 0)};
    CHECK(PickPuppets(host, 3, her, 1, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 0);
    her[0].class1 = 1;  // an Octopus of hers does not stand for his Quads
    CHECK(PickPuppets(host, 3, her, 1, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 1);
    // a paired one: no body
    Pair p[1];
    p[0].host_key = 0xE001, p[0].her_key = 0xE009;
    n = PickPuppets(host, 1, nullptr, 0, p, 1, nullptr, 0, me, true, kTypesDefault, out, 4);
    CHECK(n == 0);
    n = PickPuppets(host, 3, nullptr, 0, p, 1, nullptr, 0, me, true, kTypesDefault, out, 4);
    CHECK(n == 1 && out[0] == 1);  // the next of the cluster
    // a gone or unplaced one: no body; cap 0: none
    host[0].active = false, host[1].active = false, host[2].pos_ok = false;
    CHECK(PickPuppets(host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 0);
    CHECK(PickPuppets(host, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 0) == 0);
    CHECK(PickPuppets(nullptr, 3, nullptr, 0, nullptr, 0, nullptr, 0, me, true, kTypesDefault, out, 4) == 0);
}

void TestFace() {
    float r[3][3];
    const double a[3] = {0, 0, 0}, north[3] = {0, 10, 5}, east[3] = {10, 0, 0};
    FaceRows(a, north, r);
    CHECK(std::fabs(r[1][0]) < 1e-6f && std::fabs(r[1][1] - 1) < 1e-6f && r[2][2] == 1.0f);
    FaceRows(a, east, r);
    CHECK(std::fabs(r[1][0] - 1) < 1e-6f && std::fabs(r[1][1]) < 1e-6f && std::fabs(r[0][1] + 1) < 1e-6f);
    // orthonormal: right x forward = up
    const double d[3] = {3, -4, 0};
    FaceRows(a, d, r);
    const float cz = r[0][0] * r[1][1] - r[0][1] * r[1][0];
    CHECK(std::fabs(cz - 1.0f) < 1e-5f);
    FaceRows(a, a, r);  // one place: the identity
    CHECK(r[0][0] == 1.0f && r[1][1] == 1.0f && r[2][2] == 1.0f && r[0][1] == 0.0f);
}

// Round 47 (M13 G108): the Titan link.
void TestTitan() {
    // the gate: "titan" in catcher_link_types (not the default)
    CHECK(!TitanTakes(kClass1Titan, kTypesDefault) && TitanTakes(kClass1Titan, ParseTypes("quad,titan")) && TitanTakes(kClass1Titan, kTypesAll));
    CHECK(!TitanTakes(kClass1Quad, ParseTypes("titan")) && !Linkable(kClass1Titan, ParseTypes("titan")));
    CHECK(HostTakesType(kClass1Quad, kTypesDefault) && !HostTakesType(kClass1Titan, kTypesDefault) && HostTakesType(kClass1Titan, ParseTypes("titan")));
    CHECK(!HostTakesType(kClass1Whale, kTypesDefault) && HostTakesType(kClass1Whale, ParseTypes("whale")));
    // the puppet draws it with titan in the mask (the body exists)
    CHECK(PuppetType(kClass1Titan, ParseTypes("titan")) && !PuppetType(kClass1Titan, kTypesDefault));
    // a three-phase table: 1.0-0.66, 0.66-0.33, 0.33-0 (the first match wins at a shared edge)
    TitanPhases t;
    t.n = 3;
    t.lo[0] = 0.66f, t.hi[0] = 1.0f, t.lo[1] = 0.33f, t.hi[1] = 0.66f, t.lo[2] = 0.0f, t.hi[2] = 0.33f;
    CHECK(TitanPhasesOk(t));
    CHECK(TitanPhaseOf(1.0f, t) == 0 && TitanPhaseOf(0.7f, t) == 0 && TitanPhaseOf(0.66f, t) == 0 && TitanPhaseOf(0.5f, t) == 1 && TitanPhaseOf(0.0f, t) == 2);
    CHECK(TitanPhaseOf(-1.0f, t) == -1);
    CHECK(TitanRatio(5000, 10000) == 0.5f && TitanRatio(20000, 10000) == 1.0f && TitanRatio(-5, 10000) == 0.0f && TitanRatio(1, 0) == -1.0f);
    // inside a phase: life - d
    TitanNew n = TitanHostApply(10000, 10000, 25, false, t);
    CHECK(n.why == TitanWhy::ok && n.life == 9975.0f && n.phase == 0 && std::fabs(n.floor - 6700.0f) < 0.5f);
    // a hit that would cross into phase 1: held at the phase floor lo x max + 100 (the game's strict path)
    n = TitanHostApply(6710, 10000, 25, false, t);
    CHECK(n.why == TitanWhy::ok && std::fabs(n.life - 6685.0f) < 0.5f);  // 0.6685 is still phase 0 (lo 0.66): no crossing
    n = TitanHostApply(6610, 10000, 25, false, t);  // 0.661 -> 0.6585: phase 0 -> 1: held at min(6700, 6610) = 6610: nothing
    CHECK(n.why == TitanWhy::at_floor && n.life == 6610.0f);
    n = TitanHostApply(6800, 10000, 500, false, t);  // 0.68 -> 0.63: held at 6700
    CHECK(n.why == TitanWhy::clamped && std::fabs(n.life - 6700.0f) < 0.5f && n.phase == 0);
    n = TitanHostApply(5000, 10000, 2000, false, t);  // phase 1 -> 2: held at 0.33 x 10000 + 100 = 3400
    CHECK(n.why == TitanWhy::clamped && std::fabs(n.life - 3400.0f) < 0.5f && n.phase == 1);
    // the last phase: never below 1 (0.01 with boss_hits_lethal=1)
    n = TitanHostApply(10, 10000, 25, false, t);
    CHECK(n.why == TitanWhy::ok && n.life == kFloorSafe);
    n = TitanHostApply(10, 10000, 25, true, t);
    CHECK(n.why == TitanWhy::ok && n.life == kFloorLethal);
    n = TitanHostApply(1, 10000, 25, false, t);
    CHECK(n.why == TitanWhy::at_floor);
    // values: an unknown table, a life above max, a bad amount, a life in no entry
    TitanPhases none;
    CHECK(TitanHostApply(5000, 10000, 25, false, none).why == TitanWhy::values);
    CHECK(TitanHostApply(12000, 10000, 25, false, t).why == TitanWhy::values);
    CHECK(TitanHostApply(5000, 10000, 0, false, t).why == TitanWhy::values);
    CHECK(TitanHostApply(5000, 10000, NAN, false, t).why == TitanWhy::values);
    TitanPhases gap;
    gap.n = 2, gap.lo[0] = 0.6f, gap.hi[0] = 1.0f, gap.lo[1] = 0.0f, gap.hi[1] = 0.5f;
    CHECK(TitanHostApply(5500, 10000, 25, false, gap).why == TitanWhy::values);  // 0.55 is in no entry
    n = TitanHostApply(6010, 10000, 25, false, gap);  // 0.601 -> 0.5985 (no entry): held at min(6100, 6010): nothing
    CHECK(n.why == TitanWhy::at_floor);
    // a bad table
    TitanPhases bad = t;
    bad.lo[1] = 0.9f;  // lo > hi
    CHECK(!TitanPhasesOk(bad));
    bad = t;
    bad.n = kTitanPhaseMax + 1;
    CHECK(!TitanPhasesOk(bad));
    bad = t;
    bad.hi[0] = NAN;
    CHECK(!TitanPhasesOk(bad));
    // the host's result byte and text for a filled phase
    CHECK(HitRByte(HostR::phase_floor) == 11 && std::strstr(HostRText(HostR::phase_floor), "phase floor") != nullptr);
    CHECK(std::strstr(TitanWhyText(TitanWhy::clamped), "phase floor") != nullptr && std::strstr(HostRText(HostR::type_off), "titan") != nullptr);
}

}  // namespace

int main() {
    TestClasses();
    TestPair();
    TestKeep();
    TestFollow();
    TestMeasure();
    TestHost();
    TestFinish();
    TestHisEnd();
    TestRings();
    TestRetreat();
    TestTarget();
    TestTypes();
    TestTypeGate();
    TestCensusLife();
    TestLinkMode();
    TestPuppets();
    TestArea();
    TestFace();
    TestTitan();
    std::printf("bt_catlink_rules: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
